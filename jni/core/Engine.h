// The Tafel engine: one audio thread (OpenSL ES buffer-queue callback), all modules, the Tap input,
// the patch matrix, the clock, the master chain and the recorder.
#pragma once
#include "Module.h"
#include "Master.h"
#include <atomic>
#include <mutex>
#include <thread>
#include <string>
#include <semaphore.h>

namespace tf
{
// master parameter ids (Engine::mprm)
enum MasterParam
{
    // 2..7 were Quell's (removed 2026-12-03): kept as free slots so the ids after them don't move
    MP_VOLUME = 0, MP_SOFT, MP_FREE2, MP_FREE3, MP_FREE4, MP_FREE5, MP_FREE6,
    MP_FREE7, MP_GLUE_ON, MP_GLUE, MP_TILT, MP_LIMIT_ON, MP_CEILING, MP_BPM, MP_SWING, MP_TAP_GAIN,
    MP_TAP_MONITOR, MP_TAP_AUTO, MP_THREADS, MP_GUARD, MP_QCAP, MP_COUNT
};

// master state ids (Engine::mst) read by the UI
enum MasterState
{
    MS_CPU = 0, MS_PEAK_L, MS_PEAK_R, MS_QUELL_RED, MS_GLUE_GR, MS_LIMIT_GR, MS_TAP_FILL, MS_TAP_PEAK, MS_UNDERRUNS,
    MS_REC_SECONDS, MS_BEAT, MS_TAP_RATE, MS_FOLLOW, MS_CLIPS, MS_XRUN_MS,
    MS_QUALITY = 15,   // overload guard: 1 = full quality, down to 0.5 under pressure
    MS_GUARD_SEQ = 16, // increments on every guard action
    MS_GUARD_WHAT = 17,// last action: 1 = quality lowered, 2 = quality restored, 100+id = module stopped
    MS_THREADS = 18,   // 1 or 2 audio threads in use
    MS_CPU_PEAK = 19,  // worst callback load in the last second
    MS_XRUNS = 20,     // audible dropouts: the output queue ran dry (gap between callbacks > 2 buffers)
    MS_WAIT_PEAK = 21, // longest wait for the second core in the last second (ms)
    MS_CB_PEAK = 22,   // longest audio callback in the last second (ms)
    MS_PRIO = 23,      // the worker thread's nice value (should be -19)
    MS_REC_DROPS = 24, // recorder blocks lost because the file writer fell behind (should stay 0)
    MS_QUELL_BANDS = 32, MS_MOD_PEAK = 64, MS_MOD_CPU = 80, MS_MOD_PEAKMS = 96, MS_COUNT = 112
};

class SpscFloat // single producer / single consumer stereo ring (interleaved), used for the Tap and the recorder
{
public:
    void init(int frames) { buf.assign((size_t)frames * 2, 0.0f); size = frames; r.store(0); w.store(0); }
    int fill() const { return (int)(w.load(std::memory_order_acquire) - r.load(std::memory_order_acquire)); }
    int space() const { return size - fill(); }
    bool write(const float* inter, int frames)
    {
        if (space() < frames) return false;
        int64_t wp = w.load(std::memory_order_relaxed);
        for (int i = 0; i < frames; ++i)
        {
            const size_t k = (size_t)((wp + i) % size) * 2;
            buf[k] = inter[2 * i];
            buf[k + 1] = inter[2 * i + 1];
        }
        w.store(wp + frames, std::memory_order_release);
        return true;
    }
    int read(float* inter, int frames)
    {
        const int n = std::min(frames, fill());
        int64_t rp = r.load(std::memory_order_relaxed);
        for (int i = 0; i < n; ++i)
        {
            const size_t k = (size_t)((rp + i) % size) * 2;
            inter[2 * i] = buf[k];
            inter[2 * i + 1] = buf[k + 1];
        }
        r.store(rp + n, std::memory_order_release);
        return n;
    }
    void skip(int frames) { r.store(r.load() + std::min(frames, fill())); }
    void clear() { r.store(w.load()); }

private:
    std::vector<float> buf;
    int size = 0;
    std::atomic<int64_t> r { 0 }, w { 0 };
};

class Engine
{
public:
    static Engine& get();

    bool start(int bufferFrames);
    int outBuffers = 4; // queued output buffers (set before start): more = more slack for CPU/scheduling spikes
    void stop();

    // module management (UI thread)
    Module* module(int id) { return (id >= 0 && id < kMaxModules) ? mods[id] : nullptr; }
    void setPower(int id, bool on);   // a powered module is processed every block
    bool power(int id) const { return id >= 0 && id < kMaxModules && on[id].load(); }

    // events (any non-audio thread)
    void post(const Event& e);

    // routing gains: route[src][dst] (src/dst = module ids, dst may be M_MASTER)
    std::atomic<float> route[kMaxModules][kMaxModules];

    // Tap input (one producer at a time; tapLock serialises producers)
    void tapPush(const short* inter, int frames, int channels, int sampleRate);
    void tapPushFloat(const float* inter, int frames, int channels, int sampleRate);
    void tapFlush();
    std::mutex tapLock;
    std::atomic<int> tapSourceRate { 44100 };
    std::atomic<bool> tapLive { false };
    std::atomic<int> tapTarget { 3072 }; // live jitter-buffer target in frames (link: small; radio: large) // live stream: drift-correct toward a small fill; files: exact rate
    int tapSpace() const { return tapRing.space(); }
    int tapFill() const { return tapRing.fill(); }

