// A small stand-in for the parts of JUCE that Neurosonde's radio and weather code use (~/neural-instrument
// Source/radio, Source/weather), so those files compile on the tablet nearly unchanged (tools/sync_ns_radio.sh
// copies them and only rewrites the include lines). Not JUCE: just enough of its API, built on the C++ library,
// POSIX sockets and, for HTTP(S), a bridge the host installs (Android: Java's TLS 1.2 + bundled roots, because the
// tablet's native side has no TLS; host tests: curl). Everything here is for non-realtime threads unless noted.
#pragma once
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <fcntl.h>
#include <netdb.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <netinet/tcp.h>

// Tafel's thread priorities (jni/core/Module.h): every network / decoder / scan thread runs at background priority
// so it can never starve the audio threads. NsNet.cpp has a weak fallback for builds without the core's definition.
namespace tf { void threadBackground(); }
namespace ns
{
/** std::thread that lowers its own priority first: the synced desktop sources use it for every thread they start
    (tools/sync_ns_radio.sh rewrites their std::thread to ns::BgThread) */
struct BgThread : std::thread
{
    BgThread() noexcept = default;
    template <typename Fn, typename = typename std::enable_if<! std::is_same<typename std::decay<Fn>::type, BgThread>::value>::type>
    explicit BgThread (Fn&& fn) : std::thread ([g = std::forward<Fn> (fn)]() mutable { tf::threadBackground(); g(); }) {}
    BgThread (BgThread&&) noexcept = default;
    BgThread& operator= (BgThread&&) noexcept = default;
};
}
#include <unistd.h>

#ifndef MSG_NOSIGNAL
 #define MSG_NOSIGNAL 0
#endif
#define JUCE_ANDROID_SHIM 1

namespace juce
{
using int64 = long long;
using uint64 = unsigned long long;
using uint32 = uint32_t;
using uint8 = uint8_t;
template <typename... T> inline void ignoreUnused (const T&...) noexcept {}
template <typename T> inline T jlimit (T lo, T hi, T v) noexcept { return v < lo ? lo : (hi < v ? hi : v); }
template <typename T> inline T jmin (T a, T b) noexcept { return a < b ? a : b; }
template <typename T> inline T jmax (T a, T b) noexcept { return a < b ? b : a; }
inline int roundToInt (double v) noexcept { return (int) std::lround (v); }
template <typename T> struct MathConstants { static constexpr T pi = (T) 3.141592653589793238, twoPi = (T) 6.283185307179586477; };

//==============================================================================
class String
{
public:
    std::string s;
    String() = default;
    String (const char* c) : s (c != nullptr ? c : "") {}
    String (const char* c, size_t n) : s (c, n) {}
    String (const std::string& x) : s (x) {}
    String (std::string&& x) : s (std::move (x)) {}
    explicit String (int v) : s (std::to_string (v)) {}
    explicit String (unsigned v) : s (std::to_string (v)) {}
    explicit String (long v) : s (std::to_string (v)) {}
    explicit String (unsigned long v) : s (std::to_string (v)) {}
    explicit String (long long v) : s (std::to_string (v)) {}
    explicit String (unsigned long long v) : s (std::to_string (v)) {}
    explicit String (double v) : s (shortest (v)) {}
    explicit String (float v) : s (shortest (v)) {}
    String (double v, int dp) { char b[64]; std::snprintf (b, sizeof b, "%.*f", std::max (0, dp), v); s = b; }
    String (float v, int dp) : String ((double) v, dp) {}

    static String fromUTF8 (const char* c, int len = -1) { if (c == nullptr) return {}; return len < 0 ? String (c) : String (c, (size_t) len); }
    static String charToString (char c) { return String (std::string (1, c)); }
    static String toHexString (long long v) { char b[32]; std::snprintf (b, sizeof b, "%llx", v); return b; }
    static String repeatedString (const String& r, int n) { std::string o; for (int i = 0; i < n; ++i) o += r.s; return o; }

    const std::string& toStdString() const noexcept { return s; }
    const char* toRawUTF8() const noexcept { return s.c_str(); }
    const char* getCharPointer() const noexcept { return s.c_str(); }
    bool isEmpty() const noexcept { return s.empty(); }
    bool isNotEmpty() const noexcept { return ! s.empty(); }
    int length() const noexcept { return (int) s.size(); }
    char operator[] (int i) const noexcept { return i >= 0 && i < (int) s.size() ? s[(size_t) i] : 0; }
    char getLastCharacter() const noexcept { return s.empty() ? 0 : s.back(); }

    String trim() const { size_t a = 0, b = s.size(); while (a < b && std::isspace ((unsigned char) s[a])) ++a; while (b > a && std::isspace ((unsigned char) s[b - 1])) --b; return s.substr (a, b - a); }
    String trimCharactersAtStart (const String& chars) const { size_t a = 0; while (a < s.size() && chars.s.find (s[a]) != std::string::npos) ++a; return s.substr (a); }
    String trimCharactersAtEnd (const String& chars) const { size_t b = s.size(); while (b > 0 && chars.s.find (s[b - 1]) != std::string::npos) --b; return s.substr (0, b); }
    String trimStart() const { size_t a = 0; while (a < s.size() && std::isspace ((unsigned char) s[a])) ++a; return s.substr (a); }
    String trimEnd() const { size_t b = s.size(); while (b > 0 && std::isspace ((unsigned char) s[b - 1])) --b; return s.substr (0, b); }
    String toLowerCase() const { std::string o = s; for (auto& c : o) c = (char) std::tolower ((unsigned char) c); return o; }
    String toUpperCase() const { std::string o = s; for (auto& c : o) c = (char) std::toupper ((unsigned char) c); return o; }
    String replace (const String& a, const String& b, bool ignoreCase = false) const
    {
        if (a.s.empty()) return *this;
        std::string o; size_t p = 0;
        const std::string hay = ignoreCase ? toLowerCase().s : s, nee = ignoreCase ? a.toLowerCase().s : a.s;
        for (;;) { size_t q = hay.find (nee, p); if (q == std::string::npos) { o += s.substr (p); break; } o += s.substr (p, q - p); o += b.s; p = q + a.s.size(); }
        return o;
    }
    String replaceCharacter (char a, char b) const { std::string o = s; for (auto& c : o) if (c == a) c = b; return o; }
    String removeCharacters (const String& chars) const { std::string o; for (char c : s) if (chars.s.find (c) == std::string::npos) o += c; return o; }
    String retainCharacters (const String& chars) const { std::string o; for (char c : s) if (chars.s.find (c) != std::string::npos) o += c; return o; }
    bool contains (const String& x) const { return s.find (x.s) != std::string::npos; }
    bool containsChar (char c) const { return s.find (c) != std::string::npos; }
    bool containsIgnoreCase (const String& x) const { return toLowerCase().s.find (x.toLowerCase().s) != std::string::npos; }
    bool containsAnyOf (const String& chars) const { return s.find_first_of (chars.s) != std::string::npos; }
    bool equalsIgnoreCase (const String& x) const { return toLowerCase().s == x.toLowerCase().s; }
    int compareIgnoreCase (const String& x) const { return toLowerCase().s.compare (x.toLowerCase().s); }
    int compareNatural (const String& x, bool = false) const { return compareIgnoreCase (x); }
    bool startsWith (const String& x) const { return s.compare (0, x.s.size(), x.s) == 0 && s.size() >= x.s.size(); }
    bool startsWithIgnoreCase (const String& x) const { return toLowerCase().startsWith (x.toLowerCase()); }
    bool endsWith (const String& x) const { return s.size() >= x.s.size() && s.compare (s.size() - x.s.size(), x.s.size(), x.s) == 0; }
    bool endsWithIgnoreCase (const String& x) const { return toLowerCase().endsWith (x.toLowerCase()); }
    int indexOf (const String& x) const { const size_t p = s.find (x.s); return p == std::string::npos ? -1 : (int) p; }
    int indexOf (int start, const String& x) const { const size_t p = s.find (x.s, (size_t) std::max (0, start)); return p == std::string::npos ? -1 : (int) p; }
    int indexOfChar (char c) const { const size_t p = s.find (c); return p == std::string::npos ? -1 : (int) p; }
    int indexOfIgnoreCase (const String& x) const { return toLowerCase().indexOf (x.toLowerCase()); }
    int lastIndexOf (const String& x) const { const size_t p = s.rfind (x.s); return p == std::string::npos ? -1 : (int) p; }
    int lastIndexOfChar (char c) const { const size_t p = s.rfind (c); return p == std::string::npos ? -1 : (int) p; }
    String substring (int a) const { a = jlimit (0, length(), a); return s.substr ((size_t) a); }
    String substring (int a, int b) const { a = jlimit (0, length(), a); b = jlimit (a, length(), b); return s.substr ((size_t) a, (size_t) (b - a)); }
    String dropLastCharacters (int n) const { return substring (0, length() - n); }
    String getLastCharacters (int n) const { return substring (length() - n); }
    String upToFirstOccurrenceOf (const String& x, bool include, bool ignoreCase) const
    {
        const int i = ignoreCase ? indexOfIgnoreCase (x) : indexOf (x);
        return i < 0 ? *this : substring (0, include ? i + x.length() : i);
    }
    String upToLastOccurrenceOf (const String& x, bool include, bool ignoreCase) const
    {
        const int i = ignoreCase ? toLowerCase().lastIndexOf (x.toLowerCase()) : lastIndexOf (x);
        return i < 0 ? *this : substring (0, include ? i + x.length() : i);
    }
    String fromFirstOccurrenceOf (const String& x, bool include, bool ignoreCase) const
    {
        const int i = ignoreCase ? indexOfIgnoreCase (x) : indexOf (x);
        return i < 0 ? String() : substring (include ? i : i + x.length());
    }
    String fromLastOccurrenceOf (const String& x, bool include, bool ignoreCase) const
    {
        const int i = ignoreCase ? toLowerCase().lastIndexOf (x.toLowerCase()) : lastIndexOf (x);
        return i < 0 ? *this : substring (include ? i : i + x.length());
    }
    String paddedLeft (char pad, int len) const { return length() >= len ? *this : String (std::string ((size_t) (len - length()), pad) + s); }
    String paddedRight (char pad, int len) const { return length() >= len ? *this : String (s + std::string ((size_t) (len - length()), pad)); }
    String quoted (char q = '"') const { return String (std::string (1, q) + s + std::string (1, q)); }
    String unquoted() const { if (s.size() >= 2 && (s[0] == '"' || s[0] == '\'') && s.back() == s[0]) return s.substr (1, s.size() - 2); return *this; }
    int getIntValue() const { return (int) std::strtol (trim().s.c_str(), nullptr, 10); }
    long long getLargeIntValue() const { return std::strtoll (trim().s.c_str(), nullptr, 10); }
    double getDoubleValue() const { return std::strtod (trim().s.c_str(), nullptr); }
    float getFloatValue() const { return (float) getDoubleValue(); }
    int getHexValue32() const { return (int) std::strtoul (s.c_str(), nullptr, 16); }
    bool containsOnly (const String& chars) const { for (char c : s) if (chars.s.find (c) == std::string::npos) return false; return true; }

