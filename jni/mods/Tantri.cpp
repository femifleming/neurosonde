// Tantri for the tablet: the user's sitar / tabla / tanpura physical models (~/tantri/Source, copied into
// jni/mods/tantri/ with touch additions) + a theka player + the 8-line FDN room, as one Tafel module.
//
// Touch (zone 0, the sitar): three strings = three octaves (top = taar, bottom = mandra). x picks the
// fret (the raga's degrees, left = Sa); a touch plucks; sliding along the string glides (meend between
// frets), pushing up inside the string pulls the string (meend bend up to s_meend cents); crossing into
// another string plucks that one (strum). Lifting damps the note.
// Tabla, tanpura and chikari are played through commands the screen sends (it knows the drawn shapes).
#include "Module.h"
#include "Dsp.h"
#include "tantri/Sitar.h"
#include "tantri/Tabla.h"
#include "tantri/Tanpura.h"
#include <vector>

namespace tf
{
namespace
{
enum P
{
    P_SA = 0, P_SCALE, P_MASTER, P_ROOM,
    S_MIZRAB, S_JAWARI, S_MEEND, S_TARAF, S_CHIKARI, S_GOURD, S_GAMAK, S_DECAY, S_PLUCK, S_RELEASE, S_ROOM, S_LEVEL, S_VOICES, S_QUALITY,
    T_DAYAN, T_BAYAN, T_SYAHI, T_GLIDE, T_PRESS, T_RING, T_SNAP, T_ROOM, T_LEVEL,
    K_ON, K_TAAL, K_FILL, K_DIV, K_HUMAN, K_VEL,
    N_ON, N_CYCLE, N_JAWARI, N_FIRST, N_HUMAN, N_OCTAVE, N_WIDTH, N_ROOM, N_LEVEL, N_MODE, N_VOICING, N_NOTE, N_BOW, N_BOWPW,
    S_LOWOCT, N_QUALITY,
    P_LOWPOWER,   // appended last: preset indices stay put
    P_COUNT
};

const ParamSpec kSpecs[P_COUNT] = {
    { "sa", 55, 440, 138.59f, EXP, "hz", "sa" },
    { "scale", 0, 144, 0, INT, "", "raga / scale" },
    { "master", 0, 1.5f, 0.8f, LIN, "", "master" },
    { "room", 0, 1, 0.45f, LIN, "%", "room size" },
    { "s_mizrab", 0, 1, 0.62f, LIN, "%", "mizrab" },
    { "s_jawari", 0, 1, 0.7f, LIN, "%", "jawari" },
    { "s_meend", 0, 1200, 500, LIN, "c", "meend range" },
    { "s_taraf", 0, 1, 0.55f, LIN, "%", "taraf" },
    { "s_chikari", 0, 1, 0.4f, LIN, "%", "chikari" },
    { "s_gourd", 0, 1, 0.65f, LIN, "%", "gourd" },
    { "s_gamak", 0, 1, 0.3f, LIN, "%", "gamak" },
    { "s_decay", 1, 20, 6, EXP, "s", "decay" },
    { "s_pluck", 0.05f, 0.5f, 0.2f, LIN, "", "pluck position" },
    { "s_release", 0.1f, 20, 1.5f, EXP, "s", "damp" },
    { "s_room", 0, 1, 0.25f, LIN, "%", "sitar room" },
    { "s_level", 0, 1.5f, 0.8f, LIN, "", "sitar level" },
    { "s_voices", 2, 12, 3, INT, "", "sitar voices" }, // was 5: a sitar mostly plays one line; presets can ask for more
    { "s_quality", 0.2f, 1, 0.5f, LIN, "%", "jawari detail" },
    { "t_dayan", 0, 4, 0, INT, "", "dayan tuned to" },
    { "t_bayan", 60, 160, 98, LIN, "hz", "bayan pitch" },
    { "t_syahi", 0, 1, 1, LIN, "%", "syahi" },
    { "t_glide", 0, 1, 0.55f, LIN, "%", "ghe glide" },
    { "t_press", 0, 1, 0.15f, LIN, "%", "bayan pressure" },
    { "t_ring", 0.3f, 2.5f, 1, EXP, "x", "ring" },
    { "t_snap", 0, 1, 0.35f, LIN, "%", "snap" },
    { "t_room", 0, 1, 0.2f, LIN, "%", "tabla room" },
    { "t_level", 0, 1.5f, 0.75f, LIN, "", "tabla level" },
    { "k_on", 0, 1, 0, BOOL, "", "theka" },
    { "k_taal", 0, 4, 0, INT, "", "taal" },
    { "k_fill", 0, 1, 0.3f, LIN, "%", "fills" },
    { "k_div", 0, 2, 1, INT, "", "matra" },
    { "k_human", 0, 1, 0.3f, LIN, "%", "human" },
    { "k_vel", 0.1f, 1, 0.75f, LIN, "%", "theka level" },
    { "n_on", 0, 1, 0, BOOL, "", "tanpura" },
    { "n_cycle", 20, 120, 56, LIN, "bpm", "cycle" },
    { "n_jawari", 0, 1, 0.8f, LIN, "%", "tanpura jawari" },
    { "n_first", 0, 4, 0, INT, "", "first string" },
    { "n_human", 0, 1, 0.5f, LIN, "%", "tanpura human" },
    { "n_octave", -1, 1, 0, INT, "", "register" },
    { "n_width", 0, 1, 0.6f, LIN, "%", "width" },
    { "n_room", 0, 1, 0.3f, LIN, "%", "tanpura room" },
    { "n_level", 0, 1.5f, 0.5f, LIN, "", "tanpura level" },
    { "n_mode", 0, 1, 0, INT, "", "mode" },
    { "n_voicing", 0, 1, 1, INT, "", "drone voicing" },
    { "n_note", 0, 3, 1, INT, "", "drone note" },
    { "n_bow", 0.125f, 8, 1, EXP, "x", "bow rate" },
    { "n_bowpw", 0.1f, 4, 0.7f, EXP, "ms", "bow width" },
    { "s_lowoct", -2, 0, -1, INT, "", "lowest string" },
    { "n_quality", 0.2f, 1, 0.5f, LIN, "%", "tanpura detail" },
    // low power (default): the same instruments for ~40% of the CPU, so another app (neurosonde) gets the rest.
    // Strings render in runs of 16 samples, 7 of the 13 taraf strings ring (sa, pa, upper sa, ma, ga ...), the
    // chikari sleeps until struck, the voices' second polarisation, the gourd and the room run at half rate, the
    // tabla drums sleep when they die away. Off = the full models, bit for bit as before.
    { "lowpower", 0, 1, 1, BOOL, "", "low power" },
};

// thekas (matras -> bols); fills replace the last four matras with half-matra strokes
struct Taal { const char* name; int n; int bols[16]; };
using namespace tantri;
const Taal kTaal[5] = {
    { "teentaal", 16, { Dha, Dhin, Dhin, Dha, Dha, Dhin, Dhin, Dha, Dha, Tin, Tin, Na, Na, Dhin, Dhin, Dha } },
    { "jhaptaal", 10, { Dhin, Na, Dhin, Dhin, Na, Tin, Na, Dhin, Dhin, Na } },
    { "rupak", 7, { Tin, Tin, Na, Dhin, Na, Dhin, Na } },
    { "keherwa", 8, { Dha, Ge, Na, Tin, Na, Ke, Dhin, Na } },
    { "dadra", 6, { Dha, Dhin, Na, Dha, Tin, Na } },
};
const int kFill[8] = { Tit, Kat, Ge, Dha, Tit, Kat, Ge, Dha };

enum Cmd { C_BOL = 1, C_PRESS = 2, C_TANPURA = 3, C_CHIKARI = 4, C_THEKA_RESET = 5, C_ALLOFF = 6, C_PREVIEW = 7 };

struct Finger { bool down = false; int lane = 0, tag = 0; float startCents = 0, startY = 0, laneTop = 0; };
}

class TantriModule : public Module
{
public:
    int id() const override { return M_TANTRI; }
    const char* name() const override { return "tantri"; }
    const ParamSpec* specs(int& n) const override { n = P_COUNT; return kSpecs; }

