#include "Engine.h"
#include <chrono>
#include <cstdio>
#include <ctime>
#include <sys/resource.h>
#include <unistd.h>
#include <sched.h>
#ifdef __ANDROID__
#include <sys/syscall.h>
#endif
#ifdef __ANDROID__
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <android/log.h>
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "tafel", __VA_ARGS__)
#else
#define LOGI(...) do { fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } while (0)
#endif

namespace tf
{
// ------------------------------------------------------------------------------------------------
// EngineApi (module services)
Clock& EngineApi::clock() { return Engine::get().clock; }
float EngineApi::follow() { return Engine::get().follow.load(std::memory_order_relaxed); }
float EngineApi::followOnset() { return Engine::get().followOnset.load(std::memory_order_relaxed); }
// the module running on this thread now (runModule sets it), so quality() can answer per app
static thread_local int tlModule = -1;
// Priorities under load (the user, 2026-12-03: "prioritize the quality of neurosonde over everything", then
// obliqsound as the synth under it; the rest can be cheaper). The guard's level q steps 1 -> 0.75 -> 0.5 -> 0.25;
// every other app sheds first, obliqsound only from 0.5, neurosonde only at the last step.
float EngineApi::quality(int forModule)
{
    Engine& e = Engine::get();
    const float q = e.quality.load(std::memory_order_relaxed), cap = e.mprm[MP_QCAP].load(std::memory_order_relaxed);
    const int id = forModule >= 0 ? forModule : tlModule;
    float v;
    if (id == M_NEURO) v = q >= 0.5f ? 1.0f : 0.7f;
    else if (id == M_OBLIQ) v = q >= 0.75f ? 1.0f : (q >= 0.5f ? 0.75f : 0.5f);
    else v = q >= 1.0f ? 1.0f : (q >= 0.75f ? 0.6f : 0.5f);
    return std::min(v, cap);
}
float EngineApi::quality() { return quality(-1); }
void EngineApi::sendNote(int to, int type, int tag, float pitch, float vel, float z) { Engine::get().sendNoteNow(to, type, tag, pitch, vel, z); }
void EngineApi::sendNoteAt(int to, int type, int tag, float pitch, float vel, float z, int offset) { Engine::get().sendNoteNow(to, type, tag, pitch, vel, z, offset); }
const float* EngineApi::tapHistory(int& size, int& writePos)
{
    Engine& e = Engine::get();
    size = Engine::kHist;
    writePos = e.histW.load(std::memory_order_acquire);
    return e.histL.data();
}
const float* EngineApi::tapHistoryR() { return Engine::get().histR.data(); }

Engine& Engine::get()
{
    static Engine* e = new Engine();
    return *e;
}

static const float kMasterDefaults[MP_COUNT] = {
    0.0f,   // volume dB
    0.0f,   // limiter: clean (0) or soft (1), as on Neurosonde's gain page
    0, 0, 0, 0, 0, 0, // (Quell's, removed)
    1.0f,   // glue on
    0.3f,   // glue amount
    0.0f,   // tilt
    1.0f,   // limiter on
    -1.0f,  // ceiling (Neurosonde's default)
    110.0f, // bpm
    0.0f,   // swing
    1.0f,   // tap gain
    1.0f,   // tap monitor
    1.0f,   // tap auto monitor
    1.0f,   // audio threads: 1 (measured on the Fire HD 7: splitting across 2 cores waits on a core Android keeps busy, 0.75 vs 0.53 load)
    1.0f,   // overload guard on
    1.0f,   // quality cap: 1 full (default; the guard still lowers quality under load), 0.75 balanced, 0.5 light
};

Engine::Engine()
{
    for (int i = 0; i < MP_COUNT; ++i) mprm[i].store(kMasterDefaults[i]);
    for (int i = 0; i < MS_COUNT; ++i) mst[i].store(0);
    for (int i = 0; i < kMaxModules; ++i)
    {
        on[i].store(false);
        for (int j = 0; j < kMaxModules; ++j) route[i][j].store(0.0f);
    }
    for (auto& t : trashq) t.store(nullptr);
    for (auto& t : pending) t.store(nullptr);
    std::memset(outL, 0, sizeof(outL));
    std::memset(outR, 0, sizeof(outR));
    std::memset(prevL, 0, sizeof(prevL));
    std::memset(prevR, 0, sizeof(prevR));
    sem_init(&workSem, 0, 0);
    workRun.store(true);
    worker = std::thread([this]() { workerLoop(); });
    histL.assign(kHist, 0.0f);
    histR.assign(kHist, 0.0f);
    tapRing.init(44100 * 2);
    recRing.init(44100 * 20); // 20 s: the writer can fall behind on a busy tablet without losing audio
    master.init();
    // processing order: the drum machine and the voice first, then instruments, then effects
    // (ids 6 convosolution, 11 seaflake grid and 12 balloon shop were removed 2026-12-03; the ids stay free)
    const int ord[] = { M_KIT, M_SPREEK, M_PARTIALS, M_TANTRI, M_ONEIRO, M_OBLIQ, M_CASSETTER, M_OPENPROC,
                        M_GRAINFIELD, M_SONDU, M_NEURO };
    nOrder = (int)(sizeof(ord) / sizeof(ord[0]));
    for (int i = 0; i < nOrder; ++i) order[i] = ord[i];
}

bool Engine::initModules()
{
    for (int k = 0; k < nOrder; ++k)
    {
        const int id = order[k];
        if (mods[id]) continue;
        Module* m = createModule(id);
        if (!m) continue;
        m->eng = this;
        m->initDefaults();
        m->prepare();
        mods[id] = m;
        // default routes: every module to master; effects listen to the Tap
        route[id][M_MASTER].store(1.0f);
        if (m->takesInput() && m->tapByDefault()) route[M_TAP][id].store(1.0f);
    }
    return true;
}

void Engine::setPower(int id, bool v)
{
    if (id < 0 || id >= kMaxModules || !mods[id]) return;
    // switching on: fault the app's memory in on this (UI) thread first, so the first audio block is ordinary;
    // and give the guard ~4 s before it judges the load
    if (v && !on[id].load()) { mods[id]->warm(); settle.store(46 * 4); }
    on[id].store(v);
}

void Engine::post(const Event& e)
{
    std::lock_guard<std::mutex> g(evLock);
    const int w = evW.load(std::memory_order_relaxed), r = evR.load(std::memory_order_acquire);
    if (w - r >= kEv) return; // full: drop
    evBuf[w & (kEv - 1)] = e;
    evW.store(w + 1, std::memory_order_release);
}

void Engine::handleEvents()
{
    int r = evR.load(std::memory_order_relaxed);
    const int w = evW.load(std::memory_order_acquire);
    while (r != w)
    {
        const Event& e = evBuf[r & (kEv - 1)];
        if (e.type == EV_ADOPT)
        {
            SampleBuf* s = (e.b >= 0 && e.b < 32) ? pending[e.b].exchange(nullptr) : nullptr;
            if (s)
            {
                if (e.module >= 0 && e.module < kMaxModules && mods[e.module]) trash(mods[e.module]->adoptSample(e.a, s));
                else trash(s);
            }
            ++r;
            continue;
        }
        if (e.module >= 0 && e.module < kMaxModules && mods[e.module]) mods[e.module]->onEvent(e);
        ++r;
    }
    evR.store(r, std::memory_order_release);
}

void Engine::sendNoteNow(int to, int type, int tag, float pitch, float vel, float z, int offset)
{
    if (to < 0 || to >= kMaxModules || !mods[to] || !on[to].load(std::memory_order_relaxed)) return;
    Event e {};
    e.module = (int16_t)to;
    e.type = (int16_t)type;
    e.a = tag;
    e.x = pitch;
    e.y = vel;
    e.z = z;
    e.w = (float)std::max(0, offset);
    if (parallel.load(std::memory_order_relaxed))
    {
        // two cores: the receiver may be processing right now; hand it over at the start of the next block
        e.w = 0;
        const int k = xqN.fetch_add(1, std::memory_order_relaxed);
        if (k < kXq) xq[k] = e;
        return;
    }
    mods[to]->onEvent(e);
}

void Engine::trash(SampleBuf* s)
{
    if (!s) return;
    for (auto& t : trashq)
    {
        SampleBuf* exp = nullptr;
        if (t.compare_exchange_strong(exp, s)) return;
    }
    // queue full: leak rather than free on the audio thread
}

void Engine::collectGarbage()
{
    for (auto& t : trashq)
    {
        SampleBuf* s = t.exchange(nullptr);
        delete s;
    }
}

bool Engine::postSample(int module, int slot, SampleBuf* s)
{
    collectGarbage();
    for (int i = 0; i < 32; ++i)
    {
        SampleBuf* exp = nullptr;
        if (pending[i].compare_exchange_strong(exp, s))
        {
            Event e {};
            e.module = (int16_t)module;
            e.type = EV_ADOPT;
            e.a = slot;
            e.b = i;
            post(e);
            return true;
        }
    }
    delete s;
    return false;
}

bool Engine::postSampleShared(int code, int slot, SampleBuf* s)
{
    if (!s) return false;
    const int a = code & 0xff, b = ((code >> 8) & 0xff) - 1;
    if (b < 0 || b == a || b >= kMaxModules) return postSample(a, slot, s);
    constexpr int kCap = 44100 * 30;
    if (s->frames > kCap)
    {
        s->L.resize(kCap);
        s->R.resize(kCap);
        s->frames = kCap;
        for (int i = 0; i < 256; ++i) // fade out at the cut
        {
            const float g = (float)i / 256.0f;
            s->L[kCap - 1 - i] *= g;
            s->R[kCap - 1 - i] *= g;
        }
        s->buildPeaks();
    }
    SampleBuf* c = new SampleBuf(*s);
    const bool okA = postSample(a, slot, s);
    const bool okB = postSample(b, slot, c);
    return okA && okB;
}

SampleBuf* Engine::grabTap(float seconds)
{
    const int n = clampi((int)(seconds * 44100.0f), 64, kHist - 1);
    SampleBuf* s = new SampleBuf();
    s->L.resize(n);
    s->R.resize(n);
    s->frames = n;
    const int w = histW.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
    {
        int k = w - n + i;
        if (k < 0) k += kHist;
        s->L[i] = histL[k];
        s->R[i] = histR[k];
    }
    // short fades so a grab never clicks
    const int f = std::min(256, n / 4);
    for (int i = 0; i < f; ++i)
    {
        const float g = (float)i / f;
        s->L[i] *= g; s->R[i] *= g;
        s->L[n - 1 - i] *= g; s->R[n - 1 - i] *= g;
    }
    std::snprintf(s->name, sizeof(s->name), "tap %.1fs", seconds);
    s->buildPeaks();
    return s;
}

// ------------------------------------------------------------------------------------------------
// Tap
void Engine::tapPush(const short* inter, int frames, int ch, int rate)
{
    float tmp[1024 * 2];
    int done = 0;
    while (done < frames)
    {
        const int n = std::min(1024, frames - done);
        for (int i = 0; i < n; ++i)
        {
            const short* s = inter + (size_t)(done + i) * ch;
            const float l = s[0] * (1.0f / 32768.0f);
            tmp[2 * i] = l;
            tmp[2 * i + 1] = ch > 1 ? s[1] * (1.0f / 32768.0f) : l;
        }
        tapPushFloat(tmp, n, 2, rate);
        done += n;
    }
}

void Engine::tapPushFloat(const float* inter, int frames, int ch, int rate)
{
    tapSourceRate.store(rate);
    if (ch == 2)
    {
        if (!tapRing.write(inter, frames))
        {
            // ring full: drop the oldest (live sources must not block)
            tapRing.skip(frames);
            tapRing.write(inter, frames);
        }
    }
}

void Engine::tapFlush() { tapRing.clear(); }

void Engine::tapRead(float* l, float* r, int n)
{
    const int rate = tapSourceRate.load(std::memory_order_relaxed);
    const int fill = tapRing.fill();
    const int target = tapLive.load(std::memory_order_relaxed) ? tapTarget.load(std::memory_order_relaxed) : 2048;
    if (!tapPrimed)
    {
        if (fill >= target) tapPrimed = true;
        else
        {
            std::fill(l, l + n, 0.0f);
            std::fill(r, r + n, 0.0f);
            if (fill == 0) ++tapIdle;
            return;
        }
    }
    tapIdle = 0;
    // gentle drift correction toward the target fill
    const float base = (float)rate / 44100.0f;
    if (tapLive.load(std::memory_order_relaxed))
    {
        const float err = (float)(fill - target) / (float)target;
        tapRatio = base * (1.0f + clampf(err * 0.004f, -0.004f, 0.004f));
        if (fill > 4 * target) tapRing.skip(fill - target); // fell far behind (e.g. after a stall): jump
    }
    else tapRatio = base;
    const double endPos = tapPhase + (double)n * tapRatio;
    int consumed = (int)std::floor(endPos);
    if (consumed > 2000) consumed = 2000;
    // scratch: 4 history frames + consumed new frames
    float* s = tapScratch;
    for (int i = 0; i < 8; ++i) s[i] = tapHistBuf[i];
    const int got = tapRing.read(s + 8, consumed);
    if (got < consumed)
    {
        // underrun: hold the last value, then wait for the ring to refill
        const float hl = got > 0 ? s[8 + 2 * (got - 1)] : s[6], hr = got > 0 ? s[8 + 2 * (got - 1) + 1] : s[7];
        for (int i = got; i < consumed; ++i) { s[8 + 2 * i] = hl * 0.5f; s[8 + 2 * i + 1] = hr * 0.5f; }
        tapPrimed = false;
        mst[MS_UNDERRUNS].store(mst[MS_UNDERRUNS].load() + 1);
    }
    double pos = tapPhase;
    for (int i = 0; i < n; ++i)
    {
        const int idx = (int)pos;
        const float t = (float)(pos - idx);
        const float* a = s + 2 * idx;
        l[i] = hermite(a[0], a[2], a[4], a[6], t);
        r[i] = hermite(a[1], a[3], a[5], a[7], t);
        pos += tapRatio;
    }
    tapPhase = endPos - consumed;
    for (int i = 0; i < 8; ++i) tapHistBuf[i] = s[2 * consumed + i];
}

// ------------------------------------------------------------------------------------------------
// Recorder (writer thread drains recRing into a 16-bit WAV)
static void writeWavHeader(FILE* f, int64_t frames)
{
    const uint32_t dataBytes = (uint32_t)(frames * 4), rate = 44100, byteRate = rate * 4;
    const uint16_t ch = 2, bits = 16, align = 4, fmt = 1;
    const uint32_t riff = 36 + dataBytes, fmtLen = 16;
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); fwrite(&fmtLen, 4, 1, f); fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f);
    fwrite(&rate, 4, 1, f); fwrite(&byteRate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&dataBytes, 4, 1, f);
}

