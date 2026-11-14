// dl_comp.h - Drum Lab bus compressor: Glue / Punch / Smash, Clean / Analog.
//
// SPDX-License-Identifier: MIT
//
// Feed-forward, log-domain. Per channel:
//
//   x --> SC high-pass (detector only) --> level detector (dB) --+-- stereo link --> soft-knee gain
//                                                                |   computer --> attack/release
//   x ---------------------------------------------------------- * gain (+ Analog colour) --> makeup --> mix
//
// What the modes change (not just labels):
//   Glue   RMS detector (10 ms), smooth one-stage release. Auto Release: release follows the crest
//          factor (dense material -> slow, sparse hits -> fast) for cohesive, pump-free glue.
//   Punch  Peak detector (10 ms hold-release envelope), attack floor of 8 ms so the first transient passes, two-stage release
//          (fast until gain reduction has halved, then the set release) to keep kick/snare impact.
//   Smash  Fast peak detector (3 ms release), ratio at least 8:1, attack x0.25 (>= 1 ms), release x0.5. Made to
//          be blended in parallel (Comp Mix).
// Analog (independent of mode): the gain reduction gets an extra 1 ms smoothing pole (rounder
// attack), and the gain cell adds odd and even colour: ~1.3 % THD at full scale with no reduction,
// rising to ~4 % at 12 dB of reduction. It is not a separate distortion stage.
// The Amount macro moves the threshold +-12 dB around the set value (50 % = as set).
// Auto Makeup adds half of the static gain reduction a 0 dBFS signal would get.

#ifndef DRUMLAB_DL_COMP_H
#define DRUMLAB_DL_COMP_H

#include "dl_util.h"
#include "dsp/biquad.h"
#include "dsp/smoother.h"

namespace dl {

enum CompMode { kGlue = 0, kPunch, kSmash };

struct CompParams
{
    bool on = false;
    float amount = 0.5f;
    int mode = kGlue;
    bool analog = false;
    float threshDb = -12.0f, ratio = 4.0f, attackMs = 10.0f, releaseMs = 150.0f;
    bool autoRelease = false;
    float kneeDb = 6.0f, makeupDb = 0.0f;
    bool autoMakeup = false;
    float scHpfHz = 20.0f;
    float link = 1.0f, mix = 1.0f;
};

class CompModule
{
public:
    void prepare(float sr)
    {
        sr_ = sr;
        onFade_.setTime(10.0f, sr);
        rmsCoef_ = onePole(10.0f, sr);
        for (DcBlock& d : dcA_) d.prepare(sr);
        analogCoef_ = onePole(1.0f, sr);
        crestPeakRel_ = onePole(300.0f, sr);
        crestRmsCoef_ = onePole(300.0f, sr);
        makeup_.setTime(20.0f, sr);
        reset();
    }
    void reset()
    {
        for (int c = 0; c < 2; ++c) { hpf_[c].reset(); ms_[c] = 0.0f; env_[c] = 0.0f; gr_[c] = 0.0f; grA_[c] = 0.0f; grPeak_[c] = 0.0f; }
        crestPeak_ = crestMs_ = 0.0f;
        for (DcBlock& d : dcA_) d.reset();
        onFade_.snap(p_.on ? 1.0f : 0.0f);
        lastHpf_ = -1.0f;
        computeBlockValues();
        makeup_.snap(makeupLin_);
    }
    void snapTo(const CompParams& p) { p_ = p; reset(); }

    void set(const CompParams& p)
    {
        p_ = p;
        onFade_.target = p.on ? 1.0f : 0.0f;
        computeBlockValues();
        makeup_.setTarget(makeupLin_);
    }

    // Largest gain reduction (dB) of the last block, for the GR meter.
    float lastGrDb() const { return lastGr_; }

