// faltung kt1 kit for Tafel (slot 13 M_KIT, code kt1): the user's microhouse drum machine, ported from ~/faltung.
// The eight engines are faltung's own Voice.h (vendored unchanged in jni/mods/faltung/, with its per-engine
// loudness norm table), the sequencer is faltung's Sequencer.h (16 steps x 8 lanes, per-step velocity /
// probability / micro-timing / ratchets, per-lane length (polymeter) / probability / shift / mute, swing,
// micro range, 8 patterns a1..a8), clocked by the Tafel engine clock so it locks to everything else.
// Voices bd1 sd2 rm3 hh4 oh5 cp6 pc7 cl8; two voices per lane alternate (faltung's pairs); hh4 chokes oh5.
// MIDI map like the original: 36..43 play bd1..cl8. Extra on the tablet: a dub delay + room send per voice.
// kt1 · cassetter: any lane can also play one of Cassetter's 16 tapes (v<n>_tape 1..16 = tape 0..f; v<n>_drum off =
// the lane plays only its tape). Each hit sends Cassetter note 36 + tape at its sample offset in the block, held for
// `tapegate` steps (loop tapes loop while held).
#include "Module.h"
#include "Dsp.h"
#include "Engine.h"
#include "faltung/Voice.h"
#include "faltung/Sequencer.h"
#include <cstdio>
#include <cstring>
#include <string>

