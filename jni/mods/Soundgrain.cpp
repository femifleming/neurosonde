// SoundGrain for Tafel (sg5), stereo: the granular trajectory instrument as kept in ~/sondugrande
// (Trajectory.py, audio.py), without its 3-D room. A sound lies across the surface: x = where in the sound a
// grain reads (the loaded sound, or the last N seconds of the live Tap). Fingers draw trajectories
// (free-hand with a lowpass on the pen, circle, oscillation, line, spiral; up to 8). Each loops: a playback
// point walks its points (timer ms per point x point step, forward / back / ping-pong) with a sideways
// wander (width, variation), and grains are born where it is. y drives one target (pitch by default, as in
// SoundGrain's y_pit; or density, size, pan, level, filter). Plain stereo: pan noise + optional x → pan.
#include "Module.h"
#include "Dsp.h"
#include "Engine.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tf
{
namespace
{
enum P
{
    P_PLAY = 0, P_FREEZE, P_SOURCE, P_LIVEWIN, P_DENSITY, P_SIZE, P_SPRAY, P_PJIT, P_YTARGET, P_YDEPTH, P_SCALE, P_SPEED,
    P_STEP, P_WIDTH, P_VARIATION, P_PEN, P_REVERSE, P_CUTOFF, P_SPREAD, P_XPAN, P_LEVEL, P_GRAINS, P_DRAW, P_SEL,
    P_TRAJ0 // + 4 per trajectory: pitch, speed, amp, dir
};
constexpr int kTraj = 8, kPts = 1024, kMaxGrains = 64;

ParamSpec gSpecs[P_TRAJ0 + kTraj * 4];
bool gSpecsInit = false;
char gNames[kTraj * 4][16], gLabels[kTraj * 4][24];

void initSpecs()
{
    if (gSpecsInit) return;
    const ParamSpec base[P_TRAJ0] = {
        { "play", 0, 1, 1, BOOL, "", "play" },
        { "freeze", 0, 1, 0, BOOL, "", "freeze points" },
        { "source", 0, 1, 1, INT, "", "source" },
        { "livewin", 1, 29, 8, LIN, "s", "live window" },
        { "density", 1, 100, 24, EXP, "/s", "density" },
        { "size", 10, 800, 120, EXP, "ms", "grain size" },
        { "spray", 0, 1, 0.04f, LIN, "", "position spray" },
        { "pjitter", 0, 1, 0.05f, LIN, "", "pitch jitter" },
        { "ytarget", 0, 5, 0, INT, "", "y drives" },
        { "ydepth", -1, 1, 0.5f, LIN, "", "y depth" },
        { "scale", 0, 10, 0, INT, "", "scale" },
        { "speed", 5, 200, 25, EXP, "ms", "timer" },
        { "step", 1, 8, 1, INT, "", "point step" },
        { "width", 0, 1, 0.1f, LIN, "", "width" },
        { "variation", 0, 1, 0.4f, LIN, "", "variation" },
        { "pen", 0, 1, 0.5f, LIN, "", "pen lowpass" },
        { "reverse", 0, 1, 0, LIN, "", "reverse grains" },
        { "cutoff", 200, 20000, 14000, EXP, "Hz", "lowpass" },
        { "spread", 0, 1, 0.4f, LIN, "", "pan spread" },
        { "xpan", 0, 1, 0.3f, LIN, "", "x → pan" },
        { "level", -24, 12, 0, LIN, "dB", "level" },
        { "grains", 8, 64, 40, INT, "", "max grains" },
        { "draw", 0, 5, 0, INT, "", "draw" },
        { "sel", 0, 7, 0, INT, "", "trajectory" },
    };
    for (int i = 0; i < P_TRAJ0; ++i) gSpecs[i] = base[i];
    for (int t = 0; t < kTraj; ++t)
    {
        const char* nm[4] = { "pitch", "speed", "amp", "dir" };
        const char* lb[4] = { "pitch", "speed", "level", "direction" };
        for (int k = 0; k < 4; ++k)
        {
            std::snprintf(gNames[t * 4 + k], 16, "t%d%s", t + 1, nm[k]);
            std::snprintf(gLabels[t * 4 + k], 24, "%d %s", t + 1, lb[k]);
            ParamSpec& s = gSpecs[P_TRAJ0 + t * 4 + k];
            s.name = gNames[t * 4 + k];
            s.label = gLabels[t * 4 + k];
            if (k == 0) { s.min = -24; s.max = 24; s.def = 0; s.curve = LIN; s.unit = "st"; }
            if (k == 1) { s.min = 0.25f; s.max = 4; s.def = 1; s.curve = EXP; s.unit = "x"; }
            if (k == 2) { s.min = 0; s.max = 1; s.def = 0.8f; s.curve = LIN; s.unit = ""; }
            if (k == 3) { s.min = 0; s.max = 2; s.def = 0; s.curve = INT; s.unit = ""; }
        }
    }
    gSpecsInit = true;
}

enum Shape { FREE = 0, CIRCLE, OSCIL, LINE, SPIRAL, MOVE };
enum YT { Y_PITCH = 0, Y_DENSITY, Y_SIZE, Y_PAN, Y_LEVEL, Y_CUTOFF };

struct Traj
{
    float px[kPts], py[kPts];
    int n = 0;
    bool active = false, drawing = false;
    int type = FREE, pid = -1;
    float cx = 0, cy = 0, sx = 0, sy = 0;
    float lpx = 0, lpy = 0;
    double pos = 0;
    int pong = 1;
    float hx = 0.5f, hy = 0.5f;
    float timer = 0;
    float wVal = 0, wTarget = 0, wTimer = 0;
    uint32_t age = 0;
};

struct Grain
{
    bool on = false;
    double pos = 0;
    float inc = 1;
    int len = 0, age = 0;
    float gl = 0, gr = 0, a = 1, z = 0;
    float sx = 0, sy = 0;
    int traj = 0;
};
}

class Soundgrain : public Module
{
public:
    int id() const override { return M_SONDU; }
    const char* name() const override { return "soundgrain"; }
    const ParamSpec* specs(int& count) const override { initSpecs(); count = P_TRAJ0 + kTraj * 4; return gSpecs; }
    bool takesInput() const override { return true; }

    // switched on: page in the grains, paths and buffers here (UI thread), not in the first audio block
    // (the loaded sample is left alone: the audio thread may swap it meanwhile)
    void warm() override { touch(this, sizeof(*this)); }

    void prepare() override
    {
        for (int i = 0; i < 1024; ++i) hann[i] = 0.5f - 0.5f * std::cos(kTwoPi * i / 1023.0f);
        hann[1024] = 0;
        demo();
    }

    void reset() override { for (auto& g : grains) g.on = false; }

    SampleBuf* adoptSample(int slot, SampleBuf* s) override
    {
        if (slot != 0) return s;
        SampleBuf* old = sample;
        sample = s;
        for (auto& g : grains) g.on = false;
        return old;
    }

    static float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

    // SoundGrain's buildShape: point count grows with the radius, so every shape of a size plays at the same speed
    void buildShape(Traj& t, float r)
    {
        t.n = 0;
        if (t.type == LINE)
        {
            const int n = 96;
            for (int i = 0; i < n; ++i)
            {
                const float f = (float)i / (n - 1);
                t.px[t.n] = lerp(t.sx, t.cx, f);
                t.py[t.n] = lerp(t.sy, t.cy, f);
                ++t.n;
            }
            return;
        }
        r = std::max(0.01f, r);
        const int half = std::max(8, (int)(r * 260.0f));
        if (t.type == CIRCLE || t.type == OSCIL)
        {
            for (int i = -half; i <= half && t.n < kPts; ++i)
            {
                const float a = kPi * i / half;
                t.px[t.n] = clamp01(t.cx + std::cos(a) * r);
                t.py[t.n] = clamp01(t.cy + std::sin(t.type == OSCIL ? 2.0f * a : a) * r * (t.type == OSCIL ? 0.6f : 1.0f));
                ++t.n;
            }
        }
        else
        {
            const int total = std::min(kPts, half * 6);
            for (int i = 0; i < total; ++i)
            {
                const float f = (float)i / (total - 1), a = f * 3.0f * kTwoPi, rr = r * (0.15f + 0.85f * f);
                t.px[t.n] = clamp01(t.cx + std::cos(a) * rr);
                t.py[t.n] = clamp01(t.cy + std::sin(a) * rr);
                ++t.n;
            }
        }
    }

    // fillPoints: mid points where the pen jumped; a path that ends near its start closes back onto it
    void finishFree(Traj& t)
    {
        if (t.n < 3) { t.n = 0; return; }
        float tx[kPts], ty[kPts];
        int m = 0;
        for (int i = 0; i < t.n && m < kPts - 2; ++i)
        {
            tx[m] = t.px[i]; ty[m] = t.py[i]; ++m;
            if (i + 1 < t.n)
            {
                const float dx = t.px[i + 1] - t.px[i], dy = t.py[i + 1] - t.py[i];
                if (dx * dx + dy * dy > 0.012f * 0.012f && m < kPts - 2) { tx[m] = t.px[i] + dx * 0.5f; ty[m] = t.py[i] + dy * 0.5f; ++m; }
            }
        }
        const float dx = tx[0] - tx[m - 1], dy = ty[0] - ty[m - 1], d = std::sqrt(dx * dx + dy * dy);
        if (d < 0.08f)
        {
            const int steps = (int)(d / 0.006f);
            const float lx = tx[m - 1], ly = ty[m - 1];
            for (int k = 1; k <= steps && m < kPts; ++k)
            {
                const float fr = (float)k / (steps + 1);
                tx[m] = lerp(lx, tx[0], fr); ty[m] = lerp(ly, ty[0], fr); ++m;
            }
        }
        std::memcpy(t.px, tx, sizeof(float) * m);
        std::memcpy(t.py, ty, sizeof(float) * m);
        t.n = m;
    }

    int newSlot()
    {
        for (int i = 0; i < kTraj; ++i) if (!trajs[i].active && !trajs[i].drawing) return i;
        int best = 0;
        for (int i = 1; i < kTraj; ++i) if (!trajs[i].drawing && trajs[i].age < trajs[best].age) best = i;
        return best;
    }

    int nearestTraj(float x, float y, float maxD)
    {
        int best = -1;
        float bd = maxD * maxD;
        for (int t = 0; t < kTraj; ++t)
        {
            if (!trajs[t].active) continue;
            for (int i = 0; i < trajs[t].n; i += 2)
            {
                const float dx = trajs[t].px[i] - x, dy = trajs[t].py[i] - y, d = dx * dx + dy * dy;
                if (d < bd) { bd = d; best = t; }
            }
        }
        return best;
    }

    void onEvent(const Event& e) override
    {
        if (e.type == EV_ALL_OFF) { for (auto& g : grains) g.on = false; return; }
        if (e.type == EV_CMD)
        {
            switch (e.a)
            {
                case 1: { const int t = nearestTraj(e.x, e.y, 0.06f); if (t >= 0) { trajs[t].active = false; trajs[t].n = 0; } break; }
                case 2: for (auto& t : trajs) { t.active = false; t.drawing = false; t.n = 0; } break;
                case 3: { const int t = clampi((int)e.x, 0, kTraj - 1); trajs[t].active = false; trajs[t].n = 0; break; }
                case 4: demo(); break;
                case 5: for (auto& t : trajs) t.pos = 0; break;
                default: break;
            }
            return;
        }
        if (e.type == EV_NOTE_ON)
        {
            // a note from the grid: a burst of grains, the note choosing where in the sound
            const float x = clamp01((e.x - 36.0f) / 48.0f);
            const int n = 3 + (int)(e.y * 6);
            for (int i = 0; i < n; ++i) spawn(-1, x, 0.5f, 0.6f + 0.4f * e.y);
            return;
        }
        if (e.type != EV_TOUCH || e.a != 0) return;
        const int act = e.b, pid = e.c;
        const float x = clamp01(e.x), y = clamp01(e.y);
        const int mode = clampi((int)p(P_DRAW), 0, 5);
        if (act == 0)
        {
            if (mode == MOVE)
            {
                const int t = nearestTraj(x, y, 0.08f);
                if (t >= 0) { moving[pid & 15] = t; mvx[pid & 15] = x; mvy[pid & 15] = y; }
                return;
            }
            const int s = newSlot();
            Traj& t = trajs[s];
            t.active = false; t.drawing = true; t.pid = pid; t.type = mode; t.n = 0;
            t.cx = t.sx = x; t.cy = t.sy = y; t.lpx = x; t.lpy = y; t.pos = 0; t.pong = 1;
            t.age = ++ageCounter;
            if (mode == FREE) { t.px[0] = x; t.py[0] = y; t.n = 1; }
            setState(80, (float)s);
            return;
        }
        if (mode == MOVE && moving[pid & 15] >= 0)
        {
            Traj& t = trajs[moving[pid & 15]];
            if (act == 1)
            {
                const float dx = x - mvx[pid & 15], dy = y - mvy[pid & 15];
                for (int i = 0; i < t.n; ++i) { t.px[i] = clamp01(t.px[i] + dx); t.py[i] = clamp01(t.py[i] + dy); }
                mvx[pid & 15] = x; mvy[pid & 15] = y;
            }
            else moving[pid & 15] = -1;
            return;
        }
        for (int s = 0; s < kTraj; ++s)
        {
            Traj& t = trajs[s];
            if (!t.drawing || t.pid != pid) continue;
            if (act == 1)
            {
                if (t.type == FREE)
                {
                    const float k = 1.0f - 0.85f * p(P_PEN);
                    t.lpx += (x - t.lpx) * k;
                    t.lpy += (y - t.lpy) * k;
                    const float dx = t.lpx - t.px[t.n - 1], dy = t.lpy - t.py[t.n - 1];
                    if (dx * dx + dy * dy > 0.003f * 0.003f && t.n < kPts - 64) { t.px[t.n] = t.lpx; t.py[t.n] = t.lpy; ++t.n; }
                }
                else
                {
                    if (t.type == LINE) { t.cx = x; t.cy = y; buildShape(t, 0); }
                    else { const float dx = x - t.cx, dy = y - t.cy; t.sx = std::sqrt(dx * dx + dy * dy); buildShape(t, t.sx); }
                }
            }
            else if (act == 2)
            {
                if (t.type == FREE) finishFree(t);
                else if (t.type != LINE && t.sx < 0.02f) { t.sx = 0.12f; buildShape(t, t.sx); }
                else if (t.type == LINE && t.n < 2) t.n = 0;
                t.drawing = false; t.active = t.n >= 2; t.pid = -1;
            }
            else { t.drawing = false; t.active = false; t.n = 0; t.pid = -1; }
        }
    }

    void demo()
    {
        for (auto& t : trajs) { t.active = false; t.n = 0; t.drawing = false; }
        Traj& a = trajs[0];
        a.type = CIRCLE; a.cx = 0.32f; a.cy = 0.42f; buildShape(a, 0.18f); a.active = true; a.age = ++ageCounter;
        Traj& b = trajs[1];
        b.type = OSCIL; b.cx = 0.68f; b.cy = 0.62f; buildShape(b, 0.16f); b.active = true; b.age = ++ageCounter;
    }

    void sourceView(const float*& L, const float*& R, int& size, double& start, double& span, bool& ring)
    {
        if (p(P_SOURCE) < 0.5f && sample && sample->frames > 64)
        {
            L = sample->L.data(); R = sample->R.data(); size = sample->frames;
            start = 0; span = sample->frames; ring = false;
            return;
        }
        int w = 0;
        L = EngineApi::tapHistory(size, w);
        R = EngineApi::tapHistoryR();
        const double win = clampf(p(P_LIVEWIN), 1.0f, 29.0f) * 44100.0;
        start = (double)w - win - 22050.0; // half a second behind the write head
        span = win;
        ring = true;
    }

    // y (0 top .. 1 bottom) as -1..1, up = +1, scaled by depth
    float yAmount(float y) const { return (0.5f - y) * 2.0f * p(P_YDEPTH); }

    void spawn(int ti, float x, float y, float amp)
    {
        // under CPU pressure (quality < 1) fewer grains may sound at once
        const int maxG = clampi((int)(p(P_GRAINS) * qual), 4, kMaxGrains);
        int slot = -1, live = 0;
        for (int i = 0; i < kMaxGrains; ++i) { if (grains[i].on) ++live; else if (slot < 0) slot = i; }
        if (slot < 0 || live >= maxG) return;
        const float* L; const float* R; int size; double start, span; bool ring;
        sourceView(L, R, size, start, span, ring);
        const int yt = (int)p(P_YTARGET);
        const float ya = yAmount(y);
        Grain& g = grains[slot];
        float sizeMs = p(P_SIZE) * (0.75f + 0.5f * rng.uni());
        if (yt == Y_SIZE) sizeMs *= std::pow(4.0f, ya);
        g.len = std::max(64, std::min(44100, (int)(sizeMs * 44.1f)));
        g.age = 0;
        float semis = yt == Y_PITCH ? ya * 24.0f : 0.0f;
        if (ti >= 0) semis += p(P_TRAJ0 + ti * 4 + 0);
        const int sc = (int)p(P_SCALE);
        if (sc > 0) semis = Scales::quantize(semis, sc - 1);
        semis += rng.bi() * p(P_PJIT) * 12.0f;
        g.inc = std::pow(2.0f, semis / 12.0f);
        if (rng.uni() < p(P_REVERSE)) g.inc = -g.inc;
        const float px = clamp01(x + rng.bi() * p(P_SPRAY) * 0.5f);
        g.pos = start + px * span;
        if (g.inc < 0) g.pos += g.len * -g.inc;
        if (!ring)
        {
            const double maxStart = size - 4 - (g.inc > 0 ? g.len * g.inc : 0);
            g.pos = clampf((float)g.pos, 4.0f, (float)std::max(4.0, maxStart));
        }
        // stereo: pan noise round the centre, x leaning it, or y when y drives pan
        float pan = 0.5f + rng.bi() * 0.5f * p(P_SPREAD) + (x - 0.5f) * p(P_XPAN);
        if (yt == Y_PAN) pan += ya * 0.5f;
        pan = clamp01(pan);
        float lvl = amp;
        if (yt == Y_LEVEL) lvl *= clamp01(0.5f + ya * 0.5f) * 1.6f;
        g.gl = std::cos(pan * kPi * 0.5f) * lvl;
        g.gr = std::sin(pan * kPi * 0.5f) * lvl;
        float cut = 20000.0f;
        if (yt == Y_CUTOFF) cut = 200.0f * std::pow(100.0f, clamp01(0.5f + ya * 0.5f));
        g.a = 1.0f - std::exp(-kTwoPi * clampf(cut, 100, 20000) / 44100.0f);
        g.z = 0;
        g.sx = x; g.sy = y; g.traj = ti;
        g.on = true;
    }

    static inline float readAt(const float* buf, int size, bool ring, double pos)
    {
        const double ip = std::floor(pos);
        const float f = (float)(pos - ip);
        long i0 = (long)ip;
        if (ring)
        {
            i0 %= size; if (i0 < 0) i0 += size;
            const long i1 = (i0 + 1) % size;
            return buf[i0] + (buf[i1] - buf[i0]) * f;
        }
        if (i0 < 0 || i0 + 1 >= size) return 0;
        return buf[i0] + (buf[i0 + 1] - buf[i0]) * f;
    }

    void process(const float*, const float*, float* outL, float* outR, int n) override
    {
        std::memset(outL, 0, sizeof(float) * n);
        std::memset(outR, 0, sizeof(float) * n);
        const float dt = (float)n / 44100.0f;
        qual = 1.0f; // (2026-12-03, the user: the granular app gets the CPU, never sheds grains under the guard)
        const bool play = p(P_PLAY) > 0.5f, frozen = p(P_FREEZE) > 0.5f;
        const float msPerPoint = p(P_SPEED);
        const int step = clampi((int)p(P_STEP), 1, 8);
        const int yt = (int)p(P_YTARGET);
        int activeCount = 0;
        for (int ti = 0; ti < kTraj; ++ti)
        {
            Traj& t = trajs[ti];
            const bool live = t.active || (t.drawing && t.n >= 2);
            setState(ti * 4, live ? 1.0f : 0.0f);
            if (!live) continue;
            ++activeCount;
            if (!frozen && t.active)
            {
                const double adv = dt * 1000.0 / msPerPoint * p(P_TRAJ0 + ti * 4 + 1) * step;
                const int dir = (int)p(P_TRAJ0 + ti * 4 + 3);
                if (dir == 0) { t.pos += adv; while (t.pos >= t.n) t.pos -= t.n; }
                else if (dir == 1) { t.pos -= adv; while (t.pos < 0) t.pos += t.n; }
                else
                {
                    t.pos += adv * t.pong;
                    if (t.pos >= t.n - 1) { t.pos = t.n - 1 - (t.pos - (t.n - 1)); t.pong = -1; }
                    if (t.pos < 0) { t.pos = -t.pos; t.pong = 1; }
                    if (t.pos < 0 || t.pos > t.n - 1) t.pos = 0;
                }
            }
            if (t.drawing) t.pos = t.n - 1;
            const int i0 = clampi((int)t.pos, 0, t.n - 1), i1 = (i0 + 1) % t.n;
            const float fr = (float)(t.pos - std::floor(t.pos));
            float x = lerp(t.px[i0], t.px[i1], fr), y = lerp(t.py[i0], t.py[i1], fr);
            // wander (SoundGrain's width + periodicity): a random push across the path
            t.wTimer -= dt;
            const float var = p(P_VARIATION);
            if (t.wTimer <= 0) { t.wTimer = (0.05f + 0.6f * (1.0f - var)) * (0.6f + 0.8f * rng.uni()); t.wTarget = rng.bi(); }
            t.wVal += (t.wTarget - t.wVal) * std::min(1.0f, dt * (2.0f + 12.0f * var));
            const float tx = t.px[i1] - t.px[i0], ty = t.py[i1] - t.py[i0], tl = std::sqrt(tx * tx + ty * ty) + 1e-6f;
            const float wd = p(P_WIDTH) * 0.06f * t.wVal;
            x = clamp01(x - ty / tl * wd);
            y = clamp01(y + tx / tl * wd);
            t.hx = x; t.hy = y;
            setState(ti * 4 + 1, x);
            setState(ti * 4 + 2, y);
            setState(ti * 4 + 3, (float)(t.pos / std::max(1, t.n - 1)));
            setState(40 + ti, (float)t.type);
            setState(48 + ti, (float)t.n);
            if (!play) continue;
            const float amp = p(P_TRAJ0 + ti * 4 + 2);
            if (amp <= 0.001f) continue;
            float dens = p(P_DENSITY);
            if (yt == Y_DENSITY) dens *= std::pow(4.0f, yAmount(y));
            t.timer += dt * dens * (0.5f + 0.5f * qual) * (0.75f + 0.5f * rng.uni());
            while (t.timer >= 1.0f) { t.timer -= 1.0f; spawn(ti, x, y, amp); }
        }

        const float* L; const float* R; int size; double start, span; bool ring;
        sourceView(L, R, size, start, span, ring);
        int liveGrains = 0;
        // grains go through in groups of four: each one's reads, then the four one-poles side by side (independent
        // chains the CPU can overlap), then each one's outputs in grain order: the same sums as grain by grain
        int gq[4], mq[4], nq = 0;
        auto flush = [&]() {
            if (nq == 0) return;
            float z[4], a[4];
            for (int j = 0; j < nq; ++j) { z[j] = grains[gq[j]].z; a[j] = grains[gq[j]].a; }
            int mn = 0;
            if (nq == 4)
            {
                mn = std::min(std::min(mq[0], mq[1]), std::min(mq[2], mq[3]));
                float z0 = z[0], z1 = z[1], z2 = z[2], z3 = z[3];
                const float a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
                for (int i = 0; i < mn; ++i)
                {
                    z0 += a0 * (gSb[0][i] * gEb[0][i] - z0); gZb[0][i] = z0;
                    z1 += a1 * (gSb[1][i] * gEb[1][i] - z1); gZb[1][i] = z1;
                    z2 += a2 * (gSb[2][i] * gEb[2][i] - z2); gZb[2][i] = z2;
                    z3 += a3 * (gSb[3][i] * gEb[3][i] - z3); gZb[3][i] = z3;
                }
                z[0] = z0; z[1] = z1; z[2] = z2; z[3] = z3;
            }
            for (int j = 0; j < nq; ++j)
            {
                float zz = z[j]; const float aa = a[j];
                for (int i = mn; i < mq[j]; ++i) { zz += aa * (gSb[j][i] * gEb[j][i] - zz); gZb[j][i] = zz; }
                z[j] = zz;
            }
            for (int j = 0; j < nq; ++j)
            {
                Grain& g = grains[gq[j]];
                g.z = z[j];
                const float gl = g.gl, gr = g.gr;
                const float* zb = gZb[j];
                for (int i = 0; i < mq[j]; ++i) { outL[i] += zb[i] * gl; outR[i] += zb[i] * gr; }
                if (mq[j] < n) g.on = false; // as before: a grain that ends exactly with the block keeps its slot
            }
            nq = 0;
        };
        for (int gi = 0; gi < kMaxGrains; ++gi)
        {
            Grain& g = grains[gi];
            if (!g.on) continue;
            ++liveGrains;
            const float envStep = 1023.0f / g.len;
            // the same reads as readAt() for both sides, the index found once: in the ring, a running offset (a whole
            // number of rings, so pos - shift is exact) replaces the two modulos per read
            const int m = std::min(n, g.len - g.age);
            double shift = ring && size > 0 ? (double)size * std::floor(g.pos / size) : 0.0;
            float* sb = gSb[nq];
            float* eb = gEb[nq];
            for (int i = 0; i < m; ++i)
            {
                const float ep = g.age * envStep;
                const int ei = (int)ep;
                const float env = hann[ei] + (hann[ei + 1] - hann[ei]) * (ep - ei);
                float s = 0;
                if (ring)
                {
                    double q = g.pos - shift;
                    while (q >= size) { shift += size; q = g.pos - shift; }
                    while (q < 0) { shift -= size; q = g.pos - shift; }
                    const long i0 = (long)q, i1 = i0 + 1 == size ? 0 : i0 + 1;
                    const float f = (float)(q - (double)i0);
                    const float sl = L[i0] + (L[i1] - L[i0]) * f;   // (separate statements: rounded as readAt's were)
                    const float sr = R[i0] + (R[i1] - R[i0]) * f;
                    s = 0.5f * (sl + sr);
                }
                else
                {
                    const double ip = std::floor(g.pos);
                    const long i0 = (long)ip;
                    if (i0 >= 0 && i0 + 1 < size)
                    {
                        const float f = (float)(g.pos - ip);
                        const float sl = L[i0] + (L[i0 + 1] - L[i0]) * f;
                        const float sr = R[i0] + (R[i0 + 1] - R[i0]) * f;
                        s = 0.5f * (sl + sr);
                    }
                }
                sb[i] = s; eb[i] = env;
                g.pos += g.inc;
                ++g.age;
            }
            gq[nq] = gi; mq[nq] = m;
            if (++nq == 4) flush();
        }
        flush();
        int k = 0;
        for (int gi = 0; gi < kMaxGrains && k < 64; ++gi)
            if (grains[gi].on) { setState(100 + k * 3, grains[gi].sx); setState(101 + k * 3, grains[gi].sy); setState(102 + k * 3, (float)grains[gi].traj); ++k; }
        setState(99, (float)k);
        setState(32, (float)liveGrains);
        setState(33, (p(P_SOURCE) < 0.5f && sample) ? sample->frames / 44100.0f : p(P_LIVEWIN));
        setState(35, (float)activeCount);
        setState(36, (p(P_SOURCE) < 0.5f && sample) ? 1.0f : 0.0f);

        const float cut = p(P_CUTOFF);
        if (cut != lastCut) { lastCut = cut; lp[0].set(cut, 0.6f); lp[1].set(cut, 0.6f); }
        const bool filt = cut < 19000.0f;
        const float lvl = dbToGain(p(P_LEVEL)) * 0.9f;
        for (int i = 0; i < n; ++i)
        {
            float l = outL[i], r = outR[i];
            if (filt) { l = lp[0].lp(l); r = lp[1].lp(r); }
            outL[i] = tanhFast(l * lvl);
            outR[i] = tanhFast(r * lvl);
        }
    }

    int readArray(int which, float* out, int max) override
    {
        if (which == 0)
        {
            const int P = std::min(1024, max / 2);
            if (p(P_SOURCE) < 0.5f && sample)
            {
                const int m = std::min((int)sample->peaks.size(), P * 2);
                std::memcpy(out, sample->peaks.data(), sizeof(float) * m);
                return m;
            }
            int size = 0, w = 0;
            const float* L = EngineApi::tapHistory(size, w);
            const float* R = EngineApi::tapHistoryR();
            const int win = (int)(clampf(p(P_LIVEWIN), 1, 29) * 44100.0f);
            const int st = w - win - 22050;
            for (int i = 0; i < P; ++i)
            {
                float lo = 0, hi = 0;
                const int a = st + (int)((long)i * win / P), b = st + (int)((long)(i + 1) * win / P);
                for (int k = a; k < b; k += 8)
                {
                    int j = k % size; if (j < 0) j += size;
                    const float v = 0.5f * (L[j] + R[j]);
                    lo = std::min(lo, v); hi = std::max(hi, v);
                }
                out[2 * i] = lo; out[2 * i + 1] = hi;
            }
            return P * 2;
        }
        if (which >= 1 && which <= kTraj)
        {
            const Traj& t = trajs[which - 1];
            const int nn = std::min(t.n, max / 2);
            for (int i = 0; i < nn; ++i) { out[2 * i] = t.px[i]; out[2 * i + 1] = t.py[i]; }
            return nn * 2;
        }
        return 0;
    }

private:
    Traj trajs[kTraj];
    Grain grains[kMaxGrains];
    float gSb[4][kMaxBlock] = {}, gEb[4][kMaxBlock] = {}, gZb[4][kMaxBlock] = {}; // (zeroed: touched before the audio thread) a group of four grains' reads / envelopes / one-pole
    SampleBuf* sample = nullptr;
    Svf lp[2];
    float lastCut = -1, qual = 1;
    float hann[1025];
    Rng rng { 0x5d6e };
    uint32_t ageCounter = 0;
    int moving[16] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    float mvx[16] = {}, mvy[16] = {};
};

Module* makeSoundgrain() { return new Soundgrain(); }
}
