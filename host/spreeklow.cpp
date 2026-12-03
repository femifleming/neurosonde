// Spreekbuis low power vs full quality: the same sentence (source keyb) spoken in each setting, then the loudness
// (rms, peak) and the long-term spectrum in octave bands compared. Also built against the old code (no lowpower param)
// to compare with what it was.
//   SPREEK_ROOT=<dir with data/> host/out/spreeklow [lowpower=0|1 ...]
// PASS when the rms is within 1.5 dB of full quality and every octave band up to 8 kHz within 3 dB.
#include "../jni/core/Engine.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
using namespace tf;

struct Bp   // RBJ band-pass (constant 0 dB peak)
{
    float b0, b2, a1, a2, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    Bp(float f, float q) { const float w = 6.2831853f * f / 44100.0f, al = std::sin(w) / (2 * q), a0 = 1 + al; b0 = al / a0; b2 = -al / a0; a1 = -2 * std::cos(w) / a0; a2 = (1 - al) / a0; }
    float tick(float x) { const float y = b0 * x + b2 * x2 - a1 * y1 - a2 * y2; x2 = x1; x1 = x; y2 = y1; y1 = y; return y; }
};

static const float kBands[] = { 125, 250, 500, 1000, 2000, 4000, 8000, 12000 };
constexpr int NB = 8;
struct Result { double rms = 0, peak = 0, band[NB] = {}; };

