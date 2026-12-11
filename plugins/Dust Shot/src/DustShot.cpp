// DustShot.cpp - dBerg Dust Shot: drive, reverb, bit crush and filter in one insert.
//
// SPDX-License-Identifier: MIT
//
// Made for horn stabs that you echo out by hand (16 Levels / velocity repeats): every hit
// comes out sounding like it was sampled off a dusty record, room tail and all.
//
// Order matters, it is the "record, then sampler" order:
//
//   in -> Drive (tape/console push) -> Reverb (the room on the record)
//      -> Swirl (worn-tape wobble) -> Sampler (Model + Bits + Rate; the room tail gets crunchy too)
//      -> Tone (DJ filter: left = darker, right = thinner) -> Mix with dry -> Volume
//
// MPC Sample knobs: Model / Tone / Verb, SHIFT: Drive / Room / Swirl. (Mix is on the Live II page.)
//
// Parameters (never reorder; append new ones at the end):
//   0 Volume  output level (hidden; parameter 0 is nudged by the host on load)
//   1 Model   (v1.4, replaces Crush) a sampler to imitate. Picking one sets Bits and Rate to that
//             machine's spec (and moves those knobs), and adds its colour: output filter, input
//             drive, and for the MPC60 its non-linear 12-bit. Tweak Bits/Rate afterwards freely.
//   2 Tone    -100..+100. Below 0: low-pass 20 kHz -> 300 Hz. Above 0: high-pass 20 Hz -> 2.5 kHz.
//   3 Verb    how much room
//   4 Drive   saturation before everything, level-compensated
//   5 Room    (v1.3, was "Size") a named space: Closet, Basement, Studio, Hall, Church, Cathedral.
//             Each sets the room's size, decay, darkness and pre-delay together.
//   6 Mix     dry/processed
//   7 Swirl   (v1.1) worn-tape wobble and chorus-like phasing on the horn and its room
//   8 Bits    (v1.2) bit depth 16 -> 4
//   9 Rate    (v1.2) sample rate 44.1 -> 4 kHz

#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/svf.h"
#include "dsp/smoother.h"
#include "dsp/delay_line.h"
#include "dsp/lfo.h"

#include <cmath>
#include <vector>

using namespace mpc::dsp;

namespace {

// Freeverb-style building blocks. Buffers are sized once in prepare().
struct Comb
{
    std::vector<float> buf; int idx = 0; float store = 0.0f;
    int len = 1;
    void prepare(int maxLen) { buf.assign((size_t)(maxLen < 1 ? 1 : maxLen), 0.0f); len = (int)buf.size(); idx = 0; store = 0.0f; }
    void setLength(int n) { len = n < 1 ? 1 : (n > (int)buf.size() ? (int)buf.size() : n); if (idx >= len) idx = 0; }
    void reset() { std::fill(buf.begin(), buf.end(), 0.0f); store = 0.0f; }
    inline float process(float x, float feedback, float damp)
    {
        float y = buf[(size_t)idx];
        store = flushDenormal(y * (1.0f - damp) + store * damp);
        buf[(size_t)idx] = x + store * feedback;
        if (++idx >= len) idx = 0;
        return y;
    }
};

struct Allpass
{
    std::vector<float> buf; int idx = 0;
    void prepare(int len) { buf.assign((size_t)(len < 1 ? 1 : len), 0.0f); idx = 0; }
    void reset() { std::fill(buf.begin(), buf.end(), 0.0f); }
    inline float process(float x)
    {
        float b = buf[(size_t)idx];
        float y = b - x;
        buf[(size_t)idx] = flushDenormal(x + b * 0.5f);
        if (++idx >= (int)buf.size()) idx = 0;
        return y;
    }
};

} // namespace

