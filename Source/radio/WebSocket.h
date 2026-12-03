// Neurosonde radio — networking over juce::StreamingSocket: a small RFC 6455 WebSocket (client, and the
// server side the tests use), and a plain HTTP/1.1 GET (redirects, chunked bodies, a size cap, cancellable).
// No TLS: KiwiSDRs speak plain http; an https URL is handed to juce::URL instead (the system's TLS on the Mac
// and Windows). Also: a background job that can always be abandoned quickly (see Job).
#pragma once
#include <juce_core/juce_core.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#if defined(__linux__) || defined(__APPLE__)
 #include <sys/socket.h>   // send (MSG_NOSIGNAL) / SO_NOSIGPIPE: a closed peer must not raise SIGPIPE in the host
#endif

namespace ns::radio::net
{
inline int64_t nowMs() { return (int64_t) juce::Time::getMillisecondCounterHiRes(); }
inline std::string toLower (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; }
inline std::string trim (const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace ((unsigned char) s[a])) ++a;
    while (b > a && std::isspace ((unsigned char) s[b - 1])) --b;
    return s.substr (a, b - a);
}

//==============================================================================
/** SHA-1 (only for the Sec-WebSocket-Accept check) */
inline std::array<uint8_t, 20> sha1 (const std::string& msg)
{
    uint32_t h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    std::vector<uint8_t> d (msg.begin(), msg.end());
    const uint64_t bits = (uint64_t) d.size() * 8;
    d.push_back (0x80);
    while (d.size() % 64 != 56) d.push_back (0);
    for (int i = 7; i >= 0; --i) d.push_back ((uint8_t) (bits >> (i * 8)));
    auto rol = [] (uint32_t v, int s) { return (v << s) | (v >> (32 - s)); };
    for (size_t off = 0; off < d.size(); off += 64)
    {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t) d[off + (size_t) i * 4] << 24 | (uint32_t) d[off + (size_t) i * 4 + 1] << 16 | (uint32_t) d[off + (size_t) i * 4 + 2] << 8 | d[off + (size_t) i * 4 + 3];
        for (int i = 16; i < 80; ++i) w[i] = rol (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], e4 = h[3], e = h[4];
        for (int i = 0; i < 80; ++i)
        {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | (~b & e4); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ e4; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & e4) | (c & e4); k = 0x8F1BBCDCu; }
            else             { f = b ^ c ^ e4; k = 0xCA62C1D6u; }
            const uint32_t t = rol (a, 5) + f + e + k + w[i];
            e = e4; e4 = c; c = rol (b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += e4; h[4] += e;
    }
    std::array<uint8_t, 20> out {};
    for (int i = 0; i < 5; ++i) for (int j = 0; j < 4; ++j) out[(size_t) (i * 4 + j)] = (uint8_t) (h[i] >> (24 - j * 8));
    return out;
}
inline std::string base64 (const uint8_t* d, size_t n)
{
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string s;
    for (size_t i = 0; i < n; i += 3)
    {
        const uint32_t v = (uint32_t) d[i] << 16 | (i + 1 < n ? (uint32_t) d[i + 1] << 8 : 0u) | (i + 2 < n ? d[i + 2] : 0u);
        s += t[(v >> 18) & 63]; s += t[(v >> 12) & 63];
        s += i + 1 < n ? t[(v >> 6) & 63] : '=';
        s += i + 2 < n ? t[v & 63] : '=';
    }
    return s;
}
inline std::string websocketAccept (const std::string& key)
{
    const auto h = sha1 (key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
    return base64 (h.data(), h.size());
}

//==============================================================================
struct Url
{
    std::string scheme = "http", host, path = "/";
    int port = 80;
    bool valid = false;
    std::string hostPort() const { return (port == 80 && scheme == "http") ? host : host + ":" + std::to_string (port); }
    std::string str() const { return scheme + "://" + hostPort() + path; }
    std::string base() const { return scheme + "://" + hostPort(); }
};
/** "host", "host:port", "http://host:port/path", "ws://...", "https://..." */
inline Url parseUrl (std::string s)
{
    Url u;
    s = trim (s);
    if (s.empty()) return u;
    const auto sch = s.find ("://");
    if (sch != std::string::npos) { u.scheme = toLower (s.substr (0, sch)); s = s.substr (sch + 3); }
    if (u.scheme == "ws") u.scheme = "http";
    if (u.scheme == "wss") u.scheme = "https";
    u.port = u.scheme == "https" ? 443 : 80;
    const auto slash = s.find ('/');
    std::string hp = slash == std::string::npos ? s : s.substr (0, slash);
    u.path = slash == std::string::npos ? "/" : s.substr (slash);
    const auto at = hp.rfind ('@'); if (at != std::string::npos) hp = hp.substr (at + 1);
    if (! hp.empty() && hp[0] == '[')        // [ipv6]:port
    {
        const auto close = hp.find (']');
        if (close == std::string::npos) return u;
        u.host = hp.substr (1, close - 1);
        if (close + 2 < hp.size() && hp[close + 1] == ':') u.port = std::atoi (hp.c_str() + close + 2);
    }
    else
    {
        const auto colon = hp.rfind (':');
        if (colon != std::string::npos && hp.find (':') == colon) { u.host = hp.substr (0, colon); u.port = std::atoi (hp.c_str() + colon + 1); }
        else u.host = hp;
    }
    u.valid = ! u.host.empty() && u.port > 0 && u.port < 65536 && (u.scheme == "http" || u.scheme == "https");
    return u;
}
inline Url resolve (const Url& base, const std::string& location)
{
    if (location.find ("://") != std::string::npos) return parseUrl (location);
    Url u = base;
    if (! location.empty() && location[0] == '/') u.path = location;
    else { const auto p = base.path.rfind ('/'); u.path = base.path.substr (0, p + 1) + location; }
    return u;
}

/** a cancellation test: returns true when the caller wants to give up */
using CancelFn = std::function<bool()>;

/** Connects with a deadline, in slices so a cancel is noticed. (DNS lookups cannot be interrupted.) */
} // namespace ns::radio::net
namespace ns { bool tcpRefusedFast (const char* host, int port, int timeoutMs); }   // Source/SysInfo.cpp (Windows only)
namespace ns::radio::net
{
inline bool connectSocket (juce::StreamingSocket& s, const Url& u, int timeoutMs, const CancelFn& cancel)
{
    if (cancel && cancel()) return false;
    // (1.3) Windows: a refused connection is known at once instead of after the whole timeout (see tcpRefusedFast)
    if (ns::tcpRefusedFast (u.host.c_str(), u.port, std::max (200, timeoutMs))) return false;
    return s.connect (u.host, u.port, std::max (200, timeoutMs));
}

/** write everything or fail by the deadline */
inline bool writeAll (juce::StreamingSocket& s, const void* data, size_t n, int timeoutMs = 3000)
{
    const auto* p = static_cast<const char*> (data);
    const int64_t end = nowMs() + timeoutMs;
    while (n > 0)
    {
       #if defined(__linux__)
        // (JUCE's write() would raise SIGPIPE when the receiver has closed the connection: that kills the host
        // process. MSG_NOSIGNAL makes it an error return instead. Windows has no SIGPIPE.)
        const int h = s.getRawSocketHandle();
        const int w = h >= 0 ? (int) ::send (h, p, std::min<size_t> (n, 1 << 16), MSG_NOSIGNAL) : -1;
       #elif defined(__APPLE__)
        // (1.3: macOS has no MSG_NOSIGNAL and JUCE's StreamingSocket does not set SO_NOSIGPIPE, as 1.2 assumed: a
        // receiver hanging up mid-write raised SIGPIPE and killed the host — CI's RadioTest died of it. The socket
        // option makes it an error return.)
        const int h = s.getRawSocketHandle();
        if (h >= 0) { int one = 1; setsockopt (h, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one); }
        const int w = h >= 0 ? (int) ::send (h, p, std::min<size_t> (n, 1 << 16), 0) : -1;
       #else
        const int w = s.write (p, (int) std::min<size_t> (n, 1 << 16));
       #endif
        if (w > 0) { p += w; n -= (size_t) w; continue; }
        if (! s.isConnected() || nowMs() > end) return false;
        s.waitUntilReady (false, 20);
    }
    return true;
}

/** reads the HTTP head (up to the blank line) into head; extra bytes after it go to rest */
inline bool readHead (juce::StreamingSocket& s, std::string& head, std::string& rest, int timeoutMs, const CancelFn& cancel)
{
    const int64_t end = nowMs() + timeoutMs;
    std::string buf;
    char tmp[4096];
    while (true)
    {
        const auto p = buf.find ("\r\n\r\n");
        if (p != std::string::npos) { head = buf.substr (0, p + 2); rest = buf.substr (p + 4); return true; }
        if (buf.size() > 65536 || nowMs() > end || (cancel && cancel())) return false;
        const int r = s.waitUntilReady (true, 50);
        if (r < 0) return false;
        if (r == 0) continue;
        const int n = s.read (tmp, (int) sizeof tmp, false);
        if (n <= 0) return false;
        buf.append (tmp, (size_t) n);
    }
}
inline int statusOf (const std::string& head)
{
    const auto sp = head.find (' ');
    return sp == std::string::npos ? 0 : std::atoi (head.c_str() + sp + 1);
}
inline std::string headerOf (const std::string& head, const std::string& name)
{
    const std::string want = toLower (name) + ":";
    size_t pos = head.find ("\r\n");
    while (pos != std::string::npos && pos + 2 < head.size())
    {
        const size_t next = head.find ("\r\n", pos + 2);
        const std::string line = head.substr (pos + 2, (next == std::string::npos ? head.size() : next) - pos - 2);
        if (toLower (line.substr (0, want.size())) == want) return trim (line.substr (want.size()));
        pos = next;
    }
    return {};
}

//==============================================================================
struct HttpResult
{
    int status = 0;
    std::string body, error;
    Url finalUrl;
    bool ok() const { return status >= 200 && status < 300 && error.empty(); }
};

/** https via juce::URL (system TLS; not available on Linux builds without curl) */
inline HttpResult httpsGet (const std::string& url, int timeoutMs, size_t maxBytes, const std::string& agent)
{
    HttpResult res;
    res.finalUrl = parseUrl (url);
    int status = 0;
    juce::StringPairArray headers;
    auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                    .withConnectionTimeoutMs (timeoutMs).withNumRedirectsToFollow (5).withStatusCode (&status)
                    .withExtraHeaders ("User-Agent: " + juce::String (agent)).withResponseHeaders (&headers);
    auto stream = juce::URL (juce::String (url)).createInputStream (opts);
    if (stream == nullptr) { res.error = "could not open " + url + " (https needs the system's TLS)"; return res; }
    juce::MemoryOutputStream mo;
    char tmp[16384];
    while (! stream->isExhausted())
    {
        const int n = stream->read (tmp, (int) sizeof tmp);
        if (n <= 0) break;
        mo.write (tmp, (size_t) n);
        if (mo.getDataSize() > maxBytes) { res.error = "response too large"; return res; }
    }
    res.status = status == 0 ? 200 : status;
    res.body.assign ((const char*) mo.getData(), mo.getDataSize());
    return res;
}

/** GET a URL over plain HTTP/1.1, following redirects (to https too). Cancellable between reads. */
inline HttpResult httpGet (const std::string& url, int timeoutMs = 8000, const CancelFn& cancel = {},
                           size_t maxBytes = (size_t) 16 << 20, const std::string& agent = "Neurosonde")
{
    HttpResult res;
    Url u = parseUrl (url);
    for (int redirects = 0; redirects < 6; ++redirects)
    {
        if (! u.valid) { res.error = "bad address: " + url; return res; }
        if (u.scheme == "https") return httpsGet (u.str(), timeoutMs, maxBytes, agent);
        res.finalUrl = u;
        juce::StreamingSocket s;
        if (! connectSocket (s, u, std::min (timeoutMs, 6000), cancel))
        {
            res.error = (cancel && cancel()) ? "cancelled" : "could not connect to " + u.hostPort();
            return res;
        }
        const std::string req = "GET " + u.path + " HTTP/1.1\r\nHost: " + u.hostPort() + "\r\nUser-Agent: " + agent
                              + "\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n";
        if (! writeAll (s, req.data(), req.size())) { res.error = "could not send the request"; return res; }
        std::string head, body;
        if (! readHead (s, head, body, timeoutMs, cancel)) { res.error = (cancel && cancel()) ? "cancelled" : "no answer from " + u.hostPort(); return res; }
        res.status = statusOf (head);
        if (res.status >= 300 && res.status < 400)
        {
            const auto loc = headerOf (head, "Location");
            if (loc.empty()) { res.error = "redirect without a location"; return res; }
            u = resolve (u, loc);
            continue;
        }
        // body: Content-Length, chunked, or up to the close
        const bool chunked = toLower (headerOf (head, "Transfer-Encoding")).find ("chunked") != std::string::npos;
        const auto cl = headerOf (head, "Content-Length");
        const long long want = cl.empty() ? -1 : std::atoll (cl.c_str());
        const int64_t end = nowMs() + timeoutMs;
        char tmp[16384];
        while (want < 0 || (long long) body.size() < want)
        {
            if (body.size() > maxBytes) { res.error = "response too large"; return res; }
            if (nowMs() > end) { res.error = "timed out reading from " + u.hostPort(); return res; }
            if (cancel && cancel()) { res.error = "cancelled"; return res; }
            const int r = s.waitUntilReady (true, 50);
            if (r < 0) break;
            if (r == 0) continue;
            const int n = s.read (tmp, (int) sizeof tmp, false);
            if (n <= 0) break;
            body.append (tmp, (size_t) n);
            if (chunked && body.size() >= 5 && body.compare (body.size() - 5, 5, "0\r\n\r\n") == 0) break;
        }
        if (chunked)
        {
            std::string out; size_t p = 0;
            while (p < body.size())
            {
                const auto le = body.find ("\r\n", p);
                if (le == std::string::npos) break;
                const size_t n = (size_t) std::strtoul (body.substr (p, le - p).c_str(), nullptr, 16);
                if (n == 0) break;
                out.append (body, le + 2, std::min (n, body.size() - (le + 2)));
                p = le + 2 + n + 2;
            }
            body.swap (out);
        }
        else if (want >= 0 && (long long) body.size() > want) body.resize ((size_t) want);
        res.body.swap (body);
        return res;
    }
    res.error = "too many redirects";
    return res;
}

//==============================================================================
/** RFC 6455 WebSocket over a StreamingSocket. One thread uses it at a time (it is not internally locked). */
class WebSocket
{
public:
    struct Message
    {
        bool binary = false;
        std::vector<uint8_t> data;
        std::string text() const { return std::string (data.begin(), data.end()); }
    };
    enum { kClosed = -1, kTimeout = 0, kMessage = 1 };

