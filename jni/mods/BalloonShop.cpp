// Balloon Shop (bs2): the stereo port of the user's own plug-in Pinkie Pie's Balloon Shop
// (~/PinkiePiesBalloonShop/Source). A multi-effect played as balloons: every balloon is a control, how full
// it is shows its value. Takes the Tap.
//
//   in (+ pop-pump plucks, + frozen balloons when the canister is left, + main feedback)
//     -> the shelf, in your order: spectral smear, pitch shifter, grains, reverb, stutter (gumball machine),
//        and whatever you bought at the store (11 effects)
//     -> frozen balloons (canister right), hiss and pops
//     -> weather: rain / helium / clouds+thunder, snow / heatwave, fog / wind / twister, hail, rainbow, aurora
//     -> the seven-colour burst -> chalkboard master EQ -> volume -> out
//
// Storms lend store effects with lightning; auto weather moves the sky on by itself; now and then (if you let
// it) a surprise zap knocks every balloon to new values. No characters: balloons, weather and sound only.
#include "../core/Engine.h"
#include "BalloonSky.h"
#include <string>

namespace tf
{
using namespace bal;
namespace
{
struct Row { std::string n, l; float mn, mx, df; int cv; const char* u; };

std::vector<Row>& rows()
{
    static std::vector<Row> r;
    if (!r.empty()) return r;
    r = {
        // the spectral smear (blue)
        { "sgmix", "smear mix", 0, 1, 0.35f, LIN, "%" },
        { "sgfreeze", "spectral freeze", 0, 1, 0, BOOL, "" },
        { "sgtilt", "smear tilt", -6, 6, 0, LIN, "dB/oct" },
        { "sgsmear", "smear length", 0.2f, 8, 3, EXP, "s" },
        { "sgattack", "smear attack", 5, 600, 150, EXP, "ms" },
        { "sgcut", "gate cutoff", -60, 0, -60, LIN, "dB" },
        { "sgknee", "gate knee", 0.5f, 12, 1, EXP, "" },
        { "sgblur", "blur", 0, 1, 0, LIN, "%" },
        { "sgscatter", "scatter", 0, 1, 0, LIN, "%" },
        // the pitch shifter (pink)
        { "psmix", "shift mix", 0, 1, 0.3f, LIN, "%" },
        { "psshift", "shift", -24, 24, 7, LIN, "st" },
        { "psfb", "pitch feedback", 0, 0.95f, 0.35f, LIN, "%" },
        { "scale", "scale", 0, 33, 0, INT, "" },
        // the grains (mint)
        { "grmix", "grain mix", 0, 1, 0.4f, LIN, "%" },
        { "grsize", "grain size", 10, 1000, 120, EXP, "ms" },
        { "grdensity", "density", 0.5f, 24, 2.5f, EXP, "x" },
        { "grpan", "random pan", 0, 1, 0.45f, LIN, "%" },
        { "grrev", "reverse", 0, 1, 0, LIN, "%" },
        { "grshape", "shape", 0, 6, 0, INT, "" },
        { "groct", "octave", -2, 2, 0, INT, "" },
        { "grrandoct", "random octave", 0, 1, 1, BOOL, "" },
        { "grpos", "position", 0, 1, 0.5f, LIN, "%" },
        { "grposrand", "position random", 0, 1, 1, LIN, "%" },
        { "grfreeze", "grain freeze", 0, 1, 0, BOOL, "" },
        { "grfade", "freeze fade", 0.05f, 8, 1, EXP, "s" },
        // the reverb (lilac)
        { "rvmix", "reverb mix", 0, 1, 0.3f, LIN, "%" },
        { "rvdecay", "reverb decay", 0.3f, 20, 4, EXP, "s" },
        // master
        { "fb", "main feedback", 0, 0.95f, 0, LIN, "%" },
        { "out", "volume", -24, 12, 0, LIN, "dB" },
        { "bypass", "bypass effects", 0, 1, 0, BOOL, "" },
        // the gumball machine (stutter)
        { "stut_on", "gumball machine", 0, 1, 0, BOOL, "" },
        { "stutter", "stutter", 0, 1, 0.3f, LIN, "%" },
        { "bounce", "bounce", 0, 1, 0.5f, LIN, "%" },
        { "cutup", "cut-up", 0, 1, 0.25f, LIN, "%" },
        { "sway", "sway", 0, 1, 0, LIN, "%" },
        // the pumps, the caught sounds, the canister
        { "sfx", "pop sounds", 0, 1, 1, BOOL, "" },
        { "sfxinto", "pops into effects", 0, 1, 0, BOOL, "" },
        { "pumpvol", "pump plucks", 0, 1, 0.6f, LIN, "%" },
        { "frozenvol", "frozen volume", 0, 1, 0.7f, LIN, "%" },
        { "catchsrc", "catch the input", 0, 1, 0, BOOL, "" },
        { "canister", "canister", 0, 1, 1, LIN, "" },
        { "nextpitch", "next catch pitch", -24, 24, 0, INT, "st" },
        // weather
        { "rain", "rain", 0, 1, 0, BOOL, "" },
        { "helium", "helium", 0, 1, 0, BOOL, "" },
        { "clouds", "clouds", 0, 1, 0, BOOL, "" },
        { "snow", "snow", 0, 1, 0, BOOL, "" },
        { "heat", "heatwave", 0, 1, 0, BOOL, "" },
        { "fog", "fog", 0, 1, 0, BOOL, "" },
        { "wind", "wind", 0, 1, 0, BOOL, "" },
        { "hail", "hail", 0, 1, 0, BOOL, "" },
        { "aurora", "aurora", 0, 1, 0, BOOL, "" },
        { "twister", "twister", 0, 1, 0, BOOL, "" },
        { "autoweather", "auto weather", 0, 1, 0, BOOL, "" },
        { "snowin", "snow comes in", 5, 300, 10, EXP, "s" },
        { "snowout", "snow thaws", 5, 300, 10, EXP, "s" },
        { "heatin", "heat comes in", 5, 300, 10, EXP, "s" },
        { "heatout", "heat goes", 5, 300, 10, EXP, "s" },
        // the seven-colour burst
        { "rbvol", "burst level", 0, 1, 0.6f, LIN, "%" },
        { "rblen", "rainbow length", 5, 60, 20, EXP, "s" },
        { "rbhit", "burst on a hit", 0, 1, 0, BOOL, "" },
        { "rbrain", "burst after a storm", 0, 1, 1, BOOL, "" },
        { "zaps", "surprise zaps", 0, 1, 0, BOOL, "" },
    };
    const auto* inf = StoreFX::infos();
    for (int e = 0; e < StoreFX::kNum; ++e)
    {
        const std::string p = "st" + std::to_string(e) + "_", nm = inf[e].name;
        r.push_back({ p + "own", nm, 0, 1, 0, BOOL, "" });
        r.push_back({ p + "c1", nm + " " + inf[e].c1, inf[e].lo1, inf[e].hi1, inf[e].def1, inf[e].log1 ? EXP : LIN, inf[e].u1 });
        r.push_back({ p + "c2", nm + " " + inf[e].c2, inf[e].lo2, inf[e].hi2, inf[e].def2, inf[e].log2 ? EXP : LIN, inf[e].u2 });
        r.push_back({ p + "lvl", nm + " level", 0, 2, 1, LIN, "x" });
        r.push_back({ p + "wid", nm + " width", 0, 1, 0.5f, LIN, "%" });
    }
    for (int k = 0; k < 16; ++k) r.push_back({ "ord" + std::to_string(k), "order " + std::to_string(k + 1), 0, 15, (float)k, INT, "" });
    for (int k = 0; k < 24; ++k) r.push_back({ "eq" + std::to_string(k), "eq " + std::to_string(k), 0, 1, 0.5f, LIN, "" });
    for (int k = 0; k < 24; ++k) r.push_back({ "ck" + std::to_string(k), "chalk " + std::to_string(k), 0, 1, std::sin(3.14159265f * k / 23.0f), LIN, "" });
    return r;
}

std::vector<ParamSpec>& specList()
{
    static std::vector<ParamSpec> v;
    if (!v.empty()) return v;
    for (auto& r : rows()) v.push_back({ r.n.c_str(), r.mn, r.mx, r.df, r.cv, r.u, r.l.c_str() });
    return v;
}

int pidx(const char* name)
{
    auto& r = rows();
    for (size_t i = 0; i < r.size(); ++i) if (r[i].n == name) return (int)i;
    return -1;
}
} // namespace

class BalloonShop : public Module
{
public:
    int id() const override { return M_GAME; }
    const char* name() const override { return "balloon shop"; }
    bool takesInput() const override { return true; }
    const ParamSpec* specs(int& count) const override { auto& v = specList(); count = (int)v.size(); return v.data(); }

