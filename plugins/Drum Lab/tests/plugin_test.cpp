// plugin_test.cpp - repeatable behaviour and DSP tests for Drum Lab, run against the native build.
//
// SPDX-License-Identifier: MIT
//
// Each test drives the plugin through its VST2 interface (as the MPC does) with synthetic signals
// and checks numbers: sine gain at chosen frequencies, gain reduction, harmonic levels, aliasing,
// level changes, sample-to-sample jumps. Expected values and tolerances are next to each check.
//
// Build and run (from the SDK root):
//   python3 tools/build.py "plugins/Drum Lab" --target native
//   bash "plugins/Drum Lab/tests/run_tests.sh"

#include "mpc_vst2_abi.h"
#include "dsp/biquad.h"

#include <dlfcn.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

// Indices from src/DrumLab.cpp / plans/drum-lab-params.md (frozen).
enum
{
    kOutput = 0, kInput, kMix, kBypass, kOrder,
    kSatOn, kSatAmount, kSatRoute, kSatOs, kSatAOn, kSatAType, kSatADrive, kSatATone, kSatATrim, kSatAMix,
    kSatBOn, kSatBType, kSatBDrive, kSatBTone, kSatBTrim, kSatBMix, kSatBalance, kSatMix,
    kCompOn, kCompAmount, kCompMode, kCompChar, kCompThresh, kCompRatio, kCompAttack, kCompRelease,
    kCompAutoRel, kCompKnee, kCompMakeup, kCompAutoMk, kCompScHpf, kCompLink, kCompMix,
    kEqOn, kEqDepth, kHpOn, kHpFreq, kHpQ, kHpSlope, kHpReset,
    kLoOn, kLoType, kLoFreq, kLoGain, kLoQ, kLoReset, kLmOn, kLmFreq, kLmGain, kLmQ, kLmReset,
    kHmOn, kHmFreq, kHmGain, kHmQ, kHmReset, kHiOn, kHiType, kHiFreq, kHiGain, kHiQ, kHiReset,
    kLpOn, kLpFreq, kLpQ, kLpSlope, kLpReset, kAnMode, kAnSpeed, kAnHold, kAnFreeze, kAnRange,
    kMeterInL, kMeterInR, kMeterOutL, kMeterOutR, kGr, kSlot1, kSlot2, kSlot3, kSlot4, kSlot5,
    kSwap12, kSwap23, kSwap34, kSwap45, kModified, kNumParams
};
constexpr float SR = 44100.0f;
constexpr int kLatency = 15;
const double kTwoPi = 6.283185307179586;

int failures = 0, passes = 0;
void check(bool ok, const std::string& what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (ok) ++passes; else ++failures;
}
std::string fmt(const char* f, double a, double b = 0, double c = 0)
{
    char s[256]; std::snprintf(s, sizeof s, f, a, b, c); return s;
}

std::atomic<int> automateCalls{0};
std::atomic<int> automatedParam[kNumParams];

VstIntPtr host(AEffect*, VstInt32 opcode, VstInt32 index, VstIntPtr, void*, float)
{
    if (opcode == 0) { ++automateCalls; if (index >= 0 && index < kNumParams) ++automatedParam[index]; }
    return opcode == 1 /* audioMasterVersion */ ? 2400 : 0;
}

typedef AEffect* (*MainProc)(audioMasterCallback);
MainProc gMain = nullptr;

using Sig = std::vector<float>;

struct Plug
{
    AEffect* e = nullptr;
    Plug()
    {
        e = gMain(host);
        e->dispatcher(e, effOpen, 0, 0, nullptr, 0.0f);
        e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, SR);
        e->dispatcher(e, effSetBlockSize, 0, 128, nullptr, 0.0f);
        e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0.0f);
    }
    ~Plug() { e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0.0f); e->dispatcher(e, effClose, 0, 0, nullptr, 0.0f); }

    void set(int p, double plain) { char s[64]; std::snprintf(s, sizeof s, "%.6f", plain); e->dispatcher(e, effString2Parameter, p, 0, s, 0.0f); }
    void choose(int p, const char* name) { e->dispatcher(e, effString2Parameter, p, 0, (void*)name, 0.0f); }
    void flip(int p) { e->setParameter(e, p, e->getParameter(e, p) > 0.5f ? 0.0f : 1.0f); }
    float norm(int p) { return e->getParameter(e, p); }
    std::string text(int p) { char s[256] = {0}; e->dispatcher(e, effGetParamDisplay, p, 0, s, 0.0f); return s; }
    void program(int i) { e->dispatcher(e, effSetProgram, 0, i, nullptr, 0.0f); }
    void restart() { e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0.0f); e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0.0f); }

    // Run L/R through the plugin in 128-frame blocks; afterBlock(i) runs after each block.
    void run(const Sig& inL, const Sig& inR, Sig& outL, Sig& outR, std::function<void(int)> afterBlock = nullptr)
    {
        const size_t n = inL.size();
        outL.assign(n, 0.0f); outR.assign(n, 0.0f);
        float bl[128], br[128];
        int b = 0;
        for (size_t i0 = 0; i0 < n; i0 += 128, ++b)
        {
            const int m = (int)std::min<size_t>(128, n - i0);
            std::memcpy(bl, &inL[i0], m * sizeof(float));
            std::memcpy(br, &inR[i0], m * sizeof(float));
            float* io[2] = {bl, br};
            e->processReplacing(e, io, io, m);
            std::memcpy(&outL[i0], bl, m * sizeof(float));
            std::memcpy(&outR[i0], br, m * sizeof(float));
            if (afterBlock) afterBlock(b);
        }
    }
    void runMono(const Sig& in, Sig& out) { Sig r; Sig o2; run(in, in, out, o2); }
    std::vector<uint8_t> save()
    {
        void* p = nullptr;
        VstIntPtr n = e->dispatcher(e, effGetChunk, 0, 0, &p, 0.0f);
        return std::vector<uint8_t>((uint8_t*)p, (uint8_t*)p + n);
    }
    void load(std::vector<uint8_t> c) { e->dispatcher(e, effSetChunk, 0, (VstIntPtr)c.size(), c.data(), 0.0f); }
    std::string order() { std::string o; for (int s = kSlot1; s <= kSlot5; ++s) o += (o.empty() ? "" : " ") + text(s); return o; }
};

