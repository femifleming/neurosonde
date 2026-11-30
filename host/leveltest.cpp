// Level check: one note (MIDI 60, velocity 0.8) per app, Quell + Glue off, master peak over 2 s, at quality
// 1 / 0.75 / 0.5 (via the master quality cap). Also every factory preset at quality 1 (peak + clip check).
// PASS when the default peak is 0.25..0.7 and the quality steps stay within +-1.5 dB of quality 1.
//   host/out/leveltest [id ...] [--presets]
#include "../jni/core/Engine.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
using namespace tf;

static void ev(Engine& e, int mod, int type, int a, float x, float y)
{ Event v {}; v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.x = x; v.y = y; v.z = 0.5f; e.post(v); }

static float gRms = 0; // rms of the whole 2 s of the latest notePeak
static float notePeak(Engine& e, Module* m, int id, float q, float note = 60, float vel = 0.8f)
{
    float buf[1024];
    e.mprm[MP_QCAP].store(q);
    e.quality.store(1.0f);
    ev(e, id, EV_ALL_OFF, 0, 0, 0);
    e.setPower(id, false);
    for (int i = 0; i < 40; ++i) e.renderOffline(buf, 512);   // power-off resets the app
    e.setPower(id, true);
    for (int i = 0; i < 10; ++i) e.renderOffline(buf, 512);
    ev(e, id, EV_NOTE_ON, 7, note, vel);
    float pk = 0;
    double sum = 0;
    int cnt = 0;
    const int nb = 44100 * 2 / 512;
    for (int b = 0; b < nb; ++b)
    {
        e.renderOffline(buf, 512);
        for (int i = 0; i < 1024; ++i) pk = std::max(pk, std::fabs(buf[i]));
        for (int i = 0; i < 1024; ++i) sum += buf[i] * buf[i];
        cnt += 1024;
    }
    gRms = (float)std::sqrt(sum / std::max(1, cnt));
    ev(e, id, EV_NOTE_OFF, 7, 0, 0);
    return pk;
}

// minimal preset reader: {"params": {"name": value, ...}}
static void applyPreset(Module* m, const std::string& path)
{
    std::ifstream f(path);
    std::stringstream ss;
    ss << f.rdbuf();
    std::string s = ss.str();
    int np = 0;
    const ParamSpec* ps = m->specs(np);
    for (int i = 0; i < np; ++i) m->prm[i].store(ps[i].def);
    size_t p = s.find("\"params\"");
    if (p == std::string::npos) return;
    p = s.find('{', p);   // start inside the params object (else the first key is read as junk)
    if (p == std::string::npos) return;
    while ((p = s.find('"', p + 1)) != std::string::npos)
    {
        size_t q = s.find('"', p + 1);
        if (q == std::string::npos) break;
        std::string key = s.substr(p + 1, q - p - 1);
        size_t c = s.find(':', q);
        if (c == std::string::npos) break;
        const float v = (float)std::atof(s.c_str() + c + 1);
        for (int i = 0; i < np; ++i) if (key == ps[i].name) m->prm[i].store(v);
        p = c;
    }
}

int main(int argc, char** argv)
{
    std::vector<int> ids;
    std::vector<std::string> over;   // name=value overrides (debugging)
    bool presets = false;
    for (int i = 1; i < argc; ++i)
    {
        if (!std::strcmp(argv[i], "--presets")) presets = true;
        else if (std::strchr(argv[i], '=')) over.push_back(argv[i]);
        else ids.push_back(std::atoi(argv[i]));
    }
    if (ids.empty()) ids = { M_PARTIALS, M_TANTRI, M_ONEIRO, M_OBLIQ };
    Engine& e = Engine::get();
    e.start(512);
    e.mprm[MP_THREADS].store(1);
    e.mprm[MP_QUELL_ON].store(0);
    e.mprm[MP_GLUE_ON].store(0);
    e.mprm[MP_TAP_MONITOR].store(0);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, false);
    int fails = 0;
    for (int id : ids)
    {
        Module* m = e.module(id);
        if (!m) { printf("[%2d] not built\n", id); continue; }
        int np = 0;
        const ParamSpec* ps = m->specs(np);
        for (int i = 0; i < np; ++i) m->prm[i].store(ps[i].def);
        for (auto& o : over) { auto q = o.find('='); for (int i = 0; i < np; ++i) if (o.substr(0, q) == ps[i].name) m->prm[i].store((float)std::atof(o.c_str() + q + 1)); }
        // four notes per quality (the peak depends on phase alignment): mean peak, mean note rms
        float P[3] = {}, Rm[3] = {};
        const bool same = getenv("SAMEQ") != nullptr;
        const float qs[3] = { 1.0f, same ? 1.0f : 0.75f, same ? 1.0f : 0.5f };
        // interleaved (q1, q.75, q.5, q1, ...) so slow drift (swarm, lfos) spreads evenly over the three
        for (int rep = 0; rep < 4; ++rep)
            for (int k = 0; k < 3; ++k) { P[k] += notePeak(e, m, id, qs[k]) / 4; Rm[k] += gRms / 4; }
        const float d75 = 20 * std::log10(Rm[1] / Rm[0]), d5 = 20 * std::log10(Rm[2] / Rm[0]);
        const bool ok = P[0] >= 0.25f && P[0] <= 0.7f && std::fabs(d75) <= 1.5f && std::fabs(d5) <= 1.5f;
        if (!ok) ++fails;
        printf("[%2d] %-12s peak q1 %.3f  q.75 %.3f  q.5 %.3f   note rms q1 %.4f  q.75 %+.1f dB  q.5 %+.1f dB  %s\n", id, m->name(),
               P[0], P[1], P[2], Rm[0], d75, d5, ok ? "PASS" : "FAIL");
        if (presets)
        {
            const std::string dir = "assets/presets/" + std::to_string(id);
            DIR* d = opendir(dir.c_str());
            if (!d) continue;
            int n = 0, loud = 0;
            float lo = 9, hi = 0;
            std::string loName, hiName;
            while (dirent* de = readdir(d))
            {
                std::string f = de->d_name;
                if (f.size() < 6 || f.substr(f.size() - 5) != ".json") continue;
                applyPreset(m, dir + "/" + f);
                const float pk = notePeak(e, m, id, 1.0f);
                ++n;
                if (pk > 0.95f) { ++loud; printf("      LOUD %.3f  %s\n", pk, f.c_str()); }
                if (getenv("ALLP")) printf("      %.3f  %s\n", pk, f.c_str());
                if (pk < lo) { lo = pk; loName = f; }
                if (pk > hi) { hi = pk; hiName = f; }
            }
            closedir(d);
            if (loud) ++fails;
            printf("      %d presets: quietest %.3f (%s), loudest %.3f (%s)%s\n", n, lo, loName.c_str(), hi, hiName.c_str(), loud ? "  CLIPS" : "");
            for (int i = 0; i < np; ++i) m->prm[i].store(ps[i].def);
        }
    }
    return fails ? 1 : 0;
}