    // parameter indices, looked up once
    struct Ix
    {
        int sgmix, sgfreeze, sgtilt, sgsmear, sgattack, sgcut, sgknee, sgblur, sgscatter, psmix, psshift, psfb, scale, grmix, grsize,
            grdensity, grpan, grrev, grshape, groct, grrandoct, grpos, grposrand, grfreeze, grfade, rvmix, rvdecay, fb, out, bypass,
            stut_on, stutter, bounce, cutup, sway, sfx, sfxinto, pumpvol, frozenvol, catchsrc, canister, nextpitch, rain, helium, clouds,
            snow, heat, fog, wind, hail, aurora, twister, autoweather, snowin, snowout, heatin, heatout, rbvol, rblen, rbhit, rbrain, zaps,
            store0, ord0, eq0, ck0;
    } ix;

    void prepare() override
    {
#define IX(n) ix.n = pidx(#n)
        IX(sgmix); IX(sgfreeze); IX(sgtilt); IX(sgsmear); IX(sgattack); IX(sgcut); IX(sgknee); IX(sgblur); IX(sgscatter); IX(psmix); IX(psshift);
        IX(psfb); IX(scale); IX(grmix); IX(grsize); IX(grdensity); IX(grpan); IX(grrev); IX(grshape); IX(groct); IX(grrandoct); IX(grpos);
        IX(grposrand); IX(grfreeze); IX(grfade); IX(rvmix); IX(rvdecay); IX(fb); IX(out); IX(bypass); IX(stut_on); IX(stutter); IX(bounce);
        IX(cutup); IX(sway); IX(sfx); IX(sfxinto); IX(pumpvol); IX(frozenvol); IX(catchsrc); IX(canister); IX(nextpitch); IX(rain); IX(helium);
        IX(clouds); IX(snow); IX(heat); IX(fog); IX(wind); IX(hail); IX(aurora); IX(twister); IX(autoweather); IX(snowin); IX(snowout);
        IX(heatin); IX(heatout); IX(rbvol); IX(rblen); IX(rbhit); IX(rbrain); IX(zaps);
#undef IX
        ix.store0 = pidx("st0_own"); ix.ord0 = pidx("ord0"); ix.eq0 = pidx("eq0"); ix.ck0 = pidx("ck0");
        sg.prepare(); ps.prepare(); ps.mono = true; gr.prepare(0x51ED); gr.chalk = &chalk; rv.prepare(); stut.prepare(); store.prepare();
        weather.prepare(); air.prepare(); sky.prepare(); snowheat.prepare(); burst.prepare();
        for (auto* r : { &sgMix, &psMix, &psFb, &grMix, &rvMix, &mFb }) r->setup(0.04);
        for (int c = 0; c < 2; ++c) { fbDC[c].setup(15.0); fbHP[c].highpass(70.0, 0.707); fbLP[c].setup(14000.0); }
        fbAtk = (float)(1.0 - std::exp(-1.0 / (0.004 * SR))); fbRel = (float)(1.0 - std::exp(-1.0 / (0.350 * SR)));
        dipStep = (float)(1.0 / (0.008 * SR));
        for (int k = 0; k < 16; ++k) order[k] = k;
        for (auto& v : caught) { v.buf[0].assign((size_t)(SR * 8), 0.0f); v.buf[1].assign((size_t)(SR * 8), 0.0f); }
        hissBP.bandpass(2000, 0.8);
        rng.seed(0xBA11);
        snapRamps();
    }

    void reset() override
    {
        sg.reset(); ps.reset(); gr.reset(); rv.reset(); weather.reset();
        for (auto& v : caught) v.mode = 0;
        for (auto& p : plucks) p.on = false;
        pumping = catching = false;
    }

    // ---------------------------------------------------------------------------------- events
    void onEvent(const Event& e) override
    {
        if (e.type == EV_ALL_OFF) { pumping = catching = false; return; }
        if (e.type != EV_CMD) return;
        switch (e.a)
        {
            case 1: pumping = true; break;                                  // pop pump down
            case 2: pumping = false; break;                                 // pop pump up
            case 3: startCatch(); break;                                    // catch pump down
            case 4: stopCatch(); break;                                     // catch pump up
            case 5: { const int i = clampi((int)e.x, 0, 5); if (caught[i].mode == 1 || caught[i].mode == 2) caught[i].mode = 3; break; } // pop a caught balloon
            case 6: { const int i = clampi((int)e.x, 0, 5); caught[i].semis = clampf(e.y, -24, 24); break; }                              // retune a caught balloon
            case 7: burst.start(e.z > 0 ? e.z : 1.6f, p(ix.rblen), p(ix.rbvol) * clampf(e.y > 0 ? e.y : 1.0f, 0.2f, 1.5f)); break;          // the burst
            case 8: strike(); break;                                         // lightning
            case 9: zap(); break;                                            // a surprise zap now
            case 10: if (!sky.rainbowAmt()) sky.startRainbow(25.0f); break; // a rainbow now
            case 11: air.startTwister(10.0f + 10.0f * rng.uni()); break;     // a twister now
            case 12: for (auto& v : caught) if (v.mode == 1 || v.mode == 2) v.mode = 3; break; // pop every caught balloon
            default: break;
        }
    }

    int readArray(int which, float* out, int max) override
    {
        if (which == 0 && max >= 6) { for (int i = 0; i < 6; ++i) out[i] = (float)caught[i].mode; return 6; }
        return 0;
    }

