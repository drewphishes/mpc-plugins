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
#include <chrono>
#include <thread>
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

// HOW LIVE DISPLAYS REACH THE MPC SCREEN (M1d)
// The MPC only redraws a value the plugin changed by itself when the plugin calls
// audioMasterAutomate for it, AND the parameter is automatable, AND the widget is
// one the MPC redraws: a film-strip Knob (no touch action) works; the Meter,
// Slider and Indicator widgets did not (M1/M1b on a Live II, and the hardware notes
// of the MIT-licensed 3dthc/mpc-vst-plugins wrapper, whose Shapey EQ shows a live
// 72-bar analyzer this way at ~10 updates/s).
// Calling the host from the audio thread can stall the MPC's audio workers (seen
// on a Live III with constant meters), so by default a small low-priority thread
// of our own sends the updates. Notify on the PROBE page picks the route:
//   Off          - never tell the host (M1 behaviour)
//   Audio thread - from process(), as the Shapey wrapper does
//   Own thread   - from Drum Lab's own notifier thread (default)
enum NotifyMode { kNotifyOff = 0, kNotifyAudio, kNotifyThread };
constexpr float kNotifyRateHz = 15.0f;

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
        // plugin never has to reset the button behind the host's back.
        addParam(display(boolParam("swap12", "Swap 1-2", false)));
        addParam(display(boolParam("swap23", "Swap 2-3", false)));
        addParam(display(boolParam("swap34", "Swap 3-4", false)));
        addParam(display(boolParam("swap45", "Swap 4-5", false)));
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
        addParam(choiceParam("notify", "Notify", {"Off", "Audio thread", "Own thread"}, kNotifyThread));
        addParam(display(floatParam("probe_lfo_b", "LFO B", 0.0f, 1.0f, 0.5f)));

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
        if (!notifier_.joinable())   // UI thread; the notifier runs until the plugin is closed
            notifier_ = std::thread([this] { notifierLoop(); });
    }

    ~DrumLab() override
    {
        stopNotifier_.store(true);
        if (notifier_.joinable()) notifier_.join();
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
        notifyCountdown_ = 0.0f;
        for (auto& v : lastSent_) v.store(-1.0f);   // push everything on the next notify tick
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

        handleSwapButtons();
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
                // Beeps of 60 ms with 90 ms gaps; blipLeft_ counts down the whole pattern.
                const int pos = blipLength_ - blipLeft_;
                const int seg = pos % blipPeriod_;
                if (seg < blipOn_)
                {
                    const float env = 1.0f - (float)seg / (float)blipOn_;
                    const float b = 0.1f * env * blipSin_;
                    ctx.outputs[0][i] += b;
                    ctx.outputs[1][i] += b;
                }
                blipSin_ += blipW_ * blipCos_;     // cheap rotating oscillator, no sin() per sample
                blipCos_ -= blipW_ * blipSin_;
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

        notifyScreen(n);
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

    // Display parameters (written by the plugin) MUST stay automatable: the MPC ignores
    // audioMasterAutomate for parameters that are not, so they would never redraw.
    // The cost is that they are offered in automation lanes.
    static mpc::Param display(mpc::Param p) { return p; }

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
        if (any) { startBlip(880.0f, 1); swapPending_.store(true); }   // the beep is a probe aid
        return any;
    }

    // count beeps of 60 ms, 90 ms apart.
    void startBlip(float hz, int count)
    {
        blipOn_ = (int)(0.06f * sampleRate_);
        blipPeriod_ = (int)(0.15f * sampleRate_);
        blipLength_ = blipPeriod_ * (count - 1) + blipOn_;
        blipLeft_ = blipLength_;
        blipW_ = kTwoPi * hz / sampleRate_;
        blipSin_ = 0.0f;
        blipCos_ = 1.0f;
    }

    // ----- screen notification ------------------------------------------
    // Display parameters the screen shows; these are what the MPC must redraw.
    static constexpr int kNotifyList[] = {kMeterInL, kMeterInR, kMeterOutL, kMeterOutR,
                                          kSlot1, kSlot2, kSlot3, kSlot4, kSlot5, kModified,
                                          kProbeLfo, kProbeLfoB,
                                          kCurve1, kCurve2, kCurve3, kCurve4, kCurve5, kCurve6, kCurve7, kCurve8};
    static constexpr int kNumNotify = (int)(sizeof(kNotifyList) / sizeof(kNotifyList[0]));

    // Tells the host about every display value that moved since the last call. Runs
    // on the audio thread or on the notifier thread, depending on Notify (never both).
    void sendChangedValues()
    {
        for (int j = 0; j < kNumNotify; ++j)
        {
            const int p = kNotifyList[j];
            const float v = getNormalised(p);
            if (std::fabs(v - lastSent_[j].load(std::memory_order_relaxed)) < 1.0e-4f) continue;   // only values that moved
            lastSent_[j].store(v, std::memory_order_relaxed);
            notifyHostParameterChanged(p);
        }
        // Module names are text: also ask the MPC to re-read texts, but only after a swap (rare;
        // the MPC rebuilds the page on every UpdateDisplay).
        if (swapPending_.exchange(false)) requestDisplayUpdate();
    }

    void notifyScreen(int frames)
    {
        if (getInt(kNotify) != kNotifyAudio) return;
        notifyCountdown_ -= (float)frames / sampleRate_;
        if (notifyCountdown_ > 0.0f) return;
        notifyCountdown_ = 1.0f / kNotifyRateHz;
        sendChangedValues();
    }

    void notifierLoop()
    {
        const auto period = std::chrono::microseconds((int)(1.0e6f / kNotifyRateHz));
        while (!stopNotifier_.load())
        {
            std::this_thread::sleep_for(period);
            if (getInt(kNotify) == kNotifyThread) sendChangedValues();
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
    int blipLeft_ = 0, blipLength_ = 1, blipOn_ = 1, blipPeriod_ = 1;
    float blipW_ = 0.0f, blipSin_ = 0.0f, blipCos_ = 1.0f;
    float notifyCountdown_ = 0.0f;
    std::atomic<float> lastSent_[kNumNotify];
    std::atomic<bool> swapPending_{false};
    std::atomic<bool> stopNotifier_{false};
    std::thread notifier_;

    PeakMeter meters_[4];
    float lfoPhase_ = 0.0f;
    float sampleRate_ = 44100.0f;
};

MPC_PLUGIN_ENTRY(DrumLab)
