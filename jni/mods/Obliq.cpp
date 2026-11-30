// ObliqSound for the tablet: the synth from ~/obliqsound (its SuperCollider SynthDefs + custom UGens + the
// C++ modulation engine), rebuilt as one native module.
//
// Per voice (as ovOsc / ovPoly / ovOde / ovField / ovFilt):
//   oscillator stack — unison 1..7 (triangle / pulse / saw / sine, PolyBLEP), sub, FM pair, wavefolder,
//                      noise through TONE, the nature resonator (a comb on the scene at the note's pitch)
//   polygon          — OblqPoly: a polygon traced in X/Y (Polygogo), 2x oversampled, with its operator
//   odessa           — OblqAdd: up to 64 partials in two banks (tilt, tension, density comb, warp, peaking,
//                      bank split, factor, gates), 1/3/5 chord voices
//   keys sampler     — your sound (slot 0) played from the keys by two crossfading loop readers
//   lester           — two OblqFilters (gain/overdrive -> ZDF SVF morphing LP>BP>HP>notch>comb), 5 link modes
//   amp, drive, pan, delay + reverb sends
// Global: 8 synthesised nature scenes (or your sound as a drifting bed), LFO 1/2, mod env, a boid flock and a
// Lorenz attractor that move 56 parameters (the original's swarm map), a 20-slot pin matrix (19 sources x 36
// destinations, Synthi style), chorus, ping-pong delay, reverb.
#include "Module.h"
#include "Dsp.h"
#include <cstdio>

