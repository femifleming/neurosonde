// Neurosonde weather — a place on Earth, and geocoding by name with Open-Meteo's free geocoding API
// (https://geocoding-api.open-meteo.com/v1/search, data from GeoNames, CC BY 4.0).
#pragma once
#include "Net.h"
#include <cmath>
#include <string>
#include <vector>

namespace ns::weather
{
struct Location
{
    std::string name;          // "Washington"
    std::string admin1;        // "District of Columbia"
    std::string admin2;        // county / district, when known
    std::string country;       // "United States"
    std::string countryCode;   // "US"
    std::string timezone;      // "America/New_York"
    double lat = kNaN, lon = kNaN, elevation = kNaN;   // degrees, degrees, metres
    int64_t population = 0;
    int64_t geonameId = 0;

    bool valid() const noexcept { return isNum (lat) && isNum (lon) && std::abs (lat) <= 90 && std::abs (lon) <= 180; }
    /** inside the NWS's coverage: the US and its territories (by country code, else by a coarse box) */
    bool isUS() const noexcept
    {
        static constexpr const char* codes[] = { "US", "PR", "GU", "VI", "AS", "MP", "UM" };
        if (! countryCode.empty()) { for (auto c : codes) if (countryCode == c) return true; return false; }
        if (! valid()) return false;
        return (lat > 18 && lat < 72 && (lon < -66 || lon > 172)) || (lat > 13 && lat < 21 && lon > 144 && lon < 146);
    }
    std::string displayName() const
    {
        std::string s = name.empty() ? "unnamed place" : name;
        if (! admin1.empty() && admin1 != name) s += ", " + admin1;
        if (! country.empty()) s += ", " + (countryCode == "US" ? std::string ("USA") : country);
        return s;
    }
    std::string coordinates() const
    {
        char buf[96];
        std::snprintf (buf, sizeof (buf), "%.4f° %c, %.4f° %c%s", std::abs (lat), lat >= 0 ? 'N' : 'S', std::abs (lon), lon >= 0 ? 'E' : 'W',
                       isNum (elevation) ? (", " + std::to_string ((int) std::lround (elevation)) + " m").c_str() : "");
        return buf;
    }
    /** a short, filesystem-safe key for cache folders ("38.8951_-77.0364") */
    std::string key() const
    {
        char buf[64]; std::snprintf (buf, sizeof (buf), "%.4f_%.4f", lat, lon);
        return buf;
    }

    juce::var toVar() const
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", juce::String (name)); o->setProperty ("admin1", juce::String (admin1)); o->setProperty ("admin2", juce::String (admin2));
        o->setProperty ("country", juce::String (country)); o->setProperty ("countryCode", juce::String (countryCode));
        o->setProperty ("timezone", juce::String (timezone));
        if (isNum (lat)) o->setProperty ("lat", lat);
        if (isNum (lon)) o->setProperty ("lon", lon);
        if (isNum (elevation)) o->setProperty ("elevation", elevation);
        if (population > 0) o->setProperty ("population", (juce::int64) population);
        if (geonameId > 0) o->setProperty ("geonameId", (juce::int64) geonameId);
        return juce::var (o);
    }
    static Location fromVar (const juce::var& v)
    {
        Location l;
        l.name = net::str (net::at (v, "name")); l.admin1 = net::str (net::at (v, "admin1")); l.admin2 = net::str (net::at (v, "admin2"));
        l.country = net::str (net::at (v, "country")); l.countryCode = net::str (net::at (v, "countryCode"));
        l.timezone = net::str (net::at (v, "timezone"));
        l.lat = net::num (net::at (v, "lat")); l.lon = net::num (net::at (v, "lon")); l.elevation = net::num (net::at (v, "elevation"));
        const double p = net::num (net::at (v, "population")), g = net::num (net::at (v, "geonameId"));
        l.population = isNum (p) ? (int64_t) p : 0; l.geonameId = isNum (g) ? (int64_t) g : 0;
        if (! l.valid()) { l.lat = kNaN; l.lon = kNaN; }
        return l;
    }
    bool sameplace (const Location& o) const noexcept { return std::abs (lat - o.lat) < 1e-4 && std::abs (lon - o.lon) < 1e-4; }
};

