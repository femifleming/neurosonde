package com.femi.tafel;

import java.util.HashMap;

/** A module parameter looked up by name from the native specs. Values are in real units (min..max). */
public final class Param {
    public static final int LIN = 0, EXP = 1, INT = 2, BOOL = 3;
    public final int mod, index, curve;
    public final String name, label, unit;
    public final float min, max, def;

    private Param(int mod, int index, String info) {
        String[] f = info.split("\\|", -1);
        this.mod = mod;
        this.index = index;
        name = f[0];
        label = f[1];
        min = Float.parseFloat(f[2]);
        max = Float.parseFloat(f[3]);
        def = Float.parseFloat(f[4]);
        curve = Integer.parseInt(f[5]);
        unit = f.length > 6 ? f[6] : "";
    }

    private Param(int mod, int index, String name, String label, float min, float max, float def, int curve, String unit) {
        this.mod = mod; this.index = index; this.name = name; this.label = label;
        this.min = min; this.max = max; this.def = def; this.curve = curve; this.unit = unit;
    }

    private static final HashMap<Integer, HashMap<String, Param>> cache = new HashMap<Integer, HashMap<String, Param>>();
    private static final HashMap<Integer, Param[]> lists = new HashMap<Integer, Param[]>();

    public static synchronized Param[] all(int mod) {
        Param[] l = lists.get(mod);
        if (l != null) return l;
        if (mod == Native.MASTER) l = masterParams();
        else {
            int n = Native.paramCount(mod);
            l = new Param[n];
            for (int i = 0; i < n; i++) l[i] = new Param(mod, i, Native.paramInfo(mod, i));
        }
        HashMap<String, Param> m = new HashMap<String, Param>();
        for (Param p : l) m.put(p.name, p);
        lists.put(mod, l);
        cache.put(mod, m);
        return l;
    }

    /** Lookup by name; throws so a typo shows up the first time the screen opens. */
    public static Param of(int mod, String name) {
        all(mod);
        Param p = cache.get(mod).get(name);
        if (p == null) throw new IllegalArgumentException("no param '" + name + "' in module " + mod);
        return p;
    }

    public static Param find(int mod, String name) { all(mod); return cache.get(mod).get(name); }

    public float get() { return Native.getParam(mod, index); }
    public void set(float v) { Native.setParam(mod, index, clamp(v)); }
    public boolean on() { return get() > 0.5f; }
    public void reset() { set(def); }

    public float clamp(float v) {
        if (v < Math.min(min, max)) v = Math.min(min, max);
        if (v > Math.max(min, max)) v = Math.max(min, max);
        if (curve == INT || curve == BOOL) v = Math.round(v);
        return v;
    }

    /** 0..1 position <-> value, following the curve. */
    public float toNorm(float v) {
        if (max == min) return 0;
        if (curve == EXP && min > 0 && max > 0) return (float) (Math.log(v / min) / Math.log(max / min));
        return (v - min) / (max - min);
    }
    public float fromNorm(float n) {
        n = Math.max(0, Math.min(1, n));
        float v;
        if (curve == EXP && min > 0 && max > 0) v = (float) (min * Math.pow(max / min, n));
        else v = min + (max - min) * n;
        return clamp(v);
    }
    public float norm() { return toNorm(get()); }
    public void setNorm(float n) { set(fromNorm(n)); }

    public String format(float v) { return formatRaw(v).toLowerCase(java.util.Locale.US); }

    String formatRaw(float v) {
        if (curve == BOOL) return v > 0.5f ? "on" : "off";
        if (curve == INT) return String.valueOf(Math.round(v)) + (unit.length() > 0 ? " " + unit : "");
        String s;
        float a = Math.abs(v);
        if ("Hz".equals(unit) && a >= 1000) return String.format("%.2f kHz", v / 1000f);
        if ("%".equals(unit)) return Math.round(v * (max <= 1.0001f ? 100 : 1)) + "%";
        if ("ms".equals(unit) && a >= 1000) return String.format("%.2f s", v / 1000f);
        if (a >= 100) s = String.valueOf(Math.round(v));
        else if (a >= 10) s = String.format("%.1f", v);
        else s = String.format("%.2f", v);
        return unit.length() > 0 ? s + " " + unit : s;
    }

    private static Param[] masterParams() {
        int M = Native.MASTER;
        return new Param[] {
            new Param(M, Native.MP_VOLUME, "volume", "Volume", -40, 6, 0, LIN, "dB"),
            new Param(M, Native.MP_QUELL_ON, "quell", "Quell", 0, 1, 1, BOOL, ""),
            new Param(M, Native.MP_QUELL_DEPTH, "depth", "Depth", 0, 10, 4, LIN, ""),
            new Param(M, Native.MP_QUELL_DETAIL, "detail", "Sharpness", 0, 10, 5, LIN, ""),
            new Param(M, Native.MP_QUELL_ATTACK, "attack", "Attack", 0, 10, 4, LIN, ""),
            new Param(M, Native.MP_QUELL_RELEASE, "release", "Release", 0, 10, 5, LIN, ""),
            new Param(M, Native.MP_QUELL_MIX, "mix", "Quell mix", 0, 1, 1, LIN, "%"),
            new Param(M, Native.MP_QUELL_MAXCUT, "maxcut", "Max cut", 1, 30, 12, LIN, "dB"),
            new Param(M, Native.MP_GLUE_ON, "glueon", "Glue", 0, 1, 1, BOOL, ""),
            new Param(M, Native.MP_GLUE, "glue", "Glue amount", 0, 1, 0.3f, LIN, "%"),
            new Param(M, Native.MP_TILT, "tilt", "Tone tilt", -1, 1, 0, LIN, ""),
            new Param(M, Native.MP_LIMIT_ON, "limit", "Limiter", 0, 1, 1, BOOL, ""),
            new Param(M, Native.MP_CEILING, "ceiling", "Ceiling", -12, 0, -0.5f, LIN, "dB"),
            new Param(M, Native.MP_BPM, "bpm", "Tempo", 40, 240, 110, LIN, "bpm"),
            new Param(M, Native.MP_SWING, "swing", "Swing", 0, 0.5f, 0, LIN, ""),
            new Param(M, Native.MP_TAP_GAIN, "tapgain", "Tap gain", 0, 4, 1, LIN, "x"),
            new Param(M, Native.MP_TAP_MONITOR, "tapmon", "Hear Tap dry", 0, 1, 1, LIN, "%"),
            new Param(M, Native.MP_TAP_AUTO, "tapauto", "Auto-mute dry", 0, 1, 1, BOOL, ""),
            new Param(M, Native.MP_THREADS, "threads", "Audio cores", 1, 2, 2, INT, ""),
            new Param(M, Native.MP_GUARD, "guard", "Overload guard", 0, 1, 1, BOOL, ""),
            new Param(M, Native.MP_QCAP, "qcap", "Quality", 0.5f, 1, 0.75f, LIN, ""),
        };
    }
}
