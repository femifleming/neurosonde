// Neurosonde's harmonic engine (fixed-point phases, four chains at a time) against the old one (double phases, every
// harmonic per sample): same controls, gliding pitch, changing spectra; the difference must stay at rounding level.
#include "../jni/mods/Neuro.cpp"
#include <cstdio>

namespace tf { namespace ns {
struct OldHarmonic : Eng
{
    double ph[kHarm] = {}; float amp[kHarm] = {}, tgt[kHarm] = {}, f0 = 220, f0t = 220;
    SVF bands[kNoise]; float bg[kNoise] = {}, bgT[kNoise] = {}; Rand rnd;
    OldHarmonic() { for (int b = 0; b < kNoise; ++b) { const float lo = noiseBandEdge(b), hi = noiseBandEdge(b + 1), c = std::sqrt(lo * hi); bands[b].set(c, c / (hi - lo) * 1.2f); } }
    void setControl(const Control& c, float ch) override
    {
        f0t = c.f0;
        const float a = dbToGain(c.loud + 6) * c.gate;
        const float harmonic = clampf(c.voicing * 1.2f - 0.1f, 0.0f, 1.0f) * (1 - 0.6f * ch);
        for (int k = 0; k < kHarm; ++k) tgt[k] = (c.f0 * (k + 1) < SR * 0.45f) ? a * harmonic * c.harm[k] * 1.4f : 0.0f;
        float mx = -200; for (int b = 0; b < kNoise; ++b) mx = std::max(mx, c.noise[b]);
        const float noiseRel = std::min(1.0f, dbToGain(mx - c.loud + 26));
        for (int b = 0; b < kNoise; ++b) bgT[b] = dbToGain(c.noise[b] - mx) * noiseRel * a * (1 - harmonic * 0.7f) * (0.35f + ch) * 1.6f;
    }
    void render(float* L, float* R, int n) override
    {
        const auto& S = SineTable::get();
        const float sm = 1 - std::exp(-1.0f / (0.01f * SR));
        const int nh = count(kHarm);
        for (int i = 0; i < n; ++i)
        {
            f0 += (f0t - f0) * sm;
            float s = 0; const double w = f0 / SR;
            for (int k = 0; k < nh; ++k)
            {
                amp[k] += (tgt[k] - amp[k]) * sm;
                ph[k] += w * (k + 1); if (ph[k] >= 1) ph[k] -= std::floor(ph[k]);
                if (amp[k] > 1e-6f) s += amp[k] * S(ph[k]);
            }
            const float wn = rnd.bi(); float nz = 0;
            for (int b = 0; b < kNoise; ++b) { bg[b] += (bgT[b] - bg[b]) * sm; if (bg[b] > 1e-6f) nz += bg[b] * bands[b].bp(wn); }
            L[i] += s + nz; R[i] += s + nz;
        }
    }
};
} }

int main()
{
    using namespace tf::ns;
    OldHarmonic a; HarmonicEng b;
    tf::Rng r(5);
    double maxDiff = 0, peak = 0, eDiff = 0, eSig = 0, eDiff1 = 0, eSig1 = 0; // (1: the first 100 blocks, ~0.6 s)
    for (int blk = 0; blk < 2000; ++blk)
    {
        if (blk % 8 == 0)
        {
            Control c {};
            c.f0 = 60.0f + 900.0f * r.uni(); c.loud = -30.0f + 25.0f * r.uni(); c.gate = 1; c.voicing = r.uni();
            for (int k = 0; k < kHarm; ++k) c.harm[k] = r.uni() / (1 + k);
            for (int bb = 0; bb < kNoise; ++bb) c.noise[bb] = -60.0f + 40.0f * r.uni();
            for (int k = 0; k < kMel; ++k) c.mel[k] = -60.0f + 40.0f * r.uni();
            const float ch = r.uni();
            a.setControl(c, ch); b.setControl(c, ch);
        }
        float al[512] = {}, ar[512] = {}, bl[512] = {}, br[512] = {};
        const int n = 64 + (int)(r.uni() * 448);
        a.render(al, ar, n); b.render(bl, br, n);
        for (int i = 0; i < n; ++i)
        {
            const double d = std::fabs((double)al[i] - bl[i]);
            maxDiff = std::max(maxDiff, d); peak = std::max(peak, (double)std::fabs(al[i]));
            eDiff += d * d; eSig += (double)al[i] * al[i];
            if (blk < 100) { eDiff1 += d * d; eSig1 += (double)al[i] * al[i]; }
        }
    }
    const double snr = 10 * std::log10(eSig / std::max(1e-30, eDiff)), snr1 = 10 * std::log10(eSig1 / std::max(1e-30, eDiff1));
    // both must agree far below hearing: the first 0.6 s and the whole 6 s (phase increments round to nearest, so the
    // 32-bit phases don't drift from the old double ones)
    std::printf("peak %.3f, max difference %.2e, signal / difference: first 0.6 s %.0f dB, all 6 s %.0f dB: %s\n", peak, maxDiff, snr1, snr, snr1 > 100 && snr > 100 ? "PASS" : "FAIL");
    return snr1 > 100 && snr > 100 ? 0 : 1;
}