namespace tf
{
namespace
{
constexpr int kV = 8;
const fal::VType kTypes[kV] = { fal::VType::Kick, fal::VType::Snare, fal::VType::Rim, fal::VType::Hat,
                                fal::VType::Hat, fal::VType::Clap, fal::VType::Perc, fal::VType::Click };
const char* kIds[kV] = { "bd1", "sd2", "rm3", "hh4", "oh5", "cp6", "pc7", "cl8" };

// per voice: model, 8 slots, level, pan, vel, len, prob, shift, mute, dub, room = 19
constexpr int kPerV = 19;
enum VP { VP_MODEL = 0, VP_S0 = 1, VP_LEVEL = 9, VP_PAN, VP_VEL, VP_LEN, VP_PROB, VP_SHIFT, VP_MUTE, VP_DUB, VP_ROOM };
enum G { G_RUN = 0, G_SWING, G_MICRO, G_PATTERN, G_MASTER, G_DUBTIME, G_DUBFB, G_DUBTONE, G_ROOMSIZE, G_FXRET, G_V0 };
// per lane, after the voices: which cassetter tape it plays + whether it still plays its drum; then the tape gate
enum TP { TP_TAPE = 0, TP_DRUM, kPerT };
constexpr int G_T0 = G_V0 + kV * kPerV;           // 162
constexpr int G_TAPEGATE = G_T0 + kV * kPerT;     // 178
constexpr int kNumParams = G_TAPEGATE + 1;        // 179
constexpr int kTapeTag = 0x6b00;                  // note tags of the lanes' tape notes (0x6b00 + lane)

ParamSpec gSpecs[kNumParams];
char gName[kNumParams][24], gLabel[kNumParams][32];
bool gInit = false;

// the voices' default sounds (faltung defaultVoice per engine type; oh5 = the open hat of the kit)
struct VDef { int model; float s[8]; float level, pan, vel; };
const VDef kDefs[kV] = {
    { 0, { 0.40f, 0.42f, 0.35f, 0.25f, 0.45f, 0.42f, 0.30f, 0.15f }, 0.86f, 0.0f, 0.6f },
    { 0, { 0.45f, 0.40f, 0.45f, 0.55f, 0.55f, 0.20f, 0.55f, 0.10f }, 0.80f, 0.0f, 0.6f },
    { 2, { 0.46f, 0.22f, 0.68f, 0.41f, 0.12f, 0.30f, 0.55f, 0.00f }, 0.80f, -0.12f, 0.6f },
    { 0, { 0.50f, 0.18f, 0.30f, 0.60f, 0.40f, 0.10f, 0.55f, 0.00f }, 0.74f, 0.15f, 0.6f },
    { 1, { 0.40f, 0.55f, 0.50f, 0.55f, 0.45f, 0.30f, 0.45f, 0.10f }, 0.80f, 0.0f, 0.6f },
    { 0, { 0.40f, 0.30f, 0.50f, 0.50f, 0.30f, 0.45f, 0.30f, 0.00f }, 0.80f, 0.05f, 0.6f },
    { 0, { 0.35f, 0.30f, 0.55f, 0.60f, 0.10f, 0.20f, 0.45f, 0.00f }, 0.80f, -0.3f, 0.6f },
    { 0, { 0.70f, 0.30f, 0.60f, 0.40f, 0.20f, 0.00f, 0.30f, 0.00f }, 0.70f, 0.35f, 0.6f },
};

void initSpecs()
{
    if (gInit) return;
    auto set = [](int i, const char* n, const char* l, float mn, float mx, float d, int c, const char* u) {
        std::snprintf(gName[i], 24, "%s", n);
        std::snprintf(gLabel[i], 32, "%s", l);
        gSpecs[i] = { gName[i], mn, mx, d, c, u, gLabel[i] };
    };
    set(G_RUN, "run", "run", 0, 1, 0, BOOL, "");
    set(G_SWING, "swing", "swing", 0.5f, 0.75f, 0.56f, LIN, "");
    set(G_MICRO, "micro", "micro range", 0, 40, 12, LIN, "ms");
    set(G_PATTERN, "pattern", "pattern", 0, 7, 0, INT, "");
    set(G_MASTER, "master", "master", -24, 6, -4, LIN, "dB");
    set(G_DUBTIME, "dubtime", "dub time", 0, 5, 3, INT, "");
    set(G_DUBFB, "dubfb", "dub feedback", 0, 0.95f, 0.55f, LIN, "");
    set(G_DUBTONE, "dubtone", "dub tone", 0, 1, 0.45f, LIN, "");
    set(G_ROOMSIZE, "roomsize", "room size", 0, 1, 0.45f, LIN, "");
    set(G_FXRET, "fxret", "fx return", 0, 1, 0.7f, LIN, "");
    for (int v = 0; v < kV; ++v)
    {
        const auto& vi = fal::vtypeInfo(kTypes[v]);
        const int b = G_V0 + v * kPerV;
        char n[24], l[32];
        std::snprintf(n, 24, "v%d_model", v + 1); std::snprintf(l, 32, "%s model", kIds[v]);
        set(b + VP_MODEL, n, l, 0, 3, (float)kDefs[v].model, INT, "");
        for (int s = 0; s < 8; ++s)
        {
            std::snprintf(n, 24, "v%d_%s", v + 1, vi.slot[s]); std::snprintf(l, 32, "%s", vi.slot[s]);
            set(b + VP_S0 + s, n, l, 0, 1, kDefs[v].s[s], LIN, "");
        }
        std::snprintf(n, 24, "v%d_level", v + 1); set(b + VP_LEVEL, n, "level", 0, 1, kDefs[v].level, LIN, "");
        std::snprintf(n, 24, "v%d_pan", v + 1); set(b + VP_PAN, n, "pan", -1, 1, kDefs[v].pan, LIN, "");
        std::snprintf(n, 24, "v%d_vel", v + 1); set(b + VP_VEL, n, "velocity", 0, 1, kDefs[v].vel, LIN, "%");
        std::snprintf(n, 24, "v%d_len", v + 1); set(b + VP_LEN, n, "length", 1, 16, 16, INT, "");
        std::snprintf(n, 24, "v%d_prob", v + 1); set(b + VP_PROB, n, "probability", 0, 1, 1, LIN, "%");
        std::snprintf(n, 24, "v%d_shift", v + 1); set(b + VP_SHIFT, n, "shift", -30, 30, 0, LIN, "ms");
        std::snprintf(n, 24, "v%d_mute", v + 1); set(b + VP_MUTE, n, "mute", 0, 1, 0, BOOL, "");
        std::snprintf(n, 24, "v%d_dub", v + 1); set(b + VP_DUB, n, "dub send", 0, 1, (v == 2 || v == 5) ? 0.15f : 0.0f, LIN, "");
        std::snprintf(n, 24, "v%d_room", v + 1); set(b + VP_ROOM, n, "room send", 0, 1, v == 0 ? 0.0f : 0.12f, LIN, "");
    }
    for (int v = 0; v < kV; ++v)
    {
        char n[24], l[32];
        std::snprintf(n, 24, "v%d_tape", v + 1); std::snprintf(l, 32, "%s → tape", kIds[v]);
        set(G_T0 + v * kPerT + TP_TAPE, n, l, 0, 16, 0, INT, "");
        std::snprintf(n, 24, "v%d_drum", v + 1); std::snprintf(l, 32, "%s drum", kIds[v]);
        set(G_T0 + v * kPerT + TP_DRUM, n, l, 0, 1, 1, BOOL, "");
    }
    set(G_TAPEGATE, "tapegate", "tape gate", 1, 16, 1, INT, "steps");
    gInit = true;
}

// faltung's factory kits (Products.cpp): models, swing, pattern text (x on, X accent, o soft, r ratchet, ? 50%)
struct Factory { const char* name; int models[8]; float swing; const char* pattern; };
const Factory kFactory[] = {
    { "a3 tok", { 0, 0, 2, 0, 1, 0, 0, 0 }, 0.56f,
      "bd1 X...x...X...x...\nsd2 ....?.......o..x\nrm3 ..x..x.x..x...x.\nhh4 x.xxo.xxx.xxo.xx\noh5 ..x...x...x...x.\ncp6 ....x.........x.\npc7 .x..o..x.x...o..\ncl8 x.o.x.o.xro.x.o." },
    { "perlon shuffle", { 1, 2, 0, 0, 1, 1, 0, 2 }, 0.62f,
      "bd1 X.....x.X.......\nsd2 ................\nrm3 ...x..x....x..x.\nhh4 ..x...x...x...x.\noh5 ................\ncp6 ....x.......x...\npc7 x..o..x...o..x..\ncl8 .?.?.?.?.?.?.?.?" },
    { "bucharest", { 0, 3, 2, 1, 1, 3, 1, 0 }, 0.53f,
      "bd1 X...X...X...X...\nsd2 ................\nrm3 .x...x.x.o...x..\nhh4 xoxoxoxoxoxoxoxo\noh5 ..o...o...o...o.\ncp6 ....o.......o...\npc7 ..x.....x..x....\ncl8 r.......r......." },
    { "empty", { 0, 0, 2, 0, 1, 0, 0, 0 }, 0.54f, "" },
};
constexpr int kNumFactory = 4;

void stepFromChar(fal::Step& s, char c)
{
    s = fal::Step();
    switch (c)
    {
        case 'x': s.on = true; s.vel = 0.8f; break;
        case 'X': s.on = true; s.vel = 1.0f; break;
        case 'o': s.on = true; s.vel = 0.5f; break;
        case 'r': s.on = true; s.vel = 0.8f; s.ratchet = 2; break;
        case '?': s.on = true; s.vel = 0.8f; s.prob = 0.5f; break;
        default: break;
    }
}

// parseKit from faltung's Processor.cpp, including its built-in looseness
void parseKit(const char* text, fal::Pattern<8>& pat)
{
    pat = fal::Pattern<8>();
    const char* p = text;
    while (*p)
    {
        const char* eol = std::strchr(p, '\n');
        const int len = eol ? (int)(eol - p) : (int)std::strlen(p);
        if (len > 4)
            for (int v = 0; v < kV; ++v)
                if (std::strncmp(p, kIds[v], 3) == 0)
                    for (int s = 0; s < fal::kSteps && 4 + s < len; ++s) stepFromChar(pat.t[v][s], p[4 + s]);
        p += len + (eol ? 1 : 0);
    }
    for (int s = 0; s < fal::kSteps; ++s)
    {
        if (s & 1) { pat.t[3][s].micro = 0.25f; pat.t[6][s].micro = 0.35f; }
        pat.t[2][s].micro = (s % 4 == 3) ? -0.3f : pat.t[2][s].micro;
    }
}

const char* kBankPath = "/sdcard/Tafel/kt1-bank.txt";
}

class Kit : public Module
{
public:
    int id() const override { return M_KIT; }
    const char* name() const override { return "kt1 kit"; }
    const ParamSpec* specs(int& count) const override { initSpecs(); count = kNumParams; return gSpecs; }

