// Seaflake Grid (sf1): the Orca Seaflake grid engine on the tablet, after the user's Orca Seaflake
// (~/orcastuffnew/orca-seaflake-teletype/src/seaflake/sf_core.c, itself a port of Orca's JS core),
// plus Farkmell's generative lanes (~/farkmell) and a small built-in drum kit + synth so a patch
// sounds on its own.
//
// Grid 64 x 32 of glyphs. A frame = one 16th note of the engine clock (bpm from the top bar, or $bpm:).
// Operators as in Orca/Seaflake: A-Z (lowercase = runs only when banged, uppercase every frame),
// * # and the Seaflake symbols : % ! ? ( ) + @ ^ & ~ | $ ` -.
// Note outputs (: % ( ) @) send to Tafel apps by CHANNEL:
//   0 partials  1 tantri  2 oneirophone  3 obliqsound  4 cassetter (tapes = notes C1..D#2)
//   5 grainfield  6 drums (built in)  7 synth (built in)  8 faltung kt1  9 neurosonde
// A note to an app that is switched off plays on the built-in synth (unless 'fallback' is off).
// ! sets a parameter of an app: !<channel><param index><value 0-z>.
// Farkmell: 8 lanes, each off / grid (fires when the step counter hits a multiple of A x warp) /
// table (a 16-step table says which lane fires), probability, stumble (random late), and optionally a
// bang into the grid at the left edge of the lane's row (so lane n can drive operators in row n).
#include "../core/Engine.h"
#include "../core/Dsp.h"
#include <cctype>
#include <cstdio>
#include <string>

namespace tf
{
namespace
{
constexpr int GW = 64, GH = 32, GC = GW * GH;
constexpr int kLanes = 8, kTable = 16;

// channel -> module (-1 = built-in drums, -2 = built-in synth)
const int kChanMod[10] = { M_PARTIALS, M_TANTRI, M_ONEIRO, M_OBLIQ, M_CASSETTER, M_GRAINFIELD, -1, -2, M_SONDU, M_NEURO };

std::vector<ParamSpec>& paramList()
{
    static std::vector<ParamSpec> v;
    static std::vector<std::string> names;
    if (!v.empty()) return v;
    names.reserve(256);
    auto add = [&](const std::string& n, const std::string& label, float mn, float mx, float df, int cv, const char* unit) {
        names.push_back(n);
        names.push_back(label);
    };
    // two passes: first collect the strings (so their storage never moves), then the specs
    struct Row { std::string n, l; float mn, mx, df; int cv; const char* u; };
    std::vector<Row> rows = {
        { "run", "play", 0, 1, 1, BOOL, "" },
        { "vol", "volume", 0, 1, 0.8f, LIN, "%" },
        { "drumvol", "drums", 0, 1, 0.8f, LIN, "%" },
        { "synthvol", "synth", 0, 1, 0.6f, LIN, "%" },
        { "wave", "synth wave", 0, 3, 0, INT, "" },
        { "cutoff", "synth cutoff", 150, 12000, 2400, EXP, "Hz" },
        { "reso", "synth resonance", 0, 1, 0.25f, LIN, "" },
        { "decay", "synth decay", 0.04f, 3.0f, 0.35f, EXP, "s" },
        { "envamt", "filter env", 0, 1, 0.5f, LIN, "" },
        { "glide", "synth glide", 0, 0.3f, 0, LIN, "s" },
        { "drumtune", "drum tune", -12, 12, 0, LIN, "st" },
        { "drumdecay", "drum decay", 0.3f, 2.5f, 1, EXP, "x" },
        { "fallback", "off apps → synth", 0, 1, 1, BOOL, "" },
        { "width", "stereo width", 0, 1, 0.6f, LIN, "%" },
        { "fk_on", "farkmell", 0, 1, 0, BOOL, "" },
        { "fk_div", "steps per beat", 1, 8, 4, INT, "" },
        { "fk_stumble", "stumble", 0, 80, 0, LIN, "ms" },
    };
    for (int l = 1; l <= kLanes; ++l)
    {
        const std::string p = "l" + std::to_string(l) + "_", q = "lane " + std::to_string(l) + " ";
        const int defNotes[8] = { 36, 38, 42, 46, 39, 37, 45, 48 };
        rows.push_back({ p + "mode", q + "mode", 0, 2, l <= 3 ? 1.0f : 0.0f, INT, "" });
        rows.push_back({ p + "a", q + "every", 1, 32, (float)(l == 1 ? 4 : l == 2 ? 8 : l == 3 ? 2 : l + 2), INT, "" });
        rows.push_back({ p + "warp", q + "warp", 1, 4, 1, INT, "x" });
        rows.push_back({ p + "ch", q + "channel", 0, 9, 6, INT, "" });
        rows.push_back({ p + "note", q + "note", 24, 96, (float)defNotes[l - 1], INT, "" });
        rows.push_back({ p + "vel", q + "velocity", 0, 1, 0.8f, LIN, "%" });
        rows.push_back({ p + "prob", q + "chance", 0, 1, l == 3 ? 0.7f : 1.0f, LIN, "%" });
        rows.push_back({ p + "grid", q + "bangs grid", 0, 1, 0, BOOL, "" });
    }
    for (int s = 1; s <= kTable; ++s)
        rows.push_back({ "t" + std::to_string(s), "table " + std::to_string(s), 0, kLanes, (float)((s % 4 == 1) ? 1 : (s % 2 == 1 ? 3 : 0)), INT, "" });
    static std::vector<std::string> keep;
    keep.reserve(rows.size() * 2);
    for (auto& r : rows) { keep.push_back(r.n); keep.push_back(r.l); }
    for (size_t i = 0; i < rows.size(); ++i)
        v.push_back({ keep[2 * i].c_str(), rows[i].mn, rows[i].mx, rows[i].df, rows[i].cv, rows[i].u, keep[2 * i + 1].c_str() });
    (void)add;
    return v;
}

enum P
{
    P_RUN = 0, P_VOL, P_DRUMVOL, P_SYNTHVOL, P_WAVE, P_CUTOFF, P_RESO, P_DECAY, P_ENVAMT, P_GLIDE, P_DRUMTUNE, P_DRUMDECAY,
    P_FALLBACK, P_WIDTH, P_FK_ON, P_FK_DIV, P_FK_STUMBLE, P_LANES
};
inline int laneP(int lane, int k) { return P_LANES + lane * 8 + k; } // k: 0 mode 1 a 2 warp 3 ch 4 note 5 vel 6 prob 7 grid
inline int tableP(int s) { return P_LANES + kLanes * 8 + s; }

// ------------------------------------------------------------------------------------------------
// built-in drums: 8 analogue-style voices picked by note (C kick, C# rim, D snare, D# clap, E closed hat,
// F tom low, F# open hat, G tom mid, G# cowbell, A tom high, A# shaker, B noise zap)
struct Drum
{
    int type = 0;
    float t = 0, amp = 0, ph = 0, ph2 = 0, pan = 0, pitchMul = 1, decayMul = 1;
    bool active = false;
    Rng rng;
    Svf bp, hp;
    float hpz = 0;
    void start(int ty, float vel, float tune, float dec, float pn)
    {
        type = ty; t = 0; amp = vel; ph = ph2 = 0; pan = pn; active = true;
        pitchMul = std::pow(2.0f, tune / 12.0f);
        decayMul = dec;
        bp.clear(); hp.clear();
        if (type == 4 || type == 6 || type == 10) { hp.set(7000.0f * pitchMul, 0.8f); bp.set(9000.0f * pitchMul, 1.2f); }
        if (type == 2) bp.set(1800.0f * pitchMul, 0.9f);
        if (type == 3) bp.set(1200.0f * pitchMul, 1.6f);
        if (type == 11) bp.set(3000.0f, 6.0f);
    }
    inline float tick()
    {
        const float sr = kSR;
        t += 1.0f / sr;
        float s = 0, e;
        switch (type)
        {
            case 0: { // kick: sine sweep 150 -> 48 Hz
                const float f = (48.0f + 110.0f * std::exp(-t * 28.0f)) * pitchMul;
                ph += f / sr; e = std::exp(-t * 6.5f / decayMul);
                s = sin01(ph) * e + 0.15f * std::exp(-t * 300.0f);
                if (e < 0.0005f) active = false;
                break;
            }
            case 1: { // rim: two short sines + click
                ph += 1700.0f * pitchMul / sr; ph2 += 820.0f * pitchMul / sr;
                e = std::exp(-t * 60.0f / decayMul);
                s = (0.6f * sin01(ph) + 0.5f * sin01(ph2)) * e;
                if (e < 0.0005f) active = false;
                break;
            }
            case 2: { // snare: body + bandpassed noise
                ph += 190.0f * pitchMul / sr;
                const float body = sin01(ph) * std::exp(-t * 22.0f / decayMul);
                const float n = bp.bp(rng.bi()) * 2.2f * std::exp(-t * 14.0f / decayMul);
                s = 0.55f * body + n;
                if (t > 0.6f * decayMul) active = false;
                break;
            }
            case 3: { // clap: three quick bursts then a tail
                const float tt = t * 1000.0f;
                float env = 0;
                for (int k = 0; k < 3; ++k) { const float d = tt - k * 9.0f; if (d >= 0 && d < 9.0f) env = std::max(env, std::exp(-d * 0.35f)); }
                env = std::max(env, t > 0.027f ? std::exp(-(t - 0.027f) * 12.0f / decayMul) * 0.7f : 0.0f);
                s = bp.bp(rng.bi()) * 3.0f * env;
                if (t > 0.5f * decayMul) active = false;
                break;
            }
            case 4: case 6: case 10: { // hats / shaker: metallic square cluster + noise, highpassed
                static const float fr[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };
                float m = 0;
                for (int k = 0; k < 6; ++k) m += (std::fmod(t * fr[k] * 2.5f * pitchMul, 1.0f) < 0.5f ? 1.0f : -1.0f);
                const float n = (type == 10 ? 1.0f : 0.35f) * rng.bi();
                const float dec = type == 4 ? 55.0f : type == 6 ? 7.0f : 28.0f;
                e = std::exp(-t * dec / decayMul);
                if (type == 10) e *= std::min(1.0f, t * 120.0f);
                s = hp.hp(bp.bp(m * 0.12f + n)) * 2.0f * e;
                if (e < 0.0005f) active = false;
                break;
            }
            case 5: case 7: case 9: { // toms
                const float base = (type == 5 ? 95.0f : type == 7 ? 140.0f : 200.0f) * pitchMul;
                ph += base * (1.0f + 0.5f * std::exp(-t * 20.0f)) / sr;
                e = std::exp(-t * 7.0f / decayMul);
                s = sin01(ph) * e;
                if (e < 0.0005f) active = false;
                break;
            }
            case 8: { // cowbell: two detuned squares through a bandpass
                ph += 540.0f * pitchMul / sr; ph2 += 800.0f * pitchMul / sr;
                const float sq = (std::fmod(ph, 1.0f) < 0.5f ? 0.5f : -0.5f) + (std::fmod(ph2, 1.0f) < 0.5f ? 0.5f : -0.5f);
                e = std::exp(-t * 9.0f / decayMul);
                s = sq * e * 0.6f;
                if (e < 0.0005f) active = false;
                break;
            }
            default: { // zap: fast falling resonant sweep
                ph += (2400.0f * std::exp(-t * 35.0f) + 60.0f) * pitchMul / sr;
                e = std::exp(-t * 12.0f / decayMul);
                s = sin01(ph) * e;
                if (e < 0.0005f) active = false;
                break;
            }
        }
        return s * amp;
    }
};

// built-in synth voice: saw / square / 2-op fm / pluck, through a resonant lowpass with an envelope
struct Voice
{
    bool active = false, held = false;
    int tag = 0;
    float pitch = 60, target = 60, ph = 0, ph2 = 0, vel = 1, env = 0, fenv = 0, t = 0, pan = 0;
    Svf f;
    Delay ks;
    float ksLp = 0;
    int ksLen = 100;
    Rng rng;
};
} // namespace

class Seaflake : public Module
{
public:
    int id() const override { return M_SEAFLAKE; }
    const char* name() const override { return "seaflake"; }
    const ParamSpec* specs(int& count) const override
    {
        auto& v = paramList();
        count = (int)v.size();
        return v.data();
    }

