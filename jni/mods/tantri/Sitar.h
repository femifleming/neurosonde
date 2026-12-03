#pragma once
// Sitar: polyphonic jawari strings + 13 taraf (sympathetic) strings tuned to the raga +
// 2 chikari drone strings + gourd/tabli body. Pitches come only from Sa (Hz) x shruti ratios.
#include "TantriDsp.h"
#include "Scales.h"

namespace tantri
{
struct SitarParams
{
    float mizrab = 0.62f;   // plectrum hardness 0..1
    float jawari = 0.7f;    // 0 closed .. 1 open (more buzz)
    float meendCents = 500; // pitch-bend range (cents)
    float taraf = 0.55f;    // sympathetic level
    float chikari = 0.4f;
    float gourd = 0.65f;
    float gamak = 0.3f;     // mod-wheel gamak depth / andolan depth
    float decay = 6.0f;     // T60 seconds
    float pluckPos = 0.2f;
    float release = 1.5f;   // T60 after note-off
    float level = 0.8f;
};

class Sitar
{
public:
    static constexpr int kVoices = 12;
    static constexpr int kTaraf = 13;

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        for (auto& v : voices) { v.a.prepare (fs, 25.0); v.b.prepare (fs, 25.0); v.bh.halfRate = true; v.bh.prepare (fs * 0.5, 25.0); v.active = false; }
        for (auto& t : taraf) t.prepare (fs, 60.0);
        for (auto& c : chik) c.prepare (fs, 60.0);
        body.prepare (fs, { { 98, 9, 0.7f }, { 160, 12, 0.9f }, { 215, 13, 1.0f }, { 292, 15, 0.8f }, { 378, 16, 0.85f },
                            { 512, 18, 0.7f }, { 690, 20, 0.6f }, { 880, 22, 0.55f }, { 1120, 26, 0.5f }, { 1460, 28, 0.42f },
                            { 1900, 30, 0.36f }, { 2480, 32, 0.3f }, { 3250, 34, 0.24f }, { 4300, 38, 0.18f } });
        dc.prepare (fs);
        bodyLP.lowpass (fs, 7500, 0.7);
        // low power: the same gourd at half rate (its modes stop at 4.3 kHz)
        bodyH.prepare (fs * 0.5, { { 98, 9, 0.7f }, { 160, 12, 0.9f }, { 215, 13, 1.0f }, { 292, 15, 0.8f }, { 378, 16, 0.85f },
                                   { 512, 18, 0.7f }, { 690, 20, 0.6f }, { 880, 22, 0.55f }, { 1120, 26, 0.5f }, { 1460, 28, 0.42f },
                                   { 1900, 30, 0.36f }, { 2480, 32, 0.3f }, { 3250, 34, 0.24f }, { 4300, 38, 0.18f } });
        bodyLPH.lowpass (fs * 0.5, 7500, 0.7);
        tuningVersion = ~0u;
    }

