// Cassetter: the user's cassetter plug-in (~/cassetter-plugin/Source/GrainVoice.h + PluginProcessor) for the
// tablet. 16 tapes; each is a Tone.js GrainPlayer port (grain clock at rate/grainSize, looping sources, overlap
// fades, detune, loop points, o/l/r/q modes, amp decay) -> bit crusher -> FFT smear -> feedback delay (pitch /
// fade, delay filter) -> highpass -> lowpass -> Tone.Limiter(-20) -> pan -> out + send to one FDN reverb.
// Every knob is one of 36 steps (0-z) as in the app, each with an LFO (tri/ramp/slewed/random, rate, depth).
// Notes 36..51 (C1..D#2, the plug-in's mapping; others wrap) play tapes 0..F in the tape's mode; loops stop on
// release. New on the tablet: a scrub head per tape (drag the reel), and tapes recorded from the Tap.
// In kt1 · cassetter: the kit's steps play tapes (notes at a sample offset in Event::w, started on the 64-sample
// grid of the block), and C_REC_BARS records exactly N bars of the input from the next downbeat.
#include "../core/Module.h"
#include "../core/Dsp.h"
#include "../core/Engine.h"

namespace tf
{
namespace
{
constexpr int kTapes = 16;
constexpr int kFirstNote = 36;

namespace knobs
{
enum Id { volume = 1, grainSize, playbackRate, detune, overlap, loopStart, loopEnd, bitCrusher, delayTime, feedback,
          highpassFilter, lowpassFilter, decay, pan, smear, reverb, delayType, delayFilter, count = 18 };
constexpr int slots = count + 1;
struct Info { const char* label; float min, max; int defaultStep; int choices; };
const Info& get(int k)
{
    static const Info t[slots] = {
        { "", 0, 0, 0, 0 },
        { "volume", -80, 0, 35, 0 }, { "grain size", 0.01f, 0.5f, 13, 0 }, { "playback rate", 0.5f, 2.0f, 11, 0 },
        { "detune", -1200, 1200, 18, 0 }, { "overlap", 0.01f, 0.2f, 17, 0 }, { "loop start", 0, 1, 0, 0 },
        { "loop end", 0, 1, 0, 0 }, { "bit crusher", 0, 8, 35, 0 }, { "delay time", 0, 1, 0, 0 }, { "feedback", 0, 1, 0, 0 },
        { "highpass", 0, 10000, 0, 0 }, { "lowpass", 0, 10000, 35, 0 }, { "decay", 0, 0, 35, 0 }, { "pan", -1, 1, 17, 0 },
        { "smear", 0, 1, 0, 0 }, { "reverb", 0, 1, 0, 0 }, { "delay type", 0, 1, 0, 2 }, { "delay filter", 0, 2, 0, 3 },
    };
    return t[clampi(k, 1, count)];
}
bool isSwitch(int k) { return get(k).choices > 0; }
float decaySeconds(float step) { return step > 34.5f ? 0.0f : 0.02f * std::pow(2.0f, step / 3.5f); }
float reverbSeconds(float step) { return 0.2f * std::pow(2.0f, clampf(step, 0, 35) / 5.5f); }
float value(int k, float step, double dur)
{
    const Info& in = get(k);
    if (k == decay) return decaySeconds(clampf(step, 0, 35));
    if (k == pan) return clampf((step - 17.0f) / 17.0f, -1, 1);
    if (in.choices > 0) return (float)clampi((int)std::lround(step), 0, in.choices - 1);
    float lo = in.min, hi = in.max;
    if (k == loopStart || k == loopEnd) hi = (float)dur;
    step = clampf(step, 0, 35);
    float v = lo + (hi - lo) / 35.0f * step;
    float tone = 0;
    const bool differs = k == grainSize ? (tone = 0.2f, true) : k == playbackRate ? (tone = 1.0f, true)
                       : k == detune ? (tone = 0.0f, true) : k == overlap ? (tone = 0.1f, true) : false;
    const float d = std::fabs(step - (float)in.defaultStep);
    if (differs && d < 1.0f) v += (tone - (lo + (hi - lo) / 35.0f * (float)in.defaultStep)) * (1.0f - d);
    return v;
}
}

namespace lfo
{
enum Wave { triangle = 0, ramp, slewed, random, numWaves };
double hz(int rateStep) { return 0.02 * std::pow(2.0, clampi(rateStep, 0, 35) / 3.5); }
float target(float base, int depth) { return clampf(base + (float)depth, 0, 35); }
struct Run
{
    double phase = 0;
    float prev = 0, next = 0;
    float tick(int wave, double rate, double dt, Rng& rng)
    {
        phase += rate * dt;
        if (phase >= 1.0) { phase -= std::floor(phase); prev = next; next = rng.uni(); }
        const float ph = (float)phase;
        switch (wave)
        {
            case ramp: return 1.0f - ph;
            case random: return next;
            case slewed: return prev + (next - prev) * (0.5f - 0.5f * std::cos(kPi * ph));
            default: return ph < 0.5f ? 2.0f * ph : 2.0f - 2.0f * ph;
        }
    }
};
}

enum PlayMode { modeOnce = 0, modeLoop, modeReverse, modeReverseLoop };

struct TapeSettings
{
    float volumeDb = 0, grainSize = 0.2f, rate = 1, detune = 0, overlap = 0.1f, loopStart = 0, loopEnd = 0;
    float bits = 8, delayTime = 0, feedback = 0, highpass = 0, lowpass = 10000;
    float decay = 0, pan = 0, smear = 0, reverb = 0;
    int delayType = 0, delayFilter = 0;
};

// ------------------------------------------------------------------------------------------------ GrainPlayer
class GrainPlayer
{
public:
    const SampleBuf* sample = nullptr;
    bool playing = false;
    int liveGrains = 0;
    double offset = 0;      // seconds (play head, for the UI)
    bool reverse = false;
    int maxGrains = 48;     // lowered by the overload guard

    bool hasSound() const { return playing || liveGrains > 0; }

