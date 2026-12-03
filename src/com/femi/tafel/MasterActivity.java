package com.femi.tafel;

import android.content.Context;
import android.graphics.Canvas;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;

/** The master chain: tone tilt -> glue -> volume -> limiter (neurosonde's: clean or soft, at the ceiling).
 *  Quell was here until 2026-12-03; the user swapped it for the limiter. */
public class MasterActivity extends BaseActivity {
    @Override public int mod() { return Native.MASTER; }
    @Override public int fieldIndex() { return 15; }
    @Override public String title() { return "master · limiter"; }
    @Override public boolean hasPresets() { return false; }

    Param M(String n) { return Param.of(Native.MASTER, n); }

    @Override public void build(Grid g) {
        // left, where quell was: the limiter
        g.add(new Reduction(this), 0, 0, 16, 9);
        g.add(Btn.toggle(this, M("limit"), "Limiter"), 0, 9, 4, 2);
        g.add(new com.femi.tafel.ui.Seg(this, M("soft"), "clean", "soft"), 4, 9, 12, 2);
        g.add(new Fader(this, M("ceiling")), 0, 11, 16, 2);
        g.add(new Fader(this, M("tilt")), 0, 13, 16, 2);
        // right: glue, volume, swing
        g.add(Btn.toggle(this, M("glueon"), "Glue"), 16, 0, 8, 2);
        g.add(new Fader(this, M("glue")), 16, 2, 8, 2);
        Fader v = new Fader(this, M("volume"), true);
        g.add(v, 16, 5, 4, 10);
        g.add(new Fader(this, M("swing"), true), 20, 5, 4, 10);
    }

    @Override public String[] help() {
        return new String[] {
            "Limiter — neurosonde's look-ahead limiter on everything: nothing leaves the tablet above the ceiling",
            "clean / soft — soft rounds the peaks off (tanh) before the limiter catches them",
            "Ceiling — the loudest any sample can be",
            "the trace — how much the limiter is holding back, the last few seconds",
            "Tone tilt — darker (left) or brighter (right)",
            "Glue — a slow bus compressor that ties the apps together",
            "drag a fader anywhere · double-tap resets · a 2nd finger makes it fine",
        };
    }

    class Reduction extends TView {
        final float[] ms = new float[Native.MS_COUNT];
        final float[] hist = new float[120];
        int hp;
        final android.graphics.Paint t = Theme.mono(f.dim, 12, false), big = Theme.text(f.ink, 30, true);
        Reduction(Context c) { super(c); }
        @Override public boolean tick() { Native.getState(Native.MASTER, ms); hist[hp++ % hist.length] = ms[Native.MS_LIMIT_GR]; return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float l = Theme.px(16), r = w - Theme.px(16), top = Theme.px(56), bot = h - Theme.px(28);
            c.drawText(String.format(java.util.Locale.US, "%.1f db", ms[Native.MS_LIMIT_GR]), l, Theme.px(42), big);
            c.drawText("held back right now", l + big.measureText("00.0 dB  "), Theme.px(40), t);
            int n = hist.length;
            float bw = (r - l) / n;
            for (int i = 0; i < n; i++) {
                float v = Math.min(1, hist[(hp + i) % n] / 12f);
                pFill.setColor(f.rule25);
                c.drawRect(l + i * bw, top, l + (i + 1) * bw - 1, top + 1, pFill);
                if (v > 0.003f) { pFill.setColor(accent); c.drawRect(l + i * bw, top, l + (i + 1) * bw - 1, top + (bot - top) * v, pFill); }
            }
            String[] dl = { "0", "3", "6", "9", "12 db" };
            for (int k = 0; k < 5; k++) c.drawText(dl[k], l, top + (bot - top) * k / 4f + Theme.px(12), t);
            c.drawText("4 s ago", l, h - Theme.px(8), t);
            c.drawText("now", r - t.measureText("now"), h - Theme.px(8), t);
            String s = String.format(java.util.Locale.US, "glue %.1f db   ceiling %.1f db   out %s", ms[Native.MS_GLUE_GR], Native.getParam(Native.MASTER, Native.MP_CEILING),
                    ms[Native.MS_PEAK_L] > 0 ? String.format(java.util.Locale.US, "%.1f dbfs", 20 * Math.log10(Math.max(ms[Native.MS_PEAK_L], ms[Native.MS_PEAK_R]))) : "-inf");
            c.drawText(s, r - t.measureText(s), Theme.px(40), t);
        }
    }
}