    void setScale (const ActiveScale& sc, double saHz, unsigned version)
    {
        if (version == tuningVersion && saHz == sa) return;
        scale = sc; sa = saHz; tuningVersion = version; ++scaleStamp;
        // taraf: the scale's degrees ascending from the one below upper Sa, 13 strings
        double tarafSa = sa * 2.0;
        int idx = 0;
        tarafHz[idx++] = tarafSa * std::pow (2.0, (scale.cents[scale.n - 1] - 1200.0) / 1200.0);
        for (int oct = 0; idx < kTaraf; ++oct)
            for (int d = 0; d < scale.n && idx < kTaraf; ++d)
                tarafHz[idx++] = tarafSa * std::pow (2.0, (oct * 1200.0 + scale.cents[d]) / 1200.0);
        for (int i = 0; i < kTaraf; ++i) taraf[i].tune (tarafHz[i], 3.5, 0.55);
        // Tafel low power: which taraf strings matter most: sa, pa, the sa an octave up, ma, ga, the upper pa, re, then
        // dha, ni ... (the simplest just ratios first, both octaves of the taraf), then the rest in string order
        {
            static const double pref[] = { 0, 702, 1200, 498, 386, 1902, 204, 884, 1088, 1698, 1586, 316, 1018, 112, 814, 590 };
            int rank[kTaraf];
            for (int i = 0; i < kTaraf; ++i) rank[i] = 1000 + i;   // unranked: in string order after the ranked ones
            int next = 0;
            for (double want : pref)
            {
                int best = -1;
                double bd = 40.0;   // within 40 cents of the ideal ratio
                for (int i = 1; i < kTaraf; ++i)
                {
                    const double c = 1200.0 * std::log2 (tarafHz[i] / tarafSa);
                    const double d = std::fabs (c - want);
                    if (d < bd && rank[i] >= 1000) { bd = d; best = i; }
                }
                if (best >= 0) rank[best] = next++;
            }
            int order[kTaraf];
            for (int i = 0; i < kTaraf; ++i) order[i] = i;
            std::sort (order, order + kTaraf, [&] (int x, int y) { return rank[x] < rank[y]; });
            for (int r = 0; r < kTaraf; ++r) tarafRank[order[r]] = r;
        }
        chik[0].configure (sa * 2.0, 5, 0.06); chik[1].configure (sa * 4.0, 5, 0.06);
        chik[0].setJawari (60); chik[1].setJawari (50);
        for (auto& c : chik) { c.setLoss (4.0, 0.7, sa * 2.0); c.snapFreq(); }
        // retune held voices to the new scale
        for (auto& v : voices) if (v.active) v.retune = true;
    }

    void setParams (const SitarParams& p)
    {
        bool lossChanged = p.jawari != prm.jawari || p.decay != prm.decay || p.mizrab != prm.mizrab || p.release != prm.release;
        prm = p;
        if (lossChanged) for (auto& v : voices) if (v.active) applyLoss (v);
    }
    void setBend (float b) { bend = b; }              // -1..1
    // Tafel: voice limit and jawari contact length (CPU), per-finger pitch offsets (touch meend / glide)
    int maxVoices = kVoices;
    float contactScale = 1.0f;
    void setVoiceCents (int tag, float cents) { for (auto& v : voices) if (v.active && v.note == tag) v.touchCents = cents; }
    // play scale degree `degNote` (Steps mapping relative to saKey) as voice `tag` (a finger / sequencer step)
    void noteOnTag (int tag, int degNote, float vel, int saKey, int mapMode)
    {
        int oct = 0, w = 0;
        mapNote (scale, degNote, saKey, mapMode, w, oct);
        Voice* v = nullptr;
        for (int i = 0; i < kVoices; ++i) if (voices[i].active && voices[i].note == tag) { v = &voices[i]; break; }
        bool fresh = false;
        if (! v) for (int i = 0; i < maxVoices && i < kVoices; ++i) if (! voices[i].active) { v = &voices[i]; fresh = true; break; }
        if (! v)
        {
            Voice* best = nullptr;
            for (int i = 0; i < maxVoices && i < kVoices; ++i) if (! voices[i].held && (! best || voices[i].age > best->age)) best = &voices[i];
            if (! best) for (int i = 0; i < maxVoices && i < kVoices; ++i) if (! best || voices[i].age > best->age) best = &voices[i];
            v = best; fresh = true;
        }
        startVoice (*v, tag, w, oct, vel, fresh);
    }
    double degreeHz (int degNote, int saKey) const { int oct = 0, w = 0; mapNote (scale, degNote, saKey, mapSteps, w, oct); return noteHz (w, oct); }
    int scaleSize() const { return scale.n; }
    const ActiveScale& activeScale() const { return scale; }
    int voiceSwara (int i) const { return voices[i].active ? voices[i].swara : -1; }
    float voiceLevel (int i) const { return voices[i].active ? std::min (1.0f, std::sqrt (voices[i].a.level()) * 30.0f) : 0.0f; }
    float tarafLevel (int i) const { return tarafEnv[i]; }
    void setModWheel (float m) { modWheel = m; }
    void setChannelPressure (float p) { chanPress = p; }

