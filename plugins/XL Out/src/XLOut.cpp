// XLOut.cpp - dBerg XL Out: one knob, more or less late-90s 16-bit MPC output stage.
//
// SPDX-License-Identifier: MIT
//
// Made for the master out of an MPC Live II: the newer MPCs are clean and transparent,
// this adds the raw, up-front, punchy colour people describe from the old 16-bit MPCs.
// It is an approximation by ear and by description, not a measurement of any unit.
//
// One knob, XL (0-100), moves everything together:
//   - Punch:     a low bump around 110 Hz before the clipper, so kicks and bass push into it
//   - Presence:  a small lift around 2.8 kHz, for up-front snares and horns
//   - Converter: clean below a knee, soft above it, plus a touch of even harmonics (warmth).
//                One stage for the whole mix, so it breaks up most when lows and highs hit
//                at the same time, the way people describe the old unit doing
//   - Rolloff:   the top end softens from 22 kHz down to about 18 kHz
//   - Parallel:  up to 30 % of the untouched signal stays underneath, so transients survive
//   - Level:     about +1 dB at XL 100
// v1.1: much less squash and less top-end loss than v1.0 (see README for the numbers).
// At XL 0 the plugin is a clean pass-through.
//
// Parameters (never reorder; append new ones at the end):
//   0 Volume  output trim (hidden; parameter 0 is nudged by the host on load)
//   1 XL      0 = clean, 100 = full XL

#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/biquad.h"
#include "dsp/onepole.h"
#include "dsp/smoother.h"

#include <cmath>

using namespace mpc::dsp;

class XLOut : public mpc::Plugin
{
public:
    enum Params { kVolume, kXL, kNumParams };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "XL Out";
        i.vendor = "dBerg Beats";
        i.uniqueId = MPC_FOURCC('D', 'u', 'I', 'y');   // == "uid" in plugin.json
        i.version = 1100;
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        i.tailSamples = 0;
        return i;
    }

    XLOut() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        addParam(floatParam("vol", "Volume", -12.0f, 6.0f, 0.0f, "dB", 1));
        addParam(floatParam("xl",  "XL",       0.0f, 100.0f, 50.0f, "%", 0));
        if (numParams() != kNumParams) mpc::log("XLOut: parameter count mismatch");

        addProgram("XL",        { 0.0f,  50.0f });   // first program: what loads
        addProgram("A Bit XL",  { 0.0f,  25.0f });
        addProgram("Very XL",   { 0.0f,  80.0f });
        addProgram("Max XL",    { 0.0f, 100.0f });
        addProgram("No XL",     { 0.0f,   0.0f });
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        sr_ = sampleRate;
        xl_.setTime(40.0f, sampleRate);
        volume_.setTime(20.0f, sampleRate);
        dcL_.setCutoff(8.0f, sampleRate); dcR_.setCutoff(8.0f, sampleRate);
        reset();
    }

    void reset() override
    {
        punch_.reset(); presence_.reset(); rolloff_.reset();
        dcL_.reset(); dcR_.reset();
        xl_.snap(get(kXL) * 0.01f);
        volume_.snap(dbToGain(get(kVolume)));
        lastA_ = -1.0f;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        xl_.setTarget(get(kXL) * 0.01f);
        volume_.setTarget(dbToGain(get(kVolume)));

        // EQ follows the knob once per block (the knob is smoothed, so steps are tiny).
        const float aBlock = xl_.value();
        if (std::fabs(aBlock - lastA_) > 0.002f)
        {
            lastA_ = aBlock;
            punch_.setCoeffs(BiquadCoeffs::peak(sr_, 110.0f, 0.8f, 3.0f * aBlock));
            presence_.setCoeffs(BiquadCoeffs::peak(sr_, 2800.0f, 0.9f, 1.5f * aBlock));
            const float lpHz = std::min(22000.0f - 4000.0f * aBlock, 0.45f * (float)sr_);   // 22 -> 18 kHz
            rolloff_.setCoeffs(BiquadCoeffs::lowpass(sr_, lpHz, 0.707f));
        }

        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : ctx.inputs[0];
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];

        for (int i = 0; i < ctx.numFrames; ++i)
        {
            const float a = xl_.process();
            const float vol = volume_.process();
            const float dryL = inL[i], dryR = inR[i];

            float l = dryL, r = dryR;
            punch_.process(l, r);
            presence_.process(l, r);

            // Converter: linear below the knee, soft above it, so only the loudest peaks are
            // rounded off and the groove keeps its dynamics. A small square term adds the
            // even harmonics (warmth) without squashing anything.
            const float drive = 1.0f + 0.6f * a;            // up to +4 dB into the knee
            const float warm = 0.08f * a;
            l = softKnee(l * drive); r = softKnee(r * drive);
            l = (l + warm * l * l) / drive; r = (r + warm * r * r) / drive;
            l = dcL_.process(l); r = dcR_.process(r);

            rolloff_.process(l, r);

            // Keep some of the untouched signal underneath (parallel blend), so transients
            // and the very top end come through even at XL 100.
            const float par = 0.30f * a;
            l = l * (1.0f - par) + dryL * par;
            r = r * (1.0f - par) + dryR * par;

            const float makeup = 1.0f + 0.12f * a;          // about +1 dB at XL 100
            l *= makeup; r *= makeup;

            // Fade in over the first 10 % of the knob, so XL 0 is a true clean pass-through.
            const float w = std::min(1.0f, a * 10.0f);
            outL[i] = sanitize((dryL + (l - dryL) * w) * vol);
            outR[i] = sanitize((dryR + (r - dryR) * w) * vol);
        }
    }

private:
    // Unity below 0.7, then a tanh shoulder that never exceeds 1.0.
    static inline float softKnee(float x)
    {
        const float t = 0.7f, ax = std::fabs(x);
        if (ax <= t) return x;
        const float y = t + (1.0f - t) * fastTanh((ax - t) / (1.0f - t));
        return x < 0.0f ? -y : y;
    }

    double sr_ = 44100.0;
    float lastA_ = -1.0f;
    StereoBiquad punch_, presence_, rolloff_;
    OnePoleHP dcL_, dcR_;
    Smoother xl_, volume_;
};

MPC_PLUGIN_ENTRY(XLOut)