namespace tf
{
namespace oq
{
enum
{
    VOLUME, VCO, OCTAVE, WAVEFORM, PW, DETUNE, VIB, UNI, DRIFT, SPREAD,
    SUB, SUB2, FM, FMRATIO, FOLD, AMPVCO, NOISE, TONE, RESONATE, VELAMT,
    GLIDE, VCAINIT, PENV, LPFREQ, RES, AMODE, AGAIN, MOD, FATT, FDEC,
    FSUS, FREL, AATT, ADEC, ASUS, AREL, BCUT, BRES, BMODE, BGAIN,
    LINK, LMIX, PLEVEL, PTUNE, PORDER, PTEETH, PROLL, PRATIO, PAMT, PFM,
    PWIDTH, PFOLD, PPHASE, PSLEW, PSPIN, PCYCLE, PREGULAR, PSNAP, OLEVEL, OPART,
    OBANK, OFACTOR, OTENSION, OTILT, OFUND, OWIDTH, OCHORD, OTUNE, ODENS, OFINE,
    OWARP, OSPREAD, OPEAK, OVOICES, OFUNDWAVE, OGATES, SCENE, AMPSAMP, FVOICE, FPITCH,
    FPOS, FSIZE, FKEY, FSCATTER, FSPEED, FREV, L1RATE, L1SHAPE, L2RATE, L2SHAPE,
    L1SYNC, L2SYNC, MEATT, MEDEC, FOATT, FOREL, FOGAIN, BDEPTH, LDEPTH, BSPEED,
    BCOH, BSEP, BALI, LRATE, LSIGMA, LRHO, LBETA, SCSOURCE, SCPOLY, SCODE,
    SCFILT, SCFX, SCMOT, SCBOIDV, CHORUS, DLYMIX, DLYTIME, DLYFB, REVERB, SPACE,
    DRIVE, VSTEREO, VOICES, PADX, PADY,
    NBASE,
    PIN0 = 126, NPINS = 20, NPARAMS = PIN0 + NPINS * 3
};
constexpr int MAXV = 16, CB = 64, NSRC = 20, NDST = 37, OMAXP = 64;
constexpr float kMakeup = 2.0f;   // output make-up gain (a default note peaks ~0.35, like the other instruments)

static ParamSpec gSpecs[NPARAMS];
static char gPinNames[NPINS * 3][8], gPinLabels[NPINS * 3][16];

// default pins (src, dst, amount): the original's DEFAULT_PINS
static const float kDefPins[8][3] = { { 1, 2, 0.18f }, { 10, 12, 0.35f }, { 5, 2, 0.25f }, { 2, 4, 0.15f }, { 9, 1, 0.006f }, { 11, 2, 0.1f }, { 14, 2, 0.2f }, { 16, 11, 0.3f } };

static void buildSpecs()
{
    static bool built = false;
    if (built) return;
    built = true;
    auto S = [](int i, const char* n, const char* l, float mn, float mx, float d, int c, const char* u) { gSpecs[i] = { n, mn, mx, d, c, u, l }; };
    S(VOLUME, "volume", "output", 0, 12, 6.6f, LIN, ""); // was 3: the init patch (1 unison, no bed) needs the extra level; presets keep theirs
    S(VCO, "VCO", "pitch", -24, 24, 0, LIN, "st");
    S(OCTAVE, "octave", "octave", -2, 2, 0, INT, "");
    S(WAVEFORM, "waveform", "wave", 1, 4, 3, INT, "");
    S(PW, "pw", "pulse width", 0.01f, 0.99f, 0.5f, LIN, "");
    S(DETUNE, "detune", "detune", 0, 1, 0.18f, LIN, "");
    S(VIB, "vib", "vibrato", 0, 1, 0, LIN, "");
    S(UNI, "uni", "unison", 1, 7, 1, INT, ""); // was 3: one copy by default (presets set their own)
    S(DRIFT, "drift", "drift", 0, 1, 0.3f, LIN, "");
    S(SPREAD, "spread", "spread", 0, 1, 0.6f, LIN, "");
    S(SUB, "sub", "sub", 0, 1, 0, LIN, "");
    S(SUB2, "sub2", "sub −2", 0, 1, 0, BOOL, "");
    S(FM, "fm", "fm", 0, 1, 0, LIN, "");
    S(FMRATIO, "fmRatio", "fm ratio", 0.5f, 8, 2, LIN, "");
    S(FOLD, "fold", "fold", 0, 1, 0, LIN, "");
    S(AMPVCO, "ampVCO", "vco", 0, 6, 2, LIN, "");
    S(NOISE, "noise", "noise", 0, 0.5f, 0.2f, LIN, "");
    S(TONE, "tone", "noise tone", 40, 6000, 800, EXP, "Hz");
    S(RESONATE, "resonate", "resonate", 0, 1, 0, LIN, "");
    S(VELAMT, "velAmt", "velocity", 0, 1, 0.5f, LIN, "");
    S(GLIDE, "glide", "glide", 0, 1, 0, LIN, "");
    S(VCAINIT, "VCAinit", "vca init", 0, 1, 0, LIN, "");
    S(PENV, "pEnv", "pitch env", -1, 1, 0, LIN, "");
    S(LPFREQ, "LPFreq", "cutoff a", 35, 18000, 6548, EXP, "Hz");
    S(RES, "Res", "res a", 0, 0.99f, 0.12f, LIN, "");
    S(AMODE, "aMode", "mode a", 0, 4, 0, LIN, "");
    S(AGAIN, "aGain", "drive a", 0, 1, 0.5f, LIN, "");
    S(MOD, "mod", "env amount", 0, 1, 1, LIN, "");
    S(FATT, "FAtt", "f attack", 0.01f, 1, 0.11f, LIN, "s");
    S(FDEC, "FDec", "f decay", 0.01f, 1, 0.34f, LIN, "s");
    S(FSUS, "FSus", "f sustain", 0.01f, 1, 0.2f, LIN, "");
    S(FREL, "FRel", "f release", 0.01f, 2, 0.2f, LIN, "s");
    S(AATT, "AAtt", "attack", 0, 1, 0.02f, LIN, "s");
    S(ADEC, "ADec", "decay", 0, 1, 0.5f, LIN, "s");
    S(ASUS, "ASus", "sustain", 0, 1, 0.568f, LIN, "");
    S(AREL, "ARel", "release", 0.01f, 2, 0.516f, LIN, "s");
    S(BCUT, "bCut", "cutoff b", 20, 18000, 18000, EXP, "Hz");
    S(BRES, "bRes", "res b", 0, 1, 0.12f, LIN, "");
    S(BMODE, "bMode", "mode b", 0, 4, 0, LIN, "");
    S(BGAIN, "bGain", "drive b", 0, 1, 0.5f, LIN, "");
    S(LINK, "link", "link", 1, 5, 4, INT, "");
    S(LMIX, "lMix", "a · mix · b", 0, 1, 1, LIN, "");
    S(PLEVEL, "pLevel", "polygon", 0, 1, 0.3f, LIN, "");
    S(PTUNE, "pTune", "tune", -24, 24, 0, LIN, "st");
    S(PORDER, "pOrder", "order", 2.1f, 16, 4, EXP, "");
    S(PTEETH, "pTeeth", "teeth", 0, 1, 0, LIN, "");
    S(PROLL, "pRoll", "roll", 0, 1, 0, LIN, "");
    S(PRATIO, "pRatio", "1:n", 0.25f, 16, 1, EXP, "");
    S(PAMT, "pAmt", "op amount", 0, 1, 0, LIN, "");
    S(PFM, "pFM", "fm in", 0, 1, 0, LIN, "");
    S(PWIDTH, "pWidth", "width", 0, 1, 0.7f, LIN, "");
    S(PFOLD, "pFold", "fold", 0, 1, 0, LIN, "");
    S(PPHASE, "pPhase", "skew", -1, 1, 0, LIN, "");
    S(PSLEW, "pSlew", "slew", 0, 1, 0.02f, LIN, "");
    S(PSPIN, "pSpin", "spin", -10, 10, 0, LIN, "");
    S(PCYCLE, "pCycle", "cycle", 0, 1, 0, BOOL, "");
    S(PREGULAR, "pRegular", "regular", 0, 1, 0, BOOL, "");
    S(PSNAP, "pSnap", "op ratio snap", 0, 1, 1, BOOL, "");
    S(OLEVEL, "oLevel", "odessa", 0, 1, 0, LIN, "");
    S(OPART, "oPart", "partials", 1, 64, 32, INT, "");
    S(OBANK, "oBank", "bank", -8, 8, 0, INT, "");
    S(OFACTOR, "oFactor", "factor", -7, 7, 0, INT, "");
    S(OTENSION, "oTension", "tension", -1, 1, 0, LIN, "");
    S(OTILT, "oTilt", "tilt", 0, 1, 0.5f, LIN, "");
    S(OFUND, "oFund", "fundamental", 0, 1, 0, LIN, "");
    S(OWIDTH, "oWidth", "odd / even", 0, 1, 0.8f, LIN, "");
    S(OCHORD, "oChord", "hel chord", 1, 12, 1, INT, "");
    S(OTUNE, "oTune", "tune", -24, 24, 0, INT, "st");
    S(ODENS, "oDens", "density", 0, 1, 0, LIN, "");
    S(OFINE, "oFine", "fine", -100, 100, 0, LIN, "ct");
    S(OWARP, "oWarp", "warp", 0, 1, 0, LIN, "");
    S(OSPREAD, "oSpread", "spread", 0, 1, 0.2f, LIN, "");
    S(OPEAK, "oPeak", "peaking", 0, 1, 0.5f, LIN, "");
    S(OVOICES, "oVoices", "chord voices", 1, 3, 1, INT, "");
    S(OFUNDWAVE, "oFundWave", "fundamental wave", 1, 2, 1, INT, "");
    S(OGATES, "oGates", "gates", 0, 255, 255, INT, "");
    S(SCENE, "scene", "sampler", 1, 9, 1, INT, "");
    S(AMPSAMP, "AmpSamp", "sampler level", 0, 0.2f, 0.0f, LIN, "");
    S(FVOICE, "fVoice", "keys sampler", 0, 1, 0, LIN, "");
    S(FPITCH, "fPitch", "keys pitch", -24, 24, 0, LIN, "st");
    S(FPOS, "fPos", "position", 0, 1, 0.3f, LIN, "");
    S(FSIZE, "fSize", "size", 0.002f, 1, 0.25f, EXP, "");
    S(FKEY, "fKey", "keytrack", 0, 1, 1, BOOL, "");
    S(FSCATTER, "fScatter", "scatter", 0, 1, 0.1f, LIN, "");
    S(FSPEED, "fSpeed", "bed speed", 0.25f, 2, 1, EXP, "x");
    S(FREV, "fRev", "bed reverse", 0, 1, 0, BOOL, "");
    S(L1RATE, "l1Rate", "lfo 1 rate", 0.02f, 20, 0.23f, EXP, "Hz");
    S(L1SHAPE, "l1Shape", "lfo 1 shape", 1, 6, 2, INT, "");
    S(L2RATE, "l2Rate", "lfo 2 rate", 0.02f, 20, 5.2f, EXP, "Hz");
    S(L2SHAPE, "l2Shape", "lfo 2 shape", 1, 6, 1, INT, "");
    S(L1SYNC, "l1Sync", "lfo 1 sync", 0, 1, 0, BOOL, "");
    S(L2SYNC, "l2Sync", "lfo 2 sync", 0, 1, 0, BOOL, "");
    S(MEATT, "meAtt", "mod env attack", 0.001f, 3, 0.005f, EXP, "s");
    S(MEDEC, "meDec", "mod env decay", 0.01f, 4, 0.45f, EXP, "s");
    S(FOATT, "fAtt", "follow attack", 0.001f, 1, 0.01f, EXP, "s");
    S(FOREL, "fRel", "follow release", 0.005f, 3, 0.25f, EXP, "s");
    S(FOGAIN, "fGain", "follow gain", 0, 4, 1, LIN, "x");
    S(BDEPTH, "bDepth", "boids", 0, 1, 0.06f, LIN, "");
    S(LDEPTH, "lDepth", "lorenz", 0, 1, 0.06f, LIN, "");
    S(BSPEED, "bSpeed", "speed", 0, 1, 0.35f, LIN, "");
    S(BCOH, "bCoh", "cohesion", 0, 1, 0.5f, LIN, "");
    S(BSEP, "bSep", "separation", 0, 1, 0.5f, LIN, "");
    S(BALI, "bAli", "alignment", 0, 1, 0.5f, LIN, "");
    S(LRATE, "lRate", "rate", 0, 1, 0.3f, LIN, "");
    S(LSIGMA, "lSigma", "sigma", 2, 20, 10, LIN, "");
    S(LRHO, "lRho", "rho", 10, 50, 28, LIN, "");
    S(LBETA, "lBeta", "beta", 0.5f, 5, 2.667f, LIN, "");
    S(SCSOURCE, "scSource", "source", 0, 1, 1, BOOL, "");
    S(SCPOLY, "scPoly", "polygon", 0, 1, 1, BOOL, "");
    S(SCODE, "scOde", "odessa", 0, 1, 1, BOOL, "");
    S(SCFILT, "scFilt", "filter", 0, 1, 1, BOOL, "");
    S(SCFX, "scFx", "fx", 0, 1, 1, BOOL, "");
    S(SCMOT, "scMot", "motion", 0, 1, 1, BOOL, "");
    S(SCBOIDV, "scBoidV", "v.boids", 0, 1, 1, BOOL, "");
    S(CHORUS, "chorus", "chorus", 0, 1, 0.25f, LIN, "");
    S(DLYMIX, "dlyMix", "delay", 0, 1, 0.14f, LIN, "");
    S(DLYTIME, "dlyTime", "delay time", 1, 9, 6, INT, "");
    S(DLYFB, "dlyFb", "feedback", 0, 0.95f, 0.35f, LIN, "");
    S(REVERB, "reverb", "reverb", 0, 0.5f, 0.126f, LIN, "");
    S(SPACE, "space", "space", 0, 1, 0.5f, LIN, "");
    S(DRIVE, "drive", "drive", 0, 1, 0.12f, LIN, "");
    S(VSTEREO, "vStereo", "voice stereo", 0, 1, 0.3f, LIN, "");
    S(VOICES, "voices", "voices", 1, 16, 8, INT, "");
    S(PADX, "padx", "pad x", 0, 1, 0.5f, LIN, "");
    S(PADY, "pady", "pad y", 0, 1, 0.5f, LIN, "");
    for (int i = NBASE; i < PIN0; ++i) S(i, "spare", "spare", 0, 1, 0, LIN, "");
    static char spare[PIN0][10];
    for (int i = NBASE; i < PIN0; ++i) { std::snprintf(spare[i], 10, "x%d", i); gSpecs[i].name = spare[i]; gSpecs[i].label = spare[i]; }
    for (int k = 0; k < NPINS; ++k)
    {
        std::snprintf(gPinNames[k * 3], 8, "k%ds", k + 1);
        std::snprintf(gPinNames[k * 3 + 1], 8, "k%dd", k + 1);
        std::snprintf(gPinNames[k * 3 + 2], 8, "k%da", k + 1);
        std::snprintf(gPinLabels[k * 3], 16, "pin %d source", k + 1);
        std::snprintf(gPinLabels[k * 3 + 1], 16, "pin %d dest", k + 1);
        std::snprintf(gPinLabels[k * 3 + 2], 16, "pin %d amount", k + 1);
        const bool d = k < 8;
        gSpecs[PIN0 + k * 3] = { gPinNames[k * 3], 0, NSRC - 1, d ? kDefPins[k][0] : 0.0f, INT, "", gPinLabels[k * 3] };
        gSpecs[PIN0 + k * 3 + 1] = { gPinNames[k * 3 + 1], 0, NDST - 1, d ? kDefPins[k][1] : 0.0f, INT, "", gPinLabels[k * 3 + 1] };
        gSpecs[PIN0 + k * 3 + 2] = { gPinNames[k * 3 + 2], -1, 1, d ? kDefPins[k][2] : 0.0f, LIN, "", gPinLabels[k * 3 + 2] };
    }
}

// the original's swarm map (layout.json): param, section, axisY, boid, sign, lorenz axis, mul, amount, lo, hi
struct Sw { int idx, sec; bool axisY; int boid; float sign; int lor; bool mul; float amt, lo, hi; };
static const Sw kSwarm[] = {
    { PW, 0, false, 0, 1, 0, false, 0.49f, 0.01f, 0.99f }, { DETUNE, 5, false, 1, -1, 1, false, 0.5f, 0, 1 },
    { LPFREQ, 3, false, 2, 1, 2, false, 8982.5f, 35, 18000 }, { RES, 3, false, 3, -1, 0, false, 0.495f, 0, 0.99f },
    { AMODE, 3, false, 4, 1, 1, false, 2, 0, 4 }, { AGAIN, 3, false, 5, -1, 2, false, 0.5f, 0, 1 },
    { MOD, 3, false, 6, 1, 0, false, 0.5f, 0, 1 }, { FATT, 3, false, 7, -1, 1, false, 0.495f, 0.01f, 1 },
    { FDEC, 3, true, 0, 1, 2, false, 0.5f, 0, 1 }, { FSUS, 3, true, 1, -1, 0, false, 0.495f, 0.01f, 1 },
    { FREL, 3, true, 2, 1, 1, false, 0.995f, 0.01f, 2 }, { FPOS, 0, true, 3, -1, 2, false, 0.5f, 0, 1 },
    { FSIZE, 0, true, 4, 1, 0, true, 3, 0.002f, 1 }, { BCUT, 3, true, 5, -1, 1, true, 3, 20, 18000 },
    { BRES, 3, true, 6, 1, 2, false, 0.5f, 0, 1 }, { BMODE, 3, true, 7, -1, 0, false, 2, 0, 4 },
    { BGAIN, 3, false, 0, 1, 1, false, 0.5f, 0, 1 }, { AATT, 3, false, 1, -1, 2, false, 0.5f, 0, 1 },
    { ADEC, 3, false, 2, 1, 0, false, 0.5f, 0, 1 }, { ASUS, 3, false, 3, -1, 1, false, 0.5f, 0, 1 },
    { AREL, 3, false, 4, 1, 2, true, 3, 0.01f, 2 }, { CHORUS, 4, false, 5, -1, 0, false, 0.5f, 0, 1 },
    { TONE, 4, false, 6, 1, 1, true, 3, 40, 6000 }, { SPACE, 4, false, 7, -1, 2, false, 0.5f, 0, 1 },
    { FSCATTER, 0, true, 0, 1, 0, false, 0.5f, 0, 1 }, { PORDER, 1, true, 1, -1, 1, true, 3, 2.1f, 16 },
    { PTEETH, 1, true, 2, 1, 2, false, 0.5f, 0, 1 }, { PROLL, 1, true, 3, -1, 0, false, 0.5f, 0, 1 },
    { PAMT, 1, true, 4, 1, 1, false, 0.5f, 0, 1 }, { PFM, 1, true, 5, -1, 2, false, 0.5f, 0, 1 },
    { PWIDTH, 1, true, 6, 1, 0, false, 0.5f, 0, 1 }, { PFOLD, 1, true, 7, -1, 1, false, 0.5f, 0, 1 },
    { PPHASE, 1, false, 0, 1, 2, false, 1, -1, 1 }, { PSLEW, 1, false, 1, -1, 0, false, 0.5f, 0, 1 },
    { PSPIN, 1, false, 2, 1, 1, false, 10, -10, 10 }, { OPART, 2, false, 3, -1, 2, true, 3, 1, 64 },
    { OTENSION, 2, false, 4, 1, 0, false, 1, -1, 1 }, { OTILT, 2, false, 5, -1, 1, false, 0.5f, 0, 1 },
    { OFUND, 2, false, 6, 1, 2, false, 0.5f, 0, 1 }, { OWIDTH, 2, false, 7, -1, 0, false, 0.5f, 0, 1 },
    { ODENS, 2, true, 0, 1, 1, false, 0.5f, 0, 1 }, { OWARP, 2, true, 1, -1, 2, false, 0.5f, 0, 1 },
    { OSPREAD, 2, true, 2, 1, 0, false, 0.5f, 0, 1 }, { OPEAK, 2, true, 3, -1, 1, false, 0.5f, 0, 1 },
    { LMIX, 3, true, 4, 1, 2, false, 0.5f, 0, 1 }, { DRIFT, 5, true, 5, -1, 0, false, 0.5f, 0, 1 },
    { MEATT, 5, true, 6, 1, 1, true, 3, 0.001f, 3 }, { SPREAD, 5, true, 7, -1, 2, false, 0.5f, 0, 1 },
    { MEDEC, 5, false, 0, 1, 0, true, 3, 0.01f, 4 }, { FM, 5, false, 1, -1, 1, false, 0.5f, 0, 1 },
    { FOATT, 5, false, 2, 1, 2, true, 3, 0.001f, 1 }, { FOREL, 5, false, 3, -1, 0, true, 3, 0.005f, 3 },
    { FOLD, 5, false, 4, 1, 1, false, 0.5f, 0, 1 }, { VSTEREO, 5, false, 5, -1, 2, false, 0.5f, 0, 1 },
    { RESONATE, 5, false, 6, 1, 0, false, 0.5f, 0, 1 }, { DLYFB, 5, false, 7, -1, 1, false, 0.475f, 0, 0.95f },
};

const float kChords[12][5] = { { 0, 0, 0, 0, 0 }, { 0, -12, 12, -24, 24 }, { 0, -5, 7, -12, 19 }, { 0, 5, 7, 12, 17 }, { 0, 4, 7, 12, 16 }, { 0, 3, 7, 12, 15 },
                               { 0, 4, 7, 11, 14 }, { 0, 3, 7, 10, 14 }, { 0, 7, 14, 16, 19 }, { 0, 5, 10, 15, 20 }, { 0, 1, 2, -1, -2 }, { 0, 2, 4, 6, 8 } };
const float kDlyBeats[9] = { 0.125f, 0.1666667f, 0.25f, 0.3333333f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
const float kSyncDivs[11] = { 16, 8, 4, 2, 1, 0.6666667f, 0.5f, 0.3333333f, 0.25f, 0.1666667f, 0.125f };
inline float semi(float s) { return std::exp2(s / 12.0f); }

// accurate-enough sine / cosine for the polygon (any argument, radians)
inline float fsin(float x)
{
    x = x * 0.15915494f;
    x -= std::floor(x + 0.5f);          // -0.5 .. 0.5 turns
    x *= 6.2831853f;                     // -pi .. pi
    const float h = 1.5707963f;
    if (x > h) x = 3.1415926f - x;
    else if (x < -h) x = -3.1415926f - x;
    const float x2 = x * x;
    return x * (1.0f + x2 * (-0.16666667f + x2 * (0.0083333310f + x2 * (-0.00019840874f + x2 * 2.7525562e-6f))));
}
inline float fcos(float x) { return fsin(x + 1.5707963f); }

inline float polyblep(float t, float dt)
{
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}
inline float fold2(float x) // SuperCollider fold2(1)
{
    if (x >= -1.0f && x <= 1.0f) return x;
    float t = std::fmod(x + 1.0f, 4.0f);
    if (t < 0) t += 4.0f;
    return t < 2.0f ? t - 1.0f : 3.0f - t;
}

// ---------------------------------------------------------------- OblqFilter (per instance)
struct OFilt
{
    float ic1 = 0, ic2 = 0;
    std::vector<float> dl;
    int mask = 0, pos = 0;
    void init() { dl.assign(2048, 0.0f); mask = 2047; pos = 0; }  // 44100 / 25 Hz = 1764 samples max
    void clear() { ic1 = ic2 = 0; std::fill(dl.begin(), dl.end(), 0.0f); }
    // g, k: precomputed SVF coefficients; mode 0..4; res 0..1; gain 0..1; delay = sr / fc
    // the same filter with its coefficients worked out once per block (a1..a3 ramped by the caller, k and the
    // output normaliser per block): no divisions per sample
    inline float tickc(float x, float a1, float a2, float a3, float k, float norm, float res, float mode, float gain, float delay)
    {
        if (gain <= 0.5f) x *= gain * 2.0f;
        else
        {
            const float d = (gain - 0.5f) * 2.0f;
            const float soft = tanhFast(x * (1.0f + d * 5.0f));
            const float hard = clampf(x * (1.0f + d * 10.0f), -0.8f, 0.8f) * 1.25f;
            const float h = d * d * d;
            x = soft * (1.0f - h) + hard * h;
        }
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        const float lp = v2, bp = v1 * k, hp = x - k * v1 - v2, notch = lp + hp;
        float y;
        if (mode < 1.0f) y = lp + (bp - lp) * mode;
        else if (mode < 2.0f) y = bp + (hp - bp) * (mode - 1.0f);
        else if (mode < 3.0f) y = hp + (notch - hp) * (mode - 2.0f);
        else
        {
            const float fb = (res < 0.5f ? res * 2.0f : -(res - 0.5f) * 2.0f) * 0.96f;
            float rp = (float)pos - delay;
            while (rp < 0) rp += (float)(mask + 1);
            const int i0 = (int)rp;
            const float fr = rp - (float)i0;
            const float d0 = dl[i0 & mask], d1 = dl[(i0 + 1) & mask];
            const float del = d0 + (d1 - d0) * fr;
            dl[pos & mask] = x + fb * del;
            const float comb = del * (1.0f - std::fabs(fb) * 0.6f);
            y = notch + (comb - notch) * (mode - 3.0f);
        }
        if (mode < 3.0f) dl[pos & mask] = x;
        pos = (pos + 1) & mask;
        return y * norm;
    }
    inline float tick(float x, float g, float res, float mode, float gain, float delay)
    {
        if (gain <= 0.5f) x *= gain * 2.0f;
        else
        {
            const float d = (gain - 0.5f) * 2.0f;
            const float soft = tanhFast(x * (1.0f + d * 5.0f));
            const float hard = clampf(x * (1.0f + d * 10.0f), -0.8f, 0.8f) * 1.25f;
            const float h = d * d * d;
            x = soft * (1.0f - h) + hard * h;
        }
        const float q = 0.6f + res * res * 11.0f, k = 1.0f / q;
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        const float lp = v2, bp = v1 * k, hp = x - k * v1 - v2, notch = lp + hp;
        float y;
        if (mode < 1.0f) y = lp + (bp - lp) * mode;
        else if (mode < 2.0f) y = bp + (hp - bp) * (mode - 1.0f);
        else if (mode < 3.0f) y = hp + (notch - hp) * (mode - 2.0f);
        else
        {
            const float fb = (res < 0.5f ? res * 2.0f : -(res - 0.5f) * 2.0f) * 0.96f;
            float rp = (float)pos - delay;
            while (rp < 0) rp += (float)(mask + 1);
            const int i0 = (int)rp;
            const float fr = rp - (float)i0;
            const float d0 = dl[i0 & mask], d1 = dl[(i0 + 1) & mask];
            const float del = d0 + (d1 - d0) * fr;
            dl[pos & mask] = x + fb * del;
            const float comb = del * (1.0f - std::fabs(fb) * 0.6f);
            y = notch + (comb - notch) * (mode - 3.0f);
        }
        if (mode < 3.0f) dl[pos & mask] = x;
        pos = (pos + 1) & mask;
        return y / (1.0f + res * 1.2f + res * res * 2.5f);
    }
};

// ---------------------------------------------------------------- small UGens for the nature scenes
struct LFN1 // LFNoise1: line segments to a new random value freq times per second
{
    float a = 0, b = 0, ph = 1;
    Rng* r = nullptr;
    inline float tick(float freq, float dt)
    {
        ph += freq * dt;
        if (ph >= 1) { ph -= std::floor(ph); a = b; b = r->bi(); }
        return a + (b - a) * ph;
    }
};
struct LFN0 { float v = 0, ph = 1; Rng* r = nullptr; inline float tick(float freq, float dt) { ph += freq * dt; if (ph >= 1) { ph -= std::floor(ph); v = r->bi(); } return v; } };
struct Pink
{
    float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    inline float tick(float w)
    {
        b0 = 0.99886f * b0 + w * 0.0555179f; b1 = 0.99332f * b1 + w * 0.0750759f; b2 = 0.96900f * b2 + w * 0.1538520f;
        b3 = 0.86650f * b3 + w * 0.3104856f; b4 = 0.55000f * b4 + w * 0.5329522f; b5 = -0.7616f * b5 - w * 0.0168980f;
        const float o = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f;
        b6 = w * 0.115926f;
        return o * 0.11f;
    }
};
struct BPF { Svf s; float lf = -1, lq = -1; inline float tick(float x, float f, float rq) { const float q = 1.0f / std::max(0.01f, rq); if (std::fabs(f - lf) > lf * 0.003f || q != lq) { s.set(f, q); lf = f; lq = q; } float b, h; s.tick(x, b, h); return b * s.k; } };
struct LPF1 { Svf s; float lf = -1; inline float tick(float x, float f) { if (std::fabs(f - lf) > lf * 0.003f) { s.set(f, 0.7071f); lf = f; } return s.lp(x); } };
struct HPF1 { Svf s; float lf = -1; inline float tick(float x, float f) { if (std::fabs(f - lf) > lf * 0.003f) { s.set(f, 0.7071f); lf = f; } return s.hp(x); } };
// a triggered envelope through breakpoints (levels, times, curve)
struct BEnv
{
    float lv[6] = {}, tm[5] = {};
    int n = 0, seg = -1;
    float t = 0, curve = 0, v = 0;
    void set(std::initializer_list<float> l, std::initializer_list<float> ts, float c)
    {
        n = 0; for (float x : l) lv[n++] = x;
        int k = 0; for (float x : ts) tm[k++] = x;
        curve = c;
    }
    void trig() { seg = 0; t = 0; }
    inline float tick(float dt)
    {
        if (seg < 0 || seg >= n - 1) { v = seg < 0 ? lv[0] : lv[n - 1]; return v; }
        t += dt;
        while (seg < n - 1 && t >= tm[seg]) { t -= tm[seg]; ++seg; }
        if (seg >= n - 1) { v = lv[n - 1]; return v; }
        float u = t / std::max(1e-5f, tm[seg]);
        if (std::fabs(curve) > 0.01f) u = (1.0f - std::exp(curve * u)) / (1.0f - std::exp(curve));
        v = lv[seg] + (lv[seg + 1] - lv[seg]) * u;
        return v;
    }
};

struct Nature
{
    Rng r { 0xC0FFEE };
    Pink pk[2];
    LFN1 n1[12];
    LFN0 n0[6];
    BPF bp[16];
    LPF1 lp[6];
    HPF1 hp[6];
    BEnv env[8];
    float pan[6] = {}, fr[6] = {}, ph[12] = {}, brown[2] = {}, sh[8] = {}, tmp[8] = {};
    int syl[4] = {};
    float tr[4] = {}; // per-trigger random values
    int scene = 0;
    void init() { for (auto& x : n1) x.r = &r; for (auto& x : n0) x.r = &r; }
    float dust(float density) { return r.uni() < density / kSR ? r.uni() : 0.0f; }
    float dust2(float density) { return r.uni() < density / kSR ? r.bi() : 0.0f; }
    float lin(float x, float lo, float hi) { return lo + (hi - lo) * (x * 0.5f + 0.5f); }
    float bro(int c) { brown[c] = clampf(brown[c] + r.bi() * 0.125f, -1, 1); brown[c] *= 0.9995f; return brown[c]; }
    void process(float& L, float& R)
    {
        const float dt = 1.0f / kSR;
        L = R = 0;
        switch (scene)
        {
            case 1: // wind
            {
                const float nl = pk[0].tick(r.bi()), nr = pk[1].tick(r.bi());
                const float c = lin(n1[0].tick(0.08f, dt), 220, 900);
                const float gl = lin(n1[1].tick(0.12f, dt), 0.15f, 1), gr = lin(n1[2].tick(0.1f, dt), 0.15f, 1);
                float wh = lin(n1[3].tick(0.05f, dt), 0, 1);
                wh *= wh;
                const float bl = bp[0].tick(nl, c, 0.7f), br = bp[1].tick(nr, c * 1.12f, 0.7f);
                const float rq = 35.0f / (c * 2.7f);
                const float wl = bp[2].tick(nl, c * 2.6f, rq) * wh * 6, wr = bp[3].tick(nr, c * 2.9f, rq) * wh * 6;
                L = (bl * 1.6f + wl) * gl * 0.5f;
                R = (br * 1.6f + wr) * gr * 0.5f;
                break;
            }
            case 2: // birds
            {
                const float rates[3] = { 0.9f, 0.6f, 0.4f }, lo[3] = { 2200, 1600, 3500 }, hi[3] = { 4800, 3200, 6000 };
                for (int k = 0; k < 3; ++k)
                {
                    if (r.uni() < rates[k] / kSR)
                    {
                        fr[k] = lo[k] + (hi[k] - lo[k]) * r.uni();
                        syl[k] = 2 + (int)(r.uni() * 5.99f);
                        pan[k] = r.bi() * 0.9f;
                        tr[k] = 18 + 22 * r.uni();
                        env[k].set({ 0, 1, 0 }, { 0.005f, 0.5f }, -4);
                        env[k].trig();
                        env[k + 3].set({ 1, 1.25f, 0.9f }, { 0.08f, 0.3f }, 0);
                        env[k + 3].trig();
                    }
                    const float e = env[k].tick(dt);
                    if (e <= 1e-4f) continue;
                    ph[k + 3] += syl[k] * 4 * dt;
                    ph[k + 3] -= std::floor(ph[k + 3]);
                    float gate = ph[k + 3] < 0.5f ? 1.0f : 0.0f;
                    tmp[k] += (gate - tmp[k]) * 0.05f;
                    const float sw = env[k + 3].tick(dt);
                    ph[k + 6] += tr[k] * dt;
                    ph[k] += fr[k] * sw * (1 + sin01(ph[k + 6]) * 0.04f) * dt;
                    ph[k] -= std::floor(ph[k]);
                    const float s = sin01(ph[k]) * e * tmp[k] * 0.12f;
                    L += s * std::sqrt(0.5f * (1 - pan[k])) * 1.41f;
                    R += s * std::sqrt(0.5f * (1 + pan[k])) * 1.41f;
                }
                L += bp[0].tick(pk[0].tick(r.bi()), 3000, 1.5f) * 0.02f;
                R += bp[1].tick(pk[1].tick(r.bi()), 3000, 1.5f) * 0.02f;
                break;
            }
            case 3: // beach
            {
                ph[0] += 0.11f * dt; ph[1] += 0.093f * dt;
                for (int c = 0; c < 2; ++c)
                {
                    ph[c] -= std::floor(ph[c]);
                    float s = 0.5f + 0.5f * sin01(ph[c] + c * 0.2f);
                    s = std::pow(s, 2.2f);
                    sh[c] += (s - sh[c]) * 0.0002f;
                    const float sw = sh[c];
                    const float n = pk[c].tick(r.bi()) + r.bi() * 0.3f;
                    const float surf = lp[c].tick(n, 500.0f * std::pow(14.0f, sw)) * (0.08f + sw * 0.9f);
                    const float hiss = hp[c].tick(r.bi(), 5000) * sw * sw * 0.15f;
                    (c ? R : L) = (surf + hiss) * 0.5f;
                }
                break;
            }
            case 4: // geyser
            {
                if (r.uni() < 0.12f / kSR) { env[0].set({ 0, 1, 0.6f, 0 }, { 0.4f, 2.5f, 3 }, 0); env[0].trig(); }
                const float e = env[0].tick(dt);
                const float dens = lin(n1[0].tick(0.3f, dt), 20, 90), bf = lin(n1[1].tick(2, dt), 250, 700);
                for (int c = 0; c < 2; ++c)
                {
                    const float bub = bp[c].tick(dust2(dens), bf, 0.15f) * 3;
                    const float jet = hp[c].tick(r.bi(), 1800 - e * 900) * e * 0.5f;
                    const float rum = lp[c].tick(bro(c), 120) * (0.25f + e * 0.6f);
                    (c ? R : L) = (bub * 0.5f + jet + rum) * 0.6f;
                }
                break;
            }
            case 5: // forest
            {
                const float lf = lin(n1[0].tick(0.1f, dt), 1500, 4000);
                const float gl = lin(n1[1].tick(0.2f, dt), 0.03f, 0.2f), gr = lin(n1[2].tick(0.17f, dt), 0.03f, 0.2f);
                L = bp[0].tick(pk[0].tick(r.bi()), lf, 1.2f) * gl;
                R = bp[1].tick(pk[1].tick(r.bi()), lf, 1.2f) * gr;
                if (r.uni() < 0.35f / kSR)
                {
                    fr[0] = 1800 + 1800 * r.uni(); pan[0] = r.bi();
                    env[0].set({ 0, 1, 0 }, { 0.01f, 0.25f }, -4); env[0].trig();
                    env[1].set({ 1, 1.3f, 1 }, { 0.05f, 0.15f }, 0); env[1].trig();
                }
                const float e = env[0].tick(dt), sw = env[1].tick(dt);
                if (e > 1e-4f)
                {
                    ph[0] += fr[0] * sw * dt; ph[0] -= std::floor(ph[0]);
                    const float s = sin01(ph[0]) * e * 0.1f;
                    L += s * std::sqrt(0.5f * (1 - pan[0])) * 1.41f; R += s * std::sqrt(0.5f * (1 + pan[0])) * 1.41f;
                }
                // woodpecker: bursts of knocks
                if (r.uni() < 0.25f / kSR) { tmp[0] = 0.12f * 4.0f; tmp[1] = 11 + 5 * r.uni(); }
                if (tmp[0] > 0)
                {
                    tmp[0] -= dt;
                    ph[1] += tmp[1] * dt;
                    float imp = 0;
                    if (ph[1] >= 1) { ph[1] -= 1; imp = 1; }
                    sh[0] = sh[0] * 0.995f + imp;
                    const float k = bp[2].tick(sh[0] * 0.2f, 1300, 0.2f) * 1.5f;
                    L += k * 0.84f; R += k * 0.55f;
                }
                break;
            }
            case 6: // water
            {
                const float dens = lin(n1[0].tick(0.5f, dt), 300, 900);
                for (int c = 0; c < 2; ++c)
                {
                    const float f = 500.0f * std::pow(9.0f, 0.5f + 0.5f * n1[1 + c].tick(8, dt));
                    const float d = bp[c].tick(dust2(dens), f, 0.08f) * 6;
                    const float bed = bp[2 + c].tick(pk[c].tick(r.bi()), c ? 1100.0f : 900.0f, 1.4f) * 0.12f;
                    (c ? R : L) = (d + bed) * 0.5f;
                }
                break;
            }
            case 7: // thunder and rain
            {
                if (r.uni() < 0.07f / kSR) { env[0].set({ 0, 1, 0.3f, 0.5f, 0 }, { 0.02f, 0.6f, 1.2f, 5 }, -3); env[0].trig(); fr[0] = 60 + 180 * r.uni(); pan[0] = r.bi() * 0.7f; }
                const float e = env[0].tick(dt);
                for (int c = 0; c < 2; ++c)
                {
                    const float rain = hp[c].tick(pk[c].tick(r.bi()), 700) * 0.14f + bp[c].tick(dust2(900), 5000, 0.6f) * 0.5f;
                    float boom = 0;
                    if (e > 1e-4f) boom = lp[c].tick(bro(c) + dust2(30) * 2, fr[0] * (0.6f + e)) * e * 2.2f;
                    const float bal = c ? (1 + pan[0]) : (1 - pan[0]);
                    (c ? R : L) = rain + boom * std::min(1.0f, bal);
                }
                break;
            }
            case 8: // night
            {
                const float f[3] = { 4300, 4700, 3900 }, rr[3] = { 31, 27, 35 }, pp[3] = { -0.6f, 0.5f, 0.1f };
                for (int k = 0; k < 3; ++k)
                {
                    ph[k] += f[k] * dt; ph[k] -= std::floor(ph[k]);
                    ph[k + 3] += rr[k] * dt; ph[k + 3] -= std::floor(ph[k + 3]);
                    const float g1 = ph[k + 3] < 0.5f ? 1.0f : 0.0f;
                    ph[k + 6] += lin(n0[k].tick(0.3f, dt), 0.4f, 1.1f) * dt; ph[k + 6] -= std::floor(ph[k + 6]);
                    const float g2 = ph[k + 6] < 0.6f ? 1.0f : 0.0f;
                    sh[k] += (g1 * g2 - sh[k]) * 0.02f;
                    const float s = sin01(ph[k]) * sh[k] * 0.035f;
                    L += s * std::sqrt(0.5f * (1 - pp[k])) * 1.41f; R += s * std::sqrt(0.5f * (1 + pp[k])) * 1.41f;
                }
                // frog
                ph[9] += lin(n0[3].tick(0.4f, dt), 160, 230) * dt; ph[9] -= std::floor(ph[9]);
                ph[10] += lin(n0[4].tick(0.2f, dt), 1.5f, 4) * dt; ph[10] -= std::floor(ph[10]);
                sh[4] += ((ph[10] < 0.3f ? 1.0f : 0.0f) - sh[4]) * 0.003f;
                const float frog = bp[0].tick(2 * ph[9] - 1, 900, 0.3f) * sh[4] * lin(n1[0].tick(0.1f, dt), 0, 0.25f);
                L += frog * 0.5f; R += frog * 0.87f;
                L += bp[1].tick(pk[0].tick(r.bi()), 6000, 2) * 0.012f;
                R += bp[2].tick(pk[1].tick(r.bi()), 6000, 2) * 0.012f;
                break;
            }
            default: break;
        }
    }
};

// ---------------------------------------------------------------- Freeverb (for FreeVerb2: room, damp, wet 1)
struct Comb { std::vector<float> b; int i = 0; float st = 0; float tick(float x, float fb, float damp) { float y = b[i]; st = y * (1 - damp) + st * damp; b[i] = x + st * fb; if (++i >= (int)b.size()) i = 0; return y; } };
struct AP { std::vector<float> b; int i = 0; float tick(float x) { float bo = b[i]; float y = -x + bo; b[i] = x + bo * 0.5f; if (++i >= (int)b.size()) i = 0; return y; } };
struct Freeverb
{
    Comb c[2][8];
    AP a[2][4];
    void init()
    {
        const int cl[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 }, al[4] = { 556, 441, 341, 225 };
        for (int ch = 0; ch < 2; ++ch)
        {
            for (int k = 0; k < 8; ++k) c[ch][k].b.assign(cl[k] + ch * 23, 0.0f);
            for (int k = 0; k < 4; ++k) a[ch][k].b.assign(al[k] + ch * 23, 0.0f);
        }
    }
    void clear() { for (auto& x : c) for (auto& y : x) { std::fill(y.b.begin(), y.b.end(), 0.0f); y.st = 0; } for (auto& x : a) for (auto& y : x) std::fill(y.b.begin(), y.b.end(), 0.0f); }
    inline void tick(float inL, float inR, float room, float damp, float& oL, float& oR)
    {
        const float fb = room * 0.28f + 0.7f, d = damp * 0.4f;
        const float in = (inL + inR) * 0.015f;
        float l = 0, r = 0;
        for (int k = 0; k < 8; ++k) { l += c[0][k].tick(in, fb, d); r += c[1][k].tick(in, fb, d); }
        for (int k = 0; k < 4; ++k) { l = a[0][k].tick(l); r = a[1][k].tick(r); }
        oL = l; oR = r;
    }
};

struct Adsr2 // the original's voice ADSR: seconds, linear attack, exponential decay/release; stage 4 = ended
{
    int stage = 0;
    float v = 0, a = 0.01f, d = 0.3f, s = 0.7f, r = 0.3f;
    void start() { stage = 1; }
    void release() { if (stage < 3 || stage == 3) stage = 3; }
    float tick(float dt)
    {
        switch (stage)
        {
            case 1: v += dt / a; if (v >= 1) { v = 1; stage = 2; } break;
            case 2: v += (s - v) * (1.0f - std::exp(-dt * 4.0f / d)); break;
            case 3: v -= v * (1.0f - std::exp(-dt * 4.0f / r)); if (v < 0.0005f) { v = 0; stage = 4; } break;
            default: break;
        }
        return v;
    }
};

struct Voice
{
    bool active = false, held = false, drone = false, hasPoly = false, hasOde = false, hasField = false;
    int tag = -1, gen = 0, ended = 0, slot = 0;
    int64_t order = 0;
    float note = 60, glide = 60, glideCoef = 1, vel = 1, rnd = 0, scat = 0, timbre = 0.5f;
    Adsr2 amp, filt;
    float menvT = 0, meA = 0.005f, meD = 0.45f, menv = 0, alive = 1, order_s = 4, teeth_s = 0, spin = 0;
    // osc stack
    float uph[7] = {}, uDrA[7] = {}, uDrB[7] = {}, uDrPh[7] = {};
    float uG[7] = { 1, 1, 1, 1, 1, 1, 1 }; // unison copy gains (the overload guard fades copies out)
    float subPh = 0, fmC = 0, fmM = 0, nlp = 0;
    Delay comb;
    // polygon
    float pph = 0, pop = 0, ppr = 0;
    // odessa
    float oPhA[5][OMAXP], oPhB[5][OMAXP], oAmpA[5][OMAXP], oAmpB[5][OMAXP], oNorm[5], oFph = 0;
    // field
    float fph = 0;
    // filters
    OFilt fA[2], fB[2];
    // block controls (current and target for ramps)
    float amp0 = 0, gA0 = 0.1f, gB0 = 0.1f;
    float cA[3] = {}, cB[3] = {};   // a1..a3 at the end of the last block (filters A, B)
    float serL = 0, serR = 0, serAL = 0, serAR = 0; // pipelined series stage (vector path)
    float k[56];
    Rng rng;
};
}

using namespace oq;

class Obliq : public Module
{
public:
    Obliq() { buildSpecs(); }
    int id() const override { return M_OBLIQ; }
    const char* name() const override { return "obliqsound"; }
    const ParamSpec* specs(int& n) const override { n = NPARAMS; return gSpecs; }

