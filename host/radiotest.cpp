// Live check of Neurosonde's radio on the tablet's code path (shim + native sockets + curl for https on the host):
// the public receiver list loads, a KiwiSDR connects (default pick), IQ arrives, the receiver renders audio at
// 44.1 kHz, the waterfall fills, the S-meter reads, and the space-weather feed parses. Needs the network.
#include "../jni/mods/ns_radio/Radio.h"
#include <cstdio>
#include <thread>

int main (int argc, char** argv)
{
    using namespace ns::radio;
    Radio r (juce::File ("/tmp/tafel-host/radio"));
    r.prepare (44100.0, 512);
    r.setUserLocation (41.82, -71.41);
    if (argc > 1) r.connectTo (argv[1]);
    r.setEnabled (true);
    r.setSolarEnabled (true);
    std::vector<float> L (512), R (512);
    double peak = 0, sum = 0; long n = 0; int real = 0;
    for (int t = 0; t < 30 * 44100 / 512; ++t)
    {
        real += r.render (L.data(), R.data(), 512);
        for (float v : L) { peak = std::max (peak, (double) std::fabs (v)); sum += v * v; ++n; }
        std::this_thread::sleep_for (std::chrono::microseconds (11610));
        if (t % 431 == 0)
        {
            const auto si = r.stationInfo();
            std::printf ("t=%2ds  %s  rx=%s users %d/%d  frames %lld  rows %lld  S %.1f dBm  list: %s  [%s]\n", t * 512 / 44100,
                         linkStateName (r.linkState()), si.url.toRawUTF8(), si.users, si.usersMax, 0LL,
                         (long long) r.waterfallRowsWritten(), r.sMeterDbm(), r.stationListStatus().toRawUTF8(), r.statusText().toRawUTF8());
        }
    }
    const auto sol = r.solar().data();
    std::printf ("audio: %d radio samples, peak %.3f rms %.4f\nsolar: %s SFI %s  kp %s  (%s)\n", real, peak, std::sqrt (sum / std::max (1L, n)),
                 sol.updated.toRawUTF8(), sol.raw.count ("solarflux") ? sol.raw.at ("solarflux").toRawUTF8() : "?", sol.raw.count ("kindex") ? sol.raw.at ("kindex").toRawUTF8() : "?",
                 r.solar().error().toRawUTF8());
    const bool ok = real > 44100 * 5 && peak > 1e-3 && r.waterfallRowsWritten() > 10;
    std::printf (ok ? "PASS\n" : "FAIL\n");
    return ok ? 0 : 1;
}
