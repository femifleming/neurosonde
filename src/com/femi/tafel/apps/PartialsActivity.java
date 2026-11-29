package com.femi.tafel.apps;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Keys;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import com.femi.tafel.ui.Wave;

/**
 * pa1 partials: an additive synth you draw. Five pages:
 *   play     — the live spectrum of the newest note, the main shapers, the keyboard
 *   timbre   — paint timbre a and timbre b with your fingers (bars = harmonics), morph between them
 *   filter   — 18 filter shapes, one of them drawn, resonance, envelope, lfo, phaser
 *   resynth  — grab the tap or load a sound, it becomes harmonics you play and scrub
 *   env · fx — envelopes, voices, glide, drive, chorus, delay, room
 */
public class PartialsActivity extends BaseActivity {
    static final int M = Native.PARTIALS;
    static int octave = 4; // keyboard starts at C(octave)
    static int scale = 0, layout = Keys.PIANO;
    static boolean glide = true;

    static final String[] FILTER_NAMES = { "crude low pass", "classic low pass", "steep low pass", "wide low pass", "crude high pass",
        "classic high pass", "steep high pass", "wide high pass", "crude band pass", "classic band pass", "flat band pass", "leaky band pass",
        "band stop", "notch", "phaser", "band phaser", "comb", "drawn shape" };
    static final String[] RES_NAMES = { "classic", "cuberdon", "pedestal", "sedge hat", "wide bump", "double cone", "well", "wormhole", "noise", "low pass" };

    @Override public int mod() { return M; }
    @Override public String title() { return "partials"; }
    @Override public String[] pages() { return new String[] { "play", "timbre", "filter", "resynth", "env · fx" }; }

