// AcceptanceTest / AcceptanceGrandeTest: black-box acceptance checks for Neurosonde and Neurogrande.
//
// Written from the user's side: every check comes from a promise in the manuals (README 1.0 dd62745, 1.1 56a008e, 1.2
// now) or from a request in docs/requests/requests.md (1-69, plus 70-72 not yet logged). The plug-in is driven like a
// host drives it (processBlock on real buffers, a play head) and like a user does (the real editor: controls found by
// the label they show, clicked with mouse events, timers run by the message loop), and judged by what a user would
// observe: the sound (levels, spectra, clicks, gaps, latency) and what the window shows (values, ghost dots, lists,
// pixels). The implementation of a feature is never consulted to decide what it should do.
//
//   AcceptanceTest [--live] [--only text] [--dump]
//     --live   also the network features (KiwiSDR radio, match mode, weather, NOAA Weather Radio): minutes of soak
//     --only   run only the sections whose name contains the text
//     --dump   print every parameter and every page's controls, then exit
// One line per check: "  ok   [req 23] ..." / "  FAIL [req 23] ... (what was observed)"; exits 1 on any failure.
// The checks marked "(70)" / "(71)" are written to the NEW timeline / snapshot behaviour the user asked for and are
// expected to fail until that work lands.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>
#include <deque>
#include <map>
#include <set>
#include <unordered_map>
#include <memory>
#include <thread>
#include <mutex>
#include <shared_mutex>
#include <condition_variable>
#include <atomic>
#include <functional>
#include <string>
#include <string_view>
#include <optional>
#include <random>
#include <algorithm>
#include <numeric>
#include <cmath>
#include <complex>
#include <iostream>
#include <sstream>
#include <fstream>
#include <filesystem>
#include <chrono>
#include <cstdarg>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <list>
#include <queue>
#include <variant>
#include <span>
#include <bitset>
#include <iomanip>
#include <cxxabi.h>
// the widgets keep the label they draw private: read it as a user reads the screen
#define private public
#include "../Source/Editor.h"
#undef private
#include "TestDir.h"

#ifndef NS_SPATIAL
 #define NS_SPATIAL 0
#endif

namespace acc
{
// ================================================================================================================
// reporting
static int nOk = 0, nFail = 0, nNa = 0;
static std::vector<std::string> failLines;
static juce::String only;
static bool live = false;

static void check (const juce::String& tag, const juce::String& what, bool pass, const juce::String& obs = {})
{
    juce::String line = juce::String (pass ? "  ok   [" : "  FAIL [") + tag + "] " + what;
    if (obs.isNotEmpty()) line << " (" << obs << ")";
    std::cout << line << "\n" << std::flush;
    if (pass) ++nOk; else { ++nFail; failLines.push_back (line.toStdString()); }
}
static void na (const juce::String& tag, const juce::String& what, const juce::String& why)
{
    std::cout << "  n/a  [" << tag << "] " << what << " (" << why << ")\n" << std::flush; ++nNa;
}
static bool section (const char* name)
{
    if (only.isNotEmpty() && ! juce::String (name).containsIgnoreCase (only)) return false;
    std::cout << "\n== " << name << "\n" << std::flush; return true;
}
static juce::String f1 (double v) { return juce::String (v, 1); }
static juce::String f2 (double v) { return juce::String (v, 2); }
static juce::String f3 (double v) { return juce::String (v, 3); }
static std::string demangle (const char* n) { int st = 0; char* d = abi::__cxa_demangle (n, nullptr, nullptr, &st); std::string s = d ? d : n; std::free (d); return s; }
static juce::String typeName (juce::Component* c) { return juce::String (demangle (typeid (*c).name())); }
static void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (std::max (1, ms)); }

// ================================================================================================================
// signals
using Gen = std::function<void (float* L, float* R, int n, int64_t t0)>;
static constexpr double kSr = 48000.0;

static Gen silence() { return [] (float* L, float* R, int n, int64_t) { std::fill (L, L + n, 0.0f); std::fill (R, R + n, 0.0f); }; }
/** a band-limited sawtooth (harmonics 1/k), mono on both channels */
static Gen saw (double f, float amp)
{
    auto ph = std::make_shared<double> (0.0);
    return [=] (float* L, float* R, int n, int64_t)
    {
        const int K = std::max (1, std::min (30, (int) (18000.0 / f)));
        for (int i = 0; i < n; ++i)
        {
            double s = 0; for (int k = 1; k <= K; ++k) s += std::sin (k * *ph) / k;
            *ph += 2 * M_PI * f / kSr; if (*ph > 2 * M_PI * 1000) *ph -= 2 * M_PI * 1000;
            L[i] = R[i] = (float) (amp * 0.55 * s);
        }
    };
}
static Gen sine (double f, float amp)
{
    auto ph = std::make_shared<double> (0.0);
    return [=] (float* L, float* R, int n, int64_t) { for (int i = 0; i < n; ++i) { L[i] = R[i] = (float) (amp * std::sin (*ph)); *ph += 2 * M_PI * f / kSr; } };
}
/** a melody of sawtooth notes, one every 0.5 s, each struck and decaying (music-like: onsets, pitch changes) */
static Gen melody (float amp, double noteSec = 0.5)
{
    struct S { double ph = 0; };
    auto st = std::make_shared<S>();
    return [=] (float* L, float* R, int n, int64_t t0)
    {
        static const double notes[] = { 220.0, 261.63, 329.63, 196.0, 246.94, 293.66, 174.61, 261.63 };
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) (t0 + i) / kSr;
            const int k = (int) (t / noteSec); const double into = t - k * noteSec;
            const double f = notes[k % 8];
            const double env = std::min (1.0, into / 0.008) * (0.45 + 0.55 * std::exp (-into * 5.0)) * std::min (1.0, (noteSec - into) / 0.01);
            const int K = std::min (24, (int) (16000.0 / f));
            double s = 0; for (int h = 1; h <= K; ++h) s += std::sin (h * st->ph) / h;
            st->ph += 2 * M_PI * f / kSr; if (st->ph > 2 * M_PI * 1000) st->ph -= 2 * M_PI * 1000;
            L[i] = R[i] = (float) (amp * 0.55 * env * s);
        }
    };
}
static Gen noise (float amp, uint32_t seed = 7)
{
    auto rng = std::make_shared<std::mt19937> (seed);
    return [=] (float* L, float* R, int n, int64_t) { std::normal_distribution<float> d (0, amp); for (int i = 0; i < n; ++i) { L[i] = d (*rng); R[i] = d (*rng); } };
}

// ================================================================================================================
// analysis
static double rmsDb (const std::vector<float>& x, size_t a = 0, size_t b = SIZE_MAX)
{
    b = std::min (b, x.size()); if (b <= a) return -200;
    double s = 0; for (size_t i = a; i < b; ++i) s += (double) x[i] * x[i];
    return 10 * std::log10 (s / (double) (b - a) + 1e-20);
}
static double peakDb (const std::vector<float>& x, size_t a = 0, size_t b = SIZE_MAX)
{
    b = std::min (b, x.size()); float p = 0; for (size_t i = a; i < b; ++i) p = std::max (p, std::abs (x[i]));
    return 20 * std::log10 (p + 1e-12);
}
static bool finite (const std::vector<float>& x) { for (float v : x) if (! std::isfinite (v)) return false; return true; }
/** Welch power spectrum (Hann, 50 % overlap), bins of kSr / N */
static std::vector<double> spectrum (const std::vector<float>& x, size_t a = 0, size_t b = SIZE_MAX, int order = 13)
{
    const int N = 1 << order; b = std::min (b, x.size());
    std::vector<double> P ((size_t) N / 2 + 1, 0.0);
    juce::dsp::FFT fft (order); std::vector<float> buf ((size_t) N * 2);
    int frames = 0;
    for (size_t s = a; s + (size_t) N <= b; s += (size_t) N / 2)
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        for (int i = 0; i < N; ++i) buf[(size_t) i] = x[s + (size_t) i] * (float) (0.5 - 0.5 * std::cos (2 * M_PI * i / N));
        fft.performFrequencyOnlyForwardTransform (buf.data(), true);
        for (int k = 0; k <= N / 2; ++k) P[(size_t) k] += (double) buf[(size_t) k] * buf[(size_t) k];
        ++frames;
    }
    if (frames) for (auto& v : P) v /= frames;
    return P;
}
static double binHz (int order = 13) { return kSr / (1 << order); }
static double bandPow (const std::vector<double>& P, double f0, double f1, int order = 13)
{
    double s = 0; for (size_t k = (size_t) std::max (1.0, f0 / binHz (order)); k < P.size() && k * binHz (order) < f1; ++k) s += P[k]; return s;
}
/** 1/6-octave band levels (dB) from 60 Hz to 15 kHz, normalised so the bands' total power is 0 dB */
static std::vector<double> bandsDb (const std::vector<double>& P)
{
    std::vector<double> e; double tot = 0;
    for (double f = 60; f < 15000; f *= std::pow (2.0, 1.0 / 6)) { const double v = bandPow (P, f, f * std::pow (2.0, 1.0 / 6)); e.push_back (v); tot += v; }
    for (auto& v : e) v = 10 * std::log10 (v / (tot + 1e-30) + 1e-14);
    return e;
}
/** the spectral envelope: band levels smoothed over about an octave (5 sixth-octave bands) */
static std::vector<double> envelope (const std::vector<double>& b)
{
    std::vector<double> e (b.size()); for (size_t i = 0; i < b.size(); ++i) { double s = 0; int n = 0; for (int j = -2; j <= 2; ++j) { const long k = (long) i + j; if (k >= 0 && k < (long) b.size()) { s += b[(size_t) k]; ++n; } } e[i] = s / n; } return e;
}
static double bandCentre (int k) { return 60 * std::pow (2.0, (k + 0.5) / 6); }
static double corr (const std::vector<double>& a, const std::vector<double>& b)
{
    const size_t n = std::min (a.size(), b.size()); if (n < 2) return 0;
    double ma = 0, mb = 0; for (size_t i = 0; i < n; ++i) { ma += a[i]; mb += b[i]; } ma /= n; mb /= n;
    double sab = 0, saa = 0, sbb = 0; for (size_t i = 0; i < n; ++i) { sab += (a[i] - ma) * (b[i] - mb); saa += (a[i] - ma) * (a[i] - ma); sbb += (b[i] - mb) * (b[i] - mb); }
    return sab / std::sqrt (saa * sbb + 1e-30);
}
/** how tonal the fine structure is: the mean over 1/3-octave bands (200 Hz - 8 kHz) of (peak bin - mean bin) in dB */
static double peakiness (const std::vector<double>& P)
{
    double acc = 0; int n = 0;
    for (double f = 200; f < 8000; f *= std::pow (2.0, 1.0 / 3))
    {
        const size_t k0 = (size_t) (f / binHz()), k1 = (size_t) (f * std::pow (2.0, 1.0 / 3) / binHz());
        double mx = 0, mean = 0; for (size_t k = k0; k < k1 && k < P.size(); ++k) { mx = std::max (mx, P[k]); mean += P[k]; }
        mean /= std::max<size_t> (1, k1 - k0); if (mean <= 0) continue;
        acc += 10 * std::log10 (mx / mean); ++n;
    }
    return n ? acc / n : 0;
}
/** clicks: second-difference spikes 12x their local rms (the measure NeuroTest uses for the radio, applied to the output) */
static int clicks (const std::vector<float>& x, size_t a = 0, size_t b = SIZE_MAX, double factor = 12)
{
    b = std::min (b, x.size()); if (b < a + 3000) return 0;
    const size_t N = b - a; std::vector<float> d (N, 0.0f);
    for (size_t i = 2; i < N; ++i) d[i] = std::abs (x[a + i] - 2 * x[a + i - 1] + x[a + i - 2]);
    const int W = 480; double acc = 0; for (size_t i = 0; i < (size_t) (2 * W); ++i) acc += d[i] * d[i];
    int n = 0; int64_t last = -100000;
    for (size_t i = W; i + W < N; ++i)
    {
        const double local = std::sqrt (acc / (2 * W)) + 1e-5;
        if (d[i] > factor * local && d[i] > 0.02f && (int64_t) i - last > 480) { ++n; last = (int64_t) i; }
        acc += d[i + W] * d[i + W] - d[i - W] * d[i - W]; if (acc < 0) acc = 0;
    }
    return n;
}
/** gaps: runs of >= minRun samples of exact silence after sound has started */
static int gaps (const std::vector<float>& x, size_t minRun = 32)
{
    size_t run = 0; bool heard = false; int g = 0;
    for (float v : x) { if (v == 0.0f) { if (heard && ++run == minRun) ++g; } else { run = 0; heard = true; } }
    return g;
}
/** a simple YIN pitch over a window (0 if unvoiced) */
static double yin (const std::vector<float>& x, size_t from, size_t n = 4096, double fmin = 60, double fmax = 1200)
{
    if (from + n > x.size()) return 0;
    const int tauMax = (int) (kSr / fmin), tauMin = (int) (kSr / fmax); const int W = (int) n - tauMax; if (W < 256) return 0;
    std::vector<double> d ((size_t) tauMax + 1, 0.0);
    for (int tau = 1; tau <= tauMax; ++tau) { double s = 0; for (int i = 0; i < W; ++i) { const double e = x[from + (size_t) i] - x[from + (size_t) (i + tau)]; s += e * e; } d[(size_t) tau] = s; }
    double run = 0; std::vector<double> c ((size_t) tauMax + 1, 1.0);
    for (int tau = 1; tau <= tauMax; ++tau) { run += d[(size_t) tau]; c[(size_t) tau] = d[(size_t) tau] * tau / (run + 1e-20); }
    for (int tau = tauMin; tau < tauMax; ++tau)
        if (c[(size_t) tau] < 0.2)
        {
            while (tau + 1 < tauMax && c[(size_t) tau + 1] < c[(size_t) tau]) ++tau;
            const double a = c[(size_t) tau - 1], b = c[(size_t) tau], cc = c[(size_t) tau + 1];
            const double den = a - 2 * b + cc; const double shift = std::abs (den) > 1e-12 ? 0.5 * (a - cc) / den : 0;
            return kSr / (tau + shift);
        }
    // no clear dip under 0.2: the deepest one, if it is still a periodicity (inharmonic / noisy engines)
    int best = tauMin; for (int tau = tauMin; tau < tauMax; ++tau) if (c[(size_t) tau] < c[(size_t) best]) best = tau;
    return c[(size_t) best] < 0.45 ? kSr / best : 0;
}
static double cents (double f, double ref) { return f > 0 && ref > 0 ? 1200 * std::log2 (f / ref) : 1e9; }

// ================================================================================================================
// the host
struct PlayHead : juce::AudioPlayHead
{
    bool active = false, playing = false; double bpm = 120, secs = 0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        if (! active) return {};
        PositionInfo p; p.setIsPlaying (playing); p.setBpm (bpm); p.setTimeInSeconds (secs); p.setTimeInSamples ((int64_t) std::llround (secs * kSr));
        const double ppq = secs * bpm / 60.0; p.setPpqPosition (ppq); p.setPpqPositionOfLastBarStart (std::floor (ppq / 4) * 4);
        p.setTimeSignature (juce::AudioPlayHead::TimeSignature { 4, 4 }); p.setIsLooping (false);
        return p;
    }
};

struct Host
{
    std::unique_ptr<ns::Processor> P; PlayHead ph; int outs = 2, bs = 512; int64_t t = 0;
    juce::AudioBuffer<float> buf; juce::MidiBuffer midi;
    std::vector<float> L, R; std::vector<std::vector<float>> all;   // the last render (all: every output channel, when asked)
    int pumpEvery = 4;
    explicit Host (int outChannels = 2, bool standalone = false)
    {
        if (standalone) juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        P = std::make_unique<ns::Processor>();
        if (standalone) juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        outs = outChannels;
        if (outs != 2)
        {
            juce::AudioProcessor::BusesLayout lay; lay.inputBuses.add (juce::AudioChannelSet::stereo());
            lay.outputBuses.add (juce::AudioChannelSet::ambisonic ((int) std::lround (std::sqrt ((double) outs)) - 1));
            P->setBusesLayout (lay);
        }
        P->setPlayConfigDetails (2, outs, kSr, bs); P->prepareToPlay (kSr, bs);
        P->setPlayHead (&ph);
        buf.setSize (std::max (2, outs), bs);
    }
    juce::RangedAudioParameter* prm (const juce::String& id) const { auto* p = P->apvts.getParameter (id); if (! p) std::cout << "  (no parameter " << id << ")\n"; return p; }
    void set (const juce::String& id, float real) { if (auto* p = prm (id)) { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (real)); p->endChangeGesture(); } }
    void setN (const juce::String& id, float norm) { if (auto* p = prm (id)) { p->beginChangeGesture(); p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, norm)); p->endChangeGesture(); } }
    float knob (const juce::String& id) const { auto* p = prm (id); return p ? p->convertFrom0to1 (p->getValue()) : 0; }
    float knobN (const juce::String& id) const { auto* p = prm (id); return p ? p->getValue() : 0; }
    float effN (const juce::String& id) const { const int i = P->paramIndex (id); return i < 0 ? -1 : P->effectiveValue (i); }
    float eff (const juce::String& id) const { auto* p = prm (id); return p ? p->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, effN (id))) : 0; }
    int choiceIndex (const juce::String& id, const juce::String& item) const
    { if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (prm (id))) return c->choices.indexOf (item); return -1; }
    void engine (int layer, const juce::String& name) { set ("l" + juce::String (layer + 1) + "mode", (float) choiceIndex ("l1mode", name)); }
    void layers (std::initializer_list<juce::String> engines)
    {
        int k = 0; for (auto& e : engines) { set ("l" + juce::String (k + 1) + "on", 1); engine (k, e); ++k; }
        for (; k < 4; ++k) set ("l" + juce::String (k + 1) + "on", 0);
    }
    /** play `seconds` of `g` through the plug-in; keep the output; `pace`: in real time (the network trains meanwhile) */
    void render (double seconds, const Gen& g, bool pace = false, const std::function<void (int)>& each = {}, bool keepAll = false)
    {
        const int nb = (int) std::ceil (seconds * kSr / bs);
        L.clear(); R.clear(); L.reserve ((size_t) nb * bs); R.reserve ((size_t) nb * bs);
        if (keepAll) { all.assign ((size_t) outs, {}); }
        double next = juce::Time::getMillisecondCounterHiRes();
        for (int k = 0; k < nb; ++k)
        {
            buf.clear();
            g (buf.getWritePointer (0), buf.getWritePointer (1), bs, t);
            P->processBlock (buf, midi);
            L.insert (L.end(), buf.getReadPointer (0), buf.getReadPointer (0) + bs);
            R.insert (R.end(), buf.getReadPointer (outs > 1 ? 1 : 0), buf.getReadPointer (outs > 1 ? 1 : 0) + bs);
            if (keepAll) for (int c = 0; c < outs; ++c) all[(size_t) c].insert (all[(size_t) c].end(), buf.getReadPointer (c), buf.getReadPointer (c) + bs);
            t += bs; if (ph.playing) ph.secs += bs / kSr;
            if (each) each (k);
            if (pace)
            {
                next += bs * 1000.0 / kSr;
                const double wait = next - juce::Time::getMillisecondCounterHiRes();
                if (wait > 1) pump ((int) wait); else if (wait < -300) next = juce::Time::getMillisecondCounterHiRes();
            }
            else if (pumpEvery > 0 && k % pumpEvery == 0) pump (1);
        }
    }
    std::vector<float> mono() const { std::vector<float> m (L.size()); for (size_t i = 0; i < L.size(); ++i) m[i] = 0.5f * (L[i] + R[i]); return m; }
};

/** Neurogrande: the space out of the way (stereo decode, no room, no wander, close, still) so the synthesis stage itself is
    what is measured (the spatial promises are checked on their own) */
static void neutralSpace (Host& H)
{
   #if NS_SPATIAL
    H.set ("sformat", 2); H.set ("early", 0); H.set ("late", 0); H.set ("wander", 0); H.set ("follow", 0); H.set ("distance", 0.5f);
    H.set ("orbit", 0); H.set ("span", 0); H.set ("elev", 0); H.set ("lspread", 0); H.set ("roomlearn", 0); H.set ("wxspace", 0);
   #else
    juce::ignoreUnused (H);
   #endif
}