    void prepare() override
    {
        // every scale of the library, built once here (makeScale allocates; the audio thread only indexes)
        const int ns = numScales();
        scales.reserve(ns);
        for (int i = 0; i < ns; ++i) scales.push_back(makeScale(i, scaleLibrary()[(size_t)i].bits));
        sitar.prepare(44100.0);
        tabla.prepare(44100.0);
        tanpura.prepare(44100.0);
        reverb.prepare(44100.0);
        reverbLite.prepare(44100.0, true);
        limiter.prepare(44100.0, 1.5, 150.0, -1.0f);
        readParams(true);
    }

    void reset() override
    {
        sitar.allOff();
        for (auto& f : fingers) f.down = false;
    }

    // ------------------------------------------------------------------------------------------
    void readParams(bool force)
    {
        const int si = clampi((int)p(P_SCALE), 0, (int)scales.size() - 1);
        const double sa = p(P_SA);
        if (si != scaleIdx || force) { scaleIdx = si; ++scaleVersion; }
        const ActiveScale& sc = scales[(size_t)scaleIdx];
        sitar.setScale(sc, sa, scaleVersion);
        SitarParams sp;
        sp.mizrab = p(S_MIZRAB); sp.jawari = p(S_JAWARI); sp.meendCents = p(S_MEEND); sp.taraf = p(S_TARAF);
        sp.chikari = p(S_CHIKARI); sp.gourd = p(S_GOURD); sp.gamak = p(S_GAMAK); sp.decay = p(S_DECAY);
        sp.pluckPos = p(S_PLUCK); sp.release = p(S_RELEASE); sp.level = p(S_LEVEL);
        sitar.setParams(sp);
        // overload guard (EngineApi::quality 1 .. 0.5): fewer sitar voices for new notes, fewer taraf strings
        {
            const float q = clampf(EngineApi::quality(), 0.25f, 1.0f);
            sitar.maxVoices = clampi((int)std::lround(p(S_VOICES) * q), 2, Sitar::kVoices);
            sitar.tarafActive = q >= 0.999f ? Sitar::kTaraf : clampi((int)std::lround(Sitar::kTaraf * (q - 0.25f) / 0.75f), 4, Sitar::kTaraf);
            // jawari contact detail for every string (sitar + tanpura): all of it at 1, 12 points at 0.5
            jawariLimit() = q >= 0.999f ? 1000 : std::max(6, (int)std::lround(48.0f * (q - 0.25f)));
        }
        sitar.contactScale = p(S_QUALITY);
        TablaParams tp;
        const int dc = (int)p(T_DAYAN);
        double dcents = 0;
        if (dc == 1) dcents = nearestCents(sc, 702, 25, 701.955);
        else if (dc == 2) dcents = nearestCents(sc, 498, 40, 498.045);
        else if (dc == 3) dcents = nearestCents(sc, 1088, 40, 1088.269);
        else if (dc == 4) dcents = 1200;
        tp.dayanRatio = float(2.0 * std::pow(2.0, dcents / 1200.0));
        tp.bayanHz = p(T_BAYAN); tp.syahi = p(T_SYAHI); tp.glide = p(T_GLIDE); tp.press = p(T_PRESS);
        tp.ring = p(T_RING); tp.snap = p(T_SNAP); tp.level = p(T_LEVEL);
        tabla.setParams(tp, sa);
        TanpuraParams np;
        np.on = p(N_ON) > 0.5f; np.cycleBpm = p(N_CYCLE); np.jawari = p(N_JAWARI); np.first = (int)p(N_FIRST);
        np.human = p(N_HUMAN); np.octave = (int)p(N_OCTAVE); np.width = p(N_WIDTH); np.level = p(N_LEVEL);
        np.mode = (int)p(N_MODE); np.voicing = (int)p(N_VOICING); np.note = (int)p(N_NOTE);
        np.bowRate = p(N_BOW); np.bowWidthMs = p(N_BOWPW); np.chordMask = 0xF;
        tanpura.contactScale = p(N_QUALITY);
        tanpura.setParams(np, sc, scaleVersion, sa);
        const float room = p(P_ROOM);
        if (room != lastRoom) { reverb.setSize(room); reverbLite.setSize(room); lastRoom = room; }
        lite = p(P_LOWPOWER) > 0.5f;
        sitar.setLite(lite);
    }

