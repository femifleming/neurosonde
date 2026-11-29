package com.femi.tafel.apps;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.widget.EditText;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.HomeActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.Player;
import com.femi.tafel.Presets;
import com.femi.tafel.TafelApp;
import com.femi.tafel.Tap;
import com.femi.tafel.Wav;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import com.femi.tafel.ui.Wave;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Date;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * cs8 cassetter — 16 tapes of grains (the cassetter plug-in, Tone.js GrainPlayer port), for fingers.
 * Pads play tapes (o once · l loop while held · r reverse · q reverse loop), the reel scrubs the selected
 * tape, every knob is one of 36 steps (0-z, as in the app) with its own LFO. Tapes are recorded from the Tap
 * and kept in /sdcard/Tafel/Cassetter, with the knobs, so they come back next time. Seaflake grid notes
 * C1..D#2 (36..51) play tapes 0..f.
 */
public class CassetterActivity extends BaseActivity {
    static final int M = Native.CASSETTER;
    static final int TAPES = 16, SLOTS = 19, FIRST_NOTE = 36;
    // commands (Cassetter.cpp)
    static final int C_TRIGGER = 1, C_STOP = 2, C_STEP = 3, C_LFO = 4, C_MODE = 5, C_CLEAR = 6, C_STOPALL = 7, C_SELECT = 8, C_RESETKNOBS = 10, C_REC_FREEZE = 11;

