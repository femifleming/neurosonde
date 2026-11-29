// Neurosonde's weather on the host (needs the network): a typed place, now + forecast, a weather source mapped onto a
// control (its offset shows in the module's state), and NOAA Weather Radio as what the network hears.
#include "../jni/core/Engine.h"
#include "../jni/mods/NeuroRadio.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
using namespace tf;
static int idx(Module* m, const char* name) { int n = 0; const ParamSpec* s = m->specs(n); for (int i = 0; i < n; ++i) if (!std::strcmp(s[i].name, name)) return i; return -1; }

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_NEURO);
    Module* m = e.module(M_NEURO);
    auto& hub = NeuroRadio::get();
    float buf[1024];
    auto run = [&](double sec, double* pk) { for (int b = 0; b < sec * 44100 / 512; ++b) { e.renderOffline(buf, 512); if (pk) *pk = std::max(*pk, (double)m->st[200].load()); std::this_thread::sleep_for(std::chrono::microseconds(11000)); } };
    hub.pageOpen.store(2);
    hub.call("geocode", "{\"q\": \"Amsterdam\"}");
    std::string gr;
    for (int i = 0; i < 40; ++i) { run(0.5, nullptr); gr = hub.call("georesults", "{}"); if (gr.find("places") != std::string::npos || gr.find("nothing") != std::string::npos) break; }
    std::printf("geocode: %.200s\n", gr.c_str());
    hub.call("place", "{\"i\": 0}");
    std::string ws;
    for (int i = 0; i < 60; ++i) { run(0.5, nullptr); ws = hub.call("wxstate", "{}"); if (ws.find("\"for\": \"Amsterdam") != std::string::npos && ws.find("\"short\"") != std::string::npos) break; }
    std::printf("wxstate: %.400s\n", ws.c_str());
    const bool okNow = ws.find("\"for\": \"Amsterdam") != std::string::npos && ws.find("\"now\"") != std::string::npos;
    // the most-moved source onto "bright", depth 1
    int best = -1; float bv = 0;
    for (int i = 0; i < ns::weather::kNumModSources; ++i) if (std::fabs(hub.weatherValue(i)) > bv) { bv = std::fabs(hub.weatherValue(i)); best = i; }
    const int br = idx(m, "bright");
    hub.call("wxslot", "{\"slot\": 0, \"src\": " + std::to_string(best) + ", \"tgt\": " + std::to_string(br) + "}");
    m->prm[idx(m, "wxon")].store(1.0f);
    m->prm[idx(m, "wx1amt")].store(1.0f);
    Event t {}; t.module = M_NEURO; t.type = EV_TOUCH; t.x = 0.5f; t.y = 0.5f; t.z = 1;
    m->onEvent(t); // wake it (it sleeps until it hears something or is touched)
    run(1, nullptr);
    const float off = m->st[100 + br].load();
    std::printf("source %d (%s) = %.3f -> bright offset %.3f\n", best, best >= 0 ? ns::weather::modSources()[(size_t)best].name : "-", best >= 0 ? hub.weatherValue(best) : 0, off);
    const bool okMap = best >= 0 && std::fabs(off) > 1e-4f;
    hub.call("wxslot", "{\"slot\": 0, \"src\": -1, \"tgt\": -1}");
    // NOAA Weather Radio as the input
    std::string nw;
    for (int i = 0; i < 40; ++i) { run(0.5, nullptr); nw = hub.call("nwr", "{}"); if (nw.find("\"url\": \"http") != std::string::npos) break; }
    const auto u = nw.find("\"url\": \"http"); std::string url;
    if (u != std::string::npos) { const auto a = u + 8; url = nw.substr(a, nw.find('"', a) - a); }
    std::printf("nwr: %zu bytes, first %s\n", nw.size(), url.c_str());
    double pk = 0;
    if (!url.empty())
    {
        hub.call("nwrconnect", "{\"url\": \"" + url + "\", \"label\": \"test\"}");
        m->prm[idx(m, "rdin")].store(2.0f);
        run(25, &pk);
    }
    const std::string ns2 = hub.call("nwr", "{}");
    const auto sp = ns2.rfind("\"state\"");
    std::printf("nwr %.160s · peak into neurosonde %.3f\n", sp == std::string::npos ? "" : ns2.c_str() + sp, pk);
    const bool okNwr = pk > 0.003;
    std::printf("now %s · mapping %s · weather radio %s\n%s\n", okNow ? "ok" : "FAIL", okMap ? "ok" : "FAIL", okNwr ? "ok" : "FAIL", okNow && okMap && okNwr ? "PASS" : "FAIL");
    return okNow && okMap && okNwr ? 0 : 1;
}