    String& operator+= (const String& x) { s += x.s; return *this; }
    String& operator+= (const char* x) { s += x != nullptr ? x : ""; return *this; }
    String& operator+= (const std::string& x) { s += x; return *this; }
    String& operator+= (char c) { s += c; return *this; }
    String& operator<< (const String& x) { s += x.s; return *this; }
    String& operator<< (const char* x) { s += x != nullptr ? x : ""; return *this; }
    String& operator<< (const std::string& x) { s += x; return *this; }
    String& operator<< (char c) { s += c; return *this; }
    String& operator<< (int v) { s += std::to_string (v); return *this; }
    String& operator<< (long long v) { s += std::to_string (v); return *this; }
    String& operator<< (double v) { s += shortest (v); return *this; }
    bool operator== (const String& x) const noexcept { return s == x.s; }
    bool operator!= (const String& x) const noexcept { return s != x.s; }
    bool operator== (const char* x) const noexcept { return s == (x != nullptr ? x : ""); }
    bool operator!= (const char* x) const noexcept { return ! (*this == x); }
    bool operator< (const String& x) const noexcept { return s < x.s; }
    explicit operator std::string() const { return s; }

    static std::string shortest (double v)
    {
        if (std::isnan (v)) return "nan";
        if (std::isinf (v)) return v > 0 ? "inf" : "-inf";
        if (v == std::floor (v) && std::fabs (v) < 1e15) { char b[32]; std::snprintf (b, sizeof b, "%.1f", v); return b; }
        for (int p = 6; p <= 17; ++p) { char b[48]; std::snprintf (b, sizeof b, "%.*g", p, v); if (std::strtod (b, nullptr) == v) return b; }
        char b[48]; std::snprintf (b, sizeof b, "%.17g", v); return b;
    }
};
inline String operator+ (const String& a, const String& b) { return String (a.s + b.s); }
inline String operator+ (const String& a, const char* b) { return String (a.s + (b != nullptr ? b : "")); }
inline String operator+ (const char* a, const String& b) { return String ((a != nullptr ? std::string (a) : std::string()) + b.s); }
inline String operator+ (const String& a, const std::string& b) { return String (a.s + b); }
inline String operator+ (const std::string& a, const String& b) { return String (a + b.s); }
inline String operator+ (const String& a, char b) { return String (a.s + b); }
inline String operator+ (char a, const String& b) { return String (std::string (1, a) + b.s); }
inline bool operator== (const char* a, const String& b) { return b == a; }
inline bool operator== (const std::string& a, const String& b) { return a == b.s; }
inline bool operator== (const String& a, const std::string& b) { return a.s == b; }
inline bool operator!= (const std::string& a, const String& b) { return a != b.s; }
inline bool operator!= (const String& a, const std::string& b) { return a.s != b; }

class StringArray
{
public:
    std::vector<String> strings;
    StringArray() = default;
    StringArray (std::initializer_list<const char*> l) { for (auto* c : l) strings.emplace_back (c); }
    int size() const noexcept { return (int) strings.size(); }
    bool isEmpty() const noexcept { return strings.empty(); }
    const String& operator[] (int i) const { static const String none; return i >= 0 && i < size() ? strings[(size_t) i] : none; }
    String& getReference (int i) { return strings[(size_t) i]; }
    void add (const String& x) { strings.push_back (x); }
    bool addIfNotAlreadyThere (const String& x) { if (contains (x)) return false; add (x); return true; }
    bool contains (const String& x) const { return std::find (strings.begin(), strings.end(), x) != strings.end(); }
    int indexOf (const String& x) const { auto it = std::find (strings.begin(), strings.end(), x); return it == strings.end() ? -1 : (int) (it - strings.begin()); }
    void removeString (const String& x) { strings.erase (std::remove (strings.begin(), strings.end(), x), strings.end()); }
    void remove (int i) { if (i >= 0 && i < size()) strings.erase (strings.begin() + i); }
    void clear() { strings.clear(); }
    void sort (bool ignoreCase) { std::sort (strings.begin(), strings.end(), [ignoreCase] (const String& a, const String& b) { return ignoreCase ? a.compareIgnoreCase (b) < 0 : a < b; }); }
    String joinIntoString (const String& sep) const { std::string o; for (size_t i = 0; i < strings.size(); ++i) { if (i) o += sep.s; o += strings[i].s; } return o; }
    int addTokens (const String& text, const String& breakChars, const String& quoteChars)
    {
        int n = 0; std::string cur; char inQuote = 0;
        for (char c : text.s)
        {
            if (inQuote) { if (c == inQuote) inQuote = 0; cur += c; continue; }
            if (quoteChars.s.find (c) != std::string::npos && c != 0) { inQuote = c; cur += c; continue; }
            if (breakChars.s.find (c) != std::string::npos) { add (cur); ++n; cur.clear(); continue; }
            cur += c;
        }
        add (cur); ++n;
        return n;
    }
    std::vector<String>::iterator begin() { return strings.begin(); }
    std::vector<String>::iterator end() { return strings.end(); }
    std::vector<String>::const_iterator begin() const { return strings.begin(); }
    std::vector<String>::const_iterator end() const { return strings.end(); }
};

class StringPairArray
{
public:
    std::map<String, String> m;
    String operator[] (const String& k) const { for (auto& p : m) if (p.first.equalsIgnoreCase (k)) return p.second; return {}; }
    String getValue (const String& k, const String& def) const { for (auto& p : m) if (p.first.equalsIgnoreCase (k)) return p.second; return def; }
    void set (const String& k, const String& v) { m[k] = v; }
    StringArray getAllKeys() const { StringArray a; for (auto& p : m) a.add (p.first); return a; }
    StringArray getAllValues() const { StringArray a; for (auto& p : m) a.add (p.second); return a; }
    int size() const noexcept { return (int) m.size(); }
    void clear() { m.clear(); }
};

class Identifier
{
public:
    String name;
    Identifier() = default;
    Identifier (const char* n) : name (n) {}
    Identifier (const String& n) : name (n) {}
    Identifier (const std::string& n) : name (n) {}
    const String& toString() const noexcept { return name; }
    bool operator== (const Identifier& o) const noexcept { return name == o.name; }
    bool operator!= (const Identifier& o) const noexcept { return name != o.name; }
};

//==============================================================================
template <typename T>
class Array
{
public:
    std::vector<T> v;
    Array() = default;
    Array (std::initializer_list<T> l) : v (l) {}
    int size() const noexcept { return (int) v.size(); }
    bool isEmpty() const noexcept { return v.empty(); }
    void add (const T& x) { v.push_back (x); }
    void addArray (const Array& o) { v.insert (v.end(), o.v.begin(), o.v.end()); }
    T operator[] (int i) const { return i >= 0 && i < size() ? v[(size_t) i] : T(); }
    T& getReference (int i) { return v[(size_t) i]; }
    const T& getReference (int i) const { return v[(size_t) i]; }
    T getFirst() const { return v.empty() ? T() : v.front(); }
    T getLast() const { return v.empty() ? T() : v.back(); }
    void clear() { v.clear(); }
    void remove (int i) { if (i >= 0 && i < size()) v.erase (v.begin() + i); }
    void removeLast() { if (! v.empty()) v.pop_back(); }
    void insert (int i, const T& x) { v.insert (v.begin() + jlimit (0, size(), i), x); }
    bool contains (const T& x) const { return std::find (v.begin(), v.end(), x) != v.end(); }
    typename std::vector<T>::iterator begin() { return v.begin(); }
    typename std::vector<T>::iterator end() { return v.end(); }
    typename std::vector<T>::const_iterator begin() const { return v.begin(); }
    typename std::vector<T>::const_iterator end() const { return v.end(); }
};

class DynamicObject;
class var
{
public:
    enum Type { Void, Bool, Int, Int64, Double, Str, Arr, Obj };
    var() = default;
    var (bool b) : t (Bool), i (b ? 1 : 0) {}
    var (int x) : t (Int), i (x) {}
    var (long x) : t (Int64), i (x) {}
    var (long long x) : t (Int64), i (x) {}
    var (unsigned x) : t (Int64), i (x) {}
    var (double x) : t (Double), d (x) {}
    var (float x) : t (Double), d (x) {}
    var (const char* x) : t (Str), str (x) {}
    var (const String& x) : t (Str), str (x) {}
    var (const std::string& x) : t (Str), str (x) {}
    var (const Array<var>& a) : t (Arr), arr (std::make_shared<Array<var>> (a)) {}
    var (DynamicObject* o);
    var (std::shared_ptr<DynamicObject> o) : t (o ? Obj : Void), obj (std::move (o)) {}