    // switched on: page in the voices, the dub delays and the room here (UI thread), not in the first audio block
    void warm() override
    {
        touch(this, sizeof(*this));
        for (auto& d : dub) touch(d.buf.data(), d.buf.size() * sizeof(float));
        for (auto& d : room.d) touch(d.buf.data(), d.buf.size() * sizeof(float));
        touch(room.pre.buf.data(), room.pre.buf.size() * sizeof(float));
    }

    void prepare() override
    {
        for (int v = 0; v < kV; ++v)
            for (int k = 0; k < 2; ++k) voices[v][k].prepare(kSR, 0x1234u + v * 77 + k * 13);
        seq.prepare(kSR);
        rng.seed(0xfa17u);
        dub[0].init(44100 * 2);
        dub[1].init(44100 * 2);
        room.init();
        // the bank: saved by the screen in /sdcard/Tafel/kt1-bank.txt (faltung's text format), else the factory grooves
        bool loaded = false;
        if (FILE* f = std::fopen(kBankPath, "rb"))
        {
            std::string s;
            char buf[4096];
            size_t n;
            while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, n);
            std::fclose(f);
            if (!s.empty()) { bank.fromString(s); loaded = true; }
        }
        if (!loaded)
            for (int i = 0; i < 3; ++i) parseKit(kFactory[i].pattern, bank.p[i]);
    }

