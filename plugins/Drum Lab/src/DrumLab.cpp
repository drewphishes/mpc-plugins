// Drum Lab - drum-bus processor for the MPC, by dBerg Beats
//
// SPDX-License-Identifier: MIT
//
// MILESTONE 1: "PROBE BUILD"
// ---------------------------------------------------------------------------
// This build is the technical foundation and a hardware probe, not the finished
// plugin. It does two things:
//
//   1. A clean, click-free stereo pass-through with the master controls that
//      the final plugin keeps (Output, Input, Mix, Bypass), plus I/O metering.
//   2. Exercises every UI mechanism the full design depends on, so we can see
//      on a real MPC Live II which of them work:
//        - read-only "display" parameters that the plugin writes itself
//          (meters, an LFO trace, a dotted "curve", a Modified lamp)
//        - labels whose text the plugin changes (the module-order strip)
//        - momentary buttons the plugin resets itself (the order swap buttons)
//        - an XY pad bound to two parameters (future EQ point dragging)
//        - a numeric keypad overlay
//
// Signal flow (today):
//
//   in --> Input gain --> [ processing chain: empty in M1 ] --> Mix (vs dry) --+
//    |                                                                         |
//    +----------------------------- dry ---------------------------------------+--> Bypass xfade --> Output gain --> out
//
//   Meters: In L/R measured at the plugin input, Out L/R at the plugin output.
//
// Parameter ids of the master section (out, in, mix, bypass) are intended to be
// permanent. Every "probe_" parameter and the meter/slot parameters may be
// replaced before release; see plans/drum-lab-feasibility.md.

#include "mpc_plugin.h"
#include "dsp/smoother.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace {

enum ParamIndex
{
    // --- master (kept in the final plugin) --------------------------------
    kOutput = 0,   // dB. Parameter 0: the host nudges it on every load, so it is only a smoothed gain.
    kInput,        // dB, before the processing chain
    kMix,          // % processed signal vs. dry input
    kBypass,       // global bypass, crossfaded

    // --- display parameters (written by the plugin, read by the skin) ------
    kMeterInL, kMeterInR, kMeterOutL, kMeterOutR,   // 0..1 = -60..0 dBFS peak with release

    // --- module order strip ------------------------------------------------
    kSlot1, kSlot2, kSlot3, kSlot4, kSlot5,         // which module sits in each slot (written by the plugin)
    kSwap12, kSwap23, kSwap34, kSwap45,             // momentary: tap swaps two neighbouring slots
    kModified,                                      // lamp: on when master values differ from the program

    // --- probe-only parameters ---------------------------------------------
    kProbeRate,                                     // Hz, speed of the probe LFO
    kProbeLfo,                                      // display: slow sine, drives Meter + Plotter
    kCurve1, kCurve2, kCurve3, kCurve4, kCurve5, kCurve6, kCurve7, kCurve8,  // display: travelling wave
    kProbeX,                                        // XY pad horizontal (a frequency, log)
    kProbeY,                                        // XY pad vertical (a gain)
    kProbeNum,                                      // numeric keypad overlay target

    // --- M1b redraw probe (appended) -----------------------------------------
    kNotify,                                        // how display values are pushed to the screen (see kNotify* below)
    kProbeLfoB,                                     // display: same LFO, but declared automatable

    kNumParams
};

constexpr int kNumSlots = 5;
constexpr int kNumCurve = 8;
const char* const kModuleNames[kNumSlots] = {"DUST", "LO-FI", "SAT", "COMP", "EQ"};

// M1 hardware result: values the plugin writes itself are NOT redrawn by the MPC
// (meters, slot names and the Modified lamp stayed frozen). M1b tests the two
// standard VST2 ways of telling a host that a value changed, selectable on the
// PROBE page so a route that misbehaves can simply be switched off again:
//   Automate    - audioMasterAutomate for each display value that moved (25 Hz)
//   Upd Display - audioMasterUpdateDisplay (re-read names and values), 4 Hz
//   Both        - both of the above
enum NotifyMode { kNotifyOff = 0, kNotifyAutomate, kNotifyUpdate, kNotifyBoth };
constexpr float kAutomateRateHz = 25.0f;
constexpr float kUpdateRateHz = 4.0f;

constexpr float kMeterFloorDb = -60.0f;
constexpr float kTwoPi = 6.28318530717959f;

