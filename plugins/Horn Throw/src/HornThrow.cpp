// HornThrow.cpp - dBerg Horn Throw: Tape Throw tuned for horn stabs.
// Same engine as Tape Throw; defaults and program 0 are set for brass:
// dotted-1/8 echoes that sit behind the stab (darker, thinner), warble, and bloom in the gaps.
//
// SPDX-License-Identifier: MIT
//
// Built first for the MPC Sample (Knob FX, 3 knobs + 3 SHIFT knobs), and it runs on every
// other MPC as an insert effect too.
//
// v1.1: louder echoes, deeper wobble, stereo swirl (two heads wobbling in opposite
// directions), gentler darkening per repeat, Duck off by default.
//
// Signal path (one mono tape loop, like an old Space Echo):
//
//   in (L+R)/2 --> [+ feedback] --> delay line (time + wow/flutter) --+
//                        ^                                            |
//                        |   saturate <- low-pass <- high-pass <------+   (each repeat gets
//                        +---- x Feedback ----------------------------+    darker, thinner, fuzzier)
//                                                                     |
//                               ducker (dry level) <- 12-bit crunch <-+   (Age above 60%)
//                                        |
//   out = dry * dryGain + wet * wetGain  (Mix: dry stays full up to 50%, wet full from 50%)
//
// Parameters (never reorder; append new ones at the end):
//   0 Volume   output level. Parameter 0 is nudged by the host on load, so it is harmless here.
//   1 Time     Slap (90 ms) or a tempo-synced division from the MPC's tempo.
//   2 Feedback 0-110 %. Past 100 % the saturator holds it, so it spins out instead of exploding.
//   3 Mix      dry/wet.
//   4 Age      one knob for "how old is the tape": pulls the low-pass down and the high-pass up,
//              adds drive, and above 60 % adds SP/MPC60-style 12-bit, low sample-rate crunch to the echoes.
//   5 Wobble   wow (slow) and flutter (fast) on the tape speed; the two heads wobble in
//              opposite directions, so the echoes warble and swirl left-right.
//   6 Duck     turns the echoes down while the dry sound plays, so they bloom in the gaps.

#include "mpc_plugin.h"
#include "dsp/math.h"
#include "dsp/delay_line.h"
#include "dsp/onepole.h"
#include "dsp/smoother.h"
#include "dsp/lfo.h"
#include "dsp/tempo.h"

#include <cmath>

using namespace mpc::dsp;

class HornThrow : public mpc::Plugin
{
public:
    enum Params { kVolume, kTime, kFeedback, kMix, kAge, kWobble, kDuck, kNumParams };

