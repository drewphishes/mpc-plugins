// dl_sat.h - Drum Lab saturation: two stages (A, B), serial or parallel, optional 2x oversampling.
//
// SPDX-License-Identifier: MIT
//
// Signal flow (per channel):
//
//   x --+--> [2x up] --> A --> B (serial) -----------------> [2x down] --> DC block --> wet
//       |                 \-> A, B in parallel, blended -/
//       +--> 15-sample delay ----------------------------------------------------------> dry
//   out = dry + (wet - dry) * mix * on
//
// The module always delays by HalfBand::kLatency (15 samples), with oversampling on or off and
// even when switched off, so the plugin's latency never changes and dry/wet paths stay aligned.
//
// Each stage: pre tilt (Tone) -> drive -> curve -> post tilt (half of Tone, inverted) ->
// loudness compensation -> trim -> stage mix. Curves:
//   Tape        head-bump low shelf (+2.5 dB at 90 Hz) into a soft tanh with a little even-order
//               asymmetry, then drive-dependent HF softening (16 kHz .. ~9 kHz)
//   Console     gentle, mostly linear until pushed, a trace of even harmonics (transformer-like)
//   Sampler     mid push (+6 dB at 1.6 kHz) into a hard clip, then an 11 kHz bandwidth limit
//   Tube        low-mid warmth (+2 dB shelf at 250 Hz) into a biased tanh (strong 2nd harmonic),
//               top rolled off from 12 kHz
//   Transistor  presence boost (+6 dB above 2.5 kHz) into an asymmetric cubic clipper, then the
//               boost taken back out: gritty, raspy upper-mid distortion with odd and even harmonics
//   Clip        plain hard clip, no filtering: the rawest and brightest
// Loudness compensation: a measured level table per curve (see updateGains), so a drive sweep stays
// within a couple of dB of the input level.

#ifndef DRUMLAB_DL_SAT_H
#define DRUMLAB_DL_SAT_H

#include "dl_util.h"
#include "dsp/biquad.h"
#include "dsp/math.h"

namespace dl {

enum SatType { kTape = 0, kConsole, kSampler, kTube, kTransistor, kClip, kNumSatTypes };

struct SatStageParams
{
    bool on = true;
    int type = kTape;
    float driveDb = 6.0f;      // after the module's Amount macro
    float tone = 0.0f;         // -1..1
    float trimDb = 0.0f;
    float mix = 1.0f;          // 0..1
};

class SatStage
{
public:
    void prepare(float rate)
    {
        rate_ = rate;
        for (int c = 0; c < 2; ++c)
        {
            pre_[c].prepare(rate, 900.0f);
            post_[c].prepare(rate, 900.0f);
        }
        fade_.setTime(5.0f, rate);
        driveCoef_ = onePole(15.0f, rate);
        setCurveFilters();
        reset();
    }
    void reset()
    {
        for (int c = 0; c < 2; ++c) { pre_[c].reset(); post_[c].reset(); resetVoicing(c); }
        fade_.snap(target_.on ? 1.0f : 0.0f);
        cur_ = target_.type;
        g_ = dbToGain(target_.driveDb);
        setCurveFilters();
    }
    void snapTo(const SatStageParams& p) { target_ = p; reset(); updateGains(); g_ = gTarget_; }

    // Call once per block.
    void set(const SatStageParams& p)
    {
        target_ = p;
        fade_.target = (p.on && p.type == cur_) ? 1.0f : 0.0f;
        updateGains();
        for (int c = 0; c < 2; ++c) { pre_[c].setTilt(p.tone, 6.0f); post_[c].setTilt(-0.5f * p.tone, 6.0f); }
    }

    bool idle() const { return fade_.value == 0.0f && fade_.target == 0.0f; }