    bool isVoid() const noexcept { return t == Void; }
    bool isUndefined() const noexcept { return t == Void; }
    bool isBool() const noexcept { return t == Bool; }
    bool isInt() const noexcept { return t == Int; }
    bool isInt64() const noexcept { return t == Int64; }
    bool isDouble() const noexcept { return t == Double; }
    bool isString() const noexcept { return t == Str; }
    bool isArray() const noexcept { return t == Arr; }
    bool isObject() const noexcept { return t == Obj; }

    operator int() const noexcept { return (int) toInt64(); }
    operator long long() const noexcept { return toInt64(); }
    operator long() const noexcept { return (long) toInt64(); }
    operator double() const noexcept { return toDouble(); }
    operator float() const noexcept { return (float) toDouble(); }
    operator bool() const noexcept
    {
        switch (t) { case Bool: case Int: case Int64: return i != 0; case Double: return d != 0; case Str: return str.equalsIgnoreCase ("true") || str.getIntValue() != 0; case Arr: case Obj: return true; default: return false; }
    }
    operator String() const { return toString(); }
    long long toInt64() const noexcept
    {
        switch (t) { case Bool: case Int: case Int64: return i; case Double: return (long long) d; case Str: return str.getLargeIntValue(); default: return 0; }
    }
    double toDouble() const noexcept
    {
        switch (t) { case Bool: case Int: case Int64: return (double) i; case Double: return d; case Str: return str.getDoubleValue(); default: return 0; }
    }
    String toString() const;

    Array<var>* getArray() const noexcept { return t == Arr ? arr.get() : nullptr; }
    DynamicObject* getDynamicObject() const noexcept { return t == Obj ? obj.get() : nullptr; }
    const var& operator[] (const Identifier& id) const;
    const var& operator[] (const char* id) const { return (*this)[Identifier (id)]; }
    const var& operator[] (int index) const { static const var none; if (t != Arr || index < 0 || index >= arr->size()) return none; return arr->getReference (index); }
    var getProperty (const Identifier& id, const var& def) const;
    bool hasProperty (const Identifier& id) const;
    int size() const noexcept { return t == Arr ? arr->size() : 0; }
    void append (const var& x) { if (t != Arr) { t = Arr; arr = std::make_shared<Array<var>>(); } arr->add (x); }
    bool operator== (const var& o) const { return toString() == o.toString() && t == o.t; }
    bool operator!= (const var& o) const { return ! (*this == o); }