    // sitar degree position -> cents above Sa (continuous: x in columns, may be fractional)
    double degCents(int oct, double col) const
    {
        const ActiveScale& sc = scales[(size_t)scaleIdx];
        const int n = sc.n;
        auto at = [&](int d) {
            int o = (int)std::floor((double)d / n);
            int k = d - o * n;
            return (oct + o) * 1200.0 + sc.cents[k];
        };
        const int d0 = (int)std::floor(col);
        const double t = col - d0;
        return at(d0) * (1 - t) + at(d0 + 1) * t;
    }

    static constexpr int kSaKey = 60;
    static constexpr int kLanes = 3;

    void pluckLane(Finger& f, int pid, float x, float y, float vel)
    {
        const ActiveScale& sc = scales[(size_t)scaleIdx];
        const int n = sc.n;
        const int lane = clampi(kLanes - 1 - (int)(y * kLanes), 0, kLanes - 1);
        const int oct = (int)p(S_LOWOCT) + lane;
        const int col = clampi((int)(x * (n + 1)), 0, n);
        f.down = true;
        f.lane = lane;
        f.tag = 2000 + pid * 16 + (tagCounter++ & 15);
        f.startCents = (float)degCents(oct, col);
        f.startY = y;
        f.laneTop = (float)(kLanes - 1 - lane) / kLanes;
        sitar.noteOnTag(f.tag, kSaKey + oct * n + col, vel, kSaKey, mapSteps);
    }