class DustShot : public mpc::Plugin
{
public:
    enum Params { kVolume, kModel, kTone, kVerb, kDrive, kSize, kMix, kSwirl, kBits, kRate, kNumParams };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Dust Shot";
        i.vendor = "dBerg Beats";
        i.uniqueId = MPC_FOURCC('D', 'Q', 'x', 'c');   // == "uid" in plugin.json
        i.version = 1400;
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        i.tailSamples = 0;
        return i;
    }

    DustShot() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        addParam(floatParam("vol",   "Volume", -24.0f,   6.0f,   0.0f, "dB", 1));
        addParam(choiceParam("model", "Model", {"Clean", "MPC60", "SP-1200", "S950", "MPC3000", "MPC2000XL", "ASR-10", "8-Bit"}, 0));
        addParam(floatParam("tone",  "Tone",  -100.0f, 100.0f, -25.0f, "",  0));
        addParam(floatParam("verb",  "Verb",     0.0f, 100.0f,  30.0f, "%", 0));
        addParam(floatParam("drive", "Drive",    0.0f, 100.0f,  30.0f, "%", 0));
        addParam(choiceParam("size", "Room", {"Closet", "Basement", "Studio", "Hall", "Church", "Cathedral"}, 1));
        addParam(floatParam("mix",   "Mix",      0.0f, 100.0f, 100.0f, "%", 0));
        addParam(floatParam("swirl", "Swirl",    0.0f, 100.0f,  65.0f, "%", 0));
        addParam(floatParam("bits",  "Bits",     4.0f,  16.0f,  16.0f, "bit", 0));
        addParam(floatParam("rate",  "Rate",     4.0f,  44.1f,  44.1f, "kHz", 1));
        if (numParams() != kNumParams) mpc::log("DustShot: parameter count mismatch");

        // Program 0 is what the MPC Sample loads.
        // Order: Volume, Model, Tone, Verb, Drive, Room, Mix, Swirl, Bits, Rate.
        // Model: 0 Clean, 1 MPC60, 2 SP-1200, 3 S950, 4 MPC3000, 5 MPC2000XL, 6 ASR-10, 7 8-Bit.
        // Room: 0 Closet, 1 Basement, 2 Studio, 3 Hall, 4 Church, 5 Cathedral.
        //                              Vol  Model Tone   Verb   Drive  Room Mix     Swirl  Bits   Rate
        addProgram("Midnight Jazz",    { 0.0f, 4, -45.0f, 45.0f, 15.0f, 3, 100.0f, 35.0f, 16.0f, 44.1f });   // MPC Sample default: smoky, dark MPC3000 hall
        addProgram("Basement Crunch",  { 0.0f, 7, -45.0f, 45.0f, 55.0f, 1, 100.0f, 65.0f,  8.0f, 10.4f });
        addProgram("92 Flava",         { 0.0f, 1, -15.0f, 20.0f, 45.0f, 1, 100.0f, 15.0f, 12.0f, 40.0f });   // punchy MPC60, small room
        addProgram("Crate Diggin'",    { 0.0f, 3, -35.0f, 30.0f, 30.0f, 2, 100.0f, 35.0f, 12.0f, 32.0f });   // grainy S950, worn
        addProgram("Dusty Horns",      { 0.0f, 2, -35.0f, 55.0f, 40.0f, 4, 100.0f, 70.0f, 12.0f, 26.04f });  // horns: dusty, swirly, blooming church
        addProgram("12-Bit Soul",      { 0.0f, 1, -25.0f, 40.0f, 25.0f, 3, 100.0f, 40.0f, 12.0f, 40.0f });   // warm MPC60 hall for soul chops
        addProgram("SP Grit",          { 0.0f, 2, -35.0f, 15.0f, 45.0f, 0, 100.0f,  0.0f, 12.0f, 26.04f });  // dry and gritty, drums
        addProgram("Dirty Vinyl",      { 0.0f, 3, -50.0f, 25.0f, 55.0f, 0, 100.0f, 45.0f, 12.0f, 22.0f });   // muffled, warped, 22 kHz
        addProgram("Tunnel Vision",    { 0.0f, 2, -65.0f, 60.0f, 35.0f, 4, 100.0f, 55.0f, 12.0f, 26.04f });  // through the wall, long and dark
        addProgram("Ghost Chops",      { 0.0f, 5,  45.0f, 65.0f, 15.0f, 5, 100.0f, 60.0f, 16.0f, 44.1f });   // thin, airy, cathedral
        addProgram("Golden Era",       { 0.0f, 2, -30.0f, 45.0f, 35.0f, 3, 100.0f, 50.0f, 12.0f, 26.04f });  // horns: SP-1200 bloom in a hall
        addProgram("Straight Off Wax", { 0.0f, 4, -10.0f, 15.0f, 20.0f, 2, 100.0f, 20.0f, 16.0f, 44.1f });   // subtle, just off the record
        addProgram("Dust Shot",        { 0.0f, 2, -25.0f, 30.0f, 30.0f, 2, 100.0f, 20.0f, 12.0f, 26.04f });
        addProgram("MPC60 Basement",   { 0.0f, 1, -40.0f, 45.0f, 25.0f, 1, 100.0f, 25.0f, 12.0f, 40.0f });
        addProgram("S950 Room",        { 0.0f, 3, -30.0f, 40.0f, 25.0f, 2, 100.0f, 30.0f, 12.0f, 32.0f });
        addProgram("Thin & Wet",       { 0.0f, 1,  35.0f, 50.0f, 20.0f, 3, 100.0f, 40.0f, 12.0f, 40.0f });
        addProgram("Big Hall Horn",    { 0.0f, 4, -15.0f, 55.0f, 20.0f, 3, 100.0f, 35.0f, 16.0f, 44.1f });
        addProgram("8-Bit Smash",      { 0.0f, 7, -30.0f, 20.0f, 60.0f, 0, 100.0f,  0.0f,  8.0f, 11.0f });
        addProgram("Seasick Tape",     { 0.0f, 6, -35.0f, 40.0f, 40.0f, 2, 100.0f, 90.0f, 16.0f, 44.1f });
        addProgram("Cathedral Horn",   { 0.0f, 5, -30.0f, 50.0f, 35.0f, 5, 100.0f, 55.0f, 16.0f, 44.1f });
        addProgram("Clean Room",       { 0.0f, 0,   0.0f, 35.0f,  0.0f, 2, 100.0f,  0.0f, 16.0f, 44.1f });
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        const double s = sampleRate / 44100.0;
        static const int kApTune[4]   = { 556, 441, 341, 225 };
        const int spread = (int)(23 * s);
        for (int c = 0; c < 8; ++c)
        {
            combL_[c].prepare((int)(kCombTune[c] * s * 1.6) + 2);            // room for Cathedral
            combR_[c].prepare((int)(kCombTune[c] * s * 1.6) + spread + 2);
        }
        for (int a = 0; a < 4; ++a)
        {
            apL_[a].prepare((int)(kApTune[a] * s));
            apR_[a].prepare((int)(kApTune[a] * s) + spread);
        }
        filtL_.setSampleRate(sampleRate); filtR_.setSampleRate(sampleRate);
        colorL_.setSampleRate(sampleRate); colorR_.setSampleRate(sampleRate);
        preL_.prepare((int)(0.05 * sampleRate) + 2);
        lastRoom_ = -1;
        swirlL_.prepare((int)(0.03 * sampleRate)); swirlR_.prepare((int)(0.03 * sampleRate));
        wow_.setSampleRate(sampleRate);  wow_.setShape(LFO::Shape::Sine);  wow_.setFrequency(0.45f);
        drift_.setSampleRate(sampleRate); drift_.setShape(LFO::Shape::Sine); drift_.setFrequency(0.13f);
        swirl_.setTime(30.0f, sampleRate);
        verb_.setTime(20.0f, sampleRate); mix_.setTime(20.0f, sampleRate);
        drive_.setTime(20.0f, sampleRate); volume_.setTime(20.0f, sampleRate);
        reset();
    }

    void reset() override
    {
        for (auto& c : combL_) c.reset();
        for (auto& c : combR_) c.reset();
        for (auto& a : apL_) a.reset();
        for (auto& a : apR_) a.reset();
        filtL_.reset(); filtR_.reset(); colorL_.reset(); colorR_.reset();
        swirlL_.reset(); swirlR_.reset(); preL_.reset(); lastRoom_ = -1; wow_.reset(0.0f); drift_.reset(0.25f);
        swirl_.snap(get(kSwirl) * 0.01f);
        verb_.snap(get(kVerb) * 0.01f); mix_.snap(get(kMix) * 0.01f);
        drive_.snap(driveAmount()); volume_.snap(dbToGain(get(kVolume)));
        holdPhase_ = 1.0f; heldL_ = heldR_ = 0.0f;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const float sr = (float)ctx.sampleRate;

        // ----- per block -------------------------------------------------------
        verb_.setTarget(get(kVerb) * 0.01f);
        mix_.setTarget(get(kMix) * 0.01f);
        drive_.setTarget(driveAmount());
        volume_.setTarget(dbToGain(get(kVolume)));
        swirl_.setTarget(get(kSwirl) * 0.01f);
        const float msS = sr * 0.001f;

        // Reverb: the named room sets size (comb lengths), decay, darkness and pre-delay.
        const Room& room = kRooms[clamp(getInt(kSize), 0, kNumRooms - 1)];
        if (getInt(kSize) != lastRoom_)
        {
            lastRoom_ = getInt(kSize);
            const double s = sr / 44100.0;
            for (int k = 0; k < 8; ++k)
            {
                combL_[k].setLength((int)(kCombTune[k] * s * room.scale));
                combR_[k].setLength((int)(kCombTune[k] * s * room.scale) + (int)(23 * s));
            }
        }
        const float roomFb = room.feedback;
        const float damp = room.damp;
        const float preDelay = std::max(1.0f, room.preDelayMs * sr * 0.001f);

        // Sampler: Bits and Rate do the crunch; the Model adds its colour.
        const Model& model = kModels[clamp(getInt(kModel), 0, kNumModels - 1)];
        const float bits = get(kBits);
        const float qStep = 2.0f / std::pow(2.0f, bits);
        const float qInv = 1.0f / qStep;
        const float effRate = get(kRate) * 1000.0f;
        const bool crushOn = bits < 15.95f || effRate < 44000.0f || model.companded;
        const float holdInc = clamp(effRate / sr, 0.0f, 1.0f);
        const bool colorOn = model.lpHz > 0.0f;
        if (colorOn) { colorL_.set(model.lpHz, 0.12f); colorR_.set(model.lpHz, 0.12f); }
        const float mDrive = model.drive, mInv = 1.0f / model.drive;
        const bool companded = model.companded;

        // Tone: DJ-style filter with a little resonance, flat in the middle.
        const float tone = get(kTone) * 0.01f;
        int toneMode = 0;                                   // 0 = off, 1 = LP, 2 = HP
        if (tone < -0.03f)
        {
            const float t = (-tone - 0.03f) / 0.97f;
            const float hz = 20000.0f * std::pow(300.0f / 20000.0f, t);
            filtL_.set(hz, 0.25f); filtR_.set(hz, 0.25f); toneMode = 1;
        }
        else if (tone > 0.03f)
        {
            const float t = (tone - 0.03f) / 0.97f;
            const float hz = 20.0f * std::pow(2500.0f / 20.0f, t);
            filtL_.set(hz, 0.25f); filtR_.set(hz, 0.25f); toneMode = 2;
        }

        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : ctx.inputs[0];
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];

        // ----- per sample -------------------------------------------------------
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            const float dryL = inL[i], dryR = inR[i];

            // 1. Drive (level-compensated so turning it up adds grit, not just volume).
            const float d = drive_.process();
            float l = fastTanh(dryL * d) / d * (1.0f + 0.25f * (d - 1.0f));
            float r = fastTanh(dryR * d) / d * (1.0f + 0.25f * (d - 1.0f));

            // 2. Reverb: the room is "on the record", before the sampler.
            const float v = verb_.process();
            if (v > 0.0001f)
            {
                preL_.write(l + r);
                const float in = preL_.readLinear(preDelay) * 0.015f * room.gain;
                float wl = 0.0f, wr = 0.0f;
                for (int k = 0; k < 8; ++k)
                {
                    wl += combL_[k].process(in, roomFb, damp);
                    wr += combR_[k].process(in, roomFb, damp);
                }
                for (int k = 0; k < 4; ++k) { wl = apL_[k].process(wl); wr = apR_[k].process(wr); }
                l += wl * v * 2.5f;
                r += wr * v * 2.5f;
            }

            // 2b. Swirl: worn-tape wobble. Two read heads drift in opposite directions and are
            //     blended with the straight signal, so the horn and its room phase and swirl
            //     left-right. Before the crush, so the swirl is "on the record".
            const float sw = swirl_.process();
            swirlL_.write(l); swirlR_.write(r);
            if (sw > 0.001f)
            {
                const float m = wow_.process() + 0.5f * drift_.process();          // -1.5 .. 1.5
                const float base = 7.0f * msS, depth = sw * 4.0f * msS;
                const float wetL = swirlL_.readLinear(base + depth * m);
                const float wetR = swirlR_.readLinear(base - depth * m);
                const float blend = 0.5f * sw;
                l = l * (1.0f - blend) + wetL * blend;
                r = r * (1.0f - blend) + wetR * blend;
            }

            // 3. Sampler: the model's input stage, then sample-and-hold to a lower rate and
            //    fewer bits, then the model's output filter.
            if (colorOn) { l = fastTanh(l * mDrive) * mInv; r = fastTanh(r * mDrive) * mInv; }
            if (crushOn)
            {
                holdPhase_ += holdInc;
                if (holdPhase_ >= 1.0f)
                {
                    holdPhase_ -= 1.0f;
                    heldL_ = quantize(l, qInv, qStep, companded);
                    heldR_ = quantize(r, qInv, qStep, companded);
                }
                l = heldL_; r = heldR_;
            }
            if (colorOn) { l = colorL_.process(l, SVF::Mode::Lowpass); r = colorR_.process(r, SVF::Mode::Lowpass); }

            // 4. Tone.
            if (toneMode == 1)      { l = filtL_.process(l, SVF::Mode::Lowpass);  r = filtR_.process(r, SVF::Mode::Lowpass); }
            else if (toneMode == 2) { l = filtL_.process(l, SVF::Mode::Highpass); r = filtR_.process(r, SVF::Mode::Highpass); }

            // 5. Mix and volume.
            const float m = mix_.process();
            const float vol = volume_.process();
            outL[i] = sanitize((dryL + (l - dryL) * m) * vol);
            outR[i] = sanitize((dryR + (r - dryR) * m) * vol);
        }
    }