    void prepare() override
    {
        for (int i = 0; i < MAXV; ++i)
        {
            Voice* v = new Voice();
            v->slot = i;
            v->rng = Rng(0x51ED27u * (i + 3));
            v->comb.init(4096);
            for (auto& f : v->fA) f.init();
            for (auto& f : v->fB) f.init();
            voices[i] = v;
        }
        nat.init();
        dlL.init(44100 * 3 + 16); dlR.init(44100 * 3 + 16);
        ch[0].init(4096); ch[1].init(4096); ch[2].init(4096);
        verb.init();
        for (int b = 0; b < 8; ++b) { boidX[b] = rng.bi() * 0.8f; boidY[b] = rng.bi() * 0.8f; boidVX[b] = rng.bi() * 0.01f; boidVY[b] = rng.bi() * 0.01f; }
    }

    void onEvent(const Event& e) override
    {
        switch (e.type)
        {
            case EV_NOTE_ON: noteOn(e.a, e.x, clampf(e.y, 0, 1), e.z); break;
            case EV_NOTE_MOVE:
                for (Voice* v : voices) if (v->active && v->tag == e.a && v->held) { v->note = e.x; v->timbre = e.z; pressure = e.z; }
                break;
            case EV_NOTE_OFF: noteOff(e.a); break;
            case EV_ALL_OFF: for (Voice* v : voices) if (v->active) { v->held = false; v->drone = false; v->amp.release(); v->filt.release(); } heldCount = 0; break;
            case EV_TOUCH: break;
            default: break;
        }
    }