    void onEvent(const Event& e) override
    {
        switch (e.type)
        {
            case EV_TOUCH:
            {
                if (e.a != 0) break;
                sitarTail = 44100 * 4; // other zones go through commands
                const int pid = clampi(e.c, 0, 9);
                Finger& f = fingers[pid];
                const float x = clampf(e.x, 0, 1), y = clampf(e.y, 0, 1);
                if (e.b == 0) pluckLane(f, pid, x, y, clampf(0.35f + e.z * 0.7f, 0.2f, 1.0f));
                else if (e.b == 1 && f.down)
                {
                    const int lane = clampi(kLanes - 1 - (int)(y * kLanes), 0, kLanes - 1);
                    if (lane != f.lane)
                    {
                        // strum: crossing into another string plucks it
                        sitar.noteOff(f.tag);
                        pluckLane(f, pid, x, y, 0.75f);
                        break;
                    }
                    const ActiveScale& sc = scales[(size_t)scaleIdx];
                    const int oct = (int)p(S_LOWOCT) + lane;
                    const double col = clampf(x * (sc.n + 1) - 0.5f, 0.0f, (float)sc.n);
                    const double glide = degCents(oct, col) - f.startCents;
                    // push toward the top edge of the string band = pull the string (meend up)
                    const float laneH = 1.0f / kLanes;
                    const float push = clampf((f.startY - y) / (laneH * 0.8f), 0.0f, 1.0f);
                    sitar.setVoiceCents(f.tag, (float)(glide + push * p(S_MEEND)));
                }
                else if (e.b >= 2 && f.down)
                {
                    f.down = false;
                    sitar.noteOff(f.tag);
                }
                break;
            }
            case EV_NOTE_ON:
            {
                sitarTail = 44100 * 4;
                const int note = (int)std::lround(e.x);
                sitar.noteOnTag(e.a, note, clampf(e.y, 0.05f, 1.0f), kSaKey, mapQuantize);
                sitar.setVoiceCents(e.a, (e.x - note) * 100.0f);
                break;
            }
            case EV_NOTE_MOVE:
            {
                // fractional pitch = bend in cents from where the note started (keys / sequencer glide)
                sitar.setVoiceCents(e.a, (e.x - std::round(e.x)) * 100.0f);
                break;
            }
            case EV_NOTE_OFF: sitar.noteOff(e.a); break;
            case EV_ALL_OFF: sitar.allOff(); for (auto& f : fingers) f.down = false; break;
            case EV_CMD:
                switch (e.a)
                {
                    case C_BOL: tabla.play(clampi((int)e.x, 0, kNumBols - 1), clampf(e.y, 0.05f, 1)); tablaAwake = 44100 * 6; break;
                    case C_PRESS: tabla.setPressure(clampf(e.x, 0, 1.2f)); break;
                    case C_TANPURA: tanpura.pluck(clampi((int)e.x, 0, 3), clampf(e.y, 0.1f, 1)); break;
                    case C_CHIKARI: sitar.chikariStrike(clampf(e.x, 0.1f, 1)); sitarTail = 44100 * 4; break;
                    case C_THEKA_RESET: lastStep = -1; cycle = 0; break;
                    case C_ALLOFF: sitar.allOff(); break;
                    case C_PREVIEW:
                    {
                        const int n = scales[(size_t)scaleIdx].n;
                        sitar.noteOnTag(900, kSaKey + clampi((int)e.x, 0, n), 0.7f, kSaKey, mapSteps);
                        previewOff = 44100 / 2;
                        sitarTail = 44100 * 4;
                        break;
                    }
                    default: break;
                }
                break;
            default: break;
        }
    }

