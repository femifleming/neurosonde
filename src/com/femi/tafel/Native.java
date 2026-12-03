package com.femi.tafel;

/** JNI bridge to libtafel (jni/core/Jni.cpp). Module ids match tf::ModId. */
public final class Native {
    static { System.loadLibrary("tafel"); }

    public static final int TAP = 0, PARTIALS = 1, GRAINFIELD = 2, TANTRI = 3, ONEIRO = 4, SONDU = 5 /* soundgrain */, SOUNDGRAIN = 5,
            OPENPROC = 7, CASSETTER = 8, NEURO = 9, OBLIQ = 10, KIT = 13, SPREEK = 14, MASTER = 15;

    // event types (tf::EvType)
    public static final int EV_TOUCH = 1, EV_NOTE_ON = 2, EV_NOTE_MOVE = 3, EV_NOTE_OFF = 4, EV_CMD = 5, EV_ALL_OFF = 6;
    // touch actions
    public static final int T_DOWN = 0, T_MOVE = 1, T_UP = 2, T_CANCEL = 3;

    // master params (tf::MasterParam)
    public static final int MP_VOLUME = 0, MP_SOFT = 1 /* 2..7: Quell's, removed */, MP_GLUE_ON = 8, MP_GLUE = 9, MP_TILT = 10,
            MP_LIMIT_ON = 11, MP_CEILING = 12, MP_BPM = 13, MP_SWING = 14, MP_TAP_GAIN = 15, MP_TAP_MONITOR = 16, MP_TAP_AUTO = 17, MP_THREADS = 18, MP_GUARD = 19, MP_QCAP = 20;
    // master state (tf::MasterState)
    public static final int MS_CPU = 0, MS_PEAK_L = 1, MS_PEAK_R = 2, MS_GLUE_GR = 4, MS_LIMIT_GR = 5,
            MS_TAP_FILL = 6, MS_TAP_PEAK = 7, MS_UNDERRUNS = 8, MS_REC_SECONDS = 9, MS_BEAT = 10, MS_TAP_RATE = 11,
            MS_FOLLOW = 12, MS_CLIPS = 13, MS_QUALITY = 15, MS_GUARD_SEQ = 16, MS_GUARD_WHAT = 17, MS_THREADS = 18, MS_CPU_PEAK = 19, MS_XRUNS = 20,
            MS_MOD_PEAK = 64, MS_MOD_CPU = 80, MS_MOD_PEAKMS = 96, MS_COUNT = 112,
            MS_WAIT_PEAK = 21, MS_CB_PEAK = 22, MS_PRIO = 23;

    public static native boolean start(int frames);
    /** queued output buffers, before start (2..6): more = safer against dropouts, a little more latency */
    public static native void setBuffers(int n);
    public static native void stop();
    public static native void power(int mod, boolean on);
    public static native boolean isOn(int mod);
    public static native boolean exists(int mod);
    /** effects / processors: modules that hear routed audio (the Tap or other apps) */
    public static native boolean takesInput(int mod);
    public static native int paramCount(int mod);
    public static native String paramInfo(int mod, int i);
    public static native void setParam(int mod, int i, float v);
    public static native float getParam(int mod, int i);
    public static native void event(int mod, int type, int a, int b, int c, float x, float y, float z, float w);
    public static native int getState(int mod, float[] out);
    public static native int readArray(int mod, int which, float[] out);
    public static native void route(int src, int dst, float g);
    public static native float getRoute(int src, int dst);
    public static native void tapPush(short[] buf, int frames, int channels, int rate);
    public static native int tapSpace();
    public static native int tapFill();
    public static native void tapFlush();
    public static native void tapLive(boolean live);
    /** live jitter buffer target (frames): ~3072 for the Mac link, ~22050 for internet streams */
    public static native void tapTarget(int frames);
    public static native boolean tapGrab(int mod, int slot, float seconds);
    public static native boolean tapSave(String path, float seconds);
    public static native long sampleNew(String name, int rate);
    public static native boolean sampleAppend(long h, short[] buf, int frames, int channels);
    public static native boolean sampleFinish(long h, int mod, int slot);
    public static native void sampleDiscard(long h);
    public static native boolean recStart(String path);
    public static native void recStop();
    public static native void setFollow(float v, float onset);
    public static native void gc();
    /** the app on screen (the overload guard never stops it) */
    public static native void setFocus(int mod);
    /** one screen playing two modules (kt1 · cassetter): the guard spares both */
    public static native void setFocus2(int a, int b);
    public static native void clockReset();
    public static native void clockRun(boolean run);

    /** one sound for two modules (tapGrab / sampleFinish / decodeToSample): each gets its own copy (Engine::shareCode) */
    public static int share(int a, int b) { return (a & 0xff) | ((b + 1) & 0xff) << 8; }

    // conveniences
    public static void cmd(int mod, int c, float x, float y, float z, float w) { event(mod, EV_CMD, c, 0, 0, x, y, z, w); }
    public static void cmd(int mod, int c) { event(mod, EV_CMD, c, 0, 0, 0, 0, 0, 0); }
    public static void cmd(int mod, int c, float x) { event(mod, EV_CMD, c, 0, 0, x, 0, 0, 0); }
    public static void noteOn(int mod, int tag, float pitch, float vel, float timbre) { event(mod, EV_NOTE_ON, tag, 0, 0, pitch, vel, timbre, 0); }
    public static void noteMove(int mod, int tag, float pitch, float pressure, float timbre) { event(mod, EV_NOTE_MOVE, tag, 0, 0, pitch, pressure, timbre, 0); }
    public static void noteOff(int mod, int tag) { event(mod, EV_NOTE_OFF, tag, 0, 0, 0, 0, 0, 0); }
    public static void touch(int mod, int zone, int action, int pid, float x, float y, float p) { event(mod, EV_TOUCH, zone, action, pid, x, y, p, 0); }

    private Native() {}
}