bool Engine::recStart(const std::string& path)
{
    if (recRun.load()) return false;
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    writeWavHeader(f, 0);
    recRing.clear();
    recFrames.store(0);
    recRun.store(true);
    recording.store(true);
    recThread = std::thread([this, f]() {
        threadAudioHelper(); // keep up with the audio even when every app is busy
        float buf[4096 * 2];
        short out[4096 * 2];
        int64_t total = 0;
        while (recRun.load() || recRing.fill() > 0)
        {
            const int n = recRing.read(buf, 4096);
            if (n == 0) { std::this_thread::sleep_for(std::chrono::milliseconds(5)); continue; }
            for (int i = 0; i < n * 2; ++i) out[i] = (short)std::lrint(clampf(buf[i], -1.0f, 1.0f) * 32767.0f);
            fwrite(out, sizeof(short), (size_t)n * 2, f);
            total += n;
            recFrames.store(total);
        }
        writeWavHeader(f, total);
        fclose(f);
    });
    return true;
}

void Engine::recStop()
{
    if (!recRun.load()) return;
    recording.store(false);
    recRun.store(false);
    if (recThread.joinable()) recThread.join();
}

void threadBackground()
{
#ifdef __ANDROID__
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#endif
}
void threadAudioHelper()
{
#ifdef __ANDROID__
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), -16);
#endif
}

