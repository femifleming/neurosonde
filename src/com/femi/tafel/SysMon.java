package com.femi.tafel;

import android.app.ActivityManager;
import android.content.Context;
import android.os.Debug;
import android.view.Choreographer;
import java.io.RandomAccessFile;

/**
 * System meters for the whole app (sampled twice a second, frame timing every frame while a screen is up):
 *   dsp  - the audio engine's load (share of each audio buffer spent computing; 100% = dropouts)
 *   cpu  - whole-tablet CPU use from /proc/stat, per core, + each core's clock (MHz)
 *   gpu  - the OMAP4's SGX540 exposes no load counter without root, so this is the GPU/UI frame cost:
 *          average frame time vs. the 16.7 ms a 60 fps frame has, and the share of late (janky) frames
 *   mem  - used share of the tablet's RAM, plus this app's Java heap and native (audio buffers) heap
 */
public final class SysMon {
    public static volatile float cpu, cpu0, cpu1, gpu, frameMs, jank, mem, memAvailMb, memTotalMb, javaMb, nativeMb, dsp, dspPeak;
    public static volatile int mhz0, mhz1;
    public static volatile boolean lowMemory;

    static long[] prev = new long[3 * 2], prevIdle = new long[3];
    static boolean started;
    static final float[] ms = new float[Native.MS_COUNT];

    public static synchronized void start(final Context c) {
        if (started) return;
        started = true;
        new Thread(new Runnable() { public void run() {
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND);
            ActivityManager am = (ActivityManager) c.getSystemService(Context.ACTIVITY_SERVICE);
            ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
            while (true) {
                try {
                    readStat();
                    mhz0 = readInt("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq") / 1000;
                    mhz1 = readInt("/sys/devices/system/cpu/cpu1/cpufreq/scaling_cur_freq") / 1000;
                    am.getMemoryInfo(mi);
                    memTotalMb = totalMemMb();
                    memAvailMb = mi.availMem / 1048576f;
                    mem = memTotalMb > 0 ? 1f - memAvailMb / memTotalMb : 0;
                    lowMemory = mi.lowMemory;
                    Runtime rt = Runtime.getRuntime();
                    javaMb = (rt.totalMemory() - rt.freeMemory()) / 1048576f;
                    nativeMb = Debug.getNativeHeapAllocatedSize() / 1048576f;
                    Native.getState(Native.MASTER, ms);
                    dsp = ms[Native.MS_CPU];
                    dspPeak = ms[Native.MS_CPU_PEAK];
                    Thread.sleep(500);
                } catch (Throwable t) {
                    try { Thread.sleep(1000); } catch (InterruptedException ignored) {}
                }
            }
        } }, "tafel-sysmon").start();
    }

    static float totalMb;
    static float totalMemMb() {
        if (totalMb > 0) return totalMb;
        try {
            RandomAccessFile f = new RandomAccessFile("/proc/meminfo", "r");
            String l = f.readLine();
            f.close();
            totalMb = Long.parseLong(l.replaceAll("[^0-9]", "")) / 1024f;
        } catch (Exception e) { totalMb = 880; }
        return totalMb;
    }

    static int readInt(String p) {
        try { RandomAccessFile f = new RandomAccessFile(p, "r"); String s = f.readLine(); f.close(); return Integer.parseInt(s.trim()); }
        catch (Exception e) { return 0; }
    }

    /** /proc/stat: line 0 = all cores, lines "cpu0"/"cpu1" per core (an offline core simply has no line) */
    static void readStat() {
        try {
            RandomAccessFile f = new RandomAccessFile("/proc/stat", "r");
            float[] load = new float[3];
            boolean[] seen = new boolean[3];
            for (int i = 0; i < 4; i++) {
                String l = f.readLine();
                if (l == null || !l.startsWith("cpu")) break;
                String[] t = l.trim().split("\\s+");
                int k = t[0].equals("cpu") ? 0 : (t[0].equals("cpu0") ? 1 : (t[0].equals("cpu1") ? 2 : -1));
                if (k < 0) continue;
                long idle = Long.parseLong(t[4]) + Long.parseLong(t[5]), total = 0;
                for (int j = 1; j < Math.min(t.length, 8); j++) total += Long.parseLong(t[j]);
                long dt = total - prev[k], di = idle - prevIdle[k];
                load[k] = dt > 0 ? Math.max(0, Math.min(1, 1f - (float) di / dt)) : 0;
                prev[k] = total;
                prevIdle[k] = idle;
                seen[k] = true;
            }
            f.close();
            cpu = load[0];
            cpu0 = load[1];
            cpu1 = seen[2] ? load[2] : 0;
        } catch (Exception ignored) {}
    }

    // ---------------------------------------------------------------- frame timing (on the UI thread)
    static long lastFrame;
    static float avgFrame = 16.7f;
    static int frames, late;
    static boolean framing;

    public static void frames(boolean on) {
        if (on == framing) return;
        framing = on;
        lastFrame = 0;
        if (on) Choreographer.getInstance().postFrameCallback(cb);
    }

    static final Choreographer.FrameCallback cb = new Choreographer.FrameCallback() {
        public void doFrame(long t) {
            if (!framing) return;
            if (lastFrame != 0) {
                float dt = (t - lastFrame) / 1e6f;
                if (dt < 250) {
                    avgFrame += (dt - avgFrame) * 0.05f;
                    frames++;
                    if (dt > 25) late++;
                    if (frames >= 60) { jank = late / (float) frames; frames = 0; late = 0; }
                    frameMs = avgFrame;
                    gpu = Math.max(0, Math.min(1, (avgFrame - 16.0f) / 33f + jank * 0.5f));
                }
            }
            lastFrame = t;
            Choreographer.getInstance().postFrameCallback(this);
        }
    };

    private SysMon() {}
}