    void setSample(const SampleBuf* s) { stopNow(); sample = s; }

    void trigger(int mode, const TapeSettings& t)
    {
        if (!sample) return;
        if (mode == modeOnce || mode == modeReverse) stopGrains();
        reverse = mode == modeReverse || mode == modeReverseLoop;
        const Region r = region(t);
        offset = r.start;
        remaining = (mode == modeOnce || mode == modeReverse) ? (r.end - r.start) * kSR : -1.0;
        untilNext = 0;
        playing = true;
        amp = 1;
    }
    void stop() { playing = false; stopGrains(); }

    void render(float* outL, float* outR, int num, const TapeSettings& t)
    {
        if (!sample || (!playing && liveGrains == 0)) return;
        const int n = sample->frames;
        const float* inL = sample->L.data();
        const float* inR = sample->R.data();
        const Region r = region(t);
        const double rate = std::max(0.01f, t.rate);
        const double interval = std::max(1.0, t.grainSize / rate * kSR);
        const double grainStep = std::pow(2.0, t.detune / 1200.0);
        const float targetGain = t.volumeDb <= -80.0f ? 0.0f : dbToGain(t.volumeDb);
        const float gainStep = (targetGain - gain) / (float)std::max(1, num);
        const float ampMul = t.decay > 0.0f ? (float)std::exp(std::log(0.001) / (t.decay * kSR)) : 1.0f;
        for (int i = 0; i < num; ++i)
        {
            if (playing)
            {
                if (remaining >= 0.0 && (remaining -= 1.0) < 0.0) stop();
                else if ((untilNext -= 1.0) <= 0.0)
                {
                    spawn(r, grainStep, t);
                    offset += t.grainSize;
                    untilNext += interval;
                }
            }
            float l = 0, rr = 0;
            liveGrains = 0;
            for (Grain& g : grains)
            {
                if (!g.active) continue;
                ++liveGrains;
                const float w = g.envelope();
                const int i0 = (int)g.pos;
                if (i0 >= 0 && i0 < n)
                {
                    const int i1 = std::min(i0 + 1, n - 1);
                    const float fr = (float)(g.pos - i0);
                    const int a = reverse ? n - 1 - i0 : i0, b = reverse ? n - 1 - i1 : i1;
                    l += (inL[a] + fr * (inL[b] - inL[a])) * w;
                    rr += (inR[a] + fr * (inR[b] - inR[a])) * w;
                }
                g.pos += g.step;
                if (g.pos >= g.loopEnd) g.pos -= (g.loopEnd - g.loopStart);
                if (++g.age >= g.stopAt + g.fadeOut) g.active = false;
            }
            if (playing && ampMul < 1.0f && (amp *= ampMul) < 0.001f) stop();
            gain += gainStep;
            outL[i] += l * gain * amp;
            outR[i] += rr * gain * amp;
        }
        gain = targetGain;
    }

    // play position 0..1 within the sample (for the reel)
    float position(const TapeSettings& t) const
    {
        if (!sample || sample->frames <= 0) return 0;
        const double dur = (double)sample->frames / kSR;
        const Region r = region(t);
        double o = offset;
        if (o >= r.end && r.end > r.start) o = std::fmod(o - r.start, r.end - r.start) + r.start;
        double f = o / dur;
        if (reverse) f = 1.0 - f;
        return (float)clampf((float)f, 0, 1);
    }

private:
    struct Region { double start, end; };
    Region region(const TapeSettings& t) const
    {
        const double dur = (double)sample->frames / kSR;
        double a = std::max(0.0, std::min(dur, (double)t.loopStart));
        double b = t.loopEnd > 0.0f ? std::max(0.0, std::min(dur, (double)t.loopEnd)) : dur;
        if (!(a < b)) { a = 0; b = dur; }
        if (reverse) return { dur - b, dur - a };
        return { a, b };
    }
    struct Grain
    {
        double pos = 0, step = 1, loopStart = 0, loopEnd = 1;
        int age = 0, fadeIn = 0, stopAt = 0, fadeOut = 0;
        bool active = false;
        float envelope() const
        {
            float e = 1.0f;
            if (age < fadeIn) e = (float)age / (float)fadeIn;
            if (age >= stopAt) e = fadeOut > 0 ? std::max(0.0f, 1.0f - (float)(age - stopAt) / (float)fadeOut) : 0.0f;
            return e;
        }
    };
    void spawn(Region r, double step, const TapeSettings& t)
    {
        double start = offset;
        if (start >= r.end) start = std::fmod(start - r.start, r.end - r.start) + r.start;
        if (start * kSR >= sample->frames) return;
        if (liveGrains >= maxGrains) return; // overload guard: let the ringing grains finish first
        for (Grain& g : grains)
        {
            if (g.active) continue;
            g.pos = start * kSR;
            g.step = step;
            g.loopStart = r.start * kSR;
            g.loopEnd = std::max(g.loopStart + 1.0, r.end * kSR);
            g.age = 0;
            g.fadeIn = offset < t.overlap ? 0 : (int)(t.overlap * kSR);
            g.stopAt = std::max(1, (int)(t.grainSize / std::max(0.01f, t.rate) * kSR));
            g.fadeOut = (int)(t.overlap * kSR);
            g.active = true;
            return;
        }
    }
    void stopGrains()
    {
        const int f = (int)(0.003 * kSR);
        for (Grain& g : grains)
            if (g.active && g.age < g.stopAt + g.fadeOut - f)
            {
                const float e = g.envelope();
                g.stopAt = g.age;
                g.fadeOut = std::max(1, (int)(f * e));
            }
    }
    void stopNow() { playing = false; for (Grain& g : grains) g.active = false; liveGrains = 0; }