// Factory programs for M1: plain values of the master parameters only.
// Programs never touch display, slot or probe parameters (values beyond the
// list are left alone by the framework).
struct MasterProgram { const char* name; float out, in, mix, bypass; };
const MasterProgram kPrograms[] = {
    {"Init",        0.0f, 0.0f, 100.0f, 0.0f},
    {"Probe Hot",  -6.0f, 6.0f, 100.0f, 0.0f},
};
constexpr int kNumPrograms = (int)(sizeof(kPrograms) / sizeof(kPrograms[0]));

// Gains are rounded to 0.01 dB: the host's 0..1 float mapping turns "0.0 dB" into
// 0.0000007 dB, and the rounding makes 0 dB exactly unity (bit-exact pass-through).
inline float dbToGain(float db) { return std::pow(10.0f, std::round(db * 100.0f) * 0.0005f); }

// Peak meter with ~20 dB/s release, computed per block (cheap: one compare per sample).
struct PeakMeter
{
    float levelDb = kMeterFloorDb;
    void update(float blockPeak, int frames, float sampleRate)
    {
        const float peakDb = blockPeak > 1.0e-6f ? 20.0f * std::log10(blockPeak) : kMeterFloorDb;
        const float decayDb = 20.0f * (float)frames / sampleRate;   // 20 dB per second
        levelDb = peakDb > levelDb - decayDb ? peakDb : levelDb - decayDb;
        if (levelDb < kMeterFloorDb) levelDb = kMeterFloorDb;
    }
    float normalised() const { return mpc::clamp((levelDb - kMeterFloorDb) / -kMeterFloorDb, 0.0f, 1.0f); }
};

} // namespace

class DrumLab : public mpc::Plugin
{
public:
    DrumLab() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;

        // Master ------------------------------------------------------------
        addParam(floatParam("out",    "Output", -24.0f, 12.0f, 0.0f,   "dB", 1));
        addParam(floatParam("in",     "Input",  -24.0f, 24.0f, 0.0f,   "dB", 1));
        addParam(floatParam("mix",    "Mix",      0.0f, 100.0f, 100.0f, "%", 0));
        addParam(boolParam ("bypass", "Bypass", false));

        // Meters (display only) -------------------------------------------
        addParam(display(floatParam("m_in_l",  "In L",  0.0f, 1.0f, 0.0f)));
        addParam(display(floatParam("m_in_r",  "In R",  0.0f, 1.0f, 0.0f)));
        addParam(display(floatParam("m_out_l", "Out L", 0.0f, 1.0f, 0.0f)));
        addParam(display(floatParam("m_out_r", "Out R", 0.0f, 1.0f, 0.0f)));

        // Order strip -------------------------------------------------------
        const std::vector<std::string> modules(kModuleNames, kModuleNames + kNumSlots);
        addParam(display(choiceParam("slot1", "Slot 1", modules, 0)));
        addParam(display(choiceParam("slot2", "Slot 2", modules, 1)));
        addParam(display(choiceParam("slot3", "Slot 3", modules, 2)));
        addParam(display(choiceParam("slot4", "Slot 4", modules, 3)));
        addParam(display(choiceParam("slot5", "Slot 5", modules, 4)));
        // Swap buttons: every change of value (either direction) is one swap, so the
        // plugin never has to reset the button behind the host's back. 1-2 and 2-3
        // are non-automatable, 3-4 and 4-5 automatable: M1b checks whether the MPC
        // lets the screen change a non-automatable parameter at all.
        addParam(display(boolParam("swap12", "Swap 1-2", false)));
        addParam(display(boolParam("swap23", "Swap 2-3", false)));
        addParam(boolParam("swap34", "Swap 3-4", false));
        addParam(boolParam("swap45", "Swap 4-5", false));
        addParam(display(boolParam("modified", "Modified", false)));

