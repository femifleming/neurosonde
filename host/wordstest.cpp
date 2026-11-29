// Neurosonde words: send patch notes as the screen does (begin, bytes, commit), check the brain reads them into axes
#include "../jni/core/Engine.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
using namespace tf;

static void cmd(Engine& e, int c, float x = 0, float y = 0, float z = 0, float w = 0)
{
    Event v {}; v.module = M_NEURO; v.type = EV_CMD; v.a = c; v.x = x; v.y = y; v.z = z; v.w = w; e.post(v);
}

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    for (int k = 1; k < M_COUNT; ++k) e.setPower(k, k == M_NEURO);
    Module* m = e.module(M_NEURO);
    const char* text = "a bright glass cathedral in the rain, slow and dreaming. not loud.";
    cmd(e, 20);
    const int n = (int)std::strlen(text);
    for (int i = 0; i < n; i += 4)
        cmd(e, 21, (unsigned char)text[i], i + 1 < n ? (unsigned char)text[i + 1] : 0, i + 2 < n ? (unsigned char)text[i + 2] : 0, i + 3 < n ? (unsigned char)text[i + 3] : 0);
    cmd(e, 22);
    int np = 0; const ParamSpec* ps = m->specs(np);
    for (int i = 0; i < np; ++i) if (!std::strcmp(ps[i].name, "read")) m->prm[i].store(0.0f);
    float buf[1024];
    for (int b = 0; b < 44100 * 3 / 512; ++b) { e.renderOffline(buf, 512); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
    const float bright = m->st[60 + 0].load(), wet = m->st[60 + 6].load(), dream = m->st[60 + 7].load(), loud = m->st[60 + 9].load(), glass = m->st[60 + 17].load();
    printf("known %.0f%% of %.0f words · bright %+.2f wet %+.2f dream %+.2f loud %+.2f glass %+.2f · engine %+.0f\n", m->st[99].load() * 100, m->st[95].load(), bright, wet, dream, loud, glass, m->st[98].load());
    const bool ok = m->st[95].load() >= 6 && bright > 0.05f && wet > 0.05f && dream > 0.05f && glass > 0.05f && loud < 0.05f;
    printf(ok ? "PASS\n" : "FAIL\n");
    return ok ? 0 : 1;
}