    void noteOn (int note, float vel, int saKey, int mapMode)
    {
        int oct = 0, w = 0;
        mapNote (scale, note, saKey, mapMode, w, oct);   // quantise / step into the active scale
        Voice* v = nullptr;
        for (auto& x : voices) if (x.active && x.note == note) { v = &x; break; }   // re-pluck same string
        bool fresh = false;
        if (! v) for (auto& x : voices) if (! x.active) { v = &x; fresh = true; break; }
        if (! v)
        {   // steal the oldest released voice, else the oldest
            Voice* best = nullptr;
            for (auto& x : voices) if (! x.held && (! best || x.age > best->age)) best = &x;
            if (! best) for (auto& x : voices) if (! best || x.age > best->age) best = &x;
            v = best; fresh = true;
        }
        startVoice (*v, note, w, oct, vel, fresh);
    }

    struct Voice;
    void startVoice (Voice& vr, int note, int w, int oct, float vel, bool fresh)
    {
        Voice* v = &vr;
        v->note = note; v->swara = w; v->oct = oct; v->held = true; v->active = true; v->age = 0;
        v->vel = vel; v->polyAT = 0; v->touchCents = 0;
        double f = noteHz (w, oct);
        if (fresh)
        {
            v->a.reset(); v->b.reset(); v->bh.reset();
            v->a.configure (f, prm.meendCents + 720, 0.10 * contactScale);   // headroom for meend + gamak toward next swara
            v->b.configure (f * std::pow (2.0, 0.6 / 1200.0), prm.meendCents + 720, 0.0);
            v->bh.configure (f * std::pow (2.0, 0.6 / 1200.0), prm.meendCents + 720, 0.0);
            v->baseHz = f;
            v->a.setFreq (f); v->a.snapFreq(); v->b.setFreq (f); v->b.snapFreq(); v->bh.setFreq (f); v->bh.snapFreq();
            v->bhPrev = 0;
            v->lfo = 0;
        }
        v->baseHz = f;
        applyLoss (*v);
        v->a.damp (1.0f); v->b.damp (1.0f); v->bh.damp (1.0f);
        // mizrab: wire plectrum. harder + faster = narrower pulse; da / ra strokes alternate polarity
        stroke = -stroke;
        float hard = 0.35f + 0.65f * prm.mizrab;
        float widthMs = (0.9f - 0.65f * hard) * (1.25f - 0.5f * vel);
        float amp = 0.32f * (0.25f + 0.75f * vel) * float (stroke);
        v->a.pluck (amp, float (widthMs * 0.001 * fs), prm.pluckPos, 0.08f * hard, rng);
        v->b.pluck (amp * 0.35f, float (widthMs * 0.0013 * fs), prm.pluckPos * 1.1f, 0.0f, rng);
        v->bh.pluck (amp * 0.35f, float (widthMs * 0.0013 * fs * 0.5), prm.pluckPos * 1.1f, 0.0f, rng);
        activity[w] = 1.0f;
    }

    void noteOff (int note)
    {
        for (auto& v : voices)
            if (v.active && v.note == note && v.held)
            {
                v.held = false;
                applyLoss (v);
            }
    }
    void polyPressure (int note, float p) { for (auto& v : voices) if (v.active && v.note == note) v.polyAT = p; }

    void chikariStrike (float vel)
    {
        float amp = 0.18f * (0.3f + 0.7f * vel);
        chik[0].pluck (amp, float (0.0004 * fs), 0.25f, 0.05f, rng);
        chik[1].pluck (amp * 0.8f, float (0.0003 * fs), 0.25f, 0.05f, rng);
        chikFlash = 1.0f;
        chikAwake = 44100 * 3;
    }

    void allOff() { for (auto& v : voices) { v.active = false; v.held = false; } }

