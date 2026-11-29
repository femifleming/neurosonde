// Neurosonde radio — band presets (a tuning menu like WebSDR's band buttons, each with a sensible mode), the
// time-signal stations, the band plan (allocation segments for the strip under the waterfall: broadcast,
// amateur with its CW / digital / phone sub-bands in IARU Region 1, aeronautical, maritime, CB, beacons) and
// the tuning steps. JUCE-free.
#pragma once
#include "RadioDsp.h"
#include <cmath>
#include <vector>

namespace ns::radio
{
using dsp::Mode;

struct BandPreset
{
    const char* name;
    const char* group;      // "Broadcast", "Amateur", "Time", "Utility"
    double loKHz, hiKHz;    // the band (a single station: lo == hi == tune)
    double tuneKHz;         // where a click on the preset tunes to
    Mode mode;
};

inline const std::vector<BandPreset>& bandPresets()
{
    static const std::vector<BandPreset> p {
        // broadcast
        { "LW",          "Broadcast",   148.5,   283.5,   198.0,  Mode::AM },
        { "MW",          "Broadcast",   526.5,  1606.5,  1008.0,  Mode::AM },
        { "120 m",       "Broadcast",  2300.0,  2495.0,  2400.0,  Mode::AM },
        { "90 m",        "Broadcast",  3200.0,  3400.0,  3300.0,  Mode::AM },
        { "75 m",        "Broadcast",  3900.0,  4000.0,  3950.0,  Mode::AM },
        { "60 m",        "Broadcast",  4750.0,  5060.0,  4900.0,  Mode::AM },
        { "49 m",        "Broadcast",  5900.0,  6200.0,  6070.0,  Mode::AM },
        { "41 m",        "Broadcast",  7200.0,  7450.0,  7300.0,  Mode::AM },
        { "31 m",        "Broadcast",  9400.0,  9900.0,  9650.0,  Mode::AM },
        { "25 m",        "Broadcast", 11600.0, 12100.0, 11800.0,  Mode::AM },
        { "22 m",        "Broadcast", 13570.0, 13870.0, 13700.0,  Mode::AM },
        { "19 m",        "Broadcast", 15100.0, 15800.0, 15400.0,  Mode::AM },
        { "16 m",        "Broadcast", 17480.0, 17900.0, 17700.0,  Mode::AM },
        { "15 m",        "Broadcast", 18900.0, 19020.0, 18950.0,  Mode::AM },
        { "13 m",        "Broadcast", 21450.0, 21850.0, 21600.0,  Mode::AM },
        { "11 m",        "Broadcast", 25670.0, 26100.0, 25800.0,  Mode::AM },
        // amateur (IARU Region 1)
        { "160 m",       "Amateur",    1810.0,  2000.0,  1840.0,  Mode::LSB },
        { "80 m",        "Amateur",    3500.0,  3800.0,  3700.0,  Mode::LSB },
        { "60 m ham",    "Amateur",    5351.5,  5366.5,  5357.0,  Mode::USB },
        { "40 m",        "Amateur",    7000.0,  7200.0,  7100.0,  Mode::LSB },
        { "30 m",        "Amateur",   10100.0, 10150.0, 10115.0,  Mode::CW },
        { "20 m",        "Amateur",   14000.0, 14350.0, 14200.0,  Mode::USB },
        { "17 m",        "Amateur",   18068.0, 18168.0, 18130.0,  Mode::USB },
        { "15 m ham",    "Amateur",   21000.0, 21450.0, 21300.0,  Mode::USB },
        { "12 m",        "Amateur",   24890.0, 24990.0, 24950.0,  Mode::USB },
        { "10 m",        "Amateur",   28000.0, 29700.0, 28500.0,  Mode::USB },
        // time signals
        { "MSF 60",      "Time",         60.0,    60.0,    60.0,  Mode::CW },
        { "DCF77",       "Time",         77.5,    77.5,    77.5,  Mode::CW },
        { "BBC R4 LW",   "Time",        198.0,   198.0,   198.0,  Mode::AM },
        { "WWV 2.5",     "Time",       2500.0,  2500.0,  2500.0,  Mode::AM },
        { "CHU 3330",    "Time",       3330.0,  3330.0,  3330.0,  Mode::AM },
        { "RWM 4996",    "Time",       4996.0,  4996.0,  4996.0,  Mode::CW },
        { "WWV 5",       "Time",       5000.0,  5000.0,  5000.0,  Mode::AM },
        { "CHU 7850",    "Time",       7850.0,  7850.0,  7850.0,  Mode::AM },
        { "RWM 9996",    "Time",       9996.0,  9996.0,  9996.0,  Mode::CW },
        { "WWV 10",      "Time",      10000.0, 10000.0, 10000.0,  Mode::AM },
        { "CHU 14670",   "Time",      14670.0, 14670.0, 14670.0,  Mode::AM },
        { "RWM 14996",   "Time",      14996.0, 14996.0, 14996.0,  Mode::CW },
        { "WWV 15",      "Time",      15000.0, 15000.0, 15000.0,  Mode::AM },
        { "WWV 20",      "Time",      20000.0, 20000.0, 20000.0,  Mode::AM },
        // utility
        { "Shannon VOLMET", "Utility", 5505.0,  5505.0,  5505.0,  Mode::USB },
        { "Shanwick 8879",  "Utility", 8879.0,  8879.0,  8879.0,  Mode::USB },
        { "DWD fax 7880",   "Utility", 7878.1,  7878.1,  7878.1,  Mode::USB },
        { "NAVTEX 518",     "Utility",  518.0,   518.0,   518.0,  Mode::USB },
        { "CB 27 MHz",      "Utility", 26965.0, 27405.0, 27185.0, Mode::AM },
    };
    return p;
}

/** the preset whose band contains kHz (bands only, not single stations), or -1 */
inline int bandPresetAt (double kHz)
{
    const auto& p = bandPresets();
    for (int i = 0; i < (int) p.size(); ++i)
        if (p[(size_t) i].hiKHz > p[(size_t) i].loKHz && kHz >= p[(size_t) i].loKHz && kHz <= p[(size_t) i].hiKHz) return i;
    return -1;
}

//==============================================================================
enum class Allocation : int { Broadcast, Amateur, AmateurCW, AmateurDigital, AmateurPhone, Aero, Maritime, Time, Utility, CB, Beacon };
inline const char* allocationName (Allocation a)
{
    switch (a)
    {
        case Allocation::Broadcast:      return "broadcast";
        case Allocation::Amateur:        return "amateur";
        case Allocation::AmateurCW:      return "amateur CW";
        case Allocation::AmateurDigital: return "amateur digital";
        case Allocation::AmateurPhone:   return "amateur phone";
        case Allocation::Aero:           return "aeronautical";
        case Allocation::Maritime:       return "maritime";
        case Allocation::Time:           return "time signal";
        case Allocation::Utility:        return "utility";
        case Allocation::CB:             return "CB";
        case Allocation::Beacon:         return "beacons";
        default:                         return "";
    }
}
/** a suggested 0xRRGGBB colour per allocation (the UI may use its own) */
inline unsigned allocationColour (Allocation a)
{
    switch (a)
    {
        case Allocation::Broadcast:      return 0xd9a441;
        case Allocation::Amateur:        return 0x4fa3d9;
        case Allocation::AmateurCW:      return 0x3b7fb0;
        case Allocation::AmateurDigital: return 0x6fc2c9;
        case Allocation::AmateurPhone:   return 0x7fb8e8;
        case Allocation::Aero:           return 0xb37fd1;
        case Allocation::Maritime:       return 0x5fae7a;
        case Allocation::Time:           return 0xe06c5a;
        case Allocation::Utility:        return 0x8c8c8c;
        case Allocation::CB:             return 0xc98f5f;
        case Allocation::Beacon:         return 0x9e9e5a;
        default:                         return 0x808080;
    }
}

struct BandSegment { double loKHz, hiKHz; Allocation kind; const char* label; };

/** 0-30 MHz band plan, sorted by start. Amateur bands come as their sub-bands (Region 1). */
inline const std::vector<BandSegment>& bandPlan()
{
    using A = Allocation;
    static const std::vector<BandSegment> b {
        {    59.0,    61.0, A::Time,      "MSF/WWVB" },     {    77.0,    78.0, A::Time,      "DCF77" },
        {   148.5,   283.5, A::Broadcast, "LW" },            {   283.5,   526.5, A::Beacon,    "NDB" },
        {   526.5,  1606.5, A::Broadcast, "MW" },
        {  1810.0,  1838.0, A::AmateurCW, "160 m CW" },      {  1838.0,  1843.0, A::AmateurDigital, "160 m digi" },
        {  1843.0,  2000.0, A::AmateurPhone, "160 m" },
        {  2300.0,  2495.0, A::Broadcast, "120 m" },         {  2495.0,  2505.0, A::Time,      "WWV 2.5" },
        {  2850.0,  3155.0, A::Aero,      "aero" },          {  3200.0,  3400.0, A::Broadcast, "90 m" },
        {  3400.0,  3500.0, A::Aero,      "aero" },
        {  3500.0,  3570.0, A::AmateurCW, "80 m CW" },       {  3570.0,  3600.0, A::AmateurDigital, "80 m digi" },
        {  3600.0,  3800.0, A::AmateurPhone, "80 m" },       {  3900.0,  4000.0, A::Broadcast, "75 m" },
        {  4063.0,  4438.0, A::Maritime,  "maritime" },      {  4650.0,  4750.0, A::Aero,      "aero" },
        {  4750.0,  5060.0, A::Broadcast, "60 m" },          {  4995.0,  5005.0, A::Time,      "5 MHz time" },
        {  5351.5,  5354.0, A::AmateurCW, "60 m CW" },       {  5354.0,  5366.0, A::AmateurPhone, "60 m" },
        {  5450.0,  5730.0, A::Aero,      "aero" },          {  5900.0,  6200.0, A::Broadcast, "49 m" },
        {  6200.0,  6525.0, A::Maritime,  "maritime" },      {  6525.0,  6765.0, A::Aero,      "aero" },
        {  7000.0,  7040.0, A::AmateurCW, "40 m CW" },       {  7040.0,  7060.0, A::AmateurDigital, "40 m digi" },
        {  7060.0,  7200.0, A::AmateurPhone, "40 m" },       {  7200.0,  7450.0, A::Broadcast, "41 m" },
        {  8195.0,  8815.0, A::Maritime,  "maritime" },      {  8815.0,  9040.0, A::Aero,      "aero" },
        {  9400.0,  9900.0, A::Broadcast, "31 m" },          {  9995.0, 10005.0, A::Time,      "10 MHz time" },
        { 10005.0, 10100.0, A::Aero,      "aero" },
        { 10100.0, 10130.0, A::AmateurCW, "30 m CW" },       { 10130.0, 10150.0, A::AmateurDigital, "30 m digi" },
        { 11175.0, 11400.0, A::Aero,      "aero" },          { 11600.0, 12100.0, A::Broadcast, "25 m" },
        { 12230.0, 13200.0, A::Maritime,  "maritime" },      { 13200.0, 13360.0, A::Aero,      "aero" },
        { 13570.0, 13870.0, A::Broadcast, "22 m" },
        { 14000.0, 14070.0, A::AmateurCW, "20 m CW" },       { 14070.0, 14099.0, A::AmateurDigital, "20 m digi" },
        { 14101.0, 14350.0, A::AmateurPhone, "20 m" },       { 14990.0, 15010.0, A::Time,      "15 MHz time" },
        { 15010.0, 15100.0, A::Aero,      "aero" },          { 15100.0, 15800.0, A::Broadcast, "19 m" },
        { 16360.0, 17410.0, A::Maritime,  "maritime" },      { 17480.0, 17900.0, A::Broadcast, "16 m" },
        { 17900.0, 18030.0, A::Aero,      "aero" },
        { 18068.0, 18095.0, A::AmateurCW, "17 m CW" },       { 18095.0, 18111.0, A::AmateurDigital, "17 m digi" },
        { 18111.0, 18168.0, A::AmateurPhone, "17 m" },       { 18780.0, 18900.0, A::Maritime,  "maritime" },
        { 18900.0, 19020.0, A::Broadcast, "15 m" },          { 19680.0, 19800.0, A::Maritime,  "maritime" },
        { 19990.0, 20010.0, A::Time,      "20 MHz time" },
        { 21000.0, 21070.0, A::AmateurCW, "15 m CW" },       { 21070.0, 21151.0, A::AmateurDigital, "15 m digi" },
        { 21151.0, 21450.0, A::AmateurPhone, "15 m" },       { 21450.0, 21850.0, A::Broadcast, "13 m" },
        { 21924.0, 22000.0, A::Aero,      "aero" },          { 22000.0, 22855.0, A::Maritime,  "maritime" },
        { 23200.0, 23350.0, A::Aero,      "aero" },
        { 24890.0, 24915.0, A::AmateurCW, "12 m CW" },       { 24915.0, 24940.0, A::AmateurDigital, "12 m digi" },
        { 24940.0, 24990.0, A::AmateurPhone, "12 m" },       { 25070.0, 25210.0, A::Maritime,  "maritime" },
        { 25670.0, 26100.0, A::Broadcast, "11 m" },          { 26965.0, 27405.0, A::CB,        "CB" },
        { 28000.0, 28070.0, A::AmateurCW, "10 m CW" },       { 28070.0, 28190.0, A::AmateurDigital, "10 m digi" },
        { 28190.0, 28225.0, A::Beacon,    "10 m beacons" },  { 28225.0, 29700.0, A::AmateurPhone, "10 m" },
    };
    return b;
}

/** indices into bandPlan() of the segments overlapping lo..hi kHz */
inline std::vector<int> bandPlanIn (double loKHz, double hiKHz)
{
    std::vector<int> r;
    const auto& b = bandPlan();
    for (int i = 0; i < (int) b.size(); ++i)
        if (b[(size_t) i].hiKHz > loKHz && b[(size_t) i].loKHz < hiKHz) r.push_back (i);
    return r;
}

//==============================================================================
/** tuning steps, like WebSDR's keys: Fine (shift), Normal (j/k, arrows), Coarse (ctrl) */
enum class Step : int { Fine = 0, Normal, Coarse };
inline double stepKHz (Step s, Mode m, double kHz)
{
    const bool am = (m == Mode::AM || m == Mode::AMsync);
    const bool mw = kHz >= 526.5 && kHz <= 1606.5;
    switch (s)
    {
        case Step::Fine:   return am || m == Mode::FM ? 0.1 : 0.01;
        case Step::Normal: return am ? (mw ? 9.0 : 5.0) : (m == Mode::FM ? 2.5 : 0.1);
        case Step::Coarse: return am ? 100.0 : (m == Mode::FM ? 10.0 : 1.0);
        default:           return 1.0;
    }
}
/** one step up (+1) or down (-1), snapped to the step grid */
inline double stepFrom (double kHz, int direction, Step s, Mode m)
{
    const double st = stepKHz (s, m, kHz);
    const double snapped = std::round (kHz / st) * st;
    double next = snapped + (direction > 0 ? st : -st);
    if (direction > 0 && snapped > kHz + 1e-6) next = snapped;          // off-grid: first go to the grid
    if (direction < 0 && snapped < kHz - 1e-6) next = snapped;
    return std::max (0.0, next);
}
} // namespace ns::radio
