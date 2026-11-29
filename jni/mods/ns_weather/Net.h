// Neurosonde weather — HTTP GET with timeouts and cancellation, a small file cache, and defensive JSON access.
// Network calls block, so they belong on background threads only. Every request sends the same generic
// User-Agent (the NWS API asks for one with a contact) and nothing about the user.
#pragma once
#include "../ns_juce/juce_shim.h"
#include "Series.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>

namespace ns::weather::net
{
inline const char* userAgent() noexcept { return "(neurosonde weather, github.com/femifleming/neurosonde)"; }

/** a cancellation token shared between the thread doing a request and whoever wants it stopped */
class Cancel
{
public:
    /** stop the request in flight (any thread) and every later one until reset() */
    void cancel()
    {
        flag.store (true);
        const std::lock_guard<std::mutex> l (m);
        if (active != nullptr) active->cancel();
    }
    void reset() { flag.store (false); }
    bool cancelled() const noexcept { return flag.load(); }

    /** used by get(): register / unregister the stream that cancel() should interrupt */
    bool attach (juce::WebInputStream* s)
    {
        const std::lock_guard<std::mutex> l (m);
        if (flag.load()) return false;
        active = s; return true;
    }
    void detach (juce::WebInputStream* s)
    {
        const std::lock_guard<std::mutex> l (m);
        if (active == s) active = nullptr;
    }

private:
    std::mutex m;
    juce::WebInputStream* active = nullptr;
    std::atomic<bool> flag { false };
};

struct Response
{
    int status = 0;
    std::string body, error;
    juce::StringPairArray headers;
    double millis = 0;
    bool ok() const noexcept { return error.empty() && status >= 200 && status < 300; }
};

/** Linux (curl): JUCE's curl backend waits in select() for as long as curl's connect timeout while a TCP connect is
    pending, and cancel() cannot cut that short — so first check that the server answers at all, in 0.5 s attempts that
    look at the cancel flag in between. Elsewhere (NSURLSession, WinINet) cancel() interrupts a connect: no-op. */
inline bool preflight (const juce::String& url, Cancel* cancel, int timeoutMs, std::string& err)
{
   #if JUCE_LINUX || JUCE_BSD
    const juce::URL u (url);
    const auto host = u.getDomain();
    int port = u.getPort();
    if (port <= 0) port = u.getScheme().equalsIgnoreCase ("https") ? 443 : 80;
    if (host.isEmpty()) { err = "bad URL"; return false; }
    const auto t0 = std::chrono::steady_clock::now();
    auto ms = [&] { return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count(); };
    for (;;)
    {
        if (cancel != nullptr && cancel->cancelled()) { err = "cancelled"; return false; }
        const double a = ms();
        juce::StreamingSocket probe;
        if (probe.connect (host, port, 500)) return true;
        if (ms() - a < 400) { err = "could not connect (refused or unknown host)"; return false; }   // a definite no
        if (ms() > timeoutMs) { err = "could not connect (timeout)"; return false; }
    }
   #else
    juce::ignoreUnused (url, cancel, timeoutMs, err);
    return true;
   #endif
}

/** one GET. connectTimeoutMs also bounds every wait for data; totalSeconds bounds the whole transfer. */
inline Response get (const juce::String& url, const juce::String& accept, Cancel* cancel = nullptr,
                     int connectTimeoutMs = 10000, double totalSeconds = 45.0, size_t maxBytes = (size_t) 16 << 20)
{
    Response r;
    const auto t0 = std::chrono::steady_clock::now();
    auto elapsed = [&] { return std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count(); };
    if (cancel != nullptr && cancel->cancelled()) { r.error = "cancelled"; return r; }
    if (! preflight (url, cancel, connectTimeoutMs, r.error)) { r.millis = elapsed() * 1000; return r; }
    juce::WebInputStream s (juce::URL (url), false);
    s.withExtraHeaders (juce::String ("User-Agent: ") + userAgent() + "\r\nAccept: " + accept + "\r\nCache-Control: no-cache")
     .withConnectionTimeout (connectTimeoutMs)
     .withNumRedirectsToFollow (5);
    if (cancel != nullptr && ! cancel->attach (&s)) { r.error = "cancelled"; return r; }
    struct Detach { Cancel* c; juce::WebInputStream* s; ~Detach() { if (c != nullptr) c->detach (s); } } detach { cancel, &s };
    const bool connected = s.connect (nullptr);
    r.status = s.getStatusCode();
    r.headers = s.getResponseHeaders();
    if (cancel != nullptr && cancel->cancelled()) { r.error = "cancelled"; return r; }
    if (! connected || s.isError())
    {
        r.error = r.status > 0 ? "HTTP " + std::to_string (r.status) : "could not connect (offline, DNS or timeout)";
        r.millis = elapsed() * 1000; return r;
    }
    std::string body;
    char buf[16384];
    for (;;)
    {
        const int n = s.read (buf, (int) sizeof (buf));
        if (n <= 0) break;
        body.append (buf, (size_t) n);
        if (body.size() > maxBytes) { r.error = "response too large"; break; }
        if (elapsed() > totalSeconds) { r.error = "transfer timed out"; break; }
        if (cancel != nullptr && cancel->cancelled()) { r.error = "cancelled"; break; }
    }
    r.body = std::move (body);
    r.millis = elapsed() * 1000;
    if (r.error.empty() && (r.status < 200 || r.status >= 300))
    {
        r.error = "HTTP " + std::to_string (r.status);
        // problem+json: {"title": ..., "detail": ...}
        const auto j = juce::JSON::parse (juce::String::fromUTF8 (r.body.data(), (int) std::min<size_t> (r.body.size(), 65536)));
        if (j.isObject() && j["detail"].isString()) r.error += ": " + j["detail"].toString().toStdString();
    }
    return r;
}

//==============================================================================
/** write atomically (temp file + rename) so a crash never leaves half a cache file */
inline bool writeFile (const juce::File& f, const std::string& data)
{
    if (! f.getParentDirectory().createDirectory()) return false;
    const auto tmp = f.getSiblingFile (f.getFileName() + ".part");
    if (! tmp.replaceWithData (data.data(), data.size())) return false;
    return tmp.moveFileTo (f);
}
inline bool readFile (const juce::File& f, std::string& data, double* modifiedUnix = nullptr)
{
    if (! f.existsAsFile()) return false;
    juce::MemoryBlock mb;
    if (! f.loadFileAsData (mb)) return false;
    data.assign ((const char*) mb.getData(), mb.getSize());
    if (modifiedUnix != nullptr) *modifiedUnix = (double) f.getLastModificationTime().toMilliseconds() / 1000.0;
    return true;
}

//==============================================================================
// defensive JSON access: missing keys, nulls and wrong types never throw or crash
inline const juce::var& at (const juce::var& v, const char* key) noexcept
{
    static const juce::var none;
    if (! v.isObject()) return none;
    return v[juce::Identifier (key)];
}
inline const juce::var& at (const juce::var& v, int index) noexcept
{
    static const juce::var none;
    if (! v.isArray() || index < 0 || index >= v.size()) return none;
    return v[index];
}
inline double num (const juce::var& v) noexcept
{
    if (v.isInt() || v.isInt64() || v.isDouble()) { const double d = (double) v; return std::isfinite (d) ? d : kNaN; }
    if (v.isBool()) return (bool) v ? 1.0 : 0.0;
    if (v.isString())
    {
        const auto s = v.toString().trim();
        if (s.isNotEmpty() && s.containsOnly ("0123456789.-+eE")) return s.getDoubleValue();
    }
    return kNaN;
}
inline std::string str (const juce::var& v)
{
    if (v.isString()) return v.toString().toStdString();
    if (v.isInt() || v.isInt64() || v.isDouble()) return v.toString().toStdString();
    if (v.isBool()) return (bool) v ? "true" : "false";
    return {};
}
inline double time (const juce::var& v) noexcept
{
    if (v.isInt() || v.isInt64() || v.isDouble()) return (double) v;   // unixtime
    double t = kNaN;
    if (v.isString()) { const auto s = v.toString().toStdString(); if (! parseIsoTime (s, t)) t = kNaN; }
    return t;
}
inline std::vector<std::string> strings (const juce::var& v)
{
    std::vector<std::string> out;
    if (v.isArray()) for (int i = 0; i < v.size(); ++i) { auto s = str (v[i]); if (! s.empty()) out.push_back (s); }
    else if (v.isString()) out.push_back (str (v));
    return out;
}
inline juce::var parseJson (const std::string& text)
{
    if (text.empty()) return {};
    juce::var out;
    const auto res = juce::JSON::parse (juce::String::fromUTF8 (text.data(), (int) text.size()), out);
    return res.wasOk() ? out : juce::var();
}
} // namespace ns::weather::net