    // theka: called per sample with the current beat position
    void theka(double beat)
    {
        const int ti = clampi((int)p(K_TAAL), 0, 4);
        const Taal& t = kTaal[ti];
        static const double divs[3] = { 0.5, 1.0, 2.0 };
        const double matraBeats = divs[clampi((int)p(K_DIV), 0, 2)];
        const long step = (long)std::floor(beat / (matraBeats * 0.5)); // half-matras
        if (step == lastStep) return;
        if (lastStep >= 0 && step < lastStep) lastStep = step - 1; // clock reset
        lastStep = step;
        const int matra = (int)((step / 2) % t.n);
        const int half = (int)(step & 1);
        if (matra == 0 && half == 0)
        {
            ++cycle;
            inFill = false;
        }
        if (matra == t.n - 4 && half == 0 && !inFill) inFill = rng.uni() < p(K_FILL) && (cycle % 2 == 1);
        const float hum = p(K_HUMAN);
        float vel = p(K_VEL) * (1.0f - 0.25f * hum * rng.uni());
        int bol = -1;
        if (inFill && matra >= t.n - 4) bol = kFill[(matra - (t.n - 4)) * 2 + half];
        else if (half == 0) bol = t.bols[matra];
        else if (hum > 0.5f && rng.uni() < (hum - 0.5f) * 0.4f) { bol = Te; vel *= 0.45f; } // ghost strokes
        if (matra == 0 && half == 0) vel = std::min(1.0f, vel * 1.2f); // sam
        if (bol >= 0) { tabla.play(bol, vel); tablaAwake = 44100 * 6; }
        setState(60, (float)matra);
        setState(61, (float)t.n);
        setState(62, inFill ? 1.0f : 0.0f);
    }

    // switched on: fault the strings, reverb and limiter in here (UI thread), not in the first audio block
    void warm() override
    {
        sitar.touchMem();
        tanpura.touchMem();
        reverb.touchMem();
        reverbLite.touchMem();
        limiter.touchMem();
        touch(&tabla, sizeof(tabla));
    }