    // ---------------------------------------------------------------------------------- audio
    void process(const float* inL, const float* inR, float* outL, float* outR, int n) override
    {
        block(n);
        float frzL[kMaxBlock], frzR[kMaxBlock], sfxL[kMaxBlock], sfxR[kMaxBlock], cL[kMaxBlock], cR[kMaxBlock], mono[kMaxBlock];
        std::memset(frzL, 0, sizeof(float) * n); std::memset(frzR, 0, sizeof(float) * n);
        std::memset(sfxL, 0, sizeof(float) * n); std::memset(sfxR, 0, sizeof(float) * n);
        for (int i = 0; i < n; ++i) { cL[i] = inL[i]; cR[i] = inR[i]; }
        float inPk = 0;
        for (int i = 0; i < n; ++i) inPk = std::max(inPk, std::max(std::fabs(inL[i]), std::fabs(inR[i])));
        inLvl = std::max(inPk, inLvl * 0.9f);
        hitCheck(inL, inR, n);

        // the pumps and the caught balloons
        pumpBlock(cL, cR, sfxL, sfxR, n);
        caughtBlock(inL, inR, frzL, frzR, n);
        const float can = p(ix.canister); // 0 left = back through the effects, 1 right = straight out
        const float fv = p(ix.frozenvol);
        for (int i = 0; i < n; ++i) { cL[i] += frzL[i] * fv * (1.0f - can); cR[i] += frzR[i] * fv * (1.0f - can); }
        if (p(ix.sfxinto) > 0.5f) for (int i = 0; i < n; ++i) { cL[i] += sfxL[i]; cR[i] += sfxR[i]; sfxL[i] = sfxR[i] = 0; }

        // the shelf
        const bool bypass = p(ix.bypass) > 0.5f;
        bypassX += ((bypass ? 0.0f : 1.0f) - bypassX) * std::min(1.0f, n / (0.05f * (float)SR));
        if (bypassX >= 0.9999f)
            for (int i = 0; i < n; ++i) chainSample(cL[i], cR[i], outL[i], outR[i]);
        else
            for (int i = 0; i < n; ++i)
            {
                const float dryl = cL[i], dryr = cR[i];
                float l, r;
                chainSample(cL[i], cR[i], l, r);
                outL[i] = dryl + bypassX * (l - dryl);
                outR[i] = dryr + bypassX * (r - dryr);
            }
        // safety, once a block: a NaN/inf never escapes and never poisons the loop
        {
            float acc = 0;
            for (int i = 0; i < n; ++i) acc += outL[i] + outR[i];
            if (!std::isfinite(acc))
            {
                std::memset(outL, 0, sizeof(float) * n); std::memset(outR, 0, sizeof(float) * n);
                sg.reset(); ps.reset(); rv.reset(); fbState[0] = fbState[1] = 0;
            }
        }
        // frozen balloons straight out, hiss and pops straight out
        for (int i = 0; i < n; ++i)
        {
            outL[i] += frzL[i] * fv * can + sfxL[i];
            outR[i] += frzR[i] * fv * can + sfxR[i];
        }

        // weather on the output
        weather.process(outL, outR, n, p(ix.rain) > 0.5f, p(ix.helium) > 0.5f, p(ix.clouds) > 0.5f);
        snowheat.setTimes(p(ix.snowin), p(ix.snowout), p(ix.heatin), p(ix.heatout));
        snowheat.process(outL, outR, n, p(ix.snow) > 0.5f, p(ix.heat) > 0.5f);
        air.process(outL, outR, n, p(ix.fog) > 0.5f, p(ix.wind) > 0.5f);
        for (int i = 0; i < n; ++i) mono[i] = 0.5f * (outL[i] + outR[i]);
        sky.process(mono, outL, outR, n, p(ix.hail) > 0.5f, p(ix.aurora) > 0.5f);
        burst.process(mono, outL, outR, n);

        // chalkboard EQ, volume, a soft safety
        eq.process(outL, outR, n);
        const float g = dbToGain(p(ix.out));
        float pk = 0;
        for (int i = 0; i < n; ++i)
        {
            outL[i] = softClipB(outL[i] * g * 0.9f) * 1.05f;
            outR[i] = softClipB(outR[i] * g * 0.9f) * 1.05f;
            pk = std::max(pk, std::max(std::fabs(outL[i]), std::fabs(outR[i])));
        }
        outLvl = std::max(pk, outLvl * 0.9f);
        publish();
    }

private:
    // ---------------------------------------------------------------------------------- the shelf
    SpectralGate sg;
    PitchShifter ps;
    GrainShifter gr;
    LiteVerb rv;     // a light 4-line FDN (integer taps) after a 500 Hz high-pass
    Stutter stut;
    StoreFX store;
    StoreFX::Set storeSet[StoreFX::kNum];
    Ramp sgMix, psMix, psFb, grMix, rvMix, mFb;
    DCB fbDC[2];
    BQ fbHP[2];
    LP1 fbLP[2];
    float fbState[2] = {}, fbEnv = 0, fbAtk = 0.01f, fbRel = 1e-4f;
    int order[16], pendingOrder[16], liveSlots[16], nLive = 0;
    int dipStage = 0;
    float dip = 1, dipStep = 0.002f, bypassX = 1;
    bool sgIdle = true, psIdle = true, grIdle = true;
    Chalk chalk;
    MasterEq eq;
    float lastEq[24] = {}, lastCk[24] = {};

    // sky
    Weather weather;
    Air air;
    Sky sky;
    SnowHeat snowheat;
    Burst burst;
    R64 rng;

    void snapRamps()
    {
        sgMix.snap(p(ix.sgmix)); psMix.snap(p(ix.psmix)); psFb.snap(p(ix.psfb)); grMix.snap(p(ix.grmix)); rvMix.snap(p(ix.rvmix)); mFb.snap(p(ix.fb));
    }

    struct MixG { float m = -1, dry = 1, wet = 0; };
    MixG mg[4];
    static void mixIn(MixG& g, float m, float& l, float& r, float wl, float wr)
    {
        if (m <= 0) return;
        if (m != g.m) { g.m = m; g.dry = fcos(m * 0.25f); g.wet = fsin(m * 0.25f); } // equal power, quarter turn = pi/2
        l = g.dry * l + g.wet * wl; r = g.dry * r + g.wet * wr;
    }