Sig sine(double hz, double amp, double seconds, double phase = 0.0)
{
    Sig s((size_t)(seconds * SR));
    for (size_t i = 0; i < s.size(); ++i) s[i] = (float)(amp * std::sin(kTwoPi * hz * i / SR + phase));
    return s;
}
Sig cat(Sig a, const Sig& b) { a.insert(a.end(), b.begin(), b.end()); return a; }

// Amplitude of frequency hz in x[from, from+len) (Goertzel with a Hann window, amplitude-corrected).
double amp(const Sig& x, double hz, size_t from, size_t len)
{
    double s1 = 0, s2 = 0, wsum = 0;
    const double c = 2.0 * std::cos(kTwoPi * hz / SR);
    // Windowed DFT bin via direct sum (clearer than Goertzel with a window).
    double re = 0, im = 0;
    for (size_t i = 0; i < len; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos(kTwoPi * i / (len - 1));
        const double v = x[from + i] * w;
        re += v * std::cos(kTwoPi * hz * i / SR);
        im -= v * std::sin(kTwoPi * hz * i / SR);
        wsum += w;
    }
    (void)s1; (void)s2; (void)c;
    return 2.0 * std::sqrt(re * re + im * im) / wsum;
}
double db(double a) { return 20.0 * std::log10(a + 1e-20); }
double rms(const Sig& x, size_t from, size_t len) { double s = 0; for (size_t i = 0; i < len; ++i) s += (double)x[from + i] * x[from + i]; return std::sqrt(s / len); }
double peak(const Sig& x) { double p = 0; for (float v : x) p = std::max(p, (double)std::fabs(v)); return p; }

// Sine gain through the plugin in dB (steady state, second half of a 0.6 s run).
double sineGainDb(Plug& p, double hz, double a = 0.25)
{
    Sig in = sine(hz, a, 0.6), out;
    p.runMono(in, out);
    const size_t from = in.size() / 2, len = in.size() / 2 - 64;
    return db(amp(out, hz, from, len) / amp(in, hz, from - kLatency, len));
}

// Total harmonic distortion (harmonics 2..9 vs fundamental), in %.
double thd(const Sig& out, double hz, size_t from, size_t len)
{
    const double f = amp(out, hz, from, len);
    double h = 0;
    for (int k = 2; k <= 9 && k * hz < SR / 2; ++k) { const double a = amp(out, k * hz, from, len); h += a * a; }
    return 100.0 * std::sqrt(h) / f;
}

// A drum-like test loop: kick (decaying 55 Hz sine with a pitch drop), snare (noise burst + 190 Hz), hats.
Sig drums(double seconds, double level = 0.5)
{
    Sig s((size_t)(seconds * SR), 0.0f);
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    const size_t beat = (size_t)(SR * 0.25);
    for (size_t t0 = 0, k = 0; t0 < s.size(); t0 += beat, ++k)
    {
        for (size_t i = 0; i < (size_t)(0.3 * SR) && t0 + i < s.size(); ++i)
        {
            const double t = i / SR;
            double v = 0;
            if (k % 4 == 0) v += std::exp(-t * 9) * std::sin(kTwoPi * (55 + 90 * std::exp(-t * 40)) * t);
            if (k % 4 == 2) v += std::exp(-t * 18) * (0.6 * u(rng) + 0.5 * std::sin(kTwoPi * 190 * t));
            v += 0.25 * std::exp(-t * 60) * u(rng);
            s[t0 + i] += (float)(level * v);
        }
    }
    return s;
}

// Largest second difference |y[n] - 2y[n-1] + y[n-2]| in out[from, to): a click shows up as a spike.
double maxJerk(const Sig& y, size_t from, size_t to)
{
    double m = 0;
    for (size_t i = std::max<size_t>(from, 2); i < to; ++i) m = std::max(m, (double)std::fabs(y[i] - 2 * y[i - 1] + y[i - 2]));
    return m;
}