    void process(const float*, const float*, float* outL, float* outR, int n) override
    {
        readParams(false);
        if (lite) { processLite(outL, outR, n); return; }
        Clock& ck = EngineApi::clock();
        const bool thekaOn = p(K_ON) > 0.5f && ck.running;
        const float sRoom = p(S_ROOM), tRoom = p(T_ROOM), nRoom = p(N_ROOM), master = p(P_MASTER);
        const bool tanpuraOn = p(N_ON) > 0.5f;
        float pk = 0;
        for (int i = 0; i < n; ++i)
        {
            if (thekaOn) theka(ck.beat + ck.beatsPerSample * i);
            if (previewOff > 0 && --previewOff == 0) sitar.noteOff(900);
            float sl = 0, sr = 0, tl = 0, tr = 0, nl = 0, nr = 0;
            // idle instruments sleep (CPU): the sitar while nothing rings, the tabla after its tail,
            // the tanpura while off and silent
            if (sitar.voiceCount > 0 || sitarTail > 0) { sitar.tick(sl, sr); }
            if (tablaAwake > 0) { tabla.tick(tl, tr); --tablaAwake; }
            if (tanpuraOn || tanpuraTail > 0) tanpura.tick(nl, nr);
            float rl, rr;
            reverb.process(sl * sRoom + tl * tRoom + nl * nRoom, sr * sRoom + tr * tRoom + nr * nRoom, rl, rr);
            float l = (sl + tl + nl + rl * 0.7f) * master, r = (sr + tr + nr + rr * 0.7f) * master;
            limiter.process(l, r);
            outL[i] = l;
            outR[i] = r;
            pk = std::max(pk, std::max(std::fabs(l), std::fabs(r)));
        }
        // keep sleeping parts awake a few seconds after they go quiet so tails ring out
        sitarTail = sitar.voiceCount > 0 ? 44100 * 4 : std::max(0, sitarTail - n);
        tanpuraTail = tanpuraOn ? 44100 * 8 : std::max(0, tanpuraTail - n);
        publish();
    }

    // low power: everything in runs of 16 samples (see the "lowpower" param)
    static constexpr int kRun = 16;
    void processLite(float* outL, float* outR, int n)
    {
        Clock& ck = EngineApi::clock();
        const bool thekaOn = p(K_ON) > 0.5f && ck.running;
        const float sRoom = p(S_ROOM), tRoom = p(T_ROOM), nRoom = p(N_ROOM), master = p(P_MASTER);
        const bool tanpuraOn = p(N_ON) > 0.5f;
        for (int off = 0; off < n; off += kRun)
        {
            const int m = std::min(kRun, n - off);
            if (thekaOn) for (int i = 0; i < m; ++i) theka(ck.beat + ck.beatsPerSample * (off + i));
            if (previewOff > 0) { previewOff -= m; if (previewOff <= 0) { previewOff = 0; sitar.noteOff(900); } }
            float sl[kRun] = {}, sr[kRun] = {}, tl[kRun] = {}, tr[kRun] = {}, nl[kRun] = {}, nr[kRun] = {};
            if (sitar.voiceCount > 0 || sitarTail > 0) sitar.renderLite(sl, sr, m);
            if (tablaAwake > 0) { tabla.renderLite(tl, tr, m); tablaAwake -= m; }
            if (tanpuraOn || tanpuraTail > 0) tanpura.renderLite(nl, nr, m);
            // the room only runs while something is sent to it (and its tail rings out)
            float il[kRun], ir[kRun], rl[kRun] = {}, rr[kRun] = {}, pin = 0;
            for (int i = 0; i < m; ++i)
            {
                il[i] = sl[i] * sRoom + tl[i] * tRoom + nl[i] * nRoom;
                ir[i] = sr[i] * sRoom + tr[i] * tRoom + nr[i] * nRoom;
                pin = std::max(pin, std::max(std::fabs(il[i]), std::fabs(ir[i])));
            }
            if (pin > 1e-6f) roomIdle = 0; else roomIdle += m;
            if (roomIdle < 44100 * 6) reverbLite.processHalf(il, ir, rl, rr, m);
            float* const ol = outL + off;
            float* const orr = outR + off;
            for (int i = 0; i < m; ++i)
            {
                ol[i] = (sl[i] + tl[i] + nl[i] + rl[i] * 0.7f) * master;
                orr[i] = (sr[i] + tr[i] + nr[i] + rr[i] * 0.7f) * master;
            }
            limiter.processBlock(ol, orr, m);
        }
        sitarTail = sitar.voiceCount > 0 ? 44100 * 4 : std::max(0, sitarTail - n);
        tanpuraTail = tanpuraOn ? 44100 * 8 : std::max(0, tanpuraTail - n);
        if (tablaAwake < 0) tablaAwake = 0;
        publish();
    }