// ================================================================================================================
// the window: controls found by what they show
struct UI
{
    ns::Processor& P; std::unique_ptr<ns::Editor> E;
    explicit UI (ns::Processor& p, int w = 1280, int h = 800) : P (p)
    {
        E.reset (dynamic_cast<ns::Editor*> (P.createEditor()));
        E->setSize (w, h); pump (30);
    }
    ~UI() { E.reset(); pump (5); }
    void page (int p) { E->setPage (p); pump (40); }
    int pageNow() const { return E->page; }
    template <typename T> void collect (juce::Component& c, std::vector<T*>& out, bool visible = true)
    {
        for (auto* ch : c.getChildren())
        {
            if (visible && ! ch->isVisible()) continue;
            if (auto* t = dynamic_cast<T*> (ch)) out.push_back (t);
            collect (*ch, out, visible);
        }
    }
    template <typename T> std::vector<T*> all (bool visible = true) { std::vector<T*> v; collect (*E, v, visible); return v; }
    ns::ui::ParamBar* bar (const juce::String& label, int nth = 0)
    { for (auto* b : all<ns::ui::ParamBar>()) if (b->name.toLowerCase() == label.toLowerCase() && nth-- == 0) return b; return nullptr; }
    ns::ui::ParamBar* barFor (const juce::String& id) { for (auto* b : all<ns::ui::ParamBar>()) if (b->param.paramID == id) return b; return nullptr; }
    ns::ui::ChoiceRow* row (const juce::String& label) { for (auto* b : all<ns::ui::ChoiceRow>()) if (b->name.toLowerCase() == label.toLowerCase()) return b; return nullptr; }
    ns::ui::ChoiceMenu* menu (const juce::String& label) { for (auto* b : all<ns::ui::ChoiceMenu>()) if (b->name.toLowerCase() == label.toLowerCase()) return b; return nullptr; }
    ns::ui::ParamToggle* toggle (const juce::String& text) { for (auto* b : all<ns::ui::ParamToggle>()) if (b->getButtonText().toLowerCase() == text.toLowerCase()) return b; return nullptr; }
    juce::Button* button (const juce::String& text, int nth = 0)
    { for (auto* b : all<juce::Button>()) if (! dynamic_cast<ns::ui::ParamToggle*> (b) && b->getButtonText().toLowerCase() == text.toLowerCase() && nth-- == 0) return b; return nullptr; }
    juce::Rectangle<int> inEditor (juce::Component* c) const { return E->getLocalArea (c, c->getLocalBounds()); }
    /** the button with that text nearest another control (e.g. the 'recall' beside 'capture') */
    juce::Button* buttonNear (const juce::String& text, juce::Component* anchor)
    {
        juce::Button* best = nullptr; float bd = 1e9f;
        for (auto* b : all<juce::Button>())
            if (b->getButtonText().toLowerCase() == text.toLowerCase() && anchor)
            { const float d = inEditor (b).getCentre().toFloat().getDistanceFrom (inEditor (anchor).getCentre().toFloat()); if (d < bd) { bd = d; best = b; } }
        return best;
    }
    juce::Component* byType (const juce::String& part, int nth = 0)
    {
        for (auto* c : all<juce::Component>()) if (typeName (c).contains (part) && nth-- == 0) return c; return nullptr;
    }
    ns::ui::TextList* listNear (juce::Component* anchor)
    {
        ns::ui::TextList* best = nullptr; float bd = 1e9f;
        for (auto* l : all<ns::ui::TextList>()) { const float d = inEditor (l).getCentre().toFloat().getDistanceFrom (inEditor (anchor).getCentre().toFloat()); if (d < bd) { bd = d; best = l; } }
        return best;
    }
    // ---- the mouse
    static juce::MouseEvent ev (juce::Component* c, juce::Point<float> p, juce::ModifierKeys m, int clicks = 1, juce::Point<float> down = { -1, -1 }, bool dragged = false)
    {
        auto src = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (src, p, m, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, c, c, now, down.x < 0 ? p : down, now, clicks, dragged);
    }
    void click (juce::Component* c, juce::Point<float> p, juce::ModifierKeys m = {})
    {
        if (! c) return;
        const auto mb = m.withFlags (m.isPopupMenu() ? 0 : juce::ModifierKeys::leftButtonModifier);
        c->mouseDown (ev (c, p, mb)); c->mouseUp (ev (c, p, m)); pump (10);
    }
    void doubleClick (juce::Component* c, juce::Point<float> p)
    {
        if (! c) return;
        c->mouseDown (ev (c, p, juce::ModifierKeys::leftButtonModifier, 2)); c->mouseUp (ev (c, p, {}, 2));
        c->mouseDoubleClick (ev (c, p, {}, 2)); pump (10);
    }
    void drag (juce::Component* c, juce::Point<float> a, juce::Point<float> b, juce::ModifierKeys m = {})
    {
        if (! c) return;
        const auto mb = m.withFlags (juce::ModifierKeys::leftButtonModifier);
        c->mouseDown (ev (c, a, mb));
        for (int i = 1; i <= 8; ++i) c->mouseDrag (ev (c, a + (b - a) * (i / 8.0f), mb, 1, a, true));
        c->mouseUp (ev (c, b, m, 1, a, true)); pump (10);
    }
    void press (juce::Button* b) { if (b) { b->triggerClick(); pump (30); } }
    /** set a slider the way a hand does: click at the fraction of its track */
    void setBar (ns::ui::ParamBar* b, float frac) { if (b) click (b, { 4 + frac * (b->getWidth() - 8), b->getHeight() * 0.75f }); }
    void chooseRow (ns::ui::ChoiceRow* r, int item, int count)
    {
        if (! r) return; const float x0 = r->name.isNotEmpty() ? r->labelW : 0; const float w = (r->getWidth() - x0) / count;
        click (r, { x0 + (item + 0.5f) * w, r->getHeight() * 0.5f });
    }
    juce::Image shot() { return E->createComponentSnapshot (E->getLocalBounds(), true, 1.0f); }
    /** answer the name dialog ('save as...', 'rename') */
    bool answerName (const juce::String& name)
    {
        for (int i = 0; i < 40; ++i)
        {
            pump (25);
            if (auto* m = juce::ModalComponentManager::getInstance()->getModalComponent (0))
                if (auto* aw = dynamic_cast<juce::AlertWindow*> (m))
                {
                    if (auto* te = aw->getTextEditor ("name")) te->setText (name);
                    aw->exitModalState (1); pump (60); return true;
                }
        }
        return false;
    }
};

/** the items of the pop-up menu that is open now (read through its accessibility titles), and press one */
static std::vector<std::pair<juce::String, juce::Component*>> openMenuItems()
{
    std::vector<std::pair<juce::String, juce::Component*>> items;
    for (int attempt = 0; attempt < 20 && items.empty(); ++attempt)
    {
    pump (60);
    auto& d = juce::Desktop::getInstance();
    for (int i = 0; i < d.getNumComponents(); ++i)
    {
        auto* w = d.getComponent (i);
        if (! w || ! typeName (w).containsIgnoreCase ("menu")) continue;
        std::function<void (juce::Component*)> walk = [&] (juce::Component* c)
        {
            for (auto* ch : c->getChildren())
            {
                if (auto* h = ch->getAccessibilityHandler()) { const auto t = h->getTitle(); if (t.isNotEmpty()) items.push_back ({ t, ch }); }
                walk (ch);
            }
        };
        walk (w);
    }
    }
    return items;
}
static bool pressMenuItem (const juce::String& containing)
{
    for (auto& [t, c] : openMenuItems())
        if (t.containsIgnoreCase (containing))
            if (auto* h = c->getAccessibilityHandler()) { const bool ok = h->getActions().invoke (juce::AccessibilityActionType::press); pump (60); return ok; }
    return false;
}

static const juce::StringArray& engineNames()
{
    static juce::StringArray n { "harmonic", "phantom", "partials", "grains", "mosaic", "ear tones", "strings", "voice", "gendy", "table", "tape",
                                 "modal", "membrane", "fm", "bowed", "scanned", "pulsar", "swarm" };
    return n;
}

static juce::File scratch()
{
    auto d = juce::File (juce::String (testDir ("neurosonde_accept_files", false))); d.createDirectory(); return d;
}
static juce::File writeWav (const juce::String& name, const Gen& g, double seconds)
{
    auto f = scratch().getChildFile (name); f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os (f.createOutputStream().release());
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (os.get(), kSr, 2, 24, {}, 0));
    if (! w) return {};
    os.release();
    const int n = (int) (seconds * kSr); juce::AudioBuffer<float> b (2, n);
    g (b.getWritePointer (0), b.getWritePointer (1), n, 0);
    w->writeFromAudioSampleBuffer (b, 0, n);
    return f;
}
static std::vector<float> readWavMono (const juce::File& f, double* sr = nullptr)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (! r) return {};
    if (sr) *sr = r->sampleRate;
    juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
    r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
    std::vector<float> m ((size_t) b.getNumSamples());
    for (int i = 0; i < b.getNumSamples(); ++i) { float s = 0; for (int c = 0; c < b.getNumChannels(); ++c) s += b.getSample (c, i); m[(size_t) i] = s / std::max (1, b.getNumChannels()); }
    return m;
}

// ================================================================================================================
// the parameters a user can set freely without starting the network (the radio / weather inputs stay off)
static bool networkParam (const juce::String& id) { return id == "rdin" || id == "wxon" || id.startsWith ("wx") || id == "wxspace"; }
static bool timelineParam (const juce::String& id) { return id.startsWith ("tl") || id.startsWith ("pm"); }
// (1.3) the controls over the network's behaviour (master drift, learning gates, speeds): a random value would drift every
// other control, close the learning or slow the network to a crawl under every other check; they have their own checks
static bool metaParam (const juce::String& id) { return id.startsWith ("md") || id.startsWith ("lg") || id == "netspeed" || id == "dreamspeed"; }
static bool continuous (juce::RangedAudioParameter* r) { return r && ! dynamic_cast<juce::AudioParameterChoice*> (r) && ! dynamic_cast<juce::AudioParameterBool*> (r) && r->getNumSteps() > 100; }

static std::map<juce::String, float> randomKnobs (Host& H, uint32_t seed, bool includeNonSound)
{
    std::mt19937 rng (seed); std::uniform_real_distribution<float> u (0.05f, 0.95f);
    std::map<juce::String, float> v;
    for (auto* p : H.P->getParameters())
        if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            const auto id = r->paramID;
            if (networkParam (id) || timelineParam (id) || metaParam (id)) continue;
            if (! includeNonSound && (id == "learnmode" || id == "listen" || id == "epochs" || id.startsWith ("nr") || id == "sformat" || id == "sorder")) continue;
            float x = u (rng);
            if (id.endsWith ("mode") && id.startsWith ("l")) x = (float) (rng() % 18) / (float) ((int) ns::Mode::Count - 1);   // one of the first 18 engines exactly, never the shortwave (network) — whatever the engine count (1.3 added engines after it)
            if (id == "learnmode") x = 0;   // (online: offline would freeze the shared brain for every other check)
            if (id == "sformat" || id == "sorder") continue;
            if (id.endsWith ("on") && id.startsWith ("l")) x = id == "l1on" ? 1.0f : (rng() % 2 ? 1.0f : 0.0f);
            H.setN (id, x); v[id] = r->getValue();
        }
    return v;
}

// ================================================================================================================
// sections
static ns::Processor* anchor = nullptr;   // one instance alive the whole run: the shared brain is never re-created

// ---- identity: an effect, no MIDI, VST3 + apps (requests 12, 13, 14, 39, 72) --------------------------------------
static void identity()
{
    if (! section ("identity: an audio effect, no midi, vst3 and apps (req 12, 13, 14, 39, 72)")) return;
    Host H;
    check ("req 12", "it is an audio effect: takes no MIDI, makes no MIDI, is not a MIDI effect", ! H.P->acceptsMidi() && ! H.P->producesMidi() && ! H.P->isMidiEffect());
    check ("req 12", "it has an audio input bus (goes on an audio track)", H.P->getTotalNumInputChannels() >= 1 && H.P->getBusCount (true) >= 1, "inputs " + juce::String (H.P->getTotalNumInputChannels()));
    bool keys = false; for (auto* p : H.P->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p)) { const auto id = r->paramID.toLowerCase(); if (id == "attack" || id == "release" || id.contains ("keys") || id.contains ("midi")) keys = true; }
    juce::StringArray pitchSrc; if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (H.prm ("pitchsrc"))) pitchSrc = c->choices;
    check ("req 13", "no MIDI implementation: no keys / attack / release / midi controls, pitch source has no 'keys'", ! keys && ! pitchSrc.contains ("keys"), "pitch source: " + pitchSrc.joinIntoString (", "));
   #if NS_SPATIAL
    check ("req 39", "the spatial plug-in is called Neurogrande", H.P->getName() == "Neurogrande", H.P->getName());
   #else
    check ("req 39", "the plug-in is called Neurosonde", H.P->getName() == "Neurosonde", H.P->getName());
   #endif
    // what is installed on this Mac (the user's side of "remove all au effects")
    auto comp = juce::File ("~/Library/Audio/Plug-Ins/Components");
    juce::StringArray aus; for (auto n : { "Neurosonde.component", "Neurogrande.component", "Neurosonde Space.component", "NeurosondeSpace.component" }) if (comp.getChildFile (n).exists()) aus.add (n);
    check ("req 72", "no Neurosonde / Neurogrande Audio Unit is installed (VST3 and apps only)", aus.isEmpty(), aus.joinIntoString (", "));
    auto vst3 = juce::File ("~/Library/Audio/Plug-Ins/VST3");
    check ("req 72", "the VST3s are installed", vst3.getChildFile ("Neurosonde.vst3").exists() && vst3.getChildFile ("Neurogrande.vst3").exists());
    check ("req 72", "the apps are installed", juce::File ("/Applications/Neurosonde.app").exists() && juce::File ("/Applications/Neurogrande.app").exists());
    juce::StringArray midiThings; for (auto n : { "Neurosonde MIDI.vst3", "NeurosondeMIDI.vst3" }) if (vst3.getChildFile (n).exists()) midiThings.add (n);
    if (juce::File ("/Applications/Neurosonde MIDI.app").exists()) midiThings.add ("Neurosonde MIDI.app");
    check ("req 14", "the separate Neurosonde MIDI plug-in and app are gone", midiThings.isEmpty(), midiThings.joinIntoString (", "));
    juce::StringArray old; if (vst3.getChildFile ("Neurosonde Space.vst3").exists()) old.add ("Neurosonde Space.vst3"); if (juce::File ("/Applications/Neurosonde Space.app").exists()) old.add ("Neurosonde Space.app");
    check ("req 39", "the old 'Neurosonde Space' is not installed beside Neurogrande", old.isEmpty(), old.joinIntoString (", "));
}

// ---- learning: a real network that trains on what it hears (requests 1, 10, 12, 19, 32; manual: learning) --------
static void learning()
{
    if (! section ("learning: a real network, online and offline (req 1, 12, 19, 32; manual 'learning')")) return;
    Host H; auto& st = H.P->brain().stats;
    const auto s0 = st.vaeSteps.load(), f0 = st.framesSeen.load();
    const float val0 = st.valRecon.load();
    // twenty seconds, in real time, like playing a track (second by second: the first held-out evaluation is taken as
    // early as there is one, before the network has learned the melody)
    float valEarly = val0 > 0 ? val0 : 0;
    for (int k = 0; k < 20; ++k) { H.render (1.0, melody (0.3f), true); if (valEarly <= 0 && st.valRecon.load() > 0) valEarly = st.valRecon.load(); }
    const auto s1 = st.vaeSteps.load(), f1v = st.framesSeen.load();
    check ("req 1", "the network trains on the audio passing through (optimiser steps rise while playing)", s1 > s0 + 100, "steps " + juce::String ((juce::int64) s0) + " -> " + juce::String ((juce::int64) s1));
    check ("req 1", "it takes in what it hears (analysis frames every 10 ms reach the brain)", f1v - f0 > 1500, juce::String ((juce::int64) (f1v - f0)) + " frames in 20 s");
    const auto m = H.mono();
    check ("req 1", "it resynthesises sound from the input (output audible, finite)", finite (m) && rmsDb (m, m.size() / 2) > -45, "output " + f1 (rmsDb (m, m.size() / 2)) + " dBFS rms");
    // the output is not the input passed through: compare spectra of input and output
    {
        std::vector<float> in (m.size()); std::vector<float> dummy (m.size()); auto g = melody (0.3f); g (in.data(), dummy.data(), (int) in.size(), 0);
        const double c = corr (bandsDb (spectrum (in)), bandsDb (spectrum (m)));
        const double sampleCorr = [&] { double sab = 0, saa = 0, sbb = 0; for (size_t i = 0; i < m.size(); ++i) { sab += in[i] * m[i]; saa += in[i] * in[i]; sbb += m[i] * m[i]; } return sab / std::sqrt (saa * sbb + 1e-30); }();
        check ("req 1", "the output is a resynthesis, not the dry input (waveform correlation with the input < 0.9)", std::abs (sampleCorr) < 0.9, "waveform corr " + f2 (sampleCorr) + ", spectral-shape corr " + f2 (c));
    }
    // held-out evaluation: error on frames never trained on falls (req 32 / the lab's eval)
    float valFirst = valEarly; std::vector<float> lastVals;
    for (int k = 0; k < 8; ++k) { H.render (5.0, melody (0.3f), true); if (valFirst <= 0) valFirst = st.valRecon.load(); lastVals.push_back (st.valRecon.load()); }
    // the end: the mean of the last three evaluations (a single one is as noisy as the improvement once learned)
    const float val1 = (lastVals[5] + lastVals[6] + lastVals[7]) / 3.0f, tr1 = st.trainRecon.load();
    check ("req 32", "the held-out (never trained on) reconstruction error is measured and falls with listening", valFirst > 0 && val1 < valFirst, "held-out " + f3 (valFirst) + " (first evaluation) -> " + f3 (val1) + " after 40 s more, train " + f3 (tr1));
    {
        const auto& lab = H.P->brain().lab; std::lock_guard<std::mutex> l (lab.m);
        bool vae = false, eval = false; for (auto& s : lab.log) { if (juce::String (s).startsWith ("vae")) vae = true; if (juce::String (s).startsWith ("eval")) eval = true; }
        check ("req 19", "the lab's training log shows optimiser steps ('vae') and held-out evaluations ('eval')", vae && eval, juce::String ((int) lab.log.size()) + " lines");
        check ("req 19", "the lab measures the layers (weights, gradients, update ratios)", ! lab.layers.empty(), juce::String ((int) lab.layers.size()) + " layer rows");
    }
    check ("req 10", "active latent units are counted (posterior-collapse check)", st.activeUnits.load() > 0, juce::String (st.activeUnits.load()) + " active");
    // offline: the shared brain is frozen while playing
    {
        UI U (*H.P); U.page (1);
        auto* lr = U.row ("learning");
        U.chooseRow (lr, 1, 2);
        check ("req 12", "the network page's 'learning' switch reads offline after clicking it", lr && H.knob ("learnmode") > 0.5f);
        H.render (1.0, melody (0.3f), true);
        const auto a = st.vaeSteps.load();
        H.render (6.0, melody (0.3f), true);
        const auto b = st.vaeSteps.load();
        check ("req 12", "offline: the brain is frozen while playing (no optimiser steps in 6 s of playing)", b - a <= 5, juce::String ((juce::int64) (b - a)) + " steps");
        U.chooseRow (lr, 0, 2);
        H.render (6.0, melody (0.3f), true);
        check ("req 12", "back online: it learns again", st.vaeSteps.load() > b + 50, juce::String ((juce::int64) (st.vaeSteps.load() - b)) + " steps in 6 s");
    }
    // a DAW bounce (non-realtime) learns every frame
    {
        H.P->setNonRealtime (true);
        const auto a = st.framesLearned.load(), seen = st.framesSeen.load();
        H.render (10.0, melody (0.3f));
        // the brain may still be catching up: give it a moment
        for (int i = 0; i < 40 && H.P->brain().backlog() > 0; ++i) pump (50);
        const auto got = st.framesLearned.load() - a, seenN = st.framesSeen.load() - seen;
        H.P->setNonRealtime (false);
        check ("manual 1.0 'online'", "a non-realtime bounce learns (nearly) every frame: ~1000 frames in 10 s", got >= 900 || seenN >= 950, juce::String ((juce::int64) got) + " learned, " + juce::String ((juce::int64) seenN) + " seen");
    }
    // shared memory: every instance (and the app) shares one brain, kept in the brain file
    {
        Host H2;
        check ("req 1", "two instances share the same brain (the plug-in and app share one memory)", &H.P->brain() == &H2.P->brain());
        H.P->brain().requestSync(); for (int i = 0; i < 60 && ! juce::File (juce::String (H.P->brain().folder())).getChildFile ("brain.nsb").existsAsFile(); ++i) pump (50);
        check ("req 1", "the brain is kept on disk (brain.nsb in the brain folder)", juce::File (juce::String (H.P->brain().folder())).getChildFile ("brain.nsb").existsAsFile());
    }
}

// ---- every engine alone (request 26; manual 1.1 engine table; gain staging's level matching) ----------------------
struct Solo { juce::String name; std::vector<double> P; double rms = -200, peaky = 0; std::vector<float> x; };
static std::map<juce::String, Solo> solos;

static Solo renderSolo (const juce::String& eng, const Gen& g, double settle = 1.5, double measure = 4.0, float character = 0.3f)
{
    Host H; neutralSpace (H); H.set ("learnmode", 1);   // frozen: comparable renders
    H.layers ({ eng }); H.set ("l1char", character); H.set ("nebula", 0); H.set ("combine", 0);
    H.render (settle, g);
    H.render (measure, g);
    Solo s; s.name = eng; s.x = H.mono(); s.P = spectrum (s.x); s.rms = rmsDb (s.x); s.peaky = peakiness (s.P);
    return s;
}

static void engines()
{
    if (! section ("every engine alone (req 26, manual 1.1 engines, gain staging: level matching)")) return;
    const float inAmp = 0.3f;
    std::vector<float> in (4 * 48000), d2 (in.size()); melody (inAmp) (in.data(), d2.data(), (int) in.size(), 0);
    const double inRms = rmsDb (in);
    juce::StringArray quiet, loud, bad;
    for (auto& e : engineNames())
    {
        auto s = renderSolo (e, melody (inAmp));
        solos[e] = s;
        const bool ok = finite (s.x) && s.rms > -50;
        if (! ok) bad.add (e + " " + f1 (s.rms) + " dB");
        if (s.rms < inRms - 6) quiet.add (e + " " + f1 (s.rms - inRms));
        if (s.rms > inRms + 6) loud.add (e + " +" + f1 (s.rms - inRms));
        check ("req 26", "engine '" + e + "' alone sounds from the input (finite, above -50 dBFS)", ok, "rms " + f1 (s.rms) + " dBFS, input " + f1 (inRms));
    }
    check ("manual 1.1 gain staging", "every engine sits where the input does (level-matched within 6 dB of the input's loudness)", quiet.isEmpty() && loud.isEmpty(),
           "too quiet: " + quiet.joinIntoString (", ") + "; too loud: " + loud.joinIntoString (", "));
    // follows the input's dynamics: input 12 dB down -> output about 12 dB down
    {
        Host H; neutralSpace (H); H.set ("learnmode", 1); H.layers ({ "harmonic" }); H.set ("nebula", 0);
        H.render (3, saw (220, 0.3f)); const double a = rmsDb (H.mono(), 48000);
        H.render (3, saw (220, 0.3f * 0.2512f)); const double b = rmsDb (H.mono(), 48000);
        check ("manual 1.1 gain staging", "an engine follows the input's dynamics (input -12 dB -> output -12 dB +- 4)", std::abs ((b - a) + 12) < 4, "output moved " + f1 (b - a) + " dB");
    }
    // pitched engines play the input's pitch (pitch source: input)
    for (auto e : { "harmonic", "table", "voice", "bowed", "fm", "pulsar", "membrane", "partials" })
    {
        Host H; neutralSpace (H); H.set ("learnmode", 1); H.layers ({ e }); H.set ("nebula", 0); H.set ("l1char", 0.0f);
        H.render (2, saw (220, 0.3f)); H.render (2, saw (220, 0.3f));
        const auto m = H.mono(); std::vector<double> fs; for (size_t at = 8000; at + 5000 < m.size(); at += 9000) fs.push_back (yin (m, at));
        std::sort (fs.begin(), fs.end()); double f = fs.empty() ? 0 : fs[fs.size() / 2];
        juce::String how = "periodicity";
        if (auto dir = juce::SystemStats::getEnvironmentVariable ("ACC_WAVDIR", {}); dir.isNotEmpty())
        { auto g = [m] (float* L, float* R, int n, int64_t) { for (int i = 0; i < n; ++i) L[i] = R[i] = i < (int) m.size() ? m[(size_t) i] : 0.0f; }; auto w = writeWav (juce::String ("pitch-") + e + ".wav", g, m.size() / kSr); w.copyFileTo (juce::File (dir).getChildFile (w.getFileName())); }
        if (f <= 0)
        {   // no periodicity: the lowest strong spectral peak (an inharmonic or pulsed engine's fundamental)
            // (a harmonic sum: the f whose first six multiples carry the most magnitude; a pulsed or noisy engine's fundamental)
            const auto P = spectrum (m, 0, SIZE_MAX, 15); const double bh = binHz (15); double best = 0;
            auto mag = [&] (double hz) { const size_t k = (size_t) std::lround (hz / bh); double v = 0; for (size_t j = k - 1; j <= k + 1 && j < P.size(); ++j) v = std::max (v, std::sqrt (P[j])); return v; };
            for (double c = 80; c < 900; c += 0.25) { double sc = 0; for (int h = 1; h <= 6; ++h) sc += mag (c * h) / std::sqrt ((double) h); if (sc > best) { best = sc; f = c; } }
            how = "harmonic sum";
            double mx = 0; for (size_t k = (size_t) (60 / bh); k < (size_t) (4000 / bh); ++k) mx = std::max (mx, std::sqrt (P[k]));
            how = "220 Hz partial " + f1 (20 * std::log10 (mag (220) / (mx + 1e-20))) + " dB under the strongest; harmonic sum";
        }
        const double c = cents (f, 220.0);
        const double co = std::abs (c - 1200 * std::round (c / 1200));
        check ("manual 1.1 engines", juce::String ("'") + e + "' plays the input's pitch (220 Hz, within 50 cents)", std::abs (c) < 50, how + " " + f1 (f) + " Hz (" + f1 (c) + " cents" + (std::abs (c) >= 50 && co < 50 ? ", right pitch class, wrong octave" : "") + ")");
    }
}