    void prepare() override
    {
        std::memset(grid, '.', sizeof(grid));
        std::memset(var, 0, sizeof(var));
        std::memset(mask, 0, sizeof(mask));
        for (auto& v : voices) v.ks.init(2048);
        rng = 0x9E3779B9u;
        loadDefault();
    }

    void reset() override
    {
        allOff();
        for (auto& d : drums) d.active = false;
        for (auto& v : voices) { v.active = false; v.ks.clear(); }
        nEv = 0;
    }

    // --------------------------------------------------------------------------------------------
    void process(const float*, const float*, float* outL, float* outR, int n) override
    {
        Clock& ck = EngineApi::clock();
        const bool run = p(P_RUN) > 0.5f;
        const double bps = ck.beatsPerSample;
        double beat = ck.beat;
        int i = 0;
        while (i < n)
        {
            // next frame boundary (16th) and next farkmell step inside this block
            int seg = n - i;
            if (run && ck.running)
            {
                const double fpos = beat * 4.0;
                const double nextF = std::floor(fpos) + 1.0;
                const int toF = (int)std::ceil((nextF - fpos) / (bps * 4.0));
                if (toF < seg) seg = std::max(1, toF);
                const int div = clampi((int)p(P_FK_DIV), 1, 8);
                const double spos = beat * div;
                const int toS = (int)std::ceil((std::floor(spos) + 1.0 - spos) / (bps * div));
                if (toS < seg) seg = std::max(1, toS);
            }
            // scheduled events due inside this segment
            runEvents(now, now + seg);
            render(outL + i, outR + i, seg);
            now += seg;
            i += seg;
            const double nb = beat + bps * seg;
            if (run && ck.running)
            {
                if ((int64_t)std::floor(nb * 4.0) != (int64_t)std::floor(beat * 4.0)) frame();
                const int div = clampi((int)p(P_FK_DIV), 1, 8);
                if ((int64_t)std::floor(nb * div) != (int64_t)std::floor(beat * div)) farkStep((int64_t)std::floor(nb * div));
            }
            beat = nb;
        }
        const float vol = p(P_VOL);
        for (int k = 0; k < n; ++k) { outL[k] *= vol; outR[k] *= vol; }
        setState(0, (float)f);
        setState(1, run ? 1.0f : 0.0f);
        setState(3, (float)gridVersion);
        for (int l = 0; l < kLanes; ++l) setState(10 + l, laneFlash[l] = laneFlash[l] * 0.85f);
        setState(20, (float)fkStep);
        setState(21, (float)notesSent);
        for (int c = 0; c < 10; ++c) setState(30 + c, chanFlash[c] = chanFlash[c] * 0.85f);
    }

