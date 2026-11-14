// Drum Lab - drum-bus processor for the MPC, by dBerg Beats
//
// SPDX-License-Identifier: MIT
//
// MILESTONE 2: core DSP (Saturation, Compression, six-band EQ) on the frozen parameter list
// (plans/drum-lab-params.md). Dust and Lo-Fi are pass-through slots until Milestone 3.
//
// Signal flow:
//
//   in --+--> Input gain --> [slot 1] -> [slot 2] -> [slot 3] -> [slot 4] -> [slot 5] --> Mix --> Output --> Bypass xfade --> out
//        |                    (any order of DUST, LO-FI, SAT, COMP, EQ; saved as "order")   ^                    ^
//        +--> 15-sample delay (= plugin latency) ------------------------------------------+--------------------+
//
//   The saturation module always delays its signal by 15 samples (2x oversampling filters, or a
//   plain delay when oversampling is off), so the plugin's latency is constant and reported to the
//   host, and the dry path is delayed to match: Mix and Bypass never comb-filter.
//
// Live display values (meters, GR, slot names, Modified lamp) are automatable parameters that a
// small low-priority thread reports to the MPC with audioMasterAutomate 15 times a second. That is
// the only way the MPC redraws plugin-written values (verified on a Live II in M1d). The same
// thread reports user parameters the plugin changed itself (band Reset, chain order after a swap),
// so their knobs follow.
//
// Parameter ids and order are permanent from M2 on; new parameters are appended at the end.

#include "mpc_plugin.h"
#include "dsp/smoother.h"

#include "dl_util.h"
#include "dl_sat.h"
#include "dl_comp.h"
#include "dl_eq.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace {

enum ParamIndex
{
    // master
    kOutput = 0, kInput, kMix, kBypass, kOrder,
    // saturation
    kSatOn, kSatAmount, kSatRoute, kSatOs,
    kSatAOn, kSatAType, kSatADrive, kSatATone, kSatATrim, kSatAMix,
    kSatBOn, kSatBType, kSatBDrive, kSatBTone, kSatBTrim, kSatBMix,
    kSatBalance, kSatMix,
    // compressor
    kCompOn, kCompAmount, kCompMode, kCompChar, kCompThresh, kCompRatio, kCompAttack, kCompRelease,
    kCompAutoRel, kCompKnee, kCompMakeup, kCompAutoMk, kCompScHpf, kCompLink, kCompMix,
    // EQ
    kEqOn, kEqDepth,
    kHpOn, kHpFreq, kHpQ, kHpSlope, kHpReset,
    kLoOn, kLoType, kLoFreq, kLoGain, kLoQ, kLoReset,
    kLmOn, kLmFreq, kLmGain, kLmQ, kLmReset,
    kHmOn, kHmFreq, kHmGain, kHmQ, kHmReset,
    kHiOn, kHiType, kHiFreq, kHiGain, kHiQ, kHiReset,
    kLpOn, kLpFreq, kLpQ, kLpSlope, kLpReset,
    kAnMode, kAnSpeed, kAnHold, kAnFreeze, kAnRange,
    // display (written by the plugin)
    kMeterInL, kMeterInR, kMeterOutL, kMeterOutR, kGr,
    kSlot1, kSlot2, kSlot3, kSlot4, kSlot5,
    kSwap12, kSwap23, kSwap34, kSwap45,
    kModified,

    kNumParams
};
static_assert(kOrder == 4 && kSatOn == 5 && kCompOn == 23 && kEqOn == 38 && kAnMode == 72, "frozen layout");
static_assert(kMeterInL == 77 && kModified == 91 && kNumParams == 92, "frozen layout");

constexpr int kLastPresetParam = kAnRange;       // programs cover 0..76; display parameters are never stored
constexpr int kNumSlots = 5;
enum Module { kDust = 0, kLoFi, kSat, kComp, kEq };
const char* const kModuleNames[kNumSlots] = {"DUST", "LO-FI", "SAT", "COMP", "EQ"};
const char* const kModuleShort[kNumSlots] = {"D", "L", "S", "C", "E"};

constexpr int kLatency = dl::SatModule::kLatency;
constexpr float kMeterFloorDb = -60.0f;
constexpr float kGrRangeDb = 24.0f;
constexpr float kNotifyRateHz = 15.0f;
constexpr int kMaxChunk = 512;