    ~WebSocket() { close(); }

    /** client handshake (follows up to 4 redirects; keeps the path's case if a redirect only changes it) */
    bool connect (const Url& start, int timeoutMs, const CancelFn& cancel, std::string& error)
    {
        close();
        Url u = start;
        for (int hop = 0; hop < 5; ++hop)
        {
            if (u.scheme != "http") { error = "the receiver redirected to " + u.str() + " (secure websockets are not supported)"; return false; }
            sock = std::make_unique<juce::StreamingSocket>();
            if (! connectSocket (*sock, u, timeoutMs, cancel))
            {
                error = (cancel && cancel()) ? "cancelled" : "could not connect to " + u.hostPort();
                sock.reset(); return false;
            }
            juce::Random keyRandom;
            uint8_t k[16]; for (auto& b : k) b = (uint8_t) keyRandom.nextInt (256);
            const std::string key = base64 (k, 16);
            const std::string req = "GET " + u.path + " HTTP/1.1\r\nHost: " + u.hostPort() + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                                    "Sec-WebSocket-Key: " + key + "\r\nSec-WebSocket-Version: 13\r\nOrigin: http://" + u.hostPort()
                                  + "\r\nUser-Agent: Neurosonde\r\n\r\n";
            std::string head, rest;
            if (! writeAll (*sock, req.data(), req.size()) || ! readHead (*sock, head, rest, timeoutMs, cancel))
            {
                error = (cancel && cancel()) ? "cancelled" : "no websocket answer from " + u.hostPort();
                sock.reset(); return false;
            }
            const int st = statusOf (head);
            if (st >= 300 && st < 400)
            {
                const auto loc = headerOf (head, "Location");
                Url next = resolve (u, loc);
                if (toLower (next.path) == toLower (u.path)) next.path = u.path;
                sock.reset();
                if (loc.empty() || ! next.valid) { error = "bad redirect from " + u.hostPort(); return false; }
                u = next;
                continue;
            }
            if (st != 101) { error = "the receiver refused the connection (HTTP " + std::to_string (st) + ")"; sock.reset(); return false; }
            if (headerOf (head, "Sec-WebSocket-Accept") != websocketAccept (key)) { error = "bad websocket handshake"; sock.reset(); return false; }
            in.assign (rest.begin(), rest.end());
            url = u; client = true; open = true; closeCode = 0; closeReason.clear();
            return true;
        }
        error = "too many redirects";
        return false;
    }