    Grain grains[48];
    double untilNext = 0, remaining = -1;
    float gain = 1, amp = 1;
};

// Web Audio biquad (lowpass/highpass, Q in dB)
struct WebBiquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z[2][2] = {};
    float lastF = -1;
    bool lastHigh = false;
    void setup(bool high, double freq, double qDb = 1.0)
    {
        if ((float)freq == lastF && high == lastHigh) return;
        lastF = (float)freq; lastHigh = high;
        const double nyq = kSR * 0.5;
        if (freq >= nyq) { identity(!high); return; }
        if (freq <= 0.0) { identity(high); return; }
        const double w0 = 2.0 * M_PI * freq / kSR;
        const double alpha = std::sin(w0) / (2.0 * std::pow(10.0, qDb / 20.0));
        const double c = std::cos(w0), a0 = 1.0 + alpha;
        const double bb = high ? (1.0 + c) / 2.0 : (1.0 - c) / 2.0;
        b0 = bb / a0; b1 = (high ? -2.0 * bb : 2.0 * bb) / a0; b2 = bb / a0;
        a1 = -2.0 * c / a0; a2 = (1.0 - alpha) / a0;
    }
    float process(float x, int ch)
    {
        double* s = z[ch];
        const double y = b0 * x + s[0];
        s[0] = b1 * x - a1 * y + s[1];
        s[1] = b2 * x - a2 * y;
        return (float)y;
    }
    void reset() { z[0][0] = z[0][1] = z[1][0] = z[1][1] = 0; }
    void identity(bool pass) { b0 = pass ? 1.0 : 0.0; b1 = b2 = a1 = a2 = 0.0; }
};

// Tone.Limiter(-20)
struct WebCompressor
{
    float att = 0, rel = 0, env = 0, makeup = 1;
    static float curve(float x)
    {
        const float T = -20.0f, K = 30.0f, R = 12.0f;
        if (x < T) return x;
        if (x < T + K) return x + (1.0f / R - 1.0f) * (x - T) * (x - T) / (2.0f * K);
        return T + K * (1.0f + 1.0f / R) * 0.5f + (x - T - K) / R;
    }
    void prepare()
    {
        att = std::exp(-1.0f / (0.001f * kSR));
        rel = std::exp(-1.0f / (0.25f * kSR));
        env = 0;
        makeup = std::pow(1.0f / dbToGain(curve(0.0f)), 0.6f);
    }
    void process(float& l, float& r)
    {
        const float peak = std::max(std::fabs(l), std::fabs(r));
        env = peak > env ? att * env + (1.0f - att) * peak : rel * env + (1.0f - rel) * peak;
        const float inDb = env > 1e-6f ? 20.0f * std::log10(env) : -120.0f;
        const float g = dbToGain(curve(inDb) - inDb) * makeup;
        l *= g; r *= g;
    }
};

// FFT smear (N=1024 / hop 256 on the tablet; the plug-in used 2048 / 512)
struct SpectralSmear
{
    static constexpr int N = 1024, hop = N / 4, bins = N / 2 + 1;
    RealFFT* fft = nullptr;
    const float* window = nullptr;
    float inL[N] = {}, inR[N] = {}, accL[N] = {}, accR[N] = {}, outL[hop] = {}, outR[hop] = {}, magL[bins] = {}, magR[bins] = {};
    int count = 0;
    float mixNow = 0;
    bool idle = true;
    Rng rng { 0x5a3e };
    void reset()
    {
        std::memset(inL, 0, sizeof(inL)); std::memset(inR, 0, sizeof(inR));
        std::memset(accL, 0, sizeof(accL)); std::memset(accR, 0, sizeof(accR));
        std::memset(outL, 0, sizeof(outL)); std::memset(outR, 0, sizeof(outR));
        std::memset(magL, 0, sizeof(magL)); std::memset(magR, 0, sizeof(magR));
        count = 0; mixNow = 0; idle = true;
    }
    void process(float* L, float* R, int num, float mix, float* scratchT, float* scratchS)
    {
        if (mix <= 0.0f && mixNow <= 0.0f) { if (!idle) reset(); return; }
        idle = false;
        const float step = (mix - mixNow) / (float)std::max(1, num);
        for (int i = 0; i < num; ++i)
        {
            inL[N - hop + count] = L[i];
            inR[N - hop + count] = R[i];
            const float wl = outL[count], wr = outR[count];
            mixNow = clampf(mixNow + step, 0, 1);
            L[i] += (wl - L[i]) * mixNow;
            R[i] += (wr - R[i]) * mixNow;
            if (++count == hop)
            {
                count = 0;
                frame(inL, accL, outL, magL, scratchT, scratchS);
                frame(inR, accR, outR, magR, scratchT, scratchS);
            }
        }
        mixNow = mix;
    }
    void frame(float* in, float* acc, float* out, float* mag, float* t, float* s)
    {
        const float keepK = 0.93f;
        for (int i = 0; i < N; ++i) t[i] = in[i] * window[i];
        fft->forward(t, s);
        for (int b = 0; b < bins; ++b)
        {
            const float re = s[2 * b], im = s[2 * b + 1];
            mag[b] = keepK * mag[b] + (1.0f - keepK) * std::sqrt(re * re + im * im);
            if (b == 0 || b == bins - 1) { s[2 * b] = mag[b]; s[2 * b + 1] = 0; continue; }
            const float ph = rng.uni();
            s[2 * b] = mag[b] * std::cos(kTwoPi * ph);
            s[2 * b + 1] = mag[b] * std::sin(kTwoPi * ph);
        }
        fft->inverse(s, t);
        const float g = std::sqrt((1.0f + keepK) / (1.0f - keepK)) / 1.5f;
        for (int i = 0; i < N; ++i) acc[i] += t[i] * window[i] * g;
        std::memcpy(out, acc, sizeof(float) * hop);
        std::memmove(acc, acc + hop, sizeof(float) * (N - hop));
        std::memset(acc + N - hop, 0, sizeof(float) * hop);
        std::memmove(in, in + hop, sizeof(float) * (N - hop));
    }
};

// the shared reverb: highpass 250 Hz -> 2 allpasses per side -> 8-line Hadamard FDN with damped lines
struct FdnReverb
{
    static constexpr int lines = 8;
    std::vector<float> line[lines], apBuf[4];
    int len[lines] = {}, pos[lines] = {}, apPos[4] = {};
    float gain[lines] = {}, damp[lines] = {}, dampCoef = 0, decayNow = -1;
    WebBiquad hpL, hpR;
    void prepare()
    {
        const double scale = kSR / 48000.0;
        static const int lens[lines] = { 1427, 1741, 2053, 2389, 2707, 3049, 3371, 3709 };
        static const int ap[4] = { 142, 107, 379, 277 };
        for (int i = 0; i < lines; ++i) { len[i] = std::max(8, (int)(lens[i] * scale)); line[i].assign(len[i], 0.0f); pos[i] = 0; damp[i] = 0; }
        for (int i = 0; i < 4; ++i) { apBuf[i].assign(std::max(4, (int)(ap[i] * scale)), 0.0f); apPos[i] = 0; }
        hpL.setup(true, 250.0, 0.0); hpR = hpL; hpL.reset(); hpR.reset();
        dampCoef = std::exp(-kTwoPi * 6500.0f / kSR);
        setDecay(1.7f);
    }
    void clear()
    {
        for (int i = 0; i < lines; ++i) { std::fill(line[i].begin(), line[i].end(), 0.0f); damp[i] = 0; }
        for (int i = 0; i < 4; ++i) std::fill(apBuf[i].begin(), apBuf[i].end(), 0.0f);
    }
    void setDecay(float seconds)
    {
        if (std::fabs(seconds - decayNow) < 1e-4f) return;
        decayNow = seconds;
        for (int i = 0; i < lines; ++i) gain[i] = (float)std::pow(10.0, -3.0 * len[i] / (std::max(0.05f, seconds) * kSR));
    }
    float allpass(int i, float x)
    {
        std::vector<float>& b = apBuf[i];
        int& p = apPos[i];
        const float d = b[p];
        const float v = x + 0.6f * d;
        b[p] = v;
        if (++p >= (int)b.size()) p = 0;
        return d - 0.6f * v;
    }
    void process(const float* inL, const float* inR, float* outL, float* outR, int num)
    {
        for (int n = 0; n < num; ++n)
        {
            const float l = allpass(1, allpass(0, hpL.process(inL[n], 0)));
            const float r = allpass(3, allpass(2, hpR.process(inR[n], 1)));
            float y[lines];
            for (int i = 0; i < lines; ++i)
            {
                const float v = line[i][pos[i]];
                damp[i] = v + dampCoef * (damp[i] - v);
                y[i] = damp[i] * gain[i];
            }
            for (int h = 1; h < lines; h <<= 1)
                for (int i = 0; i < lines; i += h << 1)
                    for (int j = i; j < i + h; ++j) { const float a = y[j], b = y[j + h]; y[j] = a + b; y[j + h] = a - b; }
            const float norm = 0.35355339f;
            float oL = 0, oR = 0;
            for (int i = 0; i < lines; ++i)
            {
                const float v = line[i][pos[i]];
                if (i % 2 == 0) oL += (i % 4 == 0 ? v : -v); else oR += (i % 4 == 1 ? v : -v);
                line[i][pos[i]] = y[i] * norm + (i % 2 == 0 ? l : r);
                if (++pos[i] >= len[i]) pos[i] = 0;
            }
            outL[n] += oL * 0.5f;
            outR[n] += oR * 0.5f;
        }
    }
};

// one tape: player + scrub head + its own effects
struct TapeChain
{
    GrainPlayer player;
    std::vector<float> dL, dR;
    int writePos = 0, quiet = 1 << 30, filterType = -1;
    float delayNow = 128, delayTarget = 128, tapA = 128, tapB = 128, fade = 0, panNow = -2, sendNow = 0;
    bool fading = false;
    WebBiquad hp, lp, dfilt;
    SpectralSmear smear;
    WebCompressor comp;
    float peak = 0;
    // scrub ("reel"): a head that follows the finger
    bool scrubbing = false;
    float scrubTarget = 0, scrubPos = 0, scrubEnv = 0;