// Gains are rounded to 0.01 dB so 0.0 dB is exactly unity (bit-exact pass-through).
inline float dbToGainRounded(float db) { return std::pow(10.0f, std::round(db * 100.0f) * 0.0005f); }

// ----- chain order: index 0..119 <-> permutation of the 5 modules (Lehmer code) ---------------
inline void decodeOrder(int index, int perm[kNumSlots])
{
    int pool[kNumSlots] = {0, 1, 2, 3, 4};
    int n = kNumSlots;
    index = index < 0 ? 0 : (index > 119 ? 119 : index);
    static const int fact[kNumSlots] = {24, 6, 2, 1, 1};
    for (int s = 0; s < kNumSlots; ++s)
    {
        const int k = index / fact[s];
        index %= fact[s];
        perm[s] = pool[k];
        for (int j = k; j < n - 1; ++j) pool[j] = pool[j + 1];
        --n;
    }
}
inline int encodeOrder(const int perm[kNumSlots])
{
    static const int fact[kNumSlots] = {24, 6, 2, 1, 1};
    int index = 0;
    for (int s = 0; s < kNumSlots; ++s)
    {
        int smaller = 0;
        for (int j = s + 1; j < kNumSlots; ++j) if (perm[j] < perm[s]) ++smaller;
        index += smaller * fact[s];
    }
    return index;
}

// Peak meter with ~20 dB/s release, computed per block.
struct PeakMeter
{
    float levelDb = kMeterFloorDb;
    void update(float blockPeak, int frames, float sampleRate)
    {
        const float peakDb = blockPeak > 1.0e-6f ? 20.0f * std::log10(blockPeak) : kMeterFloorDb;
        const float decayDb = 20.0f * (float)frames / sampleRate;
        levelDb = peakDb > levelDb - decayDb ? peakDb : levelDb - decayDb;
        if (levelDb < kMeterFloorDb) levelDb = kMeterFloorDb;
    }
    float normalised() const { return mpc::clamp((levelDb - kMeterFloorDb) / -kMeterFloorDb, 0.0f, 1.0f); }
};

// Band reset buttons and the parameters each one restores.
struct BandReset { int button; int first; int last; };
const BandReset kBandResets[] = {
    {kHpReset, kHpOn, kHpSlope}, {kLoReset, kLoOn, kLoQ}, {kLmReset, kLmOn, kLmQ},
    {kHmReset, kHmOn, kHmQ}, {kHiReset, kHiOn, kHiQ}, {kLpReset, kLpOn, kLpSlope},
};
constexpr int kNumBandResets = 6;

inline bool isMomentary(int i)
{
    for (const BandReset& r : kBandResets) if (r.button == i) return true;
    return false;
}

} // namespace

class DrumLab : public mpc::Plugin
{
public:
    DrumLab() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        const std::vector<std::string> satTypes = {"Tape", "Console", "Sampler", "Tube", "Transistor", "Clip"};
        const std::vector<std::string> slopes = {"12 dB", "24 dB", "48 dB"};

        // Master ------------------------------------------------------------------------------
        addParam(floatParam("out",    "Output", -24.0f, 12.0f, 0.0f,   "dB", 1));   // 0: harmless when nudged
        addParam(floatParam("in",     "Input",  -24.0f, 24.0f, 0.0f,   "dB", 1));
        addParam(floatParam("mix",    "Mix",      0.0f, 100.0f, 100.0f, "%", 0));
        addParam(boolParam ("bypass", "Bypass", false));
        addParam(intParam  ("order",  "Chain Order", 0, 119, 0));