    /** server side, for tests: completes the handshake on an accepted socket; returns the request path */
    bool accept (std::unique_ptr<juce::StreamingSocket> s, std::string& path, int timeoutMs = 3000)
    {
        close();
        sock = std::move (s);
        std::string head, rest;
        if (! readHead (*sock, head, rest, timeoutMs, {})) { sock.reset(); return false; }
        const auto sp1 = head.find (' '), sp2 = head.find (' ', sp1 + 1);
        path = sp1 == std::string::npos ? std::string() : head.substr (sp1 + 1, sp2 - sp1 - 1);
        lastRequestHead = head;
        const auto key = headerOf (head, "Sec-WebSocket-Key");
        if (key.empty()) { pending = rest; return false; }     // a plain HTTP request: the caller may answer it
        const std::string resp = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "
                               + websocketAccept (key) + "\r\n\r\n";
        if (! writeAll (*sock, resp.data(), resp.size())) { sock.reset(); return false; }
        in.assign (rest.begin(), rest.end());
        client = false; open = true;
        return true;
    }
    /** after a failed accept(): the raw socket, to answer a plain HTTP request */
    juce::StreamingSocket* rawSocket() { return sock.get(); }
    std::string lastRequestHead, pending;

    bool isOpen() const { return open && sock != nullptr; }
    const Url& connectedUrl() const { return url; }