// ------------------------------------------------------------------------------------------------
// one module: gather its input (Tap + other modules' previous block), process, guard, measure
void Engine::runModule(int id, int n, float* iL, float* iR)
{
    Module* m = mods[id];
    tlModule = id;
    const auto t0 = std::chrono::steady_clock::now();
    std::memset(iL, 0, sizeof(float) * n);
    std::memset(iR, 0, sizeof(float) * n);
    if (m->takesInput())
    {
        const float gt = route[M_TAP][id].load(std::memory_order_relaxed);
        if (gt > 0.0001f)
            for (int i = 0; i < n; ++i) { iL[i] += tapL[i] * gt; iR[i] += tapR[i] * gt; }
        for (int s = 1; s < kMaxModules; ++s)
        {
            if (s == id || !mods[s] || !on[s].load(std::memory_order_relaxed)) continue;
            const float g = route[s][id].load(std::memory_order_relaxed);
            if (g <= 0.0001f) continue;
            for (int i = 0; i < n; ++i) { iL[i] += prevL[s][i] * g; iR[i] += prevR[s][i] * g; }
        }
    }
    m->process(iL, iR, outL[id], outR[id], n);
    float pk = 0;
    for (int i = 0; i < n; ++i)
    {
        // guard: a module must never poison the bus (NaN/inf -> silence, runaway -> clamp)
        float& a = outL[id][i];
        float& b = outR[id][i];
        if (!std::isfinite(a) || !std::isfinite(b)) { a = 0; b = 0; }
        a = clampf(a, -8.0f, 8.0f);
        b = clampf(b, -8.0f, 8.0f);
        pk = std::max(pk, std::max(std::fabs(a), std::fabs(b)));
    }
    mst[MS_MOD_PEAK + id].store(std::max(pk, mst[MS_MOD_PEAK + id].load(std::memory_order_relaxed) * 0.95f));
    const float us = (float)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    cost[id] += (us - cost[id]) * 0.05f;
    if (us > costPeak[id]) costPeak[id] = us;
    mst[MS_MOD_CPU + id].store(cost[id] / ((float)n / 44100.0f * 1e6f));
}