    void prepare(RealFFT* fft, const float* win)
    {
        dL.assign((size_t)kSR + 256, 0.0f);
        dR.assign((size_t)kSR + 256, 0.0f);
        writePos = 0;
        delayNow = delayTarget = tapA = tapB = 128;
        smear.fft = fft; smear.window = win; smear.reset();
        comp.prepare();
        panNow = -2;
        quiet = 1 << 30;
    }
    void clearFx()
    {
        std::fill(dL.begin(), dL.end(), 0.0f); std::fill(dR.begin(), dR.end(), 0.0f);
        hp.reset(); lp.reset(); dfilt.reset(); smear.reset(); quiet = 1 << 30;
    }
    bool busy() const { return player.hasSound() || scrubbing || scrubEnv > 0 || quiet < (int)(kSR * 1.5f); }

    void process(float* outL, float* outR, float* sendL, float* sendR, int num, const TapeSettings& t, float* L, float* R, float* sT, float* sS)
    {
        const bool sounding = player.hasSound() || scrubbing || scrubEnv > 0.0001f;
        if (!sounding && quiet > (int)(kSR * 1.5f)) { peak = 0; return; }
        std::memset(L, 0, sizeof(float) * num);
        std::memset(R, 0, sizeof(float) * num);
        player.render(L, R, num, t);
        // scrub head
        if ((scrubbing || scrubEnv > 0.0001f) && player.sample)
        {
            const SampleBuf* s = player.sample;
            const int n = s->frames;
            const float g = t.volumeDb <= -80.0f ? 0.0f : dbToGain(t.volumeDb);
            for (int i = 0; i < num; ++i)
            {
                scrubPos += (scrubTarget - scrubPos) * 0.0025f;
                scrubEnv += ((scrubbing ? 1.0f : 0.0f) - scrubEnv) * 0.004f;
                const float x = scrubPos * (float)(n - 4);
                const int i0 = clampi((int)x, 1, n - 3);
                const float f = x - (float)(int)x;
                L[i] += hermite(s->L[i0 - 1], s->L[i0], s->L[i0 + 1], s->L[i0 + 2], f) * scrubEnv * g;
                R[i] += hermite(s->R[i0 - 1], s->R[i0], s->R[i0 + 1], s->R[i0 + 2], f) * scrubEnv * g;
            }
        }
        // bit crusher
        if (t.bits < 7.99f)
        {
            const float q = std::pow(2.0f, std::max(0.0f, t.bits) - 1.0f);
            if (q <= 0.5f) { std::memset(L, 0, sizeof(float) * num); std::memset(R, 0, sizeof(float) * num); }
            else for (int i = 0; i < num; ++i) { L[i] = std::round(L[i] * q) / q; R[i] = std::round(R[i] * q) / q; }
        }
        else
        {
            const float q = 128.0f; // 8 bits, as in the app
            for (int i = 0; i < num; ++i) { L[i] = std::round(L[i] * q) / q; R[i] = std::round(R[i] * q) / q; }
        }
        smear.process(L, R, num, clampf(t.smear, 0, 1), sT, sS);

        const int dlen = (int)dL.size();
        delayTarget = clampf(t.delayTime * kSR, 128.0f, (float)dlen - 2.0f);
        const bool fadeMode = t.delayType == 1;
        const float fb = clampf(t.feedback, 0, 1);
        hp.setup(true, t.highpass);
        lp.setup(false, t.lowpass);
        if (t.delayFilter != filterType)
        {
            filterType = t.delayFilter;
            if (filterType == 1) { dfilt.lastF = -1; dfilt.setup(false, 2500.0, 0.0); }
            if (filterType == 2) { dfilt.lastF = -1; dfilt.setup(true, 600.0, 0.0); }
            dfilt.reset();
        }
        const float fadeStep = 1.0f / (0.05f * kSR);
        const float smoothK = 1.0f - std::exp(-1.0f / (0.05f * kSR / 4.6f));
        const float panTo = clampf(t.pan, -1, 1);
        if (panNow < -1.5f) panNow = panTo;
        const float panStep = (panTo - panNow) / (float)num;
        const float sendTo = clampf(t.reverb, 0, 1);
        const float sendStep = (sendTo - sendNow) / (float)num;
        auto read = [&](const std::vector<float>& d, float dt) {
            double rp = writePos - (double)dt;
            if (rp < 0) rp += dlen;
            const int i0 = (int)rp, i1 = (i0 + 1) % dlen;
            const float fr = (float)(rp - i0);
            return d[i0] + fr * (d[i1] - d[i0]);
        };
        float pk = 0;
        for (int i = 0; i < num; ++i)
        {
            float yl, yr;
            if (fadeMode)
            {
                if (!fading && std::fabs(delayTarget - tapA) > 0.5f) { tapB = delayTarget; fade = 0; fading = true; }
                yl = read(dL, tapA); yr = read(dR, tapA);
                if (fading)
                {
                    const float bl = read(dL, tapB), br = read(dR, tapB);
                    yl += (bl - yl) * fade; yr += (br - yr) * fade;
                    if ((fade += fadeStep) >= 1.0f) { tapA = tapB; fading = false; }
                }
            }
            else
            {
                delayNow += (delayTarget - delayNow) * smoothK;
                yl = read(dL, delayNow); yr = read(dR, delayNow);
            }
            if (filterType > 0) { yl = dfilt.process(yl, 0); yr = dfilt.process(yr, 1); }
            dL[writePos] = L[i] + fb * yl;
            dR[writePos] = R[i] + fb * yr;
            writePos = (writePos + 1) % dlen;
            float l = lp.process(hp.process(yl, 0), 0);
            float r = lp.process(hp.process(yr, 1), 1);
            comp.process(l, r);
            panNow += panStep;
            l *= panNow > 0.0f ? std::cos(panNow * kPi * 0.5f) : 1.0f;
            r *= panNow < 0.0f ? std::cos(panNow * kPi * 0.5f) : 1.0f;
            sendNow += sendStep;
            outL[i] += l; outR[i] += r;
            sendL[i] += l * sendNow; sendR[i] += r * sendNow;
            pk = std::max(pk, std::max(std::fabs(l), std::fabs(r)));
        }
        panNow = panTo; sendNow = sendTo;
        if (fadeMode) delayNow = fading ? tapB : tapA;
        else { tapA = delayNow; fading = false; }
        quiet = (sounding || pk > 1e-6f) ? 0 : quiet + num;
        peak = std::max(pk, peak * 0.9f);
    }
};

enum P { VOLUME, REVERB_DECAY, NPARAMS };
const ParamSpec kSpecs[NPARAMS] = {
    { "volume", -24, 6, 0, LIN, "dB", "volume" },
    { "rvbdecay", 0, 35, 17, INT, "", "reverb decay" },
};

// commands
enum Cmd { C_TRIGGER = 1, C_STOP = 2, C_STEP = 3, C_LFO = 4, C_MODE = 5, C_CLEAR = 6, C_STOPALL = 7, C_SELECT = 8,
           C_SCRUB = 9, C_RESETKNOBS = 10, C_REC_FREEZE = 11, C_REC_RESUME = 12,
           C_REC_BARS = 13 }; // x = bars (1..8): freeze the input history after N bars from the next downbeat
constexpr int kRec = 44100 * 30;     // input history (stereo)
constexpr int kChunk = 8192;         // frames per readArray chunk when exporting it
} // namespace