    Type t = Void;
    long long i = 0;
    double d = 0;
    String str;
    std::shared_ptr<Array<var>> arr;
    std::shared_ptr<DynamicObject> obj;
};

struct NamedValue { Identifier name; var value; };
class NamedValueSet
{
public:
    std::vector<NamedValue> values;
    std::vector<NamedValue>::const_iterator begin() const { return values.begin(); }
    std::vector<NamedValue>::const_iterator end() const { return values.end(); }
    int size() const noexcept { return (int) values.size(); }
    const var* getVarPointer (const Identifier& id) const { for (auto& v : values) if (v.name == id) return &v.value; return nullptr; }
    void set (const Identifier& id, const var& v) { for (auto& x : values) if (x.name == id) { x.value = v; return; } values.push_back ({ id, v }); }
    bool contains (const Identifier& id) const { return getVarPointer (id) != nullptr; }
    void remove (const Identifier& id) { values.erase (std::remove_if (values.begin(), values.end(), [&] (const NamedValue& v) { return v.name == id; }), values.end()); }
};

class DynamicObject
{
public:
    NamedValueSet properties;
    void setProperty (const Identifier& id, const var& v) { properties.set (id, v); }
    const var& getProperty (const Identifier& id) const { static const var none; auto* p = properties.getVarPointer (id); return p != nullptr ? *p : none; }
    bool hasProperty (const Identifier& id) const { return properties.contains (id); }
    void removeProperty (const Identifier& id) { properties.remove (id); }
    const NamedValueSet& getProperties() const noexcept { return properties; }
    NamedValueSet& getProperties() noexcept { return properties; }
};
inline var::var (DynamicObject* o) : t (o != nullptr ? Obj : Void), obj (o) {}
inline const var& var::operator[] (const Identifier& id) const { static const var none; if (t != Obj) return none; return obj->getProperty (id); }
inline var var::getProperty (const Identifier& id, const var& def) const { if (t != Obj || ! obj->hasProperty (id)) return def; return obj->getProperty (id); }
inline bool var::hasProperty (const Identifier& id) const { return t == Obj && obj->hasProperty (id); }

//==============================================================================
class Result
{
public:
    static Result ok() { return Result(); }
    static Result fail (const String& m) { Result r; r.msg = m.isEmpty() ? String ("error") : m; return r; }
    bool wasOk() const noexcept { return msg.isEmpty(); }
    bool failed() const noexcept { return ! wasOk(); }
    explicit operator bool() const noexcept { return wasOk(); }
    bool operator!() const noexcept { return ! wasOk(); }
    const String& getErrorMessage() const noexcept { return msg; }
private:
    String msg;
};

class JSON
{
public:
    static var parse (const String& text) { var v; parse (text, v); return v; }
    static Result parse (const String& text, var& out)
    {
        const char* p = text.s.c_str();
        const char* e = p + text.s.size();
        std::string err;
        skip (p, e);
        if (p >= e) { out = var(); return Result::fail ("empty"); }
        if (! value (p, e, out, err, 0)) { out = var(); return Result::fail (err); }
        return Result::ok();
    }
    static String toString (const var& v, bool allOnOneLine = false, int = 0) { std::string o; write (v, o, allOnOneLine, 0); return o; }

private:
    static void skip (const char*& p, const char* e) { while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p; }
    static void utf8 (std::string& o, uint32_t cp)
    {
        if (cp < 0x80) o += (char) cp;
        else if (cp < 0x800) { o += (char) (0xC0 | (cp >> 6)); o += (char) (0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char) (0xE0 | (cp >> 12)); o += (char) (0x80 | ((cp >> 6) & 0x3F)); o += (char) (0x80 | (cp & 0x3F)); }
        else { o += (char) (0xF0 | (cp >> 18)); o += (char) (0x80 | ((cp >> 12) & 0x3F)); o += (char) (0x80 | ((cp >> 6) & 0x3F)); o += (char) (0x80 | (cp & 0x3F)); }
    }
    static bool string (const char*& p, const char* e, std::string& o, std::string& err)
    {
        ++p;
        while (p < e && *p != '"')
        {
            if (*p == '\\' && p + 1 < e)
            {
                ++p;
                switch (*p)
                {
                    case 'n': o += '\n'; break; case 't': o += '\t'; break; case 'r': o += '\r'; break; case 'b': o += '\b'; break; case 'f': o += '\f'; break;
                    case 'u':
                    {
                        if (e - p < 5) { err = "bad \\u"; return false; }
                        uint32_t cp = (uint32_t) std::strtoul (std::string (p + 1, 4).c_str(), nullptr, 16);
                        p += 4;
                        if (cp >= 0xD800 && cp < 0xDC00 && e - p >= 7 && p[1] == '\\' && p[2] == 'u')
                        {
                            const uint32_t lo = (uint32_t) std::strtoul (std::string (p + 3, 4).c_str(), nullptr, 16);
                            if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p += 6; }
                        }
                        utf8 (o, cp);
                        break;
                    }
                    default: o += *p; break;
                }
                ++p;
            }
            else o += *p++;
        }
        if (p >= e) { err = "unterminated string"; return false; }
        ++p;
        return true;
    }
    static bool value (const char*& p, const char* e, var& out, std::string& err, int depth)
    {
        if (depth > 200) { err = "too deep"; return false; }
        skip (p, e);
        if (p >= e) { err = "unexpected end"; return false; }
        const char c = *p;
        if (c == '{')
        {
            auto* o = new DynamicObject(); out = var (o);
            ++p; skip (p, e);
            if (p < e && *p == '}') { ++p; return true; }
            while (p < e)
            {
                skip (p, e);
                if (p >= e || *p != '"') { err = "expected a key"; return false; }
                std::string k; if (! string (p, e, k, err)) return false;
                skip (p, e);
                if (p >= e || *p != ':') { err = "expected :"; return false; }
                ++p;
                var v; if (! value (p, e, v, err, depth + 1)) return false;
                o->setProperty (Identifier (k), v);
                skip (p, e);
                if (p < e && *p == ',') { ++p; continue; }
                if (p < e && *p == '}') { ++p; return true; }
                err = "expected , or }"; return false;
            }
            err = "unterminated object"; return false;
        }
        if (c == '[')
        {
            Array<var> a; ++p; skip (p, e);
            if (p < e && *p == ']') { ++p; out = var (a); return true; }
            while (p < e)
            {
                var v; if (! value (p, e, v, err, depth + 1)) return false;
                a.add (v);
                skip (p, e);
                if (p < e && *p == ',') { ++p; continue; }
                if (p < e && *p == ']') { ++p; out = var (a); return true; }
                err = "expected , or ]"; return false;
            }
            err = "unterminated array"; return false;
        }
        if (c == '"') { std::string s; if (! string (p, e, s, err)) return false; out = var (String (s)); return true; }
        if (e - p >= 4 && std::strncmp (p, "true", 4) == 0) { p += 4; out = var (true); return true; }
        if (e - p >= 5 && std::strncmp (p, "false", 5) == 0) { p += 5; out = var (false); return true; }
        if (e - p >= 4 && std::strncmp (p, "null", 4) == 0) { p += 4; out = var(); return true; }
        if (c == '-' || c == '+' || (c >= '0' && c <= '9') || c == '.')
        {
            const char* q = p; bool flt = false;
            if (*q == '-' || *q == '+') ++q;
            while (q < e && ((*q >= '0' && *q <= '9') || *q == '.' || *q == 'e' || *q == 'E' || ((*q == '-' || *q == '+') && (q[-1] == 'e' || q[-1] == 'E')))) { if (*q == '.' || *q == 'e' || *q == 'E') flt = true; ++q; }
            const std::string num (p, q);
            p = q;
            if (flt) out = var (std::strtod (num.c_str(), nullptr));
            else
            {
                const long long v = std::strtoll (num.c_str(), nullptr, 10);
                if (v >= INT_MIN && v <= INT_MAX) out = var ((int) v); else out = var (v);
            }
            return true;
        }
        err = std::string ("unexpected '") + c + "'";
        return false;
    }
    static void quote (const std::string& s, std::string& o)
    {
        o += '"';
        for (unsigned char c : s)
        {
            switch (c)
            {
                case '"': o += "\\\""; break; case '\\': o += "\\\\"; break; case '\n': o += "\\n"; break; case '\r': o += "\\r"; break; case '\t': o += "\\t"; break;
                default: if (c < 0x20) { char b[8]; std::snprintf (b, sizeof b, "\\u%04x", c); o += b; } else o += (char) c;
            }
        }
        o += '"';
    }
    static void indent (std::string& o, bool one, int d) { if (one) return; o += '\n'; o.append ((size_t) d * 2, ' '); }
    static void write (const var& v, std::string& o, bool one, int d)
    {
        switch (v.t)
        {
            case var::Void: o += "null"; break;
            case var::Bool: o += v.i ? "true" : "false"; break;
            case var::Int: case var::Int64: o += std::to_string (v.i); break;
            case var::Double: { if (! std::isfinite (v.d)) { o += "null"; break; } char b[40]; std::snprintf (b, sizeof b, "%.15g", v.d); o += b; break; }
            case var::Str: quote (v.str.s, o); break;
            case var::Arr:
            {
                o += '[';
                for (int k = 0; k < v.arr->size(); ++k) { if (k) o += one ? ", " : ","; indent (o, one, d + 1); write (v.arr->getReference (k), o, one, d + 1); }
                if (v.arr->size()) indent (o, one, d);
                o += ']'; break;
            }
            case var::Obj:
            {
                o += '{';
                int k = 0;
                for (auto& p : v.obj->getProperties()) { if (k++) o += one ? ", " : ","; indent (o, one, d + 1); quote (p.name.toString().s, o); o += ": "; write (p.value, o, one, d + 1); }
                if (k) indent (o, one, d);
                o += '}'; break;
            }
        }
    }
};
inline String var::toString() const
{
    switch (t)
    {
        case Bool: return i ? "true" : "false";
        case Int: case Int64: return String (std::to_string (i));
        case Double: return String (d);
        case Str: return str;
        case Arr: case Obj: return JSON::toString (*this, true);
        default: return {};
    }
}