    void onEvent(const Event& e) override
    {
        switch (e.type)
        {
            case EV_NOTE_ON: synthOn(e.a, e.x, e.y); break;     // the keys (if a screen plays it directly)
            case EV_NOTE_MOVE: synthMove(e.a, e.x); break;
            case EV_NOTE_OFF: synthOff(e.a); break;
            case EV_ALL_OFF: allOff(); break;
            case EV_CMD:
                switch (e.a)
                {
                    case 1: { // set cell
                        const int x = (int)e.x, y = (int)e.y, g = (int)e.z;
                        if (x >= 0 && x < GW && y >= 0 && y < GH) { grid[y * GW + x] = (g > 32 && g < 127) ? (char)g : '.'; ++gridVersion; }
                        break;
                    }
                    case 2: std::memset(grid, '.', sizeof(grid)); ++gridVersion; allOff(); break;
                    case 4: f = 0; break;
                    case 5: frame(); break;
                    case 6: { // fill rect: x,y, z = w*1000+h, w = glyph
                        const int x0 = (int)e.x, y0 = (int)e.y, w = (int)e.z / 1000, h = (int)e.z % 1000, g = (int)e.w;
                        for (int y = y0; y < y0 + h; ++y)
                            for (int x = x0; x < x0 + w; ++x)
                                if (x >= 0 && x < GW && y >= 0 && y < GH) grid[y * GW + x] = (g > 32 && g < 127) ? (char)g : '.';
                        ++gridVersion;
                        break;
                    }
                    case 8: allOff(); break;
                    case 9: { // audition: channel x, midi note y, velocity z
                        noteOut((int)e.x, e.y, clampf(e.z, 0, 1), 2, 0, false);
                        break;
                    }
                    case 10: { // fire a lane now (from the farkmell page)
                        fireLane(clampi((int)e.x, 0, kLanes - 1), true);
                        break;
                    }
                    case 11: loadDefault(); break;
                    default: break;
                }
                break;
            default: break;
        }
    }

    // a whole grid arrives as a "sample": [w, h, glyph...] as 16-bit values
    SampleBuf* adoptSample(int slot, SampleBuf* s) override
    {
        if (slot != 99 || s->frames < 2) return s;
        auto at = [&](int i) { return (int)std::lrint(s->L[i] * 32768.0f); };
        const int w = at(0), h = at(1);
        std::memset(grid, '.', sizeof(grid));
        for (int y = 0; y < h && y < GH; ++y)
            for (int x = 0; x < w && x < GW; ++x)
            {
                const int k = 2 + y * w + x;
                if (k >= s->frames) break;
                const int g = at(k);
                grid[y * GW + x] = (g > 32 && g < 127) ? (char)g : '.';
            }
        f = 0;
        loadbang = true;
        allOff();
        ++gridVersion;
        return s;
    }

    int readArray(int which, float* out, int max) override
    {
        if (which == 0) { const int n = std::min(max, GC); for (int i = 0; i < n; ++i) out[i] = (float)(unsigned char)grid[i]; return n; }
        if (which == 1) { const int n = std::min(max, GC); for (int i = 0; i < n; ++i) out[i] = (float)(lockv[i] | (portv[i] << 1)); return n; }
        if (which == 2) { if (max >= 2) { out[0] = GW; out[1] = GH; } return 2; }
        return 0;
    }

private:
    // ---------------------------------------------------------------------------------- grid ops
    char grid[GC], snap[GC];
    uint8_t lockv[GC] = {}, portv[GC] = {}, lockNow[GC] = {}, portNow[GC] = {};
    char var[96];
    uint16_t mask[96];
    uint32_t f = 0;
    uint32_t rng = 1;
    bool loadbang = true;
    int gridVersion = 0;
    int64_t now = 0;
    int notesSent = 0;
    float laneFlash[kLanes] = {}, chanFlash[10] = {};
    int64_t fkStep = 0;

    static bool inb(int x, int y) { return x >= 0 && x < GW && y >= 0 && y < GH; }
    char G(int x, int y) const { return inb(x, y) ? grid[y * GW + x] : 0; }
    bool W(int x, int y, char g)
    {
        if (!g || !inb(x, y)) return false;
        char& c = grid[y * GW + x];
        if (c == g) return false;
        c = (g > 32 && g < 127) ? g : '.';
        return true;
    }
    void L(int x, int y) { if (inb(x, y)) lockNow[y * GW + x] = 1; }
    void Pk(int x, int y) { if (inb(x, y)) { lockNow[y * GW + x] = 1; portNow[y * GW + x] = 1; } }
    static int V(char g)
    {
        if (!g || g == '.' || g == '*') return 0;
        if (g >= '0' && g <= '9') return g - '0';
        if (g >= 'a' && g <= 'z') return g - 'a' + 10;
        if (g >= 'A' && g <= 'Z') return g - 'A' + 10;
        return -1;
    }
    static char K(int v) { if (v < 0) return 0; return "0123456789abcdefghijklmnopqrstuvwxyz"[v % 36]; }
    char LG(int x, int y, char def) const { const char g = G(x, y); return ((g == '.' || g == '*') && def) ? def : g; }
    int LV(int x, int y, char def, int mn, int mx) const { return clampi(V(LG(x, y, def)), mn, mx); }
    bool hasBang(int x, int y) const { return G(x + 1, y) == '*' || G(x - 1, y) == '*' || G(x, y + 1) == '*' || G(x, y - 1) == '*'; }
    void outS(int x, int y, char g)
    {
        if (!g) return;
        const char r = G(x + 1, y);
        if (r >= 'A' && r <= 'Z') g = (char)std::toupper((unsigned char)g);
        W(x, y + 1, g);
    }
    void bangOut(int x, int y, bool b) { W(x, y + 1, b ? '*' : '.'); L(x, y + 1); }
    uint32_t rnd() { uint32_t r = rng; r ^= r << 13; r ^= r >> 17; r ^= r << 5; return rng = r; }
    float rnd01() { return (float)(rnd() >> 8) * (1.0f / 16777216.0f); }
    static int varI(char k) { return (k > 32 && k < 127) ? k - 32 : -1; }
    void varSet(char k, char v) { const int i = varI(k); if (i >= 0) var[i] = v; }
    char varGet(char k) const { const int i = varI(k); if (i < 0 || !var[i]) return '.'; return var[i] == 1 ? 0 : var[i]; }

    static int noteId(char note, int octave)
    {
        static const int semi[7] = { 9, 11, 0, 2, 4, 5, 7 };
        int n, sharp = 0;
        if (note >= 'A' && note <= 'Z') n = note - 'A';
        else if (note >= 'a' && note <= 'z') { n = note - 'a'; sharp = 1; }
        else return -1;
        const int octOff = n < 7 ? 0 : (n - 2) / 7;
        const int total = octOff * 12 + semi[n % 7] + sharp;
        const int value = total % 12;
        const int oct = clampi(octave + total / 12, 0, 8);
        return clampi(oct * 12 + value + 24, 0, 127);
    }

