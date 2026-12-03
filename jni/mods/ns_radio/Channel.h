// Neurosonde radio — one receiver channel: a KiwiSDR connection plus its audio chain (Receiver, resampler,
// clock recovery). Tuning is two-level: the receiver streams IQ around a server centre; the dial may sit
// anywhere inside that slice and is reached locally (a phase-continuous shift, effective the next block). Only
// when the passband would leave the slice is the server retuned; the IQ then switches sample-exactly at the
// first frame the receiver flags as the new frequency, and the old audio plays until then.
// Radio uses channel 0 as "the radio"; match mode adds up to three more as voices.
#pragma once
#include "Kiwi.h"
#include "SpectralTuner.h"

namespace ns::radio
{
class Channel
{
public:
    KiwiClient kiwi;

    //==============================================================================
    // message side

    /** dial (kHz), mode and passband for the audio; the server is retuned only if the passband leaves the slice
        (or always, with allowLocal = false). decisionMs (if > 0) is when the tuning was decided, for latency. */
    void tune (double dialKHz, dsp::Mode mode, dsp::Passband pb, bool allowLocal = true, int64_t decisionMs = 0)
    {
        std::lock_guard<std::mutex> l (tuneLock);
        // local if the passband (its real edges: a sideband sits on one side of the dial) stays inside the slice
        const double half = (kiwi.sampleRate() * 0.5 - 150.0) * 0.97, off = (dialKHz - centre) * 1000.0;
        const bool inside = allowLocal && centre >= 0 && off + pb.lo >= -half && off + pb.hi <= half;
        if (! inside) { centre = dialKHz; kiwi.setFrequency (centre); }
        lastTuneMs = net::nowMs();
        modeA = (int) mode; loA = pb.lo; hiA = pb.hi;
        if (decisionMs > 0) { decided = decisionMs; decidedLocal = inside; decidedKHz = dialKHz; }
        dial = dialKHz;
        ++tuneGen;
    }
    /** move the server centre onto the dial (when tuning has rested): seamless, via the frame marker */
    void recentre (int64_t idleMs = 1500)
    {
        std::lock_guard<std::mutex> l (tuneLock);
        if (centre >= 0 && std::abs (dial.load() - centre) > 1e-6 && net::nowMs() - lastTuneMs > idleMs) { centre = dial.load(); kiwi.setFrequency (centre); }
    }
    double serverCentreKHz() const { std::lock_guard<std::mutex> l (tuneLock); return centre; }
    double dialKHz() const { return dial.load(); }
    dsp::Mode mode() const { return (dsp::Mode) modeA.load(); }
    dsp::Passband passband() const { return { loA.load(), hiA.load() }; }
    /** match mode keeps the buffer as small as the network allows (it adapts to underruns) */
    void setLowLatency (bool on) { lowLatency = on; }

    //==============================================================================
    // audio side

    void prepare (double hostSampleRate, int maximumBlock)
    {
        hostRate = hostSampleRate > 0 ? hostSampleRate : 48000.0;
        serverRate = kiwi.sampleRate();
        rx.prepare (serverRate);
        resampler.prepare (serverRate, hostRate);
        drift.prepare (serverRate, hostRate, target);
        (void) maximumBlock;
        playing = false; fade = 0; lastSession = ~0u; streamCentre = -1;
        prepared = true;
    }

