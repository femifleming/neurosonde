// Neurosonde weather — SAME (Specific Area Message Encoding, 47 CFR 11.31 / NWSI 10-1712) decoder and the NOAA
// Weather Radio 1050 Hz warning-alarm tone detector (JUCE-free; allocates only in prepare() and when an event is
// emitted, so run it on a background thread, not the audio thread).
//
// SAME: AFSK at 520 5/6 baud, mark (1) 2083 1/3 Hz, space (0) 1562.5 Hz, 8-bit bytes LSB first with no start or
// stop bits. A burst is the preamble 0xAB x16 then the ASCII header "ZCZC-ORG-EEE-PSSCCC-...+TTTT-JJJHHMM-LLLLLLLL-";
// it is sent three times with ~1 s gaps, then (optionally) the 1050 Hz tone and voice, then "NNNN" (end of
// message) three times. Demodulation: non-coherent correlation of the input against the mark and space tones
// over one bit (a moving sum of I/Q products), a DPLL bit clock that locks on the transitions, 16-bit preamble
// sync, then bytes. The three bursts are combined by a per-character 2-of-3 majority vote.
#pragma once
#include "Series.h"
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace ns::weather::same
{
inline constexpr double kBaud = 520.0 + 5.0 / 6.0;
inline constexpr double kMarkHz = 2083.0 + 1.0 / 3.0;
inline constexpr double kSpaceHz = 1562.5;
inline constexpr double kAlarmHz = 1050.0;

//==============================================================================
inline const char* originatorName (std::string_view o) noexcept
{
    if (o == "EAS") return "EAS participant (broadcast station / cable)";
    if (o == "CIV") return "Civil authorities";
    if (o == "WXR") return "National Weather Service";
    if (o == "PEP") return "Primary Entry Point System (national)";
    if (o == "EAN") return "Emergency Action Notification network";
    return "unknown originator";
}

inline const char* eventName (std::string_view e) noexcept
{
    struct E { const char* code; const char* name; };
    static constexpr E table[] = {
        { "ADR", "Administrative Message" }, { "AVA", "Avalanche Watch" }, { "AVW", "Avalanche Warning" }, { "BHW", "Biological Hazard Warning" },
        { "BLU", "Blue Alert" }, { "BWW", "Boil Water Warning" }, { "BZW", "Blizzard Warning" }, { "CAE", "Child Abduction Emergency" },
        { "CDW", "Civil Danger Warning" }, { "CEM", "Civil Emergency Message" }, { "CFA", "Coastal Flood Watch" }, { "CFW", "Coastal Flood Warning" },
        { "CHW", "Chemical Hazard Warning" }, { "CWW", "Contaminated Water Warning" }, { "DBA", "Dam Watch" }, { "DBW", "Dam Break Warning" },
        { "DEW", "Contagious Disease Warning" }, { "DMO", "Practice/Demo Warning" }, { "DSW", "Dust Storm Warning" }, { "EAN", "Emergency Action Notification" },
        { "EAT", "Emergency Action Termination" }, { "EQW", "Earthquake Warning" }, { "EVA", "Evacuation Watch" }, { "EVI", "Evacuation Immediate" },
        { "EWW", "Extreme Wind Warning" }, { "FCW", "Food Contamination Warning" }, { "FFA", "Flash Flood Watch" }, { "FFS", "Flash Flood Statement" },
        { "FFW", "Flash Flood Warning" }, { "FLA", "Flood Watch" }, { "FLS", "Flood Statement" }, { "FLW", "Flood Warning" },
        { "FRW", "Fire Warning" }, { "FSW", "Flash Freeze Warning" }, { "FZW", "Freeze Warning" }, { "HLS", "Hurricane Local Statement" },
        { "HMW", "Hazardous Materials Warning" }, { "HUA", "Hurricane Watch" }, { "HUW", "Hurricane Warning" }, { "HWA", "High Wind Watch" },
        { "HWW", "High Wind Warning" }, { "IBW", "Iceberg Warning" }, { "IFW", "Industrial Fire Warning" }, { "LAE", "Local Area Emergency" },
        { "LEW", "Law Enforcement Warning" }, { "LSW", "Land Slide Warning" }, { "MEP", "Missing and Endangered Persons" }, { "NAT", "National Audible Test" },
        { "NIC", "National Information Center" }, { "NMN", "Network Message Notification" }, { "NPT", "National Periodic Test" }, { "NST", "National Silent Test" },
        { "NUW", "Nuclear Power Plant Warning" }, { "POS", "Power Outage Statement" }, { "RHW", "Radiological Hazard Warning" }, { "RMT", "Required Monthly Test" },
        { "RWT", "Required Weekly Test" }, { "SMW", "Special Marine Warning" }, { "SPS", "Special Weather Statement" }, { "SPW", "Shelter in Place Warning" },
        { "SQW", "Snow Squall Warning" }, { "SSA", "Storm Surge Watch" }, { "SSW", "Storm Surge Warning" }, { "SVA", "Severe Thunderstorm Watch" },
        { "SVR", "Severe Thunderstorm Warning" }, { "SVS", "Severe Weather Statement" }, { "TOA", "Tornado Watch" }, { "TOE", "911 Telephone Outage Emergency" },
        { "TOR", "Tornado Warning" }, { "TRA", "Tropical Storm Watch" }, { "TRW", "Tropical Storm Warning" }, { "TSA", "Tsunami Watch" },
        { "TSW", "Tsunami Warning" }, { "TXB", "Transmitter Backup On" }, { "TXF", "Transmitter Carrier Off" }, { "TXO", "Transmitter Carrier On" },
        { "TXP", "Transmitter Primary On" }, { "VOW", "Volcano Warning" }, { "WFA", "Wild Fire Watch" }, { "WFW", "Wild Fire Warning" },
        { "WSA", "Winter Storm Watch" }, { "WSW", "Winter Storm Warning" },
    };
    for (const auto& x : table) if (e == x.code) return x.name;
    return "unknown event";
}

/** "warning", "watch", "statement", "emergency", "test", "administrative" (from the third letter, as the FCC rules do) */
inline const char* eventLevel (std::string_view e) noexcept
{
    if (e == "RWT" || e == "RMT" || e == "NPT" || e == "DMO" || e == "NAT" || e == "NST") return "test";
    if (e == "ADR" || e == "NMN" || e == "NIC" || e.substr (0, 2) == "TX") return "administrative";
    if (e == "EAN" || e == "CAE" || e == "CEM" || e == "LAE" || e == "TOE" || e == "MEP" || e == "BLU" || e == "EVI") return "emergency";
    if (e == "TOR" || e == "SVR") return "warning";
    if (e.size() == 3)
    {
        if (e[2] == 'W') return "warning";
        if (e[2] == 'A') return "watch";
        if (e[2] == 'S') return "statement";
        if (e[2] == 'E') return "emergency";
    }
    return "other";
}

/** FIPS state / SAME marine area code -> name */
inline const char* stateName (int f) noexcept
{
    switch (f)
    {
        case 1: return "Alabama"; case 2: return "Alaska"; case 4: return "Arizona"; case 5: return "Arkansas"; case 6: return "California";
        case 8: return "Colorado"; case 9: return "Connecticut"; case 10: return "Delaware"; case 11: return "District of Columbia";
        case 12: return "Florida"; case 13: return "Georgia"; case 15: return "Hawaii"; case 16: return "Idaho"; case 17: return "Illinois";
        case 18: return "Indiana"; case 19: return "Iowa"; case 20: return "Kansas"; case 21: return "Kentucky"; case 22: return "Louisiana";
        case 23: return "Maine"; case 24: return "Maryland"; case 25: return "Massachusetts"; case 26: return "Michigan"; case 27: return "Minnesota";
        case 28: return "Mississippi"; case 29: return "Missouri"; case 30: return "Montana"; case 31: return "Nebraska"; case 32: return "Nevada";
        case 33: return "New Hampshire"; case 34: return "New Jersey"; case 35: return "New Mexico"; case 36: return "New York";
        case 37: return "North Carolina"; case 38: return "North Dakota"; case 39: return "Ohio"; case 40: return "Oklahoma"; case 41: return "Oregon";
        case 42: return "Pennsylvania"; case 44: return "Rhode Island"; case 45: return "South Carolina"; case 46: return "South Dakota";
        case 47: return "Tennessee"; case 48: return "Texas"; case 49: return "Utah"; case 50: return "Vermont"; case 51: return "Virginia";
        case 53: return "Washington"; case 54: return "West Virginia"; case 55: return "Wisconsin"; case 56: return "Wyoming";
        case 57: return "Eastern North Pacific (marine)"; case 58: return "North Pacific near Alaska (marine)"; case 59: return "Central Pacific (marine)";
        case 60: return "American Samoa"; case 61: return "South Central Pacific (marine)"; case 65: return "Western Pacific (marine)";
        case 66: return "Guam"; case 69: return "Northern Mariana Islands"; case 72: return "Puerto Rico";
        case 73: return "Western North Atlantic (marine)"; case 75: return "Western North Atlantic / Caribbean (marine)"; case 77: return "Gulf of America (marine)";
        case 78: return "U.S. Virgin Islands"; case 91: return "Lake Superior (marine)"; case 92: return "Lake Michigan (marine)";
        case 93: return "Lake Huron (marine)"; case 94: return "Lake St. Clair (marine)"; case 96: return "Lake Erie (marine)";
        case 97: return "Lake Ontario (marine)"; case 98: return "St. Lawrence River (marine)";
        default: return "unknown area";
    }
}
inline const char* stateAbbrev (int f) noexcept
{
    static constexpr const char* a[79] = { "", "AL", "AK", "", "AZ", "AR", "CA", "", "CO", "CT", "DE", "DC", "FL", "GA", "", "HI", "ID", "IL", "IN", "IA",
        "KS", "KY", "LA", "ME", "MD", "MA", "MI", "MN", "MS", "MO", "MT", "NE", "NV", "NH", "NJ", "NM", "NY", "NC", "ND", "OH", "OK", "OR", "PA", "",
        "RI", "SC", "SD", "TN", "TX", "UT", "VT", "VA", "", "WA", "WV", "WI", "WY", "", "", "", "AS", "", "", "", "", "", "GU", "", "", "MP", "", "",
        "PR", "", "", "", "", "", "VI" };
    return f >= 0 && f < 79 ? a[f] : "";
}
inline const char* partName (int p) noexcept
{
    static constexpr const char* n[10] = { "entire area", "northwest", "north", "northeast", "west", "central", "east", "southwest", "south", "southeast" };
    return p >= 0 && p <= 9 ? n[p] : "?";
}

struct AreaCode
{
    std::string code;          // "011001"
    int part = 0, state = 0, county = 0;
    std::string text;          // "District of Columbia, DC" (when a lookup is given) else "Maryland county 031"
};

struct Header
{
    bool valid = false;
    std::string raw, error;
    std::string originator, originatorName, event, eventName, eventLevel, purge, stationId;
    std::vector<AreaCode> areas;
    int purgeMinutes = 0;
    int julianDay = 0, hour = 0, minute = 0;
    double issued = kNaN, expires = kNaN;   // Unix seconds (the year is taken from `now`)
    std::string issuedText;                   // "day 334 (Nov 30) 17:05 UTC"
};

/** a SAME code -> county name lookup ("011001" -> "District of Columbia, DC"); may be empty */
using AreaLookup = std::function<std::string (const std::string& code)>;

inline Header parseHeader (std::string_view text, double now = kNaN, const AreaLookup& lookup = {})
{
    Header h; h.raw = std::string (text);
    auto fail = [&] (const char* why) { h.valid = false; h.error = why; return h; };
    if (text.substr (0, 5) != "ZCZC-") return fail ("does not start with ZCZC-");
    std::vector<std::string> tok; std::string cur;
    for (char c : text.substr (5)) { if (c == '-') { tok.push_back (cur); cur.clear(); } else cur += c; }
    if (! cur.empty()) tok.push_back (cur);
    if (tok.size() < 5) return fail ("too few fields");
    h.originator = tok[0]; h.event = tok[1];
    if (h.originator.size() != 3 || h.event.size() != 3) return fail ("bad originator / event field");
    for (char c : h.originator + h.event) if (! std::isupper ((unsigned char) c)) return fail ("originator / event not letters");
    h.originatorName = originatorName (h.originator); h.eventName = eventName (h.event); h.eventLevel = eventLevel (h.event);
    size_t i = 2; bool gotPurge = false;
    for (; i < tok.size(); ++i)
    {
        std::string code = tok[i];
        const auto plus = code.find ('+');
        if (plus != std::string::npos) { h.purge = code.substr (plus + 1); code = code.substr (0, plus); gotPurge = true; }
        if (code.size() != 6) return fail ("bad location code");
        for (char c : code) if (! std::isdigit ((unsigned char) c)) return fail ("location code not digits");
        AreaCode a; a.code = code; a.part = code[0] - '0'; a.state = std::atoi (code.substr (1, 2).c_str()); a.county = std::atoi (code.substr (3).c_str());
        std::string looked = lookup ? lookup (code) : std::string();
        if (looked.empty() && lookup && a.part != 0) looked = lookup ("0" + code.substr (1));
        char buf[160];
        if (! looked.empty()) a.text = looked;
        else if (a.county == 0) a.text = std::string ("all of ") + stateName (a.state);
        else { std::snprintf (buf, sizeof (buf), "%s county %03d", stateName (a.state), a.county); a.text = buf; }
        if (a.part != 0) a.text = std::string (partName (a.part)) + " " + a.text;
        h.areas.push_back (a);
        if (h.areas.size() > 31) return fail ("more than 31 locations");
        if (gotPurge) { ++i; break; }
    }
    if (! gotPurge || h.purge.size() != 4) return fail ("missing +TTTT purge time");
    for (char c : h.purge) if (! std::isdigit ((unsigned char) c)) return fail ("purge time not digits");
    h.purgeMinutes = std::atoi (h.purge.substr (0, 2).c_str()) * 60 + std::atoi (h.purge.substr (2).c_str());
    if (i >= tok.size()) return fail ("missing issue time");
    const std::string& when = tok[i];
    if (when.size() != 7) return fail ("bad JJJHHMM issue time");
    for (char c : when) if (! std::isdigit ((unsigned char) c)) return fail ("issue time not digits");
    h.julianDay = std::atoi (when.substr (0, 3).c_str()); h.hour = std::atoi (when.substr (3, 2).c_str()); h.minute = std::atoi (when.substr (5, 2).c_str());
    if (h.julianDay < 1 || h.julianDay > 366 || h.hour > 23 || h.minute > 59) return fail ("issue time out of range");
    if (i + 1 >= tok.size()) return fail ("missing station id");
    h.stationId = tok[i + 1];
    if (h.stationId.empty() || h.stationId.size() > 8) return fail ("bad station id");
    // issue time: day-of-year in the year of `now` (or the previous year if that would be > 2 days in the future)
    const double ref = isNum (now) ? now : nowUnix();
    int y, mo, d; civilFromDays ((int64_t) std::floor (ref / 86400.0), y, mo, d);
    for (int k = 0; k < 2; ++k)
    {
        const double t = unixFromUtc (y - k, 1, 1) + (h.julianDay - 1) * 86400.0 + h.hour * 3600.0 + h.minute * 60.0;
        if (t <= ref + 2 * 86400.0 || k == 1) { h.issued = t; break; }
    }
    h.expires = h.issued + h.purgeMinutes * 60.0;
    int iy, im, id; civilFromDays ((int64_t) std::floor (h.issued / 86400.0), iy, im, id);
    static constexpr const char* mon[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    char buf[96]; std::snprintf (buf, sizeof (buf), "day %03d (%s %d) %02d:%02d UTC", h.julianDay, mon[(im - 1) % 12], id, h.hour, h.minute);
    h.issuedText = buf;
    h.valid = true;
    return h;
}

/** build a header string (for tests / for display) */
inline std::string makeHeader (const std::string& org, const std::string& ev, const std::vector<std::string>& areas, const std::string& purge,
                               const std::string& jjjhhmm, const std::string& station)
{
    std::string s = "ZCZC-" + org + "-" + ev + "-";
    for (size_t i = 0; i < areas.size(); ++i) s += areas[i] + (i + 1 < areas.size() ? "-" : "");
    return s + "+" + purge + "-" + jjjhhmm + "-" + station + "-";
}

//==============================================================================
/** AFSK demodulator + bit clock + byte framing -> bursts of text */
class Demodulator
{
public:
    struct Burst { std::string text; double time = 0; double quality = 0; };

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        N = std::max (8, (int) std::lround (fs / kBaud));
        ring.assign ((size_t) N * 5, 0.0f);
        dm = 2 * kPi * kMarkHz / fs; ds = 2 * kPi * kSpaceHz / fs;
        reset();
    }
    void reset()
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        pos = 0; sMi = sMq = sSi = sSq = sP = 0; pm = ps = 0;
        phase = 0; lastSign = 0; sync = 0; mode = Mode::Hunt; text.clear(); bitCount = 0; byteReg = 0; sinceRecalc = 0; samples = 0;
        qualAcc = 0; qualN = 0;
    }
    double sampleRate() const noexcept { return fs; }
    /** carrier presence of the last processed sample: (mark+space energy) / total energy, 0..~0.5 */
    double presence() const noexcept { return pres; }

    /** feed samples; finished bursts are appended to `out` */
    void process (const float* x, int n, std::vector<Burst>& out)
    {
        if (ring.empty()) return;
        const double inc = kBaud / fs;
        for (int k = 0; k < n; ++k)
        {
            const float v = std::isfinite (x[k]) ? x[k] : 0.0f;
            ++samples;
            // mixers (phase kept bounded)
            const float mi = (float) (v * std::cos (pm)), mq = (float) (v * std::sin (pm));
            const float si = (float) (v * std::cos (ps)), sq = (float) (v * std::sin (ps));
            pm += dm; if (pm > 2 * kPi) pm -= 2 * kPi;
            ps += ds; if (ps > 2 * kPi) ps -= 2 * kPi;
            // moving sums over one bit: ring holds 5 values per sample
            float* slot = &ring[(size_t) pos * 5];
            sMi += mi - slot[0]; sMq += mq - slot[1]; sSi += si - slot[2]; sSq += sq - slot[3]; sP += (double) v * v - slot[4];
            slot[0] = mi; slot[1] = mq; slot[2] = si; slot[3] = sq; slot[4] = v * v;
            if (++pos >= N) pos = 0;
            if (++sinceRecalc >= N * 4096) recalc();
            const double em = sMi * sMi + sMq * sMq, es = sSi * sSi + sSq * sSq;
            const double tot = std::max (1e-12, sP * N);
            pres = (em + es) / tot;
            const double dval = em - es;
            const int sign = dval > 0 ? 1 : -1;
            const bool carrier = pres > 0.06;
            // DPLL: transitions belong at phase 0.5 (the window straddles the bit edge), samples at the wrap
            if (sign != lastSign && lastSign != 0 && carrier)
            {
                const double e = phase - 0.5;
                phase -= (mode == Mode::Hunt ? 0.4 : 0.2) * e;
            }
            lastSign = sign;
            phase += inc;
            if (phase >= 1.0)
            {
                phase -= 1.0;
                const double q = std::abs (dval) / std::max (1e-12, em + es);
                onBit (sign > 0 ? 1 : 0, carrier, q, out);
            }
        }
    }

private:
    enum class Mode { Hunt, Preamble, Text };
    void recalc()
    {
        sinceRecalc = 0; sMi = sMq = sSi = sSq = sP = 0;
        for (int i = 0; i < N; ++i)
        {
            const float* s = &ring[(size_t) i * 5];
            sMi += s[0]; sMq += s[1]; sSi += s[2]; sSq += s[3]; sP += s[4];
        }
    }
    void onBit (int bit, bool carrier, double q, std::vector<Burst>& out)
    {
        sync = (uint16_t) ((sync >> 1) | (bit << 15));
        if (mode == Mode::Hunt)
        {
            if (carrier && sync == 0xABAB) { mode = Mode::Preamble; preambleBytes = 0; bitCount = 0; byteReg = 0; text.clear(); qualAcc = 0; qualN = 0; }
            return;
        }
        byteReg = (uint8_t) ((byteReg >> 1) | (bit << 7));
        qualAcc += q; ++qualN;
        if (++bitCount < 8) return;
        bitCount = 0;
        const uint8_t b = byteReg;
        if (mode == Mode::Preamble)
        {
            if (b == 0xAB) { if (++preambleBytes > 40) mode = Mode::Hunt; return; }
            if (b == 'Z' || b == 'N') { mode = Mode::Text; text.assign (1, (char) b); return; }
            mode = Mode::Hunt; return;
        }
        // text
        const bool printable = b >= 0x20 && b < 0x7f;
        if (printable) text += (char) b;
        auto finish = [&] (bool ok)
        {
            if (ok && text.size() >= 4)
                out.push_back ({ text, (double) samples / fs, qualN > 0 ? qualAcc / qualN : 0.0 });
            mode = Mode::Hunt; text.clear(); preambleBytes = 0;
        };
        if (text.size() == 4 && text != "ZCZC" && text != "NNNN") { finish (false); return; }
        if (text == "NNNN") { finish (true); return; }
        if (! printable || ! carrier) { finish (text.size() > 20); return; }
        const auto plus = text.find ('+');
        if (plus != std::string::npos && text.size() >= plus + 1 + 22) { finish (true); return; }
        if (text.size() > 268) finish (false);
    }

    double fs = 48000, dm = 0, ds = 0, pm = 0, ps = 0;
    int N = 92, pos = 0, sinceRecalc = 0;
    std::vector<float> ring;
    double sMi = 0, sMq = 0, sSi = 0, sSq = 0, sP = 0, pres = 0;
    double phase = 0; int lastSign = 0;
    uint16_t sync = 0; uint8_t byteReg = 0; int bitCount = 0, preambleBytes = 0;
    Mode mode = Mode::Hunt;
    std::string text;
    double qualAcc = 0; int qualN = 0;
    int64_t samples = 0;
};