    // render one sample, stereo
    inline void tick (float& outL, float& outR)
    {
        if ((ctl++ & 15) == 0) control();
        float bridge = 0, dirL = 0, dirR = 0;
        for (auto& v : voices)
        {
            if (! v.active) continue;
            float s = v.a.tick() + v.b.tick();
            bridge += s;
            float pan = v.pan;
            dirL += s * (1.0f - pan); dirR += s * (1.0f + pan);
        }
        float chs = chik[0].tick (bridge * 0.01f) + chik[1].tick (bridge * 0.008f);
        float chikOut = chs * prm.chikari * 1.6f;
        // taraf driven by the bridge (all strings share it)
        float drive = (bridge + chs * 0.5f) * 0.012f + extDrive;
        float tl = 0, tr = 0, tsum = 0, gsum = 0;
        for (int i = 0; i < kTaraf; ++i)
        {
            // Tafel overload guard: strings beyond tarafActive fade out (~50 ms) and then sleep
            const float tgt = i < tarafActive ? 1.0f : 0.0f;
            if (tarafG[i] != tgt) tarafG[i] = tgt > tarafG[i] ? std::min (1.0f, tarafG[i] + 1.0f / 2048.0f) : std::max (0.0f, tarafG[i] - 1.0f / 2048.0f);
            if (tarafG[i] <= 0.0f || ! tarafAwake[i]) { tarafEnv[i] *= 0.9995f; continue; }
            float y = taraf[i].tick (drive) * tarafG[i];
            tarafEnv[i] = tarafEnv[i] * 0.9995f + 0.0005f * std::fabs (y) * 40.0f;
            tsum += y;
            gsum += tarafG[i];
            if (i & 1) tr += y; else tl += y;
        }
        tarafFeedback = tsum;
        // Tafel: when the overload guard thins the taraf (13 -> 4 strings), the ones left ring louder so the
        // sympathetic shimmer keeps its level (sqrt: the strings ring roughly incoherently)
        const float tcomp = gsum > 0.5f ? std::sqrt (float (kTaraf) / gsum) : 1.0f;
        tl *= tcomp; tr *= tcomp;
        float tg = prm.taraf * prm.taraf * 1.6f;
        float force = bridge + chikOut * 0.5f + tsum * tg * 0.3f;
        float b = bodyLP.tick (body.tick (force)) * 0.9f;
        float mixB = prm.gourd;
        float dry = 1.0f - 0.6f * mixB;
        float l = dry * (dirL * 0.5f + chikOut * 0.45f) + mixB * b + tg * tl * 0.9f;
        float r = dry * (dirR * 0.5f + chikOut * 0.55f) + mixB * b + tg * tr * 0.9f;
        float m = dc.tick (0.5f * (l + r));
        float side = 0.5f * (l - r);
        outL = (m + side) * prm.level * 5.2f;
        outR = (m - side) * prm.level * 5.2f;
    }

