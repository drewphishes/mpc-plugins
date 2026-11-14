// dl_eq.h - Drum Lab six-band parametric EQ.
//
// SPDX-License-Identifier: MIT
//
// Bands (fixed order): HP, Low (shelf or bell), Low Mid (bell), High Mid (bell), High (shelf or
// bell), LP. RBJ cookbook biquads (dsp/biquad.h, transposed direct form II). HP/LP are 12, 24 or
// 48 dB/oct: 1, 2 or 4 cascaded sections with Butterworth Qs; the band's Q scales the sharpest
// section (0.71 = plain Butterworth, higher = a resonant bump at the corner).
//
// Smoothing: frequency (in octaves), gain and Q glide with a ~20 ms one-pole, updated every 16
// samples; coefficients are recomputed only while something is still moving. A band switching on
// or off, or changing type or slope, fades out (5 ms), switches and fades back in, so no clicks.
// EQ Depth scales every band's gain (0..200 %).
//
// magnitudeDb() gives the exact combined response of the current settings; the tests compare it with
// measured sine sweeps, and Milestone 5 will draw the EQ curve from it.

#ifndef DRUMLAB_DL_EQ_H
#define DRUMLAB_DL_EQ_H

#include "dl_util.h"
#include "dsp/biquad.h"

namespace dl {

enum EqBand { kHP = 0, kLow, kLowMid, kHighMid, kHigh, kLP, kNumBands };
enum EqShape { kShapeHP = 0, kShapeLP, kShapeBell, kShapeLowShelf, kShapeHighShelf };

struct EqBandParams
{
    bool on = false;
    int shape = kShapeBell;    // resolved from the band and its type switch
    float freq = 1000.0f, gainDb = 0.0f, q = 0.7071f;
    int sections = 1;          // HP/LP: 1, 2 or 4
};

struct EqParams
{
    bool on = false;
    float depth = 1.0f;        // 0..2
    EqBandParams band[kNumBands];
};

class EqModule
{
public:
    static constexpr int kChunk = 16;

    void prepare(float sr)
    {
        sr_ = sr;
        onFade_.setTime(10.0f, sr);
        for (Band& b : bands_) b.fade.setTime(5.0f, sr);
        glide_ = onePole(20.0f, sr / (float)kChunk);
        reset();
    }
    void reset()
    {
        onFade_.snap(p_.on ? 1.0f : 0.0f);
        for (int k = 0; k < kNumBands; ++k)
        {
            Band& b = bands_[k];
            const EqBandParams& t = p_.band[k];
            b.active = t;
            b.lf = std::log2(t.freq); b.g = t.gainDb * p_.depth; b.q = t.q;
            b.fade.snap(t.on ? 1.0f : 0.0f);
            for (int c = 0; c < 2; ++c) for (int s = 0; s < 4; ++s) b.bq[c][s].reset();
            b.dirty = true;
            design(b);
        }
    }
    void snapTo(const EqParams& p) { p_ = p; reset(); }

    void set(const EqParams& p)
    {
        p_ = p;
        onFade_.target = p.on ? 1.0f : 0.0f;
        for (int k = 0; k < kNumBands; ++k)
        {
            Band& b = bands_[k];
            const EqBandParams& t = p.band[k];
            const bool structural = t.shape != b.active.shape || t.sections != b.active.sections;
            b.fade.target = (t.on && !structural) ? 1.0f : 0.0f;
        }
    }

    void process(float* L, float* R, int n)
    {
        if (onFade_.value == 0.0f && onFade_.target == 0.0f) return;
        for (int i0 = 0; i0 < n; i0 += kChunk)
        {
            const int m = (n - i0) < kChunk ? (n - i0) : kChunk;
            glideAndDesign();
            for (int i = i0; i < i0 + m; ++i)
            {
                const float on = onFade_.next();
                const float xl = L[i], xr = R[i];
                float yl = xl, yr = xr;
                for (int k = 0; k < kNumBands; ++k)
                {
                    Band& b = bands_[k];
                    const float f = b.fade.next();
                    if (f == 0.0f)
                    {
                        if (b.pendingSwitch(p_.band[k])) switchStructure(b, p_.band[k]);
                        continue;
                    }
                    float bl = yl, br = yr;
                    for (int s = 0; s < b.nSec; ++s) { bl = b.bq[0][s].process(bl); br = b.bq[1][s].process(br); }
                    yl += (bl - yl) * f;
                    yr += (br - yr) * f;
                }
                L[i] = xl + (yl - xl) * on;
                R[i] = xr + (yr - xr) * on;
            }
        }
    }