    void block(int n)
    {
        (void)n;
        sgMix.set(p(ix.sgmix)); psMix.set(p(ix.psmix)); psFb.set(p(ix.psfb)); grMix.set(p(ix.grmix)); rvMix.set(p(ix.rvmix)); mFb.set(p(ix.fb));
        sg.setCutoffDb(p(ix.sgcut)); sg.setAttackMs(p(ix.sgattack)); sg.setSmearSeconds(p(ix.sgsmear)); sg.setKnee(p(ix.sgknee));
        sg.setBlur(p(ix.sgblur)); sg.setScatter(p(ix.sgscatter)); sg.setTiltDb(p(ix.sgtilt));
        sg.setFreeze(p(ix.sgfreeze) > 0.5f || snowFreezesChain);
        // the engine's overload guard (1 .. 0.5): fewer grains, a narrower smear
        const float q = clampf(EngineApi::quality(), 0.5f, 1.0f);
        sg.quality = q;
        gr.quality = q;
        const int scale = (int)p(ix.scale);
        quantCents = quantiseCents(scale, p(ix.psshift) * 100.0f);
        ps.setPitchOctaves(quantCents / 1200.0f);
        gr.setGrainParams(p(ix.grsize), p(ix.grdensity), (int)p(ix.grshape), p(ix.grpan), p(ix.grrev));
        gr.setPosition(p(ix.grpos), p(ix.grposrand));
        gr.setFadeTime(p(ix.grfade));
        gr.setOctave((int)p(ix.groct), p(ix.grrandoct) > 0.5f);
        gr.setFreeze(p(ix.grfreeze) > 0.5f);
        // decay 0.3 .. 20 s onto the small FDN's size (its loop gain), and a little darker for long tails
        rv.setDecay(p(ix.rvdecay), 0.35f);
        const Clock& ck = EngineApi::clock();
        stut.begin(ck.bpm, ck.beat);
        stut.on = p(ix.stut_on) > 0.5f; stut.amount = p(ix.stutter); stut.bnc = p(ix.bounce); stut.cutup = p(ix.cutup); stut.sway = p(ix.sway);
        for (int e = 0; e < StoreFX::kNum; ++e)
        {
            const int b = ix.store0 + e * 5;
            storeSet[e].owned = p(b) > 0.5f || lent == e;
            storeSet[e].c1 = p(b + 1); storeSet[e].c2 = p(b + 2); storeSet[e].level = p(b + 3); storeSet[e].width = p(b + 4);
        }
        store.beginBlock(storeSet, scale);
        // the order: a permutation of 0..15 (anything else falls back to the first order)
        int want[16];
        bool seen[16] = {}, ok = true;
        for (int k = 0; k < 16; ++k) { want[k] = clampi((int)p(ix.ord0 + k), 0, 15); if (seen[want[k]]) ok = false; seen[want[k]] = true; }
        if (!ok) for (int k = 0; k < 16; ++k) want[k] = k;
        bool diff = false;
        for (int k = 0; k < 16; ++k) if (want[k] != order[k]) diff = true;
        if (diff && dipStage == 0) { std::memcpy(pendingOrder, want, sizeof(want)); dipStage = 1; }
        // the slots that do anything this block, in their order (during a reorder the dip swaps 'order' mid-block,
        // so then every slot stays in the list)
        nLive = 0;
        for (int k = 0; k < 16; ++k)
        {
            const int s = dipStage != 0 ? k : order[k];
            const bool live = s < 4 || (s == 4 && stut.engaged()) || (s >= 5 && store.isLive(s - 5));
            if (dipStage != 0 || live) liveSlots[nLive++] = dipStage != 0 ? order[k] : s;
        }
        // chalkboard
        bool eqCh = false, ckCh = false;
        for (int k = 0; k < 24; ++k)
        {
            const float e = p(ix.eq0 + k), c = p(ix.ck0 + k);
            if (e != lastEq[k]) { lastEq[k] = e; eq.pts[k] = e; eqCh = true; }
            if (c != lastCk[k]) { lastCk[k] = c; chalk.v[k] = clampf(c, 0, 1); ckCh = true; }
        }
        if (eqCh) eq.update();
        if (ckCh) chalk.update();
        // the sky's moods
        skyTick(n);
    }

    void chainSample(float inl, float inr, float& outl, float& outr)
    {
        const float fbv = mFb.next();
        float l = inl + fbv * fbState[0], r = inr + fbv * fbState[1];
        const float sgM = sgMix.next(), psF = psFb.next(), psM = psMix.next(), grM = grMix.next(), rvM = rvMix.next();
        for (int k = 0; k < nLive; ++k)
        {
            const int slot = liveSlots[k];
            float wl, wr;
            switch (slot)
            {
                case 0:
                    if (sgM <= 0 && sgMix.target <= 0 && !snowFreezesChain) { sgIdle = true; break; }
                    if (sgIdle) { sg.reset(); sgIdle = false; }
                    sg.process(l, r, wl, wr); mixIn(mg[0], sgM, l, r, wl, wr); break;
                case 1:
                    if (psM <= 0 && psMix.target <= 0) { psIdle = true; break; }
                    if (psIdle) { ps.reset(); psIdle = false; }
                    ps.process(l, r, psF, wl, wr); mixIn(mg[1], psM, l, r, wl, wr); break;
                case 2:
                    if (grM <= 0 && grMix.target <= 0) { grIdle = true; break; }
                    if (grIdle) { gr.reset(); grIdle = false; }
                    gr.process(l, r, wl, wr); mixIn(mg[2], grM, l, r, wl, wr); break;
                case 3:
                    if (rvM <= 0 && rvMix.target <= 0) break;
                    rv.process(l, r, wl, wr); mixIn(mg[3], rvM, l, r, wl, wr); break;
                case 4: stut.tick(l, r); break;
                default: store.tickOne(slot - 5, l, r); break;
            }
        }
        if (dipStage != 0)
        {
            dip += (dipStage == 1 ? -1.0f : 1.0f) * dipStep;
            if (dipStage == 1 && dip <= 0) { dip = 0; std::memcpy(order, pendingOrder, sizeof(order)); dipStage = 2; }
            else if (dipStage == 2 && dip >= 1) { dip = 1; dipStage = 0; }
            l *= dip; r *= dip;
        }
        outl = l; outr = r;
        if (fbv <= 0 && mFb.target <= 0) { fbState[0] = fbState[1] = 0; return; } // no main feedback: nothing to feed back
        float f[2] = { l, r };
        for (int c = 0; c < 2; ++c) f[c] = fbLP[c].process(fbHP[c].process(fbDC[c].process(f[c])));
        const float pk = std::max(std::fabs(f[0]), std::fabs(f[1]));
        fbEnv += (pk > fbEnv ? fbAtk : fbRel) * (pk - fbEnv);
        fbEnv = flushD(fbEnv);
        const float g = fbEnv > 0.3f ? 0.3f / fbEnv : 1.0f;
        for (int c = 0; c < 2; ++c) fbState[c] = softClipB(f[c] * g);
    }

    // ---------------------------------------------------------------------------------- the pop pump
    struct Pluck { bool on = false, attacking = true; double ph = 0, dphi = 0; float env = 0, atk = 1, dec = 0.999f, drive = 1, gl = 1, gr = 1, amp = 1; };
    struct Pop
    {
        bool active = false;
        int age = 0, nLen = 1, tearAt[5] = {};
        float tearAmp[5] = {}, gain = 1, decay = 0.02f, ringDecay = 0.02f, roomDecay = 0.1f, room = 0.1f, thumpHz = 60, pan = 0, lpL = 0, lpR = 0, roomL = 0, roomR = 0, bright = 14000;
        double thumpPhase = 0;
        struct { float a1 = 0, a2 = 0, a3 = 0, k = 1, ic1 = 0, ic2 = 0; } ring[2];
    };
    Pluck plucks[8];
    Pop pops[4];
    int lastPop = 0;
    bool pumping = false;
    float pumpFill = 0, pumpPopAt = 8, pumpHeld = 0, popFlash = 0, hissEnv = 0;
    int pluckTimer = 0;
    struct { bool on = false; float semis = 0, gain = 1, drive = 1, pan = 0.5f; double interval = 0; int countdown = 0; } ball;
    BQ hissBP;

