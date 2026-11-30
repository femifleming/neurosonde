// the core Limiter (sliding-window minimum) against the old per-sample scan: must be bit-identical
#include "../jni/core/Master.h"
#include <cstdio>
#include <cstring>
using namespace tf;
struct OldLimiter
{
    static constexpr int LA = 64;
    float dl[2][LA] = {}, g = 1, hold[LA] = {};
    int pos = 0;
    float ceiling = -0.5f, grDb = 0;
    void process(float* l, float* r, int n)
    {
        const float c = dbToGain(ceiling);
        const float rel = 1.0f - std::exp(-1.0f / (0.08f * 44100.0f));
        float worst = 0;
        for (int i = 0; i < n; ++i)
        {
            const float pk = std::max(std::fabs(l[i]), std::fabs(r[i]));
            const float need = pk > c ? c / pk : 1.0f;
            hold[pos] = need;
            float mn = 1.0f;
            for (int k = 0; k < LA; ++k) mn = std::min(mn, hold[k]);
            if (mn < g) g += (mn - g) * 0.25f;
            else g += (mn - g) * rel;
            const float ol = dl[0][pos], orr = dl[1][pos];
            dl[0][pos] = l[i]; dl[1][pos] = r[i];
            pos = (pos + 1) % LA;
            float yl = ol * g, yr = orr * g;
            yl = clampf(yl, -c, c); yr = clampf(yr, -c, c);
            l[i] = yl; r[i] = yr;
            worst = std::max(worst, -gainToDb(g));
        }
        grDb = worst;
    }
};
int main()
{
    OldLimiter a; Limiter b;
    a.ceiling = b.ceiling = -1.0f;
    Rng rng(7);
    long diffs = 0, grDiffs = 0;
    for (int blk = 0; blk < 4000; ++blk)
    {
        const int n = 1 + (int)(rng.uni() * 511);
        float l1[512], r1[512], l2[512], r2[512];
        const float level = blk % 300 < 150 ? 0.3f : 3.0f; // quiet and loud stretches, bursts
        for (int i = 0; i < n; ++i) { l1[i] = l2[i] = level * rng.bi() * (rng.uni() < 0.02f ? 4.0f : 1.0f); r1[i] = r2[i] = level * rng.bi(); }
        if (blk == 2000) { a.ceiling = b.ceiling = -6.0f; }
        a.process(l1, r1, n); b.process(l2, r2, n);
        for (int i = 0; i < n; ++i) if (std::memcmp(&l1[i], &l2[i], 4) || std::memcmp(&r1[i], &r2[i], 4)) ++diffs;
        if (a.grDb != b.grDb) ++grDiffs;
    }
    std::printf("sample diffs %ld, gain-reduction diffs %ld: %s\n", diffs, grDiffs, diffs == 0 && grDiffs == 0 ? "PASS" : "FAIL");
    return diffs || grDiffs;
}