    void reset() override
    {
        for (auto& pr : voices) for (auto& v : pr) v.reset();
        dub[0].clear(); dub[1].clear();
        room.clear();
        tapesOff();
    }

    // ---- lanes -> cassetter tapes
    int laneTape(int v) const { return clampi((int)std::lround(p(G_T0 + v * kPerT + TP_TAPE)), 0, 16) - 1; } // -1 = none
    bool laneDrum(int v) const { return p(G_T0 + v * kPerT + TP_DRUM) > 0.5f; }
    void tapeOff(int v)
    {
        if (gateTape[v] < 0) return;
        EngineApi::sendNote(M_CASSETTER, EV_NOTE_OFF, kTapeTag + v, 36.0f + gateTape[v], 0, 0);
        gateTape[v] = -1;
        gateLeft[v] = 0;
    }
    void tapesOff() { for (int v = 0; v < kV; ++v) tapeOff(v); }
    void tapeHit(int v, int t, float vel, int at, double samplesPerStep)
    {
        if (gateTape[v] >= 0 && gateTape[v] != t) tapeOff(v); // the lane changed tape while one was held
        EngineApi::sendNoteAt(M_CASSETTER, EV_NOTE_ON, kTapeTag + v, 36.0f + t, clampf(vel, 0.05f, 1.0f), 0.5f, at);
        gateTape[v] = t;
        gateLeft[v] = at + (int)(clampi((int)std::lround(p(G_TAPEGATE)), 1, 16) * samplesPerStep);
        setState(30 + v, (float)t);
        tapeHits += 1.0f;
        setState(38, tapeHits);
    }

    float vp(int v, int k) const { return p(G_V0 + v * kPerV + k); }

    fal::VoiceParams readVoice(int v) const
    {
        fal::VoiceParams r;
        r.model = clampi((int)std::lround(vp(v, VP_MODEL)), 0, 3);
        for (int s = 0; s < 8; ++s) r.s[s] = vp(v, VP_S0 + s);
        r.level = vp(v, VP_LEVEL);
        r.pan = vp(v, VP_PAN);
        r.vel = vp(v, VP_VEL);
        return r;
    }

    void trigger(int v, float vel)
    {
        v = clampi(v, 0, kV - 1);
        const int cur = next[v], nxt = cur ^ 1;
        voices[v][cur].release();
        voices[v][nxt].trigger(kTypes[v], readVoice(v), clampf(vel, 0.05f, 1.0f), 0.0f);
        next[v] = nxt;
        if (v == 3) for (auto& o : voices[4]) o.release(); // closed hat chokes the open hat
        hits[v] += 1.0f;
        setState(20 + v, hits[v]);
        flash[v] = 1.0f;
    }

    fal::Pattern<8>& curPat() { return bank.p[clampi((int)p(G_PATTERN), 0, 7)]; }