    static bool isOp(char g)
    {
        if ((g >= 'a' && g <= 'z') || (g >= 'A' && g <= 'Z')) return true;
        return g && std::strchr("*#$:%!?()+@^&~|=;\"/'\\[]{<>-_}`,", g) != nullptr;
    }

    void move(char g, int x, int y, int dx, int dy)
    {
        const int nx = x + dx, ny = y + dy;
        if (!inb(nx, ny) || G(nx, ny) != '.') { W(x, y, '*'); return; }
        W(x, y, '.');
        W(nx, ny, g);
        L(nx, ny);
    }

    int readMsg(int x, int y, int from, char* msg)
    {
        int n = 0;
        for (int i = from; i <= 36; ++i)
        {
            const char c = G(x + i, y);
            L(x + i, y);
            if (c == '.' || !c) break;
            msg[n++] = c;
        }
        msg[n] = 0;
        return n;
    }

    // ---------------------------------------------------------------------------------- timed events
    enum EvKind { E_NOTEOFF = 0, E_NOTE = 1, E_BURST = 2, E_LANE = 3 };
    struct TEv { int64_t due; int kind, ch, tag, x, y, lane; float pitch, vel; };
    static constexpr int kEvMax = 256;
    TEv ev[kEvMax];
    int nEv = 0;

    void schedule(const TEv& e)
    {
        if (nEv >= kEvMax)
        {
            // full: drop the latest-due event unless this one is a note off (those must happen)
            if (e.kind != E_NOTEOFF) return;
            int worst = 0;
            for (int i = 1; i < nEv; ++i) if (ev[i].due > ev[worst].due) worst = i;
            ev[worst] = e;
            return;
        }
        ev[nEv++] = e;
    }

    void runEvents(int64_t from, int64_t to)
    {
        (void)from;
        for (int i = 0; i < nEv;)
        {
            if (ev[i].due < to)
            {
                const TEv e = ev[i];
                ev[i] = ev[--nEv];
                switch (e.kind)
                {
                    case E_NOTEOFF: noteOffNow(e.ch, e.tag); break;
                    case E_NOTE: noteOut(e.ch, e.pitch, e.vel, e.lane > 0 ? e.lane : 1, 0, false, true); break;
                    case E_BURST:
                    {
                        if (G(e.x, e.y) != '~') break;
                        W(e.x, e.y + 1, '*');
                        uint16_t seen[24];
                        int nseen = 1;
                        seen[0] = (uint16_t)(e.y * GW + e.x);
                        triggerNeighbors(e.x, e.y + 1, seen, nseen);
                        W(e.x, e.y + 1, '.');
                        ++gridVersion;
                        break;
                    }
                    case E_LANE: fireLane(e.lane, false); break;
                }
                continue;
            }
            ++i;
        }
    }

    int64_t frameSamples() const { return (int64_t)(44100.0 * 60.0 / std::max(30.0, EngineApi::clock().bpm) / 4.0); }

    // ---------------------------------------------------------------------------------- notes out
    struct Active { int ch, tag; int64_t off; bool used; };
    Active act[48] = {};
    int nextTag = 70000;

    // channel ch (0..9), pitch (MIDI, fractional ok), vel 0..1, len in frames; mono: one note per channel
    void noteOut(int ch, float pitch, float vel, int lenFrames, int mono, bool cutSame, bool fromEv = false)
    {
        (void)fromEv;
        ch = clampi(ch, 0, 9);
        chanFlash[ch] = 1.0f;
        ++notesSent;
        if (vel <= 0.0f) return;
        int mod = kChanMod[ch];
        if (mod >= 0 && !Engine::get().power(mod) && p(P_FALLBACK) > 0.5f) mod = -2;
        if (mod == -1) { drumHit((int)std::lrint(pitch), vel); return; }
        if (mono || cutSame)
            for (auto& a : act)
                if (a.used && a.ch == ch && (mono || true)) { if (mono) { noteOffNow(a.ch, a.tag); } }
        const int tag = nextTag++;
        if (nextTag > 90000) nextTag = 70000;
        if (mod == -2) synthOn(tag, pitch, vel);
        else EngineApi::sendNote(mod, EV_NOTE_ON, tag, pitch, vel, 0.5f);
        // remember it for the off
        Active* slot = nullptr;
        for (auto& a : act) if (!a.used) { slot = &a; break; }
        if (!slot)
        {
            slot = &act[0];
            for (auto& a : act) if (a.off < slot->off) slot = &a;
            noteOffNow(slot->ch, slot->tag);
        }
        slot->used = true;
        slot->ch = ch;
        slot->tag = tag;
        const int64_t len = std::max<int64_t>(1, (int64_t)lenFrames) * frameSamples() - 64;
        slot->off = now + len;
        TEv e {};
        e.due = now + std::max<int64_t>(32, len);
        e.kind = E_NOTEOFF;
        e.ch = ch;
        e.tag = tag;
        schedule(e);
    }

    void noteOffNow(int ch, int tag)
    {
        for (auto& a : act)
            if (a.used && a.tag == tag)
            {
                a.used = false;
                int mod = kChanMod[clampi(ch, 0, 9)];
                // whichever way it went on, send the off both ways: harmless and never leaves a voice hanging
                synthOff(tag);
                if (mod >= 0) EngineApi::sendNote(mod, EV_NOTE_OFF, tag, 0, 0, 0);
            }
    }

    void bendChannel(int ch, float semis)
    {
        ch = clampi(ch, 0, 9);
        const int mod = kChanMod[ch];
        for (auto& a : act)
            if (a.used && a.ch == ch)
            {
                for (auto& v : voices) if (v.active && v.tag == a.tag) v.target = lastPitch[ch] + semis;
                if (mod >= 0) EngineApi::sendNote(mod, EV_NOTE_MOVE, a.tag, lastPitch[ch] + semis, 1.0f, 0.5f);
            }
    }
    float lastPitch[10] = {};

    void allOff()
    {
        for (auto& a : act) if (a.used) noteOffNow(a.ch, a.tag);
        for (auto& v : voices) if (v.active) { v.held = false; }
        for (int i = 0; i < nEv;) { if (ev[i].kind == E_NOTEOFF) { ev[i] = ev[--nEv]; continue; } ++i; }
        for (int m : { M_PARTIALS, M_TANTRI, M_ONEIRO, M_OBLIQ, M_CASSETTER, M_GRAINFIELD, M_SONDU, M_NEURO })
            EngineApi::sendNote(m, EV_ALL_OFF, 0, 0, 0, 0);
    }