//==============================================================================
class Time
{
public:
    Time() = default;
    explicit Time (long long msSinceEpoch) : ms (msSinceEpoch) {}
    static long long currentTimeMillis() { return (long long) std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::system_clock::now().time_since_epoch()).count(); }
    static double getMillisecondCounterHiRes() { return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now().time_since_epoch()).count(); }
    static uint32 getMillisecondCounter() { return (uint32) getMillisecondCounterHiRes(); }
    static Time getCurrentTime() { return Time (currentTimeMillis()); }
    long long toMilliseconds() const noexcept { return ms; }
    String formatted (const String& fmt) const
    {
        const time_t t = (time_t) (ms / 1000); struct tm tmv; localtime_r (&t, &tmv);
        char b[128]; std::strftime (b, sizeof b, fmt.toRawUTF8(), &tmv); return b;
    }
    int getYear() const { const time_t t = (time_t) (ms / 1000); struct tm tmv; localtime_r (&t, &tmv); return tmv.tm_year + 1900; }
    bool operator< (const Time& o) const { return ms < o.ms; }
private:
    long long ms = 0;
};

class RelativeTime { public: explicit RelativeTime (double s = 0) : sec (s) {} double inSeconds() const { return sec; } long long inMilliseconds() const { return (long long) (sec * 1000); } private: double sec; };

class Random
{
public:
    Random() : g ((uint64_t) std::chrono::steady_clock::now().time_since_epoch().count() ^ (uint64_t) (uintptr_t) this) {}
    explicit Random (long long seed) : g ((uint64_t) seed) {}
    int nextInt() { return (int) (uint32_t) g(); }
    int nextInt (int maxExclusive) { return maxExclusive <= 0 ? 0 : (int) (g() % (uint64_t) maxExclusive); }
    long long nextInt64() { return (long long) g(); }
    float nextFloat() { return (float) ((g() >> 40) * (1.0 / 16777216.0)); }
    double nextDouble() { return (double) (g() >> 11) * (1.0 / 9007199254740992.0); }
    bool nextBool() { return (g() & 1) != 0; }
private:
    std::mt19937_64 g;
};

class SpinLock
{
public:
    void enter() const noexcept { while (f.test_and_set (std::memory_order_acquire)) std::this_thread::yield(); }
    bool tryEnter() const noexcept { return ! f.test_and_set (std::memory_order_acquire); }
    void exit() const noexcept { f.clear (std::memory_order_release); }
    struct ScopedLockType { const SpinLock& l; explicit ScopedLockType (const SpinLock& x) : l (x) { l.enter(); } ~ScopedLockType() { l.exit(); } };
    struct ScopedTryLockType
    {
        const SpinLock& l; bool locked;
        explicit ScopedTryLockType (const SpinLock& x) : l (x), locked (x.tryEnter()) {}
        ~ScopedTryLockType() { if (locked) l.exit(); }
        bool isLocked() const noexcept { return locked; }
    };
private:
    mutable std::atomic_flag f = ATOMIC_FLAG_INIT;
};
struct ScopedNoDenormals { ScopedNoDenormals() {} };
struct Thread { static void setCurrentThreadName (const String& n) {
#if defined(__APPLE__)
    pthread_setname_np (n.substring (0, 15).toRawUTF8());
#else
    pthread_setname_np (pthread_self(), n.substring (0, 15).toRawUTF8());
#endif
} static void sleep (int ms) { std::this_thread::sleep_for (std::chrono::milliseconds (ms)); } };

//==============================================================================
class MemoryBlock
{
public:
    std::vector<char> data;
    void* getData() noexcept { return data.data(); }
    const void* getData() const noexcept { return data.data(); }
    size_t getSize() const noexcept { return data.size(); }
    void setSize (size_t n, bool zero = false) { data.resize (n, zero ? 0 : 0); }
    void append (const void* p, size_t n) { const char* c = (const char*) p; data.insert (data.end(), c, c + n); }
    String toString() const { return String (data.data(), data.size()); }
};

class OutputStream
{
public:
    virtual ~OutputStream() = default;
    virtual bool write (const void* p, size_t n) = 0;
    virtual void flush() {}
    virtual bool setPosition (long long) { return false; }
    virtual long long getPosition() { return 0; }
    bool writeString (const String& s) { return write (s.toRawUTF8(), (size_t) s.length()); }
};
class MemoryOutputStream : public OutputStream
{
public:
    std::vector<char> buf;
    bool write (const void* p, size_t n) override { const char* c = (const char*) p; buf.insert (buf.end(), c, c + n); return true; }
    const void* getData() const noexcept { return buf.data(); }
    size_t getDataSize() const noexcept { return buf.size(); }
    String toString() const { return String (buf.data(), buf.size()); }
};
class FileOutputStream : public OutputStream
{
public:
    explicit FileOutputStream (const std::string& path) : fp (std::fopen (path.c_str(), "wb")) {}
    ~FileOutputStream() override { if (fp != nullptr) std::fclose (fp); }
    bool openedOk() const noexcept { return fp != nullptr; }
    bool write (const void* p, size_t n) override { return fp != nullptr && std::fwrite (p, 1, n, fp) == n; }
    void flush() override { if (fp != nullptr) std::fflush (fp); }
    bool setPosition (long long pos) override { return fp != nullptr && std::fseek (fp, (long) pos, SEEK_SET) == 0; }
    long long getPosition() override { return fp != nullptr ? std::ftell (fp) : 0; }
private:
    FILE* fp;
};

class InputStream
{
public:
    virtual ~InputStream() = default;
    virtual int read (void* dest, int n) = 0;
    virtual bool isExhausted() = 0;
    virtual long long getTotalLength() { return -1; }
    String readEntireStreamAsString() { std::string o; char b[16384]; for (;;) { const int n = read (b, (int) sizeof b); if (n <= 0) break; o.append (b, (size_t) n); } return o; }
};

//==============================================================================
/** where "user application data" lives (the tablet: /sdcard/Tafel); set once at start */
inline std::string& appDataRoot() { static std::string r = "/sdcard/Tafel"; return r; }

class File
{
public:
    enum SpecialLocationType { userApplicationDataDirectory, userDocumentsDirectory, tempDirectory, userHomeDirectory, commonApplicationDataDirectory };
    File() = default;
    File (const String& p) : path (p.s) {}
    File (const char* p) : path (p) {}
    static File getSpecialLocation (SpecialLocationType t) { return t == tempDirectory ? File (appDataRoot() + "/tmp") : File (appDataRoot()); }
    File getChildFile (const String& name) const { if (path.empty()) return File (name); return File (path + (path.back() == '/' ? "" : "/") + name.s); }
    File getParentDirectory() const { const size_t p = path.rfind ('/'); return p == std::string::npos ? File() : File (path.substr (0, p == 0 ? 1 : p)); }
    String getFileName() const { const size_t p = path.rfind ('/'); return p == std::string::npos ? path : path.substr (p + 1); }
    String getFileNameWithoutExtension() const { const auto n = getFileName(); const int d = n.lastIndexOfChar ('.'); return d > 0 ? n.substring (0, d) : n; }
    String getFileExtension() const { const auto n = getFileName(); const int d = n.lastIndexOfChar ('.'); return d > 0 ? n.substring (d) : String(); }
    String getFullPathName() const { return path; }
    bool exists() const { struct stat s; return ! path.empty() && ::stat (path.c_str(), &s) == 0; }
    bool existsAsFile() const { struct stat s; return ! path.empty() && ::stat (path.c_str(), &s) == 0 && S_ISREG (s.st_mode); }
    bool isDirectory() const { struct stat s; return ! path.empty() && ::stat (path.c_str(), &s) == 0 && S_ISDIR (s.st_mode); }
    Result createDirectory() const
    {
        if (path.empty()) return Result::fail ("no path");
        std::string acc;
        for (size_t i = 0; i < path.size(); ++i) { acc += path[i]; if ((path[i] == '/' && i > 0) || i + 1 == path.size()) ::mkdir (acc.c_str(), 0777); }
        return isDirectory() ? Result::ok() : Result::fail ("could not create " + path);
    }
    long long getSize() const { struct stat s; return ::stat (path.c_str(), &s) == 0 ? (long long) s.st_size : 0; }
    Time getLastModificationTime() const { struct stat s; return ::stat (path.c_str(), &s) == 0 ? Time ((long long) s.st_mtime * 1000) : Time(); }
    String loadFileAsString() const { std::string d; if (! read (d)) return {}; return d; }
    bool loadFileAsData (MemoryBlock& mb) const { std::string d; if (! read (d)) return false; mb.data.assign (d.begin(), d.end()); return true; }
    bool replaceWithText (const String& text) const { return writeAll (text.s, "wb"); }
    bool replaceWithData (const void* p, size_t n) const { return writeAll (std::string ((const char*) p, n), "wb"); }
    bool appendText (const String& text) const { return writeAll (text.s, "ab"); }
    File getSiblingFile (const String& name) const { return getParentDirectory().getChildFile (name); }
    bool copyFileTo (const File& dest) const { std::string d; if (! read (d)) return false; return dest.writeAll (d, "wb"); }
    bool moveFileTo (const File& dest) const { return ::rename (path.c_str(), dest.path.c_str()) == 0 || (copyFileTo (dest) && deleteFile()); }
    bool deleteFile() const { return ::remove (path.c_str()) == 0 || ! exists(); }
    std::unique_ptr<FileOutputStream> createOutputStream() const
    {
        getParentDirectory().createDirectory();
        auto s = std::make_unique<FileOutputStream> (path);
        if (! s->openedOk()) return nullptr;
        return s;
    }
    File getNonexistentChildFile (const String& prefix, const String& suffix) const
    {
        File f = getChildFile (prefix + suffix);
        for (int i = 2; f.exists() && i < 10000; ++i) f = getChildFile (prefix + " (" + String (i) + ")" + suffix);
        return f;
    }
    bool operator== (const File& o) const { return path == o.path; }
    bool operator!= (const File& o) const { return path != o.path; }

private:
    std::string path;
    bool read (std::string& out) const
    {
        FILE* f = std::fopen (path.c_str(), "rb");
        if (f == nullptr) return false;
        char b[65536]; size_t n;
        while ((n = std::fread (b, 1, sizeof b, f)) > 0) out.append (b, n);
        std::fclose (f);
        return true;
    }
    bool writeAll (const std::string& d, const char* mode) const
    {
        getParentDirectory().createDirectory();
        FILE* f = std::fopen (path.c_str(), mode);
        if (f == nullptr) return false;
        const bool ok = std::fwrite (d.data(), 1, d.size(), f) == d.size();
        std::fclose (f);
        return ok;
    }
};