    void startPluck(float semis, float amp, float drive, float pan01, float atkSec)
    {
        Pluck* v = &plucks[0];
        for (auto& q : plucks) { if (!q.on) { v = &q; break; } if (q.env * q.amp < v->env * v->amp) v = &q; }
        v->dphi = 130.8128 * std::exp2(semis / 12.0) / SR;
        v->ph = rng.uni();
        v->atk = 1.0f / std::max(1.0f, atkSec * (float)SR);
        v->dec = (float)std::exp(-6.9078 / (rng.range(0.35f, 1.2f) * SR));
        v->drive = drive;
        const float pn = pan01 * (float)kPiD * 0.5f;
        v->gl = 1.2f * std::cos(pn); v->gr = 1.2f * std::sin(pn);
        v->amp = amp; v->env = 0; v->attacking = true; v->on = true;
    }

    void pluck()
    {
        const int scale = (int)p(ix.scale);
        int ns = 0;
        const ScaleDef* s = scales(ns);
        const int nd = std::max(1, s[clampi(scale, 0, ns - 1)].n);
        const int pick = rng.integer(nd * 2 + 1);
        const float semis = pick == nd * 2 ? 24.0f : scaleNote(scale, pick) / 100.0f;
        const float atk = rng.uni() < 0.65f ? rng.range(0.001f, 0.008f) : rng.range(0.03f, 0.15f);
        const float drive = 1.0f + 4.0f * rng.uni() * rng.uni();
        const float pan = rng.uni();
        startPluck(semis, 1.0f, drive, pan, atk);
        if (!ball.on && rng.uni() < 0.22f)
        {
            ball.on = true; ball.semis = semis; ball.gain = 0.8f; ball.drive = drive; ball.pan = pan;
            ball.interval = SR * rng.range(0.2f, 0.38f); ball.countdown = (int)ball.interval;
        }
        lastPluck = semis;
    }
    float lastPluck = 0;

    void triggerPop(Pop& q, float size)
    {
        q.active = true; q.age = 0;
        q.gain = (1.5f + 0.9f * size) * rng.range(0.85f, 1.15f);
        q.nLen = std::max(8, (int)(SR * 0.001 * (1.0 + 2.6 * size) * rng.range(0.75f, 1.3f)));
        q.decay = (0.010f + 0.022f * size) * rng.range(0.7f, 1.35f);
        q.ringDecay = q.decay * rng.range(0.8f, 1.8f);
        q.roomDecay = rng.range(0.06f, 0.16f); q.room = rng.range(0.05f, 0.14f);
        q.thumpHz = (90.0f - 45.0f * size) * rng.range(0.8f, 1.25f);
        q.bright = rng.range(9000.0f, 16000.0f); q.pan = rng.range(-0.25f, 0.25f);
        q.thumpPhase = 0; q.lpL = q.lpR = q.roomL = q.roomR = 0;
        const int tears = 2 + rng.integer(4);
        for (int k = 0; k < 5; ++k) { q.tearAt[k] = k < tears ? (int)(SR * rng.range(0.0f, 0.0042f)) : -1; q.tearAmp[k] = rng.range(0.3f, 0.9f) * (rng.uni() < 0.5f ? -1.0f : 1.0f); }
        const double rf = (3200.0 - 1900.0 * size) * (double)rng.range(0.75f, 1.3f);
        const double g = std::tan(kPiD * std::min(rf, SR * 0.45) / SR);
        for (auto& rr : q.ring) { rr.k = 1.0f / rng.range(2.0f, 5.0f); rr.a1 = (float)(1.0 / (1.0 + g * (g + rr.k))); rr.a2 = (float)g * rr.a1; rr.a3 = (float)g * rr.a2; rr.ic1 = rr.ic2 = 0; }
        popFlash = 1;
    }

    void renderPop(Pop& q, float& ol, float& orr)
    {
        const float t = (float)q.age / (float)SR;
        float common = 0;
        if (q.age < q.nLen) common += 1.0f - 2.0f * (float)q.age / (float)q.nLen;
        for (int k = 0; k < 5; ++k) if (q.age == q.tearAt[k]) common += q.tearAmp[k];
        const double f = (double)q.thumpHz * (1.0 + 1.2 * std::exp(-t / 0.012));
        q.thumpPhase += kTwoPiD * f / SR;
        common += 0.45f * (float)std::sin(q.thumpPhase) * std::exp(-t / 0.06f);
        const float fc = 900.0f + q.bright * std::exp(-t / 0.008f);
        const float a = 1.0f - std::exp(-(float)kTwoPiD * fc / (float)SR);
        const float env = std::exp(-t / q.decay);
        float ch[2];
        for (int c = 0; c < 2; ++c)
        {
            const float nz = rng.bi();
            float& lp = c == 0 ? q.lpL : q.lpR;
            lp += a * (nz - lp);
            auto& rr = q.ring[c];
            const float v3 = nz - rr.ic2, v1 = rr.a1 * rr.ic1 + rr.a2 * v3, v2 = rr.ic2 + rr.a2 * rr.ic1 + rr.a3 * v3;
            rr.ic1 = 2 * v1 - rr.ic1; rr.ic2 = 2 * v2 - rr.ic2;
            const float ring = rr.k * v1 * std::exp(-t / q.ringDecay);
            float& rm = c == 0 ? q.roomL : q.roomR;
            rm += 0.15f * (rng.bi() - rm);
            ch[c] = common + 1.3f * lp * env + 0.7f * ring + q.room * rm * std::exp(-t / q.roomDecay);
        }
        ol = q.gain * ch[0] * (1.0f - std::max(0.0f, q.pan)) * 0.35f;
        orr = q.gain * ch[1] * (1.0f + std::min(0.0f, q.pan)) * 0.35f;
        if (++q.age > (int)(SR * 0.6)) q.active = false;
    }

