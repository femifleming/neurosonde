// (1.3) the process's resident memory, for the health panel. Its own file: <windows.h> must never reach the shared
// headers (its near / far macros break them).
#include <cstdint>
#if defined (_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <psapi.h>
 #pragma comment (lib, "psapi.lib")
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
}