    // switched on: page in every voice (filters, combs), the delay, chorus and reverb here (UI thread)
    void warm() override
    {
        for (Voice* v : voices)
        {
            if (!v) continue;
            touch(v, sizeof(Voice));
            touch(v->comb.buf.data(), v->comb.buf.size() * sizeof(float));
            for (auto& f : v->fA) touch(f.dl.data(), f.dl.size() * sizeof(float));
            for (auto& f : v->fB) touch(f.dl.data(), f.dl.size() * sizeof(float));
        }
        touch(dlL.buf.data(), dlL.buf.size() * sizeof(float));
        touch(dlR.buf.data(), dlR.buf.size() * sizeof(float));
        for (auto& c : ch) touch(c.buf.data(), c.buf.size() * sizeof(float));
        for (auto& d : verb.d) touch(d.buf.data(), d.buf.size() * sizeof(float));
        touch(this, sizeof(*this));
    }

    SampleBuf* adoptSample(int slot, SampleBuf* s) override
    {
        if (slot != 0) return s;
        SampleBuf* old = smp;
        smp = s;
        // loudness normalisation for the sample (as fnorm did for the recordings)
        double sum = 0;
        const int step = std::max(1, s->frames / 20000);
        int n = 0;
        for (int i = 0; i < s->frames; i += step) { sum += s->L[i] * s->L[i] + s->R[i] * s->R[i]; ++n; }
        const float rms = (float)std::sqrt(sum / std::max(1, 2 * n));
        fieldNorm = clampf(0.12f / std::max(1e-4f, rms), 0.2f, 8.0f);
        return old;
    }

    int readArray(int which, float* out, int max) override
    {
        if (which == 0) // boids x,y (8) + lorenz x,y,z + lfo1, lfo2
        {
            int n = 0;
            for (int b = 0; b < 8 && n + 2 <= max; ++b) { out[n++] = boidX[b]; out[n++] = boidY[b]; }
            if (n + 5 <= max) { out[n++] = lorX; out[n++] = lorY; out[n++] = lorZ; out[n++] = lfoVal[0]; out[n++] = lfoVal[1]; }
            return n;
        }
        return 0;
    }

    void reset() override
    {
        for (Voice* v : voices) { v->active = false; v->held = false; for (auto& f : v->fA) f.clear(); for (auto& f : v->fB) f.clear(); v->comb.clear(); }
        dlL.clear(); dlR.clear(); verb.clear();
        heldCount = 0;
    }

    void process(const float*, const float*, float* L, float* R, int n) override
    {
        int done = 0;
        while (done < n)
        {
            if (phase == 0) tick();
            const int m = std::min(n - done, CB - phase);
            render(L + done, R + done, m);
            phase = (phase + m) % CB;
            done += m;
        }
    }

private:
    Voice* voices[MAXV] = {};
    Rng rng { 0xABCDEF1u };
    int phase = 0;
    int64_t noteCounter = 0;
    int generation = 0, heldCount = 0;
    float lastPitch = 60, pressure = 0.5f;
    float qs = 1.0f; // smoothed EngineApi::quality()
    float eff[NPARAMS];
    // global modulators
    float lfoPh[2] = {}, lfoVal[2] = {}, lfoSh[2] = {}, lfoShNext[2] = {};
    float boidX[8], boidY[8], boidVX[8], boidVY[8];
    float lx = 0.1f, ly = 0, lz = 20, lorX = 0, lorY = 0, lorZ = 0, chaos = 0;
    float follow = 0, outEnv = 0, natEnv = 0, folRaw = 0, outRaw = 0, natRaw = 0;
    struct Pin { int src, dst; float amt; } pins[NPINS];
    int nPins = 0;
    // sampler
    Nature nat;
    SampleBuf* smp = nullptr;
    float fieldNorm = 1;
    float lpA = 0.5f, lpB = 0.5f, lpAt = 0.5f, lpBt = 0.5f;
    float bedPh = 0, bedA = 0.3f, bedB = 0.5f, bedAt = 0.3f, bedBt = 0.5f;
    // master
    Delay dlL, dlR, ch[3];
    MiniVerb verb;   // the engine's 4-line FDN (was a Freeverb: 16 combs + 8 allpasses a sample)
    float chPh[3] = {}, dlyLP[2] = {}, rvLP[2] = {}, dcX[2] = {}, dcY[2] = {}, limG = 1;
    float dlyTimeS = 0.5f;
    // per-block buses
    float natL[CB], natR[CB], fieldL[CB], fieldR[CB];
    float busL[CB], busR[CB], dlyL[CB], dlyR[CB], revL[CB], revR[CB];

    float P(int i) const { return eff[i]; }
    float rnd(float a, float b) { return a + (b - a) * rng.uni(); }

    // ------------------------------------------------------------ notes
    void noteOn(int tag, float pitch, float vel, float z)
    {
        pressure = z;
        // overload guard: fewer voices for new notes (the ringing ones finish)
        const int nv = clampi((int)std::lround(p(VOICES) * EngineApi::quality()), 1, MAXV);
        Voice* pick = nullptr;
        for (int i = 0; i < nv; ++i) if (voices[i]->active && voices[i]->tag == tag) pick = voices[i];
        if (!pick) for (int i = 0; i < nv; ++i) if (!voices[i]->active) { pick = voices[i]; break; }
        if (!pick) for (int i = 0; i < nv; ++i) if (!pick || voices[i]->order < pick->order) pick = voices[i];
        if (heldCount <= 0) { ++generation; heldCount = 0; }
        ++heldCount;
        startVoice(*pick, tag, pitch, vel, z);
    }

    void noteOff(int tag)
    {
        for (Voice* v : voices)
            if (v->active && v->held && v->tag == tag)
            {
                v->held = false;
                heldCount = std::max(0, heldCount - 1);
                if (!v->drone) { v->amp.release(); v->filt.release(); }
            }
    }

    void startVoice(Voice& v, int tag, float pitch, float vel, float z)
    {
        const bool was = v.active;
        v.active = true; v.held = true; v.tag = tag; v.note = pitch; v.vel = vel; v.timbre = z; v.order = ++noteCounter; v.gen = generation; v.ended = 0;
        v.rnd = rng.bi(); v.scat = rng.bi();
        v.drone = p(VCAINIT) > 0.001f;
        v.amp.a = std::max(P(AATT), 0.002f); v.amp.d = std::max(P(ADEC), 0.005f); v.amp.s = P(ASUS); v.amp.r = std::max(P(AREL), 0.01f);
        v.filt.a = std::max(P(FATT), 0.002f); v.filt.d = std::max(P(FDEC), 0.005f); v.filt.s = P(FSUS); v.filt.r = std::max(P(FREL), 0.01f);
        if (!was) { v.amp.v = 0; v.filt.v = 0; }
        v.amp.start(); v.filt.start();
        v.menvT = 0;
        v.meA = std::max(P(MEATT), 0.001f); v.meD = std::max(P(MEDEC), 0.01f);
        const float half = P(GLIDE) * 0.4f;
        v.glide = half > 0.001f ? lastPitch : pitch;
        v.glideCoef = half > 0.001f ? 1.0f - std::exp(-((float)CB / kSR) * 0.6931f / half) : 1.0f;
        lastPitch = pitch;
        v.order_s = P(PORDER); v.teeth_s = P(PTEETH);
        v.alive = 1;
        v.hasPoly = P(PLEVEL) > 0.0005f;
        v.hasOde = P(OLEVEL) > 0.0005f;
        v.hasField = P(FVOICE) > 0.0005f && (int)p(SCENE) == 9 && smp;
        if (!was)
        {
            // as the SynthDefs: Saw / Pulse start at phase 0, LFTri / SinOsc at Rand(); the polygon at 0. (Random
            // phases between the saw and the polygon made one note's level swing several dB from the next.)
            const int wave = clampi((int)p(WAVEFORM), 1, 4);
            for (int i = 0; i < 7; ++i) { v.uph[i] = (wave == 2 || wave == 3) ? 0.0f : v.rng.uni(); v.uDrA[i] = v.uDrB[i] = 0; v.uDrPh[i] = v.rng.uni(); }
            v.pph = v.pop = v.ppr = 0; v.subPh = 0; v.fmC = v.fmM = 0;
            for (int c = 0; c < 5; ++c) for (int q = 0; q < OMAXP; ++q) { v.oPhA[c][q] = v.rng.uni() * kTwoPi; v.oPhB[c][q] = v.rng.uni() * kTwoPi; v.oAmpA[c][q] = v.oAmpB[c][q] = 0; }
            for (float& x : v.oNorm) x = 0;
            v.amp0 = 0;
            v.fph = 0;
            for (auto& f : v.fA) { f.ic1 = f.ic2 = 0; }
            v.cA[0] = 0;
            for (auto& f : v.fB) { f.ic1 = f.ic2 = 0; }
        }
    }

