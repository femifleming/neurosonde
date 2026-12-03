// Tafel module interface.
//
// A Module is one app's sound engine. Every module lives in the single native Engine (one audio
// thread, OpenSL ES output, 44.1 kHz stereo). Rules:
//   * process(), onEvent(), adoptSample() and every callback below run on the AUDIO thread unless
//     marked otherwise. No allocation, no locks, no file/network I/O there.
//   * Parameters: declare them in specs() (name, range, default, curve). The UI reads them by NAME
//     through JNI and builds presets automatically. Read them in the audio thread with p(id).
//     Parameter writes come from the UI thread straight into the atomic array (no queue).
//   * Touch / notes / commands arrive through the engine's event queue and are delivered with
//     onEvent() at the start of a block (audio thread).
//   * State (playheads, meters, grain positions...) goes OUT through st[] (atomic floats) which the
//     UI polls ~30x/s. Bigger read-only arrays: readArray() (called on the UI thread; must only read).
//   * Samples (decoded on a Java thread) arrive whole with adoptSample(); the module takes the
//     pointer and returns the one it replaces (the engine frees it later off the audio thread).
#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

namespace tf
{
constexpr int kMaxParams = 192;
constexpr int kMaxState = 1024;
constexpr int kMaxModules = 16;
constexpr int kMaxBlock = 512;
constexpr float kSR = 44100.0f;

// module ids (also routing node ids; 0 = Tap, kMaster = master bus)
enum ModId
{
    // 6 (convosolution), 11 (seaflake grid) and 12 (balloon shop) were removed 2026-12-03: free ids, never reused
    // for something else so old sessions can't route into a stranger
    M_TAP = 0, M_PARTIALS = 1, M_GRAINFIELD = 2, M_TANTRI = 3, M_ONEIRO = 4, M_SONDU = 5 /* soundgrain (stereo) */,
    M_OPENPROC = 7, M_CASSETTER = 8, M_NEURO = 9, M_OBLIQ = 10, M_KIT = 13 /* faltung kt1 */, M_SPREEK = 14 /* spreekbuis */,
    M_COUNT = 15, M_MASTER = 15
};

enum Curve { LIN = 0, EXP = 1, INT = 2, BOOL = 3 }; // EXP: geometric between min and max (min > 0)

struct ParamSpec
{
    const char* name;  // short unique key, e.g. "density"
    float min, max, def;
    int curve;         // Curve
    const char* unit;  // "", "Hz", "ms", "dB", "%", "st", "x" ...
    const char* label; // shown on the UI, e.g. "Density"
};

// event types delivered to onEvent()
enum EvType
{
    EV_TOUCH = 1,      // a = zone, b = action (0 down 1 move 2 up 3 cancel), c = pointer id, x,y in 0..1, z = pressure 0..1
    EV_NOTE_ON = 2,    // a = tag (unique per finger/step), x = pitch (MIDI, fractional ok), y = velocity 0..1, z = timbre 0..1
    EV_NOTE_MOVE = 3,  // a = tag, x = pitch, y = pressure 0..1, z = timbre 0..1
    EV_NOTE_OFF = 4,   // a = tag
    EV_CMD = 5,        // a = command id, x,y,z,w = args (module defined)
    EV_ALL_OFF = 6,
    EV_ADOPT = 7,      // internal: sample hand-over (handled by the engine)
};

struct Event
{
    int16_t module, type;
    int32_t a, b, c;
    float x, y, z, w;
};

struct SampleBuf
{
    std::vector<float> L, R;  // same length; mono files fill both
    int frames = 0;
    float sr = kSR;          // already resampled to 44.1k by the loader; kept for info
    std::vector<float> peaks; // 1024 min/max pairs (2048 floats) for the UI overview
    char name[96] = {};
    void buildPeaks()
    {
        const int P = 1024;
        peaks.assign(P * 2, 0.0f);
        if (frames <= 0) return;
        for (int i = 0; i < P; ++i)
        {
            int a = (int)((int64_t)i * frames / P), b = (int)((int64_t)(i + 1) * frames / P);
            if (b <= a) b = a + 1;
            if (b > frames) b = frames;
            float lo = 0, hi = 0;
            for (int k = a; k < b; ++k)
            {
                float v = 0.5f * (L[k] + R[k]);
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            peaks[i * 2] = lo;
            peaks[i * 2 + 1] = hi;
        }
    }
};

struct Clock
{
    double bpm = 110.0;
    double beat = 0.0;        // beat position at the START of the current block
    double beatsPerSample = 110.0 / 60.0 / kSR;
    bool running = true;
    float swing = 0.0f;       // 0..0.5 (16th swing)
};

class Engine;

class Module
{
public:
    virtual ~Module() {}
    virtual int id() const = 0;
    virtual const char* name() const = 0;
    virtual const ParamSpec* specs(int& count) const = 0;
    virtual bool takesInput() const { return false; } // effects: routed audio arrives in inL/inR
    // false: the input is only recorded / analysed, not heard through this module (e.g. Cassetter), so
    // routing the Tap into it doesn't auto-mute the Tap's dry sound
    virtual bool passesInput() const { return true; }
    // whether a fresh session routes the Tap into this module (effects: yes; recorders: no)
    virtual bool tapByDefault() const { return takesInput(); }
    virtual void prepare() {}                          // called once (not audio thread), after params set to defaults
    // inL/inR: routed input (zeros if none). Write outL/outR (overwrite, not add).
    virtual void process(const float* inL, const float* inR, float* outL, float* outR, int n) = 0;
    virtual void onEvent(const Event& e) {}
    virtual SampleBuf* adoptSample(int slot, SampleBuf* s) { return s; } // return the buffer to free (old one, or s if refused)
    virtual int readArray(int which, float* out, int max) { return 0; }  // UI thread, read only
    virtual void reset() {}                                              // audio thread: silence everything (power off)
    // NOT the audio thread: called by Engine::setPower(id, true) just before an app that was off starts. Touch the
    // big buffers (voices, delay lines, tables) so page faults / swap-ins happen here, not in the first audio block.
    virtual void warm() {}
    // helper for warm(): read one float per 4 KB page of a buffer
    static void touch(const void* p, size_t bytes)
    {
        const volatile char* c = (const volatile char*)p;
        char sink = 0;
        for (size_t i = 0; i < bytes; i += 4096) sink ^= c[i];
        if (bytes) sink ^= c[bytes - 1];
        (void)sink;
    }

