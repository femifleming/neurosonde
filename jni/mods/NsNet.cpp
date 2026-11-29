// HTTP(S) for Neurosonde's radio + weather code (juce::URL / juce::WebInputStream in the shim).
// Android: the tablet's native side has no TLS, so every request goes through Java (com.femi.tafel.apps.NeuroNet:
// HttpURLConnection with TLS 1.2 and Tafel's bundled roots), streamed: open -> read chunks -> close, from any native
// thread (attached to the VM on first use, detached when the thread ends). KiwiSDR's own websockets don't come here:
// they are plain ws:// on native sockets (WebSocket.h).
// Host tests: curl.
#include "ns_juce/juce_shim.h"

#ifdef __ANDROID__
#include <jni.h>
#include <android/log.h>

namespace
{
JavaVM* gVm = nullptr;
jclass gCls = nullptr;
jmethodID mOpen = nullptr, mStatus = nullptr, mHeaders = nullptr, mError = nullptr, mRead = nullptr, mClose = nullptr, mCancel = nullptr, mBrowser = nullptr;
pthread_key_t gKey;

JNIEnv* env()
{
    if (gVm == nullptr) return nullptr;
    JNIEnv* e = nullptr;
    if (gVm->GetEnv ((void**) &e, JNI_VERSION_1_6) == JNI_OK) return e;
    if (gVm->AttachCurrentThread (&e, nullptr) != JNI_OK) return nullptr;
    pthread_setspecific (gKey, e);   // detach when this thread ends
    return e;
}

std::string jstr (JNIEnv* e, jstring s)
{
    if (s == nullptr) return {};
    const char* c = e->GetStringUTFChars (s, nullptr);
    std::string o (c != nullptr ? c : "");
    if (c != nullptr) e->ReleaseStringUTFChars (s, c);
    e->DeleteLocalRef (s);
    return o;
}

void install()
{
    auto& b = juce::netBridge();
    b.open = [] (const std::string& url, const std::string& headers, int timeoutMs, int redirects, int& status, std::map<std::string, std::string>& hdr, std::string& error) -> int
    {
        JNIEnv* e = env();
        if (e == nullptr) { error = "no java"; return -1; }
        jstring ju = e->NewStringUTF (url.c_str()), jh = e->NewStringUTF (headers.c_str());
        const int h = e->CallStaticIntMethod (gCls, mOpen, ju, jh, (jint) timeoutMs, (jint) redirects);
        e->DeleteLocalRef (ju); e->DeleteLocalRef (jh);
        if (e->ExceptionCheck()) { e->ExceptionClear(); error = "java exception"; return -1; }
        status = e->CallStaticIntMethod (gCls, mStatus, (jint) h);
        const std::string hs = jstr (e, (jstring) e->CallStaticObjectMethod (gCls, mHeaders, (jint) h));
        size_t p = 0;
        while (p < hs.size())
        {
            const size_t nl = hs.find ('\n', p);
            const std::string line = hs.substr (p, nl == std::string::npos ? std::string::npos : nl - p);
            const size_t c = line.find (':');
            if (c != std::string::npos) { std::string v = line.substr (c + 1); while (! v.empty() && v[0] == ' ') v.erase (0, 1); hdr[line.substr (0, c)] = v; }
            if (nl == std::string::npos) break;
            p = nl + 1;
        }
        if (h < 0 || status <= 0) { error = jstr (e, (jstring) e->CallStaticObjectMethod (gCls, mError, (jint) h)); if (error.empty()) error = "could not connect"; }
        return status > 0 ? h : -1;
    };
    b.read = [] (int h, char* buf, int n) -> int
    {
        JNIEnv* e = env();
        if (e == nullptr || h < 0) return -1;
        jbyteArray arr = e->NewByteArray (n);
        const int r = e->CallStaticIntMethod (gCls, mRead, (jint) h, arr);
        if (e->ExceptionCheck()) { e->ExceptionClear(); e->DeleteLocalRef (arr); return -1; }
        if (r > 0) e->GetByteArrayRegion (arr, 0, r, (jbyte*) buf);
        e->DeleteLocalRef (arr);
        return r;
    };
    b.close = [] (int h) { if (JNIEnv* e = env()) { e->CallStaticVoidMethod (gCls, mClose, (jint) h); if (e->ExceptionCheck()) e->ExceptionClear(); } };
    b.cancel = [] (int h) { if (JNIEnv* e = env()) { e->CallStaticVoidMethod (gCls, mCancel, (jint) h); if (e->ExceptionCheck()) e->ExceptionClear(); } };
    b.openInBrowser = [] (const std::string& url) -> bool
    {
        JNIEnv* e = env();
        if (e == nullptr) return false;
        jstring ju = e->NewStringUTF (url.c_str());
        const bool ok = e->CallStaticBooleanMethod (gCls, mBrowser, ju);
        e->DeleteLocalRef (ju);
        if (e->ExceptionCheck()) { e->ExceptionClear(); return false; }
        return ok;
    };
}
}