    // ---------------------------------------------------------------------------------- frame
    void triggerNeighbors(int x, int y, uint16_t* seen, int& nseen)
    {
        static const int d[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
        for (auto& k : d)
        {
            const int ox = x + k[0], oy = y + k[1];
            if (!inb(ox, oy)) continue;
            const uint16_t idn = (uint16_t)(oy * GW + ox);
            bool dup = false;
            for (int i = 0; i < nseen; ++i) if (seen[i] == idn) dup = true;
            if (dup) continue;
            const char g = G(ox, oy);
            if (!isOp(g) || g == '*') continue;
            if (nseen >= 24) return;
            seen[nseen++] = idn;
            runOp(g, ox, oy, true);
            const char lg = (char)std::tolower((unsigned char)g);
            const bool bo = lg == 'd' || lg == 'f' || lg == 'u' || g == '^' || g == '&' || g == '~';
            if (!bo || G(ox, oy + 1) != '*') continue;
            triggerNeighbors(ox, oy + 1, seen, nseen);
            W(ox, oy + 1, '.');
        }
    }

    int directive(int i, int& value) const
    {
        const int x = i % GW;
        if (x + 5 > GW) return 0;
        const char k1 = (char)std::tolower((unsigned char)snap[i + 1]);
        if (k1 != 'b' && k1 != 'a') return 0;
        static const char want[] = "$?pm:";
        for (int k = 2; k < 5; ++k) if (std::tolower((unsigned char)snap[i + k]) != want[k]) return 0;
        int n = 0, v = 0;
        while (n < 3 && x + 5 + n < GW && std::isdigit((unsigned char)snap[i + 5 + n])) { v = v * 10 + (snap[i + 5 + n] - '0'); ++n; }
        if (!n) return 0;
        value = k1 == 'a' ? v * 4 : v;
        return 5 + n;
    }

    void frame()
    {
        std::memset(lockNow, 0, sizeof(lockNow));
        std::memset(portNow, 0, sizeof(portNow));
        std::memset(var, 0, sizeof(var));
        std::memcpy(snap, grid, GC);
        for (int i = 0; i < GC; ++i)
        {
            const char g = snap[i];
            if (g == '.') continue;
            if (g == '$')
            {
                int v = 0;
                const int nn = directive(i, v);
                if (nn)
                {
                    if (v >= 40 && v <= 240 && v != bpmDirective)
                    {
                        bpmDirective = v;
                        Engine::get().mprm[MP_BPM].store((float)v);
                    }
                    i += nn - 1;
                    continue;
                }
            }
            if (!isOp(g) || lockNow[i]) continue;
            const int x = i % GW, y = i / GW;
            const bool passive = !(g >= 'a' && g <= 'z');
            if (passive || hasBang(x, y)) runOp(g, x, y, false);
        }
        ++f;
        loadbang = false;
        std::memcpy(lockv, lockNow, GC);
        std::memcpy(portv, portNow, GC);
        ++gridVersion;
    }
    int bpmDirective = 0;

    void runOp(char g, int x, int y, bool force)
    {
        const bool banged = force || hasBang(x, y);
        const char lg = (g >= 'A' && g <= 'Z') ? (char)(g + 32) : g;
        switch (lg)
        {
            case 'a': case 'b': case 'm':
            {
                const int a = LV(x - 1, y, 0, 0, 36), b = LV(x + 1, y, 0, 0, 36);
                const int r = lg == 'a' ? a + b : lg == 'm' ? a * b : (b > a ? b - a : a - b);
                L(x - 1, y); L(x + 1, y); L(x, y + 1);
                outS(x, y, K(r));
                break;
            }
            case 'c':
            {
                const int rate = LV(x - 1, y, 0, 1, 36), mod = LV(x + 1, y, '8', 0, 36);
                L(x - 1, y); L(x + 1, y); L(x, y + 1);
                if (mod) outS(x, y, K((int)((f / rate) % mod)));
                break;
            }
            case 'd':
            {
                const int rate = LV(x - 1, y, 0, 1, 36), mod = LV(x + 1, y, '8', 0, 36);
                L(x - 1, y); L(x + 1, y);
                bangOut(x, y, (mod && f % (uint32_t)(mod * rate) == 0) || mod == 1);
                break;
            }
            case 'e': move(g, x, y, 1, 0); break;
            case 'n': move(g, x, y, 0, -1); break;
            case 's': move(g, x, y, 0, 1); break;
            case 'w': move(g, x, y, -1, 0); break;
            case 'f':
            {
                const bool eq = LG(x - 1, y, 0) == LG(x + 1, y, 0);
                L(x - 1, y); L(x + 1, y);
                bangOut(x, y, eq);
                break;
            }
            case 'g':
            {
                const int len = LV(x - 1, y, 0, 1, 36), ox = LV(x - 3, y, 0, 0, 36), oy = LV(x - 2, y, 0, 0, 36) + 1;
                for (int o = 0; o < len; ++o) W(x + ox + o, y + oy, G(x + o + 1, y));
                L(x - 3, y); L(x - 2, y); L(x - 1, y);
                for (int o = 0; o < len; ++o) { L(x + o + 1, y); L(x + ox + o, y + oy); }
                break;
            }
            case 'h': L(x, y + 1); break;
            case 'i':
            {
                const int step = LV(x - 1, y, '1', 0, 36), mod = LV(x + 1, y, 0, 0, 36), v = LV(x, y + 1, 0, 0, 36);
                L(x - 1, y); L(x + 1, y); L(x, y + 1);
                outS(x, y, K((v + step) % (mod > 0 ? mod : 36)));
                break;
            }
            case 'j':
            {
                const char v = G(x, y - 1);
                if (v != g)
                {
                    int i = 0;
                    while (inb(x, y + i)) if (G(x, y + ++i) != g) break;
                    L(x, y - 1); L(x, y + i);
                    W(x, y + i, v);
                }
                break;
            }
            case 'k':
            {
                const int len = LV(x - 1, y, 0, 1, 36);
                L(x - 1, y);
                for (int o = 0; o < len; ++o)
                {
                    const char key = G(x + o + 1, y);
                    L(x + o + 1, y);
                    if (key == '.' || !key) continue;
                    L(x + o + 1, y + 1);
                    W(x + o + 1, y + 1, varGet(key));
                }
                break;
            }
            case 'l':
            {
                const char a = LG(x - 1, y, 0), b = LG(x + 1, y, 0);
                L(x - 1, y); L(x + 1, y); L(x, y + 1);
                if (a != '.' && b != '.') { const int va = V(a), vb = V(b); outS(x, y, K(va < vb ? va : vb)); }
                else W(x, y + 1, '.');
                break;
            }
            case 'o':
            {
                const int ox = LV(x - 2, y, 0, 0, 36), oy = LV(x - 1, y, 0, 0, 36);
                const char v = G(x + ox + 1, y + oy);
                L(x - 2, y); L(x - 1, y); L(x, y + 1);
                Pk(x + ox + 1, y + oy);
                W(x, y + 1, v);
                break;
            }
            case 'p':
            {
                const int len = LV(x - 1, y, 0, 1, 36), key = LV(x - 2, y, 0, 0, 36);
                for (int o = 0; o < len; ++o) L(x + o, y + 1);
                L(x - 2, y); L(x - 1, y); L(x + 1, y);
                Pk(x + key % len, y + 1);
                W(x + key % len, y + 1, G(x + 1, y));
                break;
            }
            case 'q':
            {
                const int len = LV(x - 1, y, 0, 1, 36), ox = LV(x - 3, y, 0, 0, 36), oy = LV(x - 2, y, 0, 0, 36);
                for (int o = 0; o < len; ++o) W(x + o - len + 1, y + 1, G(x + ox + o + 1, y + oy));
                L(x - 3, y); L(x - 2, y); L(x - 1, y);
                for (int o = 0; o < len; ++o) { Pk(x + ox + o + 1, y + oy); L(x + o - len + 1, y + 1); }
                break;
            }
            case 'r':
            {
                const int mn = LV(x - 1, y, 0, 0, 36), mx = LV(x + 1, y, 0, 0, 36);
                const int range = (mx > 0 ? mx : 36) - mn;
                const int64_t scaled = ((int64_t)rnd() * range) >> 32;
                L(x - 1, y); L(x + 1, y); L(x, y + 1);
                outS(x, y, K(mn + (int)scaled));
                break;
            }
            case 't':
            {
                const int len = LV(x - 1, y, 0, 1, 36), key = LV(x - 2, y, 0, 0, 36);
                for (int o = 0; o < len; ++o) L(x + o + 1, y);
                L(x - 2, y); L(x - 1, y); L(x, y + 1);
                Pk(x + key % len + 1, y);
                W(x, y + 1, G(x + key % len + 1, y));
                break;
            }
            case 'u':
            {
                const int step = LV(x - 1, y, '1', 0, 36), mx = LV(x + 1, y, '8', 1, 36);
                L(x - 1, y); L(x + 1, y);
                bangOut(x, y, (uint32_t)(step * (f + mx - 1)) % (uint32_t)mx + (uint32_t)step >= (uint32_t)mx);
                break;
            }
            case 'v':
            {
                const char w = G(x - 1, y), r = G(x + 1, y);
                L(x - 1, y); L(x + 1, y);
                if (w == '.' && r != '.') { L(x, y + 1); W(x, y + 1, varGet(r)); }
                else if (w != '.') varSet(w, r);
                break;
            }
            case 'x':
            {
                const int ox = LV(x - 2, y, 0, 0, 36), oy = LV(x - 1, y, 0, 0, 36) + 1;
                L(x - 2, y); L(x - 1, y); L(x + 1, y); L(x + ox, y + oy);
                W(x + ox, y + oy, G(x + 1, y));
                break;
            }
            case 'y':
            {
                const char v = G(x - 1, y);
                if (v != g)
                {
                    int i = 0;
                    while (inb(x + i, y)) if (G(x + ++i, y) != g) break;
                    L(x - 1, y); L(x + i, y);
                    W(x + i, y, v);
                }
                break;
            }
            case 'z':
            {
                const int rate = LV(x - 1, y, '1', 0, 36), target = LV(x + 1, y, 0, 0, 36), v = LV(x, y + 1, 0, 0, 36);
                const int mod = v <= target - rate ? rate : v >= target + rate ? -rate : target - v;
                L(x - 1, y); L(x + 1, y); L(x, y + 1);
                outS(x, y, K(v + mod));
                break;
            }
            case '*': W(x, y, '.'); break;
            case '#':
                for (int i = x + 1; i <= GW; ++i) { L(i, y); if (G(i, y) == '#') break; }
                L(x, y);
                break;
            case '^':
            {
                const int chance = LV(x + 1, y, 'i', 0, 35);
                L(x + 1, y);
                bangOut(x, y, hasBang(x, y) && (uint64_t)rnd() * 35 < ((uint64_t)chance << 32));
                break;
            }
            case '&':
            {
                const int rate = LV(x - 1, y, '1', 1, 36), len = LV(x + 1, y, '4', 1, 36), phase = LV(x, y - 1, '0', 0, 35) % len;
                L(x - 1, y); L(x + 1, y); L(x, y - 1);
                bangOut(x, y, f % (uint32_t)rate == 0 && (int)((f / rate) % len) == phase);
                break;
            }
            case '~':
            {
                const bool trig = force || G(x - 1, y) == '*' || G(x + 1, y) == '*' || G(x, y - 1) == '*';
                const int rep = LV(x + 1, y, '4', 0, 35), dv = LV(x + 2, y, '1', 1, 35), mul = LV(x + 3, y, '1', 1, 35);
                L(x + 1, y); L(x + 2, y); L(x + 3, y);
                if (trig && rep >= 1)
                {
                    const int64_t interval = std::max<int64_t>(44, frameSamples() * dv / mul);
                    for (int k = 0; k < rep && k < 16; ++k)
                    {
                        TEv e {};
                        e.due = now + interval * k + 1;
                        e.kind = E_BURST;
                        e.x = x;
                        e.y = y;
                        schedule(e);
                    }
                }
                if (!force) bangOut(x, y, false);
                break;
            }
            case '|':
            {
                const int w = LV(x - 2, y, '8', 1, 35), h = LV(x - 1, y, '4', 1, 35);
                if (banged)
                {
                    const bool muted = G(x, y + 1) == '#';
                    for (int k = 1; k <= h; ++k)
                    {
                        for (int e = 0; e < 2; ++e)
                        {
                            const int gx = x + (e ? w + 1 : 0);
                            if (!inb(gx, y + k)) continue;
                            if (!muted) W(gx, y + k, '#');
                            else if (G(gx, y + k) == '#') { W(gx, y + k, '.'); L(gx, y + k); }
                        }
                        if (!muted) for (int dx = 1; dx <= w; ++dx) L(x + dx, y + k);
                    }
                }
                L(x - 2, y); L(x - 1, y);
                break;
            }
            case '+':
            {
                const char key = LG(x - 1, y, '0');
                static const char cMajor[] = "101011010101";
                uint16_t m = 0;
                for (int q = 0; q < 12; ++q) { if (LV(x + 1 + q, y, cMajor[q], 0, 1) > 0) m |= (uint16_t)(1 << q); L(x + 1 + q, y); }
                L(x - 1, y);
                const int i = varI(key);
                if (i >= 0) { var[i] = 1; mask[i] = m; }
                break;
            }
            case '$':
            {
                char msg[40];
                const int nn = readMsg(x, y, 1, msg);
                if (banged && nn) command(msg, nn);
                break;
            }
            case ';': case '=':
            {
                char msg[40];
                readMsg(x, y, g == '=' ? 2 : 1, msg);
                if (g == '=') L(x + 1, y);
                break;
            }
            case ':': case '%':
            {
                const char c = G(x + 1, y), o = G(x + 2, y), nn = G(x + 3, y);
                for (int i = 1; i <= 5; ++i) L(x + i, y);
                if (!banged) break;
                if (c == '.' || o == '.' || nn == '.' || !nn || std::isdigit((unsigned char)nn)) break;
                const int ch = LV(x + 1, y, 0, 0, 36);
                const int idn = noteId(nn, LV(x + 2, y, 0, 0, 8));
                const int vel = LV(x + 4, y, 'f', 0, 16);
                const int len = LV(x + 5, y, '1', 0, 32);
                if (idn < 0 || ch > 9) break;
                lastPitch[ch] = (float)idn;
                noteOut(ch, (float)idn, vel / 16.0f, std::max(1, len), g == '%' ? 1 : 0, false);
                break;
            }
            case '(':
            {
                const char nn = G(x + 3, y);
                for (int i = 1; i <= 5; ++i) L(x + i, y);
                if (!banged) break;
                if (nn == '.' || !nn || std::isdigit((unsigned char)nn)) break;
                const int ch = LV(x + 1, y, '0', 0, 9);
                const int idn = noteId(nn, LV(x + 2, y, '4', 0, 8));
                const int vel = LV(x + 4, y, 'f', 0, 16);
                if (idn < 0) break;
                // just intonation: the pitch itself moves (Tafel notes take fractional pitch)
                static const float jiCents[12] = { 0, 11.73f, 3.91f, 15.64f, -13.69f, -1.96f, -9.78f, 1.96f, 13.69f, -15.64f, -3.91f, -11.73f };
                const float pitch = (float)idn + jiCents[(idn - 24) % 12] / 100.0f;
                lastPitch[ch] = pitch;
                noteOut(ch, pitch, vel / 16.0f, std::max(1, LV(x + 5, y, '1', 0, 32)), 0, false);
                break;
            }
            case ')':
            {
                for (int i = 1; i <= 6; ++i) L(x + i, y);
                if (!banged) break;
                const int vi = varI(LG(x + 4, y, '0'));
                if (vi < 0 || var[vi] != 1 || !mask[vi]) break;
                int notes[12], nn = 0;
                for (int q = 0; q < 12; ++q) if (mask[vi] & (1 << q)) notes[nn++] = q;
                const int degree = LV(x + 3, y, '1', 1, 35) - 1;
                const int oct = LV(x + 2, y, '4', 0, 8) + degree / nn;
                const int idn = clampi(24 + oct * 12 + notes[degree % nn], 0, 127);
                const int ch = LV(x + 1, y, '0', 0, 9);
                const int vel = LV(x + 5, y, 'f', 0, 16);
                lastPitch[ch] = (float)idn;
                noteOut(ch, (float)idn, vel / 16.0f, std::max(1, LV(x + 6, y, '1', 0, 32)), 0, false);
                break;
            }
            case '@':
            {
                // shaped sequence: channel, octave, note, velocity, shape 1-4, repeats, duration (frames), width
                const char nn = G(x + 3, y);
                for (int i = 1; i <= 8; ++i) L(x + i, y);
                if (nn == '.' || !nn || std::isdigit((unsigned char)nn)) break;
                const int ch = LV(x + 1, y, '0', 0, 9);
                const int idn = noteId(nn, LV(x + 2, y, '4', 0, 8));
                const int vel = LV(x + 4, y, 'f', 0, 16);
                const int shape = LV(x + 5, y, '1', 1, 4), count = LV(x + 6, y, '1', 0, 35), dur = LV(x + 7, y, '1', 1, 36), pw = LV(x + 8, y, 'i', 1, 35);
                if (idn < 0 || !banged || count < 1) break;
                const double durS = (double)dur * (double)frameSamples();
                for (int k = 0; k < count && k < 32; ++k)
                {
                    const double pp = count < 2 ? 0.0 : (double)k / count, q = 1.0 - pp;
                    double pos = pp;
                    if (shape == 1) pos = 1.0 - std::sqrt(q);
                    if (shape == 2) pos = std::sqrt(pp);
                    if (shape == 3) pos = pp < 0.5 ? std::sqrt(pp / 2.0) : 1.0 - std::sqrt(q / 2.0);
                    if (shape == 4) pos = pp * pw / 36.0;
                    TEv e {};
                    e.due = now + (int64_t)(pos * durS) + 1;
                    e.kind = E_NOTE;
                    e.ch = ch;
                    e.pitch = (float)idn;
                    e.vel = vel / 16.0f;
                    e.lane = 1;
                    schedule(e);
                }
                break;
            }
            case '!':
            {
                // set an app's parameter: channel (app), param index (0-z), value 0-z -> min..max
                const char c = G(x + 1, y), k = G(x + 2, y);
                for (int i = 1; i <= 3; ++i) L(x + i, y);
                if (!banged || c == '.' || k == '.') break;
                const int ch = LV(x + 1, y, 0, 0, 9);
                const int pi = LV(x + 2, y, 0, 0, 36);
                const float raw = LV(x + 3, y, 0, 0, 35) / 35.0f;
                int mod = kChanMod[ch];
                if (mod == -1 || mod == -2) mod = M_SEAFLAKE;
                Module* m = Engine::get().module(mod);
                if (!m) break;
                int np = 0;
                const ParamSpec* ps = m->specs(np);
                if (pi >= np) break;
                float v = ps[pi].curve == EXP && ps[pi].min > 0 ? ps[pi].min * std::pow(ps[pi].max / ps[pi].min, raw) : ps[pi].min + (ps[pi].max - ps[pi].min) * raw;
                if (ps[pi].curve == INT || ps[pi].curve == BOOL) v = std::round(v);
                m->prm[pi].store(v);
                chanFlash[ch] = 1.0f;
                break;
            }
            case '?':
            {
                // pitch bend on a channel's held notes: channel, lsb, msb (0-z) -> +/- 2 semitones
                const char c = G(x + 1, y), l = G(x + 2, y);
                for (int i = 1; i <= 3; ++i) L(x + i, y);
                if (!banged || c == '.' || l == '.') break;
                const float v = (LV(x + 3, y, 0, 0, 35) * 36 + LV(x + 2, y, 0, 0, 35)) / (36.0f * 36.0f - 1.0f);
                bendChannel(LV(x + 1, y, 0, 0, 9), (v - 0.5f) * 4.0f);
                break;
            }
            case '-':
            {
                // a drum trigger: - followed by a drum number (0-b)
                const char c = G(x + 1, y);
                L(x + 1, y);
                if (!banged || c == '.' || !c) break;
                drumHit(36 + LV(x + 1, y, 0, 0, 11), 0.9f);
                break;
            }
            case '`': bangOut(x, y, loadbang); break;
            default:
                // the Teletype-only operators (> < , ' " / _ [ ] { } \) read nothing here: lock their cells
                if (std::strchr("><,'\"/_[]{}\\", g)) for (int i = 1; i <= 3; ++i) L(x + i, y);
                break;
        }
    }

    void command(const char* msg, int len)
    {
        std::string s(msg, len);
        for (auto& c : s) c = (char)std::tolower((unsigned char)c);
        int v = 0;
        if (std::sscanf(s.c_str(), "bpm:%d", &v) == 1 && v >= 40 && v <= 240) Engine::get().mprm[MP_BPM].store((float)v);
        else if (std::sscanf(s.c_str(), "apm:%d", &v) == 1 && v * 4 >= 40 && v * 4 <= 240) Engine::get().mprm[MP_BPM].store((float)(v * 4));
        else if (s == "stop") prm[P_RUN].store(0.0f);
        else if (s == "panic") allOff();
    }

    // ---------------------------------------------------------------------------------- farkmell
    void farkStep(int64_t step)
    {
        fkStep = step;
        if (p(P_FK_ON) < 0.5f) return;
        const int tstep = (int)(step % kTable);
        const int tableLane = (int)p(tableP(tstep));
        const float stumbleMs = p(P_FK_STUMBLE);
        for (int l = 0; l < kLanes; ++l)
        {
            const int mode = (int)p(laneP(l, 0));
            bool fire = false;
            if (mode == 1)
            {
                const int64_t period = std::max(1, (int)p(laneP(l, 1))) * std::max(1, (int)p(laneP(l, 2)));
                fire = step % period == 0;
            }
            else if (mode == 2) fire = tableLane == l + 1;
            if (!fire) continue;
            if (rnd01() >= p(laneP(l, 6))) continue;
            if (stumbleMs > 0.01f)
            {
                TEv e {};
                e.due = now + (int64_t)(rnd01() * stumbleMs * 44.1f) + 1;
                e.kind = E_LANE;
                e.lane = l;
                schedule(e);
            }
            else fireLane(l, false);
        }
    }

    void fireLane(int l, bool manual)
    {
        laneFlash[l] = 1.0f;
        (void)manual;
        const int ch = (int)p(laneP(l, 3));
        const float note = p(laneP(l, 4)), vel = p(laneP(l, 5));
        noteOut(ch, note, vel, 1, 0, false);
        if (p(laneP(l, 7)) > 0.5f && inb(0, l))
        {
            // a bang at the left edge of the lane's row: the operator right of it runs now
            const char keep = G(0, l);
            W(0, l, '*');
            uint16_t seen[24];
            int nseen = 1;
            seen[0] = (uint16_t)(l * GW);
            triggerNeighbors(0, l, seen, nseen);
            W(0, l, keep == '*' ? '.' : keep);
            ++gridVersion;
        }
    }

    // ---------------------------------------------------------------------------------- sound
    Drum drums[12];
    Voice voices[8];
    int voiceRR = 0;

    void drumHit(int note, float vel)
    {
        const int type = ((note % 12) + 12) % 12;
        Drum* d = &drums[type];
        d->start(type, vel * 0.9f, p(P_DRUMTUNE), p(P_DRUMDECAY), ((type * 5) % 7 - 3) / 3.0f * 0.35f);
    }

    void synthOn(int tag, float pitch, float vel)
    {
        Voice* v = nullptr;
        for (auto& c : voices) if (!c.active) { v = &c; break; }
        if (!v)
        {
            v = &voices[voiceRR];
            voiceRR = (voiceRR + 1) % 8;
        }
        const bool glide = p(P_GLIDE) > 0.001f && v->active;
        v->active = true;
        v->held = true;
        v->tag = tag;
        v->target = pitch;
        if (!glide) v->pitch = pitch;
        v->vel = clampf(vel, 0.05f, 1.0f);
        v->t = 0;
        v->env = glide ? v->env : 0.0f;
        v->fenv = 1.0f;
        v->pan = ((tag * 37) % 100) / 100.0f * 2.0f - 1.0f;
        v->f.clear();
        if ((int)p(P_WAVE) == 3)
        {
            // pluck: fill the string with a noise burst
            const float fr = mtof(pitch);
            v->ksLen = clampi((int)(44100.0f / fr), 2, 2000);
            v->ks.clear();
            for (int k = 0; k < v->ksLen; ++k) v->ks.push(v->rng.bi() * v->vel);
            v->ksLp = 0;
        }
    }
    void synthMove(int tag, float pitch) { for (auto& v : voices) if (v.active && v.tag == tag) v.target = pitch; }
    void synthOff(int tag) { for (auto& v : voices) if (v.active && v.tag == tag) v.held = false; }

    void render(float* L, float* R, int n)
    {
        std::memset(L, 0, sizeof(float) * n);
        std::memset(R, 0, sizeof(float) * n);
        const float dv = p(P_DRUMVOL), sv = p(P_SYNTHVOL), width = p(P_WIDTH);
        for (auto& d : drums)
        {
            if (!d.active) continue;
            const float pan = d.pan * width;
            const float gl = std::sqrt(0.5f * (1.0f - pan)), gr = std::sqrt(0.5f * (1.0f + pan));
            for (int i = 0; i < n && d.active; ++i)
            {
                const float s = d.tick() * dv;
                L[i] += s * gl;
                R[i] += s * gr;
            }
        }
        const int wave = (int)p(P_WAVE);
        const float cut = p(P_CUTOFF), res = p(P_RESO), dec = p(P_DECAY), envAmt = p(P_ENVAMT);
        const float glideK = p(P_GLIDE) > 0.001f ? 1.0f - std::exp(-1.0f / (p(P_GLIDE) * 44100.0f)) : 1.0f;
        const float decK = std::exp(-1.0f / (dec * 44100.0f)), relK = std::exp(-1.0f / (0.06f * 44100.0f));
        for (auto& v : voices)
        {
            if (!v.active) continue;
            const float pan = v.pan * width * 0.6f;
            const float gl = std::sqrt(0.5f * (1.0f - pan)), gr = std::sqrt(0.5f * (1.0f + pan));
            float fr = mtof(v.pitch);
            for (int i = 0; i < n; ++i)
            {
                if ((i & 15) == 0)
                {
                    v.pitch += (v.target - v.pitch) * (glideK >= 1.0f ? 1.0f : 1.0f - std::pow(1.0f - glideK, 16.0f));
                    fr = mtof(v.pitch);
                }
                v.t += 1.0f / 44100.0f;
                // envelope: 4 ms attack, decay towards a sustain while held, release when let go
                if (v.held) v.env = v.t < 0.004f ? v.t / 0.004f : v.env * decK + (1.0f - decK) * 0.35f;
                else v.env *= relK;
                v.fenv *= decK;
                float s;
                if (wave == 3)
                {
                    const float y = v.ks.tapInt(v.ksLen);
                    v.ksLp = 0.5f * (y + v.ksLp);
                    v.ks.push(v.ksLp * 0.996f);
                    s = y * (v.held ? 1.0f : v.env * 4.0f);
                }
                else
                {
                    v.ph += fr / 44100.0f;
                    if (v.ph >= 1.0f) v.ph -= 1.0f;
                    if (wave == 0) s = 2.0f * v.ph - 1.0f - polyBlep(v.ph, fr / 44100.0f);
                    else if (wave == 1) s = (v.ph < 0.5f ? 1.0f : -1.0f) + polyBlep(v.ph, fr / 44100.0f) - polyBlep(std::fmod(v.ph + 0.5f, 1.0f), fr / 44100.0f);
                    else
                    {
                        v.ph2 += fr * 2.0f / 44100.0f;
                        if (v.ph2 >= 1.0f) v.ph2 -= 1.0f;
                        s = sin01(v.ph + 0.25f * (1.0f + 3.0f * v.fenv) * sin01(v.ph2));
                    }
                    s *= v.env;
                }
                const float fc = clampf(cut * std::pow(2.0f, envAmt * 4.0f * v.fenv), 40.0f, 16000.0f);
                if ((i & 15) == 0) v.f.set(fc, 0.6f + res * 9.0f);
                s = v.f.lp(s) * v.vel * sv * 0.5f;
                L[i] += s * gl;
                R[i] += s * gr;
            }
            if (!v.held && v.env < 1e-4f && (wave != 3 || v.t > 4.0f)) v.active = false;
            if (wave == 3 && !v.held && v.t > 0.4f) { v.env *= 0.0f; v.active = v.t < 2.5f; }
        }
        for (int i = 0; i < n; ++i) { L[i] = softclip(L[i]) * 1.2f; R[i] = softclip(R[i]) * 1.2f; }
    }

    static float polyBlep(float t, float dt)
    {
        if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
        if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
        return 0.0f;
    }

    void put(int x, int y, const char* s)
    {
        for (int i = 0; s[i]; ++i) if (inb(x + i, y)) grid[y * GW + x + i] = s[i];
    }

    // the first patch: a clocked drum pattern and a little melody on the built-in synth
    void loadDefault()
    {
        std::memset(grid, '.', sizeof(grid));
        put(1, 0, "#.seaflake.grid.#");
        put(1, 2, "D4..........D8");
        put(1, 3, ".-0..........-2");
        put(1, 5, "D2.....U58");
        put(1, 6, ".-4.....-a");
        put(1, 8, "8C4.....4C8");
        put(1, 9, ".3T.CDEG...0TCEGAc");
        put(1, 10, ".D2.D.......E");
        put(1, 11, "..:73E4");
        put(1, 13, "R4.......D3");
        put(1, 14, ".Wc........:73Ea2");
        f = 0;
        loadbang = true;
        ++gridVersion;
    }
};

Module* makeSeaflake() { return new Seaflake(); }
} // namespace tf