    void process(float* L, float* R, int n)
    {
        float maxGr = 0.0f;
        if (onFade_.value == 0.0f && onFade_.target == 0.0f)
        {
            lastGr_ = 0.0f;
            return;
        }
        updateAutoRelease(L, R, n);
        float* io[2] = {L, R};
        for (int i = 0; i < n; ++i)
        {
            const float on = onFade_.next();
            const float mk = makeup_.process();
            float det[2];
            for (int c = 0; c < 2; ++c)
            {
                const float s = hpf_[c].process(io[c][i]);
                if (p_.mode == kGlue)
                {
                    ms_[c] += rmsCoef_ * (s * s - ms_[c]);
                    det[c] = 3.0103f * fastLog2(ms_[c] + 1.0e-12f);            // 10*log10(ms)
                }
                else
                {
                    // Peak envelope: instant attack, short release (Punch 10 ms, Smash 3 ms), so the
                    // detector holds a waveform's peaks instead of following every zero crossing.
                    const float a = std::fabs(s);
                    env_[c] = a > env_[c] ? a : env_[c] * peakRel_;
                    det[c] = fastGainToDb(env_[c]);
                }
            }
            const float linked = det[0] > det[1] ? det[0] : det[1];
            for (int c = 0; c < 2; ++c)
            {
                const float d = det[c] + (linked - det[c]) * p_.link;
                const float target = staticGr(d);
                float& g = gr_[c];
                if (target > g)
                {
                    g += att_ * (target - g);
                    if (g > grPeak_[c]) grPeak_[c] = g;
                }
                else
                {
                    // Punch: fast release until the reduction has halved, then the set release.
                    const float rel = (p_.mode == kPunch && g > 0.5f * grPeak_[c]) ? relFast_ : rel_;
                    g += rel * (target - g);
                    if (g < 0.5f * grPeak_[c]) grPeak_[c] = g;
                }
                float grUse = g;
                if (p_.analog) { grA_[c] += analogCoef_ * (g - grA_[c]); grUse = grA_[c]; }
                if (grUse > maxGr) maxGr = grUse;

                const float x = io[c][i];
                float y = x * fastDbToGain(-grUse);
                if (p_.analog)
                {
                    // Odd (cubic) plus a little even (squared) colour, growing with gain reduction like
                    // a driven gain cell: ~1.3 % THD at full scale with no reduction, ~4 % at 12 dB.
                    const float k = clampf(0.05f + 0.01f * grUse, 0.05f, 0.17f);
                    const float t = clampf(y, -1.5f, 1.5f);
                    y = dcA_[c].process(y - k * t * t * t + 0.4f * k * t * t);   // the even part adds DC: block it
                }
                y *= mk;
                io[c][i] = x + (y - x) * p_.mix * on;
            }
        }
        lastGr_ = maxGr * onFade_.value;
    }

private:
    float staticGr(float levelDb) const
    {
        const float over = levelDb - thr_;
        const float k = p_.kneeDb;
        if (k > 0.0f && 2.0f * std::fabs(over) <= k)
        {
            const float t = over + 0.5f * k;
            return slope_ * t * t / (2.0f * k);
        }
        return over > 0.0f ? slope_ * over : 0.0f;
    }

    void computeBlockValues()
    {
        thr_ = p_.threshDb - (p_.amount - 0.5f) * 24.0f;
        ratio_ = p_.mode == kSmash ? (p_.ratio > 8.0f ? p_.ratio : 8.0f) : p_.ratio;
        slope_ = 1.0f - 1.0f / ratio_;
        float attMs = p_.attackMs, relMs = p_.releaseMs;
        if (p_.mode == kPunch && attMs < 8.0f) attMs = 8.0f;
        if (p_.mode == kSmash) { attMs = attMs * 0.25f; if (attMs < 1.0f) attMs = 1.0f; relMs *= 0.5f; }
        if (p_.autoRelease) relMs = autoRelMs_;
        peakRel_ = std::exp(-1.0f / ((p_.mode == kSmash ? 3.0f : 10.0f) * 0.001f * sr_));
        att_ = onePole(attMs, sr_);
        rel_ = onePole(relMs, sr_);
        relFast_ = onePole(relMs * 0.3f, sr_);
        float mkDb = p_.makeupDb;
        if (p_.autoMakeup) mkDb += 0.5f * slope_ * (thr_ < 0.0f ? -thr_ : 0.0f);
        makeupLin_ = dbToGain(mkDb);
        if (p_.scHpfHz != lastHpf_)
        {
            lastHpf_ = p_.scHpfHz;
            for (int c = 0; c < 2; ++c) hpf_[c].setCoeffs(mpc::dsp::BiquadCoeffs::highpass(sr_, p_.scHpfHz, 0.7071f));
        }
    }

    // Program-dependent release: crest factor (peak vs RMS over ~300 ms) of the mono sum.
    void updateAutoRelease(const float* L, const float* R, int n)
    {
        if (!p_.autoRelease) return;
        for (int i = 0; i < n; ++i)
        {
            const float m = 0.5f * (L[i] + R[i]);
            const float a = std::fabs(m);
            crestPeak_ = a > crestPeak_ ? a : crestPeak_ + crestPeakRel_ * (a - crestPeak_);
            crestMs_ += crestRmsCoef_ * (m * m - crestMs_);
        }
        const float crestDb = fastGainToDb(crestPeak_ + 1.0e-9f) - 3.0103f * fastLog2(crestMs_ + 1.0e-18f);
        const float dense = clampf((14.0f - crestDb) / 10.0f, 0.0f, 1.0f);   // crest 4 dB -> dense, 14 dB -> sparse
        autoRelMs_ = 40.0f + (p_.releaseMs * 2.0f - 40.0f) * dense;
        if (autoRelMs_ < 40.0f) autoRelMs_ = 40.0f;
        computeBlockValues();
    }

    float sr_ = 44100.0f;
    CompParams p_;
    Fade onFade_;
    mpc::dsp::Smoother makeup_;
    mpc::dsp::Biquad hpf_[2];
    float env_[2] = {}, peakRel_ = 0.99f;
    DcBlock dcA_[2];
    float ms_[2] = {}, gr_[2] = {}, grA_[2] = {}, grPeak_[2] = {};
    float thr_ = -12.0f, ratio_ = 4.0f, slope_ = 0.75f, att_ = 0.01f, rel_ = 0.001f, relFast_ = 0.003f;
    float rmsCoef_ = 0.01f, analogCoef_ = 0.1f, makeupLin_ = 1.0f, lastHpf_ = -1.0f;
    float crestPeak_ = 0.0f, crestMs_ = 0.0f, crestPeakRel_ = 0.001f, crestRmsCoef_ = 0.001f, autoRelMs_ = 150.0f;
    float lastGr_ = 0.0f;
};

} // namespace dl

#endif