    // ------------------------------------------------------------ control block (every 64 samples)
    void tick()
    {
        const float dt = (float)CB / kSR;
        {
            const float qt = clampf(EngineApi::quality(), 0.25f, 1.0f);
            qs += (qt - qs) * 0.03f;
            if (std::fabs(qt - qs) < 0.002f) qs = qt;
        }
        for (int i = 0; i < NPARAMS; ++i) eff[i] = p(i);
        globals(dt);
        // the swarm moves the timbre
        {
            float swB[6], swL[6];
            const float bd = eff[BDEPTH], ld = eff[LDEPTH];
            const int sc[6] = { SCSOURCE, SCPOLY, SCODE, SCFILT, SCFX, SCMOT };
            for (int s = 0; s < 6; ++s) { const float on = p(sc[s]); swB[s] = bd * on; swL[s] = ld * on; }
            const float lor[3] = { lorX, lorY, lorZ };
            for (const auto& s : kSwarm)
            {
                const float m = swB[s.sec] * (s.axisY ? boidY[s.boid] : boidX[s.boid]) + swL[s.sec] * s.sign * lor[s.lor];
                float& v = eff[s.idx];
                v = clampf(s.mul ? v * std::exp2(m * 3.0f) : v + m * s.amt, s.lo, s.hi);
            }
        }
        // pins
        nPins = 0;
        for (int k = 0; k < NPINS; ++k)
        {
            const int s = (int)p(PIN0 + k * 3), d = (int)p(PIN0 + k * 3 + 1);
            const float a = p(PIN0 + k * 3 + 2);
            if (s > 0 && s < NSRC && d > 0 && d < NDST && std::fabs(a) > 0.0005f) pins[nPins++] = { s, d, a };
        }
        // sampler: nature scene or your sound as a bed
        const int scene = clampi((int)p(SCENE), 1, 9);
        nat.scene = scene <= 8 ? scene : 0;
        const float samp = P(AMPSAMP);
        const float natGain = scene <= 8 ? 2.6f * (1.0f - std::exp(-samp * 160.0f / 2.6f)) : 0.0f;
        const float wantNat = scene <= 8 && (samp > 0.0005f || P(RESONATE) > 0.001f);
        const float bedGain = (scene == 9 && smp) ? 0.6f * (1.0f - std::exp(-samp * 25.0f / 0.6f)) : 0.0f;
        float natPk = 0, folPk = 0;
        for (int i = 0; i < CB; ++i)
        {
            float l = 0, r = 0;
            if (wantNat) nat.process(l, r);
            natL[i] = l * natGain; natR[i] = r * natGain;
            natPk = std::max(natPk, std::fabs(l + r) * 0.5f);
            fieldL[i] = fieldR[i] = 0;
        }
        if (bedGain > 0) bed(bedGain, dt);
        for (int i = 0; i < CB; ++i) folPk = std::max(folPk, std::fabs(natL[i] + natR[i] + fieldL[i] + fieldR[i]) * 0.5f);
        // followers (Amplitude.kr) with their own attack / release / gain
        natRaw += (natPk - natRaw) * (natPk > natRaw ? 0.5f : 0.02f);
        folRaw += (folPk - folRaw) * (folPk > folRaw ? 0.5f : 0.03f);
        natEnv = clampf(natRaw * 7.0f, 0, 1);
        {
            const float ca = 1.0f - std::exp(-dt / std::max(P(FOATT), 0.001f)), cr = 1.0f - std::exp(-dt / std::max(P(FOREL), 0.005f));
            const float tf = clampf(std::sqrt(folRaw * P(FOGAIN) * 6.0f), 0, 1), to = clampf(std::sqrt(outRaw * 5.0f), 0, 1);
            follow += (tf - follow) * (tf > follow ? ca : cr);
            outEnv += (to - outEnv) * (to > outEnv ? ca : cr);
        }
        int active = 0;
        Voice* newest = nullptr;
        for (Voice* v : voices)
            if (v->active)
            {
                updateVoice(*v, dt);
                if (v->ended > 2) v->active = false;
                else { ++active; if (!newest || v->order > newest->order) newest = v; }
            }
        dlyTimeS = clampf(kDlyBeats[clampi((int)p(DLYTIME) - 1, 0, 8)] * 60.0f / (float)EngineApi::clock().bpm, 0.01f, 2.9f);
        setState(0, (float)active);
        setState(1, lfoVal[0]); setState(2, lfoVal[1]);
        setState(3, lorX); setState(4, lorY); setState(5, lorZ);
        for (int b = 0; b < 8; ++b) { setState(6 + b * 2, boidX[b]); setState(7 + b * 2, boidY[b]); }
        setState(22, follow); setState(23, outEnv); setState(24, natEnv); setState(25, chaos);
        if (newest)
        {
            setState(26, newest->k[0]);  // cutoff a
            setState(27, newest->k[1]);  // cutoff b
            setState(28, newest->k[2]);  // mode a
            setState(29, newest->k[3]);  // mode b
        }
        setState(30, smp ? 1.0f : 0.0f);
        for (int k = 0; k < NPINS; ++k) setState(40 + k, k < nPins ? 1.0f : 0.0f);
    }

    void globals(float d)
    {
        const float gsrc[NSRC] = { 0, lfoVal[0], lfoVal[1], 0, 0, 0, 0, eff[PADX] * 2 - 1, pressure * 2 - 1, 0, chaos, natEnv, follow, outEnv,
                                   boidX[0], boidY[0], lorX, lorY, lorZ, eff[PADY] * 2 - 1 };
        float d13 = 0, d14 = 0;
        for (int k = 0; k < nPins; ++k) { if (pins[k].dst == 13) d13 += pins[k].amt * gsrc[pins[k].src]; else if (pins[k].dst == 14) d14 += pins[k].amt * gsrc[pins[k].src]; }
        const double bpm = EngineApi::clock().bpm;
        for (int l = 0; l < 2; ++l)
        {
            float rate = eff[l == 0 ? L1RATE : L2RATE] * std::exp2((l == 0 ? d13 : d14) * 3.0f);
            if (p(l == 0 ? L1SYNC : L2SYNC) > 0.5f)
            {
                float best = rate, bestD = 1e9f;
                for (float dv : kSyncDivs) { const float r = (float)bpm / 60.0f / dv; const float e = std::fabs(std::log(r / std::max(rate, 0.001f))); if (e < bestD) { bestD = e; best = r; } }
                rate = best;
            }
            lfoPh[l] += rate * d;
            bool wrapped = false;
            if (lfoPh[l] >= 1.0f) { lfoPh[l] -= std::floor(lfoPh[l]); wrapped = true; }
            if (wrapped) { lfoSh[l] = lfoShNext[l]; lfoShNext[l] = rng.bi(); }
            const float ph = lfoPh[l];
            switch ((int)p(l == 0 ? L1SHAPE : L2SHAPE))
            {
                case 1: lfoVal[l] = std::sin(kTwoPi * ph); break;
                case 2: lfoVal[l] = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph; break;
                case 3: lfoVal[l] = 2.0f * ph - 1.0f; break;
                case 4: lfoVal[l] = ph < 0.5f ? 1.0f : -1.0f; break;
                case 5: lfoVal[l] = lfoSh[l]; break;
                default: { const float t = ph * ph * (3.0f - 2.0f * ph); lfoVal[l] = lfoSh[l] + (lfoShNext[l] - lfoSh[l]) * t; } break;
            }
        }
        // boids: 8 agents in a box
        {
            const float bs = eff[BSPEED], co = eff[BCOH], se = eff[BSEP], al = eff[BALI];
            const float vmax = (0.0006f + bs * bs * 0.02f) * (d * 750.0f);
            for (int b = 0; b < 8; ++b)
            {
                float cx = 0, cy = 0, ax = 0, ay = 0, sx = 0, sy = 0;
                int nn = 0;
                for (int j = 0; j < 8; ++j)
                {
                    if (j == b) continue;
                    const float dx = boidX[j] - boidX[b], dy = boidY[j] - boidY[b], d2 = dx * dx + dy * dy;
                    if (d2 < 0.6f) { cx += dx; cy += dy; ax += boidVX[j]; ay += boidVY[j]; ++nn; if (d2 < 0.05f) { sx -= dx / (d2 + 0.002f); sy -= dy / (d2 + 0.002f); } }
                }
                float vx = boidVX[b], vy = boidVY[b];
                if (nn > 0) { vx += cx / nn * co * vmax * 0.06f + (ax / nn - vx) * al * 0.08f; vy += cy / nn * co * vmax * 0.06f + (ay / nn - vy) * al * 0.08f; }
                vx += sx * se * vmax * 0.0015f; vy += sy * se * vmax * 0.0015f;
                const float px = boidX[b], py = boidY[b];
                vx -= px * px * px * vmax * 0.25f; vy -= py * py * py * vmax * 0.25f;
                vx += rng.bi() * vmax * 0.08f; vy += rng.bi() * vmax * 0.08f;
                const float v = std::sqrt(vx * vx + vy * vy);
                if (v > vmax && v > 0) { vx *= vmax / v; vy *= vmax / v; }
                boidVX[b] = vx; boidVY[b] = vy;
                boidX[b] = clampf(px + vx, -1, 1); boidY[b] = clampf(py + vy, -1, 1);
            }
        }
        // Lorenz attractor
        {
            const float lr = eff[LRATE], sg = eff[LSIGMA], ro = eff[LRHO], be = eff[LBETA];
            const float ldt = (0.05f + lr * lr * 4.0f) * d;
            for (int k = 0; k < 4; ++k)
            {
                const float dx = sg * (ly - lx), dy = lx * (ro - lz) - ly, dz = lx * ly - be * lz;
                lx += dx * ldt * 0.25f; ly += dy * ldt * 0.25f; lz += dz * ldt * 0.25f;
            }
            if (!(std::fabs(lx) < 1000 && std::fabs(ly) < 1000 && std::fabs(lz) < 1000)) { lx = 0.1f; ly = 0; lz = 20; }
            lorX = clampf(lx / 20.0f, -1, 1); lorY = clampf(ly / 27.0f, -1, 1); lorZ = clampf((lz - ro + 1.0f) / (ro * 0.8f + 1.0f), -1, 1);
            chaos = lorX;
        }
        // the field loops' slow drift
        if (rng.uni() < d / 4.0f) lpAt = rng.uni();
        if (rng.uni() < d / 4.7f) lpBt = rng.uni();
        lpA += (lpAt - lpA) * d * 0.4f; lpB += (lpBt - lpB) * d * 0.4f;
    }

    // your sound as the ambient bed: a loop window whose start and end always slide, two crossfading readers
    void bed(float gain, float dt)
    {
        const SampleBuf* s = smp;
        const int frames = s->frames;
        if (frames < 4096) return;
        const float drift = 0.1f;
        if (rng.uni() < dt * drift * 2) bedAt = rng.uni();
        if (rng.uni() < dt * drift * 2.26f) bedBt = rng.uni();
        bedA += (bedAt - bedA) * dt * drift;
        bedB += (bedBt - bedB) * dt * drift;
        const float start = bedA * 0.5f * frames;
        const float len = std::max(2048.0f, std::min((0.3f + bedB * 0.5f) * frames, frames - start - 4));
        const float dir = p(FREV) > 0.5f ? -1.0f : 1.0f;
        const float inc = dir * P(FSPEED) / len;
        const float g = gain * fieldNorm;
        for (int i = 0; i < CB; ++i)
        {
            bedPh += inc;
            bedPh -= std::floor(bedPh);
            float l = 0, r = 0;
            for (int k = 0; k < 2; ++k)
            {
                float q = bedPh + k * 0.5f;
                q -= std::floor(q);
                const float pos = start + q * len;
                const int i0 = clampi((int)pos, 0, frames - 2);
                const float fr = pos - (float)i0;
                float w = std::sin(kPi * q);
                w *= w;
                l += (s->L[i0] + (s->L[i0 + 1] - s->L[i0]) * fr) * w;
                r += (s->R[i0] + (s->R[i0 + 1] - s->R[i0]) * fr) * w;
            }
            fieldL[i] = l * g; fieldR[i] = r * g;
        }
    }