    // helpers -------------------------------------------------------------------------------
    float p(int i) const { return prm[i].load(std::memory_order_relaxed); }
    void setState(int i, float v) { st[i].store(v, std::memory_order_relaxed); }

    std::atomic<float> prm[kMaxParams];
    std::atomic<float> st[kMaxState];
    Engine* eng = nullptr;

    void initDefaults()
    {
        int n = 0;
        const ParamSpec* s = specs(n);
        for (int i = 0; i < kMaxParams; ++i) prm[i].store(i < n ? s[i].def : 0.0f);
        for (int i = 0; i < kMaxState; ++i) st[i].store(0.0f);
    }
};

// engine services a module may call from the audio thread
struct EngineApi
{
    static Clock& clock();
    static float follow();                                     // Listen-mode loudness 0..1
    static float followOnset();                                // 1 on a detected onset (decays)
    static float quality();                                    // 1 normal .. 0.5 when the CPU is overloaded: cut voices/grains
    static float quality(int forModule);                       // the same for a given app (threads of its own: pass its id)
    static void sendNote(int toModule, int type, int tag, float pitch, float vel, float z); // audio thread only
    // the same, at a sample offset into the current block (passed to the receiver as Event::w). With one audio core
    // the note arrives at once (a sender earlier in the processing order reaches the receiver in the same block);
    // with two cores it is queued to the start of the next block, offset 0 (the receiver may be running right then).
    static void sendNoteAt(int toModule, int type, int tag, float pitch, float vel, float z, int offset); // audio thread only
    static const float* tapHistory(int& size, int& writePos);  // rolling 30 s Tap history (mono L/R interleaved? no: L then R)
    static const float* tapHistoryR();
};

Module* createModule(int id); // Registry.cpp

// thread priorities: call at the top of a module's own threads. Learning / analysis / building threads run at
// background priority so they can never starve the two audio threads (which run at -19 / -16).
void threadBackground();   // nice +10
void threadAudioHelper();  // nice -16 (a thread the audio thread waits for, e.g. a convolution tail)
}
