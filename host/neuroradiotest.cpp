// Neurosonde + the radio, end to end on the host (needs the network): "listen to: shortwave", heard dry, a real
// KiwiSDR; then the shortwave engine (match mode) on layer a. Checks the receiver's audio reaches the module (its
// radio peak + that it learns from it), the dry path reaches the output, and the hub answers the screen's calls.
#include "../jni/core/Engine.h"
#include "../jni/mods/NeuroRadio.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
using namespace tf;

static int idx(Module* m, const char* name) { int n = 0; const ParamSpec* s = m->specs(n); for (int i = 0; i < n; ++i) if (!std::strcmp(s[i].name, name)) return i; return -1; }

int main(int argc, char** argv)
{
    Engine& e = Engine::get();
    e.start(512);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_NEURO);
    Module* m = e.module(M_NEURO);
    const std::string url = argc > 1 ? argv[1] : "http://212.204.138.247:8073";
    m->prm[idx(m, "rdin")].store(1.0f);   // listen to: shortwave
    m->prm[idx(m, "rddry")].store(0.5f);  // and hear it dry
    auto& hub = NeuroRadio::get();
    hub.call("connect", "{\"url\": \"" + url + "\"}");
    hub.call("tune", "{\"kHz\": 9580}");
    hub.call("mode", "{\"mode\": 0}");
    float buf[1024];
    double outPk = 0, radioPk = 0; int got = 0;
    double usSum = 0; int usN = 0;
    bool feed = false; double ph[3] = {}; float tin[1024];
    auto run = [&](int seconds) {
        outPk = radioPk = 0; got = 0; usSum = 0; usN = 0;
        for (int b = 0; b < seconds * 44100 / 512; ++b)
        {
            if (feed)
            {   // a chord on the tap: a spectrum with shape for the voices to find
                const double f[3] = { 220, 277.2, 659.3 };
                for (int i = 0; i < 512; ++i) { float v = 0; for (int k = 0; k < 3; ++k) { ph[k] += f[k] / 44100.0; v += 0.15f * (float)std::sin(6.283185307 * ph[k]); } tin[2 * i] = tin[2 * i + 1] = v; }
                e.tapPushFloat(tin, 512, 2, 44100);
            }
            const auto t0 = std::chrono::steady_clock::now();
            e.renderOffline(buf, 512);
            usSum += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count(); ++usN;
            for (int i = 0; i < 1024; ++i) outPk = std::max(outPk, (double)std::fabs(buf[i]));
            radioPk = std::max(radioPk, (double)m->st[200].load());
            got += m->st[201].load() > 0 ? 1 : 0;
            std::this_thread::sleep_for(std::chrono::microseconds(11000));
        }
    };
    run(20);
    const std::string st = hub.call("state", "{}");
    std::printf("listen: radio blocks %d, radio peak %.3f, out peak %.3f, frames learned %.0f, %.0f us/blk\nstate: %.300s\n", got, radioPk, outPk, m->st[5].load(), usSum / std::max(1, usN), st.c_str());
    const bool ok1 = got > 300 && radioPk > 0.005 && outPk > 0.005 && m->st[5].load() > 50;
    // the shortwave engine on layer a (match mode): the voices follow the network's spectrum
    m->prm[idx(m, "rdin")].store(0.0f);
    m->prm[idx(m, "rddry")].store(0.0f);
    m->prm[idx(m, "enga")].store(7.0f);
    m->prm[idx(m, "swtarget")].store(0.0f); // match the input (a chord on the tap)
    feed = true;
    run(40);
    const std::string mv = hub.call("matchview", "{}");
    { const auto f = mv.find("\"fit\""); std::printf("match tail: %.160s\n", f == std::string::npos ? "" : mv.c_str() + f); const auto t = mv.find("\"target\""); std::printf("target: %.300s\nmel0 %.1f\n", t == std::string::npos ? "" : mv.c_str() + t, m->st[6].load()); }
    std::printf("match: radio blocks %d, radio peak %.3f, out peak %.3f, %.0f us/blk\nmatchview: %.300s\n", got, radioPk, outPk, usSum / std::max(1, usN), mv.c_str());
    const std::string sol = hub.call("solar", "{}");
    std::printf("solar: %.200s\n", sol.c_str());
    const std::string stn = hub.call("stations", "{\"sort\": 2}");
    std::printf("stations: %.200s\n", stn.c_str());
    const bool ok2 = mv.find("\"active\": true") != std::string::npos && mv.find("\"on\": true") != std::string::npos;
    std::printf("radio in + dry %s · shortwave voices tuned %s\n%s\n", ok1 ? "ok" : "FAIL", ok2 ? "ok" : "FAIL", ok1 && ok2 ? "PASS" : "FAIL");
    return ok1 && ok2 ? 0 : 1;
}