    // ------------------------------------------------------------ one voice's controls
    void updateVoice(Voice& v, float d)
    {
        float aenv = v.amp.tick(d);
        const float fenv = v.filt.tick(d);
        v.menvT += d;
        v.menv = v.menvT < v.meA ? v.menvT / v.meA : std::max(0.0f, 1.0f - (v.menvT - v.meA) / v.meD);
        if (v.drone)
        {
            const bool keep = v.gen == generation && noteCounter - v.order < 8;
            v.alive += ((keep ? 1.0f : 0.0f) - v.alive) * std::min(1.0f, d / 0.08f);
            if (!v.held && v.amp.stage < 3) v.amp.release();
            const float floor = P(VCAINIT) * v.alive;
            if (!v.held && aenv < 0.0005f && floor < 0.0005f) ++v.ended;
            aenv = std::max(aenv, floor);
        }
        else if (v.amp.stage >= 4) ++v.ended;

        const float bx = boidX[v.slot % 8], by = boidY[v.slot % 8], bv = p(SCBOIDV);
        const float S[NSRC] = { 0, lfoVal[0], lfoVal[1], v.menv, aenv, v.vel, (v.note - 60.0f) / 24.0f, eff[PADX] * 2 - 1, v.timbre * 2 - 1, v.rnd,
                                chaos, natEnv, follow, outEnv, bx * bv, by * bv, lorX, lorY, lorZ, eff[PADY] * 2 - 1 };
        float D[NDST] = {};
        for (int k = 0; k < nPins; ++k) D[pins[k].dst] += pins[k].amt * S[pins[k].src];

        // pitch
        v.glide += (v.note - v.glide) * v.glideCoef;
        const float oct = 12.0f * (float)(int)p(OCTAVE);
        const float pitch = lfoVal[1] * P(VIB) + v.menv * P(PENV) * 24.0f + v.glide + P(VCO) + oct + D[1] * 12.0f;
        const float freq = clampf(mtof(pitch), 4.0f, kSR * 0.45f);
        float* k = v.k;
        // k layout (block constants): 0 cutA 1 cutB 2 modeA 3 modeB 4 resA 5 resB 6 gainA 7 gainB 8 lmix 9 amp 10 pan 11 dly 12 rev 13 drive
        // 14 freq 15 pw 16 detune 17 drift 18 spread 19 vco 20 sub 21 fm 22 fmRatio 23 fold 24 noise 25 tone 26 reson
        // 27 pfreq 28 porder 29 pteeth 30 proll 31 pratio 32 pamt 33 pfold 34 plevel 35 pwidth 36 pfm 37 pskew
        // 38 ofreq 39 olevel 40 opart 41 ofund 42 owidth 43 ospread 44 flevel 45 frate 46 fpos 47 fsize
        k[14] = freq;
        k[15] = clampf(P(PW) + D[4] * 0.45f, 0.02f, 0.98f);
        k[16] = clampf(P(DETUNE) + D[10], 0, 2);
        k[17] = P(DRIFT); k[18] = P(SPREAD);
        k[19] = P(AMPVCO) * 0.5f;
        k[20] = clampf(P(SUB) + D[7], 0, 1);
        k[21] = clampf(P(FM) + D[6], 0, 1); k[22] = P(FMRATIO);
        k[23] = clampf(P(FOLD) + D[5], 0, 1);
        k[24] = clampf(P(NOISE) + D[8] * 0.5f, 0, 1); k[25] = clampf(P(TONE), 40.0f, 12000.0f);
        k[26] = clampf(P(RESONATE) + D[9], 0, 1);
        // filters
        const float cmax = std::min(18000.0f, kSR * 0.42f);
        const float octA = std::log2(P(LPFREQ)) - P(MOD) * (1.0f - fenv) * 6.0f + D[2] * 5.0f;
        const float cA = clampf(std::exp2(octA), 25.0f, cmax);
        const float rA = clampf(P(RES) + D[3] * 0.5f, 0, 1);
        const float mA = clampf(P(AMODE) + D[34] * 4.0f, 0, 4);
        const float gA = clampf(P(AGAIN) + D[36] * 0.5f, 0, 1);
        const int link = clampi((int)p(LINK), 1, 5);
        float cB = cA, rB = rA, mB = mA, gB = gA;
        if (link != 4 && link != 5)
        {
            float octB = std::log2(P(BCUT)) + D[33] * 5.0f;
            if (link == 2) octB += octA - 9.3f;
            cB = clampf(std::exp2(octB), 25.0f, cmax);
            rB = clampf(P(BRES), 0, 1);
            mB = clampf(P(BMODE) + D[34] * 4.0f, 0, 4);
            gB = clampf(P(BGAIN) + D[36] * 0.5f, 0, 1);
        }
        k[0] = cA; k[1] = cB; k[2] = mA; k[3] = mB; k[4] = rA; k[5] = rB; k[6] = gA; k[7] = gB;
        k[8] = clampf(P(LMIX) + D[35], 0, 1);
        const float vel = 1.0f - P(VELAMT) + P(VELAMT) * v.vel;
        k[9] = aenv * clampf((1.0f + D[11]) * vel, 0, 2);
        k[10] = clampf(0.5f + D[12] * 0.5f + v.rnd * P(VSTEREO) * 0.5f, 0, 1);
        k[11] = clampf(1.0f + D[15], 0, 2); k[12] = clampf(1.0f + D[16], 0, 2);
        k[13] = P(DRIVE);
        // polygon
        float po = P(PORDER) + D[17] * 5.0f;
        if (p(PREGULAR) > 0.5f) po = std::round(po);
        po = clampf(po, 2.05f, 32.0f);
        const float pt = clampf(P(PTEETH) + D[18], 0, 1);
        const float sl = P(PSLEW) > 0.0005f ? 1.0f - std::exp(-d * 0.6931f / P(PSLEW)) : 1.0f;
        v.order_s += (po - v.order_s) * sl; v.teeth_s += (pt - v.teeth_s) * sl;
        v.spin += P(PSPIN) * d;
        float pq = P(PRATIO);
        if (p(PSNAP) > 0.5f) pq = pq < 0.75f ? 0.5f : std::round(pq);
        k[27] = clampf(mtof(pitch + P(PTUNE)), 2.0f, kSR * 0.4f);
        k[28] = v.order_s; k[29] = v.teeth_s; k[30] = P(PROLL) + D[19] + v.spin; k[31] = pq;
        k[32] = clampf(P(PAMT) + D[20], 0, 1); k[33] = clampf(P(PFOLD) + D[22], 0, 1);
        k[34] = clampf(P(PLEVEL) + D[21], 0, 1); k[35] = P(PWIDTH); k[36] = P(PFM); k[37] = P(PPHASE);
        // odessa
        k[38] = clampf(freq * semi(P(OTUNE) + P(OFINE) / 100.0f), 1.0f, kSR * 0.45f);
        k[39] = clampf(P(OLEVEL) + D[29], 0, 1);
        k[40] = clampf(P(OPART) + D[23] * 32.0f, 1, OMAXP);
        k[41] = P(OFUND); k[42] = P(OWIDTH); k[43] = P(OSPREAD);
        k[48] = clampf(P(OTILT) + D[24], 0, 1); k[49] = clampf(P(OTENSION) + D[25], -1, 1); k[50] = clampf(P(ODENS) + D[26], 0, 1);
        k[51] = clampf(P(OWARP) + D[27], 0, 1); k[52] = clampf(P(OPEAK) + D[28], 0, 1);
        // keys sampler
        const float fl = clampf(P(FVOICE) + D[32], 0, 1);
        k[44] = fl * fl * 1.1f * fieldNorm;
        float fr = semi(P(FPITCH));
        if (p(FKEY) > 0.5f) fr *= semi(pitch - 60.0f - oct - P(VCO));
        k[45] = fr;
        k[46] = clampf(P(FPOS) + D[30] + v.scat * P(FSCATTER) * 0.5f + (lpA - 0.5f) * 0.24f, 0, 0.97f);
        k[47] = clampf((P(FSIZE) + D[31]) * (0.6f + lpB * 0.8f), 0.003f, 1);
        // per-unison drift (LFNoise1 at 0.3 + 0.11 i Hz)
        for (int i = 0; i < 7; ++i)
        {
            v.uDrPh[i] += (0.3f + 0.11f * i) * d;
            if (v.uDrPh[i] >= 1) { v.uDrPh[i] -= 1; v.uDrA[i] = v.uDrB[i]; v.uDrB[i] = v.rng.bi(); }
        }
    }

    void odeTargets(Voice& v, float tilt, float ten, float dens, float warp, float peak)
    {
        const int ov = clampi((int)p(OVOICES), 1, 3);
        const int nvc = ov >= 3 ? 5 : (ov >= 2 ? 3 : 1);
        float partials = clampf(v.k[40], 1.0f, (float)OMAXP);
        partials = std::min(partials, 96.0f * qs / nvc); // the budget: at most 96 resonators per voice (less under load)
        const int bank = (int)p(OBANK), L = std::abs(bank), Lg = L < 1 ? 1 : L;
        const int fi = (int)p(OFACTOR);
        const float fac = fi >= 0 ? (float)(fi + 1) : 1.0f / (float)(1 - fi);
        const int mask = (int)p(OGATES);
        ten = ten > 0.04f ? (ten - 0.04f) / 0.96f : (ten < -0.04f ? (ten + 0.04f) / 0.96f : 0.0f);
        const float gam = 3.0f * std::pow(1.0f - tilt, 1.585f);
        const float qx = 0.15f * std::pow(30.0f, peak);
        const float P2 = dens > 0.001f ? 2.0f / dens : 0.0f;
        const float a = 1.0f / (1.0f + 3.0f * warp);
        const float c512 = std::pow(512.0f, 1.0f - a);
        const int count = (int)std::ceil(partials);
        v.k[40] = partials;
        for (int c = 0; c < nvc; ++c)
        {
            const float f = v.k[38] * semi(kChords[clampi((int)p(OCHORD) - 1, 0, 11)][c] + v.k[43] * (c == 0 ? 0 : (c == 1 ? -1 : c == 2 ? 1 : c == 3 ? -2 : 2)) * 0.35f);
            const float nyq = kSR * 0.45f / f;
            float sum = 0;
            for (int q = 1; q <= OMAXP; ++q)
            {
                float tA = 0, tB = 0;
                if (q <= count)
                {
                    float r = 1.0f;
                    if (q > 1) r = std::max(0.05f, std::fabs(1.0f + (q - 1) * (1.0f + ten * 0.06f * (q - 1))));
                    float comb = 1.0f;
                    if (P2 > 0) { const float ar = kPi * c512 * std::pow(r, a) / P2; comb = std::pow(std::fabs(std::sin(ar) / ar), qx); }
                    float amp = std::pow((float)q, -gam) * comb;
                    if ((float)q > partials) amp *= clampf(1.0f - ((float)q - partials), 0, 1);
                    float inA = 1, inB = 1, ra = r, rb = r;
                    if (q >= 2)
                    {
                        int gi = (q - 2) / Lg;
                        if (gi > 7) gi = 7;
                        if (((mask >> gi) & 1) == 0) amp = 0;
                        if (L > 0) { const int par = ((q - 2) / L) % 2; inA = (float)par; inB = (float)(1 - par); }
                        if (bank >= 0) rb = r * fac; else ra = r * fac;
                    }
                    tA = ra < nyq ? amp * inA : 0.0f;
                    tB = rb < nyq ? amp * inB : 0.0f;
                    ratioA[c][q - 1] = ra * f; ratioB[c][q - 1] = rb * f;
                    sum += tA * tA + (L > 0 ? tB * tB : 0.0f);
                }
                tgtA[c][q - 1] = tA; tgtB[c][q - 1] = tB;
            }
            normT[c] = 1.0f / std::sqrt(std::max(sum, 1e-6f));
        }
        odeN = nvc; odeCount = count; odeSplit = L > 0;
    }
    // odessa targets for the voice being updated, consumed by render in the same block
    float tgtA[5][OMAXP], tgtB[5][OMAXP], ratioA[5][OMAXP], ratioB[5][OMAXP], normT[5];
    int odeN = 1, odeCount = 0;
    bool odeSplit = false;

    // ------------------------------------------------------------ render (audio rate)
    void render(float* outL, float* outR, int m)
    {
        // (re)compute odessa targets per voice lazily: we keep them in the voice via a second pass
        for (int i = 0; i < m; ++i) { busL[i] = busR[i] = dlyL[i] = dlyR[i] = revL[i] = revR[i] = 0; }
        const int off = phase;
        for (Voice* v : voices) if (v->active) renderVoice(*v, m, off);
        master(outL, outR, m, off);
    }