    // plucks into the effects (cL/cR), hiss + pops into sfx
    void pumpBlock(float* cL, float* cR, float* sL, float* sR, int n)
    {
        const float dt = n / (float)SR;
        {
            bool busy = pumping || ball.on || hissEnv > 1e-4f || pumpFill > 0;
            for (auto& q : plucks) busy = busy || q.on;
            for (auto& q : pops) busy = busy || q.active;
            if (!busy) return; // the pumps rest
        }
        if (pumping)
        {
            if (pumpHeld == 0) pumpPopAt = rng.range(5.0f, 12.0f);
            pumpHeld += dt;
            pumpFill = std::min(1.0f, pumpHeld / pumpPopAt);
            if (pumpHeld >= pumpPopAt)
            {
                triggerPop(pops[lastPop = (lastPop + 1) % 4], pumpFill);
                pumpHeld = 0; pumpFill = 0;
            }
            if ((pluckTimer -= n) <= 0) { pluck(); pluckTimer = (int)(SR * rng.range(0.25f, 0.9f)); }
        }
        else { pumpHeld = 0; pumpFill = std::max(0.0f, pumpFill - dt * 0.5f); pluckTimer = 0; }
        const bool sfx = p(ix.sfx) > 0.5f;
        const float pv = p(ix.pumpvol);
        hissBP.bandpass(1200.0 + 4000.0 * pumpFill, 0.9);
        for (int i = 0; i < n; ++i)
        {
            // the bouncing ball
            if (ball.on && --ball.countdown <= 0)
            {
                startPluck(ball.semis, ball.gain, ball.drive, ball.pan, 0.002f);
                ball.gain *= 0.82f; ball.interval *= 0.78;
                ball.countdown = (int)ball.interval;
                if (ball.gain < 0.08f || ball.interval < SR * 0.012) ball.on = false;
            }
            float yl = 0, yr = 0;
            for (auto& q : plucks)
            {
                if (!q.on) continue;
                q.ph += q.dphi; if (q.ph >= 1) q.ph -= 1;
                if (q.attacking) { q.env += q.atk; if (q.env >= 1) { q.env = 1; q.attacking = false; } }
                else { q.env *= q.dec; if (q.env < 1e-4f) q.on = false; }
                const float saw = (float)(2.0 * q.ph - 1.0);
                const float folded = std::sin(saw * q.drive * 1.5707963f);
                const float v = folded * q.env * q.amp * 0.18f;
                yl += v * q.gl; yr += v * q.gr;
            }
            cL[i] += yl * pv; cR[i] += yr * pv;
            if (sfx)
            {
                hissEnv += ((pumping ? 1.0f : 0.0f) - hissEnv) * 0.0005f;
                const float h = hissEnv > 1e-4f ? hissBP.process(rng.bi()) * hissEnv * 0.08f : 0.0f;
                float pl = 0, pr = 0;
                for (auto& q : pops) if (q.active) { float a, b; renderPop(q, a, b); pl += a; pr += b; }
                sL[i] += h + pl; sR[i] += h + pr;
            }
        }
    }

    // ---------------------------------------------------------------------------------- caught balloons
    struct CGrain { bool on = false; double pos = 0, rate = 1; int age = 0, len = 1, shape = 0; float gl = 1, gr = 1; };
    struct Caught
    {
        std::vector<float> buf[2];
        int len = 0, mode = 0; // 0 idle 1 recording 2 frozen 3 fading
        float x = 0, fade = 1, cutoff = 90, cutoffSm = 90, semis = 0, size = 0;
        float ic1[2] = {}, ic2[2] = {}, gc1[2] = {}, gc2[2] = {};
        CGrain grains[24];
        int nextSpawn = 0;
        float lvl = 0, outPow = 0, makeup = 1;
        double recPow = 0;
        R64 rng;
    };
    Caught caught[6];
    bool catching = false;
    int catchIdx = -1;

    void startCatch()
    {
        for (int i = 0; i < 6; ++i)
            if (caught[i].mode == 0)
            {
                Caught& v = caught[i];
                v.mode = 1; v.len = 0; v.x = 0; v.fade = 1; v.lvl = 0; v.recPow = 0; v.outPow = 0; v.makeup = 1; v.size = 0;
                v.semis = p(ix.nextpitch);
                for (int c = 0; c < 2; ++c) v.ic1[c] = v.ic2[c] = v.gc1[c] = v.gc2[c] = 0;
                for (auto& g : v.grains) g.on = false;
                v.nextSpawn = 0;
                v.rng.seed(0xC0FFEE + i * 7919 + (uint64_t)rng.next());
                catchIdx = i;
                catching = true;
                return;
            }
        catchIdx = -1; // all six are full
    }
    void stopCatch()
    {
        catching = false;
        if (catchIdx >= 0 && caught[catchIdx].mode == 1) caught[catchIdx].mode = caught[catchIdx].len < (int)(0.15 * SR) ? 3 : 2;
        catchIdx = -1;
    }

    static float lowpass(float& s1, float& s2, float x, float a1, float a2, float a3)
    {
        const float v3 = x - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
        s1 = flushD(2 * v1 - s1); s2 = flushD(2 * v2 - s2);
        return v2;
    }