class Cassetter : public Module
{
public:
    int id() const override { return M_CASSETTER; }
    const char* name() const override { return "cassetter"; }
    const ParamSpec* specs(int& n) const override { n = NPARAMS; return kSpecs; }
    // it hears what the effects rack routes into it (any app, or the Tap) and keeps the last 30 s of that, to
    // record tapes from. Its input is not heard through it, so it never claims the Tap's dry sound, and a
    // fresh session doesn't route the Tap into it (tapes can be grabbed from the Tap history anyway).
    bool takesInput() const override { return true; }
    bool passesInput() const override { return false; }
    bool tapByDefault() const override { return false; }

    void prepare() override
    {
        fft.init(SpectralSmear::N);
        for (int i = 0; i < SpectralSmear::N; ++i) win[i] = 0.5f - 0.5f * std::cos(kTwoPi * (float)i / (float)SpectralSmear::N);
        for (int t = 0; t < kTapes; ++t)
        {
            tapes[t].prepare(&fft, win);
            mode[t] = modeOnce;
            for (int k = 1; k <= knobs::count; ++k) { steps[t][k] = (float)knobs::get(k).defaultStep; lfoSet[t][k][0] = 0; lfoSet[t][k][1] = 17; lfoSet[t][k][2] = 0; modStep[t][k] = steps[t][k]; }
            peaksCopy[t].assign(2048, 0.0f);
            stateChar[t] = -1;
        }
        reverb.prepare();
        recL.assign(kRec, 0.0f);
        recR.assign(kRec, 0.0f);
        recW = 0; recFill = 0; recFrozen = false; recLen = 0;
        scratchT.assign(SpectralSmear::N, 0.0f);
        scratchS.assign(SpectralSmear::N + 2, 0.0f);
    }

