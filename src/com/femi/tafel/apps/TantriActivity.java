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
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.SendTo;
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;

/**
 * tn3 tantri — sitar, tabla and tanpura physical models (the user's Tantri) for the fingers.
 * Pages: sitar (three strings = three octaves, frets = the raga's notes), tabla (two drums + theka player),
 * tanpura (four strings, auto cycle or drone), raga (scale + sa), mix · send (levels, low power, send to
 * another app: neurosonde, grainfield ...).
 */
public class TantriActivity extends BaseActivity {
    static final int M = Native.TANTRI;
    static final int C_BOL = 1, C_PRESS = 2, C_TANPURA = 3, C_CHIKARI = 4, C_THEKA_RESET = 5, C_PREVIEW = 7;
    // tantri::Bol
    static final int GE = 0, KE = 1, GHE = 2, NA = 3, TIN = 4, TUN = 5, TE = 6, RE = 7, DHA = 8, DHIN = 9, TIT = 10, KAT = 11;
    static final String[] BOLS = { "ge", "ke", "ghe", "na", "tin", "tun", "te", "re", "dha", "dhin", "tit", "kat" };
    static final String[] SWARA = { "sa", "re", "re", "ga", "ga", "ma", "ma'", "pa", "dha", "dha", "ni", "ni" };

    @Override public int mod() { return M; }
    @Override public String title() { return "tantri"; }
    @Override public String[] pages() { return new String[] { "sitar", "tabla", "tanpura", "raga", "mix · send" }; }

    // ---------------------------------------------------------------- scale info from the engine
    String[] labels = new String[0];
    int labelsFor = -1;
    final float[] tmp = new float[64];