//==============================================================================
/** 1050 Hz warning-alarm tone detector: Goertzel over 50 ms blocks, tone fraction of the block's power */
class AlarmToneDetector
{
public:
    void prepare (double sampleRate)
    {
        fs = sampleRate; block = std::max (64, (int) std::lround (fs * 0.05));
        coeff = 2 * std::cos (2 * kPi * kAlarmHz / fs);
        reset();
    }
    void reset() { s1 = s2 = 0; energy = 0; count = 0; run = 0; active = false; samples = 0; startTime = 0; lastFraction = 0; levelDb = -120; }
    bool isActive() const noexcept { return active; }
    double activeSeconds() const noexcept { return active ? (double) samples / fs - startTime : 0.0; }
    double fraction() const noexcept { return lastFraction; }
    double toneLevelDb() const noexcept { return levelDb; }

    struct Tone { double start = 0, duration = 0, levelDb = -120; };
    /** feed samples; finished tones of at least minSeconds are appended to `out` */
    void process (const float* x, int n, std::vector<Tone>& out, double minSeconds = 1.0)
    {
        for (int k = 0; k < n; ++k)
        {
            const double v = std::isfinite (x[k]) ? x[k] : 0.0;
            const double s0 = v + coeff * s1 - s2; s2 = s1; s1 = s0;
            energy += v * v; ++samples;
            if (++count < block) continue;
            const double p = s1 * s1 + s2 * s2 - coeff * s1 * s2;   // |X|^2
            const double frac = energy > 1e-12 ? 2.0 * p / ((double) block * energy) : 0.0;
            const double rms = std::sqrt (energy / block);
            lastFraction = frac;
            const bool on = frac > 0.6 && rms > 0.003;
            const double now = (double) samples / fs;
            if (on)
            {
                if (++run == 2 && ! active) { active = true; startTime = now - 2 * block / fs; }
                if (active) levelDb = 20 * std::log10 (std::max (1e-9, rms * std::sqrt (2.0)));
            }
            else
            {
                if (active)
                {
                    const double dur = now - block / fs - startTime;
                    if (dur >= minSeconds) out.push_back ({ startTime, dur, levelDb });
                }
                active = false; run = 0;
            }
            s1 = s2 = 0; energy = 0; count = 0;
        }
    }

private:
    double fs = 48000, coeff = 0, s1 = 0, s2 = 0, energy = 0, startTime = 0, lastFraction = 0, levelDb = -120;
    int block = 2400, count = 0, run = 0;
    int64_t samples = 0;
    bool active = false;
};