    void reset() override
    {
        for (int t = 0; t < kTapes; ++t) { tapes[t].player.stop(); tapes[t].scrubbing = false; tapes[t].clearFx(); }
        reverb.clear();
        nPendT = 0;
        armBars = 0;
    }

    void onEvent(const Event& e) override
    {
        switch (e.type)
        {
            case EV_NOTE_ON:
            {
                const int t = tapeFor(e.x);
                lastNote = (int)std::lround(e.x);
                noteTape[noteSlot(e.a)] = t;
                setState(107, (float)++notesIn);
                // a note from another module (kt1's steps) can land inside the block: start it there
                const int off = (int)e.w;
                if (off > 0 && nPendT < kPendT) { pendT[nPendT].tape = t; pendT[nPendT].at = off; ++nPendT; }
                else trigger(t, mode[t]);
                break;
            }
            case EV_NOTE_OFF:
            {
                const int s = findNote(e.a);
                if (s < 0) break;
                const int t = noteTape[s];
                noteTag[s] = -1;
                if (t >= 0 && (mode[t] == modeLoop || mode[t] == modeReverseLoop)) stopTape(t);
                break;
            }
            case EV_ALL_OFF:
                for (int t = 0; t < kTapes; ++t) stopTape(t);
                break;
            case EV_TOUCH:
            {
                // zone 1: the reel of the selected tape (x = position)
                if (e.a != 1) break;
                TapeChain& tc = tapes[selected];
                if (e.b == 0) { tc.scrubbing = true; tc.scrubTarget = e.x; tc.scrubPos = e.x; tc.quiet = 0; }
                else if (e.b == 1) tc.scrubTarget = e.x;
                else tc.scrubbing = false;
                break;
            }
            case EV_CMD:
            {
                const int t = clampi((int)e.x, 0, kTapes - 1);
                switch (e.a)
                {
                    case C_TRIGGER: { const int m = (int)e.y; trigger(t, m >= 0 && m <= 3 ? m : mode[t]); if (m >= 0 && m <= 3) mode[t] = m; break; }
                    case C_STOP: stopTape(t); break;
                    case C_STEP:
                    {
                        const int k = clampi((int)e.y, 1, knobs::count);
                        const int mx = knobs::isSwitch(k) ? knobs::get(k).choices - 1 : 35;
                        steps[t][k] = (float)clampi((int)std::lround(e.z), 0, mx);
                        break;
                    }
                    case C_LFO:
                    {
                        const int k = clampi((int)e.y, 1, knobs::count), f = clampi((int)e.z, 0, 2);
                        const int v = (int)std::lround(e.w);
                        lfoSet[t][k][f] = f == 0 ? clampi(v, 0, 3) : f == 1 ? clampi(v, 0, 35) : clampi(v, -35, 35);
                        break;
                    }
                    case C_MODE: mode[t] = clampi((int)e.y, 0, 3); break;
                    case C_CLEAR:
                        tapes[t].player.setSample(nullptr);
                        tapes[t].scrubbing = false;
                        if (samples[t] && eng) eng->trash(samples[t]);
                        samples[t] = nullptr;
                        std::fill(peaksCopy[t].begin(), peaksCopy[t].end(), 0.0f);
                        stateChar[t] = -1;
                        break;
                    case C_STOPALL: for (int i = 0; i < kTapes; ++i) stopTape(i); break;
                    case C_SELECT: selected = t; break;
                    case C_RESETKNOBS:
                        for (int k = 1; k <= knobs::count; ++k) { steps[t][k] = (float)knobs::get(k).defaultStep; lfoSet[t][k][2] = 0; }
                        break;
                    case C_REC_FREEZE: // hold the input history still and mark the last x seconds for export
                        recFrozen = true;
                        armBars = 0;
                        recLen = clampi((int)(e.x * kSR), 0, std::min(recFill, kRec - 1));
                        break;
                    case C_REC_RESUME: recFrozen = false; recLen = 0; armBars = 0; break;
                    case C_REC_BARS: // arm: the next downbeat starts it, N bars later the history freezes (process)
                        if (!recFrozen) { armBars = clampi((int)std::lround(e.x), 1, 8); armStart = -1; armCount = 0; }
                        break;
                    default: break;
                }
                break;
            }
            default: break;
        }
    }

    SampleBuf* adoptSample(int slot, SampleBuf* s) override
    {
        if (slot < 0 || slot >= kTapes || !s) return s;
        SampleBuf* old = samples[slot];
        samples[slot] = s;
        tapes[slot].player.setSample(s);
        tapes[slot].scrubbing = false;
        const int np = std::min((int)s->peaks.size(), 2048);
        for (int i = 0; i < np; ++i) peaksCopy[slot][i] = s->peaks[i];
        stateChar[slot] = -1;
        return old;
    }

