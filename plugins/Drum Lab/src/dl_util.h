// dl_util.h - small DSP building blocks shared by Drum Lab's modules.
//
// SPDX-License-Identifier: MIT
//
// Everything here is allocation free and safe on the audio thread. Coefficients that
// need sin/cos/exp are computed in prepare() or when a parameter moves, never per sample.

#ifndef DRUMLAB_DL_UTIL_H
#define DRUMLAB_DL_UTIL_H

#include <cmath>
#include <cstdint>
#include <cstring>

namespace dl {

constexpr float kPi = 3.14159265358979f;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

// ---------------------------------------------------------------------------
// Fast log2 / exp2 for per-sample dB work (the MPC's ARM CPU is slow at log/pow).
// Accurate to ~0.01 dB, plenty for a level detector and gain computer.
// ---------------------------------------------------------------------------
inline float fastLog2(float x)
{
    union { float f; uint32_t i; } v = {x};
    const float e = (float)(int)((v.i >> 23) & 0xFF) - 127.0f;
    v.i = (v.i & 0x007FFFFF) | 0x3F800000;                    // mantissa m in [1, 2)
    const float m = v.f;
    // log2(m) on [1, 2), max error ~1e-4 (0.001 dB)
    return e + ((((-0.056570851f * m + 0.44717955f) * m - 1.4699568f) * m + 2.8212026f) * m - 1.7417939f);
}
inline float fastExp2(float x)
{
    x = clampf(x, -126.0f, 126.0f);
    const float fl = std::floor(x);
    const float f = x - fl;                                    // [0, 1)
    const float p = 1.0f + f * (0.6960656421f + f * (0.2244276416f + f * 0.0790268793f));   // 2^f on [0,1)
    union { float f; uint32_t i; } v;
    v.i = (uint32_t)((int)fl + 127) << 23;
    return v.f * p;
}
constexpr float kDbPerLog2 = 6.0205999f;                       // 20*log10(2)
inline float fastGainToDb(float g) { return kDbPerLog2 * fastLog2(g > 1.0e-9f ? g : 1.0e-9f); }
inline float fastDbToGain(float db) { return fastExp2(db * (1.0f / kDbPerLog2)); }
inline float dbToGain(float db) { return std::pow(10.0f, db * 0.05f); }

// One-pole coefficient for a time constant in ms.
inline float onePole(float ms, float sr)
{
    const float n = ms * 0.001f * sr;
    return n <= 1.0f ? 1.0f : 1.0f - std::exp(-1.0f / n);
}

// Linear crossfade 0..1 used for click-free on/off and type switches.
struct Fade
{
    float value = 0.0f, target = 0.0f, step = 0.001f;
    void setTime(float ms, float sr) { step = 1.0f / (ms * 0.001f * sr); }
    void snap(float v) { value = target = v; }
    float next()
    {
        if (value < target) { value += step; if (value > target) value = target; }
        else if (value > target) { value -= step; if (value < target) value = target; }
        return value;
    }
    bool settled() const { return value == target; }
};

// Fixed delay of up to 64 samples (latency alignment).
struct ShortDelay
{
    float buf[64] = {};
    int pos = 0, delay = 0;
    void reset() { std::memset(buf, 0, sizeof buf); pos = 0; }
    float process(float x)
    {
        buf[pos] = x;
        const float y = buf[(pos - delay) & 63];
        pos = (pos + 1) & 63;
        return y;
    }
};

// DC blocker (one-pole high-pass at ~10 Hz).
struct DcBlock
{
    float x1 = 0.0f, y1 = 0.0f, r = 0.9986f;
    void prepare(float sr) { r = 1.0f - 2.0f * kPi * 10.0f / sr; }
    void reset() { x1 = y1 = 0.0f; }
    float process(float x) { const float y = x - x1 + r * y1; x1 = x; y1 = y; return y; }
};

// Tilt around a pivot: low/high split by a one-pole, then gL * low + gH * high.
struct Tilt
{
    float lp = 0.0f, a = 0.1f, gL = 1.0f, gH = 1.0f;
    void prepare(float sr, float pivotHz) { a = 1.0f - std::exp(-2.0f * kPi * pivotHz / sr); }
    void setTilt(float amount /* -1..1 */, float maxDb)
    {
        gH = dbToGain(amount * maxDb);
        gL = dbToGain(-amount * maxDb);
    }
    void reset() { lp = 0.0f; }
    float process(float x) { lp += a * (x - lp); return gL * lp + gH * (x - lp); }
};

// One-pole low-pass (used for gentle HF loss in tape/sampler curves).
struct OnePoleLP
{
    float z = 0.0f, a = 1.0f;
    void setCutoff(float hz, float sr) { a = 1.0f - std::exp(-2.0f * kPi * clampf(hz, 10.0f, 0.49f * sr) / sr); }
    void reset() { z = 0.0f; }
    float process(float x) { z += a * (x - z); return z; }
};

// ---------------------------------------------------------------------------
// 2x oversampler: 31-tap half-band FIR (Blackman-windowed sinc), polyphase.
// Up + down together delay the signal by exactly kLatency samples at the base rate.
// ---------------------------------------------------------------------------
struct HalfBand
{
    static constexpr int kTaps = 31;
    static constexpr int kCenter = 15;
    static constexpr int kLatency = 15;          // base-rate samples, up + down
    float h[kTaps];