    // Time choices: index 0 is a fixed slapback, the rest are beats (quarter notes).
    static constexpr int kNumTimes = 9;
    static constexpr float kSlapMs = 90.0f;

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Horn Throw";
        i.vendor = "dBerg Beats";
        i.uniqueId = MPC_FOURCC('D', 'b', 'H', 'T');   // == "uid" in plugin.json
        i.version = 1100;
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        i.tailSamples = 0;   // depends on Feedback
        return i;
    }

    HornThrow() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        addParam(floatParam ("vol",    "Volume",   -24.0f, 6.0f, 0.0f, "dB", 1));
        addParam(choiceParam("time",   "Time", {"Slap", "1/16", "1/8T", "1/8", "1/8D", "1/4T", "1/4", "1/4D", "1/2"}, 4));
        addParam(floatParam ("fb",     "Feedback", 0.0f, 110.0f, 50.0f, "%", 0));
        addParam(floatParam ("mix",    "Mix",      0.0f, 100.0f, 40.0f, "%", 0));
        addParam(floatParam ("age",    "Age",      0.0f, 100.0f, 50.0f, "%", 0));
        addParam(floatParam ("wobble", "Wobble",   0.0f, 100.0f, 50.0f, "%", 0));
        addParam(floatParam ("duck",   "Duck",     0.0f, 100.0f, 35.0f, "%", 0));
        if (numParams() != kNumParams) mpc::log("HornThrow: parameter count mismatch");

        // Program 0 is what the MPC Sample loads. Order: Volume, Time, Feedback, Mix, Age, Wobble, Duck.
        addProgram("Horn Throw",   { 0.0f, 4, 50.0f, 40.0f, 50.0f, 50.0f, 35.0f });   // MPC Sample default
        addProgram("Horn Quarter", { 0.0f, 6, 45.0f, 40.0f, 55.0f, 40.0f, 40.0f });
        addProgram("Horn Haze",    { 0.0f, 7, 65.0f, 45.0f, 70.0f, 70.0f, 30.0f });
        addProgram("Horn Slap",    { 0.0f, 0, 20.0f, 35.0f, 45.0f, 35.0f,  0.0f });
        addProgram("Horn Dub Out", { 0.0f, 4, 90.0f, 50.0f, 60.0f, 60.0f, 20.0f });
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        // The only allocation: 3 s of tape (1/2 note down to 40 bpm) plus room for wobble.
        delay_.prepare((int)(sampleRate * kMaxDelaySeconds) + 1);
        time_.setTime(150.0f, sampleRate);     // slow glide: turning Time bends the pitch like tape
        mix_.setTime(20.0f, sampleRate);
        feedback_.setTime(20.0f, sampleRate);
        volume_.setTime(20.0f, sampleRate);
        wow_.setSampleRate(sampleRate);     wow_.setShape(LFO::Shape::Sine);     wow_.setFrequency(0.55f);
        flutter_.setSampleRate(sampleRate); flutter_.setShape(LFO::Shape::Sine); flutter_.setFrequency(5.8f);
        envAttack_  = onePoleCoeff(3.0f, sampleRate);
        envRelease_ = onePoleCoeff(220.0f, sampleRate);
        reset();
    }

    void reset() override
    {
        delay_.reset();
        lpL_.reset(); lpR_.reset(); hpL_.reset(); hpR_.reset();
        wow_.reset(0.0f); flutter_.reset(0.3f);
        time_.snap(targetDelaySamples(120.0, sampleRate()));
        mix_.snap(get(kMix) * 0.01f);
        feedback_.snap(get(kFeedback) * 0.01f);
        volume_.snap(dbToGain(get(kVolume)));
        env_ = 0.0f; holdPhase_ = 1.0f; heldL_ = heldR_ = 0.0f;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const double sr = ctx.sampleRate;

        // ----- per block: parameters -> coefficients -------------------------
        time_.setTarget(targetDelaySamples(ctx.transport.bpm, sr));
        feedback_.setTarget(get(kFeedback) * 0.01f);
        mix_.setTarget(get(kMix) * 0.01f);
        volume_.setTarget(dbToGain(get(kVolume)));

        const float age = get(kAge) * 0.01f;
        const float lpHz = 12000.0f * std::pow(2200.0f / 12000.0f, age);   // 12 kHz -> 2.2 kHz
        const float hpHz =    40.0f * std::pow( 320.0f /    40.0f, age);   // 40 Hz -> 320 Hz
        lpL_.setCutoff(lpHz, sr); lpR_.setCutoff(lpHz, sr);
        hpL_.setCutoff(hpHz, sr); hpR_.setCutoff(hpHz, sr);
        const float drive = 1.0f + 1.2f * age;
        const float invDrive = 1.0f / drive;

        // Crunch: off below Age 60 %, then 16 -> 10 bits and 26 kHz -> 14 kHz sample-and-hold.
        const float crunch = clamp((age - 0.6f) / 0.4f, 0.0f, 1.0f);
        const float bits = 16.0f - 6.0f * crunch;
        const float qStep = 2.0f / std::pow(2.0f, bits);
        const float qInv = 1.0f / qStep;
        const float holdInc = clamp((26000.0f - 12000.0f * crunch) / (float)sr, 0.0f, 1.0f);

        const float wobble = get(kWobble) * 0.01f;
        const float wowDepth = wobble * msToSamples(6.0f, sr);       // about +-40 cents at full: audible warble
        const float flutterDepth = wobble * msToSamples(0.3f, sr);
        const float duck = get(kDuck) * 0.01f * 0.9f;
        const float maxDelay = (float)delay_.maxDelay() - 2.0f;

        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : ctx.inputs[0];
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];

        // ----- per sample ------------------------------------------------------
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            const float dryL = inL[i], dryR = inR[i];
            const float mono = 0.5f * (dryL + dryR);

            // Tape speed: base time plus wow and flutter. Left and right heads wobble in
            // opposite directions, so the echoes swirl across the stereo field.
            const float base = time_.process();
            const float w = wowDepth * wow_.process();
            const float fl = flutterDepth * flutter_.process();
            const float dL = clamp(base + wowDepth + flutterDepth + w + fl, 1.0f, maxDelay);
            const float dR = clamp(base + wowDepth + flutterDepth - w - fl, 1.0f, maxDelay);

            // One pass through the "tape heads": thinner, darker, saturated.
            float repL = delay_.readLinear(dL);
            float repR = delay_.readLinear(dR);
            repL = fastTanh(lpL_.process(hpL_.process(repL)) * drive) * invDrive;
            repR = fastTanh(lpR_.process(hpR_.process(repR)) * drive) * invDrive;

            // Both heads feed the loop, so the warble builds up repeat after repeat.
            delay_.write(flushDenormal(sanitize(mono + 0.6f * (repL + repR) * feedback_.process())));

            // Crunch only what you hear of the echoes; the loop itself stays clean.
            float wetL = repL, wetR = repR;
            if (crunch > 0.0f)
            {
                holdPhase_ += holdInc;
                if (holdPhase_ >= 1.0f)
                {
                    holdPhase_ -= 1.0f;
                    heldL_ = std::floor(repL * qInv + 0.5f) * qStep;
                    heldR_ = std::floor(repR * qInv + 0.5f) * qStep;
                }
                wetL = heldL_; wetR = heldR_;
            }

            // Ducker: follow the dry level, pull the echoes down under it.
            const float lvl = std::fabs(mono);
            env_ += (lvl > env_ ? envAttack_ : envRelease_) * (lvl - env_);
            env_ = flushDenormal(env_);
            const float duckGain = 1.0f - duck * clamp(env_ * 2.0f, 0.0f, 1.0f);
            wetL *= duckGain; wetR *= duckGain;

            // Mix: dry full up to 50 %, wet full from 50 %.
            const float m = mix_.process();
            const float dryGain = m < 0.5f ? 1.0f : 2.0f - 2.0f * m;
            const float wetGain = m < 0.5f ? 2.0f * m : 1.0f;
            const float vol = volume_.process();

            outL[i] = (dryL * dryGain + wetL * wetGain) * vol;
            outR[i] = (dryR * dryGain + wetR * wetGain) * vol;
        }
    }

private:
    static constexpr float kMaxDelaySeconds = 3.1f;

    float targetDelaySamples(double bpm, double sr) const
    {
        static const float kBeats[kNumTimes] = { 0.0f, 0.25f, 0.33333f, 0.5f, 0.75f, 0.66667f, 1.0f, 1.5f, 2.0f };
        const int t = clamp(getInt(kTime), 0, kNumTimes - 1);
        const float secs = (t == 0) ? kSlapMs * 0.001f : beatsToSeconds(kBeats[t], bpm);
        return clamp(secs * (float)sr, 1.0f, (float)(kMaxDelaySeconds - 0.05f) * (float)sr);
    }

    DelayLine delay_;
    OnePoleLP lpL_, lpR_;
    OnePoleHP hpL_, hpR_;
    LFO wow_, flutter_;
    Smoother time_, mix_, feedback_, volume_;
    float envAttack_ = 0.0f, envRelease_ = 0.0f, env_ = 0.0f;
    float holdPhase_ = 1.0f, heldL_ = 0.0f, heldR_ = 0.0f;
};

MPC_PLUGIN_ENTRY(HornThrow)