//==============================================================================
/** HTTP(S) for URL / WebInputStream: installed by the host (Android: Java over JNI, tests: curl) */
struct NetBridge
{
    /** open a GET: returns a handle >= 0 (status and the response headers filled) or -1 (error filled) */
    std::function<int (const std::string& url, const std::string& extraHeaders, int timeoutMs, int redirects, int& status, std::map<std::string, std::string>& headers, std::string& error)> open;
    /** read up to n bytes: > 0 bytes, 0 at the end, -1 on error */
    std::function<int (int handle, char* buf, int n)> read;
    std::function<void (int handle)> close;
    std::function<void (int handle)> cancel;
    std::function<bool (const std::string& url)> openInBrowser;
};
inline NetBridge& netBridge() { static NetBridge b; return b; }

class URL
{
public:
    enum class ParameterHandling { inAddress, inPostData };
    struct InputStreamOptions
    {
        explicit InputStreamOptions (ParameterHandling) {}
        InputStreamOptions withConnectionTimeoutMs (int ms) const { auto c = *this; c.timeout = ms; return c; }
        InputStreamOptions withNumRedirectsToFollow (int n) const { auto c = *this; c.redirects = n; return c; }
        InputStreamOptions withStatusCode (int* s) const { auto c = *this; c.status = s; return c; }
        InputStreamOptions withExtraHeaders (const String& h) const { auto c = *this; c.headers = h; return c; }
        InputStreamOptions withResponseHeaders (StringPairArray* h) const { auto c = *this; c.responseHeaders = h; return c; }
        int timeout = 10000, redirects = 5; int* status = nullptr; String headers; StringPairArray* responseHeaders = nullptr;
    };
    URL() = default;
    explicit URL (const String& u) : url (u) {}
    const String& toString (bool) const { return url; }
    String getScheme() const { const int i = url.indexOf ("://"); return i > 0 ? url.substring (0, i).toLowerCase() : String(); }
    String getDomain() const
    {
        String rest = url.fromFirstOccurrenceOf ("://", false, false);
        rest = rest.upToFirstOccurrenceOf ("/", false, false).upToFirstOccurrenceOf ("?", false, false);
        if (rest.containsChar ('@')) rest = rest.fromFirstOccurrenceOf ("@", false, false);
        return rest.upToFirstOccurrenceOf (":", false, false);
    }
    int getPort() const
    {
        String rest = url.fromFirstOccurrenceOf ("://", false, false).upToFirstOccurrenceOf ("/", false, false);
        const int c = rest.lastIndexOfChar (':');
        return c >= 0 ? rest.substring (c + 1).getIntValue() : 0;
    }
    static String addEscapeChars (const String& s, bool isParameter, bool roundBracketsAreLegal = true)
    {
        std::string o;
        for (unsigned char c : s.s)
        {
            if (std::isalnum (c) || c == '-' || c == '_' || c == '.' || c == '~' || (! isParameter && (c == '/' || c == ':')) || (roundBracketsAreLegal && (c == '(' || c == ')')))
                o += (char) c;
            else { char b[4]; std::snprintf (b, sizeof b, "%%%02X", c); o += b; }
        }
        return o;
    }
    bool launchInDefaultBrowser() const { auto& b = netBridge(); return b.openInBrowser ? b.openInBrowser (url.s) : false; }
    std::unique_ptr<InputStream> createInputStream (const InputStreamOptions& o) const;
    String url;
};

/** a GET through the bridge; read() returns what is there (up to n), like JUCE's for a live stream */
class WebInputStream : public InputStream
{
public:
    WebInputStream (const URL& u, bool usePost) : url (u) { ignoreUnused (usePost); }
    ~WebInputStream() override { if (handle >= 0 && netBridge().close) netBridge().close (handle); }
    WebInputStream& withExtraHeaders (const String& h) { headers << h; if (! headers.endsWith ("\r\n")) headers << "\r\n"; return *this; }
    WebInputStream& withConnectionTimeout (int ms) { timeout = ms; return *this; }
    WebInputStream& withNumRedirectsToFollow (int n) { redirects = n; return *this; }
    struct Listener {};
    bool connect (Listener*)
    {
        auto& b = netBridge();
        if (! b.open) { err = true; return false; }
        if (cancelled) { err = true; return false; }
        std::map<std::string, std::string> h; std::string e;
        handle = b.open (url.url.s, headers.s, timeout, redirects, status, h, e);
        for (auto& p : h) response.set (p.first, p.second);
        err = handle < 0;
        return ! err;
    }
    int getStatusCode() const noexcept { return status; }
    StringPairArray getResponseHeaders() const { return response; }
    bool isError() const noexcept { return err; }
    int read (void* dest, int n) override
    {
        if (handle < 0 && ! err && ! connect (nullptr)) return -1;
        if (handle < 0 || exhausted) return 0;
        const int r = netBridge().read (handle, (char*) dest, n);
        if (r <= 0) exhausted = true;
        return std::max (0, r);
    }
    bool isExhausted() override { return exhausted || err; }
    void cancel() { cancelled = true; if (handle >= 0 && netBridge().cancel) netBridge().cancel (handle); }
private:
    URL url;
    String headers;
    int timeout = 10000, redirects = 5, status = 0, handle = -1;
    bool err = false, exhausted = false;
    std::atomic<bool> cancelled { false };
    StringPairArray response;
};
inline std::unique_ptr<InputStream> URL::createInputStream (const InputStreamOptions& o) const
{
    auto s = std::make_unique<WebInputStream> (*this, false);
    if (o.headers.isNotEmpty()) s->withExtraHeaders (o.headers);
    s->withConnectionTimeout (o.timeout).withNumRedirectsToFollow (o.redirects);
    const bool ok = s->connect (nullptr);
    if (o.status != nullptr) *o.status = s->getStatusCode();
    if (o.responseHeaders != nullptr) *o.responseHeaders = s->getResponseHeaders();
    if (! ok) return nullptr;
    return s;
}