int main(int argc, char** argv)
{
    const char* root = std::getenv("SPREEK_ROOT");
    if (!root) { std::printf("set SPREEK_ROOT\n"); return 1; }
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    e.mprm[MP_GLUE_ON].store(0);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_SPREEK);
    e.route[M_TAP][M_SPREEK].store(0.0f);
    Module* m = e.module(M_SPREEK);
    int np = 0; const ParamSpec* ps = m->specs(np);
    auto set = [&](const std::string& name, float v) { for (int i = 0; i < np; ++i) if (name == ps[i].name) { m->prm[i].store(v); return true; } return false; };
    auto defaults = [&] { for (int i = 0; i < np; ++i) m->prm[i].store(ps[i].def); };
    float buf[1024];
    auto blocks = [&](int n, bool sleep) { for (int b = 0; b < n; ++b) { e.renderOffline(buf, 512); if (sleep) std::this_thread::sleep_for(std::chrono::microseconds(200)); } };
    // wait for the dictionaries (bank state >= 1 means the planner is up)
    for (int t = 0; t < 400 && m->st[16].load() < 1.0f; ++t) blocks(10, true);
    { FILE* f = std::fopen((std::string(root) + "/keyb.txt").c_str(), "w"); std::fputs("goedemorgen, hoe gaat het met u vandaag? de zon schijnt in Amsterdam.", f); std::fclose(f); }

    struct Case { const char* name; std::vector<std::pair<std::string, float>> p; bool vowelTouch, bank = false; int zone = 0; };   // vowelTouch: a touch on zone 0 (the chart) or 1 (the g pad)
    std::vector<Case> cases = {
        { "default", {}, false },
        { "dry (space 0, reverb 0)", { { "space", 0 }, { "revmix", 0 } }, false },
        { "female, echo, crush", { { "voice", 1 }, { "dlymix", 0.4f }, { "bits", 8 } }, false },
        { "vocoder (saw)", { { "engine", 1 } }, false },
        { "classic poly 3 major", { { "poly", 3 }, { "chord", 4 } }, false },
        { "klinker touched", { { "spraak_on", 0 } }, true },
        { "les loop + whispers", { { "spraak_on", 0 }, { "loop_on", 1 }, { "loop_gap", 1 } }, false, true },
        { "wolk", { { "spraak_on", 0 }, { "cloud_on", 1 }, { "cloud_density", 20 }, { "cloud_whisper", 0 } }, false, true },
        { "wolk, all whispered", { { "spraak_on", 0 }, { "cloud_on", 1 }, { "cloud_density", 20 }, { "cloud_whisper", 1 } }, false, true },
        { "vocoder (noise carrier)", { { "engine", 1 }, { "carrier", 2 } }, false },
        { "klinker breath", { { "spraak_on", 0 }, { "vowel_noise", 0.8f } }, true },
        { "g hard (pad touched)", { { "spraak_on", 0 }, { "g_on", 1 } }, true, false, 1 },
        { "g soft, voiced", { { "spraak_on", 0 }, { "g_on", 1 }, { "g_voice", 1 } }, true, false, 1 },
    };
    std::vector<std::string> over;
    for (int a = 1; a < argc; ++a) over.push_back(argv[a]);
    int fails = 0;
    for (auto& c : cases)
    {
        Result r[2];
        if (c.bank)
        {
            // the lesson's words are spoken into the bank first (a background thread): wait for it
            for (int t = 0; t < 3000 && m->st[16].load() < 3.0f; ++t) blocks(10, true);
            if (m->st[16].load() < 3.0f) { std::printf("%-26s bank not ready, skipped\n", c.name); continue; }
        }
        for (int lp = 0; lp < 2; ++lp)
        {
            defaults();
            set("lowpower", (float)lp);
            for (auto& kv : c.p) set(kv.first, kv.second);
            set("source", 2); set("trig", 1);   // keyb, spoken on the command
            for (auto& o : over) { auto q = o.find('='); set(o.substr(0, q), (float)std::atof(o.c_str() + q + 1)); }
            Event st {}; st.module = M_SPREEK; st.type = EV_CMD; st.a = 6; e.post(st);   // stil
            blocks(400, false);                                                           // let every tail die
            if (c.bank) {}
            else if (c.vowelTouch) { Event v {}; v.module = M_SPREEK; v.type = EV_TOUCH; v.a = c.zone; v.b = 0; v.x = 0.3f; v.y = 0.7f; v.z = 0.8f; e.post(v); }
            else { Event k {}; k.module = M_SPREEK; k.type = EV_CMD; k.a = 2; k.x = 1; e.post(k); }   // keyb: say it now
            std::vector<Bp> bp;
            for (int b = 0; b < NB; ++b) bp.emplace_back(kBands[b], 1.4f);
            double ss = 0, pk = 0, bs[NB] = {};
            long cnt = 0;
            const int nb = 44100 * 5 / 512;
            for (int b = 0; b < nb; ++b)
            {
                e.renderOffline(buf, 512);
                if (b < 60) std::this_thread::sleep_for(std::chrono::microseconds(300));   // the planner's turn
                for (int i = 0; i < 512; ++i)
                {
                    const float x = 0.5f * (buf[2 * i] + buf[2 * i + 1]);
                    ss += x * x; pk = std::max(pk, (double)std::fabs(buf[2 * i])); pk = std::max(pk, (double)std::fabs(buf[2 * i + 1]));
                    for (int k = 0; k < NB; ++k) { const float y = bp[(size_t)k].tick(x); bs[k] += y * y; }
                    ++cnt;
                }
                if (c.vowelTouch && b == nb / 2) { Event v {}; v.module = M_SPREEK; v.type = EV_TOUCH; v.a = c.zone; v.b = 2; e.post(v); }
            }
            r[lp].rms = std::sqrt(ss / cnt); r[lp].peak = pk;
            for (int k = 0; k < NB; ++k) r[lp].band[k] = std::sqrt(bs[k] / cnt);
        }
        auto db = [](double a, double b) { return 20.0 * std::log10((a + 1e-9) / (b + 1e-9)); };
        const double drms = db(r[1].rms, r[0].rms);
        bool ok = std::fabs(drms) <= 1.5 && r[0].rms > 1e-4;
        std::printf("%-26s full: rms %.4f peak %.3f | low power: rms %.4f (%+.2f dB) peak %.3f | bands low-full dB:", c.name, r[0].rms, r[0].peak, r[1].rms, drms, r[1].peak);
        for (int k = 0; k < NB; ++k)
        {
            const double d = db(r[1].band[k], r[0].band[k]);
            std::printf(" %g:%+.1f", kBands[k] >= 1000 ? kBands[k] / 1000 : kBands[k], d);
            if (kBands[k] <= 8000 && std::fabs(d) > 3.0) ok = false;
        }
        // the bank layers are random (grains, the loop's place in its cycle): the old code differs by 2 dB between two
        // identical runs there, so they are shown, not judged
        std::printf("  %s\n", c.bank ? "(random: shown only)" : ok ? "PASS" : "FAIL");
        if (!ok && !c.bank) ++fails;
    }
    std::remove((std::string(root) + "/keyb.txt").c_str());
    return fails ? 1 : 0;
}