    void onEvent(const Event& e) override
    {
        if (e.type == EV_NOTE_ON)
        {
            const int note = (int)std::lround(e.x);
            if (note >= 36 && note <= 43) pending(note - 36, e.y);
            return;
        }
        if (e.type == EV_ALL_OFF) { for (auto& pr : voices) for (auto& v : pr) v.release(); tapesOff(); return; }
        if (e.type != EV_CMD) return;
        auto& pat = curPat();
        const int t = clampi((int)e.x, 0, kV - 1), s = clampi((int)e.y, 0, 15);
        fal::Step& st = pat.t[t][s];
        switch (e.a)
        {
            case 1: st.on = !st.on; if (st.on && st.vel <= 0.01f) st.vel = 0.8f; break;            // toggle
            case 2: st.on = e.z > 0.5f; if (e.w > 0) st.vel = clampf(e.w, 0.05f, 1.0f); break;      // set (paint)
            case 3: st.prob = clampf(e.z, 0, 1); break;
            case 4: st.micro = clampf(e.z, -1, 1); break;
            case 5: st.ratchet = clampi((int)e.z, 1, 4); break;
            case 6: st.vel = clampf(e.z, 0.05f, 1.0f); break;
            case 7: clip = pat; hasClip = true; break;                                              // copy
            case 8: if (hasClip) pat = clip; break;                                                 // paste
            case 9: pat = fal::Pattern<8>(); break;                                                 // clear pattern
            case 10: for (auto& x : pat.t[t]) x = fal::Step(); break;                                // clear lane
            case 11: pending(t, clampf(e.z, 0.05f, 1.0f)); break;                                    // play a voice now
            case 12: dice(t); break;                                                                 // a fresh lane
            case 13:                                                                                 // rotate lane
            {
                const int len = clampi((int)std::lround(vp(t, VP_LEN)), 1, 16);
                fal::Step tmp[16];
                for (int i = 0; i < len; ++i) tmp[i] = pat.t[t][i];
                const int d = e.y > 0 ? 1 : -1;
                for (int i = 0; i < len; ++i) pat.t[t][((i + d) % len + len) % len] = tmp[i];
                break;
            }
            case 14: st.curve = clampi((int)e.z, -7, 7); break;
            default:
                if (e.a >= 20 && e.a < 20 + kNumFactory) loadFactory(e.a - 20);
                break;
        }
    }

    void pending(int v, float vel)
    {
        if (nPend < 64) { pend[nPend].v = v; pend[nPend].vel = vel; ++nPend; }
    }

    // a new lane in the kit's idiom: anchors on the beat for low voices, off-beats for hats, sparse clicks
    void dice(int t)
    {
        auto& lane = curPat().t[t];
        for (auto& x : lane) x = fal::Step();
        const float dens[kV] = { 0.3f, 0.12f, 0.3f, 0.6f, 0.25f, 0.12f, 0.3f, 0.45f };
        for (int s = 0; s < 16; ++s)
        {
            float pr = dens[t];
            if (t == 0) pr = (s % 4 == 0) ? 0.9f : 0.12f;
            if (t == 3 || t == 4) pr *= (s & 1) ? 1.4f : 0.7f;
            if (t == 5 || t == 1) pr = (s % 8 == 4) ? 0.85f : 0.06f;
            if (rng.uni() < pr)
            {
                lane[s].on = true;
                const float r = rng.uni();
                lane[s].vel = r < 0.2f ? 1.0f : (r < 0.55f ? 0.8f : 0.5f);
                if (rng.uni() < 0.12f) lane[s].prob = 0.5f;
                if (t >= 6 && rng.uni() < 0.1f) lane[s].ratchet = 2;
                lane[s].micro = (t == 3 || t == 6) && (s & 1) ? 0.3f : 0.0f;
            }
        }
    }

    void loadFactory(int k)
    {
        const Factory& f = kFactory[clampi(k, 0, kNumFactory - 1)];
        parseKit(f.pattern, curPat());
        for (int v = 0; v < kV; ++v)
        {
            prm[G_V0 + v * kPerV + VP_MODEL].store((float)f.models[v]);
            for (int s = 0; s < 8; ++s) prm[G_V0 + v * kPerV + VP_S0 + s].store(kDefs[v].s[s]);
        }
        prm[G_SWING].store(f.swing);
    }