    // Combined magnitude response (dB) of the bands as they are now (ignores fades in progress).
    float magnitudeDb(float hz) const
    {
        if (!p_.on) return 0.0f;
        float db = 0.0f;
        for (const Band& b : bands_)
        {
            if (b.fade.target == 0.0f && b.fade.value == 0.0f) continue;
            for (int s = 0; s < b.nSec; ++s) db += sectionDb(b.co[s], hz);
        }
        return db;
    }

private:
    struct Band
    {
        EqBandParams active;                 // shape/sections currently running
        float lf = 10.0f, g = 0.0f, q = 0.7071f;
        Fade fade;
        bool dirty = true;
        int nSec = 1;
        mpc::dsp::BiquadCoeffs co[4];
        mpc::dsp::Biquad bq[2][4];
        bool pendingSwitch(const EqBandParams& t) const { return t.on && (t.shape != active.shape || t.sections != active.sections); }
    };

    void switchStructure(Band& b, const EqBandParams& t)
    {
        b.active = t;
        b.lf = std::log2(t.freq); b.g = t.gainDb * p_.depth; b.q = t.q;
        for (int c = 0; c < 2; ++c) for (int s = 0; s < 4; ++s) b.bq[c][s].reset();
        design(b);
        b.fade.target = 1.0f;
    }

    void glideAndDesign()
    {
        for (int k = 0; k < kNumBands; ++k)
        {
            Band& b = bands_[k];
            const EqBandParams& t = p_.band[k];
            const float tlf = std::log2(clampf(t.freq, 10.0f, 0.45f * sr_));
            const float tg = t.gainDb * p_.depth;
            bool moved = false;
            if (std::fabs(tlf - b.lf) > 1.0e-4f) { b.lf += glide_ * (tlf - b.lf); moved = true; } else if (b.lf != tlf) { b.lf = tlf; moved = true; }
            if (std::fabs(tg - b.g) > 1.0e-3f) { b.g += glide_ * (tg - b.g); moved = true; } else if (b.g != tg) { b.g = tg; moved = true; }
            if (std::fabs(t.q - b.q) > 1.0e-4f) { b.q += glide_ * (t.q - b.q); moved = true; } else if (b.q != t.q) { b.q = t.q; moved = true; }
            if (moved || b.dirty) design(b);
        }
    }

    void design(Band& b)
    {
        using C = mpc::dsp::BiquadCoeffs;
        b.dirty = false;
        const float f = std::exp2(b.lf);
        const float q = clampf(b.q, 0.1f, 20.0f);
        switch (b.active.shape)
        {
            case kShapeHP:
            case kShapeLP:
            {
                static const float kQ2[1] = {0.70710678f};
                static const float kQ4[2] = {0.54119610f, 1.30656296f};
                static const float kQ8[4] = {0.50979558f, 0.60134489f, 0.89997622f, 2.56291545f};
                const int ns = b.active.sections >= 4 ? 4 : (b.active.sections >= 2 ? 2 : 1);
                const float* qs = ns == 4 ? kQ8 : (ns == 2 ? kQ4 : kQ2);
                b.nSec = ns;
                for (int s = 0; s < ns; ++s)
                {
                    const float qq = s == ns - 1 ? qs[s] * (q / 0.70710678f) : qs[s];   // Q scales the sharpest section
                    b.co[s] = b.active.shape == kShapeHP ? C::highpass(sr_, f, qq) : C::lowpass(sr_, f, qq);
                }
                break;
            }
            case kShapeLowShelf:  b.nSec = 1; b.co[0] = C::lowShelf(sr_, f, q, b.g); break;
            case kShapeHighShelf: b.nSec = 1; b.co[0] = C::highShelf(sr_, f, q, b.g); break;
            default:              b.nSec = 1; b.co[0] = C::peak(sr_, f, q, b.g); break;
        }
        for (int c = 0; c < 2; ++c) for (int s = 0; s < b.nSec; ++s) b.bq[c][s].setCoeffs(b.co[s]);
    }

    float sectionDb(const mpc::dsp::BiquadCoeffs& c, float hz) const
    {
        const double w = 2.0 * 3.14159265358979 * hz / sr_;
        const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2 * w), s2 = std::sin(2 * w);
        const double nr = c.b0 + c.b1 * c1 + c.b2 * c2, ni = -(c.b1 * s1 + c.b2 * s2);
        const double dr = 1.0 + c.a1 * c1 + c.a2 * c2, di = -(c.a1 * s1 + c.a2 * s2);
        return (float)(10.0 * std::log10((nr * nr + ni * ni) / (dr * dr + di * di) + 1e-30));
    }

    float sr_ = 44100.0f, glide_ = 0.5f;
    EqParams p_;
    Fade onFade_;
    Band bands_[kNumBands];
};

} // namespace dl

#endif