    void renderVoice(Voice& v, int m, int off)
    {
        const float* k = v.k;
        float sigL[CB], sigR[CB];
        const float freq = k[14];
        const int wave = clampi((int)p(WAVEFORM), 1, 4);
        const int uni = clampi((int)p(UNI), 1, 7);
        static const float offs[7] = { 0, -1, 1, -0.55f, 0.55f, -0.25f, 0.25f };
        float inc[7], gl[7], gr[7];
        for (int u = 0; u < uni; ++u)
        {
            const float drift = v.uDrA[u] + (v.uDrB[u] - v.uDrA[u]) * v.uDrPh[u];
            inc[u] = freq * semi(offs[u] * k[16] * 0.5f + drift * k[17] * 0.18f) / kSR;
            const float pn = u == 0 ? 0.0f : ((u & 1) ? -1.0f : 1.0f) * k[18] * (0.4f + u * 0.1f);
            gl[u] = clampf(1.0f - pn, 0, 2) * 0.5f; gr[u] = clampf(1.0f + pn, 0, 2) * 0.5f;
        }
        const float un = 1.0f / std::sqrt((float)uni);
        // overload guard: unison copies above uniEff fade out across this block (and back in later)
        const int uniEff = qs >= 0.999f ? uni : std::max(1, (int)std::lround(uni * qs));
        float ug0[7], ugd[7];
        for (int u = 0; u < uni; ++u)
        {
            const float tgt = u < uniEff ? 1.0f : 0.0f;
            ug0[u] = v.uG[u];
            ugd[u] = (tgt - v.uG[u]) / (float)m;
            v.uG[u] = tgt;
        }
        const float lvl = k[19] * 0.35f;
        const float subInc = freq * (p(SUB2) > 0.5f ? 0.25f : 0.5f) / kSR, sub = k[20] * 0.4f;
        const float fm = k[21], fmInc = freq / kSR, fmMInc = freq * k[22] / kSR;
        const float fold = k[23], noise = k[24];
        const float ncoef = 1.0f - std::exp(-kTwoPi * k[25] / kSR);
        const float reson = k[26];
        const float combDelay = clampf(kSR / std::max(20.0f, freq), 2.0f, 2600.0f);
        const float combFb = std::pow(0.001f, (combDelay / kSR) / 0.9f);
        const float pw = k[15];
        for (int i = 0; i < m; ++i)
        {
            float l = 0, r = 0;
            if (lvl > 0.0001f)
                for (int u = 0; u < uni; ++u)
                {
                    if (ug0[u] <= 0.0f && ugd[u] <= 0.0f) continue;
                    float& ph = v.uph[u];
                    const float dt = inc[u];
                    float o;
                    switch (wave)
                    {
                        case 1: o = 4.0f * std::fabs(ph - 0.5f) - 1.0f; break;
                        case 2: { o = ph < pw ? 1.0f : -1.0f; o += polyblep(ph, dt); float t2 = ph - pw; if (t2 < 0) t2 += 1; o -= polyblep(t2, dt); break; }
                        case 3: o = 2.0f * ph - 1.0f - polyblep(ph, dt); break;
                        default: o = sin01(ph); break;
                    }
                    ph += dt;
                    if (ph >= 1) ph -= 1;
                    const float ug = ug0[u] + ugd[u] * (float)(i + 1);
                    l += o * gl[u] * ug; r += o * gr[u] * ug;
                }
            l = tanhFast(l * un * lvl); r = tanhFast(r * un * lvl);
            if (sub > 0.0001f)
            {
                float s = v.subPh < 0.5f ? 1.0f : -1.0f;
                s += polyblep(v.subPh, subInc);
                float t2 = v.subPh - 0.5f; if (t2 < 0) t2 += 1;
                s -= polyblep(t2, subInc);
                v.subPh += subInc; if (v.subPh >= 1) v.subPh -= 1;
                l += s * sub; r += s * sub;
            }
            if (fm > 0.0001f)
            {
                v.fmM += fmMInc; if (v.fmM >= 1) v.fmM -= std::floor(v.fmM);
                v.fmC += fmInc; if (v.fmC >= 1) v.fmC -= 1;
                const float s = sin01(v.fmC + sin01(v.fmM) * fm * 6.0f * 0.15915494f) * fm * 0.5f;
                l += s; r += s;
            }
            if (fold > 0.0001f)
            {
                const float g = 1.0f + fold * 6.0f;
                l = l + (fold2(l * g) * 0.8f - l) * fold;
                r = r + (fold2(r * g) * 0.8f - r) * fold;
            }
            if (noise > 0.0001f)
            {
                v.nlp += (v.rng.bi() - v.nlp) * ncoef;
                const float n = v.nlp * noise * 0.6f;
                l += n; r += n * 0.97f;
            }
            if (reson > 0.0001f)
            {
                const float in = (natL[off + i] + natR[off + i]) * 1.5f;
                const float y = v.comb.tap(combDelay);
                v.comb.push(in + y * combFb);
                l += y * reson; r += y * reson;
            }
            sigL[i] = l; sigR[i] = r;
        }
        if (v.hasPoly && k[34] > 0.0005f) renderPoly(v, sigL, sigR, m);
        if (v.hasOde && k[39] > 0.0005f) renderOde(v, sigL, sigR, m);
        if (v.hasField && k[44] > 0.0001f && smp) renderField(v, sigL, sigR, m);

        // lester: link 1 off, 2 A ctl, 3 series, 4 four-pole, 5 stereo
        const int link = clampi((int)p(LINK), 1, 5);
        const float gA1 = std::tan(kPi * k[0] / kSR), gB1 = std::tan(kPi * k[1] / kSR);
        const float dA = kSR / k[0], dB = kSR / k[1];
        // coefficients once per block (they were three divisions per filter per sample)
        auto coef = [](float g, float r, float* c, float& kk) {
            kk = 1.0f / (0.6f + r * r * 11.0f);
            c[0] = 1.0f / (1.0f + g * (g + kk)); c[1] = g * c[0]; c[2] = g * c[1];
        };
        float cA1[3], cB1[3], kA, kB;
        coef(gA1, k[4], cA1, kA);
        coef(gB1, k[5], cB1, kB);
        if (v.cA[0] == 0.0f) { for (int q = 0; q < 3; ++q) { v.cA[q] = cA1[q]; v.cB[q] = cB1[q]; } }
        const float nA = 1.0f / (1.0f + k[4] * 1.2f + k[4] * k[4] * 2.5f), nB = 1.0f / (1.0f + k[5] * 1.2f + k[5] * k[5] * 2.5f);
        const float lmix = k[8];
        const float amp1 = k[9];
        const float drive = k[13], dg = 1.0f + drive * 7.0f, dc = 1.0f / (1.0f + drive * 2.5f);
        const float pan = k[10], pl = std::sqrt(1.0f - pan) * 1.414f, pr = std::sqrt(pan) * 1.414f;
        const float sd = k[11], sr = k[12];
        const float inv = 1.0f / (float)m;
        float da[3], db[3];
        for (int q = 0; q < 3; ++q) { da[q] = (cA1[q] - v.cA[q]) * inv; db[q] = (cB1[q] - v.cB[q]) * inv; }
        float a1 = v.cA[0], a2 = v.cA[1], a3 = v.cA[2], b1 = v.cB[0], b2 = v.cB[1], b3 = v.cB[2];
        // ---- vector path: the four filters (A left, A right, B left, B right) as the lanes of one 4-wide SVF.
        // Series links (3, 4) are pipelined: stage 2 hears stage 1's previous sample (same response, +1 sample).
        // Comb modes (>= 3) need the delay lines: they take the scalar path below.
        const bool serial = link == 3 || link == 4;
        const float mA2 = link == 4 ? k[2] : k[3];
        if (k[2] < 3.0f && mA2 < 3.0f)
        {
            typedef float v4 __attribute__((vector_size(16)));
            auto W = [](float md, float* w) { w[0] = w[1] = w[2] = w[3] = 0; if (md < 1) { w[0] = 1 - md; w[1] = md; } else if (md < 2) { w[1] = 2 - md; w[2] = md - 1; } else { w[2] = 3 - md; w[3] = md - 2; } };
            float wA[4], wB[4];
            W(k[2], wA);
            W(mA2, wB);
            const bool bUsesA = link == 4;
            const float kB2 = bUsesA ? kA : kB, nB2 = bUsesA ? nA : nB, gnB = bUsesA ? k[6] : k[7];
            const v4 wl = { wA[0], wA[0], wB[0], wB[0] }, wb = { wA[1], wA[1], wB[1], wB[1] }, wh = { wA[2], wA[2], wB[2], wB[2] }, wn = { wA[3], wA[3], wB[3], wB[3] };
            const v4 kk = { kA, kA, kB2, kB2 }, nn = { nA, nA, nB2, nB2 };
            const float gnA = k[6];
            // gain stage per lane: linear up to noon, then soft into hard clipping (blend weights fixed per block)
            const float gdA = gnA > 0.5f ? (gnA - 0.5f) * 2.0f : 0.0f, gdB = gnB > 0.5f ? (gnB - 0.5f) * 2.0f : 0.0f;
            const v4 lin = { gnA <= 0.5f ? gnA * 2.0f : 0.0f, gnA <= 0.5f ? gnA * 2.0f : 0.0f, gnB <= 0.5f ? gnB * 2.0f : 0.0f, gnB <= 0.5f ? gnB * 2.0f : 0.0f };
            const v4 drvOn = { gnA > 0.5f ? 1.0f : 0.0f, gnA > 0.5f ? 1.0f : 0.0f, gnB > 0.5f ? 1.0f : 0.0f, gnB > 0.5f ? 1.0f : 0.0f };
            const v4 sGain = { 1 + gdA * 5, 1 + gdA * 5, 1 + gdB * 5, 1 + gdB * 5 }, hGain = { 1 + gdA * 10, 1 + gdA * 10, 1 + gdB * 10, 1 + gdB * 10 };
            const v4 hW = { gdA * gdA * gdA, gdA * gdA * gdA, gdB * gdB * gdB, gdB * gdB * gdB };
            const bool anyDrive = gnA > 0.5f || gnB > 0.5f;
            // coefficient ramps per lane (B lanes take A's in four-pole)
            const float* b0 = bUsesA ? v.cA : v.cB;
            const float* b1 = bUsesA ? cA1 : cB1;
            v4 c1 = { v.cA[0], v.cA[0], b0[0], b0[0] }, c2 = { v.cA[1], v.cA[1], b0[1], b0[1] }, c3 = { v.cA[2], v.cA[2], b0[2], b0[2] };
            const v4 dc1 = { (cA1[0] - v.cA[0]) * inv, (cA1[0] - v.cA[0]) * inv, (b1[0] - b0[0]) * inv, (b1[0] - b0[0]) * inv };
            const v4 dc2 = { (cA1[1] - v.cA[1]) * inv, (cA1[1] - v.cA[1]) * inv, (b1[1] - b0[1]) * inv, (b1[1] - b0[1]) * inv };
            const v4 dc3 = { (cA1[2] - v.cA[2]) * inv, (cA1[2] - v.cA[2]) * inv, (b1[2] - b0[2]) * inv, (b1[2] - b0[2]) * inv };
            v4 ic1 = { v.fA[0].ic1, v.fA[1].ic1, v.fB[0].ic1, v.fB[1].ic1 }, ic2 = { v.fA[0].ic2, v.fA[1].ic2, v.fB[0].ic2, v.fB[1].ic2 };
            float s1L = v.serL, s1R = v.serR, aPL = v.serAL, aPR = v.serAR;
            float pk = 0;
            for (int i = 0; i < m; ++i)
            {
                const float t = (float)(i + 1) * inv;
                c1 += dc1; c2 += dc2; c3 += dc3;
                v4 x = { sigL[i], sigR[i], serial ? s1L : sigL[i], serial ? s1R : sigR[i] };
                v4 xg = x * lin;
                if (anyDrive)
                {
                    const v4 xs = x * sGain, x2 = xs * xs;
                    v4 soft = xs * (27.0f + x2) / (27.0f + 9.0f * x2);
                    for (int q = 0; q < 4; ++q) soft[q] = clampf(soft[q], -1.0f, 1.0f);
                    v4 hard = x * hGain;
                    for (int q = 0; q < 4; ++q) hard[q] = clampf(hard[q], -0.8f, 0.8f) * 1.25f;
                    xg += drvOn * (soft * (1.0f - hW) + hard * hW);
                }
                const v4 v3 = xg - ic2;
                const v4 v1 = c1 * ic1 + c2 * v3;
                const v4 v2 = ic2 + c2 * ic1 + c3 * v3;
                ic1 = 2.0f * v1 - ic1;
                ic2 = 2.0f * v2 - ic2;
                const v4 lp = v2, bp = v1 * kk, hp = xg - kk * v1 - v2;
                const v4 y = (wl * lp + wb * bp + wh * hp + wn * (lp + hp)) * nn;
                float yl, yr;
                if (link == 5) { yl = y[0]; yr = y[3]; }
                else if (serial)
                {
                    // stage 2 (lanes 2,3) is one sample behind: mix it with stage 1's previous sample
                    yl = aPL + (y[2] - aPL) * lmix; yr = aPR + (y[3] - aPR) * lmix;
                    aPL = y[0]; aPR = y[1];
                    s1L = y[0]; s1R = y[1];
                }
                else { yl = y[0] + (y[2] - y[0]) * lmix; yr = y[1] + (y[3] - y[1]) * lmix; }
                const float a = (v.amp0 + (amp1 - v.amp0) * t) * 0.26f;
                yl = tanhFast(yl * a * dg) * dc * pl;
                yr = tanhFast(yr * a * dg) * dc * pr;
                busL[i] += yl; busR[i] += yr;
                dlyL[i] += yl * sd; dlyR[i] += yr * sd;
                revL[i] += yl * sr; revR[i] += yr * sr;
                pk = std::max(pk, std::fabs(yl));
            }
            v.fA[0].ic1 = ic1[0]; v.fA[1].ic1 = ic1[1]; v.fB[0].ic1 = ic1[2]; v.fB[1].ic1 = ic1[3];
            v.fA[0].ic2 = ic2[0]; v.fA[1].ic2 = ic2[1]; v.fB[0].ic2 = ic2[2]; v.fB[1].ic2 = ic2[3];
            v.serL = s1L; v.serR = s1R; v.serAL = aPL; v.serAR = aPR;
            v.gA0 = gA1; v.gB0 = gB1; v.amp0 = amp1;
            for (int q = 0; q < 3; ++q) { v.cA[q] = cA1[q]; v.cB[q] = cB1[q]; }
            if (!(v.fA[0].ic1 == v.fA[0].ic1) || !(v.fB[0].ic1 == v.fB[0].ic1) || !(v.serL == v.serL)) { for (auto& f : v.fA) f.clear(); for (auto& f : v.fB) f.clear(); v.serL = v.serR = v.serAL = v.serAR = 0; }
            return;
        }
        float pk = 0;
        for (int i = 0; i < m; ++i)
        {
            const float t = (float)(i + 1) * inv;
            a1 += da[0]; a2 += da[1]; a3 += da[2]; b1 += db[0]; b2 += db[1]; b3 += db[2];
            float yl, yr;
            switch (link)
            {
                case 5: yl = v.fA[0].tickc(sigL[i], a1, a2, a3, kA, nA, k[4], k[2], k[6], dA); yr = v.fB[1].tickc(sigR[i], b1, b2, b3, kB, nB, k[5], k[3], k[7], dB); break;
                case 3:
                {
                    const float al = v.fA[0].tickc(sigL[i], a1, a2, a3, kA, nA, k[4], k[2], k[6], dA), ar = v.fA[1].tickc(sigR[i], a1, a2, a3, kA, nA, k[4], k[2], k[6], dA);
                    const float bl = v.fB[0].tickc(al, b1, b2, b3, kB, nB, k[5], k[3], k[7], dB), br = v.fB[1].tickc(ar, b1, b2, b3, kB, nB, k[5], k[3], k[7], dB);
                    yl = al + (bl - al) * lmix; yr = ar + (br - ar) * lmix;
                    break;
                }
                case 4:
                {
                    const float al = v.fA[0].tickc(sigL[i], a1, a2, a3, kA, nA, k[4], k[2], k[6], dA), ar = v.fA[1].tickc(sigR[i], a1, a2, a3, kA, nA, k[4], k[2], k[6], dA);
                    if (lmix <= 0.0005f) { yl = al; yr = ar; break; }
                    const float bl = v.fB[0].tickc(al, a1, a2, a3, kA, nA, k[4], k[2], k[6], dA), br = v.fB[1].tickc(ar, a1, a2, a3, kA, nA, k[4], k[2], k[6], dA);
                    yl = al + (bl - al) * lmix; yr = ar + (br - ar) * lmix;
                    break;
                }
                default:
                {
                    float al = 0, ar = 0, bl = 0, br = 0;
                    if (lmix < 0.9995f) { al = v.fA[0].tickc(sigL[i], a1, a2, a3, kA, nA, k[4], k[2], k[6], dA); ar = v.fA[1].tickc(sigR[i], a1, a2, a3, kA, nA, k[4], k[2], k[6], dA); }
                    if (lmix > 0.0005f) { bl = v.fB[0].tickc(sigL[i], b1, b2, b3, kB, nB, k[5], k[3], k[7], dB); br = v.fB[1].tickc(sigR[i], b1, b2, b3, kB, nB, k[5], k[3], k[7], dB); }
                    yl = al + (bl - al) * lmix; yr = ar + (br - ar) * lmix;
                    break;
                }
            }
            // the envelope arrives once per block: ramp it
            const float a = (v.amp0 + (amp1 - v.amp0) * t) * 0.26f;
            yl = tanhFast(yl * a * dg) * dc * pl;
            yr = tanhFast(yr * a * dg) * dc * pr;
            busL[i] += yl; busR[i] += yr;
            dlyL[i] += yl * sd; dlyR[i] += yr * sd;
            revL[i] += yl * sr; revR[i] += yr * sr;
            pk = std::max(pk, std::fabs(yl));
        }
        v.gA0 = gA1; v.gB0 = gB1; v.amp0 = amp1;
        for (int q = 0; q < 3; ++q) { v.cA[q] = cA1[q]; v.cB[q] = cB1[q]; }
        if (!(v.fA[0].ic1 == v.fA[0].ic1) || !(v.fB[0].ic1 == v.fB[0].ic1)) { for (auto& f : v.fA) f.clear(); for (auto& f : v.fB) f.clear(); }
    }

