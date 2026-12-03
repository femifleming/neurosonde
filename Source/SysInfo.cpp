// (1.3) the process's resident memory, for the health panel. Its own file: <windows.h> must never reach the shared
// headers (its near / far macros break them).
#include <cstdint>
#include <cstdio>   // (snprintf, on every platform: Windows CI failed without it)
#if defined (_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #include <winsock2.h>
 #include <ws2tcpip.h>
 #include <windows.h>
 #include <psapi.h>
 #pragma comment (lib, "psapi.lib")
 #pragma comment (lib, "ws2_32.lib")
#elif defined (__APPLE__)
 #include <mach/mach.h>
#else
 #include <cstdio>
 #include <unistd.h>
#endif

namespace ns
{
/** resident set size in bytes (0 if the system will not say) */
uint64_t processResidentBytes()
{
#if defined (_WIN32)
    PROCESS_MEMORY_COUNTERS pmc {};
    if (GetProcessMemoryInfo (GetCurrentProcess(), &pmc, sizeof (pmc))) return (uint64_t) pmc.WorkingSetSize;
    return 0;
#elif defined (__APPLE__)
    mach_task_basic_info info {}; mach_msg_type_number_t n = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info (mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t) &info, &n) == KERN_SUCCESS) return (uint64_t) info.resident_size;
    return 0;
#else
    long pages = 0, res = 0;
    if (FILE* f = std::fopen ("/proc/self/statm", "r")) { if (std::fscanf (f, "%ld %ld", &pages, &res) != 2) res = 0; std::fclose (f); }
    return (uint64_t) res * (uint64_t) sysconf (_SC_PAGESIZE);
#endif
}

/** (1.3) Windows only: does host:port refuse a TCP connection? juce::StreamingSocket's timed connect waits on select()
    without an exception set, and Windows reports a refused non-blocking connect only there: every refused attempt
    waited out the whole timeout (CI's RadioTest: 22.9 s to pass two dead receivers instead of under 14). This probe
    watches both sets, so a refusal is known at once. Everywhere else (and on any doubt) it says "not refused". */
bool tcpRefusedFast (const char* host, int port, int timeoutMs)
{
#if defined (_WIN32)
    addrinfo hints {}; hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    char portStr[16]; std::snprintf (portStr, sizeof portStr, "%d", port);
    if (getaddrinfo (host, portStr, &hints, &res) != 0 || res == nullptr) return false;
    bool refused = false;
    SOCKET s = socket (res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s != INVALID_SOCKET)
    {
        u_long nb = 1; ioctlsocket (s, FIONBIO, &nb);
        if (connect (s, res->ai_addr, (int) res->ai_addrlen) == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK)
        {
            fd_set w, e; FD_ZERO (&w); FD_ZERO (&e); FD_SET (s, &w); FD_SET (s, &e);
            timeval tv { timeoutMs / 1000, (timeoutMs % 1000) * 1000 };
            if (select (0, nullptr, &w, &e, &tv) > 0 && FD_ISSET (s, &e)) refused = true;
        }
        closesocket (s);
    }
    freeaddrinfo (res);
    return refused;
#else
    (void) host; (void) port; (void) timeoutMs;
    return false;
#endif
}
}
