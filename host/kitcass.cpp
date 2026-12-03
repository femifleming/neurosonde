// kt1 · cassetter on the host (real engine, no OpenSL), rendered in 960-frame callbacks like the tablet:
//  1. the kit plays its groove, routed into cassetter; C_REC_BARS 2 records exactly two bars from the next downbeat;
//     the recording must be the kit's own output sample for sample (equal blocks: no dropped / repeated samples)
//  2. the recording goes onto tapes 0 and 1; lanes rm3 (drum off) and pc7 play them; every tape note the kit sends
//     arrives (kit st[38] == cassetter st[107]), cassetter sounds, everything finite, peaks sane
//  3. timing: bd1 alone (drum off) plays a short click tape at 120 bpm: the click starts within one 64-sample chunk of
//     the beat (the note's offset into the block is honoured), not at the start of the block
//  4. tap -> cassetter (record the tap) and both; two audio cores (notes queued a block); kit power-off releases tapes
//  5. cost per block (us, 512 frames) of kit alone, cassetter alone, both; heap allocations on the render thread
// build: clang++ -std=c++17 -O2 -g -Ijni/core host/kitcass.cpp jni/core/Engine.cpp jni/core/Registry.cpp \
//        $(find jni/mods -name "*.cpp") -o host/out/kitcass && host/out/kitcass
#include "../jni/core/Engine.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <new>
#include <string>
#include <vector>

using namespace tf;

static thread_local bool gInRender = false;
static std::atomic<long> gAllocs { 0 };
void* operator new(size_t n) { if (gInRender) gAllocs++; void* p = std::malloc(n ? n : 1); if (!p) throw std::bad_alloc(); return p; }
void* operator new[](size_t n) { if (gInRender) gAllocs++; void* p = std::malloc(n ? n : 1); if (!p) throw std::bad_alloc(); return p; }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }

static int fails = 0;
static void check(bool ok, const char* what, const std::string& detail)
{
    printf("%-58s %s  %s\n", what, ok ? "PASS" : "FAIL", detail.c_str());
    if (!ok) ++fails;
}
static std::string fmt(const char* f, double a = 0, double b = 0, double c = 0, double d = 0)
{
    char s[256];
    std::snprintf(s, sizeof(s), f, a, b, c, d);
    return s;
}

static void ev(Engine& e, int mod, int type, int a, float x, float y = 0, float z = 0, float w = 0)
{
    Event v {};
    v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.x = x; v.y = y; v.z = z; v.w = w;
    e.post(v);
}

static void setp(Engine& e, int mod, const char* name, float v)
{
    Module* m = e.module(mod);
    int n = 0;
    const ParamSpec* s = m->specs(n);
    for (int i = 0; i < n; ++i)
        if (s[i].name && std::strcmp(s[i].name, name) == 0) { m->prm[i].store(v); return; }
    printf("unknown param %d:%s (of %d)\n", mod, name, n);
    ++fails;
}