void Engine::workerLoop()
{
#ifdef __ANDROID__
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), -19); // urgent audio, as the platform's own audio threads
    mst[MS_PRIO].store((float)getpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid)));
#endif
    while (true)
    {
        sem_wait(&workSem);
        if (!workRun.load()) break;
        denormalsOff();
        for (int i = 0; i < wN; ++i) runModule(wList[i], curN, winL, winR);
        workDone.store(1, std::memory_order_release);
    }
}

// overload guard: keep audio unbroken whatever is running. Sustained load lowers quality (modules
// read EngineApi::quality()), and if that isn't enough the most expensive app that is not on screen
// is stopped. Recovers quality slowly when there's room again.
void Engine::guard(float load)
{
    const int perSec = 46;
    if (load > loadPeak) loadPeak = load;
    if (settle.load() > 0) { settle.store(settle.load() - 1); overCount = 0; hardCount = 0; }
    bool second = false;
    if (++peakWin >= perSec)
    {
        mst[MS_CPU_PEAK].store(loadPeak); loadPeak = 0; peakWin = 0; second = true;
        mst[MS_WAIT_PEAK].store(waitPeak / 1000.0f); waitPeak = 0;
        mst[MS_CB_PEAK].store(cbPeak / 1000.0f); cbPeak = 0;
        for (int s = 0; s < kMaxModules; ++s) { mst[MS_MOD_PEAKMS + s].store(costPeak[s] / 1000.0f); costPeak[s] = 0; }
    }
    if (mprm[MP_GUARD].load() < 0.5f) { quality.store(1.0f); mst[MS_QUALITY].store(1.0f); return; }
    float q = quality.load();
    if (cpuAvg > 0.70f) { ++overCount; underCount = 0; } else if (cpuAvg < 0.45f) { ++underCount; overCount = 0; } else { overCount = 0; underCount = 0; }
    if (overCount > perSec && q > 0.25f)
    {
        q = std::max(0.25f, q - 0.25f);
        overCount = 0;
        mst[MS_GUARD_WHAT].store(1);
        mst[MS_GUARD_SEQ].store(mst[MS_GUARD_SEQ].load() + 1);
    }
    else if (underCount > perSec * 10 && q < 1.0f)
    {
        q = std::min(1.0f, q + 0.25f);
        underCount = 0;
        mst[MS_GUARD_WHAT].store(2);
        mst[MS_GUARD_SEQ].store(mst[MS_GUARD_SEQ].load() + 1);
    }
    // real dropouts heard in the last second: act now. Lower quality first; if they keep coming at the
    // lowest quality, stop the hungriest app that isn't on screen (one per 2 s) until the sound is clean.
    if (second)
    {
        const int xr = (int)mst[MS_XRUNS].load();
        const int dx = xr - lastXruns;
        lastXruns = xr;
        if (settle.load() > 0) { /* apps just started: their first blocks are expensive; don't count it */ }
        else if (dx > 0)
        {
            if (q > 0.25f)
            {
                q = std::max(0.25f, q - 0.25f);
                overCount = 0;
                mst[MS_GUARD_WHAT].store(1);
                mst[MS_GUARD_SEQ].store(mst[MS_GUARD_SEQ].load() + 1);
            }
            else if (++xrunStrikes >= 2)
            {
                xrunStrikes = 0;
                hardCount = perSec * 4; // falls through to the stop below
            }
        }
        else xrunStrikes = 0;
        // seconds spent overloaded at the lowest quality (dropouts or > 85% load): lets the priority apps go only
        // when it really lasts
        if (q <= 0.25f && settle.load() == 0 && (dx > 0 || cpuAvg > 0.85f)) ++prioHold; else prioHold = std::max(0, prioHold - 1);
    }
    quality.store(q);
    mst[MS_QUALITY].store(q);
    // hard limit: over budget for 3 s even at reduced quality -> stop the hungriest app not on screen
    if (cpuAvg > 0.85f && q <= 0.25f && settle.load() == 0) ++hardCount; else hardCount = std::max(0, hardCount - 2);
    if (hardCount > perSec * 3)
    {
        hardCount = 0;
        int worst = -1;
        float wc = 0;
        // the screen's app (a shareCode names two: grainfield's clouds + paths are both on screen; kt1 · cassetter
        // sets its partner in focusMod2)
        const int fc = focusMod.load();
        const int focus = fc < 0 ? -1 : (fc & 0xff), focus2 = fc < 0 ? -1 : ((fc >> 8) & 0xff) - 1, focus3 = focusMod2.load();
        // never neurosonde or obliqsound while another app could go instead (their priority, see quality()); and
        // they go only after the overload has lasted 10 s at the lowest quality (a start-up burst never stops them)
        const bool prioMayGo = prioHold >= 10;
        for (int pass = 0; pass < (prioMayGo ? 2 : 1) && worst < 0; ++pass)
            for (int s = 1; s < kMaxModules; ++s)
                if (mods[s] && on[s].load() && s != focus && s != focus2 && s != focus3 && (pass == 1 || (s != M_NEURO && s != M_OBLIQ)) && cost[s] > wc) { wc = cost[s]; worst = s; }
        if (worst < 0 && prioMayGo && focus > 0 && focus < kMaxModules && on[focus].load()) worst = focus;
        if (worst > 0)
        {
            prioHold = 0;
            on[worst].store(false);
            mst[MS_GUARD_WHAT].store((float)(100 + worst));
            mst[MS_GUARD_SEQ].store(mst[MS_GUARD_SEQ].load() + 1);
        }
    }
}

