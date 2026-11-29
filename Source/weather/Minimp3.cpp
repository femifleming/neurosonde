// Neurosonde weather — the one translation unit that compiles minimp3 (lieff/minimp3, CC0; see
// third_party/minimp3/LICENSE). Every target that includes weather/WeatherRadio.h must also compile this file.
#define MINIMP3_IMPLEMENTATION
#if defined(__GNUC__) || defined(__clang__)
 #pragma GCC diagnostic push
 #pragma GCC diagnostic ignored "-Wsign-compare"
 #pragma GCC diagnostic ignored "-Wunused-parameter"
 #pragma GCC diagnostic ignored "-Wconversion"
 #pragma GCC diagnostic ignored "-Wshadow"
 #pragma GCC diagnostic ignored "-Wcast-align"
 #pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#elif defined(_MSC_VER)
 #pragma warning (push, 0)
#endif
#include "../../third_party/minimp3/minimp3.h"
#if defined(__GNUC__) || defined(__clang__)
 #pragma GCC diagnostic pop
#elif defined(_MSC_VER)
 #pragma warning (pop)
#endif