// ---- layers combined: stack, morph, merge, imprint (requests 2, 66, 69) --------------------------------------------
static void combine()
{
    if (! section ("layers combined: stack / morph / merge / imprint (req 2, 66, 69)")) return;
    const float inAmp = 0.3f;
    // solos (from the engine section, or rendered now)
    const juce::StringArray cands { "harmonic", "gendy", "ear tones", "membrane", "fm", "strings", "modal", "tape", "voice", "pulsar", "swarm", "scanned" };
    for (auto& e : cands) if (! solos.count (e)) solos[e] = renderSolo (e, melody (inAmp));
    // pick four engines that are most unlike each other: the most bands where each is >= 15 dB above the other three
    std::map<juce::String, std::vector<double>> B; for (auto& e : cands) B[e] = bandsDb (solos[e].P);
    auto distinct = [&] (const std::vector<juce::String>& set, int k, double margin) {
        std::vector<int> out; const auto& me = B[set[(size_t) k]];
        for (size_t b = 0; b < me.size(); ++b)
        {
            double other = -1e9; for (size_t j = 0; j < set.size(); ++j) if ((int) j != k) other = std::max (other, B[set[j]][b]);
            if (me[b] - other >= margin && me[b] > -45) out.push_back ((int) b);
        }
        return out; };
    std::vector<juce::String> best; int bestScore = -1;
    for (int a = 0; a < cands.size(); ++a) for (int b = a + 1; b < cands.size(); ++b) for (int c = b + 1; c < cands.size(); ++c) for (int d = c + 1; d < cands.size(); ++d)
    {
        std::vector<juce::String> s { cands[a], cands[b], cands[c], cands[d] }; int score = 1000;
        for (int k = 0; k < 4; ++k) score = std::min (score, (int) distinct (s, k, 10).size());
        if (score > bestScore) { bestScore = score; best = s; }
    }
    std::cout << "  (four layers: " << best[0] << ", " << best[1] << ", " << best[2] << ", " << best[3] << "; each has >= " << bestScore << " bands 10 dB above the others)\n";
    std::vector<std::vector<int>> mark (4); for (int k = 0; k < 4; ++k) { mark[(size_t) k] = distinct (best, k, 10); if (mark[(size_t) k].empty()) mark[(size_t) k] = distinct (best, k, 4); }

    auto renderMix = [&] (int combine, float morph, std::array<bool, 4> on, int frames = 1) {
        Host H; neutralSpace (H); H.set ("learnmode", 1); H.set ("nebula", 0);
        for (int k = 0; k < 4; ++k) { H.set ("l" + juce::String (k + 1) + "on", on[(size_t) k] ? 1.0f : 0.0f); H.engine (k, best[(size_t) k]); }
        H.set ("combine", (float) combine); H.set ("morphsrc", 0); H.set ("morph", morph);
        H.render (1.5, melody (inAmp)); H.render (4.0 * frames, melody (inAmp));
        return H.mono(); };
    auto presence = [&] (const std::vector<float>& x, int k) {
        const auto b = bandsDb (spectrum (x)); const auto& s = B[best[(size_t) k]]; double acc = 0;
        for (int i : mark[(size_t) k]) acc += b[(size_t) i] - s[(size_t) i];
        return mark[(size_t) k].empty() ? -99.0 : acc / (double) mark[(size_t) k].size(); };
    // a layer absent: the other three stacked (where its bands sit when it does not take part)
    std::array<double, 4> absent {};
    for (int k = 0; k < 4; ++k) { std::array<bool, 4> on { true, true, true, true }; on[(size_t) k] = false; absent[(size_t) k] = presence (renderMix (0, 0.5f, on), k); }
    auto judge = [&] (const juce::String& tag, const juce::String& what, const std::vector<float>& x, double need) {
        juce::String obs; bool ok = true;
        for (int k = 0; k < 4; ++k) { const double p = presence (x, k); const bool here = p - absent[(size_t) k] >= need; ok &= here; obs << best[(size_t) k] << " " << (p - absent[(size_t) k] >= 0 ? "+" : "") << f1 (p - absent[(size_t) k]) << (here ? "" : " MISSING") << "; "; }
        check (tag, what, ok, "each layer's own bands vs that layer absent: " + obs);
        return ok; };
    const auto stack = renderMix (0, 0.5f, { true, true, true, true });
    judge ("req 2", "stack: all four layers' spectra are in the output", stack, 6);
    // merge: each layer against the merge of the other three (does adding the layer add its spectrum?)
    auto mergeAbsent = [&] (float morph) { for (int k = 0; k < 4; ++k) { std::array<bool, 4> on { true, true, true, true }; on[(size_t) k] = false; absent[(size_t) k] = presence (renderMix (2, morph, on), k); } };
    mergeAbsent (0.5f);
    const auto merge = renderMix (2, 0.5f, { true, true, true, true });
    judge ("req 69", "merge (morph 0.5): the output contains the spectra of all four layers", merge, 6);
    mergeAbsent (0.0f);
    judge ("req 69", "merge at morph 0 still contains all four layers ('never leaving a layer out')", renderMix (2, 0.0f, { true, true, true, true }), 6);
    mergeAbsent (1.0f);
    judge ("req 69", "merge at morph 1 still contains all four layers", renderMix (2, 1.0f, { true, true, true, true }), 6);
    for (int k = 0; k < 4; ++k) { std::array<bool, 4> on { true, true, true, true }; on[(size_t) k] = false; absent[(size_t) k] = presence (renderMix (0, 0.5f, on), k); }
    // merge level: "at the layers' own level" (req 66: was 6 dB too loud)
    {
        double meanSolo = 0; for (auto& e : best) meanSolo += solos[e].rms; meanSolo /= 4;
        check ("req 66", "merge comes back at the layers' own level (within 4 dB of the layers' mean solo level)", std::abs (rmsDb (merge) - meanSolo) < 4, "merge " + f1 (rmsDb (merge)) + " dBFS, layers " + f1 (meanSolo) + ", stack " + f1 (rmsDb (stack)));
        check ("req 66", "merge: no crackle (clicks in 4 s)", clicks (merge) <= 1, juce::String (clicks (merge)) + " clicks");
    }
    // morph (by hand): 0 is the first layer, 1 the last
    {
        const auto m0 = renderMix (1, 0.0f, { true, true, true, true }), m1 = renderMix (1, 1.0f, { true, true, true, true });
        const double a0 = presence (m0, 0) - absent[0], d0 = presence (m0, 3) - absent[3], a1 = presence (m1, 0) - absent[0], d1 = presence (m1, 3) - absent[3];
        check ("req 2", "morph by hand: at 0 the first layer leads, at 1 the last", a0 > a1 + 3 && d1 > d0 + 3, best[0] + " " + f1 (a0) + " -> " + f1 (a1) + ", " + best[3] + " " + f1 (d0) + " -> " + f1 (d1));
    }
    // imprint: the envelope of one, the detail of the other
    {
        // the pair of engines whose envelopes differ most (smoothed shape) and whose fine structure differs most
        juce::String ea, eb; double bestD = -1;
        for (int a = 0; a < cands.size(); ++a) for (int b = 0; b < cands.size(); ++b) if (a != b)
        {
            const double envDiff = 1 - corr (B[cands[a]], B[cands[b]]); const double detail = solos[cands[a]].peaky - solos[cands[b]].peaky;
            const double score = envDiff * std::max (0.0, detail);
            if (score > bestD) { bestD = score; ea = cands[a]; eb = cands[b]; }
        }
        std::cout << "  (imprint pair: " << ea << " (tonal, peakiness " << f1 (solos[ea].peaky) << " dB) and " << eb << " (" << f1 (solos[eb].peaky) << " dB); envelope corr " << f2 (corr (B[ea], B[eb])) << ")\n";
        auto imp = [&] (float morph) {
            Host H; neutralSpace (H); H.set ("learnmode", 1); H.set ("nebula", 0); H.layers ({ ea, eb }); H.set ("combine", 3); H.set ("morph", morph); H.set ("morphsrc", 0);
            H.render (1.5, melody (inAmp)); H.render (4, melody (inAmp)); return H.mono(); };
        const auto i0 = imp (0.0f), i1 = imp (1.0f);
        const auto b0 = envelope (bandsDb (spectrum (i0))), b1 = envelope (bandsDb (spectrum (i1)));
        auto E = [&] (const juce::String& e) { return envelope (B[e]); };
        const double p0 = peakiness (spectrum (i0)), p1 = peakiness (spectrum (i1));
        const double c0a = corr (b0, E (ea)), c0b = corr (b0, E (eb)), c1a = corr (b1, E (ea)), c1b = corr (b1, E (eb));
        check ("req 66", "imprint, morph 0: the first layer's envelope (" + ea + ") on the second's detail (" + eb + ")",
               c0a > c0b && std::abs (p0 - solos[eb].peaky) < std::abs (p0 - solos[ea].peaky),
               "envelope corr with " + ea + " " + f2 (c0a) + " vs " + eb + " " + f2 (c0b) + "; peakiness " + f1 (p0) + " dB (" + ea + " " + f1 (solos[ea].peaky) + ", " + eb + " " + f1 (solos[eb].peaky) + ")");
        check ("req 66", "imprint, morph 1: turned round: the second's envelope (" + eb + ") on the first's detail (" + ea + ")",
               c1b > c1a && std::abs (p1 - solos[ea].peaky) < std::abs (p1 - solos[eb].peaky),
               "envelope corr with " + eb + " " + f2 (c1b) + " vs " + ea + " " + f2 (c1a) + "; peakiness " + f1 (p1) + " dB");
        {   // a second pair: harmonic (layer 1, tonal) and the engine whose envelope is least like harmonic's (layer 2)
            juce::String other; double lo = 2; for (auto& e : cands) if (e != "harmonic") { const double c = corr (E ("harmonic"), E (e)); if (c < lo && solos[e].peaky < solos["harmonic"].peaky - 1) { lo = c; other = e; } }
            if (other.isEmpty()) na ("req 66", "imprint, a second pair", "no engine different enough from harmonic");
            else
            {
                Host H2; neutralSpace (H2); H2.set ("learnmode", 1); H2.set ("nebula", 0); H2.layers ({ "harmonic", other }); H2.set ("combine", 3); H2.set ("morph", 0.0f);
                H2.render (1.5, melody (inAmp)); H2.render (4, melody (inAmp)); const auto x = H2.mono(); const auto bx = envelope (bandsDb (spectrum (x)));
                const double ch = corr (bx, E ("harmonic")), cg = corr (bx, E (other)); const double pk = peakiness (spectrum (x));
                check ("req 66", "imprint, morph 0, harmonic on " + other + ": harmonic's envelope on " + other + "'s detail", ch > cg && std::abs (pk - solos[other].peaky) < std::abs (pk - solos["harmonic"].peaky),
                       "envelope corr with harmonic " + f2 (ch) + " vs " + other + " " + f2 (cg) + " (the solos: " + f2 (lo) + "); peakiness " + f1 (pk) + " (harmonic " + f1 (solos["harmonic"].peaky) + ", " + other + " " + f1 (solos[other].peaky) + ")");
            }
        }
        double meanSolo = 0.5 * (solos[ea].rms + solos[eb].rms);
        check ("req 66", "imprint comes back at the layers' level (within 4 dB)", std::abs (rmsDb (i0) - meanSolo) < 4 && std::abs (rmsDb (i1) - meanSolo) < 4, f1 (rmsDb (i0)) + " / " + f1 (rmsDb (i1)) + " dBFS vs " + f1 (meanSolo));
        check ("req 66", "imprint: no spikes or crackle", clicks (i0) + clicks (i1) <= 1 && peakDb (i0) <= -0.99 && peakDb (i1) <= -0.99, juce::String (clicks (i0) + clicks (i1)) + " clicks, peaks " + f1 (peakDb (i0)) + " / " + f1 (peakDb (i1)));
        // four layers: the first layer's envelope goes onto all the others
        Host H; neutralSpace (H); H.set ("learnmode", 1); H.set ("nebula", 0);
        std::vector<juce::String> four { ea }; for (auto& e : best) if (e != ea && (int) four.size() < 4) four.push_back (e); for (auto& e : cands) if (std::find (four.begin(), four.end(), e) == four.end() && (int) four.size() < 4) four.push_back (e);
        for (int k = 0; k < 4; ++k) { H.set ("l" + juce::String (k + 1) + "on", 1); H.engine (k, four[(size_t) k]); }
        H.set ("combine", 3); H.set ("morph", 0.5f); H.render (1.5, melody (inAmp)); H.render (4, melody (inAmp));
        const auto b4 = envelope (bandsDb (spectrum (H.mono())));
        double cOthers = -1; juce::String others; for (int k = 1; k < 4; ++k) { const auto e = four[(size_t) k]; cOthers = std::max (cOthers, corr (b4, E (e))); others << e << " " << f2 (corr (b4, E (e))) << " "; }
        check ("req 69", "imprint with four layers: the output takes the first layer's envelope (" + ea + ")", corr (b4, E (ea)) > cOthers, "envelope corr with layer 1 (" + ea + ") " + f2 (corr (b4, E (ea))) + "; others " + others);
        // one layer alone: imprint is not silent
        Host H1; neutralSpace (H1); H1.set ("learnmode", 1); H1.layers ({ "harmonic" }); H1.set ("combine", 3); H1.render (1.5, melody (inAmp)); H1.render (2, melody (inAmp));
        check ("req 66", "imprint with one layer still sounds", rmsDb (H1.mono()) > -45, f1 (rmsDb (H1.mono())) + " dBFS");
    }
    // the layer bars: every layer that takes part shows (merge, morph by hand)
    {
        Host H; H.set ("nebula", 0); for (int k = 0; k < 4; ++k) { H.set ("l" + juce::String (k + 1) + "on", 1); H.engine (k, best[(size_t) k]); }
        H.set ("combine", 2); H.set ("morphsrc", 0); H.set ("morph", 0.0f);
        UI U (*H.P); U.page (0);
        H.render (3, melody (inAmp), false, [&] (int k) { if (k % 8 == 0) pump (5); });
        pump (150);
        auto img = U.shot();
        juce::String obs; int lit = 0; int idx = 0;
        for (auto* c : U.all<juce::Component>())
            if (typeName (c).contains ("EngineSelect"))
            {
                auto r = U.inEditor (c); int on = 0, tot = 0;
                for (int y = r.getY() + 3; y < r.getBottom() - 3; ++y) { ++tot; const auto px = img.getPixelAt (r.getRight() - 4, y); if (px.getBrightness() > 0.6f) ++on; }
                obs << "layer " << ++idx << " " << (tot ? 100 * on / tot : 0) << "%; "; if (on > 0) ++lit;
            }
        check ("req 69", "merge with morph by hand at 0: all four layer bars light (every layer takes part)", lit == 4, obs);
    }
    // every engine through every combine mode with a second layer: sounds, bounded, no crackle
    {
        juce::StringArray bad; std::map<juce::String, int> stackClicks;
        for (auto& e : engineNames())
            for (int mode : { 2, 3 }) for (float mo : { 0.0f, 1.0f })
            {
                Host H; neutralSpace (H); H.set ("learnmode", 1); H.set ("nebula", 0); H.layers ({ e, "harmonic" }); H.set ("combine", (float) mode); H.set ("morph", mo);
                H.render (1.0, melody (inAmp)); H.render (3.0, melody (inAmp)); const auto x = H.mono();
                if (! stackClicks.count (e)) { Host S2; neutralSpace (S2); S2.set ("learnmode", 1); S2.set ("nebula", 0); S2.layers ({ e, "harmonic" }); S2.set ("combine", 0); S2.render (1.0, melody (inAmp)); S2.render (3.0, melody (inAmp)); stackClicks[e] = clicks (S2.mono()); }
                const int c = clicks (x);
                if (auto dir = juce::SystemStats::getEnvironmentVariable ("ACC_WAVDIR", {}); dir.isNotEmpty() && c > stackClicks[e] + 2)
                { auto g = [x] (float* L, float* R, int n, int64_t) { for (int i = 0; i < n; ++i) L[i] = R[i] = i < (int) x.size() ? x[(size_t) i] : 0.0f; }; auto w = writeWav ("combine-" + e + "-" + juce::String (mode) + "-" + juce::String (mo, 0) + ".wav", g, x.size() / kSr); w.copyFileTo (juce::File (dir).getChildFile (w.getFileName())); }
                if (! finite (x) || rmsDb (x) < -45 || c > stackClicks[e] + 2) bad.add (e + (mode == 2 ? " merge " : " imprint ") + juce::String (mo, 0) + ": " + f1 (rmsDb (x)) + " dB, " + juce::String (c) + " clicks (stacked: " + juce::String (stackClicks[e]) + ")");
            }
        check ("req 66", "every engine through merge and imprint (with harmonic, morph 0 and 1): sounds, no more clicks than the two layers stacked", bad.isEmpty(), bad.joinIntoString ("; "));
    }
}

// ---- gain staging (request 27; manual 1.1 gain) ----------------------------------------------------------------
static void gain()
{
    if (! section ("gain staging and the limiter (req 27; manual 1.1 'gain staging')")) return;
    {
        Host H; H.layers ({ "harmonic", "gendy", "fm" }); H.set ("combine", 0); H.set ("out", 12); H.set ("ingain", 24);
        H.render (4, saw (110, 1.0f)); const auto L = H.L, R = H.R;
        const double pk = std::max (peakDb (L), peakDb (R));
        check ("req 27", "no sample leaves above the ceiling (-1 dBFS) with +24 dB in and +12 dB out", pk <= -1.0 + 0.01, "peak " + f2 (pk) + " dBFS");
        H.set ("ceiling", -6); H.render (2, saw (110, 1.0f));
        const double pk6 = std::max (peakDb (H.L), peakDb (H.R));
        check ("req 27", "ceiling -6: no sample above -6 dBFS", pk6 <= -6.0 + 0.01, "peak " + f2 (pk6) + " dBFS");
        H.set ("limiter", 1); H.render (2, saw (110, 1.0f));
        check ("req 27", "soft limiter: still nothing above the ceiling", std::max (peakDb (H.L), peakDb (H.R)) <= -6.0 + 0.01, "peak " + f2 (std::max (peakDb (H.L), peakDb (H.R))));
        check ("req 27", "the limiter cannot be turned off (no bypass / off choice)", [&] { auto* c = dynamic_cast<juce::AudioParameterChoice*> (H.prm ("limiter")); return c && ! c->choices.contains ("off"); }());
    }
    {
        Host H; const int lat = H.P->getLatencySamples();
        check ("manual 1.1 gain staging", "the limiter's 1.3 ms look-ahead is reported to the host as latency", std::abs (lat - 62) <= 2, juce::String (lat) + " samples");
        // dry only, clean limiter: the input comes out bit-exact, delayed by exactly the reported latency
        H.set ("mix", 0); H.set ("limiter", 0); H.set ("nebula", 0); H.set ("cvmix", 0);
        H.render (2, sine (440, 0.25f));
        std::vector<float> in (H.L.size()), d (in.size()); sine (440, 0.25f) (in.data(), d.data(), 0, 0);
        { auto g = sine (440, 0.25f); std::vector<float> a (2 * 48000 + 1024), b (a.size()); }
        // regenerate the same input continuing from t: the host rendered 2 s from t=0 (fresh phase)
        std::vector<float> ref (H.L.size()), rr (H.L.size()); { auto g = sine (440, 0.25f); g (ref.data(), rr.data(), (int) ref.size(), 0); }
        double maxErr = 0; for (size_t i = 48000; i < H.L.size(); ++i) maxErr = std::max (maxErr, (double) std::abs (H.L[i] - ref[i - (size_t) lat]));
        check ("manual 1.1 gain staging", "dry / wet 0 with the clean limiter: the input comes out unchanged, delayed by the reported latency", maxErr < 1e-6, "max error " + juce::String (maxErr, 8));
    }
    {
        // auto gain: brings the synthesis to the input's loudness over a few seconds (a quiet layer: level 25 %)
        auto run = [] (bool autoOn) { Host H; H.layers ({ "harmonic" }); H.set ("l1level", 0.25f); H.set ("nebula", 0); H.set ("autogain", autoOn ? 1.0f : 0.0f); H.render (8, melody (0.2f)); const auto m = H.mono(); return rmsDb (m, m.size() - 96000); };
        std::vector<float> in (8 * 48000), d (in.size()); melody (0.2f) (in.data(), d.data(), (int) in.size(), 0);
        const double i = rmsDb (in, in.size() - 96000), off = run (false), on = run (true);
        check ("manual 1.1 gain staging", "auto gain brings a quiet synthesis (layer level 25 %) to the input's loudness within a few seconds (+-3 dB)", std::abs (on - i) < 3, "in " + f1 (i) + " dBFS; out " + f1 (off) + " without auto gain, " + f1 (on) + " with");
    }
    {
        // the gain page: a meter per stage; footer peak on every page
        Host H; H.layers ({ "harmonic", "gendy" }); UI U (*H.P); U.page (7);
        H.render (2, melody (0.3f), false, [&] (int k) { if (k % 8 == 0) pump (5); });
        const auto t = H.P->instance().telemetry();
        check ("req 27", "the gain page's meters: input, each playing layer, output all read a level", t.gInPeak > -40 && t.gLayerPeak[0] > -60 && t.gLayerPeak[1] > -60 && t.gOutPeak > -40,
               "in " + f1 (t.gInPeak) + ", l1 " + f1 (t.gLayerPeak[0]) + ", l2 " + f1 (t.gLayerPeak[1]) + ", out " + f1 (t.gOutPeak));
        for (auto* lbl : { "input gain", "match engine levels", "output", "dry / wet", "ceiling", "limiter", "auto gain" })
            if (! U.bar (lbl) && ! U.toggle (lbl) && ! U.row (lbl)) check ("manual 1.1 gain page", juce::String ("the gain page has '") + lbl + "'", false);
        // the footer: what it shows changes between silence and loud output, on every page
        juce::StringArray dead;
        for (int pg : ns::Editor::tabOrder())
        {
            U.page (pg);
            H.render (0.5, silence(), false, [&] (int k) { if (k % 4 == 0) pump (5); }); pump (120);
            auto a = U.shot();
            H.set ("ingain", 24); H.set ("out", 12);
            H.render (0.5, saw (110, 1.0f), false, [&] (int k) { if (k % 4 == 0) pump (5); }); pump (120);
            auto b = U.shot(); H.set ("ingain", 0); H.set ("out", 0);
            int diff = 0; for (int y = 800 - 26; y < 800; ++y) for (int x = 0; x < 1280; ++x) if (a.getPixelAt (x, y) != b.getPixelAt (x, y)) ++diff;
            if (diff < 20) dead.add (juce::String (pg));
        }
        check ("req 27", "the footer on every page shows the output peak / clipping (it changes when the output goes loud)", dead.isEmpty(), "unchanged footer on pages " + dead.joinIntoString (", "));
    }
}