//==============================================================================
/** a TCP socket (POSIX). write() never raises SIGPIPE. */
class StreamingSocket
{
public:
    StreamingSocket() = default;
    ~StreamingSocket() { close(); }
    StreamingSocket (const StreamingSocket&) = delete;
    bool connect (const String& host, int port, int timeoutMs = 3000)
    {
        close();
        addrinfo hints {}; hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
        addrinfo* res = nullptr;
        if (::getaddrinfo (host.toRawUTF8(), std::to_string (port).c_str(), &hints, &res) != 0 || res == nullptr) return false;
        bool ok = false;
        for (addrinfo* a = res; a != nullptr && ! ok; a = a->ai_next)
        {
            const int s = ::socket (a->ai_family, a->ai_socktype, a->ai_protocol);
            if (s < 0) continue;
            const int fl = ::fcntl (s, F_GETFL, 0);
            ::fcntl (s, F_SETFL, fl | O_NONBLOCK);
            int r = ::connect (s, a->ai_addr, a->ai_addrlen);
            if (r != 0 && errno == EINPROGRESS)
            {
                fd_set w; FD_ZERO (&w); FD_SET (s, &w);
                timeval tv { timeoutMs / 1000, (timeoutMs % 1000) * 1000 };
                r = ::select (s + 1, nullptr, &w, nullptr, &tv) == 1 ? 0 : -1;
                if (r == 0) { int e = 0; socklen_t l = sizeof e; ::getsockopt (s, SOL_SOCKET, SO_ERROR, &e, &l); if (e != 0) r = -1; }
            }
            if (r == 0)
            {
                ::fcntl (s, F_SETFL, fl & ~O_NONBLOCK);
                int one = 1; ::setsockopt (s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
                ::setsockopt (s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
                fd = s; ok = true; hostName = host; portNumber = port;
            }
            else ::close (s);
        }
        ::freeaddrinfo (res);
        return ok;
    }
    void close() { if (fd >= 0) { ::shutdown (fd, SHUT_RDWR); ::close (fd); fd = -1; } listening = false; }
    bool isConnected() const noexcept { return fd >= 0 && ! listening; }
    int getRawSocketHandle() const noexcept { return fd; }
    const String& getHostName() const noexcept { return hostName; }
    int getPort() const noexcept { return portNumber; }
    /** 1 ready, 0 timeout, -1 error */
    int waitUntilReady (bool forReading, int timeoutMs)
    {
        if (fd < 0) return -1;
        fd_set set; FD_ZERO (&set); FD_SET (fd, &set);
        timeval tv { timeoutMs / 1000, (timeoutMs % 1000) * 1000 };
        const int r = forReading ? ::select (fd + 1, &set, nullptr, nullptr, timeoutMs < 0 ? nullptr : &tv)
                                 : ::select (fd + 1, nullptr, &set, nullptr, timeoutMs < 0 ? nullptr : &tv);
        return r < 0 ? -1 : (r == 0 ? 0 : 1);
    }
    /** bytes read (0 = closed by the peer), -1 on error */
    int read (void* dest, int n, bool blockUntilAll)
    {
        if (fd < 0) return -1;
        int got = 0;
        while (got < n)
        {
            const ssize_t r = ::recv (fd, (char*) dest + got, (size_t) (n - got), 0);
            if (r < 0) { if (errno == EINTR) continue; return got > 0 ? got : -1; }
            if (r == 0) break;
            got += (int) r;
            if (! blockUntilAll) break;
        }
        return got;
    }
    int write (const void* src, int n)
    {
        if (fd < 0) return -1;
        int sent = 0;
        while (sent < n)
        {
            const ssize_t r = ::send (fd, (const char*) src + sent, (size_t) (n - sent), MSG_NOSIGNAL);
            if (r < 0) { if (errno == EINTR) continue; return -1; }
            sent += (int) r;
        }
        return sent;
    }
    bool createListener (int port, const String& localHost = {})
    {
        close();
        const int s = ::socket (AF_INET, SOCK_STREAM, 0);
        if (s < 0) return false;
        int one = 1; ::setsockopt (s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in a {}; a.sin_family = AF_INET; a.sin_port = htons ((uint16_t) port);
        a.sin_addr.s_addr = localHost.isEmpty() ? htonl (INADDR_ANY) : htonl (INADDR_LOOPBACK);
        if (::bind (s, (sockaddr*) &a, sizeof a) != 0 || ::listen (s, 8) != 0) { ::close (s); return false; }
        fd = s; listening = true; portNumber = port;
        return true;
    }
    StreamingSocket* waitForNextConnection() const
    {
        if (fd < 0 || ! listening) return nullptr;
        const int c = ::accept (fd, nullptr, nullptr);
        if (c < 0) return nullptr;
        auto* s = new StreamingSocket(); s->fd = c;
        int one = 1; ::setsockopt (c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        return s;
    }
private:
    int fd = -1, portNumber = 0;
    bool listening = false;
    String hostName;
};

//==============================================================================
/** XML: enough for the N0NBH solar feed and the NWS products (elements, attributes, text, CDATA, entities) */
class XmlElement
{
public:
    String tag, text;
    bool isText = false;
    std::vector<std::pair<String, String>> attributes;
    std::vector<std::unique_ptr<XmlElement>> children;

    const String& getTagName() const noexcept { return tag; }
    bool hasTagName (const String& n) const { return tag == n; }
    bool isTextElement() const noexcept { return isText; }
    const String& getText() const noexcept { return text; }
    String getAllSubText() const { if (isText) return text; std::string o; for (auto& c : children) o += c->getAllSubText().s; return o; }
    int getNumChildElements() const noexcept { return (int) children.size(); }
    XmlElement* getChildElement (int i) const { return i >= 0 && i < (int) children.size() ? children[(size_t) i].get() : nullptr; }
    XmlElement* getChildByName (const String& n) const { for (auto& c : children) if (! c->isText && c->tag == n) return c.get(); return nullptr; }
    XmlElement* getFirstChildElement() const { return children.empty() ? nullptr : children.front().get(); }
    std::vector<XmlElement*> getChildWithTagNameIterator (const String& n) const { std::vector<XmlElement*> v; for (auto& c : children) if (! c->isText && c->tag == n) v.push_back (c.get()); return v; }
    std::vector<XmlElement*> getChildIterator() const { std::vector<XmlElement*> v; for (auto& c : children) v.push_back (c.get()); return v; }
    bool hasAttribute (const String& n) const { for (auto& a : attributes) if (a.first == n) return true; return false; }
    String getStringAttribute (const String& n, const String& def = {}) const { for (auto& a : attributes) if (a.first == n) return a.second; return def; }
    int getIntAttribute (const String& n, int def = 0) const { return hasAttribute (n) ? getStringAttribute (n).getIntValue() : def; }
    double getDoubleAttribute (const String& n, double def = 0) const { return hasAttribute (n) ? getStringAttribute (n).getDoubleValue() : def; }
};

class XmlDocument
{
public:
    static std::unique_ptr<XmlElement> parse (const String& text)
    {
        const char* p = text.s.c_str();
        const char* e = p + text.s.size();
        for (;;)
        {
            while (p < e && *p != '<') ++p;
            if (p >= e) return nullptr;
            if (std::strncmp (p, "<?", 2) == 0) { const char* q = std::strstr (p, "?>"); if (! q) return nullptr; p = q + 2; continue; }
            if (std::strncmp (p, "<!--", 4) == 0) { const char* q = std::strstr (p, "-->"); if (! q) return nullptr; p = q + 3; continue; }
            if (std::strncmp (p, "<!", 2) == 0) { const char* q = std::strchr (p, '>'); if (! q) return nullptr; p = q + 1; continue; }
            break;
        }
        return element (p, e, 0);
    }
private:
    static String decode (const std::string& s)
    {
        std::string o;
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] != '&') { o += s[i]; continue; }
            const size_t semi = s.find (';', i);
            if (semi == std::string::npos || semi - i > 10) { o += s[i]; continue; }
            const std::string ent = s.substr (i + 1, semi - i - 1);
            uint32_t cp = 0;
            if (ent == "amp") o += '&'; else if (ent == "lt") o += '<'; else if (ent == "gt") o += '>'; else if (ent == "quot") o += '"'; else if (ent == "apos") o += '\'';
            else if (! ent.empty() && ent[0] == '#') { cp = (uint32_t) (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? std::strtoul (ent.c_str() + 2, nullptr, 16) : std::strtoul (ent.c_str() + 1, nullptr, 10));
                if (cp < 0x80) o += (char) cp; else if (cp < 0x800) { o += (char) (0xC0 | (cp >> 6)); o += (char) (0x80 | (cp & 0x3F)); } else { o += (char) (0xE0 | (cp >> 12)); o += (char) (0x80 | ((cp >> 6) & 0x3F)); o += (char) (0x80 | (cp & 0x3F)); } }
            else { o += s.substr (i, semi - i + 1); }
            i = semi;
        }
        return o;
    }
    static std::unique_ptr<XmlElement> element (const char*& p, const char* e, int depth)
    {
        if (depth > 200 || p >= e || *p != '<') return nullptr;
        ++p;
        auto el = std::make_unique<XmlElement>();
        const char* n0 = p;
        while (p < e && ! std::isspace ((unsigned char) *p) && *p != '>' && *p != '/') ++p;
        el->tag = std::string (n0, p);
        for (;;)
        {
            while (p < e && std::isspace ((unsigned char) *p)) ++p;
            if (p >= e) return nullptr;
            if (*p == '/') { p += 2; return el; }   // "/>"
            if (*p == '>') { ++p; break; }
            const char* a0 = p;
            while (p < e && *p != '=' && ! std::isspace ((unsigned char) *p) && *p != '>' && *p != '/') ++p;
            std::string an (a0, p);
            while (p < e && std::isspace ((unsigned char) *p)) ++p;
            std::string av;
            if (p < e && *p == '=')
            {
                ++p; while (p < e && std::isspace ((unsigned char) *p)) ++p;
                if (p < e && (*p == '"' || *p == '\'')) { const char q = *p++; const char* v0 = p; while (p < e && *p != q) ++p; av = std::string (v0, p); if (p < e) ++p; }
            }
            el->attributes.push_back ({ an, decode (av) });
        }
        // content
        for (;;)
        {
            const char* t0 = p;
            while (p < e && *p != '<') ++p;
            if (p > t0)
            {
                std::string t (t0, p);
                bool blank = true; for (char c : t) if (! std::isspace ((unsigned char) c)) blank = false;
                if (! blank) { auto tx = std::make_unique<XmlElement>(); tx->isText = true; tx->text = decode (t); el->children.push_back (std::move (tx)); }
            }
            if (p >= e) return el;
            if (std::strncmp (p, "</", 2) == 0) { const char* q = std::strchr (p, '>'); p = q ? q + 1 : e; return el; }
            if (std::strncmp (p, "<!--", 4) == 0) { const char* q = std::strstr (p, "-->"); p = q ? q + 3 : e; continue; }
            if (std::strncmp (p, "<![CDATA[", 9) == 0)
            {
                const char* q = std::strstr (p, "]]>");
                auto tx = std::make_unique<XmlElement>(); tx->isText = true; tx->text = std::string (p + 9, q ? q : e);
                el->children.push_back (std::move (tx)); p = q ? q + 3 : e; continue;
            }
            if (std::strncmp (p, "<?", 2) == 0) { const char* q = std::strstr (p, "?>"); p = q ? q + 2 : e; continue; }
            auto c = element (p, e, depth + 1);
            if (! c) return el;
            el->children.push_back (std::move (c));
        }
    }
};

//==============================================================================
// audio files: a WAV writer and the threaded wrapper Radio.h records through

struct AudioFormatWriterOptions
{
    AudioFormatWriterOptions withSampleRate (double r) const { auto c = *this; c.rate = r; return c; }
    AudioFormatWriterOptions withNumChannels (int n) const { auto c = *this; c.channels = n; return c; }
    AudioFormatWriterOptions withBitsPerSample (int b) const { auto c = *this; c.bits = b; return c; }
    double rate = 44100; int channels = 1, bits = 16;
};

class TimeSliceThread
{
public:
    explicit TimeSliceThread (const String&) {}
    void startThread() {}
    bool stopThread (int) { return true; }
};

class AudioFormatWriter
{
public:
    AudioFormatWriter (std::unique_ptr<OutputStream> s, const AudioFormatWriterOptions& o) : out (std::move (s)), opt (o) { header (0); }
    virtual ~AudioFormatWriter() { out->flush(); if (out->setPosition (0)) header (frames); out->flush(); }
    bool writeFromFloatArrays (const float* const* data, int numChannels, int n)
    {
        const int ch = opt.channels, bps = opt.bits / 8;
        std::vector<uint8_t> b ((size_t) n * (size_t) ch * (size_t) bps);
        size_t k = 0;
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < ch; ++c)
            {
                const float x = std::max (-1.0f, std::min (1.0f, data[std::min (c, numChannels - 1)][i]));
                const int32_t v = (int32_t) std::lrint (x * (bps == 3 ? 8388607.0f : 32767.0f));
                for (int j = 0; j < bps; ++j) b[k++] = (uint8_t) ((v >> (8 * j)) & 0xff);
            }
        frames += n;
        return out->write (b.data(), b.size());
    }
    class ThreadedWriter
    {
    public:
        ThreadedWriter (AudioFormatWriter* w, TimeSliceThread&, int bufferSize) : writer (w), cap (std::max (4096, bufferSize))
        {
            ring.assign ((size_t) cap, 0.0f);
            th = std::thread ([this] { tf::threadBackground(); run(); });
        }
        ~ThreadedWriter() { quit = true; if (th.joinable()) th.join(); drain(); delete writer; }
        /** realtime-safe (mono: channel 0): false if the buffer is full */
        bool write (const float* const* data, int n)
        {
            const int64_t w = wpos.load (std::memory_order_relaxed), r = rpos.load (std::memory_order_acquire);
            if (w - r + n > cap) return false;
            for (int i = 0; i < n; ++i) ring[(size_t) ((w + i) % cap)] = data[0][i];
            wpos.store (w + n, std::memory_order_release);
            return true;
        }
    private:
        void drain()
        {
            const int64_t w = wpos.load (std::memory_order_acquire);
            int64_t r = rpos.load (std::memory_order_relaxed);
            std::vector<float> tmp;
            while (r < w) { const int n = (int) std::min<int64_t> (4096, w - r); tmp.resize ((size_t) n); for (int i = 0; i < n; ++i) tmp[(size_t) i] = ring[(size_t) ((r + i) % cap)]; const float* ch[1] = { tmp.data() }; writer->writeFromFloatArrays (ch, 1, n); r += n; }
            rpos.store (r, std::memory_order_release);
        }
        void run() { while (! quit) { drain(); std::this_thread::sleep_for (std::chrono::milliseconds (50)); } }
        AudioFormatWriter* writer;
        int cap;
        std::vector<float> ring;
        std::atomic<int64_t> wpos { 0 }, rpos { 0 };
        std::atomic<bool> quit { false };
        std::thread th;
    };
private:
    void header (int64_t n)
    {
        const uint32_t bps = (uint32_t) opt.bits / 8, ch = (uint32_t) opt.channels, rate = (uint32_t) opt.rate;
        const uint32_t data = (uint32_t) (n * ch * bps), riff = 36 + data, fmtLen = 16, br = rate * ch * bps;
        const uint16_t fmt = 1, c16 = (uint16_t) ch, al = (uint16_t) (ch * bps), bits = (uint16_t) opt.bits;
        out->write ("RIFF", 4); out->write (&riff, 4); out->write ("WAVE", 4); out->write ("fmt ", 4); out->write (&fmtLen, 4);
        out->write (&fmt, 2); out->write (&c16, 2); out->write (&rate, 4); out->write (&br, 4); out->write (&al, 2); out->write (&bits, 2);
        out->write ("data", 4); out->write (&data, 4);
    }
    std::unique_ptr<OutputStream> out;
    AudioFormatWriterOptions opt;
    int64_t frames = 0;
};

class WavAudioFormat
{
public:
    std::unique_ptr<AudioFormatWriter> createWriterFor (std::unique_ptr<OutputStream>& os, const AudioFormatWriterOptions& o)
    {
        if (os == nullptr) return nullptr;
        return std::make_unique<AudioFormatWriter> (std::move (os), o);
    }
};
} // namespace juce