//==============================================================================
struct Event
{
    enum class Kind { Header, EndOfMessage, AlarmTone };
    Kind kind = Kind::Header;
    double streamTime = 0;            // seconds of decoded audio since the decoder was prepared
    double wallTime = kNaN;           // Unix seconds when it was decoded (filled by the owner)
    Header header;                    // Kind::Header
    int bursts = 0;                   // how many of the three bursts were heard
    std::vector<std::string> burstTexts;
    double quality = 0;               // mean bit decision margin 0..1
    double toneSeconds = 0, toneLevelDb = -120;   // Kind::AlarmTone
    std::string summary() const
    {
        char buf[256];
        if (kind == Kind::AlarmTone) { std::snprintf (buf, sizeof (buf), "1050 Hz warning alarm tone, %.1f s at %.1f dBFS", toneSeconds, toneLevelDb); return buf; }
        if (kind == Kind::EndOfMessage) { std::snprintf (buf, sizeof (buf), "NNNN end of message (%d/3 bursts)", bursts); return buf; }
        if (! header.valid) return "undecodable SAME header: " + header.raw + " (" + header.error + ")";
        std::string s = header.eventName + " (" + header.event + ") from " + header.originatorName + ", " + header.stationId + "; ";
        for (size_t i = 0; i < header.areas.size(); ++i) s += (i ? "; " : "") + header.areas[i].text;
        std::snprintf (buf, sizeof (buf), "; issued %s, valid %d h %02d min", header.issuedText.c_str(), header.purgeMinutes / 60, header.purgeMinutes % 60);
        return s + buf;
    }
};