    /** realtime: n samples of this channel's audio (mono) into out; returns how many are real radio.
        tap (optional) receives the IQ consumed, for the live slice analysis. */
    int render (float* out, int n, dsp::Settings s, match::IqSpectrum* tap = nullptr)
    {
        if (! prepared) { std::fill (out, out + n, 0.0f); return 0; }
        auto& fifo = kiwi.iq();
        auto& marks = kiwi.markers();
        const uint32_t session = kiwi.audioSession();
        if (session != lastSession)
        {
            lastSession = session;
            fifo.skip (fifo.size());
            applyMarkers (marks, fifo.readPos());
            const double r = kiwi.sampleRate();
            if (r != serverRate) { if (! resampler.sameKernel (r, hostRate)) resampler.prepare (r, hostRate); serverRate = r; }
            resampler.reset();
            rx.prepare (serverRate);
            drift.prepare (serverRate, hostRate, target);
            playing = false;
        }
        s.mode = (dsp::Mode) modeA.load(); s.pb = { loA.load(), hiA.load() };
        rx.set (s);
        rx.setRssi (kiwi.rssi());
        // a local retune is heard from this block on
        const uint32_t tg = tuneGen.load();
        if (tg != seenTuneGen)
        {
            seenTuneGen = tg;
            if (decided.load() > 0 && decidedLocal.load()) { retuneLatency = (float) (net::nowMs() - decided.load()) + latencyMsFixed(); decided = 0; ++localRetunes; }
        }
        const bool linked = kiwi.state() == LinkState::Connected;
        double fill = fifo.size() + resampler.buffered();
        bufferedSec = (float) (fill / serverRate);
        if (! linked) { playing = false; std::fill (out, out + n, 0.0f); return 0; }
        adaptTarget();
        if (! playing)
        {
            if (fill < target * serverRate) { std::fill (out, out + n, 0.0f); applyMarkers (marks, fifo.readPos()); return 0; }
            playing = true; fade = 0;
            drift.prepare (serverRate, hostRate, target);
        }
        if (fill > (target + 1.2) * serverRate || (trimPending && fill > (target + 0.05) * serverRate))
        {
            fifo.skip ((int) (fill - target * serverRate)); ++trimCount;
            applyMarkers (marks, fifo.readPos());
            fill = fifo.size() + resampler.buffered();
            trimPending = false;
        }
        drift.target = target * serverRate;
        const double ratio = drift.update (fill, n / hostRate);
        const int got = resampler.process (out, n, ratio, [this, &fifo, &marks, tap] (float* dst, int count)
        {
            dsp::cf iq[64];
            int want = std::min (count, 64);
            // stop at the next centre marker so the shift changes on the exact sample
            CentreMarker mk;
            const size_t rp = fifo.readPos();
            if (marks.peek (mk) && mk.pos > rp) want = (int) std::min<size_t> ((size_t) want, mk.pos - rp);
            applyMarkers (marks, rp);
            rx.setShiftHz (streamCentre >= 0 ? (dial.load() - streamCentre) * 1000.0 : 0.0);
            const int k = fifo.pop (iq, want);
            if (k > 0)
            {
                rx.process (iq, dst, k);
                if (tap != nullptr) tap->push (iq, k, serverRate, streamCentre >= 0 ? streamCentre : dial.load());
            }
            return k;
        });
        for (int i = got; i < n; ++i) out[i] = 0.0f;
        if (got < n)
        {   // ran dry: fade out what there is (3 ms) rather than stop on a sample; it fades in again when it resumes
            const int f = std::min (got, (int) (0.003 * hostRate));
            for (int i = 0; i < f; ++i) out[got - f + i] *= 1.0f - (float) (i + 1) / (float) f;
            playing = false; ++underrunCount; sinceUnderrun = 0;
        }
        for (int i = 0; i < got && fade < 1.0f; ++i) { out[i] *= fade; fade = std::min (1.0f, fade + (float) (1.0 / (0.01 * hostRate))); }
        sinceUnderrun += n / hostRate;
        passbandLevel = rx.passbandDbm(); squelchIsOpen = rx.squelchOpen(); syncOffset = rx.syncOffsetHz(); syncLock = rx.syncLocked();
        return got;
    }