    String chars(int which) {
        int n = Native.readArray(M, which, tmp);
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < n; i++) b.append((char) (int) tmp[i]);
        return b.toString();
    }

    void refreshLabels() {
        int idx = (int) st[111], n = (int) st[0];
        if (idx == labelsFor && labels.length == n) return;
        labelsFor = idx;
        labels = new String[n];
        for (int d = 0; d < n; d++) labels[d] = lc(chars(2000 + d));
    }

    static String lc(String s) { return s.toLowerCase(java.util.Locale.US); }

    @Override public void onTick() { refreshLabels(); }

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 14, 1);
        Btn theka = Btn.toggle(this, P("k_on"), "theka");
        g.add(theka, 15, 0, 4, 1);
        g.add(Btn.action(this, "silence", new Runnable() { public void run() { Native.cmd(M, 6); Native.event(M, Native.EV_ALL_OFF, 0, 0, 0, 0, 0, 0, 0); } }), 20, 0, 4, 1);
        switch (page) {
            case 0: buildSitar(g); break;
            case 1: buildTabla(g); break;
            case 2: buildTanpura(g); break;
            case 3: buildRaga(g); break;
            default: buildMix(g); break;
        }
    }

    // ---------------------------------------------------------------- sitar
    void buildSitar(Grid g) {
        Surface s = new Surface(this, M, 0);
        s.painter = new Surface.Painter() { public void paint(Surface v, Canvas c, float w, float h) { paintSitar(v, c, w, h); } };
        g.add(s, 0, 1, 21, 12);
        Surface chik = new Surface(this, M, 3);
        chik.hint = "chikari";
        chik.hook = new Surface.TouchHook() { public boolean touch(int action, int pid, float x, float y, float p) {
            if (action == Native.T_DOWN) Native.cmd(M, C_CHIKARI, Math.max(0.3f, p));
            return true;
        } };
        chik.painter = new Surface.Painter() { public void paint(Surface v, Canvas c, float w, float h) {
            Paint ink = Theme.fill(v.f.ink);
            for (int i = 0; i < 2; i++) { float x = w * (0.35f + 0.3f * i); c.drawRect(x - 1, Theme.px(10), x + 1, h - Theme.px(10), ink); }
        } };
        g.add(chik, 21, 1, 3, 12);
        g.add(new Fader(this, P("s_meend")), 0, 13, 6, 1);
        g.add(new Fader(this, P("s_jawari")), 6, 13, 6, 1);
        g.add(new Fader(this, P("s_mizrab")), 12, 13, 6, 1);
        g.add(new Fader(this, P("s_taraf")), 18, 13, 6, 1);
        g.add(new Fader(this, P("s_gamak")), 0, 14, 6, 1);
        g.add(new Fader(this, P("s_decay")), 6, 14, 6, 1);
        g.add(new Fader(this, P("s_release")), 12, 14, 6, 1);
        g.add(new Fader(this, P("s_chikari")), 18, 14, 6, 1);
        g.add(new Fader(this, P("s_gourd")), 0, 15, 6, 1);
        g.add(new Fader(this, P("s_pluck")), 6, 15, 6, 1);
        g.add(new Fader(this, P("s_room")), 12, 15, 6, 1);
        Seg low = new Seg(this, P("s_lowoct"), "low", "mid", "high");
        low.title = null;
        g.add(low, 18, 15, 6, 1);
    }

    final Paint pT = Theme.mono(0xFF000000, 12, false), pL = Theme.mono(0xFF000000, 11, false);

    void paintSitar(Surface v, Canvas c, float w, float h) {
        int n = (int) st[0];
        if (n <= 0) return;
        int cols = n + 1, lanes = 3;
        float cw = w / cols, lh = h / lanes;
        Paint fill = new Paint();
        pT.setColor(v.f.ink);
        pL.setColor(v.f.dim);
        int low = (int) Param.of(M, "s_lowoct").get();
        String[] octName = { "ati-mandra", "mandra", "madhya", "taar", "ati-taar" };
        for (int ln = 0; ln < lanes; ln++) {
            float top = ln * lh;
            int oct = low + (lanes - 1 - ln);
            // activity: the degrees sounding (all octaves light their column)
            for (int col = 0; col < cols; col++) {
                float a = st[1 + (col % n)];
                if (a > 0.02f) {
                    fill.setColor(Theme.alpha(v.accent, Math.min(1f, a) * 0.85f));
                    c.drawRect(col * cw + 1, top + 1, (col + 1) * cw - 1, top + lh - 1, fill);
                }
            }
            // the string itself: thicker for lower octaves
            fill.setColor(v.f.ink);
            float sw = Theme.px(1 + ln * 0.9f); // lower octaves = thicker strings
            float sy = top + lh * 0.62f;
            c.drawRect(0, sy - sw / 2, w, sy + sw / 2, fill);
            // band edge
            fill.setColor(v.f.rule25);
            if (ln > 0) c.drawRect(0, top, w, top + 1, fill);
            c.drawText(oct >= -2 && oct <= 2 ? octName[oct + 2] : "", Theme.px(6), top + Theme.px(16), pL);
        }
        // frets
        fill.setColor(v.f.rule35);
        for (int col = 1; col < cols; col++) c.drawRect(col * cw, 0, col * cw + 1, h, fill);
        for (int col = 0; col < cols; col++) {
            String lab = col < n ? (col < labels.length ? labels[col] : "") : (labels.length > 0 ? labels[0] + "'" : "");
            float tw = pT.measureText(lab);
            for (int ln = 0; ln < lanes; ln++) c.drawText(lab, col * cw + (cw - tw) / 2, ln * lh + lh - Theme.px(8), pT);
        }
        // taraf: 13 thin strips along the top edge, lit by sympathy
        float tw13 = w / 13f;
        for (int i = 0; i < 13; i++) {
            float a = Math.min(1f, st[21 + i]);
            fill.setColor(Theme.alpha(v.f.ink, 0.15f + 0.75f * a));
            c.drawRect(i * tw13 + 2, 0, (i + 1) * tw13 - 2, Theme.px(3) + Theme.px(5) * a, fill);
        }
    }

    // ---------------------------------------------------------------- tabla
    void buildTabla(Grid g) {
        g.add(new Drums(this), 0, 1, 16, 9);
        // bol pads
        Grid.Cell cell;
        for (int i = 0; i < 12; i++) {
            final int b = i;
            Btn bt = Btn.action(this, BOLS[i], new Runnable() { public void run() { Native.cmd(M, C_BOL, b, 0.85f, 0, 0); } });
            g.add(bt, 16 + (i % 4) * 2, 1 + (i / 4) * 2, 2, 2);
        }
        g.add(new Matras(this), 16, 7, 8, 3);
        Seg taal = new Seg(this, P("k_taal"), "teen 16", "jhap 10", "rupak 7", "keherwa 8", "dadra 6");
        g.add(taal, 0, 10, 12, 2);
        Seg div = new Seg(this, P("k_div"), "½ beat", "1 beat", "2 beats");
        g.add(div, 12, 10, 6, 2);
        g.add(Btn.action(this, "from sam", new Runnable() { public void run() { Native.cmd(M, C_THEKA_RESET); Native.clockReset(); } }), 18, 10, 6, 2);
        g.add(new Fader(this, P("k_fill")), 0, 12, 6, 1);
        g.add(new Fader(this, P("k_human")), 6, 12, 6, 1);
        g.add(new Fader(this, P("k_vel")), 12, 12, 6, 1);
        g.add(new Fader(this, P("t_level")), 18, 12, 6, 1);
        Seg day = new Seg(this, P("t_dayan"), "sa", "pa", "ma", "ni", "sa'");
        g.add(day, 0, 13, 6, 2);
        g.add(new Fader(this, P("t_bayan")), 6, 13, 6, 1);
        g.add(new Fader(this, P("t_syahi")), 12, 13, 6, 1);
        g.add(new Fader(this, P("t_ring")), 18, 13, 6, 1);
        g.add(new Fader(this, P("t_snap")), 6, 14, 6, 1);
        g.add(new Fader(this, P("t_glide")), 12, 14, 6, 1);
        g.add(new Fader(this, P("t_press")), 18, 14, 6, 1);
        g.add(new Fader(this, P("t_room")), 0, 15, 6, 1);
    }

    /** two square drums: bayan (left), dayan (right); rings decide the stroke */
    class Drums extends TView {
        final int[] who = new int[10];      // 0 none, 1 bayan, 2 dayan
        final float[] downY = new float[10];
        final Paint t = Theme.mono(f.ink, 13, true), sm = Theme.mono(f.dim, 11, false);
        String lastHit = "";
        Drums(Context c) { super(c); }
        @Override public boolean tick() { return true; }

        float size() { return Math.min(getWidth() * 0.46f, getHeight() * 0.9f); }
        float cx(int drum) { return drum == 1 ? getWidth() * 0.25f : getWidth() * 0.75f; }
        float cy() { return getHeight() / 2f; }

        @Override protected void onDraw(Canvas c) {
            float s = size();
            for (int d = 1; d <= 2; d++) {
                float x = cx(d), y = cy(), hs = s / 2;
                float flash = st[d == 1 ? 43 : 42];
                zone(c, x - hs, y - hs, x + hs, y + hs, false);
                if (flash > 0.02f) { pFill.setColor(Theme.alpha(accent, 0.25f + 0.6f * flash)); c.drawRect(x - hs, y - hs, x + hs, y + hs, pFill); }
                // rings (square): dayan: edge / tin / te / tun; bayan: ge / ke
                float[] rings = d == 2 ? new float[] { 1f, 0.82f, 0.45f, 0.18f } : new float[] { 1f, 0.4f };
                pLine.setColor(f.ink);
                pLine.setStrokeWidth(Theme.px(1.2f));
                for (float r : rings) c.drawRect(x - hs * r, y - hs * r, x + hs * r, y + hs * r, pLine);
                pLine.setStrokeWidth(Theme.px(1));
                // syahi (centre patch)
                pFill.setColor(Theme.alpha(f.ink, 0.85f));
                float sy = d == 2 ? 0.18f : 0.4f;
                c.drawRect(x - hs * sy + 3, y - hs * sy + 3, x + hs * sy - 3, y + hs * sy - 3, pFill);
                c.drawText(d == 1 ? "bayan" : "dayan", x - hs, y - hs - Theme.px(6), t);
                if (d == 2) {
                    c.drawText("na", x - hs + Theme.px(6), y + hs - Theme.px(6), sm);
                    c.drawText("tin", x - hs * 0.82f + Theme.px(6), y + hs * 0.82f - Theme.px(6), sm);
                    c.drawText("te", x - hs * 0.45f + Theme.px(4), y + hs * 0.45f - Theme.px(4), sm);
                } else {
                    c.drawText("ge · slide up to bend", x - hs + Theme.px(6), y + hs - Theme.px(6), sm);
                    sm.setColor(f.ground);
                    c.drawText("ke", x - hs * 0.4f + Theme.px(8), y - hs * 0.4f + Theme.px(18), sm);
                    sm.setColor(f.dim);
                }
            }
            int lb = (int) st[40];
            if (lb >= 0 && lb < BOLS.length) {
                Paint big = Theme.text(f.ink, 20, true);
                centerText(c, BOLS[lb], getWidth() / 2f, getHeight() / 2f, big);
            }
        }

        int bolAt(int drum, float x, float y) {
            float hs = size() / 2;
            float r = Math.max(Math.abs(x - cx(drum)), Math.abs(y - cy())) / hs;
            if (r > 1.15f) return -1;
            if (drum == 2) {
                if (r > 0.82f) return NA;
                if (r > 0.45f) return TIN;
                if (r > 0.18f) return TE;
                return TUN;
            }
            return r > 0.4f ? GE : KE;
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            switch (a) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_POINTER_DOWN: {
                    int i = e.getActionIndex(), pid = e.getPointerId(i);
                    if (pid >= 10) break;
                    float x = e.getX(i), y = e.getY(i);
                    int drum = x < getWidth() / 2 ? 1 : 2;
                    int bol = bolAt(drum, x, y);
                    if (bol < 0) break;
                    float vel = Math.max(0.35f, Math.min(1f, 0.5f + e.getSize(i) * 2.5f));
                    Native.cmd(M, C_BOL, bol, vel, 0, 0);
                    who[pid] = (bol == GE) ? 1 : 0;
                    downY[pid] = y;
                    break;
                }
                case MotionEvent.ACTION_MOVE:
                    for (int i = 0; i < e.getPointerCount(); i++) {
                        int pid = e.getPointerId(i);
                        if (pid < 10 && who[pid] == 1) {
                            float press = Math.max(0, Math.min(1.2f, (downY[pid] - e.getY(i)) / (size() * 0.5f)));
                            Native.cmd(M, C_PRESS, press);
                        }
                    }
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_POINTER_UP:
                case MotionEvent.ACTION_CANCEL: {
                    int pid = e.getPointerId(e.getActionIndex());
                    if (pid < 10 && who[pid] == 1) Native.cmd(M, C_PRESS, 0);
                    if (pid < 10) who[pid] = 0;
                    if (a == MotionEvent.ACTION_CANCEL) { for (int k = 0; k < 10; k++) who[k] = 0; Native.cmd(M, C_PRESS, 0); }
                    break;
                }
            }
            return true;
        }
    }

    /** the taal's matras as squares; the current one filled, sam marked x, khali marked o */
    class Matras extends TView {
        final Paint t = Theme.mono(f.ink, 11, false);
        Matras(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            int n = (int) st[61];
            int ti = (int) Param.of(M, "k_taal").get();
            int[] lens = { 16, 10, 7, 8, 6 };
            if (n <= 0) n = lens[Math.max(0, Math.min(4, ti))];
            int cur = (int) st[60];
            boolean on = st[121] > 0.5f;
            float w = getWidth(), h = getHeight();
            int cols = Math.min(n, 8), rows = (n + cols - 1) / cols;
            float cw = w / cols, rh = Math.min(h / rows, cw);
            for (int i = 0; i < n; i++) {
                float x = (i % cols) * cw, y = (i / cols) * rh;
                if (on && i == cur) { pFill.setColor(st[62] > 0.5f ? Theme.WARN : accent); c.drawRect(x + 2, y + 2, x + cw - 2, y + rh - 2, pFill); }
                pLine.setColor(f.ink);
                c.drawRect(x + 2, y + 2, x + cw - 2, y + rh - 2, pLine);
                String m = i == 0 ? "x" : (isKhali(ti, i) ? "o" : String.valueOf(i + 1));
                centerText(c, m, x + cw / 2, y + rh / 2, t);
            }
        }
        boolean isKhali(int ti, int i) {
            switch (ti) { case 0: return i == 8; case 1: return i == 5; case 2: return i == 0; case 3: return i == 4; default: return i == 3; }
        }
    }

    // ---------------------------------------------------------------- tanpura
    void buildTanpura(Grid g) {
        Surface s = new Surface(this, M, 2);
        s.hook = new Surface.TouchHook() { public boolean touch(int action, int pid, float x, float y, float p) {
            if (action == Native.T_DOWN) Native.cmd(M, C_TANPURA, Math.min(3, (int) (x * 4)), Math.max(0.4f, p), 0, 0);
            return true;
        } };
        s.painter = new Surface.Painter() { public void paint(Surface v, Canvas c, float w, float h) {
            Paint fl = new Paint();
            String[] first = { "auto", "pa", "ma", "ni", "ni" };
            int fc = (int) st[58];
            String[] names = { fc >= 1 && fc <= 4 ? first[fc] : "pa", "sa", "sa", "kharaj sa" };
            Paint t = Theme.mono(v.f.ink, 13, true);
            for (int i = 0; i < 4; i++) {
                float cx = w * (i + 0.5f) / 4;
                float lvl = Math.min(1f, st[54 + i]), fls = st[50 + i];
                fl.setColor(Theme.alpha(v.accent, Math.min(1f, 0.15f + lvl * 0.7f + fls * 0.5f)));
                c.drawRect(cx - w / 8 + 4, 0, cx + w / 8 - 4, h, fl);
                fl.setColor(v.f.ink);
                float sw = Theme.px(1.2f + (i == 3 ? 1.2f : 0) + lvl * 3);
                c.drawRect(cx - sw / 2, Theme.px(10), cx + sw / 2, h - Theme.px(34), fl);
                c.drawText(names[i], cx - t.measureText(names[i]) / 2, h - Theme.px(12), t);
            }
        } };
        g.add(s, 0, 1, 14, 15);
        g.add(Btn.toggle(this, P("n_on"), "tanpura on"), 14, 1, 5, 1);
        Seg mode = new Seg(this, P("n_mode"), "cycle", "drone");
        g.add(mode, 19, 1, 5, 2);
        g.add(new Fader(this, P("n_cycle")), 14, 3, 10, 1);
        g.add(new Fader(this, P("n_jawari")), 14, 4, 10, 1);
        g.add(new Fader(this, P("n_human")), 14, 5, 10, 1);
        g.add(new Fader(this, P("n_width")), 14, 6, 10, 1);
        g.add(new Fader(this, P("n_level")), 14, 7, 10, 1);
        g.add(new Fader(this, P("n_room")), 14, 8, 10, 1);
        Seg first = new Seg(this, P("n_first"), "auto", "pa", "ma", "ni", "komal ni");
        g.add(first, 14, 9, 10, 2);
        Seg reg = new Seg(this, P("n_octave"), "low", "middle", "high");
        g.add(reg, 14, 11, 10, 2);
        Seg voi = new Seg(this, P("n_voicing"), "one", "all four");
        g.add(voi, 14, 13, 5, 2);
        Seg note = new Seg(this, P("n_note"), "1st", "sa", "sa", "kh");
        g.add(note, 19, 13, 5, 2);
        g.add(new Fader(this, P("n_bow")), 14, 15, 5, 1);
        g.add(new Fader(this, P("n_bowpw")), 19, 15, 5, 1);
    }

    // ---------------------------------------------------------------- raga
    void buildRaga(Grid g) {
        g.add(new ScaleList(this), 0, 1, 10, 15);
        g.add(new Fader(this, P("sa")), 10, 1, 14, 1);
        g.add(new SaNotes(this), 10, 2, 14, 1);
        g.add(new Degrees(this), 10, 4, 14, 8);
        g.add(new Info(this), 10, 12, 14, 4);
    }

    /** semitone shortcuts for sa: c c# d ... b (at octave 3, A=440) */
    class SaNotes extends TView {
        final String[] nn = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
        final Paint t = Theme.mono(f.ink, 12, true);
        SaNotes(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) {
            float cw = getWidth() / 12f, sa = Param.of(M, "sa").get();
            for (int i = 0; i < 12; i++) {
                float hz = (float) (130.8128 * Math.pow(2, i / 12.0));
                boolean on = Math.abs(1200 * Math.log(sa / hz) / Math.log(2)) < 15;
                if (on) { pFill.setColor(accent); c.drawRect(i * cw + 2, 2, (i + 1) * cw - 2, getHeight() - 2, pFill); }
                pLine.setColor(f.ink);
                c.drawRect(i * cw + 2, 2, (i + 1) * cw - 2, getHeight() - 2, pLine);
                centerText(c, nn[i], i * cw + cw / 2, getHeight() / 2f, t);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_UP) {
                int i = Math.max(0, Math.min(11, (int) (e.getX() / getWidth() * 12)));
                Param.of(M, "sa").set((float) (130.8128 * Math.pow(2, i / 12.0)));
                invalidate();
            }
            return true;
        }
    }

    /** every scale in the library; drag to scroll, tap to choose */
    class ScaleList extends TView {
        String[] names;
        float scroll, downY, downScroll;
        boolean moved;
        final Paint t = Theme.mono(f.ink, 14, true), d = Theme.mono(f.dim, 11, false);
        final String[] fam = { "hindustani ragas", "thaats", "carnatic melakartas", "microtonal", "maqam · gamelan" };
        ScaleList(Context c) {
            super(c);
            int n = (int) Param.of(M, "scale").max + 1;
            names = new String[n];
            for (int i = 0; i < n; i++) names[i] = lc(chars(1000 + i));
        }
        float rowH() { return Theme.px(34); }
        @Override public boolean tick() { return true; }
        int family(int i) { return i < 42 ? 0 : i < 52 ? 1 : i < 124 ? 2 : i < 137 ? 3 : 4; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth();
            int sel = (int) Param.of(M, "scale").get();
            c.save();
            c.clipRect(0, 0, w, getHeight());
            for (int i = 0; i < names.length; i++) {
                float y = i * rowH() - scroll;
                if (y > getHeight() || y + rowH() < 0) continue;
                if (i == sel) { pFill.setColor(accent); c.drawRect(0, y, w, y + rowH(), pFill); }
                c.drawText(fit(names[i], t, w * 0.62f), Theme.px(8), y + rowH() * 0.66f, t);
                String fl = fam[family(i)];
                c.drawText(fit(fl, d, w * 0.36f), w - Theme.px(6) - Math.min(d.measureText(fl), w * 0.36f), y + rowH() * 0.66f, d);
                pFill.setColor(f.rule15);
                c.drawRect(0, y + rowH() - 1, w, y + rowH(), pFill);
            }
            c.restore();
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: getParent().requestDisallowInterceptTouchEvent(true); downY = e.getY(); downScroll = scroll; moved = false; return true;
                case MotionEvent.ACTION_MOVE:
                    if (Math.abs(e.getY() - downY) > Theme.px(10)) moved = true;
                    scroll = Math.max(0, Math.min(names.length * rowH() - getHeight(), downScroll - (e.getY() - downY)));
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                    if (!moved) {
                        int i = (int) ((e.getY() + scroll) / rowH());
                        if (i >= 0 && i < names.length) { Param.of(M, "scale").set(i); invalidate(); }
                    }
                    return true;
            }
            return true;
        }
    }

    /** the active scale's notes: label, ratio, cents; tap to hear one */
    class Degrees extends TView {
        final Paint big = Theme.text(f.ink, 20, true), t = Theme.mono(f.dim, 11, false);
        Degrees(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            int n = (int) st[0];
            if (n <= 0) return;
            int cols = Math.min(n, 8), rows = (n + cols - 1) / cols;
            float cw = getWidth() / (float) cols, rh = getHeight() / (float) Math.max(rows, 2);
            for (int d = 0; d < n; d++) {
                float x = (d % cols) * cw, y = (d / cols) * rh;
                float a = Math.min(1f, st[1 + d]);
                if (a > 0.02f) { pFill.setColor(Theme.alpha(accent, 0.3f + 0.7f * a)); c.drawRect(x + 2, y + 2, x + cw - 2, y + rh - 2, pFill); }
                pLine.setColor(f.ink);
                c.drawRect(x + 2, y + 2, x + cw - 2, y + rh - 2, pLine);
                String lab = d < labels.length ? labels[d] : "";
                c.drawText(fit(lab, big, cw - 8), x + Theme.px(8), y + Theme.px(28), big);
                c.drawText(fit(lc(chars(3000 + d)), t, cw - 8), x + Theme.px(8), y + Theme.px(46), t);
                c.drawText(Math.round(st[71 + d]) + "c", x + Theme.px(8), y + Theme.px(62), t);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) {
                int n = (int) st[0];
                if (n <= 0) return true;
                int cols = Math.min(n, 8), rows = (n + cols - 1) / cols;
                float cw = getWidth() / (float) cols, rh = getHeight() / (float) Math.max(rows, 2);
                int d = (int) (e.getY() / rh) * cols + (int) (e.getX() / cw);
                if (d >= 0 && d < n) Native.cmd(M, C_PREVIEW, d);
            }
            return true;
        }
    }

    class Info extends TView {
        final Paint t = Theme.text(f.ink, 14, false);
        Info(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) {
            float y = Theme.px(18);
            String[] lines = {
                "every pitch is sa × a just ratio: the 22 shrutis, not 12-tet.",
                "the sitar's frets, its 13 taraf strings and the tanpura all follow the raga.",
                "keys: middle c = sa, quantised to the raga.",
            };
            for (String s : lines) { c.drawText(s, 0, y, t); y += Theme.px(22); }
        }
    }

    // ---------------------------------------------------------------- mix
    void buildMix(Grid g) {
        g.add(new Fader(this, P("master")), 0, 2, 12, 1);
        g.add(new Fader(this, P("room")), 12, 2, 12, 1);
        g.add(new Fader(this, P("s_level")), 0, 4, 8, 1);
        g.add(new Fader(this, P("t_level")), 8, 4, 8, 1);
        g.add(new Fader(this, P("n_level")), 16, 4, 8, 1);
        g.add(new Fader(this, P("s_room")), 0, 5, 8, 1);
        g.add(new Fader(this, P("t_room")), 8, 5, 8, 1);
        g.add(new Fader(this, P("n_room")), 16, 5, 8, 1);
        g.add(new Fader(this, P("s_voices")), 0, 8, 12, 1);
        g.add(new Fader(this, P("s_quality")), 12, 8, 12, 1);
        g.add(new Fader(this, P("n_quality")), 12, 9, 12, 1);
        g.add(Btn.toggle(this, P("lowpower"), "low power"), 0, 9, 12, 1);
        TView note = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                Paint t = Theme.mono(f.dim, 12, false);
                c.drawText(fit("low power (on by default): the same sitar, tabla and tanpura for about 40% of the cpu", t, getWidth()), 0, Theme.px(14), t);
                c.drawText(fit("so another app (neurosonde) keeps the rest · voices and detail trade sound for cpu too", t, getWidth()), 0, Theme.px(30), t);
            }
        };
        g.add(note, 0, 10, 24, 2);
        g.add(new SendTo(this, M), 0, 12, 24, 3);
    }

    @Override public String[] help() {
        if (page == 1) return new String[] {
            "dayan (right square) — edge = na · middle ring = tin · inner ring = te (damped) · centre = tun",
            "bayan (left square) — outer = ge (open bass) · centre = ke (slap)",
            "slide up after a ge — the wrist pushes the bayan head: the bass bends up (ghe)",
            "both hands together — na + ge = dha, tin + ge = dhin",
            "bol pads — every stroke as a button",
            "theka — plays the taal in time with the tempo; fills sometimes lead back to sam (x)",
            "matra — how long one matra is (½, 1 or 2 beats); from sam = restart the cycle",
        };
        if (page == 2) return new String[] {
            "tap a string — pluck it",
            "tanpura on — the four strings keep cycling: pa (or ma / ni) · sa · sa · low sa",
            "drone — instead of plucking, the strings sound on and on (bowed), jawari still swirling",
            "first string — auto picks pa, ma or ni from the raga",
            "jawari — the buzzing bridge: more = brighter swirl of harmonics",
        };
        if (page == 4) return new String[] {
            "send to — tap an app to feed tantri into it (neurosonde, grainfield, openprocess, cassetter, oneirophone); tap again to stop",
            "direct — tantri straight to the master: on = you hear it dry and through the app, off = only through the app",
            "the line above the switches shows where tantri goes now; a send starts that app",
            "low power — on by default: tantri costs about 40% of the cpu (7 of the 13 taraf strings, the room and gourd at half rate)",
            "low power off — the full models, for tantri on its own",
            "voices / detail — fewer sitar voices and shorter jawari contact if the cpu chip turns red",
        };
        if (page == 3) return new String[] {
            "scale list — 145 scales: ragas, thaats, all 72 melakartas, shrutis, edos, maqamat, gamelan",
            "sa — the tonic in hz; the letter row snaps it to a western note",
            "notes — tap one to hear it on the sitar",
        };
        return new String[] {
            "three strings — three octaves; the frets are the raga's notes (sa on the left)",
            "touch a fret — pluck it · harder touch = louder mizrab stroke",
            "slide along a string — meend: the note glides through the frets",
            "push up inside a string — pull the string: the note bends up (meend range)",
            "slide across strings — each new string is plucked (strum)",
            "lift — the string is damped",
            "chikari (right strip) — the two high drone strings, strike them for rhythm",
            "top strips — the 13 taraf strings ringing in sympathy (in low power the 7 closest to sa, pa, ma, ga ring)",
            "theka (top) — tabla accompaniment in the chosen taal",
            "mix · send page — feed tantri into neurosonde (or grainfield, openprocess ...), low power",
        };
    }
}