private:
    float driveAmount() const { return 1.0f + 5.0f * get(kDrive) * 0.01f; }   // 1x .. 6x

    // Sampler models. bits/rate are the machine's spec (S950: variable 7.5-48 kHz; 32 kHz is a typical
    // setting). lpHz/drive are this plugin's approximation of each machine's output filter and
    // converter colour, not measurements. The MPC60 sampled 12-bit non-linear: finer steps on quiet
    // sounds, so its tails are cleaner than plain 12-bit.
    struct Model { float bits, rateKHz, lpHz, drive; bool companded; };
    static constexpr int kNumModels = 8;
    static constexpr Model kModels[kNumModels] = {
        { 16.0f, 44.1f,     0.0f, 1.00f, false },   // Clean
        { 12.0f, 40.0f, 15000.0f, 1.30f, true  },   // MPC60
        { 12.0f, 26.04f, 11500.0f, 1.40f, false },  // SP-1200
        { 12.0f, 32.0f, 13500.0f, 1.25f, false },   // S950
        { 16.0f, 44.1f, 18000.0f, 1.35f, false },   // MPC3000
        { 16.0f, 44.1f, 19000.0f, 1.15f, false },   // MPC2000XL
        { 16.0f, 44.1f, 17000.0f, 1.30f, false },   // ASR-10
        {  8.0f, 11.0f,  4800.0f, 1.50f, false },   // 8-Bit
    };
    static inline float quantize(float x, float qInv, float qStep, bool companded)
    {
        x = clamp(x, -1.0f, 1.0f);
        if (!companded) return std::floor(x * qInv + 0.5f) * qStep;
        // mu-law style: compress, quantize, expand
        const float mu = 255.0f, k = 1.0f / std::log(1.0f + mu);
        const float sgn = x < 0.0f ? -1.0f : 1.0f;
        float y = sgn * std::log(1.0f + mu * std::fabs(x)) * k;
        y = std::floor(y * qInv + 0.5f) * qStep;
        const float ay = std::fabs(y);
        return (y < 0.0f ? -1.0f : 1.0f) * (std::exp(ay / k) - 1.0f) / mu;
    }

    // Picking a model moves Bits and Rate to its spec. Loads apply parameters in index order,
    // so a saved project's own Bits/Rate (indices 8, 9) still win over the model's defaults.
    void parameterChanged(int index, float plain) override
    {
        if (index != kModel) return;
        const int m = clamp((int)std::lround(plain), 0, kNumModels - 1);
        if (m == lastModel_) return;
        lastModel_ = m;
        set(kBits, kModels[m].bits);
        set(kRate, kModels[m].rateKHz);
        notifyHostParameterChanged(kBits);
        notifyHostParameterChanged(kRate);
    }
    int lastModel_ = -1;
    SVF colorL_, colorR_;

    struct Room { float scale, feedback, damp, preDelayMs, gain; };
    static constexpr int kNumRooms = 6;
    static constexpr Room kRooms[kNumRooms] = {
        // scale  decay  damp  pre-ms  gain
        { 0.40f, 0.68f, 0.30f,  0.0f, 1.25f },   // Closet: tiny, boxy, short
        { 0.62f, 0.80f, 0.58f,  3.0f, 1.10f },   // Basement: small, dark, thick
        { 0.82f, 0.83f, 0.35f,  6.0f, 1.00f },   // Studio: a live room, clear
        { 1.00f, 0.89f, 0.40f, 14.0f, 0.95f },   // Hall
        { 1.30f, 0.93f, 0.48f, 24.0f, 0.85f },   // Church: long, stone, a little dark
        { 1.60f, 0.96f, 0.52f, 40.0f, 0.75f },   // Cathedral: huge, slow bloom
    };
    static constexpr int kCombTune[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
    int lastRoom_ = -1;
    mpc::dsp::DelayLine preL_;
    Comb combL_[8], combR_[8];
    Allpass apL_[4], apR_[4];
    SVF filtL_, filtR_;
    Smoother verb_, mix_, drive_, volume_, swirl_;
    DelayLine swirlL_, swirlR_;
    LFO wow_, drift_;
    float holdPhase_ = 1.0f, heldL_ = 0.0f, heldR_ = 0.0f;
};

MPC_PLUGIN_ENTRY(DustShot)
