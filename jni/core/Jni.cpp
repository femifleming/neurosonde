// JNI bridge: com.femi.tafel.Native
#include "Engine.h"
#include <cstdio>
#include <string>
#ifdef __ANDROID__
#include <jni.h>

using namespace tf;

static Module* modOf(int id) { return Engine::get().module(id); }

struct Loader // sample being assembled on a Java thread
{
    SampleBuf* s;
    int rate;
};

extern "C" {

#define FN(ret, name) JNIEXPORT ret JNICALL Java_com_femi_tafel_Native_##name

FN(jboolean, start)(JNIEnv*, jclass, jint frames) { return Engine::get().start(frames) ? JNI_TRUE : JNI_FALSE; }
FN(void, setBuffers)(JNIEnv*, jclass, jint n) { Engine::get().outBuffers = n; }
FN(void, stop)(JNIEnv*, jclass) { Engine::get().stop(); }
FN(void, power)(JNIEnv*, jclass, jint mod, jboolean on) { Engine::get().setPower(mod, on); }
FN(jboolean, isOn)(JNIEnv*, jclass, jint mod) { return Engine::get().power(mod) ? JNI_TRUE : JNI_FALSE; }
FN(jboolean, exists)(JNIEnv*, jclass, jint mod) { return modOf(mod) ? JNI_TRUE : JNI_FALSE; }
FN(jboolean, takesInput)(JNIEnv*, jclass, jint mod) { Module* m = modOf(mod); return m && m->takesInput() ? JNI_TRUE : JNI_FALSE; }

FN(jint, paramCount)(JNIEnv*, jclass, jint mod)
{
    if (mod == M_MASTER) return MP_COUNT;
    Module* m = modOf(mod);
    if (!m) return 0;
    int n = 0;
    m->specs(n);
    return n;
}

// "name|label|min|max|def|curve|unit"
FN(jstring, paramInfo)(JNIEnv* env, jclass, jint mod, jint i)
{
    Module* m = modOf(mod);
    if (!m) return env->NewStringUTF("");
    int n = 0;
    const ParamSpec* s = m->specs(n);
    if (i < 0 || i >= n) return env->NewStringUTF("");
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s|%s|%g|%g|%g|%d|%s", s[i].name, s[i].label ? s[i].label : s[i].name, s[i].min, s[i].max,
                  s[i].def, s[i].curve, s[i].unit ? s[i].unit : "");
    return env->NewStringUTF(buf);
}

FN(void, setParam)(JNIEnv*, jclass, jint mod, jint i, jfloat v)
{
    if (mod == M_MASTER) { if (i >= 0 && i < MP_COUNT) Engine::get().mprm[i].store(v); return; }
    Module* m = modOf(mod);
    if (m && i >= 0 && i < kMaxParams) m->prm[i].store(v);
}

FN(jfloat, getParam)(JNIEnv*, jclass, jint mod, jint i)
{
    if (mod == M_MASTER) return (i >= 0 && i < MP_COUNT) ? Engine::get().mprm[i].load() : 0.0f;
    Module* m = modOf(mod);
    return (m && i >= 0 && i < kMaxParams) ? m->prm[i].load() : 0.0f;
}

FN(void, event)(JNIEnv*, jclass, jint mod, jint type, jint a, jint b, jint c, jfloat x, jfloat y, jfloat z, jfloat w)
{
    Event e {};
    e.module = (int16_t)mod;
    e.type = (int16_t)type;
    e.a = a; e.b = b; e.c = c;
    e.x = x; e.y = y; e.z = z; e.w = w;
    Engine::get().post(e);
}

FN(jint, getState)(JNIEnv* env, jclass, jint mod, jfloatArray out)
{
    const int len = env->GetArrayLength(out);
    float* o = env->GetFloatArrayElements(out, nullptr);
    int n = 0;
    if (mod == M_MASTER)
    {
        n = std::min(len, (int)MS_COUNT);
        for (int i = 0; i < n; ++i) o[i] = Engine::get().mst[i].load(std::memory_order_relaxed);
    }
    else if (Module* m = modOf(mod))
    {
        n = std::min(len, kMaxState);
        for (int i = 0; i < n; ++i) o[i] = m->st[i].load(std::memory_order_relaxed);
    }
    env->ReleaseFloatArrayElements(out, o, 0);
    return n;
}