    void process(const float*, const float*, float* L, float* R, int n) override
    {
        std::memset(L, 0, sizeof(float) * n);
        std::memset(R, 0, sizeof(float) * n);
        float dL[kMaxBlock], dR[kMaxBlock], rL[kMaxBlock], rR[kMaxBlock], vL[kMaxBlock], vR[kMaxBlock];
        std::memset(dL, 0, sizeof(float) * n); std::memset(dR, 0, sizeof(float) * n);
        std::memset(rL, 0, sizeof(float) * n); std::memset(rR, 0, sizeof(float) * n);

        struct Ev { int s, v; float vel; };
        Ev evs[256];
        int ne = 0;
        for (int i = 0; i < nPend && ne < 256; ++i) evs[ne++] = { 0, pend[i].v, pend[i].vel };
        nPend = 0;

        std::array<fal::TrackCtl, 8> ctl;
        for (int v = 0; v < kV; ++v)
            ctl[v] = { (int)std::lround(vp(v, VP_LEN)), vp(v, VP_PROB), vp(v, VP_SHIFT), vp(v, VP_MUTE) > 0.5f };
        const Clock& ck = EngineApi::clock();
        const bool run = p(G_RUN) > 0.5f && ck.running;
        const fal::Pattern<8>& pat = curPat();
        seq.run(pat, ctl, n, run, true, ck.beat, ck.bpm, false, p(G_SWING), p(G_MICRO), rng,
                [&](const fal::SeqEvent& e) { if (ne < 256) evs[ne++] = { e.sample, e.track, e.vel }; });
        std::sort(evs, evs + ne, [](const Ev& a, const Ev& b) { return a.s < b.s; });
        setState(8, run ? 1.0f : 0.0f);
        // under CPU pressure, quiet tails end early (from -60 dB at 0.75 to -40 dB at 0.5)
        if (qual < 0.75f)
        {
            const float thr = dbToGain(lerp(-40.0f, -60.0f, clampf((qual - 0.5f) * 4.0f, 0, 1)));
            for (auto& pr : voices) for (auto& vc : pr) if (vc.isActive() && vc.envelope() < thr) vc.release();
        }
        for (int v = 0; v < kV; ++v)
        {
            setState(v, run ? (float)seq.currentStep(ctl[v].length) : -1.0f);
            for (auto& vc : voices[v]) vc.setLive(vp(v, VP_LEVEL), vp(v, VP_PAN));
        }

        auto renderTo = [&](int a, int b) {
            if (b <= a) return;
            for (int v = 0; v < kV; ++v)
            {
                const bool any = voices[v][0].isActive() || voices[v][1].isActive();
                if (!any) continue;
                std::memset(vL + a, 0, sizeof(float) * (b - a));
                std::memset(vR + a, 0, sizeof(float) * (b - a));
                for (auto& vc : voices[v]) vc.render(vL + a, vR + a, b - a);
                const float ds = vp(v, VP_DUB), rs = vp(v, VP_ROOM);
                for (int i = a; i < b; ++i)
                {
                    L[i] += vL[i]; R[i] += vR[i];
                    dL[i] += vL[i] * ds; dR[i] += vR[i] * ds;
                    rL[i] += vL[i] * rs; rR[i] += vR[i] * rs;
                }
            }
        };
        int pos = 0;
        const double samplesPerStep = 0.25 * 60.0 / std::max(20.0, ck.bpm) * kSR;
        for (int i = 0; i < ne; ++i)
        {
            renderTo(pos, evs[i].s);
            pos = std::max(pos, evs[i].s);
            const int v = clampi(evs[i].v, 0, kV - 1);
            const int tp = laneTape(v);
            if (laneDrum(v) || tp < 0) trigger(v, evs[i].vel);
            else { flash[v] = 1.0f; hits[v] += 1.0f; setState(20 + v, hits[v]); } // a tape-only lane still lights its pad
            if (tp >= 0) tapeHit(v, tp, evs[i].vel, evs[i].s, samplesPerStep);
        }
        renderTo(pos, n);
        // tape gates: release the held tape notes (loop tapes stop) when their steps are over
        for (int v = 0; v < kV; ++v)
            if (gateTape[v] >= 0)
            {
                gateLeft[v] -= n;
                if (gateLeft[v] <= 0 || laneTape(v) != gateTape[v]) tapeOff(v);
            }

        // dub (dl4-style: tempo-synced, filtered, saturating feedback, ping-pong) + room
        static const float kDiv[6] = { 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f }; // beats: 16th, 8th, dotted 8th, quarter, dotted quarter, half
        const float beats = kDiv[clampi((int)p(G_DUBTIME), 0, 5)];
        const float dTarget = clampf(beats * 60.0f / (float)ck.bpm * 44100.0f, 64.0f, 44100.0f * 1.9f);
        // under CPU pressure the fx thin out first: the room goes below 0.8, the dub below 0.6 (both fade)
        qual += (clampf(EngineApi::quality(), 0.3f, 1.0f) - qual) * 0.05f;
        roomAmt += ((qual < 0.8f ? 0.0f : 1.0f) - roomAmt) * 0.05f;
        dubAmt += ((qual < 0.6f ? 0.0f : 1.0f) - dubAmt) * 0.05f;
        const float fb = p(G_DUBFB), tone = p(G_DUBTONE), ret = p(G_FXRET);
        const float lpA = 1.0f - std::exp(-kTwoPi * (900.0f + 7000.0f * tone) / 44100.0f);
        const float hpA = 1.0f - std::exp(-kTwoPi * 120.0f / 44100.0f);
        room.size = p(G_ROOMSIZE);
        room.damp = 0.5f;
        bool fxIdle = true;
        for (int i = 0; i < n; ++i) if (dL[i] != 0 || rL[i] != 0 || dR[i] != 0 || rR[i] != 0) { fxIdle = false; break; }
        if (!fxIdle || fxTail > 0)
        {
            fxTail = fxIdle ? fxTail - n : 44100 * 6;
            for (int i = 0; i < n; ++i)
            {
                dTime += (dTarget - dTime) * 0.0005f;
                float a = dub[0].tap(dTime), b = dub[1].tap(dTime);
                // filter + soft saturation in the loop
                dlp[0] += lpA * (a - dlp[0]); dlp[1] += lpA * (b - dlp[1]);
                dhp[0] += hpA * (dlp[0] - dhp[0]); dhp[1] += hpA * (dlp[1] - dhp[1]);
                const float fa = tanhFast((dlp[0] - dhp[0]) * fb * 1.1f), fbk = tanhFast((dlp[1] - dhp[1]) * fb * 1.1f);
                dub[0].push(dL[i] + fbk); // ping-pong: each side feeds the other
                dub[1].push(dR[i] + fa);
                float ol = 0, orr = 0;
                if (roomAmt > 0.001f) { room.process(rL[i] + (a + b) * 0.1f, rR[i] + (a + b) * 0.1f, ol, orr); ol *= roomAmt; orr *= roomAmt; }
                L[i] += (a * dubAmt + ol) * ret;
                R[i] += (b * dubAmt + orr) * ret;
            }
        }
        else dTime = dTarget;

        const float mg = dbToGain(p(G_MASTER));
        for (int i = 0; i < n; ++i) { mSm += (mg - mSm) * 0.002f; L[i] *= mSm; R[i] *= mSm; }
        for (int v = 0; v < kV; ++v)
        {
            const float env = std::max(voices[v][0].envelope(), voices[v][1].envelope());
            flash[v] = std::max(env, flash[v] * 0.85f);
            setState(10 + v, flash[v]);
        }
    }