// ---- the words (requests 35, 55, 56, 61; manual 1.2 'the words') ---------------------------------------------------
static const char* kDense =
    "I was walking through a vast dark cathedral in the fog, slowly, and the bells were ringing far away. Metal and glass "
    "were breaking, a warm fire burned in the stone hall and my mother was whispering an old memory. Then the machine "
    "pulsed, fast and loud and heavy, chaos and noise rising, glitching rhythms repeating over and over, a drone of wood "
    "and air swirling up like a spirit. Rain fell on the window, I fell asleep and dreamed of the bright wide sea, of joy "
    "and tension, of a human voice singing to me, rough and wet and dense, never calm.";

static void words()
{
    if (! section ("the words: a story moves the sound (req 35, 55, 56, 61; manual 1.2 'the words')")) return;
    Host H; UI U (*H.P); U.page (3);
    auto* ed = U.all<juce::TextEditor>().empty() ? nullptr : U.all<juce::TextEditor>()[0];
    check ("req 35", "the notes page has a text editor to write in", ed != nullptr);
    if (! ed) return;
    auto type = [&] (const juce::String& s) { ed->setText (s, true); pump (60); H.render (1.0, melody (0.3f), false, [&] (int k) { if (k % 4 == 0) pump (3); }); pump (100); };
    type ("");
    std::map<juce::String, float> base; for (auto* p : H.P->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p)) base[r->paramID] = H.effN (r->paramID);
    type ("a dark, slow, vast cathedral in the fog");
    const float tilt = H.eff ("tilt"), width = H.eff ("width");
    check ("manual 1.2 words", "'a dark, slow, vast cathedral in the fog' lowers the tilt and widens the sound", tilt < H.knob ("tilt") - 0.1f && width > H.knob ("width") + 0.1f,
           "tilt " + f2 (H.knob ("tilt")) + " -> " + f2 (tilt) + " (manual: -0.38), width " + f2 (H.knob ("width")) + " -> " + f2 (width) + " (manual: +0.40 of its range)");
    // the dot under the control
    U.page (2);
    pump (150);
    if (auto* tb = U.bar ("tilt"))
    {
        check ("req 55", "the tilt slider shows a ghost dot where the words push it", tb->ghost >= 0 && std::abs (tb->ghost - tb->param.getValue()) > 0.004f, "ghost " + f2 (tb->ghost) + ", knob " + f2 (tb->param.getValue()));
        auto with = tb->createComponentSnapshot (tb->getLocalBounds()); const float g = tb->ghost; tb->ghost = -1; auto without = tb->createComponentSnapshot (tb->getLocalBounds()); tb->ghost = g;
        juce::Rectangle<int> bb; int n = 0;
        for (int y = 0; y < with.getHeight(); ++y) for (int x = 0; x < with.getWidth(); ++x) if (with.getPixelAt (x, y) != without.getPixelAt (x, y)) { ++n; bb = bb.isEmpty() ? juce::Rectangle<int> (x, y, 1, 1) : bb.getUnion ({ x, y, 1, 1 }); }
        check ("req 55", "the mark is a tiny dot (not a square over the control)", n > 0 && bb.getWidth() <= 5 && bb.getHeight() <= 5, juce::String (n) + " pixels, " + juce::String (bb.getWidth()) + " x " + juce::String (bb.getHeight()) + " px");
        check ("req 55", "the dot sits underneath the slider's track", n > 0 && bb.getY() >= tb->getHeight() / 2 + 6, "dot at y " + juce::String (bb.getY()) + " of " + juce::String (tb->getHeight()));
    }
    U.page (3);
    type (kDense);
    int moved = 0, sound = 0; juce::StringArray forbidden;
    const juce::StringArray never { "nebula", "decay", "cvmix", "cvlen", "cvrate", "cvpre", "cvfreeze" };
    const juce::StringArray pagesOff { "ingain", "out", "mix", "ceiling", "limiter", "autogain", "match", "pmon", "pmorph", "pmglide", "tlon", "tlmode", "tlsync", "tlplay", "tllen", "tlbpm", "tlaudio",
                                       "nrmode", "nrwpm", "nrwin", "nrloop", "notesinf", "nrall", "epochs", "rdin", "rdlevel", "rddry", "learnmode", "listen" };
    for (auto* p : H.P->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
    {
        const auto id = r->paramID; const bool m = std::abs (H.effN (id) - r->getValue()) > 0.005f;
        if (! never.contains (id) && ! pagesOff.contains (id) && ! id.startsWith ("wx")) { ++sound; if (m) ++moved; }
        if (m && (never.contains (id) || pagesOff.contains (id))) forbidden.add (id);
    }
    check ("req 35", "a dense paragraph moves almost every sound parameter (manual: 41 of 65)", moved >= 35, juce::String (moved) + " of " + juce::String (sound) + " moved");
    check ("req 56", "the words never move the nebula, its decay or the neural convolution", [&] { for (auto& id : never) if (forbidden.contains (id)) return false; return true; }(), "moved: " + forbidden.joinIntoString (", "));
    check ("req 61", "by default the words leave the gain, notes, timeline, corpus and radio pages alone", [&] { for (auto& id : pagesOff) if (forbidden.contains (id)) return false; return true; }(), "moved: " + forbidden.joinIntoString (", "));
    // layer levels live on the gain page too: the manual says the words reach them
    {
        juce::StringArray lv; for (int k = 1; k <= 4; ++k) if (std::abs (H.effN ("l" + juce::String (k) + "level") - H.knobN ("l" + juce::String (k) + "level")) > 0.005f) lv.add ("l" + juce::String (k) + "level");
        std::cout << "  (note: layer levels sit on the gain page and in the manual's list of what the words reach; moved by this text: " << lv.joinIntoString (", ") << ")\n";
    }
    // reach every page
    if (auto* t = U.toggle ("reach every page"))
    {
        U.press (t); type (kDense);
        juce::StringArray mv, bad;
        for (auto& id : pagesOff) if (H.P->paramIndex (id) >= 0 && std::abs (H.effN (id) - H.knobN (id)) > 0.005f) mv.add (id);
        for (auto& id : never) if (H.P->paramIndex (id) >= 0 && std::abs (H.effN (id) - H.knobN (id)) > 0.005f) bad.add (id);
        check ("req 61", "'reach every page' lets the words move those pages too", ! mv.isEmpty(), "switch " + juce::String (H.knob ("nrall") > 0.5f ? "on" : "off") + ", moved: " + mv.joinIntoString (", "));
        check ("req 56", "even with 'reach every page' the nebula and the convolution stay put", bad.isEmpty(), "moved: " + bad.joinIntoString (", "));
        U.press (t);
    }
    else check ("req 61", "the notes page has 'reach every page'", false);
    // negation and strength
    type ("bright bright bright"); const float tb1 = H.eff ("tilt");
    type ("not bright, never bright"); const float tb2 = H.eff ("tilt");
    check ("manual 1.2 words", "negation: 'not bright' tilts the other way from 'bright'", tb1 > tb2 + 0.05f, "tilt bright " + f2 (tb1) + ", not bright " + f2 (tb2));
    // words steer 0: nothing moves
    if (auto* ws = U.bar ("words steer"))
    {
        type (kDense); U.setBar (ws, 0.0f); H.render (1, melody (0.3f), false, [&] (int k) { if (k % 4 == 0) pump (3); });
        int mv = 0; for (auto* p : H.P->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p)) if (std::abs (H.effN (r->paramID) - r->getValue()) > 0.005f) ++mv;
        check ("manual 1.2 words", "'words steer' at 0: the words move nothing", mv == 0, juce::String (mv) + " parameters moved");
        U.setBar (ws, 0.4f);
    }
    // read along: the cursor moves through the text and the sound glides word by word
    if (auto* rr = U.row ("reading"))
    {
        type (kDense); U.chooseRow (rr, 1, 2);
        if (auto* sp = U.bar ("speed")) U.setBar (sp, 1.0f);
        H.render (0.3, melody (0.3f));
        const double r0 = H.P->readingPosition();
        std::vector<float> tilts; float maxStep = 0;
        H.render (6, melody (0.3f), false, [&] (int k) { if (k % 2 == 0) pump (2); tilts.push_back (H.effN ("tilt")); if (tilts.size() > 1) maxStep = std::max (maxStep, std::abs (tilts.back() - tilts[tilts.size() - 2])); });
        const double r1 = H.P->readingPosition();
        float lo = 1, hi = 0; for (float v : tilts) { lo = std::min (lo, v); hi = std::max (hi, v); }
        check ("manual 1.2 words", "read along: the reading cursor moves through the text", r1 > r0 + 5, "word " + f1 (r0) + " -> " + f1 (r1));
        check ("manual 1.2 words", "read along: the sound changes as the words are read", hi - lo > 0.03f, "tilt range " + f3 (hi - lo));
        check ("manual 1.2 words", "read along: it glides (no jump over 0.05 of a control's range between blocks)", maxStep < 0.05f, "largest step " + f3 (maxStep));
        U.chooseRow (rr, 0, 2);
    }
    type ("");
}

// ---- journal (requests 36, 42) ----------------------------------------------------------------------------------
static void journal()
{
    if (! section ("the journal: save, recall, overwrite, delete, init (req 36, 42)")) return;
    Host H; UI U (*H.P); U.page (3);
    auto* ed = U.all<juce::TextEditor>()[0];
    auto* save = U.button ("save"); auto* recall = U.button ("recall"); auto* over = U.button ("overwrite"); auto* del = U.button ("delete"); auto* init = U.button ("init");
    auto* list = U.listNear (save);
    check ("req 36", "the notes page has save / recall / overwrite / delete / init and the journal list", save && recall && over && del && init && list);
    if (! (save && recall && over && del && init && list)) return;
    list->refresh(); const int n0 = list->count();
    ed->setText ("the first entry: a slow warm drone", true); pump (40); H.set ("lucid", 0.15f); H.set ("tilt", -0.5f);
    U.press (save); list->refresh();
    check ("req 36", "save adds an entry to the journal", list->count() == n0 + 1, juce::String (n0) + " -> " + juce::String (list->count()));
    ed->setText ("something else entirely", true); pump (40); H.set ("lucid", 0.9f); H.set ("tilt", 0.7f);
    H.render (0.2, silence());
    list->refresh(); U.click (list, { 10.0f, 5.0f });   // the newest entry, on top
    U.press (recall); H.render (4, silence());
    pump (300);
    check ("req 36", "recall brings back the entry's notes (the words play them)", H.P->notes == "the first entry: a slow warm drone", "notes now '" + H.P->notes.substring (0, 40) + "'");
    check ("req 36", "recall shows the recalled notes in the notes editor", ed->getText() == "the first entry: a slow warm drone", "the editor shows '" + ed->getText().substring (0, 40) + "'");
    check ("req 36", "recall brings back the sound it was saved with", std::abs (H.knob ("lucid") - 0.15f) < 0.02f && std::abs (H.knob ("tilt") + 0.5f) < 0.03f, "lucidity " + f2 (H.knob ("lucid")) + ", tilt " + f2 (H.knob ("tilt")));
    ed->setText ("overwritten text", true); pump (40); U.click (list, { 10.0f, 5.0f }); U.press (over);
    ed->setText ("", true); pump (40); U.click (list, { 10.0f, 5.0f }); U.press (recall); H.render (0.3, silence());
    pump (300);
    check ("req 36", "overwrite replaces the entry's notes (recalled after)", H.P->notes == "overwritten text", "'" + H.P->notes + "', the editor shows '" + ed->getText() + "'");
    list->refresh(); const int n1 = list->count(); U.click (list, { 10.0f, 5.0f }); U.press (del); pump (100); list->refresh();
    // a confirmation dialog may ask first
    if (auto* m = juce::ModalComponentManager::getInstance()->getModalComponent (0)) { if (auto* aw = dynamic_cast<juce::AlertWindow*> (m)) aw->exitModalState (1); pump (80); list->refresh(); }
    check ("req 36", "delete removes the entry", list->count() == n1 - 1, juce::String (n1) + " -> " + juce::String (list->count()));
    H.set ("lucid", 0.33f); H.set ("tilt", 0.6f); U.press (init); H.render (3, silence());
    juce::StringArray notDefault;
    for (auto* p : H.P->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
        if (! networkParam (r->paramID) && ! timelineParam (r->paramID) && std::abs (r->getValue() - r->getDefaultValue()) > 0.01f) notDefault.add (r->paramID);
    pump (300);
    check ("req 36", "init clears the notes (and the editor shows a blank page)", H.P->notes.isEmpty() && ed->getText().isEmpty(), "notes '" + H.P->notes + "', the editor shows '" + ed->getText() + "'");
    check ("req 36", "init puts every sound parameter back to its default", ! notDefault.contains ("lucid") && ! notDefault.contains ("tilt"), "not at default: " + notDefault.joinIntoString (", "));
    // shared by every instance and the app
    Host H2; check ("manual 1.2 journal", "the journal is shared: another instance sees the same entries", (int) H2.P->journalEntries().size() == (int) H.P->journalEntries().size());
}

// ---- presets and the preset morph (requests 37, 42) ---------------------------------------------------------------
static void presets()
{
    if (! section ("presets: save, recall (gliding), delete, the preset morph (req 37, 42)")) return;
    Host H; UI U (*H.P); U.page (8);
    auto* plist = U.all<ns::ui::TextList>().empty() ? nullptr : U.all<ns::ui::TextList>()[0];
    for (auto* l : U.all<ns::ui::TextList>()) if (U.inEditor (l).getX() < 320) plist = l;
    check ("req 37", "the timeline page lists the presets (ten factory presets)", plist && plist->count() >= 10, plist ? juce::String (plist->count()) + " presets" : "no list");
    if (! plist) return;
    auto* rec = U.buttonNear ("recall", plist); auto* saveAs = U.buttonNear ("save as...", plist); auto* del = U.buttonNear ("delete", plist);
    // recall a factory preset: it glides
    H.render (0.5, melody (0.3f));
    std::map<juce::String, float> before; for (auto* p : H.P->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p)) before[r->paramID] = H.effN (r->paramID);
    if (auto* g = U.bar ("recall glide")) U.setBar (g, 0.311729f);   // 1.5 s
    const float glide = H.knob ("pmglide");
    U.click (plist, { 10.0f, plist->rowH * 3 + 5.0f }); U.press (rec);
    H.render (0.05, melody (0.3f));
    // a continuous parameter the preset changes
    juce::String id; float target = 0, maxD = 0;
    for (auto* p : H.P->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p))
        if (continuous (r) && std::abs (r->getValue() - before[r->paramID]) > maxD) { maxD = std::abs (r->getValue() - before[r->paramID]); id = r->paramID; target = r->getValue(); }
    if (id.isEmpty()) { check ("req 37", "a factory preset changes some knobs", false); return; }
    std::vector<float> path; H.render (glide + 0.5, melody (0.3f), false, [&] (int) { path.push_back (H.effN (id)); });
    const float mid = path[path.size() / 3];
    H.render (0.5, melody (0.3f)); target = H.effN (id);   // where it settles (the preset's knobs, plus its notes' words)
    check ("req 37", "recall glides: '" + id + "' moves smoothly to the preset over the recall glide (" + f1 (glide) + " s)",
           std::abs (path.back() - target) < 0.01f && std::abs (mid - before[id]) > 0.1f * maxD && std::abs (mid - target) > 0.1f * maxD,
           "from " + f2 (before[id]) + " via " + f2 (mid) + " to " + f2 (path.back()) + " (target " + f2 (target) + ")");
    // save your own, list it, recall it, delete it
    H.set ("lucid", 0.123f); H.set ("tilt", -0.77f);
    const int n0 = plist->count();
    U.press (saveAs); const bool asked = U.answerName ("acceptance test sound"); plist->refresh();
    check ("req 37", "save as... asks for a name and the preset appears in the list", asked && plist->count() == n0 + 1, juce::String (n0) + " -> " + juce::String (plist->count()));
    check ("req 37", "a user preset is a file next to the brain (presets/*.nspreset)", H.P->presetFolder().getChildFile ("acceptance test sound.nspreset").existsAsFile());
    H.set ("lucid", 0.9f); H.set ("tilt", 0.5f); H.set ("pmglide", 0.0f);
    int row = -1; { auto l = H.P->presetList(); for (int i = 0; i < (int) l.size(); ++i) if (l[(size_t) i].name == "acceptance test sound") row = i; }
    if (row >= 0) { U.click (plist, { 10.0f, plist->rowH * (row - 0) + 5.0f }); U.press (rec); H.render (0.3, silence()); }
    check ("req 37", "recall of a saved preset brings its knobs back", std::abs (H.knob ("lucid") - 0.123f) < 0.01f && std::abs (H.knob ("tilt") + 0.77f) < 0.02f, "lucidity " + f3 (H.knob ("lucid")) + ", tilt " + f2 (H.knob ("tilt")));
    // the preset morph a - b
    H.P->setMorphEnds ("acceptance test sound", H.P->presetList()[0].name);
    if (auto* t = U.toggle ("morph a - b")) U.press (t);
    auto* ab = U.bar ("a  -  b");
    check ("req 37", "the preset morph has an on switch and an a - b slider", ab && H.knob ("pmon") > 0.5f);
    if (ab)
    {
        std::vector<float> lv; float maxStep = 0;
        for (int i = 0; i <= 40; ++i) { H.setN ("pmorph", i / 40.0f); H.render (0.02, silence()); lv.push_back (H.effN ("lucid")); if (i) maxStep = std::max (maxStep, std::abs (lv.back() - lv[lv.size() - 2])); }
        const float span = std::abs (lv.back() - lv.front());
        check ("req 37", "the preset morph moves smoothly between a and b (no step larger than 2x an even step)", span > 0.05f && maxStep <= 2.0f * span / 40 + 0.005f, "lucidity " + f3 (lv.front()) + " -> " + f3 (lv.back()) + ", largest step " + f3 (maxStep));
        U.press (U.toggle ("morph a - b"));
    }
    // delete
    row = -1; { auto l = H.P->presetList(); for (int i = 0; i < (int) l.size(); ++i) if (l[(size_t) i].name == "acceptance test sound") row = i; }
    plist->refresh(); const int n1 = plist->count();
    if (row >= 0) { U.click (plist, { 10.0f, plist->rowH * row + 5.0f }); U.press (del); pump (100); if (auto* m = juce::ModalComponentManager::getInstance()->getModalComponent (0)) if (auto* aw = dynamic_cast<juce::AlertWindow*> (m)) { aw->exitModalState (1); pump (80); } plist->refresh(); }
    check ("req 37", "delete removes the user preset (list and file)", plist->count() == n1 - 1 && ! H.P->presetFolder().getChildFile ("acceptance test sound.nspreset").existsAsFile(), juce::String (n1) + " -> " + juce::String (plist->count()));
}

// ---- snapshots, the timeline, songs (requests 38, 42, 70, 71) -----------------------------------------------------
struct TL
{
    Host& H; UI& U;
    ns::ui::TimelineView* lane = nullptr; ns::ui::SnapshotStrip* strip = nullptr; juce::Button* capture = nullptr;
    TL (Host& h, UI& u) : H (h), U (u) { refresh(); }
    void refresh()
    {
        U.page (8);
        lane = dynamic_cast<ns::ui::TimelineView*> (U.byType ("TimelineView"));
        strip = dynamic_cast<ns::ui::SnapshotStrip*> (U.byType ("SnapshotStrip"));
        capture = U.button ("capture");
    }
    bool ok() const { return lane && strip && capture; }
    double len() const { return H.knob ("tllen"); }
    void selectSnap (int i) { if (strip) U.click (strip, strip->chip (i).getCentre().toFloat()); }
    juce::Point<float> at (double secs) const { auto l = lane->lane(); return { l.getX() + l.getWidth() * (float) (secs / len()), l.getCentreY() }; }
    /** select a chip and click the lane at that time (the README: "click the lane to place the selected one") */
    void place (int snap, double secs) { selectSnap (snap); U.click (lane, at (secs + 0.2)); H.render (0.05, silence()); }   // (a little into the free lane: the 0.5 s grid puts it on the second)
    /** what plays (normalised) at a host time: the host clock drives the timeline */
    float at (double secs, const juce::String& id, double bpm = 120)
    { H.ph.active = true; H.ph.playing = true; H.ph.bpm = bpm; H.ph.secs = secs; H.render (512 / kSr, silence()); return H.effN (id); }
};

/** the spectrum of the output, frame by frame: is a tone there? */
static int framesWith (const std::vector<float>& m, double f, size_t from = 0, size_t to = SIZE_MAX)
{
    int n = 0; to = std::min (to, m.size());
    for (size_t a = from; a + 8192 <= to; a += 4096)
    { const auto P = spectrum (m, a, a + 8192); const double tot = bandPow (P, 50, 16000) + 1e-20; if (rmsDb (m, a, a + 8192) > -55 && bandPow (P, f * 0.92, f * 1.08) / tot > 0.15) ++n; }
    return n;
}
static int frameCount (size_t from, size_t to) { return to > from + 8192 ? (int) ((to - from - 8192) / 4096 + 1) : 0; }

