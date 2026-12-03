package com.femi.tafel.apps;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Keys;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;

/**
 * on4 oneirophone — two sine tones play in the room, the ear makes the rest (difference tones, after
 * Chechile). Play the primaries with your fingers, or ask the keys for the EAR tone and let the solver find
 * the primaries. The right panel shows what the ear should hear, against the detection threshold.
 * Listen page: route audio in and its pitch asks for the ear tone instead of the keys.
 */
public class OneiroActivity extends BaseActivity {
    static final int M = Native.ONEIRO;
    static final String[] MODES = { "difftone", "f1 · ratio", "f1 · half", "f2 · half", "three-tone", "dp spectrum", "scale vii" };
    static final String[] TARGETS = { "fixed", "qdt f2-f1", "cdt 2f1-f2", "c3 f1+f2-f3", "primary f1" };
    static final String[] DPNAME = { "f2-f1", "2f1-f2", "2f1-f2", "2f1-f3", "2f2-f3", "f1+f2-f3", "f2-f1", "f3-f1", "f3-f2", "" };
    static final String[] STAGES = { "wake", "rem", "n1", "n2", "n3" };
    // the user's hypnogram (Model.h): phase, stage
    static final float[] HT = { 0.00f, 0.03f, 0.06f, 0.10f, 0.17f, 0.20f, 0.24f, 0.27f, 0.30f, 0.34f, 0.39f, 0.44f, 0.48f, 0.49f, 0.52f, 0.58f, 0.61f, 0.65f, 0.72f, 0.75f, 0.81f, 0.90f, 0.93f, 0.985f, 1.0f };
    static final int[] HS = { 0, 2, 3, 4, 3, 4, 3, 1, 3, 4, 3, 1, 0, 2, 3, 4, 3, 1, 2, 3, 1, 3, 1, 0, 0 };