    // recorder
    bool recStart(const std::string& path);
    void recStop();
    std::atomic<bool> recording { false };

    std::atomic<float> mprm[MP_COUNT];
    std::atomic<float> mst[MS_COUNT];
    std::atomic<float> follow { 0 }, followOnset { 0 };
    std::atomic<float> quality { 1.0f };  // overload guard scale, modules may read EngineApi::quality()
    std::atomic<int> focusMod { -1 };    // the app on screen (never stopped by the guard; may be a shareCode = two)
    std::atomic<int> focusMod2 { -1 };   // its partner when one screen plays two modules (kt1 · cassetter)
    std::atomic<int> settle { 0 };       // callbacks left in which the guard ignores start-up load
    int prioHold = 0;                    // guard: seconds overloaded at the floor (neurosonde / obliqsound may go after 10)

    Clock clock;
    // tap history: last 30 s of the Tap bus (after tap gain), for grab/capture by modules and the UI
    static constexpr int kHist = 44100 * 30;
    std::vector<float> histL, histR;
    std::atomic<int> histW { 0 };

    void render(float* outInterleaved, int frames); // audio thread
    void sendNoteNow(int toModule, int type, int tag, float pitch, float vel, float z, int offset = 0);

    // freed-later list: buffers handed back by modules (freed on the UI thread)
    void collectGarbage();
    void trash(SampleBuf* s);
    std::atomic<SampleBuf*> trashq[64];
    // samples waiting to be adopted by a module (posted as EV_ADOPT, a = slot, b = pending index)
    std::atomic<SampleBuf*> pending[32];
    bool postSample(int module, int slot, SampleBuf* s); // any non-audio thread
    // the same sound for two modules at once (Grainfield's clouds + paths): `code` = module | (second module + 1) << 8
    // (a plain id posts to that module only). Each module gets its own copy (they own what they adopt); with two,
    // the sound is cut to 30 s (the clouds' buffer) so both hold exactly the same sound.
    static int shareCode(int a, int b) { return (a & 0xff) | ((b + 1) & 0xff) << 8; }
    bool postSampleShared(int code, int slot, SampleBuf* s); // any non-audio thread
    SampleBuf* grabTap(float seconds);                  // copy of the last N seconds of the Tap (UI thread)

    // test hook: render offline without OpenSL (host tests, self-test)
    void renderOffline(float* outInterleaved, int frames) { render(outInterleaved, frames); }
    bool initModules();

private:
    Engine();
    void processBlock(float* L, float* R, int n);
    void runModule(int id, int n, float* inLb, float* inRb);
    void workerLoop();
    void guard(float load);
    void handleEvents();
    void tapRead(float* l, float* r, int n);

    Module* mods[kMaxModules] = {};
    std::atomic<bool> on[kMaxModules];
    bool wasOn[kMaxModules] = {};

    // module-to-module notes while two cores run modules (delivered at the start of the next block)
    static constexpr int kXq = 256;
    Event xq[kXq];
    std::atomic<int> xqN { 0 };
    std::atomic<bool> parallel { false }; // modules of this block run on two cores

    // event ring (MPSC via producer mutex)
    static constexpr int kEv = 4096;
    Event evBuf[kEv];
    std::atomic<int> evR { 0 }, evW { 0 };
    std::mutex evLock;

    // buffers: out = this block, prev = last block (what other modules read: lets two cores run modules at once)
    float outL[kMaxModules][kMaxBlock], outR[kMaxModules][kMaxBlock];
    float prevL[kMaxModules][kMaxBlock], prevR[kMaxModules][kMaxBlock];
    float winL[kMaxBlock], winR[kMaxBlock];
    float cost[kMaxModules] = {};   // smoothed microseconds per block, per module
    float costPeak[kMaxModules] = {}; // worst block this second (us)
    float waitPeak = 0, cbPeak = 0;
    // second core
    std::thread worker;
    sem_t workSem;
    std::atomic<int> workDone { 1 };
    std::atomic<bool> workRun { false };
    int wList[kMaxModules], wN = 0, curN = 0;
    float masterCost = 0;
    // guard
    int overCount = 0, underCount = 0, hardCount = 0, peakWin = 0, lastXruns = 0, xrunStrikes = 0;
    float loadPeak = 0;
    float inL[kMaxBlock], inR[kMaxBlock], tapL[kMaxBlock], tapR[kMaxBlock], busL[kMaxBlock], busR[kMaxBlock];

    // tap
    SpscFloat tapRing;
    double tapPhase = 0;      // resampler read phase (fractional source frames)
    float tapHistBuf[8] = {}; // last 4 stereo source frames for cubic interpolation
    float tapRatio = 1.0f;
    bool tapPrimed = false;
    float tapScratch[4096];
    int tapIdle = 0;

    MasterChain master;
    SpscFloat recRing;
    std::thread recThread;
    std::atomic<bool> recRun { false };
    std::string recPath;
    std::atomic<int64_t> recFrames { 0 };

    int order[kMaxModules];
    int nOrder = 0;
    float cpuAvg = 0;
    int underruns = 0;
    float peakHold[2] = {};
    int clips = 0;
    void* sl = nullptr; // OpenSL state (Engine.cpp)
    friend struct EngineApi;
};
}