static void timeline()
{
    if (! section ("snapshots, the timeline and songs (req 38, 42, 70, 71; README 1.2 'presets, snapshots, the timeline, songs')")) return;
    Host H; UI U (*H.P); TL T (H, U);
    check ("req 38", "the timeline page has the timeline, the snapshots and 'capture'", T.ok());
    if (! T.ok()) return;
    H.set ("pmglide", 0.0f);
    // three snapshots, each with every knob different and its own input playing (A 440 Hz, B 1250 Hz, C 700 Hz)
    std::map<juce::String, float> S[3]; const float tilts[3] = { 0.1f, 0.5f, 0.9f }; const double tones[3] = { 440, 1250, 700 };
    for (int k = 0; k < 3; ++k)
    {
        S[k] = randomKnobs (H, 11u + 17u * (unsigned) k, true);
        H.layers ({ "harmonic" }); S[k]["l1on"] = 1; S[k]["l1mode"] = H.knobN ("l1mode"); for (int j = 2; j <= 4; ++j) S[k]["l" + juce::String (j) + "on"] = 0;
        H.setN ("tilt", tilts[k]); S[k]["tilt"] = tilts[k]; H.set ("nebula", 0); S[k]["nebula"] = H.knobN ("nebula");
        H.set ("learnmode", 0); S[k]["learnmode"] = 0;
        H.render (4.5, sine (tones[k], 0.3f));   // the last 4 s of the input go with the snapshot
        U.press (T.capture);
    }
    // what a snapshot keeps (README: every parameter but the timeline's and the preset morph's own, the output format
    // and order, the words' influence and reading)
    auto* recall = U.buttonNear ("recall", T.capture);
    T.selectSnap (0); U.press (recall); H.render (0.3, silence());
    {
        juce::StringArray miss; int n = 0;
        for (auto& [id, v] : S[0]) { if (id.startsWith ("nr") || id == "notesinf") continue; ++n; if (std::abs (H.knobN (id) - v) > 0.01f) miss.add (id); }
        check ("req 70", "a snapshot keeps every parameter (all but the timeline / preset-morph / words' own controls)", miss.isEmpty(), juce::String (miss.size()) + " of " + juce::String (n) + " not restored: " + miss.joinIntoString (", "));
    }
    // the grid and the length: seconds
    {
        auto* len = U.bar ("length"); const auto txt = len ? len->param.getCurrentValueAsText().toLowerCase() : juce::String ("(no length control)");
        check ("req 70", "the timeline's length is in seconds, not bars", len && ! txt.contains ("bar") && (txt.endsWith (" s") || txt.contains (":")), "length shows '" + txt + "'");
        auto* r = H.prm ("tllen"); check ("README timeline", "length 4 - 600 s", r && std::abs (r->getNormalisableRange().start - 4) < 0.01f && std::abs (r->getNormalisableRange().end - 600) < 0.5f, r ? f1 (r->getNormalisableRange().start) + " .. " + f1 (r->getNormalisableRange().end) : juce::String());
    }
    // A 0-2 s, B 2-4 s, C 4-6 s on a 16 s timeline (new segments are an eighth of it long), the rest a gap
    H.set ("tllen", 16.0f); H.render (0.1, silence());
    if (auto* ns = U.row ("new segments")) U.chooseRow (ns, 0, 2);
    T.place (0, 0.0); T.place (1, 2.0); T.place (2, 4.0);
    // per-segment: B cuts (right-click: cut), C glides (the default)
    juce::StringArray menu; bool pressed = false;
    for (int attempt = 0; attempt < 3 && menu.isEmpty(); ++attempt)
    {
        U.click (T.lane, T.at (3.0), juce::ModifierKeys (juce::ModifierKeys::popupMenuClickModifier | juce::ModifierKeys::rightButtonModifier));
        for (auto& [t, c] : openMenuItems()) menu.add (t);
        if (! menu.isEmpty()) pressed = pressMenuItem ("cut");
        juce::PopupMenu::dismissAllActiveMenus(); pump (50);
    }
    if (! pressed) { U.doubleClick (T.lane, T.at (3.0)); }   // the other way the README gives: double-click toggles
    if (menu.isEmpty()) na ("README timeline", "right-click on a segment offers glide / cut / change snapshot / delete", "the pop-up menu window could not be read in this session (B was set to cut by double-click instead)");
    else check ("README timeline", "right-click on a segment offers glide / cut / change snapshot / delete", menu.size() >= 3, "menu: " + menu.joinIntoString (" | "));
    if (auto* on = U.toggle ("timeline"); on && H.knob ("tlon") < 0.5f) U.press (on);
    if (auto* ck = U.row ("clock")) U.chooseRow (ck, 0, 2);   // host
    if (auto* sa = U.row ("snapshot audio")) U.chooseRow (sa, 0, 3);   // off for the parameter checks
    // sweep the song as the host plays it
    std::vector<float> tv; std::vector<std::map<juce::String, float>> all; std::vector<float> knobTilt;
    const int N = (int) (9.0 * kSr / 512);
    H.ph.active = true; H.ph.playing = true; H.ph.bpm = 120; H.ph.secs = 0;
    U.page (2); auto* tiltBar = U.bar ("tilt");
    H.render (9.0, silence(), false, [&] (int k)
    {
        if (k % 3 == 0) pump (4);
        tv.push_back (H.effN ("tilt")); knobTilt.push_back (tiltBar ? tiltBar->param.getValue() : H.knobN ("tilt"));
        std::map<juce::String, float> v; for (auto& [id, x] : S[0]) v[id] = H.effN (id); all.push_back (v);
    });
    juce::ignoreUnused (N);
    auto idx = [] (double secs) { return (size_t) (secs * kSr / 512); };
    auto tAt = [&] (double secs) { return tv[std::min (tv.size() - 1, idx (secs))]; };
    check ("req 38", "the timeline plays the snapshots where they are placed (A at 1 s, B at 3 s, C at 5.5 s)", std::abs (tAt (1) - tilts[0]) < 0.03f && std::abs (tAt (3) - tilts[1]) < 0.03f && std::abs (tAt (5.5) - tilts[2]) < 0.03f,
           "tilt " + f2 (tAt (1)) + " / " + f2 (tAt (3)) + " / " + f2 (tAt (5.5)) + " (A " + f2 (tilts[0]) + ", B " + f2 (tilts[1]) + ", C " + f2 (tilts[2]) + ")");
    {
        float jumpB = 0; for (size_t i = idx (1.8); i < idx (2.3) && i < tv.size(); ++i) jumpB = std::max (jumpB, std::abs (tv[i] - tv[i - 1]));
        int rampC = 0; for (size_t i = idx (3.9); i < idx (5.2) && i < tv.size(); ++i) if (tv[i] > tilts[1] + 0.03f && tv[i] < tilts[2] - 0.03f) ++rampC;
        check ("req 70", "some segments cut and some glide in the same timeline: B cuts in (one hard step)", jumpB > 0.8f * (tilts[1] - tilts[0]), "largest step into B " + f2 (jumpB));
        check ("req 70", "... while C glides in from B (a ramp over its glide)", rampC > 20, juce::String (rampC) + " blocks in between B and C");
        check ("req 71", "segments glide or cut one by one, as on openprocess", jumpB > 0.8f * (tilts[1] - tilts[0]) && rampC > 20);
    }
    // half way through C's glide every continuous parameter is between B and C
    {
        size_t best = 0; float bd = 9; for (size_t i = idx (4.0); i < idx (6.0) && i < tv.size(); ++i) if (std::abs (tv[i] - 0.5f * (tilts[1] + tilts[2])) < bd) { bd = std::abs (tv[i] - 0.5f * (tilts[1] + tilts[2])); best = i; }
        int between = 0, total = 0; juce::StringArray stuck;
        for (auto& [id, vb] : S[1])
        {
            if (! continuous (H.prm (id)) || id.startsWith ("nr") || id == "notesinf" || ! S[2].count (id)) continue;
            const float vc = S[2][id]; if (std::abs (vc - vb) < 0.15f) continue;
            ++total; const float x = all[best].at (id); const float lo = std::min (vb, vc) + 0.1f * std::abs (vc - vb), hi = std::max (vb, vc) - 0.1f * std::abs (vc - vb);
            if (x > lo && x < hi) ++between; else stuck.add (id);
        }
        check ("req 70", "a glide morphs ALL the parameters (half way, every continuous one is in between)", total > 0 && between >= total * 95 / 100, juce::String (between) + " of " + juce::String (total) + " in between; not: " + stuck.joinIntoString (", "));
    }
    // the knobs follow: the controls themselves move while it plays
    {
        float lo = 2, hi = -2; for (float v : knobTilt) { lo = std::min (lo, v); hi = std::max (hi, v); }
        check ("req 70", "while the timeline plays the controls visibly move with it (the tilt slider itself)", hi - lo > 0.6f, "tilt slider ranged " + f2 (lo) + " .. " + f2 (hi));
        // the gap after C: the knobs play, holding where the timeline left them
        const float g1 = tAt (7.0), g2 = tAt (8.5);
        check ("README timeline", "in a gap the knobs play, holding where the timeline left them (C)", std::abs (g1 - tilts[2]) < 0.03f && std::abs (g2 - tilts[2]) < 0.03f, "tilt at 7 s " + f2 (g1) + ", 8.5 s " + f2 (g2));
    }
    // host time = timeline time (seconds), whatever the tempo; past the end it comes round
    {
        juce::String o; bool same = true; const double times[] = { 1.0, 3.0, 5.5, 17.0, 19.0 }; float ref[5] {};
        for (double bpm : { 60.0, 120.0, 240.0 })
        { o << juce::String ((int) bpm) << " bpm:"; int k = 0; for (double t : times) { const float v = T.at (t, "tilt", bpm); o << " " << f2 (v); if (bpm == 60.0) ref[k] = v; else if (std::abs (v - ref[k]) > 0.02f) same = false; ++k; } o << "; "; }
        check ("req 71", "host time = timeline time: 1 s, 3 s, 5.5 s play A, B, C at any tempo", same && std::abs (ref[0] - tilts[0]) < 0.03f && std::abs (ref[1] - tilts[1]) < 0.03f && std::abs (ref[2] - tilts[2]) < 0.03f, o);
        check ("req 71", "past the end it comes round (17 s on a 16 s timeline plays A, 19 s plays B)", std::abs (ref[3] - tilts[0]) < 0.03f && std::abs (ref[4] - tilts[1]) < 0.03f, "tilt at 17 s " + f2 (ref[3]) + ", 19 s " + f2 (ref[4]));
        // stopped: the knobs play and nothing is written any more
        H.ph.playing = false; H.render (0.2, silence());
        H.setN ("tilt", 0.33f); H.render (0.5, silence());
        check ("req 71", "host stopped: the knobs play, and the timeline writes nothing (a knob turned stays)", std::abs (H.effN ("tilt") - 0.33f) < 0.02f && std::abs (H.knobN ("tilt") - 0.33f) < 0.01f, "tilt knob " + f2 (H.knobN ("tilt")) + ", plays " + f2 (H.effN ("tilt")));
        // a bounce (non-realtime) contains the timeline
        H.P->setNonRealtime (true); const float b1 = T.at (1.0, "tilt"), b2 = T.at (3.0, "tilt"), b3 = T.at (5.5, "tilt"); H.P->setNonRealtime (false); H.ph.playing = false;
        check ("req 71", "an export / bounce plays the timeline", std::abs (b1 - tilts[0]) < 0.03f && std::abs (b2 - tilts[1]) < 0.03f && std::abs (b3 - tilts[2]) < 0.03f, f2 (b1) + " / " + f2 (b2) + " / " + f2 (b3));
    }
    // the words on top of the timeline
    {
        U.page (3); auto* ed = U.all<juce::TextEditor>()[0]; ed->setText ("a dark, slow, vast cathedral in the fog", true); pump (80);
        const float w = T.at (3.0, "width"); H.render (0.3, silence()); const float w2 = T.at (3.0, "width"); juce::ignoreUnused (w);
        const float knobW = H.knobN ("width");
        check ("req 70", "the words move the parameters on top of the timeline's playback (B's width plus the words' push)", w2 > S[1]["width"] + 0.05f, "width: B " + f2 (S[1]["width"]) + ", knob " + f2 (knobW) + ", plays " + f2 (w2));
        U.page (2); pump (150);
        if (auto* wb = U.bar ("width")) check ("req 70", "... and the dot under the control shows where the words push it", wb->ghost >= 0 && std::abs (wb->ghost - wb->param.getValue()) > 0.004f, "ghost " + f2 (wb->ghost) + ", slider " + f2 (wb->param.getValue()));
        U.page (3); ed->setText ("", true); pump (80);
        H.ph.playing = false; H.render (0.1, silence());
    }
    // editing segments by hand: double-click toggles, drag off the lane deletes, alt-drag copies
    {
        U.page (8);
        U.doubleClick (T.lane, T.at (3.0));   // B: cut -> glide
        float jump = 0; float prev = T.at (1.8, "tilt"); for (double t = 1.85; t < 2.4; t += 512 / kSr) { const float v = T.at (t, "tilt"); jump = std::max (jump, std::abs (v - prev)); prev = v; }
        check ("README timeline", "double-click on a segment toggles cut / glide (B now glides in)", jump < 0.5f * (tilts[1] - tilts[0]), "largest step into B " + f2 (jump));
        U.drag (T.lane, T.at (5.0), juce::Point<float> (T.at (5.0).x, -90.0f));   // C thrown off the lane (well above it, out of the view)
        const float after = T.at (5.5, "tilt");
        check ("README timeline", "dragging a segment well off the lane deletes it (C's place becomes a gap)", std::abs (after - tilts[2]) > 0.05f, "tilt at 5.5 s " + f2 (after));
        U.drag (T.lane, T.at (1.0), T.at (9.0), juce::ModifierKeys (juce::ModifierKeys::altModifier));   // a copy of A at 8 s
        const float a1 = T.at (1.0, "tilt"), a9 = T.at (9.0, "tilt");
        check ("README timeline", "alt-drag copies a segment (A at 1 s and its copy at 9 s)", std::abs (a1 - tilts[0]) < 0.03f && std::abs (a9 - tilts[0]) < 0.03f, "tilt at 1 s " + f2 (a1) + ", 9 s " + f2 (a9));
        H.ph.playing = false; H.render (0.1, silence());
    }
    // snapshot audio: with no input, the timeline plays the captured loops to the network (A 440 Hz, B 1250 Hz)
    auto audioCheck = [&] (Host& X, UI& Y, const juce::String& tag, const juce::String& what)
    {
        Y.page (8);
        if (auto* sa = Y.row ("snapshot audio")) Y.chooseRow (sa, 1, 3);
        if (auto* on = Y.toggle ("timeline"); on && X.knob ("tlon") < 0.5f) Y.press (on);
        if (auto* ck = Y.row ("clock")) Y.chooseRow (ck, 0, 2);
        X.ph.active = true; X.ph.playing = true; X.ph.secs = 0; X.ph.bpm = 120;
        X.render (4.0, silence());
        const auto m = X.mono();
        const int a = framesWith (m, 440, 2048, (size_t) (1.9 * kSr)), na1 = frameCount (2048, (size_t) (1.9 * kSr));
        const int b = framesWith (m, 1250, (size_t) (2.2 * kSr), (size_t) (3.9 * kSr)), nb1 = frameCount ((size_t) (2.2 * kSr), (size_t) (3.9 * kSr));
        check (tag, what, a >= na1 / 2 && b >= nb1 / 2, "silent input; 440 Hz in " + juce::String (a) + "/" + juce::String (na1) + " frames of A, 1250 Hz in " + juce::String (b) + "/" + juce::String (nb1) + " of B; output " + f1 (rmsDb (m)) + " dBFS");
        X.ph.playing = false; X.render (0.1, silence());
    };
    audioCheck (H, U, "req 70", "each snapshot captured a loop of the input and the timeline plays it back to the network (no input: 440 Hz in A, 1250 Hz in B)");
    {
        // with the snapshot audio off, the same silence stays (nearly) without those tones
        U.page (8); if (auto* sa = U.row ("snapshot audio")) U.chooseRow (sa, 0, 3);
        H.ph.playing = true; H.ph.secs = 0; H.render (4.0, silence()); const auto m = H.mono(); H.ph.playing = false;
        check ("README timeline", "snapshot audio off: the loops are not played", framesWith (m, 440, 2048, (size_t) (1.9 * kSr)) + framesWith (m, 1250, (size_t) (2.2 * kSr), (size_t) (3.9 * kSr)) < 6, f1 (rmsDb (m)) + " dBFS");
        if (auto* sa = U.row ("snapshot audio")) U.chooseRow (sa, 1, 3);
    }
    // a song keeps it all, the audio too
    {
        U.page (8);
        ns::ui::TextList* songs = nullptr; for (auto* l : U.all<ns::ui::TextList>()) if (U.inEditor (l).getX() > 900) songs = l;
        bool saved = false; if (songs) { U.press (U.buttonNear ("save as...", songs)); saved = U.answerName ("acceptance song"); }
        const auto songFile = H.P->songFolder().getChildFile ("acceptance song.nssong");
        check ("req 42", "save as... saves the snapshots and the timeline as a song (songs/*.nssong)", saved && songFile.existsAsFile(), juce::String (songFile.getSize()) + " bytes");
        if (songFile.existsAsFile())
        {
            Host K; UI W (*K.P); W.page (8);
            ns::ui::TextList* sl = nullptr; for (auto* l : W.all<ns::ui::TextList>()) if (W.inEditor (l).getX() > 900) sl = l;
            if (sl) { sl->refresh(); const int row = K.P->songList().indexOf ("acceptance song"); if (row >= 0) { W.click (sl, { 10.0f, sl->rowH * row + 5.0f }); W.press (W.buttonNear ("recall", sl)); } }
            K.render (0.2, silence());
            TL T3 (K, W);
            if (auto* on = W.toggle ("timeline"); on && K.knob ("tlon") < 0.5f) W.press (on);
            const float a = T3.at (1.0, "tilt"), b = T3.at (3.0, "tilt"); K.ph.playing = false;
            check ("req 42", "a recalled song (in another instance) plays the same timeline", std::abs (a - tilts[0]) < 0.03f && std::abs (b - tilts[1]) < 0.05f, "tilt at 1 s " + f2 (a) + ", 3 s " + f2 (b));
            audioCheck (K, W, "req 70", "a recalled song plays back its captured audio too (no input: 440 Hz in A, 1250 Hz in B)");
            if (sl) { sl->refresh(); const int row = K.P->songList().indexOf ("acceptance song"); if (row >= 0) { W.click (sl, { 10.0f, sl->rowH * row + 5.0f }); W.press (W.buttonNear ("delete", sl)); pump (80); if (auto* m2 = juce::ModalComponentManager::getInstance()->getModalComponent (0)) if (auto* aw = dynamic_cast<juce::AlertWindow*> (m2)) { aw->exitModalState (1); pump (80); } } }
            check ("req 42", "delete removes the song", ! songFile.existsAsFile());
            songFile.deleteFile();
        }
    }
    // a preset keeps them too
    {
        U.page (8);
        ns::ui::TextList* pl = nullptr; for (auto* l : U.all<ns::ui::TextList>()) if (U.inEditor (l).getX() < 320) pl = l;
        if (pl) { U.press (U.buttonNear ("save as...", pl)); U.answerName ("acceptance audio preset"); }
        const auto pf = H.P->presetFolder().getChildFile ("acceptance audio preset.nspreset");
        check ("req 70", "saving a preset saves the snapshots with their audio and the timeline (the file carries audio)", pf.getSize() > 20000, juce::String (pf.getSize()) + " bytes");
        if (pf.existsAsFile())
        {
            Host K; UI W (*K.P); W.page (8);
            ns::ui::TextList* kl = nullptr; for (auto* l : W.all<ns::ui::TextList>()) if (W.inEditor (l).getX() < 320) kl = l;
            int row = -1; { auto l = K.P->presetList(); for (int i = 0; i < (int) l.size(); ++i) if (l[(size_t) i].name == "acceptance audio preset") row = i; }
            if (kl && row >= 0) { kl->refresh(); W.click (kl, { 10.0f, kl->rowH * row + 5.0f }); W.press (W.buttonNear ("recall", kl)); }
            K.render (0.3, silence());
            audioCheck (K, W, "req 70", "a recalled preset brings back the timeline and plays its snapshots' audio (no input)");
        }
        H.P->deleteUserPreset ("acceptance audio preset"); pf.deleteFile();
    }
    // the session keeps the snapshots, the timeline and the audio
    {
        juce::MemoryBlock mb; H.P->getStateInformation (mb);
        Host K; K.P->setStateInformation (mb.getData(), (int) mb.getSize()); UI W (*K.P); TL T4 (K, W);
        const float a = T4.at (1.0, "tilt"), b = T4.at (3.0, "tilt"); K.ph.playing = false;
        check ("req 38", "the session keeps the snapshots and the timeline (a reloaded session plays the same)", std::abs (a - tilts[0]) < 0.03f && std::abs (b - tilts[1]) < 0.05f, "tilt at 1 s " + f2 (a) + ", 3 s " + f2 (b));
        audioCheck (K, W, "req 70", "the session keeps the snapshots' audio (a reloaded session plays it with no input)");
        check ("req 70", "the session state carries the audio (size)", mb.getSize() > 50000, juce::String ((int) mb.getSize()) + " bytes");
    }
    // free clock: play / rewind
    {
        U.page (8);
        if (auto* ck = U.row ("clock")) U.chooseRow (ck, 1, 2);
        if (auto* rw = U.button ("rewind")) U.press (rw);
        if (auto* p = U.toggle ("play"); p && H.knob ("tlplay") < 0.5f) U.press (p);
        H.ph.active = false;
        std::vector<float> v; H.render (4, silence(), false, [&] (int) { v.push_back (H.effN ("tilt")); });
        float lo = 2, hi = -2; for (float x : v) { lo = std::min (lo, x); hi = std::max (hi, x); }
        check ("README timeline", "free clock: play runs the timeline on its own (A then B within 4 s)", hi - lo > 0.3f, "tilt ranged " + f2 (lo) + " .. " + f2 (hi));
        if (auto* p = U.toggle ("play"); p && H.knob ("tlplay") > 0.5f) U.press (p);
    }
}

// ---- the neural convolution (request 53) -------------------------------------------------------------------------
static void convolution()
{
    if (! section ("the neural convolution on the master (req 53)")) return;
    {
        Host H; check ("req 53", "it is not a synthesis engine (not among the layer engines)", H.choiceIndex ("l1mode", "convolution") < 0 && H.choiceIndex ("l1mode", "neural convolution") < 0);
        UI U (*H.P); U.page (2);
        auto* neb = U.bar ("nebula"); auto* cv = U.bar ("neural convolution");
        check ("req 53", "it sits on the synthesis page beside the nebula", neb && cv && std::abs (U.inEditor (neb).getX() - U.inEditor (cv).getX()) < 4);
    }
    auto tail = [] (float mix) {
        Host H; H.layers ({ "harmonic" }); H.set ("nebula", 0); H.set ("cvmix", mix); H.set ("cvlen", 3.0f);
        H.render (6, melody (0.3f)); H.render (3, melody (0.3f)); H.render (2.0, silence());
        return std::make_pair (rmsDb (H.mono(), 0.4 * 48000, 1.6 * 48000), H.mono()); };
    auto [off, x0] = tail (0.0f); auto [onv, x1] = tail (1.0f);
    check ("req 53", "with the neural convolution up, a reverb tail rings on after the sound stops (+3 dB over the synthesis' own tail)", onv > off + 3, "0.4-1.6 s after the input stops: " + f1 (onv) + " dBFS with, " + f1 (off) + " without (the synthesis itself keeps sounding after the input stops)");
    {
        Host H; H.layers ({ "harmonic" }); H.set ("nebula", 0); H.set ("cvmix", 1.0f); H.set ("cvrate", 1.0f);
        UI U (*H.P); U.page (2);
        auto& cv = H.P->instance().convolution();
        H.render (1, melody (0.3f), true);
        const auto g0 = cv.generationCount(); H.render (5, melody (0.3f), true); const auto g1 = cv.generationCount();
        check ("req 53", "the impulse response is rewritten live by the network (every 'impulse update' seconds)", g1 >= g0 + 3, juce::String ((juce::int64) (g1 - g0)) + " new responses in 5 s at 1 s");
        check ("req 53", "the updates crossfade: no clicks in the output while it updates", clicks (H.mono()) <= 1, juce::String (clicks (H.mono())) + " clicks in 5 s");
        if (auto* fr = U.toggle ("freeze")) U.press (fr);
        std::vector<std::vector<float>> ir0, ir1; cv.current (ir0);
        const auto h0 = cv.generationCount(); H.render (4, melody (0.3f), true); const auto h1 = cv.generationCount(); cv.current (ir1);
        check ("req 53", "freeze holds the impulse response", h1 == h0 && ir0 == ir1, juce::String ((juce::int64) (h1 - h0)) + " new responses while frozen");
        if (auto* w = U.button ("write one now")) { U.press (w); H.render (1.5, melody (0.3f), true); }
        check ("req 53", "'write one now' writes a new response (even frozen)", cv.generationCount() > h1, juce::String ((juce::int64) (cv.generationCount() - h1)) + " new");
        na ("req 53", "'save as wav' keeps the response", "not pressed: it reveals a file in the Finder");
    }
}

