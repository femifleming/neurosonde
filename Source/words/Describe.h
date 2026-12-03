#pragma once
// (1.3 words) ns::words::describe — the notes run backwards: the network says, in the lexicon's words, what it is playing.
// JUCE-free, header-only C++20.
//
// From what the network decodes (the features it hands the engines), the latent code and where it sits on the map, a
// listener keeps a few seconds of measurements and turns them into the lexicon's axes — only the 13 axes that have a
// measurable counterpart in the sound (bright, warm, dense, motion, rough, heavy, loud, fast, chaos, noise, pulse, drone,
// rise); the others (dream, memory, joy, spirit …) are left unmeasured, not guessed. describe() then finds the closest
// words (cosine between the sound's measured axes and each word's full axis vector, so a word that is mostly about
// unmeasured things scores low), the active axes, the latent dimensions that stand out and the map node, with a
// confidence. It is an approximate interpretation — a reading of measurements through a vocabulary — not an objective
// account of the sound.
#include "Personal.h"
#include <deque>

namespace ns::words::describe
{
constexpr int kLatent = 16, kMelBands = 64;

/** one look at the instrument (filled from the telemetry on the message thread) */
struct Frame
{
    float z[kLatent] {};
    float centroidHz = 1000, loudDb = -80, flatness = 0.1f, flux = 0, voicing = 0, f0 = 0, presence = 0, surprise = 0;
    float mel[kMelBands] {};                 // decoded mel envelope, dB
    std::array<float, kEngines> engines {};  // how much of what is heard each engine is (any scale; normalised here)
    int bmu = -1, inputBmu = -1; float qErr = 0;
};

/** the axes this listener measures, and how (for the panel's legend) */
inline bool measurable (int a)
{
    switch (a) { case Bright: case Warm: case Dense: case Motion: case Rough: case Heavy: case Loud: case Fast: case Chaos: case Noise: case Pulse: case Drone: case Rise: return true; default: return false; }
}
inline const char* measuredFrom (int a)
{
    switch (a)
    {
        case Bright: return "spectral centroid";
        case Warm:   return "low centroid, voicing";
        case Dense:  return "how many bands are near the loudest";
        case Motion: return "how fast the latent code moves";
        case Rough:  return "flatness and flux";
        case Heavy:  return "pitch (or centroid when unvoiced)";
        case Loud:   return "decoded loudness";
        case Fast:   return "flux and onset rate";
        case Chaos:  return "the echo-state network's surprise";
        case Noise:  return "spectral flatness";
        case Pulse:  return "onsets per second";
        case Drone:  return "steady loudness and voicing";
        case Rise:   return "centroid trend";
        default:     return "not measured";
    }
}

/** keeps a few seconds of frames (exponential averages) and measures the axes from them */
struct Listener
{
    float tau = 2.5f;   // seconds
    void reset() { *this = Listener(); }
    void push (const Frame& f, double dt)
    {
        dt = std::clamp (dt, 1e-3, 2.0);
        const float a = first ? 1.0f : (float) (1.0 - std::exp (-dt / tau));
        auto ema = [&] (float& s, float x) { if (std::isfinite (x)) s += a * (x - s); };
        const float pres = std::clamp (f.presence, 0.0f, 1.0f);
        ema (presence, pres);
        const float logC = std::log2 (std::max (40.0f, f.centroidHz) / 1000.0f);
        ema (logCentroid, logC);
        {   // the trend: a slower average of the centroid against the faster one (octaves per second; jitter cancels)
            const float b = first ? 1.0f : (float) (1.0 - std::exp (-dt / (3.0 * tau)));
            if (std::isfinite (logC)) slowLogC += b * (logC - slowLogC);
            trend = (logCentroid - slowLogC) / (2.0f * tau);
        }
        ema (loud, std::clamp (f.loudDb, -90.0f, 6.0f));
        ema (loudSq, std::clamp (f.loudDb, -90.0f, 6.0f) * std::clamp (f.loudDb, -90.0f, 6.0f));
        ema (logFlat, std::log10 (std::clamp (f.flatness, 1e-4f, 1.0f)));
        ema (flux, std::max (0.0f, f.flux));
        ema (voicing, std::clamp (f.voicing, 0.0f, 1.0f));
        if (f.voicing > 0.4f && f.f0 > 20) ema (logF0, std::log2 (f.f0 / 200.0f));
        ema (surprise, std::clamp (f.surprise, 0.0f, 1.0f));
        {   // density: the share of mel bands within 30 dB of the loudest
            float mx = -200; for (float m : f.mel) mx = std::max (mx, m);
            int nIn = 0; for (float m : f.mel) if (m > mx - 30.0f) ++nIn;
            ema (density, (float) nIn / kMelBands);
        }
        {   // the latent's speed (distance per second) and onsets (flux jumps) per second
            double d = 0; for (int j = 0; j < kLatent; ++j) { const double e = f.z[j] - prevZ[j]; d += e * e; }
            if (! first) ema (zSpeed, (float) (std::sqrt (d) / dt));
            std::copy (f.z, f.z + kLatent, prevZ);
            const bool onset = f.flux > std::max (1.2f, 1.8f * flux) && ! wasOnset;
            wasOnset = f.flux > std::max (1.2f, 1.8f * flux);
            ema (onsetRate, onset ? (float) (1.0 / dt) : 0.0f);
        }
        float s = 0; for (float e : f.engines) s += std::max (0.0f, e);
        for (int e = 0; e < kEngines; ++e) ema (engines[(size_t) e], s > 1e-6f ? std::max (0.0f, f.engines[(size_t) e]) / s : 0.0f);
        bmu = f.bmu; inputBmu = f.inputBmu; qErr = f.qErr;
        std::copy (f.z, f.z + kLatent, z);
        first = false;
    }
    /** the measured axes now (valid when there was sound) */
    personal::Heard heard() const
    {
        personal::Heard h; h.presence = presence; h.bmu = bmu;
        if (first || presence < 0.05f) return h;
        auto c = [] (float x) { return std::clamp (x, -1.0f, 1.0f); };
        auto set = [&] (int ax, float v) { h.axes[(size_t) ax] = c (v); h.mask[(size_t) ax] = 1; };
        const float bright = c (logCentroid / 1.6f);
        const float noise = c ((logFlat + 1.5f) / 1.0f);
        const float loudStd = std::sqrt (std::max (0.0f, loudSq - loud * loud));
        const float steady = 1.0f - std::clamp (loudStd / 6.0f, 0.0f, 1.0f);
        set (Bright, bright);
        set (Warm, -0.7f * bright + 0.3f * (2 * voicing - 1));
        set (Noise, noise);
        set (Rough, 0.5f * noise + 0.5f * c ((flux - 1.5f) / 1.5f));
        set (Heavy, voicing > 0.4f ? 0.5f * c (-logF0 / 2.0f) - 0.5f * bright : -bright);
        set (Loud, (loud + 35.0f) / 20.0f);
        set (Dense, (density - 0.45f) / 0.3f);
        set (Motion, std::log10 (std::max (1e-3f, zSpeed) / 3.0f) / 1.2f);
        set (Fast, 0.5f * c ((flux - 1.0f) / 1.5f) + 0.5f * c ((onsetRate - 1.0f) / 2.0f));
        set (Drone, 2 * (0.5f * steady + 0.5f * voicing) - 1);
        set (Pulse, (onsetRate - 0.7f) / 1.5f);
        set (Chaos, (surprise - 0.3f) / 0.5f);
        set (Rise, trend * 4.0f);
        for (int e = 0; e < kEngines; ++e) h.engines[(size_t) e] = engines[(size_t) e];
        h.valid = true;
        return h;
    }
    float presence = 0, logCentroid = 0, loud = -80, loudSq = 6400, logFlat = -1, flux = 0, voicing = 0, logF0 = 0, surprise = 0, density = 0, zSpeed = 0, onsetRate = 0, trend = 0;
    std::array<float, kEngines> engines {};
    float z[kLatent] {}, prevZ[kLatent] {}; float slowLogC = 0; bool first = true, wasOnset = false;
    int bmu = -1, inputBmu = -1; float qErr = 0;
};

//==============================================================================
struct Description
{
    bool valid = false;
    personal::Heard heard;
    std::vector<std::pair<std::string, float>> words;   // the closest words and their similarity (-1..1), best first
    std::vector<std::pair<int, float>> axes;            // the active measured axes (|value| >= 0.15), strongest first
    std::vector<std::pair<int, float>> latent;          // the latent dimensions furthest from zero (index, value)
    std::vector<std::pair<int, float>> engines;         // the engines heard (word-engine index, share)
    int bmu = -1, inputBmu = -1; float qErr = 0;
    float confidence = 0;                               // presence x best similarity x 1 / (1 + quantisation error)
    std::string line;                                   // "bright, noisy — static, hiss, rain"
};

/** the axis pole for display ("dark" for bright < 0) */
inline std::string poleName (int a, float v)
{
    std::string poles = axisPoles (a);
    const auto slash = poles.find (" / ");
    if (slash == std::string::npos) return v >= 0 ? poles : "not " + poles;
    return v >= 0 ? poles.substr (0, slash) : poles.substr (slash + 3);
}

/** the words for a heard sound (deterministic: ties go to the earlier lexicon entry). `pl`: the personal lexicon, when
    the words should be read as it has them. Words whose vectors are identical to one already chosen are skipped (a field's
    synonyms would otherwise fill the list). */
inline Description describe (const personal::Heard& h, const float* z, int bmu, int inputBmu, float qErr, const personal::PersonalLexicon* pl = nullptr, int k = 8)
{
    Description d; d.heard = h; d.bmu = bmu; d.inputBmu = inputBmu; d.qErr = qErr;
    if (z) { for (int j = 0; j < kLatent; ++j) d.latent.push_back ({ j, z[j] }); std::stable_sort (d.latent.begin(), d.latent.end(), [] (auto& x, auto& y) { return std::abs (x.second) > std::abs (y.second); }); d.latent.resize (4); }
    if (! h.valid) return d;
    d.valid = true;
    double mm = 0; for (int a = 0; a < kAxes; ++a) if (h.mask[(size_t) a]) mm += (double) h.axes[(size_t) a] * h.axes[(size_t) a];
    const double mn = std::sqrt (mm);
    for (int a = 0; a < kAxes; ++a) if (h.mask[(size_t) a] && std::abs (h.axes[(size_t) a]) >= 0.15f) d.axes.push_back ({ a, h.axes[(size_t) a] });
    std::stable_sort (d.axes.begin(), d.axes.end(), [] (auto& x, auto& y) { return std::abs (x.second) > std::abs (y.second); });
    for (int e = 0; e < kEngines; ++e) if (h.engines[(size_t) e] > 0.05f) d.engines.push_back ({ e, h.engines[(size_t) e] });
    std::stable_sort (d.engines.begin(), d.engines.end(), [] (auto& x, auto& y) { return x.second > y.second; });
    if (mn < 1e-6) return d;
    const auto& L = Lexicon::get();
    struct Cand { float s; int e; Vec v; };
    std::vector<Cand> all; all.reserve ((size_t) L.size());
    for (int e = 0; e < L.size(); ++e)
    {
        Vec v = L.vec (e); if (pl) pl->adjust (e, L.words[(size_t) e], v);
        double dot = 0, vv = 0;
        for (int a = 0; a < kAxes; ++a) { vv += (double) v[(size_t) a] * v[(size_t) a]; if (h.mask[(size_t) a]) dot += (double) v[(size_t) a] * h.axes[(size_t) a]; }
        if (vv < 0.35 * 0.35) continue;   // (too faint a meaning to stand for anything)
        all.push_back ({ (float) (dot / (std::sqrt (vv) * mn)), e, v });
    }
    std::stable_sort (all.begin(), all.end(), [] (const Cand& x, const Cand& y) { return x.s > y.s || (x.s == y.s && x.e < y.e); });
    std::vector<const Vec*> chosen;
    for (const auto& c : all)
    {
        if ((int) d.words.size() >= k) break;
        bool same = false;
        for (auto* v : chosen) { float df = 0; for (int a = 0; a < kAxes; ++a) df = std::max (df, std::abs ((*v)[(size_t) a] - c.v[(size_t) a])); if (df < 1e-3f) { same = true; break; } }
        if (same) continue;
        chosen.push_back (&c.v);
        d.words.push_back ({ L.words[(size_t) c.e], c.s });
    }
    const float top = d.words.empty() ? 0.0f : std::max (0.0f, d.words[0].second);
    d.confidence = std::clamp (h.presence, 0.0f, 1.0f) * top / (1.0f + std::max (0.0f, qErr));
    for (size_t i = 0; i < d.axes.size() && i < 3; ++i) d.line += (i ? ", " : "") + poleName (d.axes[i].first, d.axes[i].second);
    if (! d.words.empty()) d.line += std::string (d.line.empty() ? "" : " \xe2\x80\x94 ");
    for (size_t i = 0; i < d.words.size() && i < 3; ++i) d.line += (i ? ", " : "") + d.words[i].first;
    return d;
}

/** how the description changes: one line per step */
struct History
{
    struct Item { double t = 0; std::string top, line; std::array<float, kAxes> axes {}; std::array<uint8_t, kAxes> mask {}; int bmu = -1; float change = 0, confidence = 0; bool valid = false; };
    std::deque<Item> items; size_t maxItems = 180;
    void add (const Description& d, double t)
    {
        Item it; it.t = t; it.valid = d.valid; it.top = d.words.empty() ? std::string() : d.words[0].first; it.line = d.line;
        it.axes = d.heard.axes; it.mask = d.heard.mask; it.bmu = d.bmu; it.confidence = d.confidence;
        if (! items.empty() && items.back().valid && d.valid)
        {
            // 1 - cosine between this description's measured axes and the last one's: 0 = unchanged, up to 2 = opposite
            double ab = 0, aa = 0, bb = 0; const auto& p = items.back();
            for (int a = 0; a < kAxes; ++a) if (it.mask[(size_t) a] && p.mask[(size_t) a]) { ab += it.axes[(size_t) a] * p.axes[(size_t) a]; aa += it.axes[(size_t) a] * it.axes[(size_t) a]; bb += p.axes[(size_t) a] * p.axes[(size_t) a]; }
            it.change = aa > 1e-9 && bb > 1e-9 ? (float) (1.0 - ab / std::sqrt (aa * bb)) : 0.0f;
        }
        items.push_back (std::move (it));
        while (items.size() > maxItems) items.pop_front();
    }
};
} // namespace ns::words::describe
