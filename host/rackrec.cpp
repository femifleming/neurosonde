// Rack checks on the host (real engine, no OpenSL):
//  1. grainfield -> cassetter: cassetter's input history holds grainfield's output; freezing + exporting it
//     through readArray(1000+k) gives the recorded audio (what KitCassetterActivity writes to a tape WAV)
//  2. tap -> cassetter only: the tap's dry sound stays on the master (cassetter doesn't pass its input)
//  3. partials-style insert: a source with master off is heard only through its effect
// build: see host/build.sh (rackrec target)
#include "../jni/core/Engine.h"
#include <cstdio>
#include <cmath>

using namespace tf;

static void ev(Engine& e, int mod, int type, int a, float x, float y = 0, float z = 0)
{
    Event v {};
    v.module = (int16_t)mod; v.type = (int16_t)type; v.a = a; v.x = x; v.y = y; v.z = z;
    e.post(v);
}

static float run(Engine& e, int blocks, bool feedTap)
{
    float buf[512 * 2], tin[512 * 2];
    static double ph = 0;
    float pk = 0;
    for (int b = 0; b < blocks; ++b)
    {
        if (feedTap)
        {
            for (int i = 0; i < 512; ++i) { ph += 1.0 / 44100.0; tin[2 * i] = tin[2 * i + 1] = 0.3f * (float)std::sin(ph * 2 * M_PI * 330); }
            e.tapPushFloat(tin, 512, 2, 44100);
        }
        e.renderOffline(buf, 512);
        for (float v : buf) pk = std::max(pk, std::fabs(v));
    }
    return pk;
}

int main()
{
    Engine& e = Engine::get();
    e.start(512);
    int fails = 0;
    for (int m = 0; m < kMaxModules; ++m) for (int d = 0; d < kMaxModules; ++d) e.route[m][d].store(0);
    for (int m = 1; m < M_COUNT; ++m) e.setPower(m, false);

    // --- 1: tap -> grainfield (dry passes) -> cassetter
    e.route[M_TAP][M_GRAINFIELD].store(1);
    e.route[M_GRAINFIELD][M_CASSETTER].store(1);
    e.route[M_GRAINFIELD][M_MASTER].store(1);
    e.setPower(M_GRAINFIELD, true);
    e.setPower(M_CASSETTER, true);
    run(e, 200, true); // ~2.3 s
    Module* cs = e.module(M_CASSETTER);
    const float inPk = cs->st[102].load();
    ev(e, M_CASSETTER, EV_CMD, 11, 1.0f); // C_REC_FREEZE 1 s
    run(e, 2, true);
    const bool frozen = cs->st[101].load() > 0.5f;
    const int frames = (int)cs->st[103].load();
    static float chunk[8192 * 2];
    int total = 0;
    float recPk = 0;
    for (int c = 0;; ++c)
    {
        const int n = cs->readArray(1000 + c, chunk, 8192 * 2) / 2;
        if (n <= 0) break;
        for (int i = 0; i < n * 2; ++i) recPk = std::max(recPk, std::fabs(chunk[i]));
        total += n;
    }
    ev(e, M_CASSETTER, EV_CMD, 12, 0); // resume
    run(e, 2, true);
    const bool resumed = cs->st[101].load() < 0.5f;
    const bool ok1 = inPk > 0.01f && frozen && frames == 44100 && total == 44100 && recPk > 0.01f && resumed;
    printf("1 grainfield->cassetter: input peak %.3f, frozen %d, frames %d, exported %d, recorded peak %.3f, resumed %d  %s\n",
           inPk, frozen, frames, total, recPk, resumed, ok1 ? "PASS" : "FAIL");
    fails += !ok1;

    // --- 2: tap -> cassetter only: tap dry stays on the master
    for (int m = 1; m < M_COUNT; ++m) e.setPower(m, false);
    run(e, 10, true);
    for (int m = 0; m < kMaxModules; ++m) for (int d = 0; d < kMaxModules; ++d) e.route[m][d].store(0);
    e.route[M_TAP][M_CASSETTER].store(1);
    e.setPower(M_CASSETTER, true);
    const float pk2 = run(e, 100, true);
    const bool ok2 = pk2 > 0.05f;
    printf("2 tap->cassetter only: master peak %.3f (tap dry must stay)  %s\n", pk2, ok2 ? "PASS" : "FAIL");
    fails += !ok2;
    // ... while tap -> grainfield (an effect that passes its input) does auto-mute the dry
    e.route[M_TAP][M_GRAINFIELD].store(1);
    e.mprm[MP_TAP_MONITOR].store(1);
    e.setPower(M_GRAINFIELD, true);
    e.module(M_GRAINFIELD)->prm[3].store(0.0f); // grainfield dry 0, no clouds -> silent
    e.route[M_GRAINFIELD][M_MASTER].store(1);
    run(e, 200, true);
    const float pk3 = run(e, 100, true);
    const bool ok3 = pk3 < 0.02f;
    printf("2b tap->grainfield (dry 0, no clouds): master peak %.4f (auto-muted)  %s\n", pk3, ok3 ? "PASS" : "FAIL");
    fails += !ok3;
    return fails;
}