// ------------------------------------------------------------------------------------------------
// Render
void Engine::render(float* out, int frames)
{
    denormalsOff();
    const auto t0 = std::chrono::steady_clock::now();
    int done = 0;
    // equal blocks (960 -> 2 x 480, not 512 + 448): a module hears the others' PREVIOUS block, which only joins up
    // seamlessly when every block has the same length (unequal ones dropped / repeated samples at every boundary)
    const int nBlocks = (frames + kMaxBlock - 1) / kMaxBlock;
    const int base = frames / std::max(1, nBlocks), extra = frames - base * std::max(1, nBlocks);
    int bi = 0;
    while (done < frames)
    {
        const int n = std::min(kMaxBlock, std::min(frames - done, base + (bi++ < extra ? 1 : 0)));
        processBlock(busL, busR, n);
        for (int i = 0; i < n; ++i)
        {
            out[2 * (done + i)] = busL[i];
            out[2 * (done + i) + 1] = busR[i];
        }
        done += n;
    }
    const float us = (float)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    const float avail = (float)frames / 44100.0f * 1e6f;
    const float load = us / avail;
    if (us > cbPeak) cbPeak = us;
    cpuAvg += (load - cpuAvg) * 0.05f;
    mst[MS_CPU].store(cpuAvg);
    guard(load);
}