    int readArray(int which, float* out, int max) override
    {
        if (which == 0)
        {
            const int t = selected;
            const int n = std::min(max, 2048);
            for (int i = 0; i < n; ++i) out[i] = peaksCopy[t][i];
            return samples[t] ? n : 0;
        }
        if (which >= 100 && which < 100 + kTapes) // peaks of any tape (pad thumbnails), 128 pairs
        {
            const int t = which - 100;
            if (!samples[t]) return 0;
            const int n = std::min(max / 2, 128);
            for (int i = 0; i < n; ++i)
            {
                float lo = 0, hi = 0;
                for (int k = i * 8; k < i * 8 + 8; ++k) { lo = std::min(lo, peaksCopy[t][2 * k]); hi = std::max(hi, peaksCopy[t][2 * k + 1]); }
                out[2 * i] = lo; out[2 * i + 1] = hi;
            }
            return n * 2;
        }
        if (which >= 1000 && recFrozen)
        {
            // export of the frozen input history, oldest first, kChunk stereo frames per chunk (interleaved)
            const int chunk = which - 1000, first = chunk * kChunk;
            const int n = std::min(std::min(kChunk, recLen - first), max / 2);
            if (n <= 0) return 0;
            int k = recW - recLen + first;
            while (k < 0) k += kRec;
            for (int i = 0; i < n; ++i)
            {
                out[2 * i] = recL[k];
                out[2 * i + 1] = recR[k];
                if (++k >= kRec) k = 0;
            }
            return n * 2;
        }
        if (which == 1)
        {
            // steps[16][19], live[16][19], lfo[16][19][3], modes[16]
            int k = 0;
            auto put = [&](float v) { if (k < max) out[k] = v; ++k; };
            for (int t = 0; t < kTapes; ++t) for (int j = 0; j < knobs::slots; ++j) put(steps[t][j]);
            for (int t = 0; t < kTapes; ++t) for (int j = 0; j < knobs::slots; ++j) put(liveStep[t][j]);
            for (int t = 0; t < kTapes; ++t) for (int j = 0; j < knobs::slots; ++j) for (int f = 0; f < 3; ++f) put((float)lfoSet[t][j][f]);
            for (int t = 0; t < kTapes; ++t) put((float)mode[t]);
            return std::min(k, max);
        }
        return 0;
    }

    void process(const float* inL, const float* inR, float* outL, float* outR, int n) override
    {
        std::memset(outL, 0, sizeof(float) * n);
        std::memset(outR, 0, sizeof(float) * n);
        // input history (what the rack routes in), for recording tapes from any app
        float ipk = inPeak * 0.92f;
        int writeN = n;
        bool freezeNow = false;
        if (armBars > 0 && !recFrozen)
        {
            // bar recording on the engine clock. Routed apps arrive one block late (we hear their previous block),
            // so beat B of the clock sits at history index i of this block where beat + (i - n) * bps = B.
            const Clock& ck = EngineApi::clock();
            const double bps = std::max(1e-9, ck.beatsPerSample);
            if (armStart < 0) { armStart = std::ceil(ck.beat / 4.0 - 1e-6) * 4.0; armEnd = armStart + 4.0 * armBars; }
            const double ks = (armStart - ck.beat) / bps + n, ke = (armEnd - ck.beat) / bps + n;
            const int a = (int)std::max(0.0, std::min((double)n, std::ceil(ks))), b = (int)std::max(0.0, std::min((double)n, std::ceil(ke)));
            armCount += std::max(0, b - a);
            if (ke <= n || armCount >= kRec - 1 - kMaxBlock) { writeN = b; freezeNow = true; }
            setState(105, ks <= n ? 2.0f : 1.0f);
            setState(106, (float)clampf((float)(armCount * bps / (armEnd - armStart)), 0.0f, 1.0f));
        }
        else setState(105, 0.0f);
        if (!recFrozen)
        {
            for (int i = 0; i < writeN; ++i)
            {
                recL[recW] = inL[i];
                recR[recW] = inR[i];
                if (++recW >= kRec) recW = 0;
                ipk = std::max(ipk, std::max(std::fabs(inL[i]), std::fabs(inR[i])));
            }
            recFill = std::min(kRec - 1, recFill + writeN);
            if (freezeNow)
            {
                recFrozen = true;
                recLen = std::min(armCount, recFill);
                armBars = 0;
                setState(105, 0.0f);
            }
        }
        inPeak = ipk;
        // overload guard: fewer grains per tape, and the FFT smear fades out below 3/4 quality
        const float q = EngineApi::quality();
        const int maxGrains = 16 + (int)(32.0f * clampf((q - 0.5f) * 2.0f, 0.0f, 1.0f));
        smearAllowed = q >= 0.75f;
        float work[2][64];
        for (int done = 0; done < n;)
        {
            const int m = std::min(64, n - done);
            if (nPendT > 0) firePending(done + m);
            float sL[64] = {}, sR[64] = {};
            for (int t = 0; t < kTapes; ++t)
            {
                if (!samples[t] && !tapes[t].busy()) continue;
                updateTapeLfos(t, (double)m / kSR);
                tapes[t].player.maxGrains = maxGrains;
                TapeSettings s = settingsFor(t);
                if (!smearAllowed) s.smear = 0; // the smear's own crossfade makes this a fade, not a cut
                tapes[t].process(outL + done, outR + done, sL, sR, m, s, work[0], work[1], scratchT.data(), scratchS.data());
            }
            reverb.setDecay(knobs::reverbSeconds(p(REVERB_DECAY)));
            reverb.process(sL, sR, outL + done, outR + done, m);
            done += m;
        }
        if (nPendT > 0) firePending(1 << 30); // (offsets past the block: start them now)
        const float g = dbToGain(p(VOLUME));
        for (int i = 0; i < n; ++i) { outL[i] *= g; outR[i] *= g; }
        // state for the UI
        for (int t = 0; t < kTapes; ++t)
        {
            const TapeChain& tc = tapes[t];
            setState(t, tc.player.playing ? 1.0f : (tc.player.hasSound() ? 0.5f : 0.0f));
            setState(16 + t, (float)stateChar[t]);
            setState(32 + t, samples[t] ? 1.0f : 0.0f);
            setState(48 + t, samples[t] ? tc.player.position(settingsFor(t)) : 0.0f);
            setState(64 + t, samples[t] ? (float)samples[t]->frames / kSR : 0.0f);
            setState(81 + t, tc.peak);
            if (!tc.player.hasSound() && stateChar[t] >= 0 && !tc.player.playing) stateChar[t] = -1;
        }
        setState(80, (float)lastNote);
        setState(101, recFrozen ? 1.0f : 0.0f);
        setState(102, inPeak);
        setState(103, (float)recLen);
        setState(104, (float)recFill / kSR);
        setState(97, (float)selected);
        setState(98, tapes[selected].scrubbing ? tapes[selected].scrubPos : -1.0f);
        // loop region of the selected tape (0..1)
        if (samples[selected])
        {
            const double dur = (double)samples[selected]->frames / kSR;
            const TapeSettings s = settingsFor(selected);
            double a = std::max(0.0, std::min(dur, (double)s.loopStart)), b = s.loopEnd > 0 ? std::max(0.0, std::min(dur, (double)s.loopEnd)) : dur;
            if (!(a < b)) { a = 0; b = dur; }
            setState(99, (float)(a / dur));
            setState(100, (float)(b / dur));
        }
    }

private:
    TapeChain tapes[kTapes];
    SampleBuf* samples[kTapes] = {};
    std::vector<float> peaksCopy[kTapes];
    float steps[kTapes][knobs::slots] = {}, modStep[kTapes][knobs::slots] = {}, liveStep[kTapes][knobs::slots] = {};
    int lfoSet[kTapes][knobs::slots][3] = {};
    lfo::Run lfoRun[kTapes][knobs::slots];
    int mode[kTapes] = {};
    int stateChar[kTapes] = {};
    Rng lfoRng { 0x5eed };
    FdnReverb reverb;
    RealFFT fft;
    float win[SpectralSmear::N];
    std::vector<float> scratchT, scratchS;
    int selected = 0, lastNote = -1;
    std::vector<float> recL, recR;
    int recW = 0, recFill = 0, recLen = 0;
    bool recFrozen = false, smearAllowed = true;
    float inPeak = 0;
    int noteTag[32] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
                        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    int noteTape[32] = {};
    int noteNext = 0;
    // tapes started inside the block by another module's notes (offset in samples)
    static constexpr int kPendT = 32;
    struct PendT { int tape, at; } pendT[kPendT];
    int nPendT = 0;
    // bar recording (C_REC_BARS)
    int armBars = 0, armCount = 0, notesIn = 0;
    double armStart = -1, armEnd = -1;