    // telemetry (any thread)
    float bufferedSeconds() const { return bufferedSec.load(); }
    /** IQ buffer + the chain's fixed delays (FIR, noise reduction, AGC look-ahead, resampler), ms */
    float latencyMs() const { return bufferedSec.load() * 1000.0f + latencyMsFixed(); }
    int underruns() const { return underrunCount.load(); }
    int trims() const { return trimCount.load(); }
    float lastRetuneLatencyMs() const { return retuneLatency.load(); }
    int localRetuneCount() const { return localRetunes.load(); }
    int serverRetuneCount() const { return serverRetunes.load(); }
    float passbandDbm() const { return passbandLevel.load(); }
    bool squelchOpen() const { return squelchIsOpen.load(); }
    float syncOffsetHz() const { return syncOffset.load(); }
    bool syncLocked() const { return syncLock.load(); }
    double streamCentreKHz() const { return streamCentreSeen.load(); }

private:
    static float latencyMsFixed() { return (127.0f + 256.0f + 72.0f + 8.0f) / 12.0f + 1.0f; }    // ~39 ms at 12 kHz
    void applyMarkers (dsp::SpscRing<CentreMarker>& marks, size_t readPos)
    {
        CentreMarker mk;
        while (marks.peek (mk) && mk.pos <= readPos)
        {
            CentreMarker tmp[1]; marks.pop (tmp, 1);
            streamCentre = mk.centreKHz; streamCentreSeen = mk.centreKHz;
            if (decided.load() > 0 && ! decidedLocal.load() && std::abs (decidedKHz.load() - mk.centreKHz) < 0.001)
            {
                retuneLatency = (float) (net::nowMs() - decided.load()) + latencyMsFixed();
                decided = 0; ++serverRetunes;
            }
        }
    }
    void adaptTarget()
    {
        const bool low = lowLatency.load();
        if (low != lowPrev) { lowPrev = low; target = low ? 0.15 : 0.3; trimPending = low; }
        // a dropout teaches the buffer: it grows by half (the internet stalled longer than it held), and eases back only
        // after a long quiet spell. Listening keeps at least 0.3 s; match mode, which wants retunes heard soon, 0.1 s.
        const double floorS = low ? 0.1 : 0.3, ceilS = low ? 0.6 : 1.2, quietS = low ? 30.0 : 60.0;
        if (underrunCount.load() != seenUnderruns) { seenUnderruns = underrunCount.load(); target = std::min (ceilS, std::max (floorS, target) * 1.5); }
        else if (sinceUnderrun > quietS) { sinceUnderrun = 0; target = std::max (floorS, target * 0.9); }
    }

    mutable std::mutex tuneLock;
    double centre = -1;                 // the server centre asked for (tuneLock)
    int64_t lastTuneMs = 0;
    std::atomic<double> dial { 7100.0 }, decidedKHz { 0 };
    std::atomic<int> modeA { (int) dsp::Mode::LSB };
    std::atomic<float> loA { -2700.0f }, hiA { -300.0f };
    std::atomic<int64_t> decided { 0 };
    std::atomic<bool> decidedLocal { false }, lowLatency { false };
    std::atomic<uint32_t> tuneGen { 0 };

    dsp::Receiver rx;
    dsp::Resampler resampler;
    dsp::DriftLoop drift;
    double hostRate = 48000.0, serverRate = 12000.0, streamCentre = -1, target = 0.3, sinceUnderrun = 0;
    bool prepared = false, playing = false, lowPrev = false, trimPending = false;
    float fade = 0;
    uint32_t lastSession = ~0u, seenTuneGen = 0;
    int seenUnderruns = 0;
    std::atomic<float> bufferedSec { 0 }, passbandLevel { -127.0f }, syncOffset { 0 }, retuneLatency { 0 };
    std::atomic<double> streamCentreSeen { -1 };
    std::atomic<bool> squelchIsOpen { false }, syncLock { false };
    std::atomic<int> underrunCount { 0 }, localRetunes { 0 }, serverRetunes { 0 }, trimCount { 0 };
};
} // namespace ns::radio