/** the default location (and the saved test fixtures): Washington, DC */
inline Location defaultLocation()
{
    Location l;
    l.name = "Washington"; l.admin1 = "District of Columbia"; l.country = "United States"; l.countryCode = "US";
    l.timezone = "America/New_York"; l.lat = 38.8951; l.lon = -77.0364; l.elevation = 7;
    return l;
}

/** great-circle distance, km, and initial bearing, degrees */
inline double distanceKm (double lat1, double lon1, double lat2, double lon2) noexcept
{
    const double r = kPi / 180, dl = (lat2 - lat1) * r, dn = (lon2 - lon1) * r;
    const double a = std::sin (dl / 2) * std::sin (dl / 2) + std::cos (lat1 * r) * std::cos (lat2 * r) * std::sin (dn / 2) * std::sin (dn / 2);
    return 6371.0088 * 2 * std::atan2 (std::sqrt (a), std::sqrt (std::max (0.0, 1 - a)));
}
inline double bearingDeg (double lat1, double lon1, double lat2, double lon2) noexcept
{
    const double r = kPi / 180;
    const double y = std::sin ((lon2 - lon1) * r) * std::cos (lat2 * r);
    const double x = std::cos (lat1 * r) * std::sin (lat2 * r) - std::sin (lat1 * r) * std::cos (lat2 * r) * std::cos ((lon2 - lon1) * r);
    double b = std::atan2 (y, x) / r; if (b < 0) b += 360;
    return b;
}

inline juce::String geocodingUrl (const std::string& query, int count = 10, const char* language = "en")
{
    return "https://geocoding-api.open-meteo.com/v1/search?name=" + juce::URL::addEscapeChars (juce::String::fromUTF8 (query.c_str()), true)
         + "&count=" + juce::String (juce::jlimit (1, 100, count)) + "&language=" + language + "&format=json";
}

/** parse a geocoding response ({"results": [...]}; no results -> empty) */
inline std::vector<Location> parseGeocoding (const std::string& json)
{
    std::vector<Location> out;
    const auto v = net::parseJson (json);
    const auto& res = net::at (v, "results");
    if (! res.isArray()) return out;
    for (int i = 0; i < res.size(); ++i)
    {
        const auto& r = res[i];
        Location l;
        l.name = net::str (net::at (r, "name")); l.admin1 = net::str (net::at (r, "admin1")); l.admin2 = net::str (net::at (r, "admin2"));
        l.country = net::str (net::at (r, "country")); l.countryCode = net::str (net::at (r, "country_code"));
        l.timezone = net::str (net::at (r, "timezone"));
        l.lat = net::num (net::at (r, "latitude")); l.lon = net::num (net::at (r, "longitude")); l.elevation = net::num (net::at (r, "elevation"));
        const double p = net::num (net::at (r, "population")), g = net::num (net::at (r, "id"));
        l.population = isNum (p) ? (int64_t) p : 0; l.geonameId = isNum (g) ? (int64_t) g : 0;
        if (l.valid()) out.push_back (std::move (l));
    }
    return out;
}

/** blocking: look a place up by name (call on a background thread). "lat,lon" is accepted as coordinates. */
inline std::vector<Location> geocode (const std::string& query, std::string* error = nullptr, int count = 10, net::Cancel* cancel = nullptr)
{
    double a = 0, b = 0; char extra = 0;
    if (std::sscanf (query.c_str(), "%lf , %lf %c", &a, &b, &extra) == 2 && std::abs (a) <= 90 && std::abs (b) <= 180)
    {
        Location l; l.lat = a; l.lon = b;
        char buf[64]; std::snprintf (buf, sizeof (buf), "%.4f, %.4f", a, b); l.name = buf;
        return { l };
    }
    const auto r = net::get (geocodingUrl (query, count), "application/json", cancel, 8000, 20);
    if (! r.ok()) { if (error) *error = r.error; return {}; }
    auto out = parseGeocoding (r.body);
    if (error) *error = out.empty() ? "no place called \"" + query + "\" found" : std::string();
    return out;
}
} // namespace ns::weather
