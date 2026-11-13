// DX7 Probe - a hardware test instrument by dBerg Beats
//
// PURPOSE
//   Not a DX7. This plugin answers, on a real MPC Live II, whether the planned
//   "DX7 patch player" can use the MPC's own preset selector for its patches
//   (see plans/dx7-native-presets.md). It registers 500 built-in programs the
//   same way the real plugin will, and plays a simple tone whose pitch tells
//   you which program is active:
//
//       program i  ->  name "NNN Probe +Xst",  pitch = played note + X semitones,
//                      X = (i % 25) - 12      (so 000 = -12st, 012 = +0st, 024 = +12st)
//
// SIGNAL FLOW
//   MIDI notes -> 8 voices (sine + one overtone, AD-R envelope) -> volume -> L/R
//
// HOW PATCH SELECTION WORKS (the part under test)
//   * addProgram(name, {}) with an EMPTY value list: selecting a program changes
//     no parameter, so the user's Volume/Release stay put.
//   * The MPC's selector calls setProgram(i) on the UI thread; the framework then
//     calls reset() on the audio thread, where currentProgram() is read and the
//     "voice" (here just a pitch offset) is swapped in.
//   * The active patch index is also written to the extra state chunk, the way
//     the real plugin will store the full 155-byte DX7 voice. A project load
//     brings back the chunk's patch whatever order the host restores the program
//     number and the chunk in.
//   * The "Patch" parameter is the fallback selector: turning it selects a patch
//     without going through the preset list (tests data-wheel stepping), and it
//     also mirrors the active patch (tests whether plugin-side changes redraw).
//   * The "Recall" parameter shows the last four selection events, newest last:
//       C = state chunk loaded       S = program set to the chunk's own patch (kept)
//       P = program changed           K = Patch knob changed the patch
//
// PARAMETERS (ids are permanent)
//   0 volume   Volume   dB   master level (harmless when the MPC nudges param 0)
//   1 release  Release  ms   note release time
//   2 patch    Patch    -    active patch / fallback selector, shows the patch name
//   3 recall   Recall   -    read-only diagnostic (see above)
//   4 hostask  Host Asks -   read-only diagnostic: did the MPC ask about preset CATEGORIES?
//       - = nothing   C = canDo "midiProgramNames"   D = effGetNumProgramCategories (old VST2)
//       M = a MIDI program name/category opcode (62-66)   U = some other, undocumented canDo string
//       Recorded by a thin wrapper around the framework's dispatcher (see the end of this file);
//       the answers sent back are unchanged, so the host sees a plain SDK plugin.

#include "mpc_plugin.h"
#include "dsp/oscillator.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

enum ParamIndex
{
    kVolume = 0,
    kRelease,
    kPatch,
    kRecall,
    kHostAsks,
    kNumParams
};

constexpr int   kNumPatches = 500;
constexpr int   kNumVoices  = 8;

// Event codes kept in the Recall history (4 bits each, newest in the low nibble).
enum RecallEvent : uint32_t { kEvNone = 0, kEvChunk = 1, kEvSame = 2, kEvProgram = 3, kEvKnob = 4 };

int patchSemitones(int patch) { return (patch % 25) - 12; }

struct Voice
{
    int      note = -1;
    float    velocity = 0.0f;
    float    phase = 0.0f, phaseInc = 0.0f;
    float    level = 0.0f;       // envelope level
    bool     held = false;
    bool     active = false;
    uint32_t order = 0;
};

} // namespace

class DX7Probe : public mpc::Plugin
{
public:
    DX7Probe() : mpc::Plugin(makeInfo())
    {
        mpc::dsp::WavetableSine::lookup(0.0f);   // build the shared sine table now, not on the audio thread
        addParam(mpc::floatParam("volume",  "Volume",  -40.0f, 6.0f, -6.0f, "dB", 1));
        addParam(mpc::logParam  ("release", "Release", 5.0f, 3000.0f, 250.0f, "ms", 0));
        addParam(mpc::intParam  ("patch",   "Patch",   0, kNumPatches - 1, 0));
        mpc::Param recall = mpc::intParam("recall", "Recall", 0, 1, 0);
        recall.automatable = false;
        addParam(recall);
        mpc::Param asks = mpc::intParam("hostask", "Host Asks", 0, 1, 0);
        asks.automatable = false;
        addParam(asks);

        // 500 programs with empty value lists: names only. The real plugin will
        // generate these from the user's .syx files.
        for (int i = 0; i < kNumPatches; ++i)
        {
            char name[32];
            std::snprintf(name, sizeof(name), "%03d Probe %+dst", i, patchSemitones(i));
            addProgram(name, {});
            names_[i] = name;
        }
    }

    void prepare(double sampleRate, int) override { sampleRate_ = (float)sampleRate; }