    Keys keys;

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 14, 1);
        switch (page) {
            case 1: buildTimbre(g); break;
            case 2: buildFilter(g); break;
            case 3: buildResynth(g); break;
            case 4: buildEnv(g); break;
            default: buildPlay(g); break;
        }
    }

    // ---------------------------------------------------------------- keyboard strip (every page)
    void addKeys(Grid g, int row, int rows) {
        keys = new Keys(this, M);
        keys.base = octave * 12 + 12;
        keys.octaves = layout == Keys.ISO ? 2 : 2;
        keys.scale = scale;
        keys.layout = layout;
        keys.glide = glide;
        g.add(new KeyBed(this), 0, row, 21, rows);
        g.add(keys, 0, row, 21, rows);
        Btn up = Btn.action(this, "oct +", new Runnable() { public void run() { if (octave < 7) { octave++; keys.base = octave * 12 + 12; keys.invalidate(); } } });
        Btn dn = Btn.action(this, "oct −", new Runnable() { public void run() { if (octave > 1) { octave--; keys.base = octave * 12 + 12; keys.invalidate(); } } });
        g.add(up, 21, row, 3, rows / 2);
        g.add(dn, 21, row + rows / 2, 3, rows - rows / 2);
    }

    /** a hairline bed under the keyboard: the 2 px gaps between white keys show as lines */
    public static class KeyBed extends TView {
        public KeyBed(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) { pFill.setColor(f.rule35); c.drawRect(0, 0, getWidth(), getHeight(), pFill); }
    }

    static final String[] SCALE_SHORT = { "chromatic", "major", "minor", "dorian", "pentatonic", "minor pent", "whole tone", "hirajoshi", "phrygian", "lydian" };

    void addKeyOptions(Grid g, int c, int r) {
        final Btn gl = new Btn(this, "glide");
        gl.check = true;
        gl.toggled = glide;
        gl.onTap = new Runnable() { public void run() { glide = !glide; gl.toggled = glide; if (keys != null) keys.glide = glide; gl.invalidate(); } };
        g.add(gl, c, r, 4, 1);
        Seg lay = new Seg(this, null, new String[] { "piano", "rows" }, new Seg.Pick() { public void pick(int i) { layout = i == 0 ? Keys.PIANO : Keys.ISO; rebuild(); } });
        lay.index = layout == Keys.PIANO ? 0 : 1;
        g.add(lay, c + 4, r, 5, 1);
        final Btn sc = new Btn(this, "scale · " + SCALE_SHORT[scale]);
        sc.onTap = new Runnable() { public void run() {
            scale = (scale + 1) % SCALE_SHORT.length;
            sc.text = "scale · " + SCALE_SHORT[scale];
            if (keys != null) { keys.scale = scale; keys.invalidate(); }
            sc.invalidate();
        } };
        sc.onLong = new Runnable() { public void run() {
            scale = 0;
            sc.text = "scale · " + SCALE_SHORT[0];
            if (keys != null) { keys.scale = 0; keys.invalidate(); }
            sc.invalidate();
        } };
        g.add(sc, c + 9, r, Math.max(4, 24 - c - 9), 1);
    }

    // ---------------------------------------------------------------- play
    void buildPlay(Grid g) {
        g.add(new Spectrum(this), 0, 1, 15, 7);
        g.add(new Fader(this, P("morph")), 15, 1, 9, 1);
        g.add(new Fader(this, P("ffreq")), 15, 2, 9, 1);
        g.add(new Fader(this, P("fres")), 15, 3, 9, 1);
        g.add(new Fader(this, P("blur")), 15, 4, 9, 1);
        g.add(new Fader(this, P("pluck")), 15, 5, 9, 1);
        g.add(new Fader(this, P("stretch")), 15, 6, 9, 1);
        g.add(new Fader(this, P("unidet")), 15, 7, 9, 1);
        g.add(new Fader(this, P("uni")), 0, 8, 6, 1);
        g.add(new Fader(this, P("phmix")), 6, 8, 6, 1);
        g.add(new Fader(this, P("rvmix")), 12, 8, 6, 1);
        g.add(new Fader(this, P("vol")), 18, 8, 6, 1);
        Seg yt = new Seg(this, P("ytarget"), "height → timbre", "→ filter", "→ both");
        yt.title = null;
        g.add(yt, 0, 9, 10, 1);
        addKeyOptions(g, 10, 9);
        addKeys(g, 10, 6);
    }

    /** the harmonics of the newest note, as the engine has them right now */
    class Spectrum extends TView {
        Spectrum(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            int k = Math.max(1, Math.round(st[6]));
            int shown = Math.min(k, 64);
            float bw = w / shown;
            float base = h - Theme.px(18);
            pFill.setColor(f.rule25);
            c.drawRect(0, base, w, base + 1, pFill);
            for (int n = 0; n < shown; n++) {
                float v = st[10 + n];
                if (v <= 0.0005f) continue;
                float bh = (float) Math.sqrt(v) * (base - Theme.px(8));
                pFill.setColor(n == 0 ? accent : f.ink);
                c.drawRect(n * bw + 1, base - bh, (n + 1) * bw - 1, base, pFill);
            }
            int voices = Math.round(st[1]);
            leftText(c, voices == 0 ? "play a key — the bars are the partials of the newest note" : voices + (voices == 1 ? " voice · " : " voices · ") + k + " partials", Theme.px(6), h - Theme.px(9), pLabel);
        }
    }

    // ---------------------------------------------------------------- timbre: paint with fingers
    void buildTimbre(Grid g) {
        Param[] a = new Param[48], b = new Param[48];
        for (int i = 0; i < 48; i++) { a[i] = P("a" + (i + 1)); b[i] = P("b" + (i + 1)); }
        final Bars ba = new Bars(this, a, "timbre a"), bb = new Bars(this, b, "timbre b");
        g.add(ba, 0, 1, 16, 5);
        g.add(bb, 0, 6, 16, 5);
        g.add(new Fader(this, P("morph")), 16, 1, 8, 1);
        g.add(new Seg(this, P("blend"), "fade", "subtract", "multiply", "max", "min"), 16, 2, 8, 2);
        g.add(new Fader(this, P("oddeven")), 16, 4, 8, 1);
        g.add(new Fader(this, P("tilt")), 16, 5, 8, 1);
        g.add(new Fader(this, P("stretch")), 16, 6, 8, 1);
        g.add(new Fader(this, P("prism")), 16, 7, 8, 1);
        g.add(new Fader(this, P("partials")), 16, 8, 8, 1);
        g.add(new Fader(this, P("phrand")), 16, 9, 8, 1);
        final String[] shapes = { "saw", "square", "triangle", "sine", "organ", "bell", "vowel", "random" };
        final Seg[] hold = new Seg[2];
        Seg sa = new Seg(this, "start a from", shapes, new Seg.Pick() { public void pick(int i) { shape(ba.ps, i); ba.invalidate(); hold[0].index = -1; } });
        hold[0] = sa;
        sa.index = -1;
        g.add(sa, 0, 11, 12, 2);
        Seg sb = new Seg(this, "start b from", shapes, new Seg.Pick() { public void pick(int i) { shape(bb.ps, i); bb.invalidate(); hold[1].index = -1; } });
        hold[1] = sb;
        sb.index = -1;
        g.add(sb, 12, 11, 12, 2);
        g.add(Btn.action(this, "a → b", new Runnable() { public void run() { for (int i = 0; i < 48; i++) bb.ps[i].set(ba.ps[i].get()); bb.invalidate(); } }), 16, 10, 4, 1);
        g.add(Btn.action(this, "swap", new Runnable() { public void run() {
            for (int i = 0; i < 48; i++) { float t = ba.ps[i].get(); ba.ps[i].set(bb.ps[i].get()); bb.ps[i].set(t); }
            ba.invalidate(); bb.invalidate();
        } }), 20, 10, 4, 1);
        addKeys(g, 13, 3);
    }

    static float harm(int bar) { return bar < 32 ? bar + 1 : (float) (32 * Math.pow(4, (bar - 31) / 16.0)); }

    static void shape(Param[] ps, int kind) {
        java.util.Random r = new java.util.Random();
        for (int i = 0; i < ps.length; i++) {
            float h = harm(i);
            int hi = Math.round(h);
            float amp;
            switch (kind) {
                case 0: amp = 1f / h; break;
                case 1: amp = i < 32 ? ((hi & 1) == 1 ? 1f / h : 0) : 0.5f / h; break;
                case 2: amp = i < 32 ? ((hi & 1) == 1 ? 1f / (h * h) : 0) : 0.5f / (h * h); break;
                case 3: amp = i == 0 ? 1 : 0; break;
                case 4: amp = (hi == 1 || hi == 2 || hi == 3 || hi == 4 || hi == 6 || hi == 8 || hi == 16) ? 0.7f / (float) Math.sqrt(h) : 0; break;
                case 5: amp = (hi == 1 ? 1 : 0) + (Math.abs(h - 2.76f) < 0.6f || Math.abs(h - 5.4f) < 0.6f || Math.abs(h - 8.9f) < 0.8f ? 0.6f : 0) + 0.02f / h; break;
                case 6: { // a vowel: formants near 700 and 1200 Hz on a 150 Hz voice
                    float f = h * 150;
                    amp = 0.25f / h + (float) (Math.exp(-Math.pow((f - 700) / 160, 2)) + 0.7 * Math.exp(-Math.pow((f - 1200) / 220, 2)) + 0.3 * Math.exp(-Math.pow((f - 2600) / 300, 2)));
                    break;
                }
                default: amp = r.nextFloat() * r.nextFloat() / (float) Math.sqrt(h); break;
            }
            ps[i].set((float) Math.sqrt(Math.max(0, Math.min(1, amp))));
        }
    }

    /** bars you paint with any number of fingers; drag across to sweep a line of values */
    public static class Bars extends TView {
        public final Param[] ps;
        final String title;
        final float[] lastX = new float[10], lastY = new float[10];
        final boolean[] down = new boolean[10];
        public boolean harmonics = true;
        public Bars(Context c, Param[] ps, String title) { super(c); this.ps = ps; this.title = title; }

        @Override public boolean tick() { return true; }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            int n = ps.length;
            float bw = w / n, top = Theme.px(18);
            for (int i = 0; i < n; i++) {
                float v = ps[i].get();
                float bh = v * (h - top - 2);
                pFill.setColor(i < 32 || !harmonics ? accent : Theme.alpha(accent, 0.65f));
                if (bh > 0.5f) c.drawRect(i * bw + 1, h - bh, (i + 1) * bw - 1, h, pFill);
            }
            leftText(c, title, Theme.px(6), Theme.px(10), pLabel);
            if (harmonics && n == 48) {
                pFill.setColor(f.rule25);
                c.drawRect(32 * bw, top, 32 * bw + 1, h, pFill);
                rightText(c, "1 … 32 · 33 … 128", w - Theme.px(6), Theme.px(10), pLabel);
            }
        }

        void paint(float x0, float y0, float x1, float y1) {
            float w = getWidth(), h = getHeight(), top = Theme.px(18);
            int n = ps.length;
            int i0 = (int) (x0 / w * n), i1 = (int) (x1 / w * n);
            int lo = Math.max(0, Math.min(i0, i1)), hi = Math.min(n - 1, Math.max(i0, i1));
            for (int i = lo; i <= hi; i++) {
                float t = i1 == i0 ? 1 : (float) (i - i0) / (i1 - i0);
                float y = y0 + (y1 - y0) * t;
                ps[i].set(Math.max(0, Math.min(1, (h - y) / (h - top))));
            }
            invalidate();
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            switch (a) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_POINTER_DOWN: {
                    int i = e.getActionIndex(), pid = e.getPointerId(i);
                    if (pid >= 10) break;
                    down[pid] = true;
                    lastX[pid] = e.getX(i); lastY[pid] = e.getY(i);
                    paint(lastX[pid], lastY[pid], lastX[pid], lastY[pid]);
                    break;
                }
                case MotionEvent.ACTION_MOVE:
                    for (int i = 0; i < e.getPointerCount(); i++) {
                        int pid = e.getPointerId(i);
                        if (pid >= 10 || !down[pid]) continue;
                        float x = e.getX(i), y = e.getY(i);
                        paint(lastX[pid], lastY[pid], x, y);
                        lastX[pid] = x; lastY[pid] = y;
                    }
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_POINTER_UP: {
                    int pid = e.getPointerId(e.getActionIndex());
                    if (pid < 10) down[pid] = false;
                    break;
                }
                case MotionEvent.ACTION_CANCEL:
                    for (int i = 0; i < 10; i++) down[i] = false;
                    break;
            }
            return true;
        }
    }

    // ---------------------------------------------------------------- filter
    void buildFilter(Grid g) {
        final Param ft = P("ftype"), rt = P("frestype");
        g.add(new Stepper(this, ft, FILTER_NAMES, "filter shape"), 0, 1, 8, 2);
        g.add(new Stepper(this, rt, RES_NAMES, "resonance shape"), 8, 1, 8, 2);
        g.add(new Response(this), 0, 3, 16, 5);
        Param[] cv = new Param[24];
        for (int i = 0; i < 24; i++) cv[i] = P("c" + (i + 1));
        Bars cb = new Bars(this, cv, "drawn shape");
        cb.harmonics = false;
        g.add(cb, 16, 1, 8, 7);
        g.add(new Fader(this, P("ffreq")), 0, 8, 8, 1);
        g.add(new Fader(this, P("fwidth")), 8, 8, 8, 1);
        g.add(new Fader(this, P("fres")), 16, 8, 8, 1);
        g.add(new Fader(this, P("fresw")), 0, 9, 8, 1);
        g.add(new Fader(this, P("fkb")), 8, 9, 8, 1);
        g.add(new Fader(this, P("fenv")), 16, 9, 8, 1);
        g.add(new Fader(this, P("flforate")), 0, 10, 8, 1);
        g.add(new Fader(this, P("flfodepth")), 8, 10, 8, 1);
        g.add(new Fader(this, P("phmix")), 16, 10, 8, 1);
        g.add(new Fader(this, P("phwidth")), 0, 11, 8, 1);
        g.add(new Fader(this, P("phofs")), 8, 11, 8, 1);
        g.add(new Fader(this, P("phspeed")), 16, 11, 8, 1);
        g.add(new Fader(this, P("fa")), 0, 12, 6, 1);
        g.add(new Fader(this, P("fd")), 6, 12, 6, 1);
        g.add(new Fader(this, P("fs")), 12, 12, 6, 1);
        g.add(new Fader(this, P("fr")), 18, 12, 6, 1);
        addKeys(g, 13, 3);
    }

    /** prev / next through a named INT param; tap the middle to step forward */
    public static class Stepper extends TView {
        final Param p;
        final String[] names;
        final String title;
        public Stepper(Context c, Param p, String[] names, String title) { super(c); this.p = p; this.names = names; this.title = title; }
        float shown = -1;
        @Override public boolean tick() { float v = p.get(); if (v != shown) { shown = v; return true; } return false; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), bw = Math.min(w * 0.18f, h * 1.2f);
            skewLine(c, 2, 2, bw - 2, h - 2, 0, f.ink, 1.2f);
            skewLine(c, w - bw + 2, 2, w - 2, h - 2, 0, f.ink, 1.2f);
            centerText(c, "‹", bw / 2, h / 2, pValue);
            centerText(c, "›", w - bw / 2, h / 2, pValue);
            int i = Math.round(p.get() - p.min);
            String n = i >= 0 && i < names.length ? names[i] : String.valueOf(i);
            centerText(c, title, w / 2, h * 0.3f, pLabel);
            centerText(c, fit(n, pValue, w - 2 * bw - 8), w / 2, h * 0.66f, pValue);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() != MotionEvent.ACTION_UP) return true;
            float w = getWidth(), bw = Math.min(w * 0.18f, getHeight() * 1.2f);
            int n = Math.round(p.max - p.min) + 1;
            int i = Math.round(p.get() - p.min);
            i = e.getX() < bw ? (i - 1 + n) % n : (i + 1) % n;
            p.set(p.min + i);
            invalidate();
            return true;
        }
    }

    /** what the filter does across the spectrum, drawn from the same shape functions */
    class Response extends TView {
        Response(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            int type = Math.round(P("ftype").get());
            float fn = P("ffreq").get();
            float lfc = (float) (Math.log(20) / Math.log(2)) + fn * 9.9658f;
            float wOct = (float) (0.1 * Math.pow(40, P("fwidth").get()));
            float res = P("fres").get(), rw = (float) (0.05 * Math.pow(40, P("fresw").get()));
            float[] cv = new float[24];
            for (int i = 0; i < 24; i++) cv[i] = P("c" + (i + 1)).get();
            int cols = 96;
            float cw = w / cols;
            for (int i = 0; i < cols; i++) {
                float lf = 4.32f + 10.0f * i / cols; // 20 Hz .. 20 kHz
                float d = (lf - lfc) / wOct;
                float g = shape(type, d, cv);
                if (res > 0) {
                    float dr = (lf - lfc) / rw;
                    float r = (float) Math.exp(-8 * dr * dr);
                    g = Math.max(0, g * (1 + res * 5 * r) + res * r * 0.5f);
                }
                float y = Math.min(1, g / 2.2f) * (h - Theme.px(20));
                pFill.setColor(accent);
                c.drawRect(i * cw, h - y, (i + 1) * cw - 1, h, pFill);
            }
            float x = (lfc - 4.32f) / 10f * w;
            pFill.setColor(f.ink);
            c.drawRect(x - 1, 0, x + 1, h, pFill);
            leftText(c, "response · 20 hz … 20 khz", Theme.px(6), Theme.px(10), pLabel);
        }
        float shape(int t, float d, float[] cv) {
            float ad = Math.abs(d);
            switch (t) {
                case 0: return d < 0 ? 1 : Math.max(0, 1 - d);
                case 1: return (float) (1 / Math.sqrt(1 + Math.pow(2, 4 * d)));
                case 2: return (float) (1 / Math.sqrt(1 + Math.pow(2, 8 * d)));
                case 3: return (float) (1 / Math.sqrt(1 + Math.pow(2, 2 * d)));
                case 4: return d > 0 ? 1 : Math.max(0, 1 + d);
                case 5: return (float) (1 / Math.sqrt(1 + Math.pow(2, -4 * d)));
                case 6: return (float) (1 / Math.sqrt(1 + Math.pow(2, -8 * d)));
                case 7: return (float) (1 / Math.sqrt(1 + Math.pow(2, -2 * d)));
                case 8: return Math.max(0, 1 - ad);
                case 9: { double q = Math.pow(2, d) - Math.pow(2, -d); return (float) (1 / Math.sqrt(1 + 1.5 * q * q)); }
                case 10: return ad < 1 ? 1 : Math.max(0, 2 - ad);
                case 11: return 0.15f + 0.85f * Math.max(0, 1 - ad);
                case 12: return 1 - Math.max(0, 1 - ad);
                case 13: return (float) (1 - Math.exp(-8 * d * d));
                case 14: return (float) (0.5 + 0.5 * Math.cos(Math.PI * d));
                case 15: return (float) ((0.5 + 0.5 * Math.cos(Math.PI * d)) * Math.max(0, 1 - ad * 0.25));
                case 16: { double cc = Math.cos(1.5707963 * Math.max(-1, Math.min(1, d))); return (float) (cc * cc * cc * cc); }
                default: {
                    float x = Math.max(0, Math.min(1, d * 0.125f + 0.5f)) * 23;
                    int i = (int) x, j = Math.min(23, i + 1);
                    return cv[i] + (cv[j] - cv[i]) * (x - i);
                }
            }
        }
    }

    // ---------------------------------------------------------------- resynth
    Wave wave;

    void buildResynth(Grid g) {
        wave = new Wave(this, M, 1, 1);
        wave.hint = "load a sound — then drag here to scrub through it";
        g.add(wave, 0, 1, 16, 4);
        g.add(new Sono(this), 0, 5, 16, 4);
        Btn load = Btn.action(this, "load sound", new Runnable() { public void run() {
            pickSample(0, new Loaded() { public void loaded(boolean ok, String name) {
                if (ok) { P("rson").set(1); toast("analysing " + name + "…"); }
            } });
        } });
        load.primary = true;
        load.sub = "tap grab or a file";
        g.add(load, 16, 1, 8, 2);
        g.add(Btn.toggle(this, P("rson"), "resynth on"), 16, 3, 8, 1);
        g.add(new Status(this), 16, 4, 8, 1);
        Seg rp = new Seg(this, P("rspitch"), "keys set pitch", "follow melody");
        rp.title = null;
        g.add(rp, 16, 5, 8, 1);
        Seg rl = new Seg(this, P("rsloop"), "once", "loop", "ping pong");
        rl.title = null;
        g.add(rl, 16, 6, 8, 1);
        g.add(Btn.action(this, "analyse again", new Runnable() { public void run() { Native.cmd(M, 3); } }), 16, 7, 4, 1);
        g.add(Btn.action(this, "forget", new Runnable() { public void run() { Native.cmd(M, 4); P("rson").set(0); } }), 20, 7, 4, 1);
        g.add(new Fader(this, P("rsmix")), 16, 8, 8, 1);
        g.add(new Fader(this, P("rsspeed")), 0, 9, 8, 1);
        g.add(new Fader(this, P("rsstart")), 8, 9, 8, 1);
        g.add(new Fader(this, P("rsform")), 16, 9, 8, 1);
        g.add(new Fader(this, P("rssharp")), 0, 10, 8, 1);
        g.add(new Fader(this, P("blur")), 8, 10, 8, 1);
        g.add(new Fader(this, P("ffreq")), 16, 10, 8, 1);
        addKeyOptions(g, 0, 11);
        addKeys(g, 12, 4);
    }

    @Override public void onTick() {
        if (wave != null && page == 3) {
            wave.nmarks = 1;
            wave.marks[0] = st[0];
        }
    }

    class Status extends TView {
        Status(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            int s = Math.round(st[2]);
            String t = s == 1 ? "analysing…" : s == 2 ? Math.round(st[3]) + " frames · " + Keys.noteName(Math.round(st[4])).toLowerCase() : "no sound yet";
            leftText(c, t, 0, getHeight() / 2f, pValue);
        }
    }

    /** the analysed harmonics over time: 128 columns x 32 rows of squares */
    class Sono extends TView {
        final float[] a = new float[128 * 32];
        int n, tickc;
        Sono(Context c) { super(c); }
        @Override public boolean tick() { if (--tickc <= 0) { n = Native.readArray(M, 2, a); tickc = 15; } return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            if (n < 128 * 32 || st[2] < 1.5f) { centerText(c, "harmonics over time appear here", w / 2, h / 2, pLabel); return; }
            float cw = w / 128f, rh = h / 32f;
            for (int x = 0; x < 128; x++)
                for (int y = 0; y < 32; y++) {
                    float v = a[x * 32 + y];
                    if (v < 0.04f) continue;
                    pFill.setColor(Theme.alpha(f.ink, Math.min(1, v)));
                    c.drawRect(x * cw, h - (y + 1) * rh, (x + 1) * cw, h - y * rh, pFill);
                }
            pFill.setColor(accent);
            float px = st[0] * w;
            c.drawRect(px - 1, 0, px + 1, h, pFill);
        }
    }

    // ---------------------------------------------------------------- env + fx
    void buildEnv(Grid g) {
        g.add(new Fader(this, P("aa"), true), 0, 1, 3, 6);
        g.add(new Fader(this, P("ad"), true), 3, 1, 3, 6);
        g.add(new Fader(this, P("as"), true), 6, 1, 3, 6);
        g.add(new Fader(this, P("ar"), true), 9, 1, 3, 6);
        g.add(new Fader(this, P("velsens")), 12, 1, 6, 1);
        g.add(new Fader(this, P("voices")), 18, 1, 6, 1);
        g.add(new Fader(this, P("glide")), 12, 2, 6, 1);
        g.add(Btn.toggle(this, P("mono"), "mono legato"), 18, 2, 6, 1);
        g.add(new Fader(this, P("vibd")), 12, 3, 6, 1);
        g.add(new Fader(this, P("vibr")), 18, 3, 6, 1);
        g.add(new Fader(this, P("sub")), 12, 4, 6, 1);
        g.add(new Fader(this, P("uni")), 18, 4, 6, 1);
        g.add(new Fader(this, P("unidet")), 12, 5, 6, 1);
        g.add(new Fader(this, P("unipan")), 18, 5, 6, 1);
        g.add(new Fader(this, P("blura")), 12, 6, 6, 1);
        g.add(new Fader(this, P("blurd")), 18, 6, 6, 1);
        g.add(new Fader(this, P("drive")), 0, 7, 8, 1);
        g.add(new Fader(this, P("chorus")), 8, 7, 8, 1);
        g.add(new Fader(this, P("vol")), 16, 7, 8, 1);
        g.add(new Fader(this, P("dlmix")), 0, 8, 8, 1);
        g.add(new Fader(this, P("dltime")), 8, 8, 8, 1);
        g.add(new Fader(this, P("dlfb")), 16, 8, 8, 1);
        g.add(new Fader(this, P("rvmix")), 0, 9, 8, 1);
        g.add(new Fader(this, P("rvsize")), 8, 9, 8, 1);
        g.add(new Fader(this, P("partials")), 16, 9, 8, 1);
        addKeyOptions(g, 0, 10);
        addKeys(g, 11, 5);
    }

    @Override public String[] help() {
        return new String[] {
            "keys — play with up to ten fingers; slide along with glide on to bend",
            "finger height in a key — morphs timbre a→b and/or opens the filter (play page)",
            "timbre page — paint the harmonics of a and b with your fingers; drag to sweep",
            "shape buttons — start a timbre from saw, square, bell, vowel, random…",
            "filter page — 18 shapes; pick 'drawn shape' and paint your own on the right",
            "resynth — load sound (grab the tap or a file); it turns into harmonics",
            "drag on the waveform — scrub through the sound while you hold notes",
            "follow its melody — notes follow the recording's own pitch, transposed",
            "faders — drag anywhere · double-tap resets · a second finger = fine",
            "presets ▾ — factory sounds and your own",
        };
    }
}