/** per-character majority vote over up to three bursts */
inline std::string majorityVote (const std::vector<std::string>& b)
{
    if (b.empty()) return {};
    if (b.size() == 1) return b[0];
    size_t len = 0;
    for (const auto& s : b) len = std::max (len, s.size());
    // length: the most common length
    std::vector<size_t> lens; for (const auto& s : b) lens.push_back (s.size());
    for (size_t i = 0; i < lens.size(); ++i) { int c = 0; for (auto l : lens) c += l == lens[i]; if (c * 2 > (int) lens.size()) { len = lens[i]; break; } }
    std::string out; out.reserve (len);
    for (size_t i = 0; i < len; ++i)
    {
        char best = 0; int bestCount = 0;
        for (const auto& s : b)
        {
            if (i >= s.size()) continue;
            int c = 0; for (const auto& t : b) c += i < t.size() && t[i] == s[i];
            if (c > bestCount) { bestCount = c; best = s[i]; }
        }
        out += best ? best : '?';
    }
    return out;
}

/** the whole receiver: demodulator + burst grouping + vote + parse, and the alarm tone detector */
class Decoder
{
public:
    void prepare (double sampleRate) { demod.prepare (sampleRate); tone.prepare (sampleRate); fs = sampleRate; reset(); }
    void reset() { demod.reset(); tone.reset(); group.clear(); groupEom = false; lastBurst = -100; samples = 0; bursts.clear(); tones.clear(); }
    double sampleRate() const noexcept { return fs; }
    void setLookup (AreaLookup l) { lookup = std::move (l); }
    void setClock (std::function<double()> wallClock) { clock = std::move (wallClock); }
    bool alarmActive() const noexcept { return tone.isActive(); }
    double alarmSeconds() const noexcept { return tone.activeSeconds(); }
    double carrierPresence() const noexcept { return demod.presence(); }