    bool sendText (const std::string& t) { return sendFrame (0x1, t.data(), t.size()); }
    bool sendBinary (const void* d, size_t n) { return sendFrame (0x2, d, n); }
    bool sendPing() { return sendFrame (0x9, nullptr, 0); }

    /** waits up to timeoutMs for one whole message (answers pings, handles close and fragments) */
    int receive (Message& m, int timeoutMs)
    {
        if (! isOpen()) return kClosed;
        const int64_t end = nowMs() + std::max (0, timeoutMs);
        while (true)
        {
            int got = parseOne (m);
            if (got != kTimeout) return got;
            const int left = (int) std::max<int64_t> (0, end - nowMs());
            const int r = sock->waitUntilReady (true, std::min (left, 50));
            if (r < 0) { open = false; return kClosed; }
            if (r > 0)
            {
                uint8_t tmp[32768];
                const int n = sock->read (tmp, (int) sizeof tmp, false);
                if (n <= 0) { open = false; closeReason = closeReason.empty() ? "connection closed" : closeReason; return kClosed; }
                in.insert (in.end(), tmp, tmp + n);
                if (in.size() > ((size_t) 64 << 20)) { open = false; closeReason = "message too large"; return kClosed; }
                continue;
            }
            if (nowMs() >= end) return kTimeout;
        }
    }

