package com.femi.tafel;

import android.content.Context;
import android.content.Intent;
import android.util.Log;

/**
 * Test-only hooks for tests/stress.sh, delivered as intent extras to HomeActivity (all harmless; every action
 * logs one "tafeltest" line). Examples:
 *   am start -n com.femi.tafel/.HomeActivity --ez allon true --ez chord true
 *   am start -n com.femi.tafel/.HomeActivity --ei presetcycle 10
 *   am start -n com.femi.tafel/.HomeActivity --es rec start          (stop)
 *   am start -n com.femi.tafel/.HomeActivity --es setparam 1:vol:-7.5 --ez save true
 *   am start -n com.femi.tafel/.HomeActivity --es getparam 1:vol
 *   am start -n com.femi.tafel/.HomeActivity --ez alloff true
 */
public final class TestHooks {
    static final String T = "tafeltest";
    static final int[] INSTRUMENTS = { Native.PARTIALS, Native.TANTRI, Native.ONEIRO, Native.OBLIQ };
    static volatile int cycling = -1;

    public static void handle(final Context c, Intent i) {
        if (i == null) return;
        if (i.getBooleanExtra("allon", false)) {
            int n = 0;
            for (int m = 1; m < 15; m++) if (Native.exists(m)) { Native.power(m, true); n++; }
            Log.i(T, "allon modules=" + n);
        }
        if (i.getBooleanExtra("chord", false)) {
            float[] notes = { 48, 55, 60, 64, 67 };
            for (int m : INSTRUMENTS) if (Native.exists(m))
                for (int k = 0; k < notes.length; k++) Native.noteOn(m, 9000 + k, notes[k], 0.8f, 0.5f);
            Log.i(T, "chord on");
        }
        if (i.getBooleanExtra("alloff", false)) {
            for (int m = 1; m < 15; m++) if (Native.exists(m)) { Native.event(m, Native.EV_ALL_OFF, 0, 0, 0, 0, 0, 0, 0); Native.power(m, false); }
            Tap.stopAll();
            Log.i(T, "alloff");
        }
        final int pc = i.getIntExtra("presetcycle", -1);
        if (pc > 0) presetCycle(pc);
        String rec = i.getStringExtra("rec");
        if (rec != null) {
            boolean want = rec.equals("start");
            if (want != Recorder.active()) Recorder.toggle(c);
            Log.i(T, "rec " + (Recorder.active() ? "on " + Recorder.current : "off"));
        }
        String sp = i.getStringExtra("setparam");
        if (sp != null) {
            String[] f = sp.split(":");
            try {
                Param p = Param.find(Integer.parseInt(f[0]), f[1]);
                if (p != null) { p.set(Float.parseFloat(f[2])); Log.i(T, "setparam " + sp + " -> " + p.get()); }
                else Log.i(T, "setparam " + sp + " unknown");
            } catch (Exception e) { Log.i(T, "setparam " + sp + " error " + e); }
        }
        if (i.getBooleanExtra("resetmaster", false)) {
            // touch storms move master controls (volume, glue, the overload guard...): put them back
            for (Param p : Param.all(Native.MASTER)) p.reset();
            // touch storms also tap Setup: put the audio settings back to their defaults
            TafelApp.prefs.edit().putInt("buffer", 960).putInt("buffers", 4).apply();
            Session.save();
            Log.i(T, "resetmaster guard=" + Native.getParam(Native.MASTER, Native.MP_GUARD));
        }
        // audio setup for tests: --ei buffers 2..6 --ei bufframes 480..1920 (takes effect after a restart)
        if (i.hasExtra("buffers")) { TafelApp.prefs.edit().putInt("buffers", i.getIntExtra("buffers", 4)).commit(); Log.i(T, "buffers=" + i.getIntExtra("buffers", 4)); }
        if (i.hasExtra("bufframes")) { TafelApp.prefs.edit().putInt("buffer", i.getIntExtra("bufframes", 960)).commit(); Log.i(T, "buffer=" + i.getIntExtra("bufframes", 960)); }
        if (i.getBooleanExtra("save", false)) { Session.save(); Log.i(T, "saved"); }
        if (i.hasExtra("bootopen")) { TafelApp.prefs.edit().putBoolean("boot", i.getBooleanExtra("bootopen", true)).apply(); Log.i(T, "bootopen=" + i.getBooleanExtra("bootopen", true)); }
        // power "2,9" / route "3:2:1;3:15:0" (src:dst:gain, 15 = master) / note "1:60" (held) / notesoff
        String pw = i.getStringExtra("power");
        if (pw != null) for (String x : pw.split(",")) if (x.length() > 0) Native.power(Integer.parseInt(x.trim()), true);
        String rt = i.getStringExtra("route");
        if (rt != null) for (String x : rt.split(";")) {
            String[] f = x.split(":");
            if (f.length == 3) Native.route(Integer.parseInt(f[0]), Integer.parseInt(f[1]), Float.parseFloat(f[2]));
        }
        String nt = i.getStringExtra("note");
        if (nt != null) for (String x : nt.split(",")) {
            String[] f = x.split(":");
            if (f.length == 2) Native.noteOn(Integer.parseInt(f[0]), 9100 + (int) Float.parseFloat(f[1]), Float.parseFloat(f[1]), 0.9f, 0.6f);
        }
        if (pw != null || rt != null || nt != null) Log.i(T, "patch power=" + pw + " route=" + rt + " note=" + nt);
        // cmd "9:10:2" = EV_CMD 10 with x=2 to module 9 (several with ';'); getstate "9:40,41,42" logs st[] values
        String cm = i.getStringExtra("cmd");
        if (cm != null) for (String x : cm.split(";")) {
            String[] f = x.split(":");
            try {
                float[] v = new float[4];
                for (int k = 2; k < f.length && k < 6; k++) v[k - 2] = Float.parseFloat(f[k]);
                Native.event(Integer.parseInt(f[0]), Native.EV_CMD, Integer.parseInt(f[1]), 0, 0, v[0], v[1], v[2], v[3]);
                Log.i(T, "cmd " + x);
            } catch (Exception e) { Log.i(T, "cmd " + x + " error " + e); }
        }
        String gs = i.getStringExtra("getstate");
        if (gs != null) {
            String[] f = gs.split(":");
            try {
                float[] st = new float[1024];
                Native.getState(Integer.parseInt(f[0]), st);
                StringBuilder b = new StringBuilder("getstate " + f[0]);
                for (String k : f[1].split(",")) b.append(" ").append(k).append("=").append(st[Integer.parseInt(k.trim())]);
                Log.i(T, b.toString());
            } catch (Exception e) { Log.i(T, "getstate " + gs + " error " + e); }
        }
        String gp = i.getStringExtra("getparam");
        if (gp != null) {
            String[] f = gp.split(":");
            try {
                Param p = Param.find(Integer.parseInt(f[0]), f[1]);
                Log.i(T, "getparam " + gp + " = " + (p == null ? "unknown" : String.valueOf(p.get())) + " on=" + Native.isOn(Integer.parseInt(f[0])));
            } catch (Exception e) { Log.i(T, "getparam " + gp + " error " + e); }
        }
    }

    /** load every factory preset of one module, ~1.2 s each, with a note sounding (instruments) */
    static void presetCycle(final int mod) {
        if (cycling >= 0) { Log.i(T, "presetcycle busy"); return; }
        cycling = mod;
        new Thread(new Runnable() { public void run() {
            String[] fac = Presets.factory(mod);
            boolean inst = false;
            for (int m : INSTRUMENTS) if (m == mod) inst = true;
            Native.power(mod, true);
            int ok = 0;
            for (String name : fac) {
                boolean loaded = Presets.loadFactory(mod, name);
                if (loaded) ok++;
                if (inst) { Native.noteOff(mod, 9100); Native.noteOn(mod, 9100, 57, 0.8f, 0.5f); }
                Log.i(T, "preset mod=" + mod + " " + (loaded ? "ok" : "FAIL") + " " + name);
                try { Thread.sleep(1200); } catch (InterruptedException ignored) {}
            }
            if (inst) Native.noteOff(mod, 9100);
            Log.i(T, "presetcycle done mod=" + mod + " loaded=" + ok + "/" + fac.length);
            cycling = -1;
        } }, "tafel-presetcycle").start();
    }

    private TestHooks() {}
}