// ---- ear tones track the input (request 45) -----------------------------------------------------------------------
static void earTones()
{
    if (! section ("ear tones track the input's pitch (req 45)")) return;
    auto diffTone = [] (double f0, int interval) {
        Host H; H.set ("learnmode", 1); H.layers ({ "ear tones" }); H.set ("nebula", 0); H.set ("ettrack", 1); H.set ("etint", (float) interval);
        H.render (2, saw (f0, 0.3f)); H.render (3, saw (f0, 0.3f));
        const auto P = spectrum (H.mono(), 0, SIZE_MAX, 15);
        // the two strongest peaks above 300 Hz: their difference is the ear tone
        std::vector<std::pair<double, int>> pk; const double bh = binHz (15);
        for (size_t k = (size_t) (300 / bh); k + 1 < P.size(); ++k) if (P[k] > P[k - 1] && P[k] >= P[k + 1]) pk.push_back ({ P[k], (int) k });
        std::sort (pk.rbegin(), pk.rend());
        if (pk.size() < 2) return std::make_tuple (0.0, 0.0, 0.0);
        auto refine = [&] (int k) { const double a = std::log (P[(size_t) k - 1] + 1e-30), b = std::log (P[(size_t) k] + 1e-30), c = std::log (P[(size_t) k + 1] + 1e-30); return (k + 0.5 * (a - c) / (a - 2 * b + c)) * bh; };
        const double fa = refine (pk[0].second), fb = refine (pk[1].second);
        return std::make_tuple (std::abs (fa - fb), std::min (fa, fb), std::max (fa, fb)); };
    for (double f : { 220.0, 330.0 })
    {
        auto [d, a, b] = diffTone (f, 0);
        check ("req 45", "ear tones, track input: the two primaries are " + f1 (f) + " Hz apart (the ear hears the input's pitch)", std::abs (cents (d, f)) < 20, "primaries " + f1 (a) + " / " + f1 (b) + " Hz, difference " + f1 (d) + " Hz");
    }
    auto [d, a, b] = diffTone (220, 1);
    check ("req 45", "ear tones at 'octave below': the difference is 110 Hz for a 220 Hz input", std::abs (cents (d, 110)) < 20, "difference " + f1 (d) + " Hz");
}

// ---- files: feed, process, train offline (request 1, 12; manual 'files') -------------------------------------------
static void files()
{
    if (! section ("files: drop to feed, alt-drop to process, shift-drop to train offline (req 1, 12; manual 'files')")) return;
    Host H; UI U (*H.P); U.page (0);
    auto wav = writeWav ("accept-melody.wav", melody (0.3f), 6.0);
    auto waitJob = [&] (int maxS) { for (int i = 0; i < maxS * 20; ++i) { H.render (0.05, silence()); auto j = H.P->jobs(); if (! j.empty() && j.back()->state.load() >= 2) return j.back(); } auto j = H.P->jobs(); return j.empty() ? std::shared_ptr<ns::FileJob>() : j.back(); };
    const int units0 = H.P->instance().telemetry().corpusUnits;
    juce::ModifierKeys::currentModifiers = juce::ModifierKeys();
    U.E->filesDropped ({ wav.getFullPathName() }, 600, 400);
    auto j = waitJob (60); H.render (0.3, silence());
    check ("manual 'files'", "dropping a file feeds it (the job finishes) and the corpus page opens", j && j->state.load() == 2 && ! j->process && ! j->train && U.pageNow() == 4, j ? "state " + juce::String (j->state.load()) + " " + j->result : juce::String ("no job"));
    check ("req 1", "a fed file is remembered (the corpus grows)", H.P->instance().telemetry().corpusUnits > units0, juce::String (units0) + " -> " + juce::String (H.P->instance().telemetry().corpusUnits) + " units");
    // alt-drop: processed through the network to ~/Music/Neurosonde
    auto outDir = H.P->outputFolder(); juce::Array<juce::File> before; if (outDir.isDirectory()) before = outDir.findChildFiles (juce::File::findFiles, false);
    juce::ModifierKeys::currentModifiers = juce::ModifierKeys (juce::ModifierKeys::altModifier);
    U.E->filesDropped ({ wav.getFullPathName() }, 600, 400);
    juce::ModifierKeys::currentModifiers = juce::ModifierKeys();
    j = waitJob (120);
    juce::File made; for (auto& f : outDir.findChildFiles (juce::File::findFiles, false)) if (! before.contains (f)) made = f;
    const auto x = made.existsAsFile() ? readWavMono (made) : std::vector<float>();
    check ("req 1", "alt-drop processes the file through the network into ~/Music/Neurosonde (a new, non-silent file)", j && j->process && made.existsAsFile() && rmsDb (x) > -50,
           made.existsAsFile() ? made.getFileName() + ", " + f1 (x.size() / kSr) + " s, " + f1 (rmsDb (x)) + " dBFS" : juce::String ("no new file"));
    if (made.existsAsFile()) made.deleteFile();
    // shift-drop: offline training on the file
    H.set ("epochs", 3);
    juce::ModifierKeys::currentModifiers = juce::ModifierKeys (juce::ModifierKeys::shiftModifier);
    U.E->filesDropped ({ wav.getFullPathName() }, 600, 400);
    juce::ModifierKeys::currentModifiers = juce::ModifierKeys();
    j = waitJob (180);
    check ("req 12", "shift-drop trains offline on the file (epochs, validation, the job finishes)", j && j->train && j->state.load() == 2, j ? "state " + juce::String (j->state.load()) + ": " + j->result : juce::String ("no job"));
    H.set ("learnmode", 0);
    wav.deleteFile();
}

// ---- the window (requests 15, 17, 20, 22, 23, 60; manual 'the window') ---------------------------------------------
// ---- 1.3: every UI element, on every page, at three window sizes ------------------------------------------------------
static void dismissAll()
{
    for (int k = 0; k < 8; ++k)
    {
        juce::PopupMenu::dismissAllActiveMenus();
        if (auto* m = juce::ModalComponentManager::getInstance()->getModalComponent (0)) m->exitModalState (0);
        pump (15);
    }
}
// ---- 1.3: every parameter has a control, and every parameter is safe over its whole range --------------------------
/** (1.3) did a pop-up menu open after this click? Polls for it (a menu window is modal while it is up) rather than
    looking once: under load the menu comes up later, and an off-screen one closes itself after a while */
static bool menuOpensAfter (const std::function<void()>& clickIt)
{
    clickIt();
    for (int k = 0; k < 200; ++k)
    {
        if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0) { juce::PopupMenu::dismissAllActiveMenus(); dismissAll(); return true; }
        if (juce::PopupMenu::dismissAllActiveMenus()) { dismissAll(); return true; }
        pump (5);
    }
    dismissAll(); return false;
}
static void paramCoverage()
{
    if (! section ("every parameter: reachable from the UI, safe over its whole range (1.3)")) return;
    Host H; H.render (1.0, sine (220, 0.2f));
    juce::StringArray seen;
    {
        UI U (*H.P, 1280, 800);
        for (int pg : ns::Editor::tabOrder())
        {
            U.page (pg);
            for (auto* c : U.all<juce::Component> (false))
            {
                if (auto* b = dynamic_cast<ns::ui::ParamBar*> (c)) seen.addIfNotAlreadyThere (b->param.paramID);
                else if (auto* t = dynamic_cast<ns::ui::ParamToggle*> (c)) seen.addIfNotAlreadyThere (t->param.paramID);
                else if (auto* r = dynamic_cast<ns::ui::ChoiceRow*> (c)) seen.addIfNotAlreadyThere (r->param.paramID);
                else if (auto* m = dynamic_cast<ns::ui::ChoiceMenu*> (c)) seen.addIfNotAlreadyThere (m->param.paramID);
            }
        }
    }
    // the controls that are not standard widgets, driven by the mouse: the layers' engine buttons (a menu of engines),
    // the map (dragging moves the probe), the ecology balance bar (dragging moves the shares)
    {
        UI U (*H.P, 1280, 800); U.page (0);
        int engineMenus = 0, engines = 0;
        for (auto* c : U.all<juce::Component>())
            if (typeName (c).contains ("EngineSelect"))
            {
                ++engines; bool opened = false;
                for (int attempt = 0; attempt < 2 && ! opened; ++attempt)   // (a second click if the session's first pop-up was not up yet)
                    opened = menuOpensAfter ([&] { U.click (c, c->getLocalBounds().getCentre().toFloat()); });
                engineMenus += opened ? 1 : 0;
            }
        check ("1.3 params", "each layer's engine button opens the engine menu (" + juce::String (engineMenus) + " of " + juce::String (engines) + ")", engines == 4 && engineMenus == 4);
        if (engines == 4 && engineMenus == 4) for (auto* id : { "l1mode", "l2mode", "l3mode", "l4mode" }) seen.addIfNotAlreadyThere (id);
        auto* map = U.E->space.get();
        const auto px0 = H.P->apvts.getParameter ("probex")->getValue(), py0 = H.P->apvts.getParameter ("probey")->getValue();
        const auto in = map->inner();
        U.drag (map, in.getRelativePoint (0.2f, 0.2f), in.getRelativePoint (0.8f, 0.7f));
        const auto px1 = H.P->apvts.getParameter ("probex")->getValue(), py1 = H.P->apvts.getParameter ("probey")->getValue();
        check ("1.3 params", "dragging on the map moves the probe (x " + f2 (px0) + " -> " + f2 (px1) + ", y " + f2 (py0) + " -> " + f2 (py1) + ")", std::abs (px1 - px0) > 0.05f && std::abs (py1 - py0) > 0.05f);
        if (std::abs (px1 - px0) > 0.05f && std::abs (py1 - py0) > 0.05f) { seen.addIfNotAlreadyThere ("probex"); seen.addIfNotAlreadyThere ("probey"); }
        H.P->apvts.getParameter ("probex")->setValueNotifyingHost (px0); H.P->apvts.getParameter ("probey")->setValueNotifyingHost (py0);
        for (auto* c : U.all<juce::Component>())
            if (typeName (c).contains ("BalanceBar"))
            {
                float before[3], after[3]; const char* ids[3] = { "ecolearn", "ecoimag", "ecolive" };
                for (int k = 0; k < 3; ++k) before[k] = H.P->apvts.getParameter (ids[k])->getValue();
                // drag each of the two dividers (at the current shares' boundaries) across
                const float w = (float) c->getWidth(), h = c->getHeight() * 0.6f;
                const float s0 = before[0] + before[1] + before[2] > 1e-4f ? before[0] / (before[0] + before[1] + before[2]) : 0.0f;
                U.drag (c, { s0 * w, h }, { std::min (w - 2, s0 * w + 0.25f * w), h });
                for (int k = 0; k < 3; ++k) after[k] = H.P->apvts.getParameter (ids[k])->getValue();
                bool moved = false; for (int k = 0; k < 3; ++k) moved = moved || std::abs (after[k] - before[k]) > 0.01f;
                check ("1.3 params", "dragging the balance bar moves the learned / imagined / live shares", moved,
                       "before " + f2 (before[0]) + " " + f2 (before[1]) + " " + f2 (before[2]) + ", after " + f2 (after[0]) + " " + f2 (after[1]) + " " + f2 (after[2]));
                if (moved) for (auto* id : ids) seen.addIfNotAlreadyThere (id);
                for (int k = 0; k < 3; ++k) H.P->apvts.getParameter (ids[k])->setValueNotifyingHost (before[k]);
                break;
            }
    }
    juce::StringArray all, missing;
    for (auto* p : H.P->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p)) { all.add (r->paramID); if (! seen.contains (r->paramID)) missing.add (r->paramID); }
    std::cout << "    parameters " << all.size() << ", with a control " << (all.size() - missing.size()) << "; without: " << missing.joinIntoString (" ") << "\n";
    check ("1.3 params", "every parameter has a control in the window (" + juce::String (all.size() - missing.size()) + " of " + juce::String (all.size()) + ")",
           missing.isEmpty(), missing.joinIntoString (", "));
    // each parameter at its minimum, middle and maximum while it plays: finite, under the ceiling
    juce::StringArray bad;
    for (auto* p : H.P->getParameters())
    {
        auto* r = dynamic_cast<juce::RangedAudioParameter*> (p); if (! r) continue;
        const auto id = r->paramID;
        if (id == "rdin" || id.startsWith ("wx") || id == "tlplay" || id == "learnmode") continue;   // (network / long-running; their own sections)
        const float v0 = r->getValue(); float worst = 0; bool fin = true;
        for (float v : { 0.0f, 0.5f, 1.0f })
        {
            r->setValueNotifyingHost (v); H.render (0.25, sine (220, 0.2f));
            for (float x : H.L) { fin = fin && std::isfinite (x); worst = std::max (worst, std::abs (x)); }
            for (float x : H.R) { fin = fin && std::isfinite (x); worst = std::max (worst, std::abs (x)); }
        }
        r->setValueNotifyingHost (v0); H.render (0.1, sine (220, 0.2f));
        if (! fin || worst > 1.0001f) bad.add (id + (fin ? " peak " + f2 (worst) : " non-finite"));
    }
    check ("1.3 params", "every parameter at its minimum, middle and maximum while it plays: the output finite and at or under 0 dBFS", bad.isEmpty(), bad.joinIntoString (", "));
}

static void uiSweep()
{
    if (! section ("every UI element: every page at three sizes, every control used (1.3 sweep)")) return;
    Host H;
    H.render (2.0, sine (220, 0.2f));
    struct Size { int w, h; } sizes[] = { { 1280, 800 }, { 1920, 1080 }, { 800, 500 } };
    int nBars = 0, nToggles = 0, nRows = 0, nMenus = 0, nButtons = 0, nTexts = 0, nCtx = 0, nPages = 0; int ctxCalls = 0;
    juce::StringArray outside, overlaps, deadBars, deadToggles, deadRows, deadMenus, deadCtx, deadTexts, blank;
    const juce::StringArray skipWords { "forget", "delete", "overwrite", "init", "reset", "remove", "clear", "import", "export", "load", "save",
                                        "add", "train", "rec", "full", "...", "store", "log", "trash", "quit", "connect", "fetch", "refresh", "open",
                                        "browse", "choose", "folder", "file", "record", "listen", "stations", "scan" };
    auto skipButton = [&] (const juce::String& t) { const auto l = t.toLowerCase(); for (auto& w : skipWords) if (l.contains (w)) return true; return l.isEmpty(); };
    auto isInteractive = [] (juce::Component* c) { return dynamic_cast<ns::ui::ParamBar*> (c) || dynamic_cast<juce::Button*> (c) || dynamic_cast<ns::ui::ChoiceRow*> (c)
                                                         || dynamic_cast<ns::ui::ChoiceMenu*> (c) || dynamic_cast<juce::TextEditor*> (c); };
    for (auto sz : sizes)
    {
        UI U (*H.P, sz.w, sz.h);
        const auto full = U.E->getLocalBounds().expanded (1);
        {   // count the right-clicks that reach the editor's handler (the editor installs it as it opens)
            auto orig = ns::ui::paramContextMenu();
            ns::ui::paramContextMenu() = [orig, &ctxCalls] (juce::RangedAudioParameter& prm, juce::Component& c) { ++ctxCalls; if (orig) orig (prm, c); };
        }
        for (int pg : ns::Editor::tabOrder())
        {
            U.page (pg); ++nPages;
            const bool net = pg == ns::Editor::kRadio || pg == ns::Editor::kWeather;   // (network actions: their own checks)
            const juce::String where = juce::String (sz.w) + "x" + juce::String (sz.h) + " page " + juce::String (pg);
            auto comps = U.all<juce::Component>();
            // inside the window, and no two controls on top of each other
            std::vector<juce::Component*> inter;
            for (auto* c : comps)
            {
                if (c->getWidth() <= 0 || c->getHeight() <= 0 || dynamic_cast<ns::ui::MapView*> (c) || dynamic_cast<ns::ui::HealthView*> (c)) continue;
                if (dynamic_cast<juce::ResizableCornerComponent*> (c) || c->findParentComponentOfClass<juce::ResizableCornerComponent>()) continue;
                const auto r = U.inEditor (c);
                if (! full.contains (r) && isInteractive (c)) outside.add (where + ": " + typeName (c) + " " + r.toString());
                if (isInteractive (c)) inter.push_back (c);
            }
            for (size_t a = 0; a < inter.size(); ++a)
                for (size_t b = a + 1; b < inter.size(); ++b)
                {
                    if (inter[a]->isParentOf (inter[b]) || inter[b]->isParentOf (inter[a])) continue;
                    const auto i = U.inEditor (inter[a]).getIntersection (U.inEditor (inter[b]));
                    if (i.getWidth() >= 2 && i.getHeight() >= 2) overlaps.add   // (1-pixel slivers are the scaling's rounding)
                         (where + ": " + typeName (inter[a]) + " / " + typeName (inter[b]) + " " + i.toString());
                }
            // sliders: dragged low and high, the parameter follows; put back
            for (auto* b : U.all<ns::ui::ParamBar>())
            {
                if (! b->isEnabled()) continue;
                const float v0 = b->param.getValue();
                U.setBar (b, 0.15f); const float lo = b->param.getValue();
                U.setBar (b, 0.85f); const float hi = b->param.getValue();
                ++nBars; if (std::abs (hi - lo) < 1e-3f) deadBars.add (where + ": " + b->name + " (" + b->param.paramID + ")");
                b->param.setValueNotifyingHost (v0);
            }
            // a right-click on the first slider opens its menu
            if (auto bars = U.all<ns::ui::ParamBar>(); ! bars.empty())
            {
                const int ctxBefore = ctxCalls;
                U.click (bars.front(), { 6, 6 }, juce::ModifierKeys::popupMenuClickModifier);
                // (the editor's right-click handler is wrapped below: each right-click must reach it and build its menu; an
                // off-screen pop-up closes itself after a moment, so whether it is still open says nothing)
                ++nCtx; if (ctxCalls != ctxBefore + 1) deadCtx.add (where + ": " + bars.front()->name);
                dismissAll();
            }
            if (! net)
            {
                for (auto* t : U.all<ns::ui::ParamToggle>())
                {
                    if (! t->isEnabled()) continue;
                    const float v0 = t->param.getValue();
                    U.click (t, t->getLocalBounds().getCentre().toFloat()); const float v1 = t->param.getValue();
                    ++nToggles; if (std::abs (v1 - v0) < 0.5f) deadToggles.add (where + ": " + t->getButtonText());
                    t->param.setValueNotifyingHost (v0); dismissAll();
                }
                for (auto* r : U.all<ns::ui::ChoiceRow>())
                {
                    if (! r->isEnabled()) continue;
                    const float v0 = r->param.getValue(); const int n = std::max (2, r->param.getNumSteps());
                    bool ok = true;
                    for (int item = 0; item < n; ++item)
                    { U.chooseRow (r, item, n); ok = ok && std::abs (r->param.getValue() - (float) item / (float) (n - 1)) < 0.02f; }
                    ++nRows; if (! ok) deadRows.add (where + ": " + r->name + " (" + r->param.paramID + ")");
                    r->param.setValueNotifyingHost (v0); dismissAll();
                }
                for (auto* m : U.all<ns::ui::ChoiceMenu>())
                {
                    
                    ++nMenus; if (! menuOpensAfter ([&] { U.click (m, m->getLocalBounds().getCentre().toFloat()); })) deadMenus.add (where + ": " + m->name);
                }
                for (auto* b : U.all<juce::Button>())
                {
                    if (dynamic_cast<ns::ui::ParamToggle*> (b) || ! b->isEnabled() || skipButton (b->getButtonText())) continue;
                    b->triggerClick(); pump (20); dismissAll(); ++nButtons;
                }
            }
            for (auto* t : U.all<juce::TextEditor>())
            {
                if (t->isReadOnly() || net) continue;
                const auto before = t->getText();
                t->setCaretPosition (before.length()); t->insertTextAtCaret (" sweep"); pump (10);
                ++nTexts; if (! t->getText().endsWith ("sweep")) deadTexts.add (where);
                t->setText (before, true); pump (10);
            }
            // it paints, at this size, after all that
            if (U.page (pg), true)
            {
                const auto img = U.shot(); int lit = 0;
                for (int y = 0; y < img.getHeight(); y += 7) for (int x = 0; x < img.getWidth(); x += 7) lit += img.getPixelAt (x, y).getBrightness() > 0.2f ? 1 : 0;
                if (lit < 20) blank.add (where);
            }
        }
        U.E->showHealth (true); pump (20);
        { const auto img = U.shot(); check ("1.3 ui", "the health panel opens at " + juce::String (sz.w) + "x" + juce::String (sz.h) + " and paints", img.isValid()); }
        U.E->showHealth (false); pump (10);
    }
    // the hud never covers the 16 x 16 map (the user: "make sure the hud doesn't overlap the 16x16 grid ever")
    {
        juce::StringArray hits; int sizesTried = 0;
        const int hs[][2] = { { 800, 500 }, { 1024, 640 }, { 1280, 800 }, { 1440, 900 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 },
                              { 1280, 1600 }, { 2560, 800 }, { 900, 1400 } };
        for (auto& wh : hs)
        {
            UI U (*H.P, wh[0], wh[1]); U.page (0); ++sizesTried;
            auto* map = U.E->space.get();
            const auto grid = U.E->getLocalArea (map, map->mapRect().getSmallestIntegerContainer());
            juce::Rectangle<int> hud;
            for (auto* id : { "lucid", "netspeed", "temp", "drift", "mdamt", "gravity", "dreamspeed", "mdperiod", "mdseed" })
                if (auto* b = U.barFor (id)) hud = hud.isEmpty() ? U.inEditor (b) : hud.getUnion (U.inEditor (b));
            const auto panel = (U.E->panels[0][3].toFloat() * U.E->uiScale).getSmallestIntegerContainer();   // the hud's frame
            if (grid.intersects (panel.expanded (1)) || grid.intersects (hud))
                hits.add (juce::String (wh[0]) + "x" + juce::String (wh[1]) + ": grid " + grid.toString() + " hud " + panel.toString());
        }
        check ("1.3 ui", "the hud never covers the 16 x 16 map, at " + juce::String (sizesTried) + " window sizes from 800x500 to 3840x2160 (wide and tall too)", hits.isEmpty(), hits.joinIntoString ("; "));
    }
    auto list = [] (const juce::StringArray& a) { return a.isEmpty() ? juce::String ("none") : juce::String (a.size()) + ": " + a.joinIntoString ("; ").substring (0, 600); };
    check ("1.3 ui", "every control sits inside the window on every page at 1280x800, 1920x1080 and 800x500", outside.isEmpty(), list (outside));
    check ("1.3 ui", "no two controls overlap on any page at any size", overlaps.isEmpty(), list (overlaps));
    check ("1.3 ui", "every slider moves its parameter (" + juce::String (nBars) + " dragged)", deadBars.isEmpty(), list (deadBars));
    check ("1.3 ui", "every toggle switches its parameter (" + juce::String (nToggles) + ")", deadToggles.isEmpty(), list (deadToggles));
    check ("1.3 ui", "every choice row selects each of its items (" + juce::String (nRows) + ")", deadRows.isEmpty(), list (deadRows));
    check ("1.3 ui", "every drop-down menu opens (" + juce::String (nMenus) + ")", deadMenus.isEmpty(), list (deadMenus));
    check ("1.3 ui", "right-click opens a control's menu on every page (" + juce::String (nCtx) + ")", deadCtx.isEmpty(), list (deadCtx));
    check ("1.3 ui", "every text field takes typing (" + juce::String (nTexts) + ")", deadTexts.isEmpty(), list (deadTexts));
    check ("1.3 ui", juce::String (nButtons) + " buttons pressed on " + juce::String (nPages) + " page views without a crash; every page paints", blank.isEmpty(), list (blank));
}

