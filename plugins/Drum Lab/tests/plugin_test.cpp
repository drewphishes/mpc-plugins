// plugin_test.cpp - repeatable behaviour tests for Drum Lab, run against the native build.
//
// SPDX-License-Identifier: MIT
//
// Covers what the SDK host simulator cannot see:
//   1. stereo pass-through is bit-exact at default settings (Input 0 dB, Mix 100 %, Output 0 dB)
//   2. bypass passes the input untouched (after the 10 ms crossfade)
//   3. a swap-button tap (any flip of the button) swaps two slots and beeps
//   4. the module order survives a project save / reload (state chunk into a fresh instance)
//   5. a corrupt order in the chunk falls back to the default order
//   6. meters respond to level
//   7. restored swap-button values never count as taps
//   8. Notify: Off sends nothing; Automate / Upd Display call the host (M1b probe)
//   9. M1c: the plugin reports an editor; with editor idle calls arriving, notifying moves
//      from the audio thread to the idle tick; Gesture wraps automate in begin/end edit
//
// Build and run (from the SDK root):
//   python3 tools/build.py "plugins/Drum Lab" --target native
//   bash "plugins/Drum Lab/tests/run_tests.sh"

#include "mpc_vst2_abi.h"

#include <dlfcn.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

// Indices from src/DrumLab.cpp (ParamIndex).
enum { kOutput = 0, kInput, kMix, kBypass, kMeterInL, kMeterInR, kMeterOutL, kMeterOutR,
       kSlot1, kSlot2, kSlot3, kSlot4, kSlot5, kSwap12, kSwap23, kSwap34, kSwap45,
       kNotify = 31 };

int automateCalls = 0, updateCalls = 0, beginCalls = 0, endCalls = 0;

int failures = 0;
void check(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}

VstIntPtr host(AEffect*, VstInt32 opcode, VstInt32, VstIntPtr, void*, float)
{
    if (opcode == 0) ++automateCalls;          // audioMasterAutomate
    if (opcode == 42) ++updateCalls;           // audioMasterUpdateDisplay
    if (opcode == 43) ++beginCalls;            // audioMasterBeginEdit
    if (opcode == 44) ++endCalls;              // audioMasterEndEdit
    return opcode == 1 /* audioMasterVersion */ ? 2400 : 0;
}

typedef AEffect* (*MainProc)(audioMasterCallback);