    /** feed mono audio; finished events are appended to `out` */
    void process (const float* x, int n, std::vector<Event>& out)
    {
        if (n <= 0) return;
        bursts.clear(); tones.clear();
        demod.process (x, n, bursts);
        tone.process (x, n, tones);
        samples += n;
        const double now = (double) samples / fs;
        for (auto& b : bursts)
        {
            const bool eom = b.text.rfind ("NNNN", 0) == 0;
            if (! group.empty() && (eom != groupEom || b.time - lastBurst > 4.5)) flush (out);
            group.push_back (b); groupEom = eom; lastBurst = b.time;
            if (group.size() >= 3) flush (out);
        }
        if (! group.empty() && now - lastBurst > 3.5) flush (out);
        for (auto& t : tones)
        {
            Event e; e.kind = Event::Kind::AlarmTone; e.streamTime = t.start; e.toneSeconds = t.duration; e.toneLevelDb = t.levelDb;
            e.wallTime = clock ? clock() : nowUnix();
            out.push_back (std::move (e));
        }
    }

private:
    void flush (std::vector<Event>& out)
    {
        if (group.empty()) return;
        Event e; e.kind = groupEom ? Event::Kind::EndOfMessage : Event::Kind::Header;
        e.streamTime = group.front().time; e.bursts = (int) group.size();
        double q = 0; for (auto& b : group) { e.burstTexts.push_back (b.text); q += b.quality; }
        e.quality = q / (double) group.size();
        e.wallTime = clock ? clock() : nowUnix();
        if (! groupEom)
        {
            std::string voted = majorityVote (e.burstTexts);
            e.header = parseHeader (voted, e.wallTime, lookup);
            if (! e.header.valid)     // a vote can fail where one clean burst parses
                for (auto& t : e.burstTexts) { auto h = parseHeader (t, e.wallTime, lookup); if (h.valid) { e.header = h; break; } }
        }
        out.push_back (std::move (e));
        group.clear();
    }
    Demodulator demod; AlarmToneDetector tone;
    std::vector<Demodulator::Burst> bursts, group;
    std::vector<AlarmToneDetector::Tone> tones;
    bool groupEom = false;
    double lastBurst = -100, fs = 48000;
    int64_t samples = 0;
    AreaLookup lookup;
    std::function<double()> clock;
};