    void renderPoly(Voice& v, float* L, float* R, int m)
    {
        const float* k = v.k;
        const float order = k[28], teeth = k[29], roll = k[30], ratio = k[31], amt = k[32], fold = k[33], level = k[34], w = k[35], pfm = k[36], skew = k[37];
        const bool cycle = p(PCYCLE) > 0.5f;
        const float nn = clampf(order, 2.05f, 32.0f), pin = kPi / nn;
        float tmax = kPi / 2 - pin - 0.07f;
        if (tmax < 0) tmax = 0;
        const float T = teeth * tmax;
        const float cp = fcos(pin + T);
        const float sks = fsin(skew * kPi * 0.5f), skc = fcos(skew * kPi * 0.5f);
        // 2x oversampling only where aliasing would be heard (high notes); one point per sample below
        const int os = (k[27] > 1200.0f && qs >= 0.999f) ? 2 : 1;
        const float step = 1.0f / (kSR * os);
        const float fos = 1.0f / (float)os;
        if (amt < 0.035f && pfm < 0.035f)   // (the swarm alone keeps these within a few hundredths of 0)
        {
            // fast path: the polygon's radius depends only on where we are in a side -> a 65-point table per
            // block; the angle advances linearly -> a phasor (no trig per sample)
            float Ptab[65];
            for (int j = 0; j <= 64; ++j) Ptab[j] = cp / clampf(fcos(2 * pin * (j / 64.0f) - pin + T), 0.04f, 1.0f);
            const float f = clampf(k[27], 0.0f, kSR * 0.45f), inc = f * step;
            const float dAng = kTwoPi * (inc + (cycle ? inc / nn : 0.0f));
            const float ang0 = kTwoPi * (v.pph + roll) + (cycle ? kTwoPi * v.ppr : 0.0f);
            float ca = fcos(ang0), sa = fsin(ang0);
            const float cd = fcos(dAng), sd = fsin(dAng);
            for (int i = 0; i < m; ++i)
            {
                float xs = 0, ys = 0;
                for (int o = 0; o < os; ++o)
                {
                    float fr = v.pph * nn;
                    fr -= std::floor(fr);
                    const float x = fr * 64.0f;
                    const int j = (int)x;
                    const float Pr = Ptab[j] + (Ptab[j + 1] - Ptab[j]) * (x - (float)j);
                    xs += Pr * ca;
                    ys += Pr * (sa * skc + ca * sks);
                    const float nc = ca * cd - sa * sd;
                    sa = sa * cd + ca * sd;
                    ca = nc;
                    v.pph += inc; v.pop += inc * ratio; v.ppr += inc / nn;
                    if (v.pph >= 1.0f) v.pph -= 1.0f;
                }
                float x = xs * fos, y = ys * fos;
                if (fold > 0.0001f) { x = x + (fsin(x * (1 + fold * 6)) - x) * fold; y = y + (fsin(y * (1 + fold * 6)) - y) * fold; }
                L[i] += ((x * (1 + w) * 0.5f) + (y * (1 - w) * 0.5f)) * level * 0.9f;
                R[i] += ((y * (1 + w) * 0.5f) + (x * (1 - w) * 0.5f)) * level * 0.9f;
            }
            v.pph -= std::floor(v.pph); v.pop -= std::floor(v.pop); v.ppr -= std::floor(v.ppr);
            return;
        }
        for (int i = 0; i < m; ++i)
        {
            const float main = (L[i] + R[i]) * 0.5f;
            const float f = clampf(k[27] * (1.0f + pfm * main * 3.0f), 0.0f, kSR * 0.45f);
            float xs = 0, ys = 0;
            for (int o = 0; o < os; ++o)
            {
                const float th = amt > 0.0001f ? v.pph + amt * fsin(kTwoPi * v.pop) * 0.3f : v.pph;
                float fr = th * nn;
                fr -= std::floor(fr);
                const float den = clampf(fcos(2 * pin * fr - pin + T), 0.04f, 1.0f);
                const float Pr = cp / den;
                float ang = kTwoPi * (th + roll);
                if (cycle) ang += kTwoPi * v.ppr;
                const float sa = fsin(ang), ca = fcos(ang);
                xs += Pr * ca;
                ys += Pr * (sa * skc + ca * sks);
                const float inc = f * step;
                v.pph += inc; v.pop += inc * ratio; v.ppr += inc / nn;
            }
            v.pph -= std::floor(v.pph); v.pop -= std::floor(v.pop); v.ppr -= std::floor(v.ppr);
            float x = xs * fos, y = ys * fos;
            if (fold > 0.0001f) { x = x + (fsin(x * (1 + fold * 6)) - x) * fold; y = y + (fsin(y * (1 + fold * 6)) - y) * fold; }
            L[i] += ((x * (1 + w) * 0.5f) + (y * (1 - w) * 0.5f)) * level * 0.9f;
            R[i] += ((y * (1 + w) * 0.5f) + (x * (1 - w) * 0.5f)) * level * 0.9f;
        }
    }

    void renderOde(Voice& v, float* L, float* R, int m)
    {
        // recompute this voice's targets now (the shared scratch holds the last voice's)
        odeTargets(v, v.k[48], v.k[49], v.k[50], v.k[51], v.k[52]);
        const float* k = v.k;
        const float level = k[39], w = k[42], fund = k[41];
        const int nv = odeN, count = odeCount;
        float a[CB] = {}, b[CB] = {};
        const float inv = 1.0f / (float)m;
        for (int c = 0; c < nv; ++c)
        {
            const float n0 = v.oNorm[c], dn = (normT[c] - n0) * inv;
            float ta[CB] = {}, tb[CB] = {};
            auto bank = [&](float* ph, float* amps, const float* target, const float* hz, float* out) {
                for (int q = 0; q < OMAXP; ++q)
                {
                    const float a0 = amps[q], a1 = q < count ? target[q] : 0.0f;
                    if (a0 > 1e-6f || a1 > 1e-6f)
                    {
                        const float wq = kTwoPi * hz[q] / kSR;
                        const float c2 = 2.0f * fcos(wq);
                        float y1 = fsin(ph[q] - wq), y0 = fsin(ph[q]);
                        float amp = a0;
                        const float da = (a1 - a0) * inv;
                        for (int i = 0; i < m; ++i)
                        {
                            out[i] += y0 * amp;
                            amp += da;
                            const float y2 = c2 * y0 - y1;
                            y1 = y0; y0 = y2;
                        }
                        ph[q] = std::fmod(ph[q] + wq * m, kTwoPi);
                    }
                    amps[q] = a1;
                }
            };
            bank(v.oPhA[c], v.oAmpA[c], tgtA[c], ratioA[c], ta);
            if (odeSplit) bank(v.oPhB[c], v.oAmpB[c], tgtB[c], ratioB[c], tb);
            float nm = n0;
            for (int i = 0; i < m; ++i)
            {
                nm += dn;
                a[i] += ta[i] * nm;
                b[i] += (odeSplit ? tb[i] : ta[i]) * nm;
            }
            v.oNorm[c] = normT[c];
        }
        const float g = 0.75f / std::sqrt((float)nv);
        const bool sq = (int)p(OFUNDWAVE) >= 2;
        const float finc = k[38] / kSR;
        for (int i = 0; i < m; ++i)
        {
            float fu = 0;
            if (fund > 0.0001f)
            {
                v.oFph += finc; if (v.oFph >= 1) v.oFph -= 1;
                fu = (sq ? (v.oFph < 0.5f ? 0.6f : -0.6f) : sin01(v.oFph) * 0.8f) * fund;
            }
            const float aa = a[i] * g + fu, bb = b[i] * g + fu;
            L[i] += ((aa * (1 + w) * 0.5f) + (bb * (1 - w) * 0.5f)) * level;
            R[i] += ((bb * (1 + w) * 0.5f) + (aa * (1 - w) * 0.5f)) * level;
        }
    }

    void renderField(Voice& v, float* L, float* R, int m)
    {
        const SampleBuf* s = smp;
        const int frames = s->frames;
        if (frames < 128) return;
        const float* k = v.k;
        const float level = k[44], rate = k[45];
        const float start = clampf(k[46], 0, 0.97f) * frames;
        const float len = std::max(64.0f, std::min(clampf(k[47], 0.003f, 1) * frames, frames - start - 2));
        const float inc = rate / len;
        for (int i = 0; i < m; ++i)
        {
            v.fph += inc;
            v.fph -= std::floor(v.fph);
            float l = 0, r = 0;
            for (int q = 0; q < 2; ++q)
            {
                float ph = v.fph + q * 0.5f;
                ph -= std::floor(ph);
                const float pos = start + ph * len;
                const int i0 = clampi((int)pos, 0, frames - 2);
                const float fr = pos - (float)i0;
                float w = std::sin(kPi * ph);
                w *= w;
                l += (s->L[i0] + (s->L[i0 + 1] - s->L[i0]) * fr) * w;
                r += (s->R[i0] + (s->R[i0 + 1] - s->R[i0]) * fr) * w;
            }
            L[i] += l * level; R[i] += r * level;
        }
    }

    static inline float tapLin(const Delay& d, float dl)
    {
        const float rp = (float)d.w - dl;
        const int i = (int)std::floor(rp);
        const float f = rp - (float)i;
        const float a = d.buf[i & d.mask], b = d.buf[(i + 1) & d.mask];
        return a + (b - a) * f;
    }

    // ------------------------------------------------------------ master: chorus > ping-pong delay > reverb > limiter
    void master(float* outL, float* outR, int m, int off)
    {
        // make-up: with one unison copy and no nature bed by default a note sat ~10 dB under the other instruments
        const float chA = P(CHORUS), dmix = P(DLYMIX), fb = P(DLYFB), rv = P(REVERB) * 1.7f, sp = P(SPACE), vol = P(VOLUME) / 3.0f * kMakeup;
        const float dts = dlyTimeS * kSR;
        const float dlc = 1.0f - std::exp(-kTwoPi * 4200.0f / kSR);
        const float rlc = 1.0f - std::exp(-kTwoPi * (3500.0f + sp * 9000.0f) / kSR);
        const float depth = 0.002f + chA * 0.005f;
        float pk = 0;
        for (int i = 0; i < m; ++i)
        {
            const float dl = busL[i], dr = busR[i];
            const float nl = natL[off + i], nr = natR[off + i], fl = fieldL[off + i], fr = fieldR[off + i];
            // chorus / ensemble
            ch[0].push(dl); ch[1].push(dr); ch[2].push((dl + dr) * 0.5f);
            for (int c = 0; c < 3; ++c) { chPh[c] += (c == 0 ? 0.31f : c == 1 ? 0.47f : 0.23f) / kSR; if (chPh[c] >= 1) chPh[c] -= 1; }
            float sl = dl, sr = dr;
            if (chA > 0.0005f)
            {
                const float c0 = tapLin(ch[0], std::max(4.0f, (0.011f + sin01(chPh[0]) * depth) * kSR));
                const float c1 = tapLin(ch[1], std::max(4.0f, (0.013f + sin01(chPh[1] + 0.32f) * depth) * kSR));
                const float c2 = tapLin(ch[2], std::max(4.0f, (0.017f + sin01(chPh[2] + 0.64f) * depth) * kSR));
                sl = dl * (1 - chA * 0.45f) + c0 * 0.7f * chA + c2 * 0.4f * chA;
                sr = dr * (1 - chA * 0.45f) + c1 * 0.7f * chA - c2 * 0.4f * chA;
            }
            // ping-pong delay with filtered, saturated feedback
            const float tapL = tapLin(dlL, dts), tapR = tapLin(dlR, dts);
            dlyLP[0] += (tapL - dlyLP[0]) * dlc;
            dlyLP[1] += (tapR - dlyLP[1]) * dlc;
            const float inD = ((dlyL[i] + dlyR[i]) * 0.5f + (nl + nr) * 0.15f) * dmix;
            dlL.push(inD + tanhFast(dlyLP[1] * fb));
            dlR.push(tanhFast(dlyLP[0] * fb));
            sl += tapL; sr += tapR;
            // reverb: amount + space (size and brightness)
            float vl, vr;
            vl = vr = 0;
            if (rv > 0.0005f)
            {
                verb.size = 0.45f + sp * 0.5f;     // SPACE: size and brightness, as the FreeVerb2 room/damp did
                verb.damp = 0.75f - sp * 0.55f;
                verb.process(revL[i] + tapL * 0.5f + nl * 0.8f + fl * 0.5f, revR[i] + tapR * 0.5f + nr * 0.8f + fr * 0.5f, vl, vr);
                vl *= 1.6f; vr *= 1.6f;
            }
            rvLP[0] += (vl - rvLP[0]) * rlc;
            rvLP[1] += (vr - rvLP[1]) * rlc;
            sl += nl + fl + rvLP[0] * rv;
            sr += nr + fr + rvLP[1] * rv;
            sl *= vol; sr *= vol;
            // LeakDC
            const float yl = sl - dcX[0] + 0.995f * dcY[0]; dcX[0] = sl; dcY[0] = yl;
            const float yr = sr - dcX[1] + 0.995f * dcY[1]; dcX[1] = sr; dcY[1] = yr;
            // transparent limiter at 0.89
            const float a = std::max(std::fabs(yl), std::fabs(yr));
            const float need = a > 0.89f ? 0.89f / a : 1.0f;
            limG = need < limG ? need : limG + (1.0f - limG) * 0.0005f;
            outL[i] = yl * limG; outR[i] = yr * limG;
            pk = std::max(pk, a * limG);
        }
        outRaw += (pk - outRaw) * (pk > outRaw ? 0.5f : 0.02f);
    }
};

Module* makeObliq() { return new Obliq(); }
}