    void close (int code = 1000)
    {
        if (sock != nullptr)
        {
            if (open) { uint8_t c[2] = { (uint8_t) (code >> 8), (uint8_t) code }; sendFrame (0x8, c, 2); }
            sock->close();
            sock.reset();
        }
        open = false; in.clear(); frag.clear();
    }

    int closeCode = 0;
    std::string closeReason;

private:
    bool sendFrame (int opcode, const void* data, size_t n)
    {
        if (sock == nullptr || ! sock->isConnected()) return false;
        std::vector<uint8_t> f;
        f.reserve (n + 14);
        f.push_back ((uint8_t) (0x80 | opcode));
        const uint8_t maskBit = client ? 0x80 : 0;
        if (n < 126) f.push_back ((uint8_t) (maskBit | n));
        else if (n < 65536) { f.push_back ((uint8_t) (maskBit | 126)); f.push_back ((uint8_t) (n >> 8)); f.push_back ((uint8_t) n); }
        else { f.push_back ((uint8_t) (maskBit | 127)); for (int i = 7; i >= 0; --i) f.push_back ((uint8_t) ((uint64_t) n >> (i * 8))); }
        const auto* p = static_cast<const uint8_t*> (data);
        if (client)
        {
            uint8_t mk[4]; for (auto& b : mk) b = (uint8_t) rnd.nextInt (256);
            f.insert (f.end(), mk, mk + 4);
            for (size_t i = 0; i < n; ++i) f.push_back ((uint8_t) (p[i] ^ mk[i & 3]));
        }
        else if (n > 0) f.insert (f.end(), p, p + n);
        if (! writeAll (*sock, f.data(), f.size())) { open = false; return false; }
        return true;
    }
    /** parses one frame from the buffer: kMessage, kTimeout (need more) or kClosed */
    int parseOne (Message& m)
    {
        while (true)
        {
            if (in.size() < 2) return kTimeout;
            const uint8_t b0 = in[0], b1 = in[1];
            size_t len = b1 & 0x7f, off = 2;
            if (len == 126) { if (in.size() < 4) return kTimeout; len = (size_t) in[2] << 8 | in[3]; off = 4; }
            else if (len == 127)
            {
                if (in.size() < 10) return kTimeout;
                uint64_t l = 0; for (int i = 0; i < 8; ++i) l = l << 8 | in[(size_t) (2 + i)];
                if (l > ((uint64_t) 64 << 20)) { open = false; closeReason = "frame too large"; return kClosed; }
                len = (size_t) l; off = 10;
            }
            const bool masked = (b1 & 0x80) != 0;
            uint8_t mk[4] = {};
            if (masked) { if (in.size() < off + 4) return kTimeout; std::memcpy (mk, &in[off], 4); off += 4; }
            if (in.size() < off + len) return kTimeout;
            std::vector<uint8_t> payload (in.begin() + (long) off, in.begin() + (long) (off + len));
            if (masked) for (size_t i = 0; i < len; ++i) payload[i] ^= mk[i & 3];
            in.erase (in.begin(), in.begin() + (long) (off + len));
            const int op = b0 & 0x0f;
            const bool fin = (b0 & 0x80) != 0;
            if (op == 0x8)
            {
                closeCode = payload.size() >= 2 ? (payload[0] << 8 | payload[1]) : 1005;
                if (payload.size() > 2) closeReason.assign (payload.begin() + 2, payload.end());
                if (closeReason.empty()) closeReason = "closed by the other side";
                close (closeCode == 1005 ? 1000 : closeCode);
                return kClosed;
            }
            if (op == 0x9) { sendFrame (0xA, payload.data(), payload.size()); continue; }
            if (op == 0xA) continue;
            if (op == 0x1 || op == 0x2) { fragOp = op; frag = std::move (payload); }
            else if (op == 0x0) frag.insert (frag.end(), payload.begin(), payload.end());
            else continue;
            if (! fin) continue;
            m.binary = fragOp == 0x2;
            m.data.swap (frag);
            frag.clear();
            return kMessage;
        }
    }