    HalfBand()
    {
        float sum = 0.0f;
        for (int k = 0; k < kTaps; ++k)
        {
            const int n = k - kCenter;
            const float sinc = n == 0 ? 0.5f : std::sin(0.5f * kPi * (float)n) / (kPi * (float)n);
            const float w = 0.42f - 0.5f * std::cos(2.0f * kPi * k / (kTaps - 1)) + 0.08f * std::cos(4.0f * kPi * k / (kTaps - 1));
            h[k] = (n != 0 && (n % 2) == 0) ? 0.0f : sinc * w;   // every other tap is exactly zero
            sum += h[k];
        }
        for (float& c : h) c /= sum;             // unity gain at DC
    }
};

class Oversampler2x
{
public:
    void reset() { std::memset(up_, 0, sizeof up_); std::memset(dn_, 0, sizeof dn_); upPos_ = dnPos_ = 0; }

    // One base-rate sample in, two 2x-rate samples out.
    void up(float x, float& y0, float& y1)
    {
        upPos_ = (upPos_ + 1) & 31;
        up_[upPos_] = x;
        // Even output: the even taps (k = 0, 2, ... 30) on x[n - k/2]. Odd output: the centre tap only.
        float s = 0.0f;
        for (int k = 0; k < HalfBand::kTaps; k += 2) s += hb_.h[k] * up_[(upPos_ - k / 2) & 31];
        y0 = 2.0f * s;
        y1 = 2.0f * hb_.h[HalfBand::kCenter] * up_[(upPos_ - HalfBand::kCenter / 2) & 31];
    }

    // Two 2x-rate samples in, one base-rate sample out.
    float down(float v0, float v1)
    {
        // The output is aligned with the even sample v0 (index 2j): that makes up + down exactly
        // kLatency = 15 base-rate samples (aligning with v1 would give 14.5).
        dnPos_ = (dnPos_ + 1) & 63; dn_[dnPos_] = v0;
        const int p0 = dnPos_;
        dnPos_ = (dnPos_ + 1) & 63; dn_[dnPos_] = v1;
        float s = hb_.h[HalfBand::kCenter] * dn_[(p0 - HalfBand::kCenter) & 63];
        for (int k = 0; k < HalfBand::kTaps; k += 2) s += hb_.h[k] * dn_[(p0 - k) & 63];
        return s;
    }

private:
    HalfBand hb_;
    float up_[32] = {};
    float dn_[64] = {};
    int upPos_ = 0, dnPos_ = 0;
};

} // namespace dl

#endif