    // One stereo sample at the stage's rate, in place.
    void process(float& l, float& r)
    {
        const float f = fade_.next();
        if (f == 0.0f)
        {
            if (cur_ != target_.type)   // faded out: switch curve, then fade back in
            {
                cur_ = target_.type;
                setCurveFilters();
                for (int c = 0; c < 2; ++c) resetVoicing(c);
                fade_.target = target_.on ? 1.0f : 0.0f;
            }
            return;
        }
        g_ += driveCoef_ * (gTarget_ - g_);
        const float w = target_.mix * f;
        l = l + (shape(0, l) - l) * w;
        r = r + (shape(1, r) - r) * w;
    }

private:
    float shape(int c, float x)
    {
        const float u = preEq_[c].process(pre_[c].process(x)) * g_;
        float y;
        switch (cur_)
        {
            case kTape:
            {
                const float t = mpc::dsp::fastTanh(u);
                y = t + 0.06f * t * t;
                break;
            }
            case kConsole:
            {
                const float t = mpc::dsp::fastTanh(0.6f * u) * (1.0f / 0.6f);
                y = t + 0.03f * t * t;
                break;
            }
            case kSampler:
                y = clampf(u, -1.0f, 1.0f) * 0.7f;
                break;
            case kTube:
            {
                // Biased tanh: tanh(u + b) - tanh(b), divided by its slope at 0 so small signals keep unity gain.
                const float kBias = 0.4f, kTb = 0.37994896f, kSlope = 1.0f / (1.0f - kTb * kTb);
                y = (mpc::dsp::fastTanh(u + kBias) - kTb) * kSlope;
                break;
            }
            case kTransistor:
            {
                // Cubic clipper, the negative side clipping 25 % earlier (slope 1 at 0 on both sides).
                auto cub = [](float v) { const float t = clampf(v, -1.5f, 1.5f); return t - (4.0f / 27.0f) * t * t * t; };
                y = u >= 0.0f ? cub(u) : 0.8f * cub(1.25f * u);
                break;
            }
            default:
                y = clampf(u, -1.0f, 1.0f);
                break;
        }
        return post_[c].process(postEq_[c].process(hf_[c].process(y))) * outGain_;
    }

    void resetVoicing(int c) { preEq_[c].reset(); postEq_[c].reset(); hf_[c].reset(); }

    void updateGains()
    {
        // Level change of each curve (dB) at drive 0, 6, 12, 18, 24 dB, measured on the drum loop in
        // tests/plugin_test.cpp with no compensation (peaks around -6 dBFS). The output is scaled by the
        // opposite, interpolated, so turning Drive changes the colour more than the loudness.
        static const float kLevel[kNumSatTypes][5] = {
            { 1.0f, 6.2f, 10.1f, 12.8f, 14.5f},   // Tape
            {-0.3f, 5.5f, 10.6f, 14.6f, 17.3f},   // Console
            {-3.3f, 2.7f,  7.3f, 10.0f, 11.8f},   // Sampler
            { 1.2f, 6.7f, 11.0f, 13.9f, 15.8f},   // Tube
            {-0.4f, 5.0f,  9.2f, 11.7f, 13.3f},   // Transistor
            {-0.2f, 5.8f, 10.4f, 13.2f, 15.0f},   // Clip
        };
        const float* t = kLevel[cur_];
        const float x = clampf(target_.driveDb, 0.0f, 36.0f) / 6.0f;   // the Amount macro can reach 36 dB
        const int i = x >= 4.0f ? 3 : (int)x;
        const float level = t[i] + (t[i + 1] - t[i]) * (x - (float)i);  // extrapolates the last segment above 24 dB
        gTarget_ = dbToGain(target_.driveDb);
        outGain_ = dbToGain(-level + target_.trimDb);
    }

    // Fixed voicing filters per curve, around the shaper (see the table at the top of the file).
    void setCurveFilters()
    {
        using C = mpc::dsp::BiquadCoeffs;
        C pre = C::identity(), post = C::identity();
        float lp = 0.45f * rate_;                         // effectively open
        switch (cur_)
        {
            case kTape:       pre = C::lowShelf(rate_, 90.0f, 0.7f, 2.5f); lp = 16000.0f - 300.0f * target_.driveDb; break;
            case kSampler:    pre = C::peak(rate_, 1600.0f, 0.7f, 6.0f); lp = 11000.0f; break;
            case kTube:       pre = C::lowShelf(rate_, 250.0f, 0.7f, 2.0f); lp = 12000.0f; break;
            case kTransistor: pre = C::highShelf(rate_, 2500.0f, 0.7f, 6.0f); post = C::highShelf(rate_, 2500.0f, 0.7f, -6.0f); break;
            default: break;
        }
        for (int c = 0; c < 2; ++c)
        {
            preEq_[c].setCoeffs(pre);
            postEq_[c].setCoeffs(post);
            hf_[c].setCutoff(lp, rate_);
        }
        updateGains();
    }