    @Override public int mod() { return M; }
    @Override public String title() { return "oneirophone"; }
    @Override public String[] pages() { return new String[] { "play", "listen", "ear tones", "dream", "tone · fx" }; }

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 14, 1);
        g.add(Btn.toggle(this, P("hold"), "hold drone"), 15, 0, 5, 1);
        g.add(Btn.action(this, "silence", new Runnable() { public void run() { Native.cmd(M, 2); } }), 20, 0, 4, 1);
        switch (page) {
            case 0: buildPlay(g); break;
            case 1: buildListen(g); break;
            case 2: buildEar(g); break;
            case 3: buildDream(g); break;
            default: buildFx(g); break;
        }
    }

    // ---------------------------------------------------------------- listen (the input plays the ear tone)
    static final String[] LSTATE = { "no pitch yet", "following", "holding", "fading" };

    void buildListen(Grid g) {
        Seg ls = new Seg(this, P("listen"), "off", "follow", "+ harmonies");
        ls.title = "listen to the input";
        g.add(ls, 0, 1, 9, 2);
        Seg iv = new Seg(this, P("interval"), "1:1", "8vb", "8va", "5th", "4th", "3rd", "m3", "15mb");
        iv.title = "the ear tone sits at";
        g.add(iv, 9, 1, 15, 2);
        g.add(new Fader(this, P("listenglide")), 0, 3, 8, 1);
        g.add(new Fader(this, P("listenconf")), 8, 3, 8, 1);
        g.add(new Fader(this, P("through")), 16, 3, 8, 1);
        Seg kt = new Seg(this, P("keytarget"), "(qdt)", "qdt", "cdt", "c3", "f1");
        kt.title = "the input asks for (as the keys)";
        g.add(kt, 0, 4, 8, 2);
        Seg md = new Seg(this, P("mode"), "diff", "f1·r", "f1·½", "f2·½", "3t", "dp", "vii");
        md.title = "mode";
        g.add(md, 8, 4, 10, 2);
        g.add(Btn.toggle(this, P("listenhold"), "hold pitch"), 18, 4, 3, 2);
        // the Tap into oneirophone, one tap (the same route as → fx · oneirophone hears · the tap)
        Btn tap = new Btn(this, "hear the tap") {
            @Override public boolean tick() {
                boolean r = Native.getRoute(Native.TAP, M) > 0.001f;
                if (r != toggled) { toggled = r; return true; }
                return false;
            }
        };
        tap.check = true;
        tap.toggled = Native.getRoute(Native.TAP, M) > 0.001f;
        tap.onTap = new Runnable() { public void run() {
            boolean r = Native.getRoute(Native.TAP, M) > 0.001f;
            Native.route(Native.TAP, M, r ? 0f : 1f);
        } };
        g.add(tap, 21, 4, 3, 2);
        g.add(new ListenPanel(this), 0, 6, 15, 10);
        g.add(new EarPanel(this), 15, 6, 9, 10);
    }

    /** what the input sings, how sure the tracker is, the ear tone it asks for, the primaries, and 6 s of history */
    class ListenPanel extends TView {
        static final int H = 180; // ticks (~30/s)
        final float[] hIn = new float[H], hEar = new float[H];
        final byte[] hSt = new byte[H];
        int hw;
        final Paint big = Theme.text(f.ink, 30, true), mid = Theme.mono(f.ink, 14, true), t = Theme.mono(f.ink, 12, true), d = Theme.mono(f.dim, 11, false);
        ListenPanel(Context c) { super(c); }

        @Override public boolean tick() {
            int s = (int) st[123];
            hIn[hw] = st[120] > 0 && s > 0 ? st[121] : 0;
            hEar[hw] = st[120] > 0 && s > 0 && st[127] > 0.002f ? st[124] : 0;
            hSt[hw] = (byte) s;
            hw = (hw + 1) % H;
            return true;
        }

        boolean routed() {
            for (int s = 0; s < 15; s++) if (s != M && Native.getRoute(s, M) > 0.001f) return true;
            return false;
        }

        void bar(Canvas c, float x, float y, float w, float h, float v, int color) {
            pFill.setColor(f.rule15);
            c.drawRect(x, y, x + w, y + h, pFill);
            pFill.setColor(color);
            c.drawRect(x, y, x + w * Math.max(0f, Math.min(1f, v)), y + h, pFill);
        }

        float yOf(float hz, float top, float bot) {
            double lo = Math.log(55), hi = Math.log(2200);
            float u = (float) ((Math.log(Math.max(55f, Math.min(2200f, hz))) - lo) / (hi - lo));
            return bot - u * (bot - top);
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            float pad = Theme.px(8), colW = (w - 3 * pad) / 2;
            boolean on = st[120] > 0;
            int state = (int) st[123];
            float in = st[121], conf = st[122], ear = st[124], thr = Param.of(M, "listenconf").get();
            // --- the input
            float x = pad, y = pad + Theme.px(12);
            c.drawText("the input", x, y, d);
            String nn = on && in > 0 ? noteName(in) : "-";
            c.drawText(nn, x, y + Theme.px(34), big);
            c.drawText(on && in > 0 ? String.format(java.util.Locale.US, "%.1f hz", in) : (on ? "listening" : "listen is off"), x, y + Theme.px(54), mid);
            c.drawText(on ? LSTATE[Math.max(0, Math.min(3, state))] : "pick follow above", x, y + Theme.px(72), t);
            float by = y + Theme.px(86), bh = Theme.px(12);
            c.drawText(String.format(java.util.Locale.US, "confidence %.2f", conf), x, by, d);
            bar(c, x, by + Theme.px(4), colW, bh, conf, conf >= thr ? accent : f.rule35);
            pFill.setColor(Theme.WARN);
            float tx = x + colW * Math.max(0f, Math.min(1f, thr));
            c.drawRect(tx - 1, by + Theme.px(1), tx + 1, by + bh + Theme.px(7), pFill);
            c.drawText("level", x, by + Theme.px(32), d);
            bar(c, x, by + Theme.px(36), colW, bh, st[125], Theme.alpha(f.ink, 0.6f));
            // --- the ear tone it asks for, and the primaries the solver found
            x = 2 * pad + colW;
            c.drawText("the ear is asked for", x, y, d);
            boolean earOn = on && ear > 0 && state > 0;
            c.drawText(earOn ? noteName(ear) : "-", x, y + Theme.px(34), big);
            int kt = (int) Param.of(M, "keytarget").get();
            String tn = TARGETS[kt <= 0 ? 1 : Math.min(4, kt)];
            c.drawText(earOn ? String.format(java.util.Locale.US, "%.1f hz · %s", ear, tn) : tn, x, y + Theme.px(54), mid);
            int np = (int) st[130];
            float py = y + Theme.px(72);
            if (earOn && np > 0) {
                StringBuilder sb = new StringBuilder();
                for (int i = 0; i < np && i < 4; i++) sb.append(i > 0 ? "  " : "").append("f").append(i + 1).append(" ").append(Math.round(st[131 + i]));
                if (np > 4) sb.append("  +").append(np - 4);
                c.drawText(fit(sb.toString(), t, colW), x, py, t);
                if (st[143] < 0.5f) c.drawText(fit("those primaries can't be made (out of order)", d, colW), x, py + Theme.px(16), d);
            }
            if (!on) c.drawText(fit("the input's pitch becomes the ear tone", d, colW), x, py + Theme.px(16), d);
            else if (!routed()) c.drawText(fit("nothing routed in: hear the tap, or → fx", d, colW), x, py + Theme.px(16), d);
            else if (st[125] < 0.01f) c.drawText(fit("routed in, but silent", d, colW), x, py + Theme.px(16), d);
            // --- history: input pitch (ink) and the ear tone (accent), log hz, 6 s
            float top = by + Theme.px(60), bot = h - pad, L = pad + Theme.px(34), R = w - pad;
            if (bot - top < Theme.px(30)) return;
            pFill.setColor(f.rule15);
            for (float hz = 110; hz <= 1760; hz *= 2) {
                float ly = yOf(hz, top, bot);
                c.drawRect(L, ly, R, ly + 1, pFill);
                c.drawText(Math.round(hz) + "", pad, ly + Theme.px(4), d);
            }
            float cw = (R - L) / H, sz = Math.max(Theme.px(2), cw);
            for (int k = 0; k < H; k++) {
                int i = (hw + k) % H;
                float cx = L + k * cw;
                if (hEar[i] > 0) {
                    pFill.setColor(accent);
                    float ey = yOf(hEar[i], top, bot);
                    c.drawRect(cx, ey - sz * 0.5f, cx + sz, ey + sz * 0.5f, pFill);
                }
                if (hIn[i] > 0) {
                    pFill.setColor(hSt[i] == 1 ? f.ink : Theme.alpha(f.ink, 0.35f));
                    float iy = yOf(hIn[i], top, bot);
                    c.drawRect(cx, iy - sz * 0.5f, cx + sz, iy + sz * 0.5f, pFill);
                }
            }
        }
    }

    // ---------------------------------------------------------------- play
    void buildPlay(Grid g) {
        Surface pad = new Surface(this, M, 0);
        pad.painter = new Surface.Painter() { public void paint(Surface v, Canvas c, float w, float h) { paintPad(v, c, w, h); } };
        g.add(pad, 0, 1, 15, 9);
        g.add(new EarPanel(this), 15, 1, 9, 9);
        Seg kt = new Seg(this, P("keytarget"), "fixed", "qdt", "cdt", "c3", "f1");
        kt.title = "the keys ask for";
        g.add(kt, 0, 10, 9, 2);
        Seg md = new Seg(this, P("mode"), "diff", "f1·r", "f1·½", "f2·½", "3t", "dp", "vii");
        md.title = "mode";
        g.add(md, 9, 10, 11, 2);
        g.add(new Fader(this, P("keyoct"), true), 20, 10, 4, 2);
        Keys k = new Keys(this, M);
        k.base = 48;
        k.octaves = 2;
        k.glide = true;
        g.add(k, 0, 12, 24, 4);
    }

    float padLo() { return Param.of(M, "padlo").get(); }
    float padHi() { return Param.of(M, "padhi").get(); }
    float xOf(float hz, float w) { return (float) (Math.log(hz / padLo()) / Math.log(padHi() / padLo())) * w; }

    final Paint pT = Theme.mono(0xFF000000, 11, false), pB = Theme.mono(0xFF000000, 13, true);

    void paintPad(Surface v, Canvas c, float w, float h) {
        pT.setColor(v.f.dim);
        pB.setColor(v.f.ink);
        Paint fl = new Paint();
        // octave lines (a, in hz)
        fl.setColor(v.f.rule15);
        for (float hz = 110; hz < padHi() * 1.01f; hz *= 2) {
            if (hz < padLo()) continue;
            float x = xOf(hz, w);
            c.drawRect(x, 0, x + 1, h, fl);
            c.drawText(Math.round(hz) + "", x + 3, h - Theme.px(6), pT);
        }
        // primaries as tall rectangles, height = level
        int n = (int) st[0];
        boolean touch = st[112] > 0;
        for (int i = 0; i < n && i < 12; i++) {
            float hz = st[1 + i], a = Math.min(1f, st[13 + i]);
            if (hz < padLo() * 0.98f || hz > padHi() * 1.02f) continue;
            float x = xOf(hz, w);
            fl.setColor(Theme.alpha(v.f.ink, 0.25f + 0.6f * a));
            float top = h - h * (0.2f + 0.75f * a);
            c.drawRect(x - Theme.px(3), top, x + Theme.px(3), h, fl);
            c.drawText("f" + (i + 1) + " " + Math.round(hz), x + Theme.px(6), Theme.px(44) + i * Theme.px(18), pB);
        }
        if (!touch && n == 0) {
            String s = "one finger: f1 and a ratio (higher = wider) · two fingers: f1 and f2 · three: a three-tone chord";
            c.drawText(s, Theme.px(8), Theme.px(20), pT);
        }
        // validity / ratio readout
        if (n >= 2) {
            float lo = Math.min(st[1], st[2]), hi = Math.max(st[1], st[2]);
            String r = String.format(java.util.Locale.US, "f2/f1 %.3f%s", hi / lo, hi / lo > 1.5f ? "  · wide: cubic tones fade" : "");
            c.drawText(r, Theme.px(8), Theme.px(20), pB);
        }
        if (st[107] < 0.5f) c.drawText("those ear tones can't be made (primaries out of order)", Theme.px(8), Theme.px(40), pB);
    }

    /** the predicted ear tones: rectangles for salience, the 0.229 threshold as a rule */
    class EarPanel extends TView {
        final Paint t = Theme.mono(f.ink, 12, true), d = Theme.mono(f.dim, 11, false), big = Theme.text(f.ink, 22, true);
        EarPanel(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            c.drawText("what the ear makes", 0, Theme.px(14), d);
            float top = Theme.px(30), bot = h - Theme.px(4);
            int fitRows = Math.max(1, (int) ((bot - top) / Theme.px(36)));
            int rowsN = Math.min(8, fitRows);
            int n = Math.min(rowsN, (int) st[30]);
            float rowH = (bot - top) / rowsN;
            float maxS = 0.6f, thr = st[113] > 0 ? st[113] : 0.2294f;
            float barL = w * 0.42f, barR = w - Theme.px(4);
            // threshold rule
            float tx = barL + (barR - barL) * thr / maxS;
            pFill.setColor(Theme.WARN);
            c.drawRect(tx - 1, top - Theme.px(6), tx + 1, bot, pFill);
            c.drawText("heard ›", tx + Theme.px(3), Theme.px(14), d);
            for (int i = 0; i < n; i++) {
                float hz = st[31 + i], sal = st[47 + i];
                int cls = (int) st[63 + i], kind = (int) st[79 + i];
                float y = top + i * rowH;
                String nm = cls >= 0 && cls < 9 ? DPNAME[cls] : (kind == 0 ? "quad" : "cubic");
                c.drawText(Math.round(hz) + " hz", 0, y + rowH * 0.45f, t);
                c.drawText(nm + " · " + noteName(hz), 0, y + rowH * 0.85f, d);
                float bw = (barR - barL) * Math.min(1f, sal / maxS);
                pFill.setColor(sal >= thr ? accent : f.rule35);
                c.drawRect(barL, y + rowH * 0.2f, barL + bw, y + rowH * 0.8f, pFill);
            }
            if (n == 0) c.drawText("play something", 0, top + Theme.px(20), t);
        }
    }

    static String noteName(float hz) {
        if (hz <= 0) return "-";
        String[] nn = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
        double m = 69 + 12 * Math.log(hz / 440.0) / Math.log(2);
        int r = (int) Math.round(m);
        int cents = (int) Math.round((m - r) * 100);
        return nn[((r % 12) + 12) % 12] + (r / 12 - 1) + (cents >= 0 ? "+" : "") + cents;
    }

    // ---------------------------------------------------------------- ear tones (the solver's settings)
    void buildEar(Grid g) {
        Seg md = new Seg(this, P("mode"), "diff", "f1·ratio", "f1·half", "f2·half", "3-tone", "dp spectrum", "scale vii");
        g.add(md, 0, 1, 16, 2);
        Seg kt = new Seg(this, P("keytarget"), "fixed", "qdt", "cdt", "c3", "f1");
        g.add(kt, 16, 1, 8, 2);
        g.add(new Fader(this, P("qdt")), 0, 3, 12, 1);
        g.add(new Fader(this, P("cdt")), 12, 3, 12, 1);
        g.add(new Fader(this, P("c3")), 0, 4, 12, 1);
        g.add(new Fader(this, P("ratio")), 12, 4, 12, 1);
        g.add(new Fader(this, P("f1")), 0, 5, 12, 1);
        g.add(new Fader(this, P("f2")), 12, 5, 12, 1);
        Seg hb = new Seg(this, P("halfby"), "by qdt", "by cdt");
        hb.title = "half by";
        g.add(hb, 0, 6, 6, 2);
        g.add(new Fader(this, P("partials")), 6, 6, 9, 1);
        g.add(new Fader(this, P("scalenote")), 15, 6, 9, 1);
        g.add(new Fader(this, P("lvl1")), 6, 7, 6, 1);
        g.add(new Fader(this, P("lvl2")), 12, 7, 6, 1);
        g.add(new Fader(this, P("lvl3")), 18, 7, 6, 1);
        g.add(new Fader(this, P("phase2")), 0, 8, 8, 1);
        g.add(new Fader(this, P("spread")), 8, 8, 8, 1);
        g.add(new Fader(this, P("clusterhz")), 16, 8, 8, 1);
        Seg cl = new Seg(this, P("cluster"), "1", "2", "3", "4");
        cl.title = "beating cluster (oscillators per primary)";
        g.add(cl, 0, 9, 12, 2);
        g.add(Btn.toggle(this, P("mono"), "mono"), 12, 9, 4, 2);
        g.add(new Fader(this, P("padlo")), 16, 9, 8, 1);
        g.add(new Fader(this, P("padhi")), 16, 10, 8, 1);
        g.add(new EarPanel(this), 0, 11, 12, 5);
        g.add(new Fader(this, P("padratio")), 12, 11, 12, 1);
        TView note = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                Paint t = Theme.text(f.ink, 12, false);
                String[] l = {
                    "difftone: f1 = qdt + cdt, f2 = 2·qdt + cdt",
                    "f1·ratio: the primaries keep their ratio (1.22 = strongest cubic)",
                    "three-tone: a third primary adds f1+f2-f3",
                    "dp spectrum: a comb of ear tones",
                    "scale vii: 33 notes, cdt held at 1200 hz",
                    "best on headphones or loud speakers",
                };
                float y = Theme.px(14);
                for (String s : l) { c.drawText(fit(s, t, getWidth()), 0, y, t); y += Theme.px(16); }
            }
        };
        g.add(note, 12, 12, 12, 4);
    }

    // ---------------------------------------------------------------- dream
    void buildDream(Grid g) {
        g.add(new Night(this), 0, 1, 24, 6);
        g.add(new Fader(this, P("dreamdepth")), 0, 7, 12, 1);
        g.add(new Fader(this, P("dreamcycle")), 12, 7, 12, 1);
        g.add(new Fader(this, P("drift")), 0, 8, 8, 1);
        g.add(new Fader(this, P("tremdepth")), 8, 8, 8, 1);
        g.add(new Fader(this, P("tremrate")), 16, 8, 8, 1);
        g.add(Btn.toggle(this, P("tremasync"), "tremor per primary"), 0, 9, 8, 1);
        g.add(Btn.toggle(this, P("pulse"), "pulsation threshold"), 8, 9, 8, 1);
        g.add(new Fader(this, P("pulsems")), 16, 9, 8, 1);
        g.add(new Fader(this, P("probe")), 0, 10, 8, 1);
        Seg pt = new Seg(this, P("probetarget"), "qdt", "cdt", "c3", "f3-f2");
        pt.title = "probe in the gaps";
        g.add(pt, 8, 10, 8, 2);
        g.add(new Fader(this, P("guide")), 16, 10, 8, 1);
        Seg gt = new Seg(this, P("guidetarget"), "qdt", "cdt", "c3", "all");
        gt.title = "guide tone (ear training)";
        g.add(gt, 16, 11, 8, 2);
        g.add(new Fader(this, P("phantom")), 0, 12, 8, 1);
        g.add(new Fader(this, P("mask")), 0, 13, 8, 1);
        g.add(new Fader(this, P("masklo")), 8, 13, 8, 1);
        g.add(new Fader(this, P("maskhi")), 16, 13, 8, 1);
    }

    /** the night: hypnogram as steps (wake top .. n3 bottom), rem filled, drag to move through it */
    class Night extends TView {
        final Paint t = Theme.mono(f.ink, 12, true), d = Theme.mono(f.dim, 11, false);
        Night(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float yOf(int s, float top, float bh) { return top + bh * s; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            float top = Theme.px(28), bh = (h - top - Theme.px(18)) / 5f;
            // stage rows: wake, rem, n1, n2, n3
            for (int s = 0; s < 5; s++) {
                pFill.setColor(f.rule15);
                c.drawRect(0, yOf(s, top, bh), w, yOf(s, top, bh) + 1, pFill);
                c.drawText(STAGES[s], Theme.px(4), yOf(s, top, bh) + bh * 0.7f, d);
            }
            float L = Theme.px(44), tw = w - L;
            for (int i = 0; i < HT.length - 1; i++) {
                float x0 = L + HT[i] * tw, x1 = L + HT[i + 1] * tw;
                int s = HS[i];
                pFill.setColor(s == 1 ? accent : Theme.alpha(f.ink, 0.75f));
                c.drawRect(x0, yOf(s, top, bh) + bh * 0.25f, x1, yOf(s, top, bh) + bh * 0.75f, pFill);
            }
            float ph = st[101];
            pFill.setColor(f.edge);
            c.drawRect(L + ph * tw - Theme.px(1), top - Theme.px(6), L + ph * tw + Theme.px(1), h - Theme.px(10), pFill);
            int stg = (int) st[100];
            String bands = String.format(java.util.Locale.US, "δ %.2f  θ %.2f  α %.2f  β %.2f", st[102], st[103], st[104], st[105]);
            c.drawText("now: " + STAGES[Math.max(0, Math.min(4, stg))] + "   " + bands + "   (dream moves the sound only when dream > 0)", Theme.px(4), Theme.px(18), t);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            float L = Theme.px(44);
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) Native.cmd(M, 1, Math.max(0, Math.min(0.999f, (e.getX() - L) / (getWidth() - L))));
            return true;
        }
    }

    // ---------------------------------------------------------------- tone + fx
    void buildFx(Grid g) {
        g.add(new Fader(this, P("attack"), true), 0, 1, 3, 7);
        g.add(new Fader(this, P("decay"), true), 3, 1, 3, 7);
        g.add(new Fader(this, P("sustain"), true), 6, 1, 3, 7);
        g.add(new Fader(this, P("release"), true), 9, 1, 3, 7);
        g.add(new Fader(this, P("glide"), true), 12, 1, 3, 7);
        g.add(new Fader(this, P("velsens"), true), 15, 1, 3, 7);
        g.add(new Fader(this, P("level"), true), 21, 1, 3, 7);
        g.add(new Fader(this, P("cavern")), 0, 9, 12, 1);
        g.add(new Fader(this, P("cavernsize")), 12, 9, 12, 1);
        g.add(new Fader(this, P("blurmix")), 0, 11, 8, 1);
        g.add(new Fader(this, P("blurms")), 8, 11, 8, 1);
        g.add(new Fader(this, P("blurfb")), 16, 11, 8, 1);
        TView note = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                Paint t = Theme.mono(f.dim, 12, false);
                c.drawText("cavern: a long cave reverb (longyou caves) · blur: a ping-pong delay that smears primary pairs", 0, Theme.px(16), t);
                c.drawText("no distortion anywhere: any would add its own combination tones", 0, Theme.px(34), t);
            }
        };
        g.add(note, 0, 13, 24, 2);
    }

    @Override public String[] help() {
        if (page == 1) return new String[] {
            "listen — follow: the input's pitch becomes the ear tone (the solver picks the primaries, as for a key)",
            "  + harmonies: two more ear tones, a fifth and an octave above",
            "hear the tap — routes the tap in (any app can be routed in: → fx, oneirophone hears)",
            "the ear tone sits at — unison, octaves, fifth, fourth, thirds against the input's pitch",
            "listen glide — how fast the ear tone follows · confidence — below it the pitch isn't trusted",
            "hold pitch — when the input stops (or turns to noise) keep sounding the last pitch; off: fade",
            "input through — how much of the input you also hear (0 = only the ear tones it plays)",
            "it breathes with the input's loudness · the keys and the pad still play on top",
        };
        if (page == 3) return new String[] {
            "the night — a compressed night of sleep (hypnogram); drag to jump to a stage",
            "dream — how much the night moves the sound: theta wanders the ear tone, alpha trembles,",
            "  beta drifts, delta ebbs the upper primaries",
            "pulsation threshold — primaries on/off; the probe tone fills the gaps to match the ear tone",
            "phantom tones — sound the predicted ear tones for real (to compare)",
            "masking noise — band noise that follows your playing (etude 6)",
        };
        return new String[] {
            "pad, one finger — x = f1 (low left, high right) · height = how wide f2 sits above it",
            "pad, two fingers — f1 and f2 exactly · the 2nd finger's height = its level",
            "pad, three fingers — a three-tone chord: more ear tones, f1+f2-f3 among them",
            "keys — play the EAR tone you want (keys ask for: qdt / cdt / c3) and the primaries follow",
            "keys glide — slide along the keys and the ear tone glides",
            "right panel — the tones your ear should make; filled bars are above the detection threshold",
            "hold drone — keeps one voice sounding with the settings of the ear tones page",
            "listen page — let a voice, the tap or another app play the ear tone",
            "best on headphones or loud speakers",
        };
    }
}