        // Saturation --------------------------------------------------------------------------
        addParam(boolParam ("sat_on",      "Sat On", false));
        addParam(floatParam("sat_amount",  "Sat Amount", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(choiceParam("sat_route",  "Routing", {"Serial", "Parallel"}, 0));
        addParam(choiceParam("sat_os",     "Oversample", {"Off", "2x"}, 1));
        addParam(boolParam ("sat_a_on",    "A On", true));
        addParam(choiceParam("sat_a_type", "A Type", satTypes, dl::kTape));
        addParam(floatParam("sat_a_drive", "A Drive", 0.0f, 24.0f, 6.0f, "dB", 1));
        addParam(floatParam("sat_a_tone",  "A Tone", -100.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam("sat_a_trim",  "A Trim", -12.0f, 12.0f, 0.0f, "dB", 1));
        addParam(floatParam("sat_a_mix",   "A Mix", 0.0f, 100.0f, 100.0f, "%", 0));
        addParam(boolParam ("sat_b_on",    "B On", false));
        addParam(choiceParam("sat_b_type", "B Type", satTypes, dl::kConsole));
        addParam(floatParam("sat_b_drive", "B Drive", 0.0f, 24.0f, 6.0f, "dB", 1));
        addParam(floatParam("sat_b_tone",  "B Tone", -100.0f, 100.0f, 0.0f, "%", 0));
        addParam(floatParam("sat_b_trim",  "B Trim", -12.0f, 12.0f, 0.0f, "dB", 1));
        addParam(floatParam("sat_b_mix",   "B Mix", 0.0f, 100.0f, 100.0f, "%", 0));
        addParam(floatParam("sat_balance", "A/B Balance", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(floatParam("sat_mix",     "Sat Mix", 0.0f, 100.0f, 100.0f, "%", 0));

        // Compressor --------------------------------------------------------------------------
        addParam(boolParam ("comp_on",      "Comp On", false));
        addParam(floatParam("comp_amount",  "Comp Amount", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(choiceParam("comp_mode",   "Mode", {"Glue", "Punch", "Smash"}, dl::kGlue));
        addParam(choiceParam("comp_char",   "Character", {"Clean", "Analog"}, 0));
        addParam(floatParam("comp_thresh",  "Threshold", -48.0f, 0.0f, -12.0f, "dB", 1));
        addParam(logParam  ("comp_ratio",   "Ratio", 1.5f, 20.0f, 4.0f, ":1", 1));
        addParam(logParam  ("comp_attack",  "Attack", 1.0f, 100.0f, 10.0f, "ms", 1));
        addParam(logParam  ("comp_release", "Release", 20.0f, 500.0f, 150.0f, "ms", 0));
        addParam(boolParam ("comp_autorel", "Auto Release", false));
        addParam(floatParam("comp_knee",    "Knee", 0.0f, 12.0f, 6.0f, "dB", 1));
        addParam(floatParam("comp_makeup",  "Makeup", 0.0f, 24.0f, 0.0f, "dB", 1));
        addParam(boolParam ("comp_automk",  "Auto Makeup", false));
        addParam(logParam  ("comp_schpf",   "SC HPF", 20.0f, 300.0f, 20.0f, "Hz", 0));
        addParam(floatParam("comp_link",    "Stereo Link", 0.0f, 100.0f, 100.0f, "%", 0));
        addParam(floatParam("comp_mix",     "Comp Mix", 0.0f, 100.0f, 100.0f, "%", 0));

        // EQ ----------------------------------------------------------------------------------
        addParam(boolParam ("eq_on",    "EQ On", false));
        addParam(floatParam("eq_depth", "EQ Depth", 0.0f, 200.0f, 100.0f, "%", 0));

        addParam(boolParam ("hp_on",    "HP On", false));
        addParam(logParam  ("hp_freq",  "HP Freq", 20.0f, 1000.0f, 30.0f, "Hz", 0));
        addParam(logParam  ("hp_q",     "HP Q", 0.5f, 2.0f, 0.71f, "", 2));
        addParam(choiceParam("hp_slope", "HP Slope", slopes, 1));
        addParam(boolParam ("hp_reset", "HP Reset", false));

        addParam(boolParam ("lo_on",    "Low On", true));
        addParam(choiceParam("lo_type", "Low Type", {"Shelf", "Bell"}, 0));
        addParam(logParam  ("lo_freq",  "Low Freq", 20.0f, 1000.0f, 80.0f, "Hz", 0));
        addParam(floatParam("lo_gain",  "Low Gain", -18.0f, 18.0f, 0.0f, "dB", 1));
        addParam(logParam  ("lo_q",     "Low Q", 0.3f, 4.0f, 0.71f, "", 2));
        addParam(boolParam ("lo_reset", "Low Reset", false));

        addParam(boolParam ("lm_on",    "LoMid On", true));
        addParam(logParam  ("lm_freq",  "LoMid Freq", 40.0f, 4000.0f, 300.0f, "Hz", 0));
        addParam(floatParam("lm_gain",  "LoMid Gain", -18.0f, 18.0f, 0.0f, "dB", 1));
        addParam(logParam  ("lm_q",     "LoMid Q", 0.2f, 10.0f, 1.0f, "", 2));
        addParam(boolParam ("lm_reset", "LoMid Reset", false));

        addParam(boolParam ("hm_on",    "HiMid On", true));
        addParam(logParam  ("hm_freq",  "HiMid Freq", 300.0f, 16000.0f, 3000.0f, "Hz", 0));
        addParam(floatParam("hm_gain",  "HiMid Gain", -18.0f, 18.0f, 0.0f, "dB", 1));
        addParam(logParam  ("hm_q",     "HiMid Q", 0.2f, 10.0f, 1.0f, "", 2));
        addParam(boolParam ("hm_reset", "HiMid Reset", false));

        addParam(boolParam ("hi_on",    "High On", true));
        addParam(choiceParam("hi_type", "High Type", {"Shelf", "Bell"}, 0));
        addParam(logParam  ("hi_freq",  "High Freq", 1000.0f, 20000.0f, 8000.0f, "Hz", 0));
        addParam(floatParam("hi_gain",  "High Gain", -18.0f, 18.0f, 0.0f, "dB", 1));
        addParam(logParam  ("hi_q",     "High Q", 0.3f, 4.0f, 0.71f, "", 2));
        addParam(boolParam ("hi_reset", "High Reset", false));

        addParam(boolParam ("lp_on",    "LP On", false));
        addParam(logParam  ("lp_freq",  "LP Freq", 1000.0f, 20000.0f, 18000.0f, "Hz", 0));
        addParam(logParam  ("lp_q",     "LP Q", 0.5f, 2.0f, 0.71f, "", 2));
        addParam(choiceParam("lp_slope", "LP Slope", slopes, 1));
        addParam(boolParam ("lp_reset", "LP Reset", false));

        addParam(choiceParam("an_mode",   "Analyzer", {"Off", "Pre", "Post", "Pre+Post"}, 2));
        addParam(choiceParam("an_speed",  "Response", {"Fast", "Medium", "Slow"}, 1));
        addParam(boolParam ("an_hold",    "Peak Hold", false));
        addParam(boolParam ("an_freeze",  "Freeze", false));
        addParam(choiceParam("an_range",  "Range", {"36 dB", "48 dB", "60 dB", "90 dB"}, 2));

        // Display (plugin-written; automatable on purpose, see the header comment) ----------------
        addParam(floatParam("m_in_l",  "In L",  0.0f, 1.0f, 0.0f));
        addParam(floatParam("m_in_r",  "In R",  0.0f, 1.0f, 0.0f));
        addParam(floatParam("m_out_l", "Out L", 0.0f, 1.0f, 0.0f));
        addParam(floatParam("m_out_r", "Out R", 0.0f, 1.0f, 0.0f));
        addParam(floatParam("m_gr",    "Comp GR", 0.0f, 1.0f, 0.0f));
        const std::vector<std::string> modules(kModuleNames, kModuleNames + kNumSlots);
        addParam(choiceParam("slot1", "Slot 1", modules, 0));
        addParam(choiceParam("slot2", "Slot 2", modules, 1));
        addParam(choiceParam("slot3", "Slot 3", modules, 2));
        addParam(choiceParam("slot4", "Slot 4", modules, 3));
        addParam(choiceParam("slot5", "Slot 5", modules, 4));
        addParam(boolParam("swap12", "Swap 1-2", false));
        addParam(boolParam("swap23", "Swap 2-3", false));
        addParam(boolParam("swap34", "Swap 3-4", false));
        addParam(boolParam("swap45", "Swap 4-5", false));
        addParam(boolParam("modified", "Modified", false));

        if (numParams() != kNumParams) mpc::log("DrumLab: parameter count mismatch (%d vs %d)", numParams(), kNumParams);

        addPrograms();
    }

    ~DrumLab() override
    {
        stopNotifier_.store(true);
        if (notifier_.joinable()) notifier_.join();
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        sampleRate_ = (float)sampleRate;
        inGain_.setTime(15.0f, sampleRate);
        outGain_.setTime(15.0f, sampleRate);
        mix_.setTime(15.0f, (float)sampleRate);
        bypass_.setTime(10.0f, (float)sampleRate);
        sat_.prepare(sampleRate_);
        comp_.prepare(sampleRate_);
        eq_.prepare(sampleRate_);
        reset();
        if (!notifier_.joinable())   // UI thread; runs until the plugin is closed
            notifier_ = std::thread([this] { notifierLoop(); });
    }

    void reset() override
    {
        inGain_.snap(dbToGainRounded(get(kInput)));
        outGain_.snap(dbToGainRounded(get(kOutput)));
        mix_.snap(get(kMix) * 0.01f);
        bypass_.snap(getBool(kBypass) ? 1.0f : 0.0f);
        for (PeakMeter& m : meters_) m = PeakMeter();
        for (dl::ShortDelay& d : dryDelay_) { d.delay = kLatency; d.reset(); }
        sat_.snapTo(satParams());
        comp_.snapTo(compParams());
        eq_.snapTo(eqParams());
        // Momentary buttons are edge-triggered: remember where they are, so restored values are not taps.
        for (int k = 0; k < kNumSlots - 1; ++k) lastSwap_[k] = getBool(kSwap12 + k);
        for (int k = 0; k < kNumBandResets; ++k) lastReset_[k] = getBool(kBandResets[k].button);
        pendingSwaps_ = pendingResets_ = 0;
        mirrorOrder();
        for (auto& v : lastSent_) v.store(-1.0f);   // report every display value again
        // reset() follows every preset pick and project load: report every user parameter so the MPC's
        // knobs show the loaded values (the MPC does not re-read them by itself).
        for (int i = 0; i <= kLastPresetParam; ++i) if (!isMomentary(i)) markDirty(i);
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const int n = ctx.numFrames;
        if (ctx.numOutputs < 2 || ctx.numInputs < 2 || ctx.inputs == nullptr) return;

        handleButtons();
        mirrorOrder();

        inGain_.setTarget(dbToGainRounded(get(kInput)));
        outGain_.setTarget(dbToGainRounded(get(kOutput)));
        mix_.target = get(kMix) * 0.01f;
        bypass_.target = getBool(kBypass) ? 1.0f : 0.0f;
        sat_.set(satParams());
        comp_.set(compParams());
        eq_.set(eqParams());

        int perm[kNumSlots];
        decodeOrder(getInt(kOrder), perm);

        float peakIn[2] = {0.0f, 0.0f}, peakOut[2] = {0.0f, 0.0f};
        float maxGr = 0.0f;
        for (int i0 = 0; i0 < n; i0 += kMaxChunk)
        {
            const int m = (n - i0) < kMaxChunk ? (n - i0) : kMaxChunk;
            const float* inL = ctx.inputs[0] + i0;
            const float* inR = ctx.inputs[1] + i0;
            // Wet path into scratch, with input gain; dry path delayed by the plugin latency.
            for (int i = 0; i < m; ++i)
            {
                const float l = inL[i], r = inR[i];          // read before any write (in-place buffers)
                peakIn[0] = std::fmax(peakIn[0], std::fabs(l));
                peakIn[1] = std::fmax(peakIn[1], std::fabs(r));
                const float g = inGain_.process();
                wetL_[i] = l * g; wetR_[i] = r * g;
                dryL_[i] = dryDelay_[0].process(l);
                dryR_[i] = dryDelay_[1].process(r);
            }
            for (int s = 0; s < kNumSlots; ++s)
            {
                switch (perm[s])
                {
                    case kSat:  sat_.process(wetL_, wetR_, m); break;
                    case kComp: comp_.process(wetL_, wetR_, m); if (comp_.lastGrDb() > maxGr) maxGr = comp_.lastGrDb(); break;
                    case kEq:   eq_.process(wetL_, wetR_, m); break;
                    default: break;                               // DUST, LO-FI: Milestone 3
                }
            }
            float* outL = ctx.outputs[0] + i0;
            float* outR = ctx.outputs[1] + i0;
            for (int i = 0; i < m; ++i)
            {
                const float outG = outGain_.process();
                const float mix = mix_.next();
                const float byp = bypass_.next();
                const float dl = dryL_[i], dr = dryR_[i];
                const float al = (dl + (wetL_[i] - dl) * mix) * outG;
                const float ar = (dr + (wetR_[i] - dr) * mix) * outG;
                const float yl = al + (dl - al) * byp;            // bypass = the (latency-aligned) input
                const float yr = ar + (dr - ar) * byp;
                outL[i] = yl; outR[i] = yr;
                peakOut[0] = std::fmax(peakOut[0], std::fabs(yl));
                peakOut[1] = std::fmax(peakOut[1], std::fabs(yr));
            }
        }

        meters_[0].update(peakIn[0], n, sampleRate_);
        meters_[1].update(peakIn[1], n, sampleRate_);
        meters_[2].update(peakOut[0], n, sampleRate_);
        meters_[3].update(peakOut[1], n, sampleRate_);
        for (int k = 0; k < 4; ++k) setNormalised(kMeterInL + k, meters_[k].normalised());
        // GR meter: instant attack, ~30 dB/s fall so short reductions stay readable.
        grShown_ = maxGr > grShown_ ? maxGr : std::fmax(maxGr, grShown_ - 30.0f * (float)n / sampleRate_);
        setNormalised(kGr, grShown_ / kGrRangeDb);
        setNormalised(kModified, isModified() ? 1.0f : 0.0f);
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        char buf[32];
        if (index >= kMeterInL && index <= kMeterOutR)
        {
            const float db = kMeterFloorDb + plain * -kMeterFloorDb;
            if (db <= kMeterFloorDb + 0.05f) std::snprintf(buf, sizeof buf, "-inf");
            else std::snprintf(buf, sizeof buf, "%.1f dB", db);
            out = buf; return true;
        }
        if (index == kGr) { std::snprintf(buf, sizeof buf, "%.1f dB", plain * kGrRangeDb); out = buf; return true; }
        if (index == kOrder)
        {
            int perm[kNumSlots]; decodeOrder((int)std::lround(plain), perm);
            out.clear();
            for (int s = 0; s < kNumSlots; ++s) { if (s) out += "-"; out += kModuleShort[perm[s]]; }
            return true;
        }
        if (index == kCompRatio) { std::snprintf(buf, sizeof buf, "%.1f:1", plain); out = buf; return true; }
        const mpc::Param& p = param(index);
        if (p.unit == "Hz")
        {
            if (plain >= 1000.0f) std::snprintf(buf, sizeof buf, "%.2f kHz", plain * 0.001f);
            else std::snprintf(buf, sizeof buf, "%.0f Hz", plain);
            out = buf; return true;
        }
        // The MPC shows value text without the unit label, so put the unit in the text.
        if (!p.unit.empty()) { out = p.display(plain) + " " + p.unit; return true; }
        return false;
    }

private:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name           = "Drum Lab";
        info.vendor         = "dBerg Beats";   // must match plugin.json "manufacturer"
        info.uniqueId       = MPC_FOURCC(kUid[0], kUid[1], kUid[2], kUid[3]);   // must match plugin.json "uid"
        info.version        = 1000;
        info.isInstrument   = false;
        info.numInputs      = 2;
        info.numOutputs     = 2;
        info.latencySamples = kLatency;
        info.tailSamples    = 1;
        return info;
    }

    static constexpr char kUid[5] = "DJe7";

    // ----- parameter -> module settings ---------------------------------------------------------
    dl::SatStageParams stage(int on, int type, int drive, int tone, int trim, int mix, float amount) const
    {
        dl::SatStageParams s;
        s.on = getBool(on);
        s.type = getInt(type);
        const float d = get(drive);
        // Amount macro: 0 % = no drive, 50 % = as set, 100 % = +12 dB.
        s.driveDb = amount < 0.5f ? d * (amount / 0.5f) : d + (amount - 0.5f) * 24.0f;
        s.tone = get(tone) * 0.01f;
        s.trimDb = get(trim);
        s.mix = get(mix) * 0.01f;
        return s;
    }
    dl::SatParams satParams() const
    {
        dl::SatParams p;
        const float amount = get(kSatAmount) * 0.01f;
        p.on = getBool(kSatOn);
        p.parallel = getInt(kSatRoute) == 1;
        p.oversample = getInt(kSatOs) == 1;
        p.balance = get(kSatBalance) * 0.01f;
        p.mix = get(kSatMix) * 0.01f;
        p.a = stage(kSatAOn, kSatAType, kSatADrive, kSatATone, kSatATrim, kSatAMix, amount);
        p.b = stage(kSatBOn, kSatBType, kSatBDrive, kSatBTone, kSatBTrim, kSatBMix, amount);
        return p;
    }
    dl::CompParams compParams() const
    {
        dl::CompParams p;
        p.on = getBool(kCompOn);
        p.amount = get(kCompAmount) * 0.01f;
        p.mode = getInt(kCompMode);
        p.analog = getInt(kCompChar) == 1;
        p.threshDb = get(kCompThresh);
        p.ratio = get(kCompRatio);
        p.attackMs = get(kCompAttack);
        p.releaseMs = get(kCompRelease);
        p.autoRelease = getBool(kCompAutoRel);
        p.kneeDb = get(kCompKnee);
        p.makeupDb = get(kCompMakeup);
        p.autoMakeup = getBool(kCompAutoMk);
        p.scHpfHz = get(kCompScHpf);
        p.link = get(kCompLink) * 0.01f;
        p.mix = get(kCompMix) * 0.01f;
        return p;
    }
    dl::EqParams eqParams() const
    {
        static const int kSections[3] = {1, 2, 4};
        dl::EqParams p;
        p.on = getBool(kEqOn);
        p.depth = get(kEqDepth) * 0.01f;
        auto& b = p.band;
        b[dl::kHP] = {getBool(kHpOn), dl::kShapeHP, get(kHpFreq), 0.0f, get(kHpQ), kSections[getInt(kHpSlope)]};
        b[dl::kLow] = {getBool(kLoOn), getInt(kLoType) == 0 ? dl::kShapeLowShelf : dl::kShapeBell, get(kLoFreq), get(kLoGain), get(kLoQ), 1};
        b[dl::kLowMid] = {getBool(kLmOn), dl::kShapeBell, get(kLmFreq), get(kLmGain), get(kLmQ), 1};
        b[dl::kHighMid] = {getBool(kHmOn), dl::kShapeBell, get(kHmFreq), get(kHmGain), get(kHmQ), 1};
        b[dl::kHigh] = {getBool(kHiOn), getInt(kHiType) == 0 ? dl::kShapeHighShelf : dl::kShapeBell, get(kHiFreq), get(kHiGain), get(kHiQ), 1};
        b[dl::kLP] = {getBool(kLpOn), dl::kShapeLP, get(kLpFreq), 0.0f, get(kLpQ), kSections[getInt(kLpSlope)]};
        return p;
    }

    // ----- programs ------------------------------------------------------------------------------
    // Built from the defaults plus a few overrides by id, so a program never depends on index
    // arithmetic. Milestone 6 brings the full factory library; these are for testing M2.
    void addPrograms()
    {
        struct Def { const char* name; std::map<std::string, float> set; };
        const Def defs[] = {
            {"Init", {}},
            {"Clean Drum Glue", {{"comp_on", 1}, {"comp_mode", 0}, {"comp_thresh", -18}, {"comp_ratio", 2}, {"comp_attack", 30},
                                 {"comp_release", 120}, {"comp_autorel", 1}, {"comp_automk", 1}, {"comp_schpf", 90}}},
            {"Parallel Smash", {{"comp_on", 1}, {"comp_mode", 2}, {"comp_thresh", -30}, {"comp_ratio", 10}, {"comp_attack", 2},
                                {"comp_release", 80}, {"comp_automk", 1}, {"comp_mix", 40}, {"comp_char", 1}}},
            {"Tape Warmth", {{"sat_on", 1}, {"sat_a_type", 0}, {"sat_a_drive", 9}, {"sat_a_tone", -20}, {"eq_on", 1},
                             {"lo_gain", 1.5f}, {"hi_gain", -1.5f}, {"hp_on", 1}, {"hp_freq", 28}}},
        };
        for (const Def& d : defs)
        {
            std::vector<float> v((size_t)kLastPresetParam + 1);
            for (int i = 0; i <= kLastPresetParam; ++i)
            {
                const mpc::Param& p = param(i);
                auto it = d.set.find(p.id);
                v[(size_t)i] = it != d.set.end() ? it->second : p.def;
            }
            programValues_.push_back(v);
            addProgram(d.name, v);
        }
    }

    bool isModified() const
    {
        const int pr = currentProgram();
        if (pr < 0 || pr >= (int)programValues_.size()) return false;
        const std::vector<float>& v = programValues_[(size_t)pr];
        for (int i = 0; i <= kLastPresetParam; ++i)
        {
            if (isMomentary(i)) continue;
            const mpc::Param& p = param(i);
            const float tol = 0.001f * (p.max - p.min);
            if (std::fabs(get(i) - v[(size_t)i]) > (tol > 0.0f ? tol : 0.001f)) return true;
        }
        return false;
    }

    // ----- swap and reset buttons ----------------------------------------------------------------
    // A tap flips the button; any flip is one action. The action runs one block later, so a flip
    // caused by a preset or project load (which resets the edge detector in reset()) is never acted on.
    void handleButtons()
    {
        for (int k = 0; k < kNumSlots - 1; ++k)
            if (pendingSwaps_ & (1u << k))
            {
                int perm[kNumSlots];
                decodeOrder(getInt(kOrder), perm);
                const int t = perm[k]; perm[k] = perm[k + 1]; perm[k + 1] = t;
                set(kOrder, (float)encodeOrder(perm));
                markDirty(kOrder);
                // M4: the chain will fade out, swap and fade in here (~10 ms).
            }
        for (int k = 0; k < kNumBandResets; ++k)
            if (pendingResets_ & (1u << k))
            {
                const BandReset& r = kBandResets[k];
                for (int i = r.first; i <= r.last; ++i) { set(i, param(i).def); markDirty(i); }
            }
        pendingSwaps_ = pendingResets_ = 0;
        for (int k = 0; k < kNumSlots - 1; ++k)
        {
            const bool now = getBool(kSwap12 + k);
            if (now != lastSwap_[k]) { lastSwap_[k] = now; pendingSwaps_ |= 1u << k; }
        }
        for (int k = 0; k < kNumBandResets; ++k)
        {
            const bool now = getBool(kBandResets[k].button);
            if (now != lastReset_[k]) { lastReset_[k] = now; pendingResets_ |= 1u << k; }
        }
    }

    void mirrorOrder()
    {
        int perm[kNumSlots];
        decodeOrder(getInt(kOrder), perm);
        for (int s = 0; s < kNumSlots; ++s) set(kSlot1 + s, (float)perm[s]);
    }

    // ----- screen notification ----------------------------------------------------------------
    static constexpr int kNotifyList[] = {kMeterInL, kMeterInR, kMeterOutL, kMeterOutR, kGr,
                                          kSlot1, kSlot2, kSlot3, kSlot4, kSlot5, kModified};
    static constexpr int kNumNotify = (int)(sizeof(kNotifyList) / sizeof(kNotifyList[0]));

    void markDirty(int i) { dirty_[i >> 5].fetch_or(1u << (i & 31), std::memory_order_relaxed); }

    void sendChangedValues()
    {
        for (int j = 0; j < kNumNotify; ++j)
        {
            const int p = kNotifyList[j];
            const float v = getNormalised(p);
            if (std::fabs(v - lastSent_[j].load(std::memory_order_relaxed)) < 1.0e-4f) continue;
            lastSent_[j].store(v, std::memory_order_relaxed);
            notifyHostParameterChanged(p);
        }
        for (int w = 0; w < 3; ++w)
        {
            uint32_t bits = dirty_[w].exchange(0, std::memory_order_relaxed);
            while (bits)
            {
                const int b = __builtin_ctz(bits);
                bits &= bits - 1;
                notifyHostParameterChanged(w * 32 + b);
            }
        }
    }

    void notifierLoop()
    {
        const auto period = std::chrono::microseconds((int)(1.0e6f / kNotifyRateHz));
        while (!stopNotifier_.load())
        {
            std::this_thread::sleep_for(period);
            if (!stopNotifier_.load()) sendChangedValues();
        }
    }

    // ----- state ----------------------------------------------------------------------------------
    mpc::dsp::Smoother inGain_, outGain_;
    dl::Fade mix_, bypass_;   // linear ramps reach their target exactly (bit-exact bypass)
    dl::SatModule sat_;
    dl::CompModule comp_;
    dl::EqModule eq_;
    dl::ShortDelay dryDelay_[2];
    float wetL_[kMaxChunk], wetR_[kMaxChunk], dryL_[kMaxChunk], dryR_[kMaxChunk];

    std::vector<std::vector<float>> programValues_;
    bool lastSwap_[kNumSlots - 1] = {};
    bool lastReset_[kNumBandResets] = {};
    uint32_t pendingSwaps_ = 0, pendingResets_ = 0;

    PeakMeter meters_[4];
    float grShown_ = 0.0f;
    float sampleRate_ = 44100.0f;

    std::atomic<float> lastSent_[kNumNotify];
    std::atomic<uint32_t> dirty_[3] = {};
    std::atomic<bool> stopNotifier_{false};
    std::thread notifier_;
};

MPC_PLUGIN_ENTRY(DrumLab)