static double threadUs()
{
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

// render `frames`-frame callbacks for `seconds`, appending the master (L only) to `out`; tap fed with `tapAmp` sine
struct Run { float peak = 0; bool finite = true; };
static Run render(Engine& e, double seconds, int frames, std::vector<float>* out = nullptr, float tapAmp = 0,
                  const std::function<bool()>& stop = nullptr)
{
    Run r;
    std::vector<float> buf((size_t)frames * 2), tin((size_t)frames * 2);
    static double ph = 0;
    const int calls = (int)(seconds * 44100.0 / frames);
    for (int c = 0; c < calls; ++c)
    {
        if (tapAmp > 0)
        {
            for (int i = 0; i < frames; ++i) { ph += 1.0 / 44100.0; tin[2 * i] = tin[2 * i + 1] = tapAmp * (float)std::sin(ph * 2 * M_PI * 330); }
            e.tapPushFloat(tin.data(), frames, 2, 44100);
        }
        gInRender = true;
        e.renderOffline(buf.data(), frames);
        gInRender = false;
        for (int i = 0; i < frames * 2; ++i)
        {
            if (!std::isfinite(buf[i])) r.finite = false;
            r.peak = std::max(r.peak, std::fabs(buf[i]));
        }
        if (out) for (int i = 0; i < frames; ++i) out->push_back(buf[2 * i]);
        if (stop && stop()) break;
    }
    return r;
}

// the frozen input history -> a SampleBuf (what the screen writes to a tape WAV and loads back)
static SampleBuf* exportRec(Engine& e, int frames)
{
    Module* cs = e.module(M_CASSETTER);
    SampleBuf* s = new SampleBuf();
    std::vector<float> chunk(8192 * 2);
    for (int c = 0;; ++c)
    {
        const int n = cs->readArray(1000 + c, chunk.data(), (int)chunk.size()) / 2;
        if (n <= 0) break;
        for (int i = 0; i < n; ++i) { s->L.push_back(chunk[2 * i]); s->R.push_back(chunk[2 * i + 1]); }
    }
    s->frames = (int)s->L.size();
    std::snprintf(s->name, sizeof(s->name), "kit %d", frames);
    s->buildPeaks();
    return s;
}

static bool waitFrozen(Engine& e, double maxSeconds, int frames, std::vector<float>* out = nullptr, float tapAmp = 0)
{
    Module* cs = e.module(M_CASSETTER);
    render(e, maxSeconds, frames, out, tapAmp, [&]() { return cs->st[101].load() > 0.5f; });
    return cs->st[101].load() > 0.5f;
}

int main()
{
    Engine& e = Engine::get();
    e.start(960);
    for (int m = 0; m < kMaxModules; ++m) for (int d = 0; d < kMaxModules; ++d) e.route[m][d].store(0);
    for (int m = 1; m < M_COUNT; ++m) e.setPower(m, false);
    Module* kit = e.module(M_KIT);
    Module* cs = e.module(M_CASSETTER);
    if (!kit || !cs) { printf("kit / cassetter not built\n"); return 1; }
    e.mprm[MP_THREADS].store(1);
    e.mprm[MP_BPM].store(110);
    // master untouched (glue, limiter, tilt off): the master IS the kit while cassetter is silent
    e.mprm[MP_GLUE_ON].store(0); e.mprm[MP_LIMIT_ON].store(0); e.mprm[MP_TILT].store(0); e.mprm[MP_VOLUME].store(0);
    // the app opens: both on, kit -> cassetter (cassetter's input = the kit), both -> master
    e.route[M_KIT][M_MASTER].store(1);
    e.route[M_CASSETTER][M_MASTER].store(1);
    e.route[M_KIT][M_CASSETTER].store(1);
    e.setPower(M_KIT, true);
    e.setPower(M_CASSETTER, true);
    ev(e, M_KIT, EV_CMD, 20, 0);     // groove a3 tok into pattern a1
    setp(e, M_KIT, "run", 1);
    setp(e, M_KIT, "dubfb", 0); setp(e, M_KIT, "fxret", 0.5f);
    const int F = 960;

    // ---- 1. two bars of the kit onto the input history
    std::vector<float> master;
    render(e, 1.3, F, &master);
    const size_t base = master.size();
    const double beat0 = e.clock.beat - (double)F * e.clock.beatsPerSample * 0; // (beat at the next block start)
    ev(e, M_CASSETTER, EV_CMD, 13 /* C_REC_BARS */, 2);
    const bool frozen = waitFrozen(e, 8.0, F, &master);
    const int recFrames = (int)cs->st[103].load();
    const double bps = 110.0 / 60.0 / 44100.0;
    const int expect = (int)std::lround(8.0 / bps);
    check(frozen && std::abs(recFrames - expect) <= 2, "1 rec 2 bars: frozen, length = 2 bars", fmt("frozen %.0f, %.0f frames (expected %.0f)", frozen, recFrames, expect));
    SampleBuf* rec = exportRec(e, recFrames);
    float rpk = 0;
    bool rfin = true;
    for (int i = 0; i < rec->frames; ++i) { rpk = std::max(rpk, std::fabs(rec->L[i])); if (!std::isfinite(rec->L[i])) rfin = false; }
    check(rec->frames == recFrames && rpk > 0.05f && rfin, "1 recording non-silent, finite", fmt("exported %.0f frames, peak %.3f", rec->frames, rpk));
    // where the recording should start in the master stream: the first downbeat (multiple of 4 beats) after base
    // (the clock started at 0 with the engine; every master sample g sits at beat g * bps)
    const double startBeat = std::ceil(((double)base * bps) / 4.0 - 1e-6) * 4.0;
    const long g0 = (long)std::ceil(startBeat / bps);
    (void)beat0;
    // best lag around the expected start, then the largest difference over the whole recording
    long bestLag = 0;
    double bestErr = 1e9;
    for (long lag = -1100; lag <= 1100; ++lag)
    {
        const long st = g0 + lag;
        if (st < 0 || st + rec->frames > (long)master.size()) continue;
        double err = 0;
        for (int i = 0; i < rec->frames; i += 7) err = std::max(err, (double)std::fabs(master[st + i] - rec->L[i]));
        if (err < bestErr) { bestErr = err; bestLag = lag; }
    }
    double maxDiff = 0;
    if (g0 + bestLag + rec->frames <= (long)master.size())
        for (int i = 0; i < rec->frames; ++i) maxDiff = std::max(maxDiff, (double)std::fabs(master[g0 + bestLag + i] - rec->L[i]));
    check(maxDiff < 1e-4 && std::abs(bestLag) <= 1, "1 recording == the kit, sample for sample, on the downbeat", fmt("lag %.0f samples, max diff %.2e", bestLag, maxDiff));
    ev(e, M_CASSETTER, EV_CMD, 12 /* resume */, 0);

    // ---- 2. the recording on tapes 0 + 1; rm3 plays tape 0 (drum off), pc7 tape 1 (drum on); a loop tape too
    SampleBuf* rec2 = new SampleBuf(*rec);
    e.postSample(M_CASSETTER, 0, rec);
    e.postSample(M_CASSETTER, 1, rec2);
    ev(e, M_CASSETTER, EV_CMD, 5 /* C_MODE */, 1, 1); // tape 1: loop while held (the gate)
    setp(e, M_KIT, "v3_tape", 1); setp(e, M_KIT, "v3_drum", 0);
    setp(e, M_KIT, "v7_tape", 2);
    setp(e, M_KIT, "tapegate", 2);
    render(e, 0.2, F);
    const float sent0 = kit->st[38].load(), got0 = cs->st[107].load();
    float csPeak = 0;
    Run r2 = render(e, 8.0, F, nullptr, 0, [&]() { csPeak = std::max(csPeak, e.mst[MS_MOD_PEAK + M_CASSETTER].load()); return false; });
    const float sent = kit->st[38].load() - sent0, got = cs->st[107].load() - got0;
    check(sent > 20 && sent == got, "2 every tape note the kit sends arrives", fmt("sent %.0f, arrived %.0f", sent, got));
    check(csPeak > 0.02f && csPeak < 4.0f, "2 cassetter plays the recorded kit", fmt("cassetter peak %.3f", csPeak));
    check(r2.finite && r2.peak < 4.0f, "2 master finite, peak sane (limiter off)", fmt("master peak %.3f", r2.peak));
    e.mprm[MP_LIMIT_ON].store(1); e.mprm[MP_GLUE_ON].store(1);
    Run r2b = render(e, 3.0, F);
    check(r2b.finite && r2b.peak <= 1.0f, "2 with glue + limiter: <= 0 dBFS", fmt("master peak %.3f", r2b.peak));
    e.mprm[MP_LIMIT_ON].store(0); e.mprm[MP_GLUE_ON].store(0);

    // ---- 3. timing: only bd1, drum off, playing a short click tape (tape 2) at 120 bpm
    {
        e.mprm[MP_BPM].store(120);
        SampleBuf* click = new SampleBuf();
        click->L.assign(4410, 0.0f); click->R.assign(4410, 0.0f);
        for (int i = 0; i < 4410; ++i) click->L[i] = click->R[i] = 0.5f * (float)std::sin(i * 2 * M_PI * 440 / 44100.0);
        click->frames = 4410; std::snprintf(click->name, 96, "click"); click->buildPeaks();
        e.postSample(M_CASSETTER, 2, click);
        for (int v = 1; v <= 8; ++v) setp(e, M_KIT, (std::string("v") + std::to_string(v) + "_mute").c_str(), v == 1 ? 0.0f : 1.0f);
        setp(e, M_KIT, "v1_tape", 3); setp(e, M_KIT, "v1_drum", 0);
        setp(e, M_KIT, "v3_tape", 0); setp(e, M_KIT, "v7_tape", 0);
        setp(e, M_KIT, "tapegate", 1);
        ev(e, M_CASSETTER, EV_CMD, 7 /* stop all */, 0);
        render(e, 2.0, F); // tails out, new tempo settled
        // the tape's own latency: a note at the start of a block (grain fade-in, filters), measured once
        long lat0 = -1;
        {
            setp(e, M_KIT, "v1_mute", 1);
            render(e, 1.0, F);
            std::vector<float> m0;
            ev(e, M_CASSETTER, EV_NOTE_ON, 4242, 38, 1.0f, 0.5f);
            render(e, 0.3, F, &m0);
            for (long i = 0; i < (long)m0.size(); ++i) if (std::fabs(m0[i]) > 1e-5f) { lat0 = i; break; }
            ev(e, M_CASSETTER, EV_NOTE_OFF, 4242, 38);
            setp(e, M_KIT, "v1_mute", 0);
            render(e, 0.5, F);
        }
        std::vector<float> m3;
        const double b0 = e.clock.beat;
        render(e, 4.0, F, &m3);
        // bd1 hits every beat ("X...x...X...x..."): expected at the beats after b0
        const double spb = 22050.0;
        std::vector<int> devs;
        for (double bt = std::ceil(b0) + 1; ; bt += 1.0)
        {
            const long hit = (long)std::floor((bt - b0) * spb);
            if (hit + 3000 >= (long)m3.size()) break;
            // silence before (the previous click is 0.1 s long), first non-zero sample after
            long on = -1;
            for (long i = hit - 2000; i < hit + 3000; ++i) if (std::fabs(m3[i]) > 1e-5f) { on = i; break; }
            if (on >= 0) devs.push_back((int)(on - hit - lat0));
        }
        int worst = 0;
        std::string ds;
        for (int d : devs) { worst = std::max(worst, std::abs(d)); if (ds.size() < 60) ds += std::to_string(d) + " "; }
        check(lat0 >= 0 && devs.size() >= 6 && worst <= 64 + 8, "3 a step's tape starts on its sample (within 64)",
              fmt("tape latency %.0f; onset - beat - latency: ", lat0) + ds);
        e.mprm[MP_BPM].store(110);
        for (int v = 1; v <= 8; ++v) setp(e, M_KIT, (std::string("v") + std::to_string(v) + "_mute").c_str(), 0.0f);
        setp(e, M_KIT, "v1_tape", 0); setp(e, M_KIT, "v1_drum", 1);
    }

    // ---- 4. record the tap; the tap + the kit; two cores; kit power-off releases held tapes
    {
        e.route[M_KIT][M_CASSETTER].store(0);
        e.route[M_TAP][M_CASSETTER].store(1);
        setp(e, M_KIT, "run", 0);
        render(e, 1.0, F, nullptr, 0.3f);
        ev(e, M_CASSETTER, EV_CMD, 13, 1);
        const bool fz = waitFrozen(e, 6.0, F, nullptr, 0.3f);
        SampleBuf* t = exportRec(e, 0);
        float pk = 0;
        for (float v : t->L) pk = std::max(pk, std::fabs(v));
        check(fz && t->frames > 40000 && pk > 0.25f && pk < 0.35f, "4 rec the tap: 1 bar of the tap sine", fmt("%.0f frames, peak %.3f", t->frames, pk));
        delete t;
        ev(e, M_CASSETTER, EV_CMD, 12, 0);
        e.route[M_KIT][M_CASSETTER].store(1);
        setp(e, M_KIT, "run", 1);
        render(e, 0.5, F, nullptr, 0.3f);
        ev(e, M_CASSETTER, EV_CMD, 13, 1);
        const bool fz2 = waitFrozen(e, 6.0, F, nullptr, 0.3f);
        t = exportRec(e, 0);
        pk = 0;
        for (float v : t->L) pk = std::max(pk, std::fabs(v));
        check(fz2 && pk > 0.35f, "4 rec both: tap + kit", fmt("%.0f frames, peak %.3f", t->frames, pk));
        delete t;
        ev(e, M_CASSETTER, EV_CMD, 12, 0);
        e.route[M_TAP][M_CASSETTER].store(0);
        // two cores: notes queued to the next block, still all delivered
        setp(e, M_KIT, "v3_tape", 1); setp(e, M_KIT, "v3_drum", 0); setp(e, M_KIT, "v7_tape", 2);
        e.mprm[MP_THREADS].store(2);
        const float s0 = kit->st[38].load(), g0b = cs->st[107].load();
        Run r4 = render(e, 6.0, F);
        e.mprm[MP_THREADS].store(1);
        render(e, 0.1, F);
        const float s1 = kit->st[38].load() - s0, g1 = cs->st[107].load() - g0b;
        check(r4.finite && s1 > 10 && s1 == g1, "4 two audio cores: notes queued, all arrive", fmt("sent %.0f, arrived %.0f", s1, g1));
        // tape 1 loops while held; kit off -> its note-off reaches cassetter, the loop stops
        ev(e, M_CASSETTER, EV_CMD, 5, 1, 1);
        setp(e, M_KIT, "tapegate", 16);
        render(e, 1.0, F);
        e.setPower(M_KIT, false);
        render(e, 0.3, F);
        const float playing1 = cs->st[1].load();
        check(playing1 < 0.75f, "4 kit stopped: its held loop tape stops", fmt("tape 1 state %.1f (1 = playing)", playing1));
        e.setPower(M_KIT, true);
        setp(e, M_KIT, "tapegate", 1);
    }

    // ---- 5. cost per 512-frame block (thread cpu time) + allocations on the render thread
    {
        auto cost = [&](bool k, bool c) {
            e.setPower(M_KIT, k); e.setPower(M_CASSETTER, c);
            std::vector<float> buf(512 * 2);
            for (int i = 0; i < 40; ++i) e.renderOffline(buf.data(), 512);
            std::vector<double> us;
            for (int i = 0; i < 600; ++i)
            {
                const double t0 = threadUs();
                gInRender = true;
                e.renderOffline(buf.data(), 512);
                gInRender = false;
                us.push_back(threadUs() - t0);
            }
            std::sort(us.begin(), us.end());
            return std::make_pair(us[us.size() / 2], us.back());
        };
        auto kc = cost(true, false), cc = cost(false, true), bc = cost(true, true);
        printf("5 cost us/block (512 fr, median / worst): kit %.1f / %.1f   cassetter %.1f / %.1f   both %.1f / %.1f\n",
               kc.first, kc.second, cc.first, cc.second, bc.first, bc.second);
        check(bc.first < 1.5 * (kc.first + cc.first) + 20, "5 both together cost ~ the sum of the two", fmt("both %.1f us vs %.1f + %.1f", bc.first, kc.first, cc.first));
        check(gAllocs.load() == 0, "5 no heap allocation while rendering (whole run)", fmt("%.0f allocations", (double)gAllocs.load()));
    }
    printf("kitcass: %s (%d failed)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