void Engine::processBlock(float* L, float* R, int n)
{
    handleEvents();
    // notes one module sent another while two cores were running them (last block)
    const int nx = std::min(xqN.load(std::memory_order_acquire), kXq);
    for (int i = 0; i < nx; ++i)
    {
        const Event& e = xq[i];
        if (e.module >= 0 && e.module < kMaxModules && mods[e.module] && on[e.module].load(std::memory_order_relaxed)) mods[e.module]->onEvent(e);
    }
    xqN.store(0, std::memory_order_relaxed);

    // clock
    clock.bpm = clampf(mprm[MP_BPM].load(), 30.0f, 300.0f);
    clock.swing = clampf(mprm[MP_SWING].load(), 0.0f, 0.5f);
    clock.beatsPerSample = clock.bpm / 60.0 / 44100.0;

    // tap
    tapRead(tapL, tapR, n);
    const float tg = mprm[MP_TAP_GAIN].load();
    float tpk = 0;
    int hw = histW.load(std::memory_order_relaxed);
    for (int i = 0; i < n; ++i)
    {
        tapL[i] *= tg;
        tapR[i] *= tg;
        tpk = std::max(tpk, std::max(std::fabs(tapL[i]), std::fabs(tapR[i])));
        histL[hw] = tapL[i];
        histR[hw] = tapR[i];
        if (++hw >= kHist) hw = 0;
    }
    histW.store(hw, std::memory_order_release);
    mst[MS_TAP_PEAK].store(std::max(tpk, mst[MS_TAP_PEAK].load() * 0.97f));
    mst[MS_TAP_FILL].store((float)tapRing.fill());
    mst[MS_TAP_RATE].store(tapRatio * 44100.0f);

    // modules ---------------------------------------------------------------------------------
    // In processing order (one core), or split across two cores by measured cost. Every module reads the
    // others' outputs from the PREVIOUS block (prev*), so the two cores never touch the same data; notes a
    // module sends another (kt1 steps -> cassetter tapes) go straight in on one core, queued on two (sendNoteNow).
    bool tapConsumed = false;
    curN = n;
    int list[kMaxModules], nl = 0;
    for (int k = 0; k < nOrder; ++k)
    {
        const int id = order[k];
        Module* m = mods[id];
        if (!m) continue;
        if (!on[id].load(std::memory_order_relaxed))
        {
            if (wasOn[id])
            {
                m->reset();
                std::memset(outL[id], 0, sizeof(outL[id]));
                std::memset(outR[id], 0, sizeof(outR[id]));
                std::memset(prevL[id], 0, sizeof(prevL[id]));
                std::memset(prevR[id], 0, sizeof(prevR[id]));
                wasOn[id] = false;
            }
            mst[MS_MOD_PEAK + id].store(0);
            mst[MS_MOD_CPU + id].store(0);
            continue;
        }
        wasOn[id] = true;
        if (m->takesInput() && m->passesInput() && route[M_TAP][id].load(std::memory_order_relaxed) > 0.0001f) tapConsumed = true;
        list[nl++] = id;
    }
    const bool two = mprm[MP_THREADS].load() > 1.5f && nl > 1;
    mst[MS_THREADS].store(two ? 2.0f : 1.0f);
    parallel.store(two, std::memory_order_relaxed);
    if (two)
    {
        // longest-processing-time-first split; this thread also carries the master chain
        int idx[kMaxModules];
        for (int i = 0; i < nl; ++i) idx[i] = list[i];
        std::sort(idx, idx + nl, [this](int x, int y) { return cost[x] > cost[y]; });
        float ta = masterCost, tb = 0;
        int aList[kMaxModules], aN = 0;
        wN = 0;
        for (int i = 0; i < nl; ++i)
        {
            const int id = idx[i];
            const float cst = std::max(cost[id], 1.0f);
            if (tb < ta) { wList[wN++] = id; tb += cst; }
            else { aList[aN++] = id; ta += cst; }
        }
        workDone.store(0, std::memory_order_release);
        sem_post(&workSem);
        for (int i = 0; i < aN; ++i) runModule(aList[i], n, inL, inR);
        int spins = 0;
        const auto w0 = std::chrono::steady_clock::now();
        while (!workDone.load(std::memory_order_acquire))
        {
            if (++spins > 64) sched_yield();
        }
        const float wus = (float)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - w0).count();
        if (wus > waitPeak) waitPeak = wus;
    }
    else
        for (int i = 0; i < nl; ++i) runModule(list[i], n, inL, inR);
    parallel.store(false, std::memory_order_relaxed);
    bool done[kMaxModules] = {};
    for (int s = 1; s < kMaxModules; ++s) done[s] = mods[s] && on[s].load(std::memory_order_relaxed);

    // master bus
    float mon = mprm[MP_TAP_MONITOR].load();
    if (mprm[MP_TAP_AUTO].load() > 0.5f && tapConsumed) mon = 0.0f;
    for (int i = 0; i < n; ++i) { L[i] = tapL[i] * mon; R[i] = tapR[i] * mon; }
    for (int s = 1; s < kMaxModules; ++s)
    {
        if (!done[s]) continue;
        const float g = route[s][M_MASTER].load(std::memory_order_relaxed);
        if (g <= 0.0001f) continue;
        for (int i = 0; i < n; ++i) { L[i] += outL[s][i] * g; R[i] += outR[s][i] * g; }
    }

    // master chain
    master.glue.amount = mprm[MP_GLUE].load();
    master.lim.ceiling = mprm[MP_CEILING].load();
    const auto mt0 = std::chrono::steady_clock::now();
    master.process(L, R, n, mprm[MP_VOLUME].load(), mprm[MP_SOFT].load() > 0.5f, mprm[MP_TILT].load(),
                   mprm[MP_GLUE_ON].load() > 0.5f, mprm[MP_LIMIT_ON].load() > 0.5f);
    masterCost += ((float)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - mt0).count() - masterCost) * 0.05f;
    mst[MS_GLUE_GR].store(master.glue.grDb);
    mst[MS_LIMIT_GR].store(master.lim.grDb);

    float pl = 0, pr = 0;
    for (int i = 0; i < n; ++i) { pl = std::max(pl, std::fabs(L[i])); pr = std::max(pr, std::fabs(R[i])); }
    peakHold[0] = std::max(pl, peakHold[0] * 0.95f);
    peakHold[1] = std::max(pr, peakHold[1] * 0.95f);
    mst[MS_PEAK_L].store(peakHold[0]);
    mst[MS_PEAK_R].store(peakHold[1]);

    if (recording.load(std::memory_order_relaxed))
    {
        float tmp[kMaxBlock * 2];
        for (int i = 0; i < n; ++i) { tmp[2 * i] = L[i]; tmp[2 * i + 1] = R[i]; }
        if (!recRing.write(tmp, n)) mst[MS_REC_DROPS].store(mst[MS_REC_DROPS].load() + 1);
        mst[MS_REC_SECONDS].store((float)recFrames.load() / 44100.0f);
    }

    // this block's outputs become what the modules read next block
    for (int s = 1; s < kMaxModules; ++s)
        if (done[s]) { std::memcpy(prevL[s], outL[s], sizeof(float) * n); std::memcpy(prevR[s], outR[s], sizeof(float) * n); }

    // advance clock after the block
    if (clock.running) clock.beat += clock.beatsPerSample * n;
    mst[MS_BEAT].store((float)std::fmod(clock.beat, 1024.0));
    followOnset.store(followOnset.load() * 0.9f);
    mst[MS_FOLLOW].store(follow.load());
}