    // knob ids 1..18 (Cassetter.cpp knobs::Id), in the app's display order
    static final String[] KNOB = { "", "volume", "grain size", "playback rate", "detune", "overlap", "loop start", "loop end",
            "bit crusher", "delay time", "feedback", "highpass", "lowpass", "decay", "pan", "smear", "reverb", "delay type", "delay filter" };
    static final String[] SHORT = { "", "volume", "grain", "rate", "detune", "overlap", "start", "end",
            "bits", "delay", "feedback", "highpass", "lowpass", "decay", "pan", "smear", "reverb", "dly type", "dly filter" };
    static final int[] DEF ={ 0, 35, 13, 11, 18, 17, 0, 0, 35, 0, 0, 0, 35, 35, 17, 0, 0, 0, 0 };
    static final int[] CHOICES = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 3 };
    static final int[] ORDER = { 1, 14, 13, 2, 3, 4, 5, 6, 7, 8, 15, 9, 10, 17, 18, 11, 12, 16 };
    static final String STEPS = "0123456789abcdefghijklmnopqrstuvwxyz";
    static final String[] MODE_CH = { "o", "l", "r", "q" };
    static final String[] WAVES = { "tri", "rmp", "slw", "rnd" };

    // the module's table (readArray 1): steps[16][19], live[16][19], lfo[16][19][3], modes[16]
    final float[] table = new float[TAPES * SLOTS * 5 + TAPES];
    int selected, knob = 2;
    static String[] paths = new String[TAPES], names = new String[TAPES];
    static boolean restored;
    long recStart;

    @Override public int mod() { return M; }
    @Override public String title() { return "cassetter"; }
    @Override public String[] pages() { return new String[] { "tapes", "knobs", "mixer", "sets" }; }
    @Override public boolean hasPresets() { return false; }

    float step(int t, int k) { return table[t * SLOTS + k]; }
    float live(int t, int k) { return table[TAPES * SLOTS + t * SLOTS + k]; }
    int lfo(int t, int k, int f) { return Math.round(table[TAPES * SLOTS * 2 + (t * SLOTS + k) * 3 + f]); }
    int mode(int t) { return Math.round(table[TAPES * SLOTS * 5 + t]); }

    @Override protected void onCreate(android.os.Bundle b) {
        super.onCreate(b);
        Native.readArray(M, 1, table);
        if (!restored) { restored = true; restore(new File(dir(), "state.json"), true); }
    }

    @Override protected void onPause() {
        save(new File(dir(), "state.json"));
        super.onPause();
    }

    static File dir() { File d = new File(TafelApp.root, "Cassetter"); d.mkdirs(); return d; }

    void select(int t) {
        selected = t;
        Native.cmd(M, C_SELECT, t);
        if (reel != null) reel.npeaks = 0; // reload
        if (modeSeg != null) { modeSeg.index = mode(t); modeSeg.title = "mode of tape " + hex(t); modeSeg.invalidate(); }
    }

    // ------------------------------------------------------------------ tapes page
    Wave reel;
    Seg modeSeg;

    @Override public void build(Grid g) {
        reel = null;
        modeSeg = null;
        addTabs(g, 0, 0, 12, 1);
        switch (page) {
            case 1: buildKnobs(g); break;
            case 2: buildMixer(g); break;
            case 3: buildSets(g); break;
            default: buildTapes(g); break;
        }
        // apricot's accent sits close to the ground, so the kit falls back to ink, and a selected tab would be
        // ink text on ink: selections use the palette accent itself (light blue on apricot, as on the sleeves)
        for (int i = 0; i < g.getChildCount(); i++)
            if (g.getChildAt(i) instanceof Seg) ((Seg) g.getChildAt(i)).accent(Theme.cur.accent);
    }

    void buildTapes(Grid g) {
        g.add(new Pads(this), 0, 1, 12, 15);
        reel = new Wave(this, M, 1, 0);
        reel.hint = "an empty tape · hold rec to record the tap onto it";
        reel.painter = new Surface.Painter() { public void paint(Surface s, Canvas c, float w, float h) { paintReel(c, w, h); } };
        g.add(reel, 12, 1, 12, 6);
        modeSeg = new Seg(this, "mode of tape " + hex(selected), new String[] { "o once", "l loop", "r reverse", "q rev loop" }, new Seg.Pick() {
            public void pick(int i) { Native.event(M, Native.EV_CMD, C_MODE, 0, 0, selected, i, 0, 0); }
        });
        modeSeg.index = mode(selected);
        g.add(modeSeg, 12, 7, 12, 2);
        Btn rec = Btn.hold(this, "hold: rec", new Runnable() { public void run() {
            recStart = SystemClock.uptimeMillis();
            if (!recFromInput() && Tap.source == Tap.NONE) toast("the tap has no source yet — open tap first, or route an app in with → fx");
        } }, new Runnable() { public void run() {
            float secs = Math.max(0.25f, Math.min(30f, (SystemClock.uptimeMillis() - recStart) / 1000f + 0.05f));
            recordTape(selected, secs);
        } });
        rec.sub = "records the tap";
        g.add(rec, 12, 9, 4, 2);
        Btn grab = Btn.action(this, "load ▾", new Runnable() { public void run() { loadMenu(selected); } });
        grab.sub = "grab · file";
        g.add(grab, 16, 9, 4, 2);
        Btn style = Btn.action(this, "style ▾", new Runnable() { public void run() { styleMenu(selected); } });
        style.sub = "knob recipes";
        g.add(style, 20, 9, 4, 2);
        recBtn = rec;
        Seg src = new Seg(this, null, new String[] { "auto", "tap", "input" }, new Seg.Pick() {
            public void pick(int i) { TafelApp.prefs.edit().putInt("cassetterRecSrc", i).apply(); }
        });
        src.index = TafelApp.prefs.getInt("cassetterRecSrc", 0);
        g.add(src, 12, 11, 6, 1);
        g.add(Btn.action(this, "stop all", new Runnable() { public void run() { Native.cmd(M, C_STOPALL); } }), 18, 11, 3, 1);
        Btn clear = Btn.action(this, "clear", null);
        clear.onTap = new Runnable() { public void run() { toast("long-press clear to empty tape " + hex(selected)); } };
        clear.onLong = new Runnable() { public void run() { clearTape(selected); } };
        g.add(clear, 21, 11, 3, 1);
        int[] quick = { 2, 3, 4, 6, 7, 15 };
        for (int i = 0; i < quick.length; i++) g.add(new StepBar(this, quick[i]), 12 + (i % 2) * 6, 12 + i / 2, 6, 1);
        g.add(new StepBar(this, 16), 12, 15, 6, 1);
        Fader room = new Fader(this, P("rvbdecay"));
        room.labelOverride = "room";
        g.add(room, 18, 15, 6, 1);
    }

    void paintReel(Canvas c, float w, float h) {
        Theme.Field f = Theme.cur;
        Paint p = Theme.fill(f.ink);
        float a = st[99], b = st[100];
        if (st[32 + selected] > 0.5f && b > a) {
            p.setColor(Theme.alpha(f.accent, 0.35f));
            c.drawRect(0, 0, a * w, h, p);
            c.drawRect(b * w, 0, w, h, p);
        }
        if (st[selected] > 0) {
            p.setColor(f.edge);
            float x = st[48 + selected] * w;
            c.drawRect(x - Theme.px(1.5f), 0, x + Theme.px(1.5f), h, p);
        }
        if (st[98] >= 0) {
            p.setColor(f.ink);
            float x = st[98] * w;
            c.drawRect(x - Theme.px(3), 0, x + Theme.px(3), h, p);
        }
        Paint t = Theme.mono(f.dim, 12, false);
        String n = names[selected] != null ? names[selected] : "";
        c.drawText("tape " + hex(selected) + (st[32 + selected] > 0.5f ? String.format(Locale.US, " · %.2f s · %s", st[64 + selected], n) : "") + " · drag to scrub", Theme.px(6), Theme.px(14), t);
    }

    static String hex(int t) { return Integer.toHexString(t); }

    /** the 4x4 pads: tap plays the tape in its mode (loops hold), each finger its own tape */
    class Pads extends TView {
        final int[] padOf = new int[10];
        final float[] thumb = new float[256];
        final Paint big = Theme.text(Theme.cur.ink, 26, true), mid = Theme.mono(Theme.cur.ink, 14, true);
        Pads(Context c) { super(c); Arrays.fill(padOf, -1); }
        @Override public boolean tick() { return true; }

        int padAt(float x, float y) {
            int col = (int) (x / (getWidth() / 4f)), row = (int) (y / (getHeight() / 4f));
            if (col < 0 || col > 3 || row < 0 || row > 3) return -1;
            return row * 4 + col;
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth() / 4f, h = getHeight() / 4f, gap = Theme.px(3);
            for (int t = 0; t < TAPES; t++) {
                float l = (t % 4) * w + gap, tp = (t / 4) * h + gap, r = l + w - 2 * gap, b = tp + h - 2 * gap;
                boolean has = st[32 + t] > 0.5f, playing = st[t] > 0;
                float lvl = Math.min(1, st[81 + t] * 1.5f);
                zone(c, l, tp, r, b, false);
                if (playing) {
                    pFill.setColor(Theme.alpha(accent, 0.45f + 0.55f * lvl));
                    c.drawRect(l, b - (b - tp) * Math.max(0.15f, lvl), r, b, pFill);
                }
                if (has) {
                    int n = Native.readArray(M, 100 + t, thumb) / 2;
                    pFill.setColor(Theme.alpha(f.ink, 0.45f));
                    float mid2 = tp + (b - tp) * 0.62f, amp = (b - tp) * 0.18f;
                    for (int i = 0; i < n; i++) {
                        float x = l + (r - l) * i / n;
                        c.drawRect(x, mid2 - thumb[2 * i + 1] * amp, x + Math.max(1, (r - l) / n - 1), mid2 - thumb[2 * i] * amp + 1, pFill);
                    }
                }
                if (t == selected) {
                    pLine.setColor(f.ink);
                    pLine.setStrokeWidth(Theme.px(2.5f));
                    c.drawRect(l + Theme.px(1), tp + Theme.px(1), r - Theme.px(1), b - Theme.px(1), pLine);
                    pLine.setStrokeWidth(Theme.px(1));
                    pLine.setColor(f.rule35);
                }
                big.setColor(has ? f.ink : f.dim);
                c.drawText(hex(t), l + Theme.px(10), tp + Theme.px(30), big);
                int sc = Math.round(st[16 + t]);
                String state = sc >= 0 && sc < 4 ? MODE_CH[sc] : ".";
                mid.setColor(f.ink);
                c.drawText(MODE_CH[mode(t)] + "  " + state, r - Theme.px(46), tp + Theme.px(24), mid);
                if (!has) centerText(c, "empty", (l + r) / 2, b - Theme.px(18), pLabel);
                else c.drawText(fit(names[t] != null ? lc(names[t]) : "", pLabel, r - l - Theme.px(16)), l + Theme.px(10), b - Theme.px(10), pLabel);
            }
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            switch (a) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_POINTER_DOWN: {
                    int i = e.getActionIndex(), pid = e.getPointerId(i);
                    if (pid >= 10) break;
                    int t = padAt(e.getX(i), e.getY(i));
                    if (t < 0) break;
                    select(t);
                    if (st[32 + t] < 0.5f) { loadMenu(t); break; }
                    padOf[pid] = t;
                    Native.noteOn(M, 600 + pid, FIRST_NOTE + t, 1f, 0.5f);
                    break;
                }
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_POINTER_UP: {
                    int i = e.getActionIndex(), pid = e.getPointerId(i);
                    if (pid < 10 && padOf[pid] >= 0) { Native.noteOff(M, 600 + pid); padOf[pid] = -1; }
                    break;
                }
                case MotionEvent.ACTION_CANCEL:
                    for (int pid = 0; pid < 10; pid++) if (padOf[pid] >= 0) { Native.noteOff(M, 600 + pid); padOf[pid] = -1; }
                    break;
            }
            invalidate();
            return true;
        }
    }

    // ------------------------------------------------------------------ a knob as 36 square steps (0-z)
    class StepBar extends TView {
        int k;
        boolean vertical, selectsKnob;
        int tape = -1; // -1 = the selected tape
        long lastTap;
        StepBar(Context c, int k) { super(c); this.k = k; }
        int t() { return tape >= 0 ? tape : selected; }
        int max() { return CHOICES[k] > 0 ? CHOICES[k] - 1 : 35; }
        @Override public boolean tick() { return true; }

        String valueText(int s) {
            if (k == 17) return s == 0 ? "pitch" : "fade";
            if (k == 18) return s == 0 ? "off" : s == 1 ? "lowpass" : "highpass";
            if (k == 13 && s >= 35) return "never";
            if (k == 14) return s == 17 ? "c" : (s < 17 ? "l" + (17 - s) : "r" + (s - 17));
            return String.valueOf(STEPS.charAt(Math.max(0, Math.min(35, s))));
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            int s = Math.round(step(t(), k));
            float lv = live(t(), k);
            int lfoDepth = lfo(t(), k, 2);
            boolean sel = selectsKnob && k == knob;
            if (sel) zone(c, 0, 0, w, h, true);
            if (vertical) {
                int n = max() + 1;
                float top = Theme.px(18), bot = h - Theme.px(18), ch = (bot - top) / n;
                for (int i = 0; i < n; i++) {
                    float y = bot - (i + 1) * ch;
                    pFill.setColor(i <= s ? accent : f.rule15);
                    c.drawRect(w * 0.25f, y + 1, w * 0.75f, y + ch - 1, pFill);
                }
                if (lfoDepth != 0) { pFill.setColor(f.edge); float y = bot - (lv + 0.5f) * ch; c.drawRect(w * 0.15f, y - 1, w * 0.85f, y + 1, pFill); }
                centerText(c, fit(SHORT[k], pLabel, w), w / 2, Theme.px(9), pLabel);
                centerText(c, valueText(s), w / 2, h - Theme.px(8), pValue);
                return;
            }
            float labelW = Math.min(w * 0.36f, Theme.px(118)), valueW = Theme.px(56);
            float l = labelW, r = w - valueW;
            int n = max() + 1;
            float cw = (r - l) / n, cy = h / 2, ch = Math.min(h * 0.5f, Theme.px(16));
            for (int i = 0; i < n; i++) {
                pFill.setColor(i <= s ? accent : f.rule15);
                c.drawRect(l + i * cw + 1, cy - ch / 2, l + (i + 1) * cw - 1, cy + ch / 2, pFill);
            }
            if (lfoDepth != 0 && CHOICES[k] == 0) {
                pFill.setColor(f.edge);
                float x = l + (lv + 0.5f) * cw;
                c.drawRect(x - Theme.px(1), cy - ch / 2 - Theme.px(4), x + Theme.px(1), cy + ch / 2 + Theme.px(4), pFill);
            }
            pLabel.setColor(sel ? f.ink : f.dim);
            String name = w < Theme.px(330) ? SHORT[k] : KNOB[k];
            leftText(c, fit(name + (lfoDepth != 0 ? " ~" : ""), pLabel, labelW - Theme.px(6)), 0, cy, pLabel);
            pLabel.setColor(f.dim);
            rightText(c, valueText(s), w, cy, pValue);
        }

        void setFrom(float x, float y) {
            int n = max() + 1, s;
            if (vertical) {
                float top = Theme.px(18), bot = getHeight() - Theme.px(18);
                s = (int) Math.floor((bot - y) / ((bot - top) / n));
            } else {
                float l = Math.min(getWidth() * 0.36f, Theme.px(118)), r = getWidth() - Theme.px(56);
                s = (int) Math.floor((x - l) / ((r - l) / n));
            }
            s = Math.max(0, Math.min(n - 1, s));
            Native.event(M, Native.EV_CMD, C_STEP, 0, 0, t(), k, s, 0);
            table[t() * SLOTS + k] = s;
            invalidate();
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: {
                    getParent().requestDisallowInterceptTouchEvent(true);
                    if (selectsKnob) { knob = k; if (lfoPanel != null) lfoPanel.invalidate(); }
                    float l = Math.min(getWidth() * 0.36f, Theme.px(118));
                    long now = e.getEventTime();
                    if (now - lastTap < 280) {
                        Native.event(M, Native.EV_CMD, C_STEP, 0, 0, t(), k, DEF[k], 0);
                        lastTap = 0;
                        return true;
                    }
                    lastTap = now;
                    if (CHOICES[k] > 0) {
                        int s = (Math.round(step(t(), k)) + 1) % CHOICES[k];
                        Native.event(M, Native.EV_CMD, C_STEP, 0, 0, t(), k, s, 0);
                        table[t() * SLOTS + k] = s;
                        return true;
                    }
                    if (vertical || e.getX() >= l) setFrom(e.getX(), e.getY());
                    return true;
                }
                case MotionEvent.ACTION_MOVE:
                    if (CHOICES[k] == 0 && (vertical || e.getX() >= Math.min(getWidth() * 0.36f, Theme.px(118)) * 0.5f)) setFrom(e.getX(), e.getY());
                    return true;
            }
            return true;
        }
    }

    // ------------------------------------------------------------------ knobs page
    LfoPanel lfoPanel;

    void buildKnobs(Grid g) {
        g.add(new TapeStrip(this), 12, 0, 12, 1);
        for (int i = 0; i < ORDER.length; i++) {
            StepBar s = new StepBar(this, ORDER[i]);
            s.selectsKnob = true;
            g.add(s, (i / 9) * 12, 1 + i % 9, 12, 1);
        }
        lfoPanel = new LfoPanel(this);
        g.add(lfoPanel, 0, 10, 24, 6);
    }

    /** tape selector: 16 squares */
    class TapeStrip extends TView {
        TapeStrip(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth() / 16f, h = getHeight();
            for (int t = 0; t < TAPES; t++) {
                boolean has = st[32 + t] > 0.5f;
                pFill.setColor(t == selected ? f.ink : (st[t] > 0 ? accent : has ? f.tint2 : f.tint));
                c.drawRect(t * w + 2, 2, (t + 1) * w - 2, h - 2, pFill);
                pValue.setColor(t == selected ? f.ground : f.ink);
                centerText(c, hex(t), t * w + w / 2, h / 2, pValue);
            }
            pValue.setColor(f.ink);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                int t = Math.max(0, Math.min(15, (int) (e.getX() / (getWidth() / 16f))));
                if (t != selected) { select(t); invalidate(); }
            }
            return true;
        }
    }

    /** the LFO of the selected knob: wave · rate · depth (all steps, as in the app) */
    class LfoPanel extends TView {
        final Paint h1 = Theme.mono(Theme.cur.ink, 14, true);
        LfoPanel(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float rowH() { return (getHeight() - Theme.px(30)) / 3f; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth();
            pFill.setColor(f.rule25);
            c.drawRect(0, 0, w, 1, pFill);
            c.drawText("lfo · tape " + hex(selected) + " · " + lc(KNOB[knob]) + (CHOICES[knob] > 0 ? " (switch: no lfo)" : ""), 0, Theme.px(20), h1);
            float top = Theme.px(30), rh = rowH(), lw = Theme.px(80);
            int wave = lfo(selected, knob, 0), rate = lfo(selected, knob, 1), depth = lfo(selected, knob, 2);
            // wave
            leftText(c, "wave", 0, top + rh / 2, pLabel);
            float ww = (w - lw) / 4f;
            for (int i = 0; i < 4; i++) {
                if (i == wave) { pFill.setColor(f.accent); c.drawRect(lw + i * ww + 2, top + 4, lw + (i + 1) * ww - 2, top + rh - 4, pFill); }
                centerText(c, WAVES[i], lw + i * ww + ww / 2, top + rh / 2, pValue);
            }
            // rate (0..35)
            float y = top + rh;
            leftText(c, "rate", 0, y + rh / 2, pLabel);
            cells(c, lw, y, w - Theme.px(90), rh, rate, 36, false);
            double hz = 0.02 * Math.pow(2.0, rate / 3.5);
            rightText(c, String.format(Locale.US, hz < 1 ? "%.2fhz" : "%.1fhz", hz), w, y + rh / 2, pValue);
            // depth (-35..35)
            y += rh;
            leftText(c, "depth", 0, y + rh / 2, pLabel);
            cells(c, lw, y, w - Theme.px(90), rh, depth + 35, 71, true);
            rightText(c, depth == 0 ? "off" : (depth > 0 ? "+" : "-") + STEPS.charAt(Math.abs(depth)), w, y + rh / 2, pValue);
        }
        void cells(Canvas c, float l, float t, float r, float h, int v, int n, boolean bipolar) {
            float cw = (r - l) / n, ch = Math.min(h * 0.5f, Theme.px(16)), cy = t + h / 2;
            int z = bipolar ? n / 2 : 0;
            for (int i = 0; i < n; i++) {
                boolean on = bipolar ? (v >= z ? (i >= z && i <= v) : (i >= v && i <= z)) : i <= v;
                pFill.setColor(on ? accent : f.rule15);
                c.drawRect(l + i * cw + 0.5f, cy - ch / 2, l + (i + 1) * cw - 0.5f, cy + ch / 2, pFill);
            }
            if (bipolar) { pFill.setColor(f.ink); c.drawRect(l + z * cw + cw / 2 - 1, cy - ch, l + z * cw + cw / 2 + 1, cy + ch, pFill); }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a != MotionEvent.ACTION_DOWN && a != MotionEvent.ACTION_MOVE) return true;
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            if (CHOICES[knob] > 0) return true;
            float top = Theme.px(30), rh = rowH(), lw = Theme.px(80), w = getWidth();
            int row = (int) ((e.getY() - top) / rh);
            float x = e.getX();
            if (row == 0 && a == MotionEvent.ACTION_DOWN) {
                int i = Math.max(0, Math.min(3, (int) ((x - lw) / ((w - lw) / 4f))));
                Native.event(M, Native.EV_CMD, C_LFO, 0, 0, selected, knob, 0, i);
            } else if (row == 1) {
                int v = Math.max(0, Math.min(35, (int) ((x - lw) / ((w - Theme.px(90) - lw) / 36f))));
                Native.event(M, Native.EV_CMD, C_LFO, 0, 0, selected, knob, 1, v);
            } else if (row == 2) {
                int v = Math.max(0, Math.min(70, (int) ((x - lw) / ((w - Theme.px(90) - lw) / 71f)))) - 35;
                Native.event(M, Native.EV_CMD, C_LFO, 0, 0, selected, knob, 2, v);
            }
            invalidate();
            return true;
        }
    }

    // ------------------------------------------------------------------ mixer page
    void buildMixer(Grid g) {
        g.add(new VolumeRow(this), 0, 1, 24, 9);
        g.add(new MixerRow(this, 14, "pan"), 0, 10, 24, 1);
        g.add(new MixerRow(this, 16, "reverb"), 0, 11, 24, 1);
        g.add(new MixerRow(this, 15, "smear"), 0, 12, 24, 1);
        g.add(new MixerRow(this, 13, "decay"), 0, 13, 24, 1);
        g.add(new Fader(this, P("volume")), 0, 14, 12, 2);
        Fader room = new Fader(this, P("rvbdecay"));
        room.labelOverride = "room";
        g.add(room, 12, 14, 12, 2);
    }

    /** the 16 tape volumes as columns of 36 square steps; drag up/down, sweep across to set many; tap the foot to play */
    class VolumeRow extends TView {
        VolumeRow(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float l() { return Theme.px(70); }
        float foot() { return Theme.px(30); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = (w - l()) / 16f, top = Theme.px(20), bot = h - foot();
            leftText(c, "volume", 0, h / 2, pLabel);
            float ch = (bot - top) / 36f;
            for (int t = 0; t < TAPES; t++) {
                int s = Math.round(step(t, 1));
                float x0 = l() + t * cw + cw * 0.2f, x1 = l() + (t + 1) * cw - cw * 0.2f;
                boolean playing = st[t] > 0;
                for (int i = 0; i < 36; i++) {
                    float y = bot - (i + 1) * ch;
                    pFill.setColor(i <= s ? (playing ? f.ink : Theme.alpha(f.ink, 0.7f)) : f.rule15);
                    c.drawRect(x0, y + 0.5f, x1, y + ch - 0.5f, pFill);
                }
                float lv = live(t, 1);
                if (lfo(t, 1, 2) != 0) { pFill.setColor(f.edge); float y = bot - (lv + 0.5f) * ch; c.drawRect(x0 - 3, y - 1, x1 + 3, y + 1, pFill); }
                centerText(c, String.valueOf(STEPS.charAt(Math.max(0, Math.min(35, s)))), (x0 + x1) / 2, Theme.px(9), pLabel);
                if (playing) { pFill.setColor(f.accent); c.drawRect(x0, bot + Theme.px(4), x1, h - 2, pFill); }
                pValue.setColor(st[32 + t] > 0.5f ? f.ink : f.dim);
                centerText(c, hex(t), (x0 + x1) / 2, bot + foot() / 2 + 2, pValue);
            }
            pValue.setColor(f.ink);
        }
        int lastFootTape = -1;
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            float cw = (getWidth() - l()) / 16f, top = Theme.px(20), bot = getHeight() - foot();
            int t = (int) ((e.getX() - l()) / cw);
            if (t < 0 || t > 15) return true;
            if (a == MotionEvent.ACTION_DOWN && e.getY() > bot) { // the foot plays the tape (in its mode, like a pad)
                select(t);
                Native.noteOn(M, 700, FIRST_NOTE + t, 1f, 0.5f);
                lastFootTape = t;
                return true;
            }
            if ((a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) && lastFootTape >= 0) { Native.noteOff(M, 700); lastFootTape = -1; return true; }
            if (lastFootTape >= 0) return true;
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                int s = Math.max(0, Math.min(35, (int) ((bot - e.getY()) / ((bot - top) / 36f))));
                Native.event(M, Native.EV_CMD, C_STEP, 0, 0, t, 1, s, 0);
                table[t * SLOTS + 1] = s;
                invalidate();
            }
            return true;
        }
    }

    /** one knob for all 16 tapes side by side (drag across to sweep it over the tapes) */
    class MixerRow extends TView {
        final int k;
        final String label;
        MixerRow(Context c, int k, String label) { super(c); this.k = k; this.label = label; }
        @Override public boolean tick() { return true; }
        float l() { return Theme.px(70); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = (w - l()) / 16f;
            leftText(c, label, 0, h / 2, pLabel);
            for (int t = 0; t < TAPES; t++) {
                float s = step(t, k) / 35f;
                float x0 = l() + t * cw + 2, x1 = x0 + cw - 4;
                pFill.setColor(f.rule15);
                c.drawRect(x0, h * 0.25f, x1, h * 0.75f, pFill);
                pFill.setColor(accent);
                if (k == 14) { float mid = (x0 + x1) / 2, x = x0 + (x1 - x0) * s; c.drawRect(Math.min(mid, x), h * 0.25f, Math.max(mid, x) + 1, h * 0.75f, pFill); }
                else c.drawRect(x0, h * 0.25f, x0 + (x1 - x0) * s, h * 0.75f, pFill);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                float cw = (getWidth() - l()) / 16f;
                int t = (int) ((e.getX() - l()) / cw);
                if (t < 0 || t > 15) return true;
                float fr = (e.getX() - l() - t * cw) / cw;
                int s = Math.max(0, Math.min(35, Math.round(fr * 35)));
                Native.event(M, Native.EV_CMD, C_STEP, 0, 0, t, k, s, 0);
                table[t * SLOTS + k] = s;
                invalidate();
            }
            return true;
        }
    }

    // ------------------------------------------------------------------ sets page
    void buildSets(Grid g) {
        g.add(Btn.action(this, "save set as…", new Runnable() { public void run() { saveSetDialog(); } }), 0, 1, 8, 2);
        g.add(Btn.action(this, "load set…", new Runnable() { public void run() { loadSetDialog(); } }), 8, 1, 8, 2);
        Btn empty = Btn.action(this, "new empty set", null);
        empty.onTap = new Runnable() { public void run() { toast("long-press to clear all 16 tapes"); } };
        empty.onLong = new Runnable() { public void run() { for (int t = 0; t < TAPES; t++) { clearTape(t); Native.cmd(M, C_RESETKNOBS, t); } } };
        g.add(empty, 16, 1, 8, 2);
        g.add(new SetInfo(this), 0, 3, 24, 13);
    }

    class SetInfo extends TView {
        final Paint row = Theme.mono(Theme.cur.ink, 13, false);
        SetInfo(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float y = Theme.px(22), lh = (getHeight() - Theme.px(30)) / 17f;
            c.drawText("tape · mode · knobs (0-z, the app's order) · sound", 0, y, pLabel);
            for (int t = 0; t < TAPES; t++) {
                StringBuilder s = new StringBuilder();
                for (int k : ORDER) s.append(STEPS.charAt(Math.max(0, Math.min(35, Math.round(step(t, k))))));
                String n = st[32 + t] > 0.5f ? (names[t] != null ? lc(names[t]) : "sound") : "empty";
                c.drawText(hex(t) + "  " + MODE_CH[mode(t)] + "  " + s + "  " + n, 0, y + (t + 1) * lh, row);
            }
        }
    }

    // ------------------------------------------------------------------ loading / recording / persistence
    void loadMenu(final int t) {
        select(t);
        final String[] opts = { "grab the last 4 s of the tap", "grab the last 10 s", "grab the last 30 s", "from a file…" };
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("tape " + hex(t)).setItems(opts, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) {
                if (w < 3) recordTape(t, w == 0 ? 4 : w == 1 ? 10 : 30);
                else pickFile(new FilePick() { public void picked(File f) { loadFile(t, f.getAbsolutePath(), f.getName()); } });
            }
        }).show();
    }

    /** what feeds the input: names of the apps routed into cassetter (and the tap), "" when nothing is */
    String inputSources() {
        StringBuilder sb = new StringBuilder();
        if (Native.getRoute(Native.TAP, M) > 0.001f && Tap.source != Tap.NONE) sb.append("tap");
        for (int s = 1; s < 15; s++) {
            if (s == M || !Native.exists(s) || !Native.isOn(s) || Native.getRoute(s, M) <= 0.001f) continue;
            if (sb.length() > 0) sb.append(" + ");
            sb.append(HomeActivity.nameOf(s).toLowerCase(Locale.US));
        }
        return sb.toString();
    }

    /** where a recording comes from: the rack input (any app routed in) or the tap history */
    boolean recFromInput() {
        int src = TafelApp.prefs.getInt("cassetterRecSrc", 0);
        if (src == 1) return false;
        if (src == 2) return true;
        return inputSources().length() > 0;
    }

    Btn recBtn;

    @Override public void onTick() {
        Native.readArray(M, 1, table);
        if (recBtn != null) {
            String s = recFromInput() ? "from " + (inputSources().length() > 0 ? inputSources() : "input (nothing routed)") : "from the tap";
            if (!s.equals(recBtn.sub)) { recBtn.sub = s; recBtn.invalidate(); }
        }
    }

    void recordTape(final int t, float secs) {
        String name = "tape-" + hex(t) + "-" + new SimpleDateFormat("MMdd-HHmmss", Locale.US).format(new Date()) + ".wav";
        final File f = new File(dir(), name);
        if (recFromInput()) { recordInput(t, secs, f); return; }
        if (!Native.tapSave(f.getAbsolutePath(), secs)) { toast("couldn't write " + f); return; }
        loadFile(t, f.getAbsolutePath(), String.format(Locale.US, "tap %.1f s", secs));
    }

    /** the last secs of cassetter's own input (what the rack routes in): freeze the module's history, read it
     *  out in chunks, write a WAV, let the history run again, load the WAV onto the tape */
    void recordInput(final int t, final float secs, final File f) {
        final String label = inputSources().length() > 0 ? inputSources() : "input";
        new Thread(new Runnable() { public void run() {
            boolean ok = false;
            String err = "";
            Native.cmd(M, C_REC_FREEZE, secs);
            try {
                long t0 = SystemClock.uptimeMillis();
                float[] stt = new float[110];
                while (SystemClock.uptimeMillis() - t0 < 1000) {
                    Native.getState(M, stt);
                    if (stt[101] > 0.5f) break;
                    Thread.sleep(10);
                }
                Native.getState(M, stt);
                int frames = Math.round(stt[103]);
                if (stt[101] < 0.5f || frames < 64) throw new Exception("nothing recorded yet");
                java.io.RandomAccessFile out = new java.io.RandomAccessFile(f, "rw");
                out.setLength(0);
                writeWavHeader(out, 0);
                float[] chunk = new float[8192 * 2];
                byte[] bytes = new byte[8192 * 4];
                int total = 0;
                float peak = 0;
                for (int c = 0; ; c++) {
                    int n = Native.readArray(M, 1000 + c, chunk) / 2;
                    if (n <= 0) break;
                    for (int i = 0; i < n * 2; i++) {
                        float v = Math.max(-1f, Math.min(1f, chunk[i]));
                        peak = Math.max(peak, Math.abs(v));
                        int q = Math.round(v * 32767f);
                        bytes[2 * i] = (byte) q;
                        bytes[2 * i + 1] = (byte) (q >> 8);
                    }
                    out.write(bytes, 0, n * 4);
                    total += n;
                }
                writeWavHeader(out, total);
                out.close();
                ok = total > 0;
                if (peak < 1e-4f) err = "(silent: is anything playing into cassetter?)";
            } catch (Exception e) {
                err = String.valueOf(e.getMessage());
            } finally {
                Native.cmd(M, 12 /* C_REC_RESUME */);
            }
            final boolean fok = ok;
            final String ferr = err;
            runOnUiThread(new Runnable() { public void run() {
                if (!fok) { toast("couldn't record: " + ferr); return; }
                if (ferr.length() > 0) toast(ferr);
                loadFile(t, f.getAbsolutePath(), String.format(Locale.US, "%s %.1f s", label, secs));
            } });
        } }, "cassetter-rec").start();
    }

    static void writeWavHeader(java.io.RandomAccessFile f, int frames) throws java.io.IOException {
        int data = frames * 4;
        java.nio.ByteBuffer b = java.nio.ByteBuffer.allocate(44).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        b.put("RIFF".getBytes("US-ASCII")).putInt(36 + data).put("WAVE".getBytes("US-ASCII"));
        b.put("fmt ".getBytes("US-ASCII")).putInt(16).putShort((short) 1).putShort((short) 2).putInt(44100).putInt(44100 * 4).putShort((short) 4).putShort((short) 16);
        b.put("data".getBytes("US-ASCII")).putInt(data);
        f.seek(0);
        f.write(b.array());
        f.seek(f.length() < 44 ? 44 : f.length());
    }

    void loadFile(final int t, final String path, final String name) {
        Player.decodeToSample(path, name, M, t, new Player.Done() { public void done(final boolean ok, final String msg) {
            runOnUiThread(new Runnable() { public void run() {
                if (ok) { paths[t] = path; names[t] = name; select(t); save(new File(dir(), "state.json")); }
                else toast("couldn't load: " + msg);
            } });
        } });
    }

    void clearTape(int t) {
        Native.cmd(M, C_CLEAR, t);
        paths[t] = null;
        names[t] = null;
    }

    /** factory styles: knob recipes (step per knob id, 0-z) applied to one tape, its sound stays */
    static final String[] STYLE_NAMES = { "as recorded", "tape loop", "pitched grains", "slow smear", "bitcrush stutter",
            "reverse wash", "tape echo", "octave up shimmer", "low thud", "wobbly lfo" };
    static final int[][][] STYLES = {
        {},
        { { 2, 35 }, { 3, 11 }, { 5, 6 } },
        { { 2, 3 }, { 5, 3 }, { 4, 25 }, { 16, 10 } },
        { { 2, 20 }, { 3, 2 }, { 15, 28 }, { 16, 20 }, { 12, 22 } },
        { { 8, 9 }, { 2, 1 }, { 5, 1 }, { 3, 20 } },
        { { 2, 24 }, { 3, 6 }, { 15, 16 }, { 16, 26 } },
        { { 9, 12 }, { 10, 22 }, { 18, 1 }, { 17, 0 } },
        { { 4, 27 }, { 2, 6 }, { 15, 10 }, { 16, 18 } },
        { { 4, 9 }, { 12, 6 }, { 13, 10 } },
        { { 3, 11 } },
    };

    void styleMenu(final int t) {
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("style for tape " + hex(t)).setItems(STYLE_NAMES, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) {
                Native.cmd(M, C_RESETKNOBS, t);
                for (int[] kv : STYLES[w]) Native.event(M, Native.EV_CMD, C_STEP, 0, 0, t, kv[0], kv[1], 0);
                if (w == 9) { // wobbly: an lfo on detune and grain size
                    Native.event(M, Native.EV_CMD, C_LFO, 0, 0, t, 4, 0, 2);
                    Native.event(M, Native.EV_CMD, C_LFO, 0, 0, t, 4, 1, 12);
                    Native.event(M, Native.EV_CMD, C_LFO, 0, 0, t, 4, 2, 6);
                    Native.event(M, Native.EV_CMD, C_LFO, 0, 0, t, 2, 0, 0);
                    Native.event(M, Native.EV_CMD, C_LFO, 0, 0, t, 2, 1, 8);
                    Native.event(M, Native.EV_CMD, C_LFO, 0, 0, t, 2, 2, 10);
                }
                if (w == 1 || w == 5) Native.event(M, Native.EV_CMD, C_MODE, 0, 0, t, w == 1 ? 1 : 3, 0, 0);
                toast("tape " + hex(t) + ": " + STYLE_NAMES[w]);
            }
        }).show();
    }

    /** a gentle random nudge of the selected tape's sound knobs (fun: tap it a few times) */
    void shake(int t) {
        int[] ks = { 2, 3, 4, 5, 15, 9, 10, 14 };
        java.util.Random r = new java.util.Random();
        for (int k : ks) {
            int s = Math.round(step(t, k)) + r.nextInt(9) - 4;
            Native.event(M, Native.EV_CMD, C_STEP, 0, 0, t, k, Math.max(0, Math.min(35, s)), 0);
        }
    }

    JSONObject toJson() throws Exception {
        Native.readArray(M, 1, table);
        JSONObject o = new JSONObject();
        JSONArray ts = new JSONArray();
        for (int t = 0; t < TAPES; t++) {
            JSONObject j = new JSONObject();
            j.put("path", paths[t] == null ? "" : paths[t]);
            j.put("name", names[t] == null ? "" : names[t]);
            j.put("mode", mode(t));
            JSONArray s = new JSONArray(), l = new JSONArray();
            for (int k = 1; k < SLOTS; k++) {
                s.put(Math.round(step(t, k)));
                l.put(lfo(t, k, 0)); l.put(lfo(t, k, 1)); l.put(lfo(t, k, 2));
            }
            j.put("steps", s);
            j.put("lfo", l);
            ts.put(j);
        }
        o.put("tapes", ts);
        o.put("volume", (double) P("volume").get());
        o.put("rvbdecay", (double) P("rvbdecay").get());
        return o;
    }

    void save(File f) {
        try {
            FileOutputStream out = new FileOutputStream(f);
            out.write(toJson().toString(1).getBytes("UTF-8"));
            out.close();
        } catch (Exception ignored) {}
    }

    void restore(File f, boolean onlyIfEmpty) {
        try {
            if (!f.exists()) return;
            if (onlyIfEmpty) { for (int t = 0; t < TAPES; t++) if (st[32 + t] > 0.5f) return; }
            JSONObject o = new JSONObject(Presets.read(new FileInputStream(f)));
            JSONArray ts = o.getJSONArray("tapes");
            for (int t = 0; t < Math.min(TAPES, ts.length()); t++) {
                JSONObject j = ts.getJSONObject(t);
                JSONArray s = j.getJSONArray("steps"), l = j.getJSONArray("lfo");
                for (int k = 1; k < SLOTS && k - 1 < s.length(); k++) {
                    Native.event(M, Native.EV_CMD, C_STEP, 0, 0, t, k, s.getInt(k - 1), 0);
                    for (int q = 0; q < 3; q++) Native.event(M, Native.EV_CMD, C_LFO, 0, 0, t, k, q, l.getInt((k - 1) * 3 + q));
                }
                Native.event(M, Native.EV_CMD, C_MODE, 0, 0, t, j.optInt("mode", 0), 0, 0);
                String path = j.optString("path", "");
                Native.cmd(M, C_CLEAR, t);
                paths[t] = null; names[t] = null;
                if (path.length() > 0 && new File(path).exists()) {
                    final int tt = t;
                    final String p = path, n = j.optString("name", new File(path).getName());
                    Player.decodeToSample(p, n, M, tt, new Player.Done() { public void done(boolean ok, String msg) { if (ok) { paths[tt] = p; names[tt] = n; } } });
                }
            }
            P("volume").set((float) o.optDouble("volume", 0));
            P("rvbdecay").set((float) o.optDouble("rvbdecay", 17));
        } catch (Exception e) { toast("couldn't read " + f.getName()); }
    }

    File setsDir() { File d = new File(dir(), "sets"); d.mkdirs(); return d; }

    void saveSetDialog() {
        final EditText e = new EditText(this);
        e.setSingleLine();
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("set name").setView(e)
            .setPositiveButton("save", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                String n = e.getText().toString().trim().replaceAll("[^A-Za-z0-9 _\\-]", "_");
                if (n.length() == 0) return;
                save(new File(setsDir(), n + ".json"));
                toast("saved set " + n);
            } }).setNegativeButton("cancel", null).show();
    }

    void loadSetDialog() {
        final String[] l = setsDir().list();
        if (l == null || l.length == 0) { toast("no sets saved yet"); return; }
        Arrays.sort(l);
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("load a set").setItems(l, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) { restore(new File(setsDir(), l[w]), false); toast("loaded " + l[w]); }
        }).show();
    }

    @Override public String[] help() {
        return new String[] {
            "pads — tap a tape to play it in its mode; o once · l loops while you hold · r reverse · q reverse loop",
            "several fingers — several tapes at once · an empty pad asks what to put on it",
            "hold: rec — records the tap onto the selected tape for as long as you hold",
            "the reel — drag along it to scrub the tape like a cassette under your finger",
            "knobs — every knob is 36 steps, 0 to z, like the app; tap a knob to edit its lfo below",
            "lfo — wave, rate and depth (+ sweeps up from the knob, - down)",
            "mixer — drag across a row to set that knob for all 16 tapes in one sweep",
            "shake — nudges the selected tape's sound knobs at random",
            "seaflake grid — notes c1..d#2 (36..51) play tapes 0..f; other notes wrap round",
            "sets — save all 16 tapes (sounds + knobs) and load them back",
        };
    }
}