    void caughtBlock(const float* inL, const float* inR, float* oL, float* oR, int n)
    {
        // what the catch pump hears: the effects' output (the last block) or the plain input
        const bool fromInput = p(ix.catchsrc) > 0.5f;
        const int shape = (int)p(ix.grshape), octv = (int)p(ix.groct);
        const bool randOct = p(ix.grrandoct) > 0.5f;
        const float sizeMs = p(ix.grsize), dens = p(ix.grdensity), panA = p(ix.grpan), rev = p(ix.grrev), pos = p(ix.grpos), posR = p(ix.grposrand);
        const float xInc = 1.0f / (float)std::max(1.0, (double)std::max(0.05f, p(ix.grfade)) * SR);
        for (int i = 0; i < 6; ++i)
        {
            Caught& v = caught[i];
            if (v.mode == 0) { v.lvl = 0; continue; }
            if (v.mode == 1)
            {
                v.size = std::min(1.0f, v.size + n / (float)(SR * 6.0));
                v.cutoff = (float)(90.0 * std::pow(18000.0 / 90.0, std::pow((double)v.size, 0.85)));
            }
            v.cutoffSm += 0.25f * (v.cutoff - v.cutoffSm);
            const double g = std::tan(kPiD * std::min((double)v.cutoffSm, SR * 0.45) / SR);
            const float k = 1.41421356f, a1 = (float)(1.0 / (1.0 + g * (g + k))), a2 = (float)g * a1, a3 = (float)g * a2;
            const float ratioBase = std::exp2(v.semis / 12.0f);
            float peak = 0;
            for (int s = 0; s < n; ++s)
            {
                const float il = fromInput ? inL[s] : lastOutL[s], ir = fromInput ? inR[s] : lastOutR[s];
                if (v.mode == 1 && v.len < (int)v.buf[0].size())
                {
                    v.buf[0][(size_t)v.len] = il; v.buf[1][(size_t)v.len] = ir;
                    v.recPow += 0.5 * ((double)il * il + (double)ir * ir);
                    ++v.len;
                }
                if (v.mode == 2) v.x = std::min(1.0f, v.x + xInc);
                if (v.mode == 3) { v.fade -= 1.0f / (float)(0.02 * SR); if (v.fade <= 0) { v.mode = 0; break; } }
                float gL = 0, gR = 0;
                if (v.x > 0 && v.len > 16)
                {
                    if (--v.nextSpawn <= 0) spawnCaught(v, ratioBase, shape, octv, randOct, sizeMs, dens, panA, rev, pos, posR);
                    for (auto& q : v.grains)
                    {
                        if (!q.on) continue;
                        const float env = grainShape(q.shape, (float)q.age / (float)q.len, &chalk);
                        const int p0 = clampi((int)q.pos, 0, v.len - 1), p1 = std::min(p0 + 1, v.len - 1);
                        const float fr = (float)(q.pos - p0);
                        gL += env * q.gl * (v.buf[0][(size_t)p0] + fr * (v.buf[0][(size_t)p1] - v.buf[0][(size_t)p0]));
                        gR += env * q.gr * (v.buf[1][(size_t)p0] + fr * (v.buf[1][(size_t)p1] - v.buf[1][(size_t)p0]));
                        q.pos += q.rate;
                        if (++q.age >= q.len || q.pos >= (double)(v.len - 2) || q.pos < 1.0) q.on = false;
                    }
                    const float norm = std::min(3.0f, 1.07f / std::sqrt(std::max(0.05f, dens * grainShapePower(shape, &chalk))));
                    gL *= norm; gR *= norm;
                }
                const float mL = (v.mode == 1 || v.x < 1) ? il : 0.0f, mR = (v.mode == 1 || v.x < 1) ? ir : 0.0f;
                const float g8 = 0.8f * v.fade;
                const float mlo = lowpass(v.ic1[0], v.ic2[0], mL * (1 - v.x), a1, a2, a3) * g8;
                const float mro = lowpass(v.ic1[1], v.ic2[1], mR * (1 - v.x), a1, a2, a3) * g8;
                float glo = lowpass(v.gc1[0], v.gc2[0], gL * v.x, a1, a2, a3), gro = lowpass(v.gc1[1], v.gc2[1], gR * v.x, a1, a2, a3);
                if (v.mode == 2 && v.len > 0)
                {
                    v.outPow += 0.0002f * (0.5f * (glo * glo + gro * gro) - v.outPow);
                    const float want = (float)(v.recPow / v.len);
                    const float tgt = v.outPow > 1e-9f ? clampf(std::sqrt(want / v.outPow), 0.25f, 4.0f) : v.makeup;
                    v.makeup += 0.00004f * (tgt - v.makeup);
                }
                glo *= v.makeup * v.fade; gro *= v.makeup * v.fade;
                // the live monitor while catching only on the catch pump's own filling; frozen grains to the canister
                oL[s] += glo + (v.mode == 1 ? mlo * 0.5f : 0.0f);
                oR[s] += gro + (v.mode == 1 ? mro * 0.5f : 0.0f);
                peak = std::max(peak, std::max(std::fabs(glo), std::fabs(gro)));
            }
            v.lvl = std::max(peak, v.lvl * 0.9f);
        }
    }

    void spawnCaught(Caught& v, float ratioBase, int shape, int oct, bool randOct, float sizeMs, float dens, float panA, float rev, float pos, float posR)
    {
        v.nextSpawn = (int)(0.01 * SR);
        CGrain* g = nullptr;
        for (auto& c : v.grains) if (!c.on) { g = &c; break; }
        if (!g) return;
        int o = clampi(oct, -2, 2);
        if (randOct && v.rng.uni() < 0.3f) o = clampi(o + (v.rng.uni() < 0.5f ? -1 : 1), -2, 2);
        const double rate = (double)ratioBase * std::exp2((double)o);
        const bool back = v.rng.uni() < rev;
        double L = SR * sizeMs * 0.001 * v.rng.range(0.75f, 1.33f);
        const double usable = (double)v.len - 4.0;
        if (L * rate > usable * 0.9) L = usable * 0.9 / rate;
        if (L < 0.008 * SR) return;
        g->on = true; g->age = 0; g->len = (int)L; g->shape = shape;
        const double where = clampf((float)(pos + posR * (v.rng.uni() - 0.5f)), 0, 1);
        const double start = where * std::max(0.0, usable - L * rate);
        g->rate = back ? -rate : rate;
        g->pos = back ? start + L * rate + 1.0 : start + 1.0;
        const float pan = v.rng.bi() * panA;
        g->gl = 1.0f - std::max(0.0f, pan); g->gr = 1.0f + std::min(0.0f, pan);
        v.nextSpawn = std::max(1, (int)(L / std::max(0.5, (double)dens) * v.rng.range(0.6f, 1.4f)));
    }

    float lastOutL[kMaxBlock] = {}, lastOutR[kMaxBlock] = {};

    // ---------------------------------------------------------------------------------- the sky's moods
    bool snowFreezesChain = false;
    int lent = -1;
    double lentLeft = 0, strikeIn = 3, autoIn = 30, rainTime = 0, zapIn = 1800, cloudWanderIn = 2;
    bool wasStorm = false, wasRain = false;
    float lightningFlash = 0, zapFlash = 0, inLvl = 0, outLvl = 0, quantCents = 0;
    int autoState = 0;
    float hitFast = 0, hitSlow = 0;
    double hitGap = 0;

    void setP(int i, float v) { if (i >= 0) prm[i].store(v); }

    void strike()
    {
        // lightning lends a store effect you haven't bought for 45-90 s; its thunder rolls in after
        int cand[StoreFX::kNum], nc = 0;
        for (int e = 0; e < StoreFX::kNum; ++e) if (p(ix.store0 + e * 5) < 0.5f) cand[nc++] = e;
        if (nc > 0) { lent = cand[rng.integer(nc)]; lentLeft = rng.range(45.0f, 90.0f); }
        weather.clap((int)(SR * rng.range(0.3f, 2.5f)), rng.range(0.6f, 1.0f));
        lightningFlash = 1;
    }

    void zap()
    {
        // a surprise visitor: every chain balloon jumps to somewhere new (never the bypass or the volume)
        static const char* names[] = { "sgmix", "sgtilt", "sgsmear", "psmix", "psshift", "psfb", "grmix", "grsize", "grdensity", "grpan", "grrev",
                                       "grpos", "grposrand", "rvmix", "rvdecay", "grshape", "groct" };
        int n = 0;
        const ParamSpec* s = specs(n);
        for (const char* nm : names)
        {
            const int i = pidx(nm);
            if (i < 0) continue;
            float v = s[i].min + rng.uni() * (s[i].max - s[i].min);
            if (s[i].curve == EXP) v = s[i].min * std::pow(s[i].max / s[i].min, rng.uni());
            if (s[i].curve == INT) v = std::round(v);
            if (std::string(nm) == "psmix" || std::string(nm) == "grmix" || std::string(nm) == "rvmix" || std::string(nm) == "sgmix") v = 0.15f + 0.6f * rng.uni();
            setP(i, v);
        }
        zapFlash = 1;
    }