// ------------------------------------------------------------------------------------------------
// OpenSL ES output
#ifdef __ANDROID__
struct SlState
{
    SLObjectItf engineObj = nullptr, mixObj = nullptr, playerObj = nullptr;
    SLEngineItf engine = nullptr;
    SLPlayItf play = nullptr;
    SLAndroidSimpleBufferQueueItf bq = nullptr;
    std::vector<short> buf[6];
    int nb = 4;
    std::vector<float> fbuf;
    int cur = 0, frames = 480;
    int64_t lastUs = 0, sentUs = 0;
    // (2026-12-03) the engine renders on its OWN thread, RING buffers ahead; the OpenSL callback only copies a
    // finished buffer. Rendering inside the callback blocked the AudioTrack thread that also refills the fast
    // mixer's 480-frame track buffer: any render near 10 ms (two busy apps, ~45% load) starved it — measured as
    // ~2% of frames underrun at AudioFlinger with Neurosonde + ObliqSound, however many buffers were queued.
    static constexpr int kRing = 6;
    std::vector<short> ring[kRing];
    int R = 2;
    std::atomic<int64_t> wr { 0 }, rd { 0 };
    std::atomic<bool> run { false };
    sem_t sem;
    std::thread th;
};

static int64_t nowUs() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static void bqCallback(SLAndroidSimpleBufferQueueItf bq, void* ctx)
{
    SlState* s = (SlState*)ctx;
    Engine& e = Engine::get();
    // a dropout = the stream fell behind real time by more than everything we had queued. Android asks for
    // buffers in bursts, so single gaps say nothing; compare the audio delivered so far with the clock.
    const int64_t t = nowUs();
    const int64_t bufUs = (int64_t)s->frames * 1000000 / 44100;
    if (s->lastUs == 0) { s->lastUs = t; s->sentUs = 0; }
    const int64_t lag = (t - s->lastUs) - s->sentUs; // how far the clock is ahead of the audio we produced
    if (lag > bufUs * (s->nb + 1)) { e.mst[MS_XRUNS].store(e.mst[MS_XRUNS].load() + 1); s->lastUs = t; s->sentUs = 0; }
    s->sentUs += bufUs;
    short* o = s->buf[s->cur].data();
    const int64_t w = s->wr.load(std::memory_order_acquire), rd = s->rd.load(std::memory_order_relaxed);
    if (w > rd)
    {
        std::memcpy(o, s->ring[rd % s->R].data(), sizeof(short) * (size_t)s->frames * 2);
        s->rd.store(rd + 1, std::memory_order_release);
    }
    else
    {
        // the renderer is late: silence this buffer (counted) rather than block the AudioTrack thread
        std::memset(o, 0, sizeof(short) * (size_t)s->frames * 2);
        if (s->run.load(std::memory_order_relaxed)) e.mst[MS_XRUNS].store(e.mst[MS_XRUNS].load() + 1);
    }
    sem_post(&s->sem);
    (*bq)->Enqueue(bq, o, (SLuint32)(s->frames * 2 * sizeof(short)));
    s->cur = (s->cur + 1) % s->nb;
}