    // Audio thread after setProgram()/state load (and on resume, UI thread, before processing).
    void reset() override
    {
        for (Voice& v : voices_) v = Voice();

        const int prog = currentProgram();
        const int staged = stagedPatch_.exchange(-1, std::memory_order_acq_rel);
        if (staged >= 0)
        {
            // A project/preset chunk arrived: its patch wins. Absorb whatever program the
            // host has set so far; if the host restores the program number afterwards and it
            // names this same patch, keep the chunk's voice (the real plugin stores the voice).
            selectPatch(staged);
            seenProgram_ = prog;
            chunkPatch_ = staged;
            pushEvent(kEvChunk);
        }
        else if (prog != seenProgram_)
        {
            seenProgram_ = prog;
            if (prog == chunkPatch_) pushEvent(kEvSame);           // host restoring the saved program
            else { selectPatch(prog); pushEvent(kEvProgram); }     // the user picked a preset
            chunkPatch_ = -1;
        }
    }

    void process(mpc::ProcessContext& ctx) override
    {
        // Fallback selector: the Patch parameter moved (data wheel, knob, touch).
        const int requested = requestedPatch_.load(std::memory_order_relaxed);
        if (requested != activePatch_)
        {
            for (Voice& v : voices_) v.held = false;   // let sounding notes release
            activePatch_ = requested;
            pushEvent(kEvKnob);
        }

        const float gainTarget = std::pow(10.0f, get(kVolume) / 20.0f) * 0.25f;
        const float releaseCoef = std::exp(-1.0f / (0.001f * get(kRelease) * sampleRate_));
        const float attackStep = 1.0f / (0.004f * sampleRate_);   // 4 ms
        const float pitchRatio = std::pow(2.0f, patchSemitones(activePatch_) / 12.0f);

        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        int ev = 0;
        for (int i = 0; i < ctx.numFrames; ++i)
        {
            while (ev < ctx.numMidiEvents && ctx.midi[ev].sampleOffset <= i) handleMidi(ctx.midi[ev++], pitchRatio);

            gain_ += 0.002f * (gainTarget - gain_);
            float mix = 0.0f;
            for (Voice& v : voices_)
            {
                if (!v.active) continue;
                if (v.held) v.level = std::fmin(1.0f, v.level + attackStep);
                else { v.level *= releaseCoef; if (v.level < 1e-4f) { v.active = false; continue; } }
                const float s = mpc::dsp::WavetableSine::lookup(v.phase) + 0.3f * mpc::dsp::WavetableSine::lookup(2.0f * v.phase);
                v.phase += v.phaseInc; if (v.phase >= 1.0f) v.phase -= 1.0f;
                mix += s * v.level * v.velocity;
            }
            mix *= gain_;
            outL[i] = mix;
            if (outR) outR[i] = mix;
        }
        while (ev < ctx.numMidiEvents) handleMidi(ctx.midi[ev++], pitchRatio);
    }

    void parameterChanged(int index, float plainValue) override
    {
        if (index == kPatch) requestedPatch_.store(mpc::clamp((int)std::lround(plainValue), 0, kNumPatches - 1), std::memory_order_relaxed);
    }

    bool formatValue(int index, float plainValue, std::string& out) override
    {
        if (index == kPatch) { out = names_[mpc::clamp((int)std::lround(plainValue), 0, kNumPatches - 1)]; return true; }
        if (index == kRecall)
        {
            static const char kLetters[] = "-CSPK";
            const uint32_t h = history_.load(std::memory_order_relaxed);
            out.clear();
            for (int k = 3; k >= 0; --k)
            {
                const uint32_t e = (h >> (4 * k)) & 0xF;
                if (e != kEvNone && e < 5) out += kLetters[e];
            }
            if (out.empty()) out = "-";
            return true;
        }
        if (index == kHostAsks)
        {
            const uint32_t q = hostQueries_.load(std::memory_order_relaxed);
            out.clear();
            if (q & kAskCanDoMidiPrograms) out += 'C';
            if (q & kAskOldCategories)     out += 'D';
            if (q & kAskMidiProgramOps)    out += 'M';
            if (q & kAskOtherCanDo)        out += 'U';
            if (out.empty()) out = "-";
            return true;
        }
        return false;
    }

