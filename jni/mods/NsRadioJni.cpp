// JNI for the radio + weather screen: com.femi.tafel.apps.NeuroRadioJ
#ifdef __ANDROID__
#include "NeuroRadio.h"
#include <jni.h>

extern "C" {
JNIEXPORT jstring JNICALL Java_com_femi_tafel_apps_NeuroRadioJ_call(JNIEnv* env, jclass, jstring jop, jstring jargs)
{
    const char* o = env->GetStringUTFChars(jop, nullptr);
    const char* a = env->GetStringUTFChars(jargs, nullptr);
    const std::string op(o), args(a);
    env->ReleaseStringUTFChars(jop, o);
    env->ReleaseStringUTFChars(jargs, a);
    const std::string out = tf::NeuroRadio::get().call(op, args);
    return env->NewStringUTF(out.c_str());
}

JNIEXPORT jint JNICALL Java_com_femi_tafel_apps_NeuroRadioJ_waterfall(JNIEnv* env, jclass, jlong from, jbyteArray jout, jdoubleArray jview)
{
    const int cap = env->GetArrayLength(jout) / ns::radio::WaterfallRow::kBins;
    std::vector<uint8_t> buf((size_t)cap * ns::radio::WaterfallRow::kBins);
    double view[3] = {};
    const int n = tf::NeuroRadio::get().waterfall((int64_t)from, buf.data(), cap, view);
    if (n > 0) env->SetByteArrayRegion(jout, 0, n * ns::radio::WaterfallRow::kBins, (const jbyte*)buf.data());
    env->SetDoubleArrayRegion(jview, 0, 3, view);
    return n;
}

JNIEXPORT void JNICALL Java_com_femi_tafel_apps_NeuroRadioJ_page(JNIEnv*, jclass, jint which)
{
    tf::NeuroRadio::get().pageOpen.store(which);
}
}
#endif