// Exact RBJ magnitude for comparison with the measured EQ.
double sectionDb(const mpc::dsp::BiquadCoeffs& c, double hz)
{
    const double w = kTwoPi * hz / SR;
    const double nr = c.b0 + c.b1 * std::cos(w) + c.b2 * std::cos(2 * w), ni = -(c.b1 * std::sin(w) + c.b2 * std::sin(2 * w));
    const double dr = 1 + c.a1 * std::cos(w) + c.a2 * std::cos(2 * w), di = -(c.a1 * std::sin(w) + c.a2 * std::sin(2 * w));
    return 10 * std::log10((nr * nr + ni * ni) / (dr * dr + di * di));
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) { std::fprintf(stderr, "usage: plugin_test <drum-lab.dylib|.so>\n"); return 2; }
    void* lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { std::fprintf(stderr, "dlopen failed: %s\n", dlerror()); return 2; }
    gMain = (MainProc)dlsym(lib, "VSTPluginMain");
    if (!gMain) { std::fprintf(stderr, "VSTPluginMain not found\n"); return 2; }
    using C = mpc::dsp::BiquadCoeffs;

    std::printf("== Pass-through, latency, bypass ==\n");
    {
        Plug p;
        check(p.e->initialDelay == kLatency, fmt("reported latency is %.0f samples", p.e->initialDelay));
        check(p.e->numParams == kNumParams, fmt("%.0f parameters (frozen list)", p.e->numParams));
        std::mt19937 rng(1); std::uniform_real_distribution<float> u(-0.9f, 0.9f);
        Sig in(44100), out; for (float& v : in) v = u(rng);
        p.runMono(in, out);
        double err = 0; for (size_t i = kLatency; i < in.size(); ++i) err = std::max(err, (double)std::fabs(out[i] - in[i - kLatency]));
        check(err == 0.0, "defaults: output is the input delayed by exactly 15 samples, bit-exact");

        // Latency is the same with saturation on, oversampling on or off.
        for (int os = 1; os >= 0; --os)
        {
            Plug q; q.set(kSatOn, 1); q.choose(kSatAType, "Console"); q.set(kSatADrive, 0); q.choose(kSatOs, os ? "2x" : "Off");
            Sig imp(4096, 0.0f), o; Sig pre(44100 / 4, 0.0f); q.runMono(pre, o);
            imp[100] = 0.5f; q.runMono(imp, o);
            size_t at = 0; for (size_t i = 0; i < o.size(); ++i) if (std::fabs(o[i]) > std::fabs(o[at])) at = i;
            check(at == 100 + kLatency, std::string("saturation on, oversampling ") + (os ? "on" : "off") + fmt(": the impulse comes out after %.0f samples", (double)(at - 100)));
        }

        Plug b; b.set(kSatOn, 1); b.set(kSatADrive, 18); b.set(kOutput, -24); b.set(kBypass, 1);
        Sig in2 = sine(997, 0.5, 0.5), o2; b.runMono(in2, o2);
        double e2 = 0; for (size_t i = 11025; i < in2.size(); ++i) e2 = std::max(e2, (double)std::fabs(o2[i] - in2[i - kLatency]));
        check(e2 < 1e-6, fmt("bypass: output is the latency-aligned input (max error %.2e)", e2));
    }

    std::printf("\n== EQ: measured sine gain vs the exact filter response ==\n");
    {
        Plug p; p.set(kEqOn, 1); p.set(kLmGain, 6); p.set(kLmFreq, 1000); p.set(kLmQ, 1);
        const C bell = C::peak(SR, 1000, 1, 6);
        for (double f : {100.0, 500.0, 1000.0, 2000.0, 10000.0})
        {
            const double m = sineGainDb(p, f), e = sectionDb(bell, f);
            check(std::fabs(m - e) < 0.1, fmt("Low Mid bell +6 dB @1 kHz Q1: %.0f Hz measured %+.2f dB, expected %+.2f", f, m, e));
        }
        p.set(kEqDepth, 200);
        const double d2 = sineGainDb(p, 1000);
        check(std::fabs(d2 - 12.0) < 0.15, fmt("EQ Depth 200 %%: the +6 dB bell becomes %+.2f dB (expect +12)", d2));
        p.set(kEqDepth, 0);
        const double d0 = sineGainDb(p, 1000);
        check(std::fabs(d0) < 0.05, fmt("EQ Depth 0 %%: %+.3f dB at 1 kHz (expect flat)", d0));
    }
    {
        Plug p; p.set(kEqOn, 1); p.set(kHpOn, 1); p.set(kHpFreq, 100); p.choose(kHpSlope, "24 dB");
        const double at100 = sineGainDb(p, 100), at50 = sineGainDb(p, 50), at1k = sineGainDb(p, 1000);
        const double e50 = sectionDb(C::highpass(SR, 100, 0.5411961f), 50) + sectionDb(C::highpass(SR, 100, 1.3065630f), 50);
        check(std::fabs(at100 + 3.01) < 0.15, fmt("HP 24 dB/oct @100 Hz: %+.2f dB at 100 Hz (expect -3.0)", at100));
        check(std::fabs(at50 - e50) < 0.3, fmt("HP 24 dB/oct: %+.2f dB at 50 Hz (expect %+.2f)", at50, e50));
        check(std::fabs(at1k) < 0.05, fmt("HP 24 dB/oct: %+.3f dB at 1 kHz (expect flat)", at1k));
        p.choose(kHpSlope, "48 dB");
        const double s48 = sineGainDb(p, 50);
        check(s48 < -45 && s48 > -51, fmt("HP 48 dB/oct: %+.1f dB one octave below (expect about -48)", s48));
        Plug q; q.set(kEqOn, 1); q.set(kLpOn, 1); q.set(kLpFreq, 2000); q.choose(kLpSlope, "12 dB");
        const double lp = sineGainDb(q, 4000), elp = sectionDb(C::lowpass(SR, 2000, 0.71f), 4000);
        check(std::fabs(lp - elp) < 0.2, fmt("LP 12 dB/oct @2 kHz: %+.2f dB at 4 kHz (expect %+.2f)", lp, elp));
        Plug s; s.set(kEqOn, 1); s.set(kLoGain, 6); s.set(kLoFreq, 100); s.set(kHiGain, -4); s.set(kHiFreq, 8000);
        const double ls = sineGainDb(s, 30), mid = sineGainDb(s, 1000), hs = sineGainDb(s, 16000);
        const double emid = sectionDb(C::lowShelf(SR, 100, 0.71f, 6), 1000) + sectionDb(C::highShelf(SR, 8000, 0.71f, -4), 1000);
        check(std::fabs(ls - 6) < 0.6, fmt("Low shelf +6 dB @100 Hz: %+.2f dB at 30 Hz", ls));
        check(std::fabs(mid - emid) < 0.1, fmt("shelves: %+.2f dB at 1 kHz (expect %+.2f)", mid, emid));
        check(std::fabs(hs + 4) < 0.6, fmt("High shelf -4 dB @8 kHz: %+.2f dB at 16 kHz", hs));
    }

    std::printf("\n== Compressor ==\n");
    auto grOf = [](Plug& p, double a, double hz = 1000) {
        Sig in = sine(hz, a, 1.0), out; p.runMono(in, out);
        const size_t from = 30000, len = 12000;
        return -db(amp(out, hz, from, len) / amp(in, hz, from - kLatency, len));
    };
    {
        Plug g; g.set(kCompOn, 1); g.set(kCompThresh, -20); g.set(kCompRatio, 4); g.set(kCompKnee, 0); g.set(kCompRelease, 100);
        const double grGlue = grOf(g, 0.5);
        // RMS detector: a 0.5 sine is -9.0 dBFS RMS, 11.0 dB over -20, ratio 4 -> 8.2 dB reduction.
        check(std::fabs(grGlue - 8.23) < 0.8, fmt("Glue (RMS), -20 dB, 4:1, sine at -9 dB RMS: %.2f dB GR (expect 8.2)", grGlue));
        check(g.norm(kGr) * 24 > 6, fmt("GR meter shows %.1f dB", g.norm(kGr) * 24));
        Plug pu; pu.set(kCompOn, 1); pu.choose(kCompMode, "Punch"); pu.set(kCompThresh, -20); pu.set(kCompRatio, 4); pu.set(kCompKnee, 0); pu.set(kCompRelease, 100);
        const double grPunch = grOf(pu, 0.5);
        check(grPunch > 8.5 && grPunch < 11.0, fmt("Punch (peak), same settings: %.2f dB GR (expect 8.5..10.5, peak-based)", grPunch));
        Plug sm; sm.set(kCompOn, 1); sm.choose(kCompMode, "Smash"); sm.set(kCompThresh, -20); sm.set(kCompRatio, 4); sm.set(kCompKnee, 0); sm.set(kCompRelease, 100);
        const double grSmash = grOf(sm, 0.5);
        check(grSmash > grPunch + 1.0, fmt("Smash forces >= 8:1: %.2f dB GR, more than Punch's %.2f", grSmash, grPunch));

        // Attack and release, Glue, attack 10 ms, release 100 ms: loud burst then quiet tone.
        Plug t; t.set(kCompOn, 1); t.set(kCompThresh, -20); t.set(kCompRatio, 4); t.set(kCompKnee, 0); t.set(kCompAttack, 10); t.set(kCompRelease, 100);
        Sig in = cat(cat(sine(1000, 0.001, 0.2), sine(1000, 0.5, 0.5)), sine(1000, 0.02, 0.8)), out;
        t.runMono(in, out);
        auto gainAt = [&](double sec) { const size_t i = (size_t)(sec * SR); return db(amp(out, 1000, i, 441) / amp(in, 1000, i - kLatency, 441)); };
        const double a2 = gainAt(0.201), a60 = gainAt(0.29), r20 = gainAt(0.715), r500 = gainAt(1.2);
        check(a2 > -3.0 && a60 < -7.0, fmt("attack: %+.1f dB right after the onset, %+.1f dB 90 ms later", a2, a60));
        check(r20 < -1.5 && r500 > -0.5, fmt("release: %+.1f dB 15 ms after the level drops, %+.1f dB after 500 ms", r20, r500));
    }
    {
        Plug p; p.set(kCompOn, 1); p.set(kCompThresh, -20); p.set(kCompRatio, 4); p.set(kCompKnee, 0);
        const double without = grOf(p, 0.5);
        p.set(kCompAutoMk, 1);
        const double with = grOf(p, 0.5);
        check(std::fabs((without - with) - 7.5) < 0.3, fmt("Auto Makeup adds %.2f dB (expect 7.5 = half of 15 dB static GR at 0 dBFS)", without - with));

        Plug lk; lk.set(kCompOn, 1); lk.set(kCompThresh, -30); lk.set(kCompRatio, 8); lk.set(kCompKnee, 0);
        Sig L = sine(1000, 0.5, 1.0), R = sine(1000, 0.01, 1.0), oL, oR;
        lk.run(L, R, oL, oR);
        const double rLinked = db(amp(oR, 1000, 30000, 12000) / amp(R, 1000, 30000 - kLatency, 12000));
        lk.set(kCompLink, 0);
        lk.run(L, R, oL, oR);
        const double rFree = db(amp(oR, 1000, 30000, 12000) / amp(R, 1000, 30000 - kLatency, 12000));
        check(rLinked < -15 && std::fabs(rFree) < 0.2, fmt("Stereo Link 100 %%: quiet side follows the loud side (%+.1f dB); 0 %%: untouched (%+.2f dB)", rLinked, rFree));

        Plug hp; hp.set(kCompOn, 1); hp.set(kCompThresh, -20); hp.set(kCompRatio, 4); hp.set(kCompKnee, 0);
        const double low = grOf(hp, 0.5, 50);
        hp.set(kCompScHpf, 300);
        const double lowHpf = grOf(hp, 0.5, 50);
        check(low - lowHpf > 6, fmt("SC HPF 300 Hz: GR on a 50 Hz sine drops from %.1f to %.1f dB", low, lowHpf));

        Plug an; an.set(kCompOn, 1); an.set(kCompThresh, 0);
        Sig in = sine(1000, 0.9, 0.5), o; an.runMono(in, o);
        const double tClean = thd(o, 1000, 11025, 8192);
        an.choose(kCompChar, "Analog"); an.runMono(in, o);
        const double tAn = thd(o, 1000, 11025, 8192);
        check(tClean < 0.01 && tAn > 0.8 && tAn < 2.5, fmt("Analog colour with no gain reduction: THD %.2f %% (expect 0.8..2.5; Clean %.4f %%)", tAn, tClean));
    }

    std::printf("\n== Saturation ==\n");
    {
        const char* types[] = {"Tape", "Console", "Sampler", "Tube", "Transistor", "Clip"};
        double h2[6], h3[6], h5[6], lo[6], hi[6];
        for (int t = 0; t < 6; ++t)
        {
            Plug p; p.set(kSatOn, 1); p.choose(kSatAType, types[t]); p.set(kSatADrive, 12);
            Sig in = sine(500, 0.5, 0.5), o; p.runMono(in, o);
            const double f = amp(o, 500, 11025, 8192);
            h2[t] = db(amp(o, 1000, 11025, 8192) / f); h3[t] = db(amp(o, 1500, 11025, 8192) / f); h5[t] = db(amp(o, 2500, 11025, 8192) / f);
            // Voicing: small-signal gain at 80 Hz and 10 kHz relative to 1 kHz (drive 0, quiet sine).
            Plug v; v.set(kSatOn, 1); v.choose(kSatAType, types[t]); v.set(kSatADrive, 0);
            const double g1k = sineGainDb(v, 1000, 0.01);
            lo[t] = sineGainDb(v, 80, 0.01) - g1k; hi[t] = sineGainDb(v, 10000, 0.01) - g1k;
            std::printf("INFO  %-10s drive 12 dB: THD %5.2f %%, H2 %+4.0f, H3 %+4.0f, H5 %+4.0f dB | voicing 80 Hz %+.1f, 10 kHz %+.1f dB\n",
                        types[t], thd(o, 500, 11025, 8192), h2[t], h3[t], h5[t], lo[t], hi[t]);
        }
        check(h2[3] > h2[4] + 6 && h2[3] > h2[0] + 6, fmt("Tube has the strongest 2nd harmonic (%+.0f dB; Transistor %+.0f, Tape %+.0f)", h2[3], h2[4], h2[0]));
        // Every pair of curves differs clearly in harmonics or voicing (sum of differences > 6 dB).
        double closest = 1e9; std::string pair;
        for (int a = 0; a < 6; ++a)
            for (int b = a + 1; b < 6; ++b)
            {
                auto cl = [](double x) { return std::max(x, -60.0); };   // ignore differences below -60 dB
                const double d = std::fabs(cl(h2[a]) - cl(h2[b])) + std::fabs(cl(h3[a]) - cl(h3[b])) + std::fabs(cl(h5[a]) - cl(h5[b]))
                               + std::fabs(lo[a] - lo[b]) + std::fabs(hi[a] - hi[b]);
                if (d < closest) { closest = d; pair = std::string(types[a]) + " / " + types[b]; }
            }
        check(closest > 6.0, fmt("all 6 curves are distinct (closest pair differs by %.1f dB: ", closest) + pair + ")");
        check(h3[5] > h3[1] + 6, fmt("Clip is harsher than Console (3rd harmonic %+.0f vs %+.0f dB)", h3[5], h3[1]));

        // Aliasing: a 7 kHz sine into Clip; the 5th harmonic (35 kHz) folds back to 9.1 kHz without oversampling.
        double alias[2];
        for (int os = 0; os < 2; ++os)
        {
            Plug p; p.set(kSatOn, 1); p.choose(kSatAType, "Clip"); p.set(kSatADrive, 18); p.choose(kSatOs, os ? "2x" : "Off");
            Sig in = sine(7000, 0.5, 0.5), o; p.runMono(in, o);
            alias[os] = db(amp(o, 9100, 11025, 8192) / amp(o, 7000, 11025, 8192));
        }
        check(alias[1] < alias[0] - 15, fmt("2x oversampling lowers the 9.1 kHz alias from %+.0f to %+.0f dB", alias[0], alias[1]));

        // Loudness: drive sweeps on a drum loop stay near the input level.
        Sig loop = drums(2.0);
        const double inRms = rms(loop, 22050, 44100);
        double worst = 0; std::string worstName;
        for (int t = 0; t < 6; ++t)
            for (double d : {0.0, 12.0, 24.0})
            {
                Plug p; p.set(kSatOn, 1); p.choose(kSatAType, types[t]); p.set(kSatADrive, d);
                Sig o; p.runMono(loop, o);
                const double dd = db(rms(o, 22050 + kLatency, 44100) / inRms);
                if (std::fabs(dd) > std::fabs(worst)) { worst = dd; worstName = std::string(types[t]) + " " + std::to_string((int)d) + " dB"; }
            }
        check(std::fabs(worst) < 3.0, fmt("drive 0/12/24 dB on a drum loop: every curve within 3 dB of the input (worst %+.1f dB, ", worst) + worstName + ")");

        // The table above was measured on that loop; check it also holds on a quieter loop (-8 dB).
        {
            Sig quiet = drums(2.0, 0.2);
            const double qRms = rms(quiet, 22050, 44100);
            double w2 = 0; std::string n2;
            for (int t = 0; t < 6; ++t)
                for (double d : {12.0, 24.0})
                {
                    Plug p; p.set(kSatOn, 1); p.choose(kSatAType, types[t]); p.set(kSatADrive, d);
                    Sig o; p.runMono(quiet, o);
                    const double dd = db(rms(o, 22050 + kLatency, 44100) / qRms);
                    if (std::fabs(dd) > std::fabs(w2)) { w2 = dd; n2 = std::string(types[t]) + " " + std::to_string((int)d) + " dB"; }
                }
            check(std::fabs(w2) < 6.0, fmt("loop 8 dB quieter (table not fitted to it): within 6 dB; full matching is Auto Gain, M4 (worst %+.1f dB, ", w2) + n2 + ")");
        }

        // Parallel A + B is not louder than either stage alone.
        double lv[3];
        for (int k = 0; k < 3; ++k)
        {
            Plug p; p.set(kSatOn, 1); p.choose(kSatAType, "Tape"); p.choose(kSatBType, "Sampler"); p.set(kSatBOn, 1);
            p.set(kSatADrive, 12); p.set(kSatBDrive, 12); p.choose(kSatRoute, "Parallel");
            p.set(kSatBalance, k == 0 ? 0 : (k == 1 ? 100 : 50));
            Sig o; p.runMono(loop, o);
            lv[k] = db(rms(o, 22050 + kLatency, 44100) / inRms);
        }
        check(lv[2] <= std::max(lv[0], lv[1]) + 0.5, fmt("parallel blend 50 %%: %+.1f dB vs A alone %+.1f, B alone %+.1f", lv[2], lv[0], lv[1]));

        Plug m; m.set(kSatOn, 1); m.set(kSatADrive, 12);
        Sig in = sine(500, 0.5, 0.5), o; m.runMono(in, o);
        const double t50 = thd(o, 500, 11025, 8192);
        m.set(kSatAmount, 0); m.runMono(in, o);
        const double t0 = thd(o, 500, 11025, 8192);
        check(t0 < t50 / 4, fmt("Sat Amount 0 %%: THD %.3f %% (at 50 %%: %.2f %%)", t0, t50));
    }

    std::printf("\n== Click-free switching (largest sample-to-sample jerk on a 1 kHz sine; plain sine = 0.010) ==\n");
    {
        struct Case { const char* name; std::function<void(Plug&)> setup, toggle; };
        const Case cases[] = {
            {"Sat On", [](Plug& p) { p.set(kSatADrive, 12); }, [](Plug& p) { p.flip(kSatOn); }},
            {"Sat type Tape->Clip", [](Plug& p) { p.set(kSatOn, 1); p.set(kSatADrive, 12); }, [](Plug& p) { p.choose(kSatAType, "Clip"); }},
            {"Oversample 2x->Off", [](Plug& p) { p.set(kSatOn, 1); p.set(kSatADrive, 12); }, [](Plug& p) { p.choose(kSatOs, "Off"); }},
            {"Comp On", [](Plug& p) { p.set(kCompThresh, -30); p.set(kCompRatio, 8); }, [](Plug& p) { p.flip(kCompOn); }},
            {"EQ On (+12 dB bell)", [](Plug& p) { p.set(kLmGain, 12); p.set(kLmFreq, 1000); }, [](Plug& p) { p.flip(kEqOn); }},
            {"band off", [](Plug& p) { p.set(kEqOn, 1); p.set(kLmGain, 12); p.set(kLmFreq, 1000); }, [](Plug& p) { p.flip(kLmOn); }},
            {"HP slope 12->48", [](Plug& p) { p.set(kEqOn, 1); p.set(kHpOn, 1); p.set(kHpFreq, 900); p.choose(kHpSlope, "12 dB"); }, [](Plug& p) { p.choose(kHpSlope, "48 dB"); }},
            {"Low Shelf->Bell", [](Plug& p) { p.set(kEqOn, 1); p.set(kLoGain, 12); p.set(kLoFreq, 800); }, [](Plug& p) { p.choose(kLoType, "Bell"); }},
            {"Bypass", [](Plug& p) { p.set(kSatOn, 1); p.set(kSatADrive, 18); p.set(kOutput, -12); }, [](Plug& p) { p.flip(kBypass); }},
        };
        for (const Case& c : cases)
        {
            Plug p; c.setup(p);
            Sig in = sine(1000, 0.5, 1.0), out, o2;
            p.run(in, in, out, o2, [&](int b) { if (b == 150 || b == 250) c.toggle(p); });
            // Compare the switching moments with the steady state of both settings (a clipped sine
            // has sharp corners of its own); a click shows up as a jump well above both.
            const size_t t1 = 150 * 128, t2 = 250 * 128, settle = 4410;
            const double base = std::max(maxJerk(out, 4410, t1), maxJerk(out, t1 + settle, t2));
            const double sw = std::max(maxJerk(out, t1, t1 + settle), maxJerk(out, t2, t2 + settle));
            check(sw < 1.5 * base + 0.01, std::string(c.name) + fmt(" and back: max jerk %.3f while switching, %.3f steady", sw, base));
        }
    }

    std::printf("\n== Chain order, swaps, resets, presets, state ==\n");
    std::vector<uint8_t> chunk;
    {
        Plug p;
        Sig s(2048, 0.0f), o;
        p.runMono(s, o);
        check(p.order() == "DUST LO-FI SAT COMP EQ", "default order: " + p.order());
        p.flip(kSwap12); p.runMono(s, o);
        check(p.order() == "LO-FI DUST SAT COMP EQ", "swap 1-2: " + p.order() + "  (Chain Order shows " + p.text(kOrder) + ")");
        p.flip(kSwap12); p.runMono(s, o);
        check(p.order() == "DUST LO-FI SAT COMP EQ", "second tap swaps back: " + p.order());
        p.flip(kSwap45); p.runMono(s, o); p.flip(kSwap34); p.runMono(s, o);
        check(p.order() == "DUST LO-FI EQ SAT COMP", "swap 4-5 then 3-4: " + p.order());

        // Order changes the sound: clip saturation before vs after a +12 dB EQ boost.
        Plug a, b;
        for (Plug* q : {&a, &b}) { q->set(kSatOn, 1); q->choose(kSatAType, "Clip"); q->set(kSatADrive, 6); q->set(kEqOn, 1); q->set(kLmGain, 12); q->set(kLmFreq, 500); }
        b.flip(kSwap45); b.runMono(s, o); b.flip(kSwap34); b.runMono(s, o);
        Sig in = sine(500, 0.3, 0.5), oa, ob; a.runMono(in, oa); b.runMono(in, ob);
        const double ta = thd(oa, 500, 11025, 8192), tb = thd(ob, 500, 11025, 8192);
        check(tb > 2 * ta, fmt("EQ before SAT distorts more than SAT before EQ (THD %.1f %% vs %.1f %%)", tb, ta));

        // Band reset restores defaults and tells the host.
        p.set(kEqOn, 1); p.set(kLmGain, 6); p.set(kLmFreq, 2000);
        for (auto& c : automatedParam) c = 0;
        p.flip(kLmReset); p.runMono(s, o); p.runMono(s, o);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        check(p.text(kLmGain) == "0.0 dB" && p.text(kLmFreq) == "300 Hz", "Low Mid Reset: gain " + p.text(kLmGain) + ", freq " + p.text(kLmFreq));
        check(automatedParam[kLmGain] > 0 && automatedParam[kLmFreq] > 0, "the reset values are reported to the host (knobs follow)");
        chunk = p.save();
    }
    {
        Plug p;
        Sig s(2048, 0.0f), o;
        p.load(chunk); p.restart(); p.runMono(s, o); p.runMono(s, o);
        check(p.order() == "DUST LO-FI EQ SAT COMP", "order restored from saved state: " + p.order());
        check(p.text(kLmGain) == "0.0 dB", "parameters restored from saved state");

        // Presets: modified lamp and recall.
        p.program(0); p.runMono(s, o); p.runMono(s, o);
        check(p.norm(kModified) < 0.5f, "preset Init: Modified lamp off");
        p.set(kCompThresh, -30); p.runMono(s, o);
        check(p.norm(kModified) > 0.5f, "a changed parameter lights the Modified lamp");
        for (auto& c : automatedParam) c = 0;
        p.program(2); p.runMono(s, o); p.runMono(s, o);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        check(automatedParam[kCompMode] > 0 && automatedParam[kSatAmount] > 0 && automatedParam[kCompAmount] > 0,
              "a preset pick reports every parameter to the host, so the knobs on screen follow");
        check(p.text(kCompMode) == "Smash" && p.text(kCompMix) == "40 %" && p.norm(kModified) < 0.5f,
              "preset Parallel Smash: mode " + p.text(kCompMode) + ", mix " + p.text(kCompMix) + ", lamp off");
        check(p.order() == "DUST LO-FI SAT COMP EQ", "a preset sets the chain order too: " + p.order());
    }

    std::printf("\n== Host interface ==\n");
    {
        Plug p;
        bool allAuto = true;
        for (int i = 0; i < kNumParams; ++i) allAuto = allAuto && p.e->dispatcher(p.e, effCanBeAutomated, i, 0, nullptr, 0.0f) == 1;
        check(allAuto, "every parameter is automatable (display values must be, or the MPC never redraws them)");
        automateCalls = 0;
        for (auto& c : automatedParam) c = 0;
        // Play 1 s of drums in real time-ish chunks so the 15 Hz notifier sees the meters moving.
        Sig in = drums(1.0), chunk, o, o2;
        for (size_t i0 = 0; i0 < in.size(); i0 += 4410)
        {
            Sig part(in.begin() + i0, in.begin() + std::min(in.size(), i0 + 4410));
            p.run(part, part, o, o2);
            std::this_thread::sleep_for(std::chrono::milliseconds(70));
        }
        std::printf("INFO  reports in 1 s: In L %d, Out L %d, GR %d, meter In L now %.2f\n",
                    automatedParam[kMeterInL].load(), automatedParam[kMeterOutL].load(), automatedParam[kGr].load(), p.norm(kMeterInL));
        check(automatedParam[kMeterInL] >= 5 && automatedParam[kMeterOutR] >= 5,
              fmt("the level meters are reported to the host while audio plays (In L %.0f times, Out R %.0f times)",
                  automatedParam[kMeterInL].load(), automatedParam[kMeterOutR].load()));
    }

    std::printf("\n== CPU (this computer; the MPC is several times slower) ==\n");
    {
        Plug p;
        for (int i : {kSatOn, kSatBOn, kCompOn, kEqOn, kHpOn, kLpOn}) p.set(i, 1);
        p.choose(kSatRoute, "Parallel"); p.set(kLmGain, 3); p.set(kHmGain, -2); p.set(kLoGain, 2); p.set(kHiGain, 1);
        Sig in = drums(10.0), o;
        double best = 1e9;
        for (int k = 0; k < 3; ++k)
        {
            const auto t0 = std::chrono::steady_clock::now();
            p.runMono(in, o);
            best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        }
        std::printf("INFO  every module on (2 sat stages at 2x, comp, 6 bands): %.2f %% of real time for 10 s of audio\n", 100.0 * best / 10.0);
        p.choose(kSatOs, "Off"); p.runMono(in, o);
        const auto t0 = std::chrono::steady_clock::now(); p.runMono(in, o);
        std::printf("INFO  same with oversampling off: %.2f %%\n", 100.0 * std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 10.0);
    }

    std::printf("\n== Stability ==\n");
    {
        Plug p;
        for (int i : {kSatOn, kCompOn, kEqOn, kHpOn, kLpOn, kSatBOn}) p.set(i, 1);
        p.set(kInput, 24); p.set(kSatADrive, 24); p.set(kSatBDrive, 24); p.set(kSatAmount, 100);
        p.set(kCompThresh, -48); p.set(kCompRatio, 20); p.set(kCompAttack, 1); p.set(kCompMakeup, 24); p.set(kCompAutoMk, 1);
        p.set(kLmGain, 18); p.set(kLmQ, 10); p.set(kHmGain, 18); p.set(kHmQ, 10); p.set(kEqDepth, 200); p.set(kLpQ, 2); p.set(kHpQ, 2);
        std::mt19937 rng(3); std::uniform_real_distribution<float> u(-1.0f, 1.0f);
        Sig in(88200), o; for (float& v : in) v = u(rng);
        p.runMono(in, o);
        bool finite = true; for (float v : o) finite = finite && std::isfinite(v);
        check(finite && peak(o) < 100, fmt("everything at maximum on full-scale noise: finite output, peak %.1f", peak(o)));
        Sig z(88200, 0.0f); p.runMono(z, o);
        // With everything at maximum the chain has about +60 dB of gain, so judge the tail by level and
        // by whether it keeps falling (no self-oscillation, no noise floor).
        const double t1 = peak(Sig(o.begin() + 22050, o.begin() + 44100)), t2 = peak(Sig(o.begin() + 66150, o.end()));
        check(t2 < 1e-4 && t2 < t1, fmt("silence in: the tail keeps falling (%.1e after 0.5 s, %.1e after 1.5 s)", t1, t2));
    }

    std::printf("\n%s (%d passed, %d failed)\n", failures ? "FAIL" : "PASS", passes, failures);
    return failures ? 1 : 0;
}