extern "C" JNIEXPORT jint JNI_OnLoad (JavaVM* vm, void*)
{
    gVm = vm;
    pthread_key_create (&gKey, [] (void*) { if (gVm != nullptr) gVm->DetachCurrentThread(); });
    JNIEnv* e = nullptr;
    if (vm->GetEnv ((void**) &e, JNI_VERSION_1_6) != JNI_OK) return JNI_VERSION_1_6;
    // the class must be found here: native threads see only the system class loader
    jclass c = e->FindClass ("com/femi/tafel/apps/NeuroNet");
    if (c == nullptr) { e->ExceptionClear(); return JNI_VERSION_1_6; }
    gCls = (jclass) e->NewGlobalRef (c);
    mOpen = e->GetStaticMethodID (gCls, "open", "(Ljava/lang/String;Ljava/lang/String;II)I");
    mStatus = e->GetStaticMethodID (gCls, "status", "(I)I");
    mHeaders = e->GetStaticMethodID (gCls, "headers", "(I)Ljava/lang/String;");
    mError = e->GetStaticMethodID (gCls, "error", "(I)Ljava/lang/String;");
    mRead = e->GetStaticMethodID (gCls, "read", "(I[B)I");
    mClose = e->GetStaticMethodID (gCls, "close", "(I)V");
    mCancel = e->GetStaticMethodID (gCls, "cancel", "(I)V");
    mBrowser = e->GetStaticMethodID (gCls, "openInBrowser", "(Ljava/lang/String;)Z");
    if (e->ExceptionCheck()) { e->ExceptionClear(); return JNI_VERSION_1_6; }
    install();
    juce::appDataRoot() = "/sdcard/Tafel";
    return JNI_VERSION_1_6;
}

#else
// host tests: curl, streamed through a pipe (-i: the header blocks first; -L: follow redirects)
namespace
{
struct CurlConn { FILE* fp = nullptr; };
std::mutex gm;
std::map<int, CurlConn> gConns;
int gNext = 1;

struct Installer
{
    Installer()
    {
        auto& b = juce::netBridge();
        b.open = [] (const std::string& url, const std::string& headers, int timeoutMs, int redirects, int& status, std::map<std::string, std::string>& hdr, std::string& error) -> int
        {
            std::string cmd = "curl -s -i -L --max-redirs " + std::to_string (std::max (0, redirects)) + " --connect-timeout " + std::to_string (std::max (1, timeoutMs / 1000));
            size_t p = 0;
            while (p < headers.size())
            {
                size_t nl = headers.find ("\r\n", p);
                std::string line = headers.substr (p, nl == std::string::npos ? std::string::npos : nl - p);
                if (! line.empty()) { std::string q; for (char c : line) { if (c == '\'') q += "'\\''"; else q += c; } cmd += " -H '" + q + "'"; }
                if (nl == std::string::npos) break;
                p = nl + 2;
            }
            std::string qu; for (char c : url) { if (c == '\'') qu += "'\\''"; else qu += c; }
            cmd += " '" + qu + "'";
            FILE* fp = popen (cmd.c_str(), "r");
            if (fp == nullptr) { error = "curl"; return -1; }
            // header blocks until a non-3xx (or a 100) status
            char line[8192];
            for (;;)
            {
                if (std::fgets (line, sizeof line, fp) == nullptr) { pclose (fp); error = "no answer"; return -1; }
                int st = 0;
                if (std::sscanf (line, "HTTP/%*s %d", &st) == 1) status = st; else { pclose (fp); error = "bad answer"; return -1; }
                hdr.clear();
                while (std::fgets (line, sizeof line, fp) != nullptr)
                {
                    std::string l (line); while (! l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
                    if (l.empty()) break;
                    const size_t c = l.find (':');
                    if (c != std::string::npos) { std::string v = l.substr (c + 1); while (! v.empty() && v[0] == ' ') v.erase (0, 1); hdr[l.substr (0, c)] = v; }
                }
                if ((status >= 300 && status < 400 && hdr.count ("Location") + hdr.count ("location") > 0) || status == 100) continue;
                break;
            }
            std::lock_guard<std::mutex> l (gm);
            const int h = gNext++;
            gConns[h].fp = fp;
            return h;
        };
        b.read = [] (int h, char* buf, int n) -> int
        {
            FILE* fp; { std::lock_guard<std::mutex> l (gm); auto it = gConns.find (h); if (it == gConns.end()) return -1; fp = it->second.fp; }
            const size_t r = std::fread (buf, 1, (size_t) n, fp);
            return (int) r;
        };
        b.close = [] (int h) { std::lock_guard<std::mutex> l (gm); auto it = gConns.find (h); if (it != gConns.end()) { pclose (it->second.fp); gConns.erase (it); } };
        b.cancel = [] (int) {};
        b.openInBrowser = [] (const std::string&) { return false; };
        juce::appDataRoot() = "/tmp/tafel-host";
    }
} gInstaller;
}
#endif

// fallback for builds whose core lacks tf::threadBackground() (the core's own definition wins when it is there)
#include <sys/resource.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <sys/syscall.h>
#endif
namespace tf
{
__attribute__((weak)) void threadBackground()
{
#ifdef __ANDROID__
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#endif
}
}