    void skyTick(int n)
    {
        const double dt = n / SR;
        const bool rain = p(ix.rain) > 0.5f, clouds = p(ix.clouds) > 0.5f, snow = p(ix.snow) > 0.5f;
        const bool storm = rain && clouds;
        // snow and the heatwave never fall together; wind blows the fog away (the screen enforces which came last)
        snowFreezesChain = snowheat.snow() > 0.98f;
        // lightning
        if (storm)
        {
            strikeIn -= dt;
            if (strikeIn <= 0) { strike(); strikeIn = rng.range(6.0f, 18.0f); }
        }
        else strikeIn = std::max(strikeIn, 1.5);
        if (lent >= 0 && (lentLeft -= dt) <= 0) lent = -1;
        // the rainbow after rain (>= 20 s of it) under a clear sky; the burst after a storm
        if (rain) rainTime += dt;
        if (wasRain && !rain)
        {
            if (rainTime >= 20.0 && !clouds && !snow) sky.startRainbow(25.0f);
            if (wasStorm && p(ix.rbrain) > 0.5f) burst.start(1.6f, p(ix.rblen), p(ix.rbvol));
            rainTime = 0;
        }
        wasRain = rain; wasStorm = storm;
        // the twister switch starts one; with wind and clouds one comes now and then
        if (p(ix.twister) > 0.5f) { air.startTwister(10.0f + 10.0f * rng.uni()); setP(ix.twister, 0); }
        if (p(ix.wind) > 0.5f && clouds && rng.uni() < (float)(dt / 180.0)) air.startTwister(10.0f + 10.0f * rng.uni());
        // clouds: balloons inside them slowly wander
        if (clouds && (cloudWanderIn -= dt) <= 0)
        {
            cloudWanderIn = rng.range(1.5f, 4.0f);
            static const char* wander[] = { "sgtilt", "psfb", "grsize", "grdensity", "grpan", "grpos", "rvdecay", "sgsmear" };
            const int i = pidx(wander[rng.integer(8)]);
            int nn = 0;
            const ParamSpec* s = specs(nn);
            const float span = s[i].max - s[i].min;
            setP(i, clampf(p(i) + rng.bi() * 0.12f * span, s[i].min, s[i].max));
        }
        // auto weather: every 1-12 minutes the sky turns
        if (p(ix.autoweather) > 0.5f && (autoIn -= dt) <= 0)
        {
            autoIn = rng.range(60.0f, 720.0f);
            nextWeather();
        }
        // surprise zaps: about once an hour
        if (p(ix.zaps) > 0.5f && (zapIn -= dt) <= 0) { zapIn = rng.range(1800.0f, 5400.0f); zap(); }
        lightningFlash *= 0.9f; zapFlash *= 0.95f; popFlash *= 0.9f;
    }

    void nextWeather()
    {
        // clear -> cloudy -> rain / storm / snow; a hot spell may end in a summer storm; fog after cloud, rain or snow
        // 0 clear 1 cloudy 2 rain 3 storm 4 snow 5 heat 6 fog 7 windy 8 hail storm 9 aurora night
        static const int next[10][4] = { { 1, 5, 9, 7 }, { 2, 3, 4, 6 }, { 0, 6, 1, 3 }, { 2, 8, 0, 7 }, { 6, 0, 1, 4 },
                                         { 3, 0, 5, 7 }, { 0, 1, 2, 9 }, { 3, 1, 0, 7 }, { 2, 0, 3, 1 }, { 0, 4, 1, 9 } };
        autoState = next[autoState][rng.integer(4)];
        const bool on[10][10] = {
            //        rain  helium clouds snow  heat  fog   wind  hail  aurora
            { false, false, false, false, false, false, false, false, false },
            { false, false, true,  false, false, false, false, false, false },
            { true,  false, false, false, false, false, false, false, false },
            { true,  false, true,  false, false, false, true,  false, false },
            { false, false, true,  true,  false, false, false, false, false },
            { false, false, false, false, true,  false, false, false, false },
            { false, false, false, false, false, true,  false, false, false },
            { false, false, false, false, false, false, true,  false, false },
            { true,  false, true,  false, false, false, false, true,  false },
            { false, false, false, false, false, false, false, false, true  } };
        const int ids[9] = { ix.rain, ix.helium, ix.clouds, ix.snow, ix.heat, ix.fog, ix.wind, ix.hail, ix.aurora };
        for (int k = 0; k < 9; ++k) if (k != 1) setP(ids[k], on[autoState][k] ? 1.0f : 0.0f);
    }

    void hitCheck(const float* L, const float* R, int n)
    {
        hitGap -= n / SR;
        if (p(ix.rbhit) < 0.5f) return; // only listened for when the burst answers hits
        for (int i = 0; i < n; ++i)
        {
            const float a = std::max(std::fabs(L[i]), std::fabs(R[i]));
            hitFast += (a > hitFast ? 0.3f : 0.003f) * (a - hitFast);
            hitSlow += 0.0002f * (a - hitSlow);
        }
        if (p(ix.rbhit) > 0.5f && hitGap <= 0 && hitFast > 0.03f && hitFast > hitSlow * 4.0f)
        {
            hitGap = 4.0;
            burst.start(0.6f, p(ix.rblen), p(ix.rbvol));
        }
    }

    void publish()
    {
        setState(0, sg.freezeAmount()); setState(1, gr.freezeAmount());
        setState(2, weather.rain()); setState(3, weather.helium()); setState(4, weather.clouds()); setState(5, weather.thunder());
        setState(6, snowheat.snow()); setState(7, snowheat.heat()); setState(8, air.fogAmt()); setState(9, air.gustAmt());
        setState(10, air.twister()); setState(11, (float)sky.hailCount()); setState(12, sky.auroraAmt()); setState(13, sky.rainbowAmt());
        setState(14, burst.phase()); setState(15, pumpFill); setState(16, popFlash);
        int nc = 0;
        for (int i = 0; i < 6; ++i)
        {
            if (caught[i].mode == 1 || caught[i].mode == 2) ++nc;
            setState(19 + i, caught[i].mode == 0 ? -1.0f : caught[i].lvl);
            setState(25 + i, caught[i].semis);
            setState(50 + i, (float)caught[i].mode);
            setState(56 + i, caught[i].mode == 1 ? caught[i].size : (caught[i].mode == 0 ? 0.0f : std::max(0.35f, caught[i].size)));
        }
        setState(17, catchIdx >= 0 ? caught[catchIdx].size : 0.0f);
        setState(18, (float)nc);
        setState(31, (float)stut.events);
        setState(32, quantCents / 100.0f);
        setState(33, inLvl); setState(34, outLvl);
        setState(35, lightningFlash); setState(36, (float)autoState); setState(37, zapFlash); setState(38, (float)lent);
        setState(39, lastPluck);
        for (int b = 0; b < 7; ++b) setState(40 + b, sky.bandLevel(b));
    }

public:
    // keep the last output for the catch pump (it catches what comes out of the effects)
    void remember(const float* L, const float* R, int n) { std::memcpy(lastOutL, L, sizeof(float) * n); std::memcpy(lastOutR, R, sizeof(float) * n); }
};

// a thin wrapper so the catch pump hears the shop's own output one block later
class BalloonShopModule : public BalloonShop
{
public:
    void process(const float* inL, const float* inR, float* outL, float* outR, int n) override
    {
        BalloonShop::process(inL, inR, outL, outR, n);
        remember(outL, outR, n);
    }
};

Module* makeGame() { return new BalloonShopModule(); }
} // namespace tf