// the render thread: keeps R buffers rendered ahead of the output
static void renderLoop(SlState* s)
{
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), -19); // urgent audio, as the platform's own audio threads
    Engine& e = Engine::get();
    while (s->run.load())
    {
        const int64_t w = s->wr.load(std::memory_order_relaxed), rd = s->rd.load(std::memory_order_acquire);
        if (w - rd >= s->R) { sem_wait(&s->sem); continue; }
        e.render(s->fbuf.data(), s->frames);
        short* o = s->ring[w % s->R].data();
        for (int i = 0; i < s->frames * 2; ++i) o[i] = (short)std::lrint(clampf(s->fbuf[i], -1.0f, 1.0f) * 32767.0f);
        s->wr.store(w + 1, std::memory_order_release);
    }
}

bool Engine::start(int bufferFrames)
{
    if (sl) return true;
    initModules();
    SlState* s = new SlState();
    s->frames = std::max(64, std::min(2048, bufferFrames));
    // the "safety" setting (2..6) is now split: OpenSL holds 2 (its callback is instant), the rest are rendered
    // ahead on the render thread (one buffer more latency than before: ~22 ms at 960 frames)
    const int total = std::max(2, std::min(6, outBuffers));
    s->nb = 2;
    s->R = std::max(1, std::min(SlState::kRing, total - 2 + 1)); // (at least one rendered ahead)
    for (auto& b : s->buf) b.assign((size_t)s->frames * 2, 0);
    for (auto& b : s->ring) b.assign((size_t)s->frames * 2, 0);
    sem_init(&s->sem, 0, 0);
    s->fbuf.assign((size_t)s->frames * 2, 0.0f);
    if (slCreateEngine(&s->engineObj, 0, nullptr, 0, nullptr, nullptr) != SL_RESULT_SUCCESS) return false;
    (*s->engineObj)->Realize(s->engineObj, SL_BOOLEAN_FALSE);
    (*s->engineObj)->GetInterface(s->engineObj, SL_IID_ENGINE, &s->engine);
    (*s->engine)->CreateOutputMix(s->engine, &s->mixObj, 0, nullptr, nullptr);
    (*s->mixObj)->Realize(s->mixObj, SL_BOOLEAN_FALSE);

    SLDataLocator_AndroidSimpleBufferQueue loc = { SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, (SLuint32)s->nb };
    SLDataFormat_PCM fmt = { SL_DATAFORMAT_PCM, 2, SL_SAMPLINGRATE_44_1, SL_PCMSAMPLEFORMAT_FIXED_16, SL_PCMSAMPLEFORMAT_FIXED_16,
                             SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT, SL_BYTEORDER_LITTLEENDIAN };
    SLDataSource src = { &loc, &fmt };
    SLDataLocator_OutputMix outLoc = { SL_DATALOCATOR_OUTPUTMIX, s->mixObj };
    SLDataSink sink = { &outLoc, nullptr };
    const SLInterfaceID ids[] = { SL_IID_BUFFERQUEUE };
    const SLboolean req[] = { SL_BOOLEAN_TRUE };
    if ((*s->engine)->CreateAudioPlayer(s->engine, &s->playerObj, &src, &sink, 1, ids, req) != SL_RESULT_SUCCESS)
    {
        LOGI("CreateAudioPlayer failed");
        return false;
    }
    (*s->playerObj)->Realize(s->playerObj, SL_BOOLEAN_FALSE);
    (*s->playerObj)->GetInterface(s->playerObj, SL_IID_PLAY, &s->play);
    (*s->playerObj)->GetInterface(s->playerObj, SL_IID_BUFFERQUEUE, &s->bq);
    (*s->bq)->RegisterCallback(s->bq, bqCallback, s);
    sl = s;
    // the render thread fills its ring first, then the queue is primed from it
    s->run.store(true);
    s->th = std::thread([s] { renderLoop(s); });
    for (int k = 0; k < 400 && s->wr.load() < s->R; ++k) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    for (int i = 0; i < s->nb; ++i) bqCallback(s->bq, s);
    (*s->play)->SetPlayState(s->play, SL_PLAYSTATE_PLAYING);
    LOGI("engine started, %d frames per buffer", s->frames);
    return true;
}

void Engine::stop()
{
    SlState* s = (SlState*)sl;
    if (!s) return;
    (*s->play)->SetPlayState(s->play, SL_PLAYSTATE_STOPPED);
    s->run.store(false);
    sem_post(&s->sem);
    if (s->th.joinable()) s->th.join();
    sem_destroy(&s->sem);
    (*s->playerObj)->Destroy(s->playerObj);
    (*s->mixObj)->Destroy(s->mixObj);
    (*s->engineObj)->Destroy(s->engineObj);
    delete s;
    sl = nullptr;
}
#else
bool Engine::start(int) { initModules(); return true; }
void Engine::stop() {}
#endif
}