FN(jint, readArray)(JNIEnv* env, jclass, jint mod, jint which, jfloatArray out)
{
    Module* m = modOf(mod);
    if (!m) return 0;
    const int len = env->GetArrayLength(out);
    float* o = env->GetFloatArrayElements(out, nullptr);
    const int n = m->readArray(which, o, len);
    env->ReleaseFloatArrayElements(out, o, 0);
    return n;
}

FN(void, route)(JNIEnv*, jclass, jint src, jint dst, jfloat g)
{
    if (src >= 0 && src < kMaxModules && dst >= 0 && dst < kMaxModules) Engine::get().route[src][dst].store(g);
}
FN(jfloat, getRoute)(JNIEnv*, jclass, jint src, jint dst)
{
    if (src >= 0 && src < kMaxModules && dst >= 0 && dst < kMaxModules) return Engine::get().route[src][dst].load();
    return 0.0f;
}

FN(void, tapPush)(JNIEnv* env, jclass, jshortArray buf, jint frames, jint ch, jint rate)
{
    Engine& e = Engine::get();
    std::lock_guard<std::mutex> g(e.tapLock);
    jshort* s = env->GetShortArrayElements(buf, nullptr);
    e.tapPush(s, frames, ch, rate);
    env->ReleaseShortArrayElements(buf, s, JNI_ABORT);
}
FN(jint, tapSpace)(JNIEnv*, jclass) { return Engine::get().tapSpace(); }
FN(jint, tapFill)(JNIEnv*, jclass) { return Engine::get().tapFill(); }
FN(void, tapFlush)(JNIEnv*, jclass) { Engine::get().tapFlush(); }
FN(void, tapLive)(JNIEnv*, jclass, jboolean live) { Engine::get().tapLive.store(live); }
FN(void, tapTarget)(JNIEnv*, jclass, jint frames) { Engine::get().tapTarget.store(std::max(512, std::min(60000, (int)frames))); }

FN(jboolean, tapGrab)(JNIEnv*, jclass, jint mod, jint slot, jfloat seconds)
{
    Engine& e = Engine::get();
    return e.postSampleShared(mod, slot, e.grabTap(seconds)) ? JNI_TRUE : JNI_FALSE; // (mod may name two: Engine::shareCode)
}

// write the last N seconds of the Tap to a 16-bit WAV
FN(jboolean, tapSave)(JNIEnv* env, jclass, jstring jpath, jfloat seconds)
{
    const char* p = env->GetStringUTFChars(jpath, nullptr);
    std::string path(p);
    env->ReleaseStringUTFChars(jpath, p);
    SampleBuf* s = Engine::get().grabTap(seconds);
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) { delete s; return JNI_FALSE; }
    const uint32_t frames = (uint32_t)s->frames, data = frames * 4, riff = 36 + data, fmtLen = 16, rate = 44100, br = 44100 * 4;
    const uint16_t fmt = 1, ch = 2, al = 4, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVE", 1, 4, f); fwrite("fmt ", 1, 4, f); fwrite(&fmtLen, 4, 1, f);
    fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&al, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    std::vector<short> o((size_t)frames * 2);
    for (uint32_t i = 0; i < frames; ++i)
    {
        o[2 * i] = (short)std::lrint(clampf(s->L[i], -1, 1) * 32767.0f);
        o[2 * i + 1] = (short)std::lrint(clampf(s->R[i], -1, 1) * 32767.0f);
    }
    fwrite(o.data(), 2, o.size(), f);
    fclose(f);
    delete s;
    return JNI_TRUE;
}

// samples decoded on a Java thread: new -> append* -> finish (posted to a module slot) or discard
FN(jlong, sampleNew)(JNIEnv* env, jclass, jstring jname, jint rate)
{
    Loader* l = new Loader();
    l->s = new SampleBuf();
    l->rate = rate > 0 ? rate : 44100;
    const char* p = env->GetStringUTFChars(jname, nullptr);
    std::snprintf(l->s->name, sizeof(l->s->name), "%s", p);
    env->ReleaseStringUTFChars(jname, p);
    return (jlong)(intptr_t)l;
}