//==============================================================================
/** synthesise a SAME transmission (tests / a "test tone" button): 3 bursts of preamble + text, 1 s gaps */
inline std::vector<float> synthesise (const std::string& text, double fs, int repeats = 3, double amp = 0.5, double baudScale = 1.0,
                                      double startPhase = 0.0, double gapSeconds = 1.0)
{
    std::vector<uint8_t> bytes (16, 0xAB);
    for (char c : text) bytes.push_back ((uint8_t) c);
    std::vector<float> out;
    double ph = startPhase;
    const double baud = kBaud * baudScale;
    for (int r = 0; r < repeats; ++r)
    {
        const size_t nbits = bytes.size() * 8;
        const size_t ns = (size_t) std::ceil ((double) nbits / baud * fs);
        for (size_t i = 0; i < ns; ++i)
        {
            const size_t bi = std::min (nbits - 1, (size_t) ((double) i / fs * baud));
            const int bit = (bytes[bi / 8] >> (bi % 8)) & 1;
            ph += 2 * kPi * (bit ? kMarkHz : kSpaceHz) / fs;
            out.push_back ((float) (amp * std::sin (ph)));
        }
        out.insert (out.end(), (size_t) (gapSeconds * fs), 0.0f);
    }
    return out;
}
} // namespace ns::weather::same