    // UI thread: 10 = whole bank (8 patterns x 8 lanes x 16 steps x 6 floats), 11 = current pattern only
    int readArray(int which, float* out, int max) override
    {
        auto put = [&](const fal::Pattern<8>& pt, float* o) {
            int k = 0;
            for (int t = 0; t < kV; ++t)
                for (int s = 0; s < 16; ++s)
                {
                    const fal::Step& st = pt.t[t][s];
                    o[k++] = st.on ? 1.0f : 0.0f; o[k++] = st.vel; o[k++] = st.prob; o[k++] = st.micro; o[k++] = (float)st.ratchet; o[k++] = (float)st.curve;
                }
            return k;
        };
        if (which == 11 && max >= 768) return put(bank.p[clampi((int)p(G_PATTERN), 0, 7)], out);
        if (which == 10 && max >= 768 * 8) { int k = 0; for (int i = 0; i < 8; ++i) k += put(bank.p[i], out + k); return k; }
        return 0;
    }

private:
    fal::Voice voices[kV][2];
    int next[kV] = {};
    fal::Sequencer<8> seq;
    fal::Rng rng;
    fal::Bank<8> bank;
    fal::Pattern<8> clip;
    bool hasClip = false;
    struct P { int v; float vel; } pend[64];
    int nPend = 0;
    float hits[kV] = {}, flash[kV] = {};
    int gateTape[kV] = { -1, -1, -1, -1, -1, -1, -1, -1 }, gateLeft[kV] = {};
    float tapeHits = 0;
    Delay dub[2];
    float dTime = 22050, dlp[2] = {}, dhp[2] = {};
    MiniVerb room;
    int fxTail = 0;
    float mSm = 0.63f, qual = 1, roomAmt = 1, dubAmt = 1;
};

Module* makeKit() { return new Kit(); }
}