FN(jboolean, sampleAppend)(JNIEnv* env, jclass, jlong h, jshortArray buf, jint frames, jint ch)
{
    Loader* l = (Loader*)(intptr_t)h;
    if (!l) return JNI_FALSE;
    if (l->s->L.size() + frames > (size_t)44100 * 60 * 3 * (size_t)std::max(1, l->rate / 44100)) return JNI_FALSE; // 3 min cap
    jshort* s = env->GetShortArrayElements(buf, nullptr);
    for (int i = 0; i < frames; ++i)
    {
        const float a = s[(size_t)i * ch] * (1.0f / 32768.0f);
        l->s->L.push_back(a);
        l->s->R.push_back(ch > 1 ? s[(size_t)i * ch + 1] * (1.0f / 32768.0f) : a);
    }
    env->ReleaseShortArrayElements(buf, s, JNI_ABORT);
    return JNI_TRUE;
}

static void resampleTo44k(SampleBuf* s, int rate)
{
    if (rate == 44100 || s->L.empty()) return;
    const double ratio = (double)rate / 44100.0;
    const int n = (int)((double)s->L.size() / ratio);
    std::vector<float> L(n), R(n);
    const int m = (int)s->L.size();
    auto at = [&](const std::vector<float>& v, int i) { return v[(size_t)clampi(i, 0, m - 1)]; };
    for (int i = 0; i < n; ++i)
    {
        const double p = i * ratio;
        const int k = (int)p;
        const float t = (float)(p - k);
        L[i] = hermite(at(s->L, k - 1), at(s->L, k), at(s->L, k + 1), at(s->L, k + 2), t);
        R[i] = hermite(at(s->R, k - 1), at(s->R, k), at(s->R, k + 1), at(s->R, k + 2), t);
    }
    s->L.swap(L);
    s->R.swap(R);
}

FN(jboolean, sampleFinish)(JNIEnv*, jclass, jlong h, jint mod, jint slot)
{
    Loader* l = (Loader*)(intptr_t)h;
    if (!l) return JNI_FALSE;
    SampleBuf* s = l->s;
    const int rate = l->rate;
    delete l;
    resampleTo44k(s, rate);
    s->frames = (int)s->L.size();
    s->sr = 44100.0f;
    if (s->frames < 16) { delete s; return JNI_FALSE; }
    s->buildPeaks();
    return Engine::get().postSampleShared(mod, slot, s) ? JNI_TRUE : JNI_FALSE;
}

FN(void, sampleDiscard)(JNIEnv*, jclass, jlong h)
{
    Loader* l = (Loader*)(intptr_t)h;
    if (!l) return;
    delete l->s;
    delete l;
}

FN(jboolean, recStart)(JNIEnv* env, jclass, jstring jpath)
{
    const char* p = env->GetStringUTFChars(jpath, nullptr);
    std::string path(p);
    env->ReleaseStringUTFChars(jpath, p);
    return Engine::get().recStart(path) ? JNI_TRUE : JNI_FALSE;
}
FN(void, recStop)(JNIEnv*, jclass) { Engine::get().recStop(); }
FN(void, setFollow)(JNIEnv*, jclass, jfloat v, jfloat onset)
{
    Engine::get().follow.store(v);
    if (onset > Engine::get().followOnset.load()) Engine::get().followOnset.store(onset);
}
FN(void, gc)(JNIEnv*, jclass) { Engine::get().collectGarbage(); }
// a screen change: its first seconds (inflating views, the first frames, GC) are not overload: the guard settles
static void screenSettle() { Engine& e = Engine::get(); if (e.settle.load() < 46 * 3) e.settle.store(46 * 3); }
FN(void, setFocus)(JNIEnv*, jclass, jint mod) { Engine::get().focusMod.store(mod); Engine::get().focusMod2.store(-1); screenSettle(); }
// one screen, two modules (kt1 · cassetter): the guard spares both
FN(void, setFocus2)(JNIEnv*, jclass, jint a, jint b) { Engine::get().focusMod.store(a); Engine::get().focusMod2.store(b); screenSettle(); }
FN(void, clockReset)(JNIEnv*, jclass) { Engine::get().clock.beat = 0; }
FN(void, clockRun)(JNIEnv*, jclass, jboolean run) { Engine::get().clock.running = run; }

} // extern "C"
#endif