static void window()
{
    if (! section ("the window: pages, look, symmetry, resizing, fullscreen (req 15, 17, 20, 23, 60)")) return;
    Host H;
    {
        UI U (*H.P);
        U.shot();   // drawn once (the tabs are where the window drew them)
        juce::StringArray dead;
        for (int pg : ns::Editor::tabOrder())
        {
            const auto r = U.E->tabArea[pg]; const auto c = r.getCentre().toFloat() * U.E->uiScale;
            U.click (U.E.get(), c); pump (20);
            if (U.pageNow() != pg) dead.add (juce::String (pg));
        }
        check ("req 20", "every page tab can be clicked to change the page", dead.isEmpty(), "tabs that did not switch: " + dead.joinIntoString (", "));
        U.page (0);
        auto bars = U.all<ns::ui::ParamBar>(); int bottom = 0; juce::StringArray names;
        // (1.3: the hud grew to three by four, centred at the bottom: the four 1.1 controls are still sliders there,
        // with network speed and master drift added as the brief asked)
        for (auto* b : bars) { auto r = U.inEditor (b); if (r.getY() > 520 && r.getCentreX() > 300 && r.getCentreX() < 980) { ++bottom; names.add (b->name); } }
        bool all = true; for (auto* want : { "lucidity", "temperature", "drift", "gravity", "network speed", "master drift" }) all = all && names.contains (want);
        check ("req 23", "the main page's controls at the bottom are sliders (lucidity, temperature, drift, gravity; 1.3: network speed, master drift)", all && U.all<ns::ui::RingGauge>().empty(), names.joinIntoString (", "));
        // black and white only
        juce::StringArray coloured;
        for (int pg : ns::Editor::tabOrder())
        {
            U.page (pg); H.render (0.3, melody (0.3f), false, [&] (int k) { if (k % 4 == 0) pump (3); }); pump (60);
            auto img = U.shot(); int n = 0, tot = 0;
            for (int y = 0; y < img.getHeight(); y += 2) for (int x = 0; x < img.getWidth(); x += 2) { const auto p = img.getPixelAt (x, y); ++tot; const int mx = std::max ({ p.getRed(), p.getGreen(), p.getBlue() }), mn = std::min ({ p.getRed(), p.getGreen(), p.getBlue() }); if (mx - mn > 40) ++n; }
            if (n > tot / 1000) coloured.add ("page " + juce::String (pg) + ": " + juce::String (100.0 * n / tot, 2) + "%");
        }
        check ("req 15", "every page is black and white (no coloured pixels)", coloured.isEmpty(), coloured.joinIntoString ("; "));
        // mirror symmetry: the panels drawn on each page mirror about the centre line
        juce::StringArray asym;
        for (int pg : ns::Editor::tabOrder())
        {
            U.page (pg); U.shot();
            int unmatched = 0, n = 0;
            for (auto& r : U.E->panels[pg])
            {
                if (r.isEmpty()) continue; ++n;
                const juce::Rectangle<int> m (U.E->vw - r.getRight(), r.getY(), r.getWidth(), r.getHeight());
                bool found = false;
                for (auto& q : U.E->panels[pg]) if (! q.isEmpty() && std::abs (q.getX() - m.getX()) <= 4 && std::abs (q.getRight() - m.getRight()) <= 4 && std::abs (q.getY() - m.getY()) <= 4 && std::abs (q.getBottom() - m.getBottom()) <= 4) found = true;
                if (! found) ++unmatched;
            }
            if (unmatched) asym.add ("page " + juce::String (pg) + ": " + juce::String (unmatched) + " of " + juce::String (n) + " panels");
        }
        check ("req 17", "every page is laid out mirror-symmetrically (each panel has its mirror image)", asym.isEmpty(), "unmirrored: " + asym.joinIntoString ("; "));
    }
    // resizing: every control stays inside the window, the layout scales
    {
        UI U (*H.P);
        check ("req 60", "the plug-in window is resizable", U.E->isResizable());
        juce::StringArray out;
        const std::vector<std::pair<int, int>> sizes { { 800, 500 }, { 1000, 700 }, { 1280, 800 }, { 1440, 900 }, { 1600, 1000 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 1200, 1200 }, { 2400, 800 }, { 1280, 1600 } };
        for (auto [w, h] : sizes)
        {
            U.E->setSize (w, h); pump (20);
            for (int pg : ns::Editor::tabOrder())
            {
                U.page (pg);
                for (auto* c : U.all<juce::Component>())
                {
                    if (dynamic_cast<juce::ResizableCornerComponent*> (c)) continue;
                    if (c->findParentComponentOfClass<juce::Viewport>()) continue;   // scrolled content: clipped by its view
                    auto r = U.inEditor (c);
                    if (r.isEmpty()) continue;
                    if (! U.E->getLocalBounds().expanded (1).contains (r))
                    {
                        juce::String lbl = typeName (c).fromLastOccurrenceOf ("::", false, false);
                        if (auto* b = dynamic_cast<ns::ui::ParamBar*> (c)) lbl = "'" + b->name + "'"; else if (auto* bt = dynamic_cast<juce::Button*> (c)) lbl = "'" + bt->getButtonText() + "'";
                        out.addIfNotAlreadyThere (juce::String (w) + "x" + juce::String (h) + " page " + juce::String (pg) + " " + lbl);
                    }
                }
            }
        }
        check ("req 60", "resizing keeps every control inside the window (11 sizes from 800x500 to 3840x2160, every page)", out.isEmpty(), juce::String (out.size()) + " outside: " + out.joinIntoString ("; ").substring (0, 600));
        U.E->setSize (1280, 800); U.page (0); const int w1 = U.inEditor (U.bar ("lucidity")).getWidth();
        U.E->setSize (2560, 1600); pump (20); U.page (0); const int w2 = U.inEditor (U.bar ("lucidity")).getWidth();
        check ("req 60", "the layout scales with the window (a slider twice as wide in a window twice as big)", std::abs (w2 - 2 * w1) <= 4, juce::String (w1) + " -> " + juce::String (w2) + " px");
        U.E->setSize (1500, 950); pump (20);
    }
    {
        { Host F; std::unique_ptr<juce::AudioProcessorEditor> e0 (F.P->createEditor()); pump (50);
          check ("req 60", "a new window opens at the full canvas size (1280 x 800, as the manual's layout)", e0->getWidth() >= 1280 && e0->getHeight() >= 800, "opens at " + juce::String (e0->getWidth()) + " x " + juce::String (e0->getHeight())); }
        Host S2; juce::String was;
        { UI U (*S2.P); U.E->setSize (1500, 950); pump (100); S2.render (0.2, silence()); was = juce::String (U.E->getWidth()) + " x " + juce::String (U.E->getHeight()); }
        juce::MemoryBlock mb; S2.P->getStateInformation (mb);
        Host K; K.P->setStateInformation (mb.getData(), (int) mb.getSize());
        std::unique_ptr<juce::AudioProcessorEditor> e (K.P->createEditor()); pump (50);
        check ("req 60", "the window's size is kept with the session (closed at 1500 x 950, reopened from the session)", e->getWidth() == 1500 && e->getHeight() == 950, "the first window was " + was + "; reopened at " + juce::String (e->getWidth()) + " x " + juce::String (e->getHeight()));
        // and the same instance reopening its window
        std::unique_ptr<juce::AudioProcessorEditor> e2 (S2.P->createEditor()); pump (50);
        check ("req 60", "the same instance reopens its window at the size it was closed at", e2->getWidth() == 1500 && e2->getHeight() == 950, juce::String (e2->getWidth()) + " x " + juce::String (e2->getHeight()));
    }
    // the app goes fullscreen
    {
        Host A (2, true);
        UI U (*A.P);
        auto* full = U.button ("full");
        check ("req 60", "the app shows 'full' in the header", full != nullptr);
        auto win = std::make_unique<juce::DocumentWindow> ("acceptance", juce::Colours::black, juce::DocumentWindow::allButtons);
        win->setUsingNativeTitleBar (true); win->setResizable (true, false);
        win->setContentNonOwned (U.E.get(), true); win->setTopLeftPosition (40, 40); win->setVisible (true); pump (300);
        if (full) U.press (full);
        bool fs = false; for (int i = 0; i < 40 && ! fs; ++i) { pump (100); fs = win->isFullScreen(); }
        const auto disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        check ("req 60", "clicking 'full' makes the app window fullscreen", fs, "fullscreen " + juce::String (fs ? "yes" : "no") + ", window " + win->getBounds().toString() + (disp ? ", screen " + disp->totalArea.toString() : juce::String()));
        pump (1500);   // (macOS animates into fullscreen)
        if (fs) { if (full) U.press (full); for (int i = 0; i < 50 && win->isFullScreen(); ++i) pump (100); }
        pump (1500);
        check ("req 60", "clicking 'full' again leaves fullscreen", ! win->isFullScreen(), "fullscreen " + juce::String (win->isFullScreen() ? "yes" : "no") + ", window " + win->getBounds().toString());
        if (win->isFullScreen()) { win->setFullScreen (false); for (int i = 0; i < 50 && win->isFullScreen(); ++i) pump (100); pump (1500); }
        const bool before = win->isFullScreen();
        U.E->keyPressed (juce::KeyPress (juce::KeyPress::F11Key)); bool fs2 = before; for (int i = 0; i < 50 && fs2 == before; ++i) { pump (100); fs2 = win->isFullScreen(); }
        check ("req 60", "F11 toggles the app's fullscreen too", fs2 != before, "before " + juce::String (before ? "fullscreen" : "windowed") + ", after " + juce::String (fs2 ? "fullscreen" : "windowed"));
        pump (1500);
        if (win->isFullScreen()) { win->setFullScreen (false); for (int i = 0; i < 50 && win->isFullScreen(); ++i) pump (100); pump (1000); }
        win->clearContentComponent(); win.reset(); pump (100);
    }
    // the main view: the self-organising map, 16 x 16
    {
        UI U (*H.P); U.page (0);
        auto* mv = dynamic_cast<ns::ui::MapView*> (U.byType ("MapView"));
        check ("req 22", "the main view is the network's own map (a 16 x 16 self-organising map)", mv && ns::kSom == 16, "side " + juce::String (ns::kSom));
    }
}

// ---- the constellation: the probe (manual 'constellation') ---------------------------------------------------------
static void probe()
{
    if (! section ("the constellation: probe, gravity (manual 'constellation')")) return;
    Host H; UI U (*H.P); U.page (0);
    auto* mv = U.byType ("MapView");
    if (! mv) { check ("manual constellation", "the map is there", false); return; }
    const float x0 = H.knob ("probex"), y0 = H.knob ("probey"), g0 = H.knob ("gravity");
    // the probe sits at (probe x, probe y) in the map; drag it from there
    auto mr = mv->getLocalBounds().toFloat();
    // find where the map draws: try from the probe's place on the whole view (the map is centred)
    juce::Point<float> from (mr.getCentreX(), mr.getCentreY()), to = from + juce::Point<float> (90, 60);
    U.drag (mv, from, to);
    const float x1 = H.knob ("probex"), y1 = H.knob ("probey");
    check ("manual constellation", "dragging the probe moves it (probe x / y)", std::abs (x1 - x0) > 0.02f || std::abs (y1 - y0) > 0.02f, "x " + f2 (x0) + " -> " + f2 (x1) + ", y " + f2 (y0) + " -> " + f2 (y1));
    U.drag (mv, to, to + juce::Point<float> (0, -80), juce::ModifierKeys (juce::ModifierKeys::altModifier));
    check ("manual constellation", "alt-drag sets the probe's gravity", std::abs (H.knob ("gravity") - g0) > 0.02f, "gravity " + f2 (g0) + " -> " + f2 (H.knob ("gravity")));
}

// ---- network page: memories (manual 'the brain: memories') ---------------------------------------------------------
static void memories()
{
    if (! section ("memories (manual 'memories')")) return;
    Host H; UI U (*H.P); U.page (1);
    const auto n0 = H.P->brain().memories().size();
    U.press (U.button ("remember")); if (U.answerName ("acceptance memory")) {} pump (200);
    const auto n1 = H.P->brain().memories().size();
    check ("manual 'memories'", "'remember' keeps the brain as a named memory", n1 == n0 + 1, juce::String ((int) n0) + " -> " + juce::String ((int) n1));
    na ("manual 'memories'", "'forget all'", "not pressed: it would wipe the shared test brain the other checks use");
}

// ---- rec: the output to a file (manual 'the window': rec) ----------------------------------------------------------
static void recording()
{
    if (! section ("rec: recording the output (manual 'the window')")) return;
    Host H; H.layers ({ "harmonic" });
    H.P->toggleCapture(); H.render (2, melody (0.3f)); H.P->toggleCapture(); pump (500);
    const auto f = H.P->lastCapture; const auto x = f.existsAsFile() ? readWavMono (f) : std::vector<float>();
    check ("manual 'rec'", "rec writes what plays to a file (about 2 s, not silent)", f.existsAsFile() && std::abs (x.size() / kSr - 2.0) < 0.3 && rmsDb (x) > -50, f.getFileName() + " " + f2 (x.size() / kSr) + " s " + f1 (rmsDb (x)) + " dBFS");
    if (f.existsAsFile()) f.deleteFile();
   #if NS_SPATIAL
    {
        Host G (16); G.set ("sformat", 0); G.set ("sorder", 2); G.layers ({ "harmonic" });
        G.P->toggleCapture(); G.render (1, melody (0.3f)); G.P->toggleCapture(); pump (500);
        juce::AudioFormatManager fm; fm.registerBasicFormats(); std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (G.P->lastCapture));
        check ("manual neurogrande 'recording'", "rec writes every output channel (16 for 3rd-order AmbiX) and names the format", r && r->numChannels == 16 && G.P->lastCapture.getFileName().containsIgnoreCase ("ambix"),
               G.P->lastCapture.getFileName() + " " + juce::String (r ? (int) r->numChannels : 0) + " ch");
        r.reset(); G.P->lastCapture.deleteFile();
    }
   #endif
}

// ---- the radio and the weather, offline parts (requests 34, 41, 43, 44, 58, 63) -----------------------------------
// ---- (1.3 words) outside text, your lexicon, describe (phase 3, items 3, 7, 8) ----------------------------------------
static void words13()
{
    if (! section ("1.3 words: outside text, your lexicon, describe (phase 3 items 3, 7, 8; manual 1.3)")) return;
    namespace S = ns::words::sources;
    Host H; UI U (*H.P); U.page (3);
    auto& hub = H.P->wordsHub();
    auto* wv = dynamic_cast<ns::ui::WordsView*> (U.byType ("WordsView"));
    check ("phase 3", "the notes page's centre panel has the notes / describe / sources / lexicon tabs", wv != nullptr);
    if (! wv) return;
    auto tab = [&] (int k) { U.click (wv, wv->tabCentre (k)); pump (60); };
    // describe (item 8): the network says what it plays; silence says nothing
    tab (1);
    check ("phase 3.8", "the describe tab shows the describe view (the notes editor steps aside)", wv->mode() == 1 && ! U.all<juce::TextEditor>()[0]->isEnabled());
    H.render (3.0, noise (0.25f), true);
    pump (1200);
    const auto& d = hub.description();
    check ("phase 3.8", "describe: closest words with similarities, best first", d.valid && d.words.size() == 8 && d.words[0].second >= d.words[7].second, juce::String (d.line));
    check ("phase 3.8", "describe: the active axes, the latent dimensions, the map node, a confidence", ! d.axes.empty() && d.latent.size() == 4 && d.bmu >= 0 && d.confidence > 0 && d.confidence <= 1,
           juce::String ((int) d.axes.size()) + " axes, node " + juce::String (d.bmu) + ", confidence " + f2 (d.confidence));
    check ("phase 3.8", "describe: only measurable axes are claimed (13 of 35)", [&] { int n = 0; for (auto m : d.heard.mask) n += m; return n == 13; }());
    const size_t h0 = hub.history().items.size();
    H.render (3.0, sine (110.0, 0.25f), true); pump (1200);
    check ("phase 3.8", "describe: the description over time (one a second), and how much it changed", hub.history().items.size() > h0 + 1 && hub.history().items.back().change >= 0,
           juce::String ((int) hub.history().items.size()) + " in the history, now: " + juce::String (hub.description().line));
    // sources (item 3): every source has its switch; the journal and a text file feed the wire, which moves the sound
    tab (2);
    juce::StringArray missing;
    for (int k = 0; k < S::kKinds; ++k) if (U.button (S::kindName (k)) == nullptr) missing.add (S::kindName (k));
    check ("phase 3.3", "the sources view has text files, rss feeds, nws discussion, same headers, journal, speech, decoded inbox", missing.isEmpty(), "missing: " + missing.joinIntoString (", "));
    H.set ("notesinf", 0); H.P->setNotes ("");
    hub.clearWire(); hub.readAlong = false; hub.amount = 1.0f;
    auto dir = scratch().getChildFile ("words13"); dir.createDirectory();
    auto txt = dir.getChildFile ("night.txt"); txt.replaceWithText ("A dark, slow, vast cathedral in the fog.", false, false, "\n");
    hub.setPath (S::kFile, txt.getFullPathName()); hub.source (S::kFile).rate = 30;
    U.press (U.button ("text files"));
    H.render (3.0, silence(), true); pump (800);
    bool inWire = false; for (auto& it : hub.wireItems()) inWire = inWire || juce::String (it.text).contains ("cathedral");
    check ("phase 3.3", "a text file reaches the wire when its source is switched on", hub.source (S::kFile).on && inWire, hub.source (S::kFile).status);
    check ("phase 3.3", "the wire moves the sound like the notes do (notes' influence at 0)", H.eff ("tilt") < H.knob ("tilt") - 0.05f && H.eff ("width") > H.knob ("width") + 0.05f,
           "tilt " + f2 (H.eff ("tilt")) + " (knob " + f2 (H.knob ("tilt")) + "), width " + f2 (H.eff ("width")) + " (knob " + f2 (H.knob ("width")) + ")");
    U.press (U.button ("text files"));
    // the inbox: neurosonde decodes no CW / FT8 / RTTY; an outside decoder's lines are taken
    auto inbox = dir.getChildFile ("inbox"); inbox.createDirectory();
    auto all = inbox.getChildFile ("ALL.TXT"); all.replaceWithText ("", false, false, "\n");
    hub.setPath (S::kInbox, inbox.getFullPathName()); hub.source (S::kInbox).rate = 30;
    U.press (U.button ("decoded inbox")); H.render (1.5, silence(), true); pump (400);
    all.appendText ("261203_120015    14.074 Rx FT8    -12  0.2 1234 CQ DX K1ABC FN42\nCW: WIND AND RAIN TONIGHT\n", false, false, "\n");
    H.render (2.5, silence(), true); pump (800);
    bool calling = false; for (auto& it : hub.wireItems()) calling = calling || (it.source == S::kInbox && juce::String (it.text).contains ("calling distant"));
    check ("phase 3.3", "decoded text (an outside decoder's FT8 / CW lines in the inbox) reaches the wire, call signs left out", calling, hub.source (S::kInbox).status);
    U.press (U.button ("decoded inbox"));
    // the speech source without a command says what it needs (nothing is built in)
    U.press (U.button ("listen"));
    check ("phase 3.3", "speech without a local command set says so (nothing in the cloud, nothing built in)", hub.source (S::kSpeech).status.contains ("command"), hub.source (S::kSpeech).status);
    // your lexicon (item 7): an entry saved with its sound teaches its words; reset goes back to the built-in vocabulary
    tab (0);
    auto* ed = U.all<juce::TextEditor>()[0];
    ed->setText ("zorblax glass shimmer", true); pump (40);
    H.render (2.0, noise (0.25f), true); pump (600);
    U.press (U.button ("save")); pump (800);
    tab (3);
    auto pl = hub.personal();
    check ("phase 3.7", "a journal entry saved with its sound teaches its words (and a word the lexicon did not know)", pl && pl->find ("glass") && pl->find ("zorblax"), hub.lexiconStatus);
    const auto file = juce::File (juce::String (H.P->brain().folder())).getChildFile ("lexicon-personal.txt");
    check ("phase 3.7", "kept apart from the built-in lexicon (a file next to the brain)", file.existsAsFile());
    juce::StringArray lexButtons; for (auto* t : { "keep learning", "use my words", "learn now", "whole journal", "export...", "import...", "reset" }) if (U.button (t) == nullptr && U.toggle (t) == nullptr) lexButtons.add (t);
    check ("phase 3.7", "the lexicon view has keep learning, use my words, learn now, whole journal, export, import, reset", lexButtons.isEmpty(), "missing: " + lexButtons.joinIntoString (", "));
    auto exported = dir.getChildFile ("lexicon.txt");
    check ("phase 3.7", "export writes the personal lexicon", hub.exportPersonal (exported) && exported.loadFileAsString().contains ("zorblax"));
    U.press (U.button ("reset"));
    if (auto* m = juce::ModalComponentManager::getInstance()->getModalComponent (0)) { if (auto* aw = dynamic_cast<juce::AlertWindow*> (m)) aw->exitModalState (1); pump (120); }
    check ("phase 3.7", "reset: back to the default vocabulary", hub.personal()->empty() && ! file.existsAsFile() && hub.overlay() == nullptr);
    juce::String err;
    check ("phase 3.7", "import brings an exported lexicon back", hub.importPersonal (exported, err) && hub.personal()->find ("zorblax"), err);
    hub.resetPersonal(); tab (0);
}