    // Extra state: version byte + active patch index. The real plugin stores the voice bytes here.
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        const int p = activePatch_;
        out.push_back(1);
        out.push_back((uint8_t)(p & 0xFF));
        out.push_back((uint8_t)((p >> 8) & 0xFF));
    }

    void loadExtraState(const uint8_t* d, size_t n) override
    {
        if (n < 3 || d[0] != 1) return;
        const int p = d[1] | (d[2] << 8);
        if (p >= 0 && p < kNumPatches) stagedPatch_.store(p, std::memory_order_release);
    }

    // Called by the dispatcher wrapper for every host message, on whatever thread sent it.
    void noteHostQuery(VstInt32 opcode, const void* ptr)
    {
        uint32_t bit = 0;
        if (opcode == effGetNumProgramCategories_Deprecated) bit = kAskOldCategories;
        else if (opcode >= effGetMidiProgramName && opcode <= effGetMidiKeyName) bit = kAskMidiProgramOps;
        else if (opcode == effCanDo && ptr != nullptr)
        {
            const char* s = static_cast<const char*>(ptr);
            static const char* const kDocumented[] = { "receiveVstEvents", "receiveVstMidiEvent", "sendVstEvents",
                                                       "sendVstMidiEvent", "receiveVstTimeInfo", "bypass", "MPE", "offline" };
            if (std::strcmp(s, "midiProgramNames") == 0) bit = kAskCanDoMidiPrograms;
            else
            {
                bit = kAskOtherCanDo;
                for (const char* k : kDocumented) if (std::strcmp(s, k) == 0) { bit = 0; break; }
            }
        }
        if (bit) hostQueries_.fetch_or(bit, std::memory_order_relaxed);
    }

private:
    enum : uint32_t { kAskCanDoMidiPrograms = 1, kAskOldCategories = 2, kAskMidiProgramOps = 4, kAskOtherCanDo = 8 };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo info;
        info.name         = "DX7 Probe";
        info.vendor       = "dBerg Beats";
        info.uniqueId     = MPC_FOURCC('D', 'n', 'i', 'R');   // = plugin.json "uid"
        info.version      = 1000;
        info.isInstrument = true;
        info.numInputs    = 0;
        info.numOutputs   = 2;
        return info;
    }

    // Audio thread (or UI thread before processing starts).
    void selectPatch(int p)
    {
        activePatch_ = mpc::clamp(p, 0, kNumPatches - 1);
        requestedPatch_.store(activePatch_, std::memory_order_relaxed);
        if (getInt(kPatch) != activePatch_) set(kPatch, (float)activePatch_);   // mirror into the Patch parameter
    }

    void pushEvent(uint32_t e)
    {
        history_.store(((history_.load(std::memory_order_relaxed) << 4) | e) & 0xFFFFu, std::memory_order_relaxed);
    }

    void handleMidi(const mpc::MidiEvent& e, float pitchRatio)
    {
        if (e.isNoteOn())
        {
            Voice* best = &voices_[0];
            for (Voice& v : voices_)
            {
                if (!v.active) { best = &v; break; }
                if (v.order < best->order) best = &v;
            }
            Voice& v = *best;
            v.note = e.note();
            v.velocity = e.velocity() / 127.0f;
            v.phase = 0.0f;
            v.phaseInc = mpc::noteToHz((float)e.note()) * pitchRatio / sampleRate_;
            v.level = 0.0f;
            v.held = true;
            v.active = true;
            v.order = ++noteCounter_;
        }
        else if (e.isNoteOff())
        {
            for (Voice& v : voices_) if (v.active && v.note == e.note()) v.held = false;
        }
        else if (e.isAllNotesOff())
        {
            for (Voice& v : voices_) v.held = false;
        }
    }

    std::string names_[kNumPatches];
    Voice voices_[kNumVoices];
    float sampleRate_ = 44100.0f;
    float gain_ = 0.0f;
    uint32_t noteCounter_ = 0;

    int activePatch_ = 0;                 // audio thread
    int seenProgram_ = 0;                 // audio thread: last program number acted on
    int chunkPatch_ = -1;                 // audio thread: patch from the last chunk, until a program change
    std::atomic<int> stagedPatch_{-1};    // UI -> audio: patch from a loaded chunk
    std::atomic<int> requestedPatch_{0};  // UI -> audio: Patch parameter
    std::atomic<uint32_t> history_{0};    // Recall diagnostic
    std::atomic<uint32_t> hostQueries_{0}; // Host Asks diagnostic
};

// ---------------------------------------------------------------------------
// Entry point: the same as MPC_PLUGIN_ENTRY(DX7Probe), plus a wrapper around the
// framework's dispatcher that records category-related host questions before
// passing every message on unchanged. Probe-only; the real plugin uses the macro.
// ---------------------------------------------------------------------------
static VstIntPtr probeDispatcher(AEffect* e, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt)
{
    if (e != nullptr && e->object != nullptr && opcode != effClose)
        static_cast<DX7Probe*>(static_cast<mpc::Plugin*>(e->object))->noteHostQuery(opcode, ptr);
    return mpc::detail::dispatcher(e, opcode, index, value, ptr, opt);
}

extern "C" MPC_EXPORT AEffect* VSTPluginMain(audioMasterCallback host)
{
    if (host != nullptr && host(nullptr, audioMasterVersion, 0, 0, nullptr, 0.0f) == 0)
        return nullptr;   // host is VST1 only
    AEffect* e = mpc::detail::createEffect(new DX7Probe(), host);
    if (e != nullptr) e->dispatcher = &probeDispatcher;
    return e;
}

#if defined(__APPLE__)
extern "C" MPC_EXPORT AEffect* main_macho(audioMasterCallback host) { return VSTPluginMain(host); }
#endif