        // Probes ------------------------------------------------------------
        addParam(logParam  ("probe_rate", "LFO Rate", 0.05f, 2.0f, 0.25f, "Hz", 2));
        addParam(display(floatParam("probe_lfo", "Probe LFO", 0.0f, 1.0f, 0.5f)));
        static const char* curveIds[kNumCurve]   = {"probe_c1", "probe_c2", "probe_c3", "probe_c4",
                                                    "probe_c5", "probe_c6", "probe_c7", "probe_c8"};
        static const char* curveNames[kNumCurve] = {"Curve 1", "Curve 2", "Curve 3", "Curve 4",
                                                    "Curve 5", "Curve 6", "Curve 7", "Curve 8"};
        for (int i = 0; i < kNumCurve; ++i)
            addParam(display(floatParam(curveIds[i], curveNames[i], 0.0f, 1.0f, 0.5f)));
        addParam(logParam  ("probe_x",   "XY Freq",  20.0f, 20000.0f, 1000.0f, "Hz", 0));
        addParam(floatParam("probe_y",   "XY Gain", -18.0f, 18.0f,    0.0f,    "dB", 1));
        addParam(floatParam("probe_num", "Numeric",   0.0f, 100.0f,   50.0f,   "",   1));
        addParam(choiceParam("notify", "Notify", {"Off", "Automate", "Upd Display", "Both"}, kNotifyOff));
        addParam(floatParam("probe_lfo_b", "LFO B", 0.0f, 1.0f, 0.5f));   // automatable on purpose

        if (numParams() != kNumParams) mpc::log("DrumLab: parameter count mismatch (%d vs %d)", numParams(), kNumParams);

        for (const MasterProgram& p : kPrograms)
            addProgram(p.name, {p.out, p.in, p.mix, p.bypass});
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        sampleRate_ = (float)sampleRate;
        inGain_.setTime(15.0f, sampleRate);
        outGain_.setTime(15.0f, sampleRate);
        mix_.setTime(15.0f, sampleRate);
        bypass_.setTime(10.0f, sampleRate);
        reset();
    }

    void reset() override
    {
        inGain_.snap(dbToGain(get(kInput)));
        outGain_.snap(dbToGain(get(kOutput)));
        mix_.snap(get(kMix) * 0.01f);
        bypass_.snap(getBool(kBypass) ? 1.0f : 0.0f);
        for (PeakMeter& m : meters_) m = PeakMeter();
        // A state load staged a new module order on the UI thread; take it over here.
        const uint32_t staged = stagedOrder_.exchange(kNoStagedOrder);
        if (staged != kNoStagedOrder) order_.store(staged);
        // Swap buttons are edge-triggered: remember where they are now, so a restored
        // button value is never mistaken for a tap.
        for (int k = 0; k < kNumSlots - 1; ++k) lastSwap_[k] = getBool(kSwap12 + k);
        mirrorOrder();
        blipLeft_ = 0;
        automateCountdown_ = 0.0f;
        updateCountdown_ = 0.0f;
        for (float& v : lastSent_) v = -1.0f;   // push everything on the first notify tick
    }

    // Module order is real state, saved with the project beside the parameters:
    // [version byte = 1][order, 4 bytes little endian].
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        const uint32_t o = order_.load();
        out.push_back(1);
        for (int b = 0; b < 4; ++b) out.push_back((uint8_t)(o >> (8 * b)));
    }

    void loadExtraState(const uint8_t* data, size_t size) override
    {
        if (data == nullptr || size < 5 || data[0] != 1) return;   // unknown or old layout: keep the current order
        uint32_t o = 0;
        for (int b = 0; b < 4; ++b) o |= (uint32_t)data[1 + b] << (8 * b);
        stagedOrder_.store(isValidOrder(o) ? o : kDefaultOrder);
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const int n = ctx.numFrames;
        if (ctx.numOutputs < 2 || ctx.numInputs < 2 || ctx.inputs == nullptr) return;

        const bool swapped = handleSwapButtons();
        mirrorOrder();

        inGain_.setTarget(dbToGain(get(kInput)));
        outGain_.setTarget(dbToGain(get(kOutput)));
        mix_.setTarget(get(kMix) * 0.01f);
        bypass_.setTarget(getBool(kBypass) ? 1.0f : 0.0f);

        float peakIn[2] = {0.0f, 0.0f}, peakOut[2] = {0.0f, 0.0f};

        for (int i = 0; i < n; ++i)
        {
            const float inG = inGain_.process();
            const float outG = outGain_.process();
            const float mix = mix_.process();
            const float byp = bypass_.process();

            for (int ch = 0; ch < 2; ++ch)
            {
                const float dry = ctx.inputs[ch][i];       // read before writing (in-place buffers)
                peakIn[ch] = std::fmax(peakIn[ch], std::fabs(dry));

                const float wet = dry * inG;               // the module chain will go here (M2+)
                const float mixed = dry + (wet - dry) * mix;
                const float active = mixed * outG;
                const float out = active + (dry - active) * byp;   // bypass = untouched input

                ctx.outputs[ch][i] = out;
                peakOut[ch] = std::fmax(peakOut[ch], std::fabs(out));
            }

            // Probe only: a short quiet beep confirms by ear that a swap tap reached
            // the plugin, independently of whether the screen redraws.
            if (blipLeft_ > 0)
            {
                const float env = (float)blipLeft_ / (float)blipLength_;
                const float b = 0.1f * env * blipSin_;
                blipSin_ += blipW_ * blipCos_;     // cheap rotating oscillator, no sin() per sample
                blipCos_ -= blipW_ * blipSin_;
                ctx.outputs[0][i] += b;
                ctx.outputs[1][i] += b;
                --blipLeft_;
            }
        }

        // Display parameters: plain atomic stores, once per block.
        meters_[0].update(peakIn[0], n, sampleRate_);
        meters_[1].update(peakIn[1], n, sampleRate_);
        meters_[2].update(peakOut[0], n, sampleRate_);
        meters_[3].update(peakOut[1], n, sampleRate_);
        setDisplay(kMeterInL, meters_[0].normalised());
        setDisplay(kMeterInR, meters_[1].normalised());
        setDisplay(kMeterOutL, meters_[2].normalised());
        setDisplay(kMeterOutR, meters_[3].normalised());

        lfoPhase_ += get(kProbeRate) * (float)n / sampleRate_;
        lfoPhase_ -= std::floor(lfoPhase_);
        // One sin per block for the LFO, eight for the curve: negligible cost.
        setDisplay(kProbeLfo, 0.5f + 0.5f * std::sin(kTwoPi * lfoPhase_));
        for (int c = 0; c < kNumCurve; ++c)
            setDisplay(kCurve1 + c, 0.5f + 0.4f * std::sin(kTwoPi * lfoPhase_ + 0.8f * (float)c));
        setDisplay(kProbeLfoB, getNormalised(kProbeLfo));

        setDisplay(kModified, isModified() ? 1.0f : 0.0f);

        notifyScreen(n, swapped);
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        if (index >= kMeterInL && index <= kMeterOutR)
        {
            const float db = kMeterFloorDb + plain * -kMeterFloorDb;
            char buf[16];
            if (db <= kMeterFloorDb + 0.05f) std::snprintf(buf, sizeof buf, "-inf");
            else std::snprintf(buf, sizeof buf, "%.1f dB", db);
            out = buf;
            return true;
        }
        // The MPC shows value text without the unit label, so put the unit in the text ("0.0 dB", "100 %").
        const mpc::Param& p = param(index);
        if (!p.unit.empty())
        {
            out = p.display(plain) + " " + p.unit;
            return true;
        }
        return false;
    }

private:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name         = "Drum Lab";
        info.vendor       = "dBerg Beats";   // must match plugin.json "manufacturer"
        info.uniqueId     = MPC_FOURCC(kUid[0], kUid[1], kUid[2], kUid[3]);   // must match plugin.json "uid"
        info.version      = 1000;
        info.isInstrument = false;
        info.numInputs    = 2;
        info.numOutputs   = 2;
        info.tailSamples  = 1;   // no tail in M1
        return info;
    }

    static constexpr char kUid[5] = "DJe7";

    // Display parameters are not automatable, so they never show up in automation lanes.
    static mpc::Param display(mpc::Param p) { p.automatable = false; return p; }

    void setDisplay(int index, float normalised) { setNormalised(index, normalised); }

    // ----- module order ----------------------------------------------------
    // The order is packed 3 bits per slot into one atomic word, so the UI thread
    // (state save) and the audio thread (swaps) never see a half-written order.
    static int moduleAt(uint32_t order, int slot) { return (int)((order >> (3 * slot)) & 7u); }
    static uint32_t withModule(uint32_t order, int slot, int module)
    {
        return (order & ~(7u << (3 * slot))) | ((uint32_t)module << (3 * slot));
    }
    static bool isValidOrder(uint32_t o)
    {
        if (o >> (3 * kNumSlots)) return false;
        bool seen[kNumSlots] = {false, false, false, false, false};
        for (int s = 0; s < kNumSlots; ++s)
        {
            const int m = moduleAt(o, s);
            if (m >= kNumSlots || seen[m]) return false;
            seen[m] = true;
        }
        return true;
    }

    // A tap on a swap button flips it (Off->On or On->Off). Any flip is one swap.
    // M1 reset the button to 0 itself, but the MPC never saw that reset, so its
    // copy of the button stayed On and the next tap only turned it Off again.
    bool handleSwapButtons()
    {
        bool any = false;
        for (int k = 0; k < kNumSlots - 1; ++k)
        {
            const bool now = getBool(kSwap12 + k);
            if (now == lastSwap_[k]) continue;
            lastSwap_[k] = now;
            uint32_t o = order_.load();
            const int a = moduleAt(o, k), b = moduleAt(o, k + 1);
            o = withModule(withModule(o, k, b), k + 1, a);
            order_.store(o);
            any = true;
            // M4: the module chain will fade out, swap and fade in here (~10 ms).
        }
        if (any) startBlip();
        return any;
    }

    void startBlip()
    {
        blipLength_ = (int)(0.06f * sampleRate_);           // 60 ms
        blipLeft_ = blipLength_;
        blipW_ = kTwoPi * 880.0f / sampleRate_;
        blipSin_ = 0.0f;
        blipCos_ = 1.0f;
    }

    // ----- screen notification (M1b probe) --------------------------------
    // Display parameters the screen shows; these are what the MPC must redraw.
    static constexpr int kNotifyList[] = {kMeterInL, kMeterInR, kMeterOutL, kMeterOutR,
                                          kSlot1, kSlot2, kSlot3, kSlot4, kSlot5, kModified,
                                          kProbeLfo, kProbeLfoB,
                                          kCurve1, kCurve2, kCurve3, kCurve4, kCurve5, kCurve6, kCurve7, kCurve8};
    static constexpr int kNumNotify = (int)(sizeof(kNotifyList) / sizeof(kNotifyList[0]));

    void notifyScreen(int frames, bool swapped)
    {
        const int mode = getInt(kNotify);
        const bool automate = mode == kNotifyAutomate || mode == kNotifyBoth;
        const bool update = mode == kNotifyUpdate || mode == kNotifyBoth;
        const float dt = (float)frames / sampleRate_;

        automateCountdown_ -= dt;
        if (automate && (automateCountdown_ <= 0.0f || swapped))
        {
            automateCountdown_ = 1.0f / kAutomateRateHz;
            for (int j = 0; j < kNumNotify; ++j)
            {
                const int p = kNotifyList[j];
                const float v = getNormalised(p);
                if (std::fabs(v - lastSent_[j]) < 1.0e-4f) continue;   // only values that moved
                lastSent_[j] = v;
                notifyHostParameterChanged(p);
            }
        }

        updateCountdown_ -= dt;
        if (update && (updateCountdown_ <= 0.0f || swapped))
        {
            updateCountdown_ = 1.0f / kUpdateRateHz;
            requestDisplayUpdate();
        }
    }

    // The slot parameters only mirror the order for the screen; they are never read back.
    void mirrorOrder()
    {
        const uint32_t o = order_.load();
        for (int s = 0; s < kNumSlots; ++s) set(kSlot1 + s, (float)moduleAt(o, s));
    }

    bool isModified() const
    {
        const int p = currentProgram();
        if (p < 0 || p >= kNumPrograms) return false;
        const MasterProgram& pr = kPrograms[p];
        return std::fabs(get(kOutput) - pr.out) > 0.05f || std::fabs(get(kInput) - pr.in) > 0.05f
            || std::fabs(get(kMix) - pr.mix) > 0.5f || getBool(kBypass) != (pr.bypass >= 0.5f);
    }

    mpc::dsp::Smoother inGain_, outGain_, mix_, bypass_;
    static constexpr uint32_t kDefaultOrder = (0u) | (1u << 3) | (2u << 6) | (3u << 9) | (4u << 12);
    static constexpr uint32_t kNoStagedOrder = 0xFFFFFFFFu;
    std::atomic<uint32_t> order_{kDefaultOrder};
    std::atomic<uint32_t> stagedOrder_{kNoStagedOrder};

    bool lastSwap_[kNumSlots - 1] = {false, false, false, false};
    int blipLeft_ = 0, blipLength_ = 1;
    float blipW_ = 0.0f, blipSin_ = 0.0f, blipCos_ = 1.0f;
    float automateCountdown_ = 0.0f, updateCountdown_ = 0.0f;
    float lastSent_[kNumNotify];

    PeakMeter meters_[4];
    float lfoPhase_ = 0.0f;
    float sampleRate_ = 44100.0f;
};

MPC_PLUGIN_ENTRY(DrumLab)