    std::unique_ptr<juce::StreamingSocket> sock;
    std::vector<uint8_t> in, frag;
    int fragOp = 0x2;
    bool client = true, open = false;
    Url url;
    juce::Random rnd;
};

//==============================================================================
/** A background job on its own thread, with a shared cancel flag. Destroying the Job asks it to stop and
    waits up to ~1.5 s; a job stuck in a DNS lookup is then left to finish on its own (it only touches state
    it holds through shared_ptrs), so closing a plug-in never hangs. */
class Job
{
public:
    Job() = default;
    template <class Fn>
    explicit Job (Fn&& fn) { start (std::forward<Fn> (fn)); }
    Job (const Job&) = delete;
    Job& operator= (const Job&) = delete;
    ~Job() { stop(); }

    /** fn (const std::atomic<bool>& cancelled) */
    template <class Fn>
    void start (Fn&& fn)
    {
        stop();
        st = std::make_shared<State>();
        auto s = st;
        th = std::thread ([s, f = std::forward<Fn> (fn)]() mutable
        {
            f (s->cancel);
            std::lock_guard<std::mutex> l (s->m);
            s->done = true;
            s->cv.notify_all();
        });
    }
    bool running() const { if (! st) return false; std::lock_guard<std::mutex> l (st->m); return ! st->done; }
    /** sets the cancel flag without waiting */
    void requestStop() { if (st) st->cancel = true; }
    void stop (int waitMs = 1500)
    {
        if (! th.joinable()) return;
        st->cancel = true;
        std::unique_lock<std::mutex> l (st->m);
        const bool finished = st->cv.wait_for (l, std::chrono::milliseconds (waitMs), [this] { return st->done; });
        l.unlock();
        if (finished) th.join(); else th.detach();
    }

private:
    struct State { std::atomic<bool> cancel { false }; std::mutex m; std::condition_variable cv; bool done = false; };
    std::shared_ptr<State> st;
    std::thread th;
};
} // namespace ns::radio::net