    void publish()
    {
        const ActiveScale& sc = scales[(size_t)scaleIdx];
        setState(0, (float)sc.n);
        for (int d = 0; d < 20; ++d)
        {
            sitar.activity[d] *= 0.9f;
            setState(1 + d, d < sc.n ? sitar.activity[d] : 0.0f);
        }
        for (int i = 0; i < Sitar::kTaraf; ++i) setState(21 + i, std::min(1.0f, sitar.tarafLevel(i)));
        setState(40, (float)tabla.lastBol);
        tabla.bolFlash *= 0.85f; tabla.dayanFlash *= 0.85f; tabla.bayanFlash *= 0.85f;
        setState(41, tabla.bolFlash);
        setState(42, tabla.dayanFlash);
        setState(43, tabla.bayanFlash);
        for (int i = 0; i < 4; ++i)
        {
            setState(50 + i, tanpura.pluckFlash[i]);
            setState(54 + i, tanpura.stringLevel(i));
        }
        setState(58, (float)tanpura.firstStringChoice());
        setState(70, p(P_SA));
        for (int d = 0; d < 20; ++d)
        {
            setState(71 + d, d < sc.n ? (float)sc.cents[d] : 0.0f);
            setState(91 + d, d < sc.n ? (float)sc.swaraClass[d] : -1.0f);
        }
        setState(111, (float)scaleIdx);
        setState(120, (float)sitar.voiceCount);
        setState(121, p(K_ON) > 0.5f ? 1.0f : 0.0f);
    }

    // 1000+i: name of scale i; 2000+d: label of degree d of the active scale (chars as floats)
    int readArray(int which, float* out, int max) override
    {
        const char* s = nullptr;
        if (which >= 1000 && which < 1000 + (int)scales.size()) s = scaleLibrary()[(size_t)(which - 1000)].name.c_str();
        else if (which >= 2000 && which < 2000 + 128)
        {
            const ActiveScale& sc = scales[(size_t)scaleIdx];
            if (which - 2000 < sc.n) s = sc.label[which - 2000];
        }
        else if (which >= 3000 && which < 3000 + 128)
        {
            const ActiveScale& sc = scales[(size_t)scaleIdx];
            if (which - 3000 < sc.n) s = sc.ratio[which - 3000];
        }
        if (!s) return 0;
        int n = 0;
        while (s[n] && n < max) { out[n] = (float)(unsigned char)s[n]; ++n; }
        return n;
    }

private:
    std::vector<ActiveScale> scales;
    int scaleIdx = 0;
    unsigned scaleVersion = 0;
    Sitar sitar;
    Tabla tabla;
    Tanpura tanpura;
    FdnReverb reverb, reverbLite;   // full rate / half rate (low power)
    bool lite = true;
    int roomIdle = 0;
    tantri::Limiter limiter;
    float lastRoom = -1;
    Finger fingers[10];
    int tagCounter = 0, previewOff = 0;
    int sitarTail = 0, tanpuraTail = 0, tablaAwake = 0;
    long lastStep = -1;
    int cycle = 0;
    bool inFill = false;
    tantri::Rng rng;
};

Module* makeTantri() { return new TantriModule(); }
}
