// cv6: partitioned convolution (level A + worker-style level B) == direct convolution, latency 128
#include "../jni/mods/Convo.cpp"
#include <cstdio>
using namespace tf;
int main()
{
    int fails = 0;
    for (int blk : { 2048, 1024 })
    for (int len : { 100, 3000, 4096, 9000, 30000 })
    {
        Rng r(len);
        std::vector<float> h0(len), h1(len), x(60000), y0(60000, 0), y1(60000, 0);
        for (int i = 0; i < len; ++i) { h0[i] = r.bi() * std::exp(-i / 5000.0f); h1[i] = r.bi() * 0.5f; }
        for (auto& v : x) v = r.bi();
        cv::Conv c;
        c.build(h0.data(), h1.data(), len, blk);
        c.gain = 1; c.target = 1; c.step = 0;
        for (int off = 0; off < 60000; off += 300)
        {
            const int n = std::min(300, 60000 - off);
            c.process(&x[off], &x[off], &y0[off], &y1[off], n);
            while (c.PB > 0 && c.posted.load() > c.done.load()) c.runJob(); // the worker, inline
        }
        double err = 0, ref = 0;
        for (int t = 20000; t < 59000; t += 7)
        {
            double d0 = 0, d1 = 0;
            const int tt = t - 128;
            for (int k = 0; k < len && k <= tt; ++k) { d0 += h0[k] * x[tt - k]; d1 += h1[k] * x[tt - k]; }
            err = std::max(err, std::fabs(d0 - y0[t]) + std::fabs(d1 - y1[t]));
            ref = std::max(ref, std::fabs(d0));
        }
        printf("B %4d len %5d  max err %.2e (ref %.2f) %s  PA %d PB %d late %d\n", blk, len, err, ref, err < 1e-3 * std::max(1.0, ref) ? "ok" : "FAIL", c.PA, c.PB, c.late);
        fails += err >= 1e-3 * std::max(1.0, ref);
    }
    return fails;
}