    // ---- Tafel low power ------------------------------------------------------------------------------------
    // The whole sitar is feed-forward (voices -> chikari -> taraf -> body), so in low power every string renders
    // a run of samples on its own (ContactString::runLite / SympString::runLite) instead of all of them
    // interleaved per sample. Only the liteTaraf most important taraf strings ring (louder, so the shimmer keeps
    // its level), the chikari sleeps until it is struck (its sympathetic hum alone is inaudible), the second
    // polarisation of each voice and the gourd run at half rate, pitch / wake / ageing every 32 samples.
    // Measured (host/costbench 3): 42 us vs 105 us a block; the mix stays within ~0.5 dB per octave band.
    bool lite = false;
    void setLite (bool l)
    {
        if (l == lite) return;
        if (l && chikRinging()) chikAwake = kSub;   // a ringing chikari rings out
        lite = l;
        for (auto& v : voices) { v.a.ldTol = l ? 1e-3 : 0; v.bh.ldTol = 1e-3; }
        for (auto& c : chik) c.ldTol = l ? 1e-3 : 0;
    }
    bool chikRinging() const { return chik[0].level() > 1e-6f || chik[1].level() > 1e-6f; }
    int liteTaraf = 7;
    int tarafRank[kTaraf] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
    int ctlLite = 0;
    int chikAwake = 0;   // samples the chikari keeps running after a strike (low power)
    static constexpr int kSub = 16;   // (32-sample runs cost more time on the Mac: high strings then read back what the same run wrote)
    void renderLite (float* outL, float* outR, int n)   // n <= kSub
    {
        if (ctlLite <= 0) { control (2); ctlLite += 32; }   // pitch / wake / ageing every 32 samples
        ctlLite -= n;
        float bridge[kSub] = {}, dirL[kSub] = {}, dirR[kSub] = {}, ta[kSub], tb[kSub];
        for (auto& v : voices)
        {
            if (! v.active) continue;
            v.a.runLite (ta, nullptr, n);
            // the second polarisation (0.35 of the level, no barrier of its own) runs at half rate, linearly
            // interpolated back up: its highs sit far below the main string's
            {
                float hb[kSub / 2];
                const int nh = n / 2;
                v.bh.runLite (hb, nullptr, nh);
                float pv = v.bhPrev;
                for (int k = 0; k < nh; ++k) { tb[2 * k] = 0.5f * (pv + hb[k]); tb[2 * k + 1] = hb[k]; pv = hb[k]; }
                if (n & 1) tb[n - 1] = pv;
                v.bhPrev = pv;
            }
            const float pl = 1.0f - v.pan, pr = 1.0f + v.pan;
            for (int i = 0; i < n; ++i)
            {
                const float x = ta[i] + tb[i];
                bridge[i] += x; dirL[i] += x * pl; dirR[i] += x * pr;
            }
        }
        float chs[kSub] = {};
        if (chikAwake > 0)
        {
            float c0[kSub], c1[kSub];
            for (int i = 0; i < n; ++i) { c0[i] = bridge[i] * 0.01f; c1[i] = bridge[i] * 0.008f; }
            chik[0].runLite (ta, c0, n);
            chik[1].runLite (tb, c1, n);
            for (int i = 0; i < n; ++i) chs[i] = ta[i] + tb[i];
            chikAwake -= n;
            if (chikAwake <= 0 && chikRinging()) chikAwake = kSub;   // ring out (to -60 dB; the bridge's own drive alone stays far below)
        }
        const float chg = prm.chikari * 1.6f;
        float drive[kSub], tl[kSub] = {}, tr[kSub] = {}, tsum[kSub] = {};
        for (int i = 0; i < n; ++i) drive[i] = (bridge[i] + chs[i] * 0.5f) * 0.012f + extDrive;
        const int active = std::min (tarafActive, liteTaraf);
        float gsum = 0;
        for (int t = 0; t < kTaraf; ++t)
        {
            const float tgt = tarafRank[t] < active ? 1.0f : 0.0f;
            const float g0 = tarafG[t];
            float g1 = g0;
            if (g0 != tgt) g1 = tgt > g0 ? std::min (1.0f, g0 + float (n) / 2048.0f) : std::max (0.0f, g0 - float (n) / 2048.0f);
            tarafG[t] = g1;
            if ((g0 <= 0.0f && g1 <= 0.0f) || ! tarafAwake[t]) { tarafEnv[t] = tarafEnv[t] > 1e-12f ? tarafEnv[t] * kEnvSub : 0.0f; continue; }
            taraf[t].runLite (drive, (tarafRank[t] & 1) ? tr : tl, n, g0, g1, tarafEnv[t], n == kSub ? kEnvSub : std::pow (0.9995f, float (n)));
            gsum += g1;
        }
        for (int i = 0; i < n; ++i) tsum[i] = tl[i] + tr[i];
        const float tcomp = gsum > 0.5f ? std::sqrt (float (kTaraf) / gsum) : 1.0f;
        const float tg = prm.taraf * prm.taraf * 1.6f;
        const float mixB = prm.gourd, dry = 1.0f - 0.6f * mixB, lev = prm.level * 5.2f;
        float bo[kSub];
        {
            float pv = bodyPrev;
            int i = 0;
            for (; i + 1 < n; i += 2)
            {
                const float f0 = bridge[i] + chs[i] * chg * 0.5f + tsum[i] * tg * 0.3f;
                const float f1 = bridge[i + 1] + chs[i + 1] * chg * 0.5f + tsum[i + 1] * tg * 0.3f;
                const float y = bodyLPH.tick (bodyH.tick (0.5f * (f0 + f1))) * 0.9f;
                bo[i] = 0.5f * (pv + y); bo[i + 1] = y; pv = y;
            }
            if (i < n) bo[i] = pv;
            bodyPrev = pv;
        }
        for (int i = 0; i < n; ++i)
        {
            const float chikOut = chs[i] * chg;
            const float b = bo[i];
            // fewer, louder taraf strings panned 30 degrees in from hard left / right (equal power): about the stereo
            // image and level of all 13 hard panned
            const float tL = 0.866f * tl[i] + 0.5f * tr[i], tR = 0.5f * tl[i] + 0.866f * tr[i];
            const float l = dry * (dirL[i] * 0.5f + chikOut * 0.45f) + mixB * b + tg * tL * tcomp * 0.9f;
            const float r = dry * (dirR[i] * 0.5f + chikOut * 0.55f) + mixB * b + tg * tR * tcomp * 0.9f;
            const float m = dc.tick (0.5f * (l + r));
            const float side = 0.5f * (l - r);
            outL[i] = (m + side) * lev;
            outR[i] = (m - side) * lev;
        }
    }
    static constexpr float kEnvSub = 0.992027f;   // 0.9995^16