    void firePending(int before)
    {
        for (int i = 0; i < nPendT;)
        {
            if (pendT[i].at < before) { const int t = pendT[i].tape; trigger(t, mode[t]); pendT[i] = pendT[--nPendT]; }
            else ++i;
        }
    }

    static int tapeFor(float pitch) { const int n = (int)std::lround(pitch) - kFirstNote; return ((n % kTapes) + kTapes) % kTapes; }
    int noteSlot(int tag)
    {
        for (int i = 0; i < 32; ++i) if (noteTag[i] == tag) return i;
        for (int i = 0; i < 32; ++i) if (noteTag[i] < 0) { noteTag[i] = tag; return i; }
        const int s = noteNext; noteNext = (noteNext + 1) & 31; noteTag[s] = tag; return s;
    }
    int findNote(int tag) { for (int i = 0; i < 32; ++i) if (noteTag[i] == tag) return i; return -1; }

    void trigger(int t, int m)
    {
        if (!samples[t]) return;
        updateTapeLfos(t, 0.0);
        tapes[t].player.trigger(m, settingsFor(t));
        tapes[t].quiet = 0;
        stateChar[t] = m;
    }
    void stopTape(int t) { tapes[t].player.stop(); stateChar[t] = -1; }

    void updateTapeLfos(int t, double dt)
    {
        for (int k = 1; k <= knobs::count; ++k)
        {
            const int depth = lfoSet[t][k][2];
            const float base = steps[t][k];
            float s = base;
            if (depth != 0 && !knobs::isSwitch(k))
                s += (lfo::target(base, depth) - base) * lfoRun[t][k].tick(lfoSet[t][k][0], lfo::hz(lfoSet[t][k][1]), dt, lfoRng);
            s = clampf(s, 0, 35);
            modStep[t][k] = s;
            liveStep[t][k] = s;
        }
    }

    TapeSettings settingsFor(int t) const
    {
        const double dur = samples[t] ? (double)samples[t]->frames / kSR : 1.0;
        auto v = [&](int k) { return knobs::value(k, modStep[t][k], dur); };
        TapeSettings s;
        s.volumeDb = v(knobs::volume);
        s.grainSize = v(knobs::grainSize);
        s.rate = v(knobs::playbackRate);
        s.detune = v(knobs::detune);
        s.overlap = v(knobs::overlap);
        s.loopStart = v(knobs::loopStart);
        s.loopEnd = v(knobs::loopEnd);
        s.bits = v(knobs::bitCrusher);
        s.delayTime = v(knobs::delayTime);
        s.feedback = v(knobs::feedback);
        s.highpass = v(knobs::highpassFilter);
        s.lowpass = v(knobs::lowpassFilter);
        s.decay = v(knobs::decay);
        s.pan = v(knobs::pan);
        s.smear = v(knobs::smear);
        s.reverb = v(knobs::reverb);
        s.delayType = (int)std::lround(v(knobs::delayType));
        s.delayFilter = (int)std::lround(v(knobs::delayFilter));
        return s;
    }
};

Module* makeCassetter() { return new Cassetter(); }
}