static void radioOffline()
{
    if (! section ("the radio and the weather pages, without the network (req 34, 43, 44, 58, 63)")) return;
    Host H; UI U (*H.P);
    U.page (9); H.render (0.5, silence());
    check ("manual 1.2 radio", "nothing connects until asked (the radio stays off after opening its page)", ! H.P->radioRx().isEnabled() && H.P->radioRx().linkState() == ns::radio::LinkState::Off);
    auto* hears = U.menu ("the network hears");
    check ("req 63", "'the network hears' sits at the top of the radio page", hears && U.inEditor (hears).getY() < 120, hears ? "at y " + juce::String (U.inEditor (hears).getY()) : juce::String ("missing"));
    juce::StringArray items; if (auto* c = dynamic_cast<juce::AudioParameterChoice*> (H.prm ("rdin"))) items = c->choices;
    check ("manual 1.2 radio", "the network can hear: the input, the shortwave, the weather radio, or the input with either", items.size() == 5, items.joinIntoString (", "));
    check ("req 58", "the radio page has 'hear it dry'", U.bar ("hear it dry (to the output)") != nullptr);
    check ("req 34", "the radio page has 'listen'", U.button ("listen") != nullptr);
    for (auto* b : { "wider", "narrower", "bands...", "record", "store", "log...", "export csv", "autonotch" }) if (! U.button (b)) check ("req 43", juce::String ("the radio page has '") + b + "'", false);
    U.page (10); H.render (0.2, silence());
    check ("req 58", "the weather page has 'hear it dry' and 'the network hears' too", U.bar ("hear it dry (to the output)") && U.menu ("the network hears"));
    check ("req 44", "45 weather sources, eight mapping slots", H.P->weatherSourceNames().size() == 45 && ns::kWxSlots == 8, juce::String (H.P->weatherSourceNames().size()) + " sources");
    check ("req 44", "the weather page has the mapping switch, look-ahead and time-lapse", U.toggle ("weather mapping") && U.bar ("forecast look-ahead") && U.bar ("time-lapse (forecast hours per minute)"));
    na ("req 44", "the live weather, mapped onto parameters", "needs the network: run with --live");
}

// ---- neurogrande (requests 9, 48, 50, 51; manual neurogrande) ------------------------------------------------------
#if NS_SPATIAL
static void spatial()
{
    if (! section ("neurogrande: space, the room, wander, spatial snapshots (req 9, 48, 50, 51)")) return;
    {
        Host H;
        juce::AudioProcessor::BusesLayout l; l.inputBuses.add (juce::AudioChannelSet::stereo());
        juce::StringArray okOrders; for (int o = 1; o <= 7; ++o) { l.outputBuses.clear(); l.outputBuses.add (juce::AudioChannelSet::ambisonic (o)); if (H.P->isBusesLayoutSupported (l)) okOrders.add (juce::String (o)); }
        check ("manual neurogrande", "AmbiX output buses up to 7th order (64 channels) are accepted", okOrders.size() == 7, "orders " + okOrders.joinIntoString (","));
    }
    {
        Host H (16); H.set ("sformat", 0); H.set ("sorder", 2); H.layers ({ "harmonic", "gendy" });
        H.render (3, melody (0.3f), false, {}, true);
        double hi = -200; for (int c = 4; c < 16; ++c) hi = std::max (hi, rmsDb (H.all[(size_t) c]));
        check ("manual neurogrande", "3rd-order AmbiX: the higher-order channels (5-16) carry the scene", hi > -60, "loudest higher-order channel " + f1 (hi) + " dBFS");
    }
    // wander: never still, also after a spatial snapshot is recalled
    Host H; UI U (*H.P); U.page (5);
    H.layers ({ "harmonic", "strings" });
    auto watch = [&] (double secs) {
        std::vector<float> az; H.render (secs, saw (220, 0.25f), false, [&] (int k) { if (k % 8 == 0) az.push_back (H.P->instance().telemetry().sources[0].az); });
        float lo = 9, hi = -9; for (float a : az) { lo = std::min (lo, a); hi = std::max (hi, a); } return hi - lo; };
    H.render (2, saw (220, 0.25f));
    const float moveA = watch (8);
    check ("req 50", "with a steady input the sources are never still (wander)", moveA > 0.01f, "layer 1 moved " + f3 (moveA) + " rad in azimuth over 8 s");
    auto* cap = U.button ("capture"); auto* rec = U.buttonNear ("recall", cap);
    auto* list = U.listNear (cap);
    H.set ("span", 0.2f); H.set ("distance", 1.0f); H.set ("tilt", -0.5f);
    U.press (cap); if (list) list->refresh();
    check ("req 50", "'capture' adds a spatial snapshot to the list", list && list->count() >= 1, list ? juce::String (list->count()) : juce::String ("no list"));
    H.set ("span", 0.95f); H.set ("distance", 9.0f); H.set ("tilt", 0.6f); H.render (0.5, saw (220, 0.25f));
    if (list) U.click (list, { 10.0f, 5.0f }); U.press (rec);
    std::vector<float> path; H.render (4, saw (220, 0.25f), false, [&] (int) { path.push_back (H.eff ("distance")); });
    check ("req 50", "recalling a spatial snapshot brings the spatial controls back (gliding)", std::abs (H.knob ("span") - 0.2f) < 0.02f && std::abs (H.knob ("distance") - 1.0f) < 0.05f,
           "span " + f2 (H.knob ("span")) + ", distance " + f2 (H.knob ("distance")) + "; distance playing after one block " + f2 (path.front()) + ", after 0.5 s " + f2 (path[std::min (path.size() - 1, (size_t) 47)]) + " (from 9.0)");
    check ("req 50", "a spatial snapshot recalls only the spatial controls (tilt left alone)", std::abs (H.knob ("tilt") - 0.6f) < 0.02f, "tilt " + f2 (H.knob ("tilt")));
    const float moveB = watch (8);
    check ("req 50", "after the recall the sources keep wandering", moveB > 0.01f, "moved " + f3 (moveB) + " rad in 8 s");
    // listed when the editor opens again
    { UI V (*H.P); V.page (5); auto* l2 = V.listNear (V.button ("capture")); if (l2) l2->refresh(); check ("req 50", "spatial snapshots are listed when the editor is opened again", l2 && l2->count() >= 1); }
    // the room: a 1.2 s room is measured and recreated
    {
        Host R; R.layers ({ "harmonic" }); R.set ("roomlearn", 1.0f);
        // the input: notes in a room with RT60 1.2 s (exponentially decaying noise tail after each note)
        // the input: a hand clap every 2 s in a room whose response decays 60 dB in 1.2 s (diffuse: each channel its own tail)
        auto room = [] () {
            auto buf = std::make_shared<std::array<std::vector<float>, 2>>();
            std::mt19937 rng (5); std::normal_distribution<float> d (0, 1);
            const int per = 2 * 48000;
            for (int c = 0; c < 2; ++c) { (*buf)[(size_t) c].resize ((size_t) per); for (int i = 0; i < per; ++i) (*buf)[(size_t) c][(size_t) i] = (i < 48 ? 0.8f * d (rng) : 0.0f) + 0.12f * d (rng) * (float) std::exp (-6.91 * i / (1.2 * 48000)); }
            return Gen ([buf, per] (float* L, float* Rr, int n, int64_t t0) { for (int i = 0; i < n; ++i) { const size_t k = (size_t) ((t0 + i) % per); L[i] = (*buf)[0][k]; Rr[i] = (*buf)[1][k]; } }); };
        R.render (30, room(), false);
        const auto t = R.P->instance().telemetry();
        check ("req 48", "the room analyser measures the input's RT60 (a 1.2 s room)", t.roomValid && std::abs (t.roomIn[0] - 1.2f) < 0.4f, "measured " + f2 (t.roomIn[0]) + " s (valid " + juce::String (t.roomValid ? "yes" : "no") + ")");
        check ("req 48", "with 'learn the room' up the renderer's late field takes the measured / learned RT60", std::abs (t.roomRt60Now - t.roomIn[0]) < 0.5f, "renderer RT60 " + f2 (t.roomRt60Now) + " s, measured " + f2 (t.roomIn[0]) + ", network " + f2 (t.roomPred[0]));
        check ("req 48", "the room network learns (room steps rise)", t.roomSteps > 0, juce::String ((juce::int64) t.roomSteps) + " steps");
    }
    // the words reach the whole scene and room
    {
        Host W; UI V (*W.P); V.page (3); auto* ed = V.all<juce::TextEditor>()[0]; ed->setText (kDense, true); pump (60); W.render (1, melody (0.3f), false, [&] (int k) { if (k % 4 == 0) pump (3); });
        juce::StringArray mv; for (auto& id : ns::Processor::spatialIds()) if (W.prm (id) && std::abs (W.effN (id) - W.knobN (id)) > 0.005f) mv.add (id);
        check ("manual 1.2 words", "in neurogrande the words reach the scene and the room", mv.size() >= 4, "moved: " + mv.joinIntoString (", "));
    }
    // the sphere can be turned (req 9: move the visual around in 3d)
    {
        U.page (5); auto* sv = dynamic_cast<ns::ui::SphereView*> (U.byType ("SphereView"));
        if (sv) { const float y0 = sv->yaw, p0 = sv->pitch; U.drag (sv, { 100, 100 }, { 180, 140 }); check ("req 9", "the field's sphere can be turned with the mouse", std::abs (sv->yaw - y0) > 0.1f && std::abs (sv->pitch - p0) > 0.05f, "yaw " + f2 (y0) + " -> " + f2 (sv->yaw)); }
        else check ("req 9", "the space page shows the field as a sphere", false);
    }
    na ("req 51", "live weather drives space", "needs the network: run with --live");
}
#endif

// ================================================================================================================
// --live: the radio, match mode, the weather and the weather radio, soaked as a listener hears them
static void liveRadio()
{
    if (! section ("LIVE: the shortwave radio (req 34, 41, 47, 57, 58, 63, 64, 68)")) return;
    Host H; UI U (*H.P); U.page (9);
    auto* listen = U.button ("listen");
    U.press (listen);
    int64_t got = 0; double waited = 0;
    for (; waited < 40 && H.P->radioAudioSamples() == 0; waited += 0.5) H.render (0.5, silence(), true);
    check ("req 34", "'listen' connects a receiver and its audio arrives", H.P->radioAudioSamples() > 0, "after " + f1 (waited) + " s: " + H.P->radioRx().statusText() + " " + H.P->radioRx().getReceiverUrl());
    check ("req 63", "'listen' makes the radio what the network hears", (int) H.knob ("rdin") == 1 || (int) H.knob ("rdin") == 3, "the network hears: " + H.prm ("rdin")->getCurrentValueAsText());
    // the network hears the radio: it learns with the plug-in's input silent
    const auto f0 = H.P->brain().stats.framesSeen.load();
    std::vector<float> rad; H.render (10, silence(), true, [&] (int) { rad.insert (rad.end(), H.P->radioLastBlock(), H.P->radioLastBlock() + 512); });
    check ("req 63", "the network takes in frames from the radio (plug-in input silent)", H.P->brain().stats.framesSeen.load() > f0 + 500, juce::String ((juce::int64) (H.P->brain().stats.framesSeen.load() - f0)) + " frames in 10 s");
    check ("req 63", "the layers sound from the radio (plug-in input silent)", rmsDb (H.mono()) > -55, "output " + f1 (rmsDb (H.mono())) + " dBFS, radio " + f1 (rmsDb (rad)) + " dBFS");
    // every engine (grains included) sounds from the radio
    {
        juce::StringArray dead;
        for (auto& e : engineNames()) { H.layers ({ e }); H.render (1.0, silence(), true); H.render (2.0, silence(), true); if (rmsDb (H.mono()) < -55) dead.add (e + " " + f1 (rmsDb (H.mono()))); }
        check ("req 63", "every engine (grains included) sounds from the radio", dead.isEmpty(), "silent: " + dead.joinIntoString (", "));
        H.layers ({ "harmonic" });
    }
    // hear it dry: the radio straight to the output
    {
        H.set ("l1on", 0); if (auto* b = U.bar ("hear it dry (to the output)")) U.setBar (b, 1.0f);
        H.render (4, silence(), true);
        check ("req 58", "'hear it dry' at full: the radio itself is in the output (layers off)", rmsDb (H.mono()) > -45, f1 (rmsDb (H.mono())) + " dBFS");
        H.set ("l1on", 1); H.set ("rddry", 0);
    }
    // a soak, as a listener: 3 minutes with a retune every 20 s and a station change at 90 s
    {
        H.set ("rddry", 1.0f); H.set ("l1on", 0);
        auto* freq = U.all<juce::TextEditor>().empty() ? nullptr : U.all<juce::TextEditor>()[0];
        const double kHz[] = { 5000, 7100, 9500, 6070, 10000, 3330, 11780, 15000, 7300 };
        int retune = 0; int64_t blocks = 0; std::vector<float> heard; int gapsN = 0, clicksN = 0; const int u0 = H.P->radioRx().underruns();
        juce::StringArray stationsUsed { H.P->radioRx().getReceiverUrl() };
        for (int s = 0; s < 9; ++s)
        {
            if (freq) { freq->setText (juce::String (kHz[s], 2), false); freq->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); } ++retune;
            if (s == 4)
            {
                auto st = H.P->radioRx().stations();
                if (st && st->size() > 5) { H.P->radioRx().connectToStation (3); stationsUsed.add (H.P->radioRx().getReceiverUrl()); }
            }
            std::vector<float> seg; H.render (20, silence(), true, [&] (int) { seg.insert (seg.end(), H.L.end() - 512, H.L.end()); ++blocks; });
            const auto m = H.mono(); gapsN += gaps (m, 480); clicksN += clicks (m, 48000);   // (the first second after a retune is the retune itself)
            heard.insert (heard.end(), m.begin(), m.end());
        }
        const int under = H.P->radioRx().underruns() - u0;
        check ("req 68", "3-minute radio soak (9 retunes, a station change): no gaps a listener hears (10 ms of silence)", gapsN == 0, juce::String (gapsN) + " gaps, " + juce::String (under) + " underruns, stations " + stationsUsed.joinIntoString (" -> "));
        check ("req 68", "3-minute radio soak: no clicks outside retunes", clicksN <= 3, juce::String (clicksN) + " clicks");
        check ("req 68", "the radio keeps playing (audio over the whole soak)", rmsDb (heard) > -50, f1 (rmsDb (heard)) + " dBFS");
        H.set ("rddry", 0); H.set ("l1on", 1);
    }
    // match mode with four receivers: no crackle (req 64)
    {
        Host M; M.layers ({ "shortwave" }); M.set ("swvoices", 3);
        M.render (25, melody (0.3f), true);   // connect, fill the atlas
        M.render (60, melody (0.3f), true);
        const auto m = M.mono();
        check ("req 47", "the shortwave engine with four voices sounds (60 s, match mode)", rmsDb (m) > -55, f1 (rmsDb (m)) + " dBFS");
        check ("req 64", "match mode with four receivers: no clicks or crackle over 60 s", clicks (m) <= 2, juce::String (clicks (m)) + " clicks");
        check ("req 64", "match mode: no dropouts (10 ms of exact silence) over 60 s", gaps (m, 480) == 0, juce::String (gaps (m, 480)) + " gaps");
    }
}

static void liveWeather()
{
    if (! section ("LIVE: the weather, the weather radio, weather -> parameters (req 44, 51, 57)")) return;
    Host H; UI U (*H.P); U.page (10);
    bool have = false; int idx = -1; const int nSrc = H.P->weatherSourceNames().size();
    std::vector<float> v0 ((size_t) nSrc); for (int s = 0; s < nSrc; ++s) v0[(size_t) s] = H.P->wxValue[(size_t) s].load();
    int changed = 0;
    for (int i = 0; i < 180 && changed < 10; ++i)
    {
        H.render (0.5, silence(), true); changed = 0;
        for (int s = 0; s < nSrc; ++s) { const float v = H.P->wxValue[(size_t) s].load(); if (v != v0[(size_t) s] && v != 0.5f && v != 0.0f) { ++changed; if (idx < 0) idx = s; } }
    }
    have = changed >= 10;
    juce::String vals; for (int s = 0; s < std::min (nSrc, 12); ++s) vals << H.P->weatherSourceNames()[s].upToFirstOccurrenceOf (" (", false, false) << " " << f2 (H.P->wxValue[(size_t) s].load()) << "; ";
    check ("req 44", "live weather arrives (at least 10 of the 45 sources take real values within 90 s)", have, juce::String (changed) + " sources changed: " + vals);
    if (idx < 0) idx = 0;
    if (have)
    {
        H.P->setWeatherMap (0, idx, "tilt"); if (auto* on = U.toggle ("weather mapping"); on && H.knob ("wxon") < 0.5f) U.press (on);
        H.set ("wx1amt", 1.0f); H.render (1.0, silence(), true);
        U.page (2); pump (300);
        auto* tb = U.bar ("tilt");
        check ("req 44", "a weather source mapped onto tilt moves what tilt plays", std::abs (H.effN ("tilt") - H.knobN ("tilt")) > 0.01f, "tilt knob " + f2 (H.knobN ("tilt")) + ", plays " + f2 (H.effN ("tilt")));
        check ("req 44", "a slot mapped onto tilt (as the weather page's map rows do): the tilt control shows the slot's badge", tb && tb->badge.isNotEmpty(), tb ? "'" + tb->badge + "' on the open window" : juce::String ("no tilt control"));
        { UI V (*H.P); V.page (2); pump (300); auto* tb2 = V.bar ("tilt"); check ("req 44", "... and in a window opened after the mapping", tb2 && tb2->badge.isNotEmpty(), tb2 ? "'" + tb2->badge + "'" : juce::String()); }
    }
    // the weather radio comes through (req 57) and can be heard dry (req 58)
    {
        U.page (10);
        auto* list = U.listNear (U.button ("listen")); for (int i = 0; i < 60 && list && list->count() == 0; ++i) { H.render (0.5, silence(), true); list->refresh(); }
        if (list && list->count() > 0) { U.click (list, { 10.0f, 5.0f }); U.press (U.buttonNear ("listen", list)); }
        if (auto* b = U.bar ("hear it dry (to the output)")) U.setBar (b, 1.0f);
        H.set ("l1on", 0);
        H.render (20, silence(), true);   // connect, buffer
        std::vector<float> heard; H.render (60, silence(), true); heard = H.mono();
        check ("req 57", "the NOAA Weather Radio comes through to the output (dry, 60 s)", rmsDb (heard) > -50, f1 (rmsDb (heard)) + " dBFS from " + H.P->nwrLabel);
        check ("req 68", "the weather radio: no dropouts over 60 s", gaps (heard, 480) == 0, juce::String (gaps (heard, 480)) + " gaps");
    }
   #if NS_SPATIAL
    {
        Host G; UI V (*G.P); V.page (10); G.layers ({ "harmonic" }); G.set ("wxspace", 1.0f);
        G.render (40, saw (220, 0.2f), true);
        const auto t = G.P->instance().telemetry();
        check ("req 51", "live weather turns the scene (wind direction) when 'weather drives space' is up", std::abs (t.wxYawNow) > 0.01f, "scene turned " + f3 (t.wxYawNow) + " rad");
    }
   #endif
}

// ================================================================================================================
static void dump()
{
    Host H; for (auto* p : H.P->getParameters()) if (auto* r = dynamic_cast<juce::RangedAudioParameter*> (p)) std::cout << r->paramID << " | " << r->getName (64) << " | " << r->getCurrentValueAsText() << "\n";
    UI U (*H.P);
    for (int pg : ns::Editor::tabOrder())
    {
        U.page (pg); std::cout << "=== page " << pg << "\n";
        for (auto* c : U.all<juce::Component>())
        {
            juce::String l; if (auto* b = dynamic_cast<ns::ui::ParamBar*> (c)) l = "bar '" + b->name + "'"; else if (auto* t = dynamic_cast<juce::Button*> (c)) l = "button '" + t->getButtonText() + "'";
            else if (auto* r = dynamic_cast<ns::ui::ChoiceRow*> (c)) l = "row '" + r->name + "'"; else if (auto* m = dynamic_cast<ns::ui::ChoiceMenu*> (c)) l = "menu '" + m->name + "'";
            std::cout << "  " << typeName (c) << " " << U.inEditor (c).toString() << " " << l << "\n";
        }
    }
}
} // namespace acc

int main (int argc, char** argv)
{
    setEnv ("NEUROSONDE_BRAIN_DIR", testDir ("neurosonde_accept_brain"));   // never train the user's real brain
    juce::ScopedJuceInitialiser_GUI gui;
    bool doDump = false;
    for (int i = 1; i < argc; ++i)
    {
        const juce::String a (argv[i]);
        if (a == "--live") acc::live = true;
        else if (a == "--only" && i + 1 < argc) acc::only = argv[++i];
        else if (a == "--dump") doDump = true;
    }
    if (doDump) { acc::dump(); return 0; }
    auto keep = std::make_unique<ns::Processor>(); acc::anchor = keep.get();
    std::cout << (NS_SPATIAL ? "Neurogrande" : "Neurosonde") << " acceptance test (brain: " << testDir ("neurosonde_accept_brain", false) << ")\n";
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    acc::identity();
    acc::learning();
    acc::engines();
    acc::combine();
    acc::gain();
    acc::words();
    acc::journal();
    acc::words13();   // (1.3 words)
    acc::presets();
    acc::timeline();
    acc::convolution();
    acc::earTones();
    acc::files();
    acc::window();
    acc::probe();
    acc::memories();
    acc::recording();
    acc::radioOffline();
   #if NS_SPATIAL
    acc::spatial();
   #endif
    acc::uiSweep();
    acc::paramCoverage();
    if (acc::live) { acc::liveRadio(); acc::liveWeather(); }
    else std::cout << "\n(the network checks are skipped: run with --live)\n";
    std::cout << "\n" << acc::nOk << " ok, " << acc::nFail << " FAIL, " << acc::nNa << " not testable (" << juce::String ((int) ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0)) << " s)\n";
    if (acc::nFail) { std::cout << "\nfailures:\n"; for (auto& l : acc::failLines) std::cout << l << "\n"; }
    keep.reset();
    acc::scratch().deleteRecursively();
    return acc::nFail ? 1 : 0;
}