    float activity[ActiveScale::kMax] {};   // per scale degree
    float chikFlash = 0;
    float extDrive = 0;     // Tantri Akasha FX: the input sounding the taraf (sympathetic strings)
    float tarafEnv[kTaraf] {};
    int tarafActive = kTaraf;
    bool tarafAwake[kTaraf] = { true, true, true, true, true, true, true, true, true, true, true, true, true };                 // Tafel: how many taraf strings run (overload guard)
    float tarafG[kTaraf] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    double tarafHz[kTaraf] {};

private:
public:
    struct Voice
    {
        float touchCents = 0;
        ContactString a, b, bh;   // bh: b at half rate (low power)
        float bhPrev = 0;
        int note = -1, swara = 0, oct = 0, age = 0;
        bool active = false, held = false, retune = false;
        float vel = 0, polyAT = 0, pan = 0;
        double baseHz = 100, lfo = 0;
        int cSwara = -1; unsigned cStamp = 0, wakeMask = 0;   // control() caches
        double cLog2Next = 0, cCents = 1e30, cBase = 0, cF = 100, wakeF = -1;
    };

    double noteHz (int d, int oct) const { return sa * std::pow (2.0, degreeCents (scale, d, oct) / 1200.0); }

    void applyLoss (Voice& v)
    {
        double t60 = v.held ? prm.decay * std::pow (v.baseHz / 140.0, -0.35) : std::min<double> (prm.release, prm.decay);
        double bright = 0.55 + 0.4 * prm.mizrab;
        v.a.setLoss (t60, bright, v.baseHz);
        v.b.setLoss (t60 * 0.8, bright * 0.8, v.baseHz);
        v.bh.setLoss (t60 * 0.8, bright * 0.8, v.baseHz);
        // jawari: open = small curvature (string grazes the bridge over a longer stretch)
        double c = 0.0045 * std::pow (0.3, prm.jawari);
        v.a.setContact (c, 0.0);
        double jd = 45.0 * std::pow (prm.jawari, 1.5);
        v.a.setJawari (jd);
        v.b.setJawari (jd * 0.45);
        v.bh.setJawari (jd * 0.45);
    }