    float rate_ = 88200.0f;
    SatStageParams target_;
    int cur_ = kTape;
    Fade fade_;
    float g_ = 1.0f, gTarget_ = 1.0f, driveCoef_ = 0.01f, outGain_ = 1.0f;
    Tilt pre_[2], post_[2];
    OnePoleLP hf_[2];
    mpc::dsp::Biquad preEq_[2], postEq_[2];
};

struct SatParams
{
    bool on = false;
    bool parallel = false;
    bool oversample = true;
    float balance = 0.5f;      // parallel: 0 = A, 1 = B
    float mix = 1.0f;
    SatStageParams a, b;
};

class SatModule
{
public:
    static constexpr int kLatency = HalfBand::kLatency;

    void prepare(float sr)
    {
        sr_ = sr;
        onFade_.setTime(10.0f, sr);
        osFade_.setTime(5.0f, sr);
        for (int c = 0; c < 2; ++c) { dry_[c].delay = kLatency; wetDelay_[c].delay = kLatency; dc_[c].prepare(sr); }
        os_ = params_.oversample;
        prepareStages();
        reset();
    }
    void reset()
    {
        for (int c = 0; c < 2; ++c) { dry_[c].reset(); wetDelay_[c].reset(); dc_[c].reset(); ovs_[c].reset(); }
        a_.reset(); b_.reset();
        onFade_.snap(params_.on ? 1.0f : 0.0f);
        osFade_.snap(1.0f);
    }
    void snapTo(const SatParams& p)
    {
        params_ = p;
        if (os_ != p.oversample) { os_ = p.oversample; prepareStages(); }
        a_.snapTo(p.a); b_.snapTo(p.b);
        reset();
    }

    void set(const SatParams& p)
    {
        params_ = p;
        onFade_.target = p.on ? 1.0f : 0.0f;
        osFade_.target = p.oversample == os_ ? 1.0f : 0.0f;
        a_.set(p.a);
        b_.set(p.b);
    }

    void process(float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float xl = L[i], xr = R[i];
            const float dl = dry_[0].process(xl), dr = dry_[1].process(xr);
            const float on = onFade_.next();
            const float of = osFade_.next();
            if (of == 0.0f && os_ != params_.oversample)   // wet path faded out: switch rate
            {
                os_ = params_.oversample;
                prepareStages();
                for (int c = 0; c < 2; ++c) { ovs_[c].reset(); wetDelay_[c].reset(); dc_[c].reset(); }
                osFade_.target = 1.0f;
            }
            const float w = on * of * params_.mix;
            if (w == 0.0f && onFade_.settled())
            {
                L[i] = dl; R[i] = dr;
                continue;
            }
            float wl, wr;
            if (os_)
            {
                float l0, l1, r0, r1;
                ovs_[0].up(xl, l0, l1);
                ovs_[1].up(xr, r0, r1);
                stages(l0, r0);
                stages(l1, r1);
                wl = ovs_[0].down(l0, l1);
                wr = ovs_[1].down(r0, r1);
            }
            else
            {
                wl = xl; wr = xr;
                stages(wl, wr);
                wl = wetDelay_[0].process(wl);
                wr = wetDelay_[1].process(wr);
            }
            wl = dc_[0].process(wl);
            wr = dc_[1].process(wr);
            L[i] = dl + (wl - dl) * w;
            R[i] = dr + (wr - dr) * w;
        }
    }

private:
    void stages(float& l, float& r)
    {
        if (!params_.parallel)
        {
            a_.process(l, r);
            b_.process(l, r);
            return;
        }
        float al = l, ar = r, bl = l, br = r;
        a_.process(al, ar);
        b_.process(bl, br);
        // Both stages see the same source and stay highly correlated, so a linear (equal-gain)
        // blend keeps the level steady; an equal-power blend would add up to +3 dB in the middle.
        const float k = params_.balance;
        l = al + (bl - al) * k;
        r = ar + (br - ar) * k;
    }

    void prepareStages()
    {
        const float rate = os_ ? 2.0f * sr_ : sr_;
        a_.prepare(rate);
        b_.prepare(rate);
        a_.snapTo(params_.a);
        b_.snapTo(params_.b);
    }

    float sr_ = 44100.0f;
    SatParams params_;
    bool os_ = true;
    SatStage a_, b_;
    Fade onFade_, osFade_;
    ShortDelay dry_[2], wetDelay_[2];
    Oversampler2x ovs_[2];
    DcBlock dc_[2];
};

} // namespace dl

#endif