struct Instance
{
    AEffect* e = nullptr;
    std::vector<float> bufL, bufR;
    Instance(MainProc main)
    {
        e = main(host);
        e->dispatcher(e, effOpen, 0, 0, nullptr, 0.0f);
        e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, 44100.0f);
        e->dispatcher(e, effSetBlockSize, 0, 128, nullptr, 0.0f);
        e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0.0f);
        bufL.resize(128); bufR.resize(128);
    }
    ~Instance() { e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0.0f); e->dispatcher(e, effClose, 0, 0, nullptr, 0.0f); }

    // Processes one block in place. Returns the largest |out - expected| where expected = input * gain.
    float block(float amp, float expectGain = 1.0f, int n = 128)
    {
        static int t = 0;
        std::vector<float> inL(n), inR(n);
        for (int i = 0; i < n; ++i, ++t)
        {
            inL[i] = bufL[i] = amp * std::sin(0.0713f * t);
            inR[i] = bufR[i] = amp * std::sin(0.0517f * t);
        }
        float* io[2] = {bufL.data(), bufR.data()};
        e->processReplacing(e, io, io, n);
        float err = 0.0f;
        for (int i = 0; i < n; ++i)
            err = std::fmax(err, std::fmax(std::fabs(bufL[i] - inL[i] * expectGain), std::fabs(bufR[i] - inR[i] * expectGain)));
        return err;
    }
    std::string text(int p)
    {
        char s[256] = {0};
        e->dispatcher(e, effGetParamDisplay, p, 0, s, 0.0f);
        return s;
    }
    std::string order() { std::string o; for (int s = kSlot1; s <= kSlot5; ++s) o += (o.empty() ? "" : " ") + text(s); return o; }
    std::vector<uint8_t> save()
    {
        void* p = nullptr;
        VstIntPtr n = e->dispatcher(e, effGetChunk, 0, 0, &p, 0.0f);
        return std::vector<uint8_t>((uint8_t*)p, (uint8_t*)p + n);
    }
    void load(std::vector<uint8_t> c) { e->dispatcher(e, effSetChunk, 0, (VstIntPtr)c.size(), c.data(), 0.0f); }
};

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) { std::fprintf(stderr, "usage: plugin_test <drum-lab.dylib|.so>\n"); return 2; }
    void* lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { std::fprintf(stderr, "dlopen failed: %s\n", dlerror()); return 2; }
    MainProc main = (MainProc)dlsym(lib, "VSTPluginMain");
    if (!main) { std::fprintf(stderr, "VSTPluginMain not found\n"); return 2; }

    const std::string kDefault = "DUST LO-FI SAT COMP EQ";
    std::vector<uint8_t> chunk;
    {
        Instance a(main);
        // 1. Pass-through.
        float err = 0.0f;
        for (int b = 0; b < 20; ++b) err = std::fmax(err, a.block(0.5f));
        check(err == 0.0f, "default settings pass audio through bit-exact");

        // 2. Bypass with a non-unity setup.
        a.e->setParameter(a.e, kOutput, 0.0f);   // -24 dB
        a.e->setParameter(a.e, kBypass, 1.0f);
        for (int b = 0; b < 40; ++b) a.block(0.5f);                // let the 10 ms crossfade finish
        check(a.block(0.5f) < 1.0e-5f, "bypass passes the input untouched");
        a.e->setParameter(a.e, kBypass, 0.0f);
        a.e->setParameter(a.e, kOutput, 24.0f / 36.0f);            // back to 0 dB

        // 6. Meters.
        for (int b = 0; b < 40; ++b) a.block(0.5f);
        const float loud = a.e->getParameter(a.e, kMeterInL);
        const std::string loudText = a.text(kMeterInL);
        for (int b = 0; b < 400; ++b) a.block(0.0f);
        const float quiet = a.e->getParameter(a.e, kMeterInL);
        check(loud > 0.85f && loud < 0.95f, ("input meter reads about -6 dB for a 0.5 sine: " + loudText).c_str());
        check(quiet < loud - 0.2f, "input meter falls during silence");

        // 3. Swap buttons.
        check(a.order() == kDefault, ("default order: " + a.order()).c_str());
        a.e->setParameter(a.e, kSwap12, 1.0f);
        check(a.block(0.1f) > 0.01f, "a swap tap beeps");
        check(a.order() == "LO-FI DUST SAT COMP EQ", ("tap swap 1-2: " + a.order()).c_str());
        check(a.e->getParameter(a.e, kSwap12) == 1.0f, "the plugin leaves the button where the host put it");
        a.e->setParameter(a.e, kSwap12, 0.0f);   // second tap flips the button back: swaps again
        a.block(0.1f);
        check(a.order() == kDefault, ("second tap on swap 1-2 swaps back: " + a.order()).c_str());
        a.e->setParameter(a.e, kSwap12, 1.0f);
        a.block(0.1f);
        a.e->setParameter(a.e, kSwap45, 1.0f);
        a.block(0.1f);
        a.e->setParameter(a.e, kSwap23, 1.0f);
        a.block(0.1f);
        check(a.order() == "LO-FI SAT DUST EQ COMP", ("tap swap 4-5 then 2-3: " + a.order()).c_str());
        chunk = a.save();   // saved with swap 1-2, 2-3, 4-5 buttons On

        // 8. Notify routes.
        for (int b = 0; b < 40; ++b) a.block(0.5f);
        automateCalls = updateCalls = 0;
        for (int b = 0; b < 400; ++b) a.block(0.5f);              // ~1.2 s
        check(automateCalls == 0 && updateCalls == 0, "Notify Off: the host is never called");
        a.e->setParameter(a.e, kNotify, 1.0f / 4.0f);             // Automate
        automateCalls = updateCalls = 0;
        for (int b = 0; b < 400; ++b) a.block(0.5f);
        check(automateCalls > 100 && automateCalls < 1000 && updateCalls == 0,
              ("Notify Automate: throttled automate calls (" + std::to_string(automateCalls) + " in 1.2 s)").c_str());
        a.e->setParameter(a.e, kNotify, 2.0f / 4.0f);             // Upd Display
        automateCalls = updateCalls = 0;
        for (int b = 0; b < 400; ++b) a.block(0.5f);
        check(automateCalls == 0 && updateCalls >= 4 && updateCalls <= 6,
              ("Notify Upd Display: about 4 per second (" + std::to_string(updateCalls) + " in 1.2 s)").c_str());

        // 9. Editor (M1c).
        check((a.e->flags & effFlagsHasEditor) != 0, "plugin reports a native editor");
        ERect* r = nullptr;
        check(a.e->dispatcher(a.e, effEditGetRect, 0, 0, &r, 0.0f) == 1 && r && r->right == 1280 && r->bottom == 628,
              "editor rect is 1280 x 628");
        a.e->setParameter(a.e, kNotify, 1.0f);                    // Gesture, no idle yet: audio thread
        automateCalls = beginCalls = endCalls = 0;
        for (int b = 0; b < 400; ++b) a.block(0.5f);
        check(automateCalls > 100 && beginCalls == automateCalls && endCalls == automateCalls,
              "Notify Gesture: each automate call is wrapped in begin/end edit");
        // Idle calls arrive (UI thread): the audio thread stops notifying, the idle tick takes over.
        a.e->dispatcher(a.e, effEditIdle, 0, 0, nullptr, 0.0f);
        a.block(0.5f);
        automateCalls = 0;
        for (int b = 0; b < 40; ++b) a.block(0.5f);              // no idle calls in between...
        int audioCalls = automateCalls;
        automateCalls = 0;
        for (int b = 0; b < 400; ++b) { a.e->dispatcher(a.e, effEditIdle, 0, 0, nullptr, 0.0f); a.block(0.5f); }
        check(audioCalls == 0 || audioCalls < 30, "audio thread stops notifying while idle calls arrive");
        check(automateCalls > 0, ("idle tick sends automate calls (" + std::to_string(automateCalls) + ")").c_str());
        a.e->setParameter(a.e, kNotify, 0.0f);
    }
    {
        // 4. Project reload into a fresh instance.
        Instance b(main);
        check(b.order() == kDefault, "fresh instance starts in the default order");
        b.load(chunk);
        b.e->dispatcher(b.e, effMainsChanged, 0, 0, nullptr, 0.0f);
        b.e->dispatcher(b.e, effMainsChanged, 0, 1, nullptr, 0.0f);
        b.block(0.1f);
        check(b.order() == "LO-FI SAT DUST EQ COMP", ("order restored from saved state: " + b.order()).c_str());
        // 7. The restored buttons are On; that must not count as taps.
        for (int k = 0; k < 20; ++k) b.block(0.1f);
        check(b.order() == "LO-FI SAT DUST EQ COMP", ("restored button values are not taps: " + b.order()).c_str());

        // 5. Corrupt order bytes (last 4 bytes of the chunk are the packed order).
        std::vector<uint8_t> bad = chunk;
        for (size_t i = bad.size() - 4; i < bad.size(); ++i) bad[i] = 0xFF;
        b.load(bad);
        b.e->dispatcher(b.e, effMainsChanged, 0, 0, nullptr, 0.0f);
        b.e->dispatcher(b.e, effMainsChanged, 0, 1, nullptr, 0.0f);
        b.block(0.1f);
        check(b.order() == kDefault, ("corrupt order falls back to default: " + b.order()).c_str());
    }

    std::printf("\n%s (%d failure%s)\n", failures ? "FAIL" : "PASS", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