    // every 16 samples: pitch (meend, poly AT meend, gamak, andolan), panning, voice ageing
    void control (int periods = 1)   // periods: how many 16-sample control periods this call stands for
    {
        const double dt = 16.0 * periods / fs;
        int count = 0;
        // which sympathetic strings need to run this control period
        for (int t = 0; t < kTaraf; ++t) tarafAwake[t] = tarafEnv[t] > 2.0e-4f || tarafG[t] < 1.0f && tarafG[t] > 0.0f;
        const int liteActive = lite ? std::min (tarafActive, liteTaraf) : kTaraf;
        for (auto& v : voices)
        {
            if (! v.active) continue;
            ++count;
            v.age += periods;
            if (v.retune) { v.swara = std::min (v.swara, scale.n - 1); v.baseHz = noteHz (v.swara, v.oct); applyLoss (v); v.retune = false; }
            // Tafel: the meend target, the pitch and the taraf strings it wakes are cached per voice and only
            // recomputed when their inputs change (same arithmetic, so the same values)
            if (v.cSwara != v.swara || v.cStamp != scaleStamp)
            {
                v.cSwara = v.swara; v.cStamp = scaleStamp;
                const double nextR = std::pow (2.0, stepUpCents (scale, v.swara) / 1200.0);   // meend target: next scale degree
                v.cLog2Next = std::log2 (nextR);
                v.cCents = 1e30; v.wakeF = -1;
            }
            double cents = bend * prm.meendCents + std::min (double (v.touchCents), double (prm.meendCents) + 700.0);
            double atAmt = std::max<double> (v.polyAT, chanPress);
            cents += atAmt * 1200.0 * v.cLog2Next;              // pressure pulls to the next swara
            double gamakRate = 5.5, depth = 0;
            if (modWheel > 0.001f) depth = modWheel * prm.gamak * 1200.0 * v.cLog2Next * 0.5;
            if (scale.andolan[v.swara]) { gamakRate = 0.7; depth = std::max (depth, 18.0 * prm.gamak * 2.0); }
            v.lfo += dt * gamakRate * 2 * kPi;
            if (depth > 0) cents += depth * 0.5 * (1.0 - std::cos (v.lfo));   // gamak oscillates upward like a pulled string
            if (cents != v.cCents || v.baseHz != v.cBase) { v.cCents = cents; v.cBase = v.baseHz; v.cF = v.baseHz * std::pow (2.0, cents / 1200.0); }
            const double f = v.cF;
            v.a.setFreq (f);
            if (lite) v.bh.setFreq (f * std::pow (2.0, 0.6 / 1200.0));
            else v.b.setFreq (f * std::pow (2.0, 0.6 / 1200.0));
            v.pan = float (std::clamp ((v.oct * 1200 + scale.cents[v.swara] - 600) / 4000.0, -0.35, 0.35));
            float lev = v.a.level();
            if (f != v.wakeF)
            {
                v.wakeF = f; v.wakeMask = 0;
                for (int t = 0; t < kTaraf; ++t)
                {
                    const double r = f > tarafHz[t] ? f / tarafHz[t] : tarafHz[t] / f;
                    const double nr = std::round (r);
                    if (nr <= 8.0 && std::fabs (r - nr) < 0.03 * nr) v.wakeMask |= 1u << t;
                }
            }
            if (v.wakeMask)
                for (int t = 0; t < kTaraf; ++t)
                    if (((v.wakeMask >> t) & 1u) && tarafRank[t] < liteActive) tarafAwake[t] = true;
            if (! v.held && lev < 1e-7f && v.age > 200) v.active = false;
            if (v.held && lev < 1e-11f && v.age > 4000) v.active = false;
            activity[v.swara] = std::max (activity[v.swara], std::min (1.0f, std::sqrt (lev) * 30.0f));
        }
        voiceCount = count;
    }

public:
    int voiceCount = 0;
    void touchMem() const
    {
        for (auto& v : voices) { v.a.touchMem(); v.b.touchMem(); v.bh.touchMem(); }
        for (auto& t : taraf) t.touchMem();
        for (auto& c : chik) c.touchMem();
        touchBytes (this, sizeof (*this));
    }

private:
    double fs = 48000, sa = 138.59;
    std::array<Voice, kVoices> voices;
    std::array<SympString, kTaraf> taraf;
    std::array<ContactString, 2> chik;
    ModalBody body, bodyH;   // bodyH: half rate (low power)
    Biquad bodyLP, bodyLPH;
    float bodyPrev = 0;
    DcBlock dc;
    ActiveScale scale = makeScale (0, parseRaga (kRagas[0].spec));
    unsigned tuningVersion = ~0u, scaleStamp = 1;
    SitarParams prm;
    Rng rng;
    float bend = 0, modWheel = 0, chanPress = 0, tarafFeedback = 0;
    int stroke = 1;
    unsigned ctl = 0;
};
} // namespace tantri
