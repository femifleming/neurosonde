package com.femi.tafel;

import android.content.Context;
import android.graphics.Canvas;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;

/** The master chain: Quell (resonance suppressor) -> glue -> tone tilt -> volume -> limiter. */
public class MasterActivity extends BaseActivity {
    @Override public int mod() { return Native.MASTER; }
    @Override public int fieldIndex() { return 15; }
    @Override public String title() { return "master · quell"; }
    @Override public boolean hasPresets() { return false; }

    Param M(String n) { return Param.of(Native.MASTER, n); }

    @Override public void build(Grid g) {
        g.add(new Reduction(this), 0, 0, 16, 9);
        g.add(Btn.toggle(this, M("quell"), "Quell"), 0, 9, 4, 2);
        g.add(new Fader(this, M("depth")), 4, 9, 6, 2);
        g.add(new Fader(this, M("detail")), 10, 9, 6, 2);
        g.add(new Fader(this, M("attack")), 0, 11, 5, 2);
        g.add(new Fader(this, M("release")), 5, 11, 5, 2);
        g.add(new Fader(this, M("maxcut")), 10, 11, 6, 2);
        g.add(new Fader(this, M("mix")), 0, 13, 8, 2);
        g.add(new Fader(this, M("tilt")), 8, 13, 8, 2);
        // right: glue, limiter, volume
        g.add(Btn.toggle(this, M("glueon"), "Glue"), 16, 0, 8, 2);
        g.add(new Fader(this, M("glue")), 16, 2, 8, 2);
        g.add(Btn.toggle(this, M("limit"), "Limiter"), 16, 5, 8, 2);
        g.add(new Fader(this, M("ceiling")), 16, 7, 8, 2);
        Fader v = new Fader(this, M("volume"), true);
        g.add(v, 16, 10, 4, 6);
        g.add(new Fader(this, M("swing"), true), 20, 10, 4, 6);
    }

    @Override public String[] help() {
        return new String[] {
            "Quell — finds the resonances that poke out of everything you play and pulls them down as they happen",
            "Depth — how hard it pulls (0 = nothing)",
            "Sharpness — narrow, surgical cuts (high) or broad, gentle ones (low)",
            "Attack / Release — how fast cuts arrive and let go (higher frequencies move faster)",
            "Max cut — the most any frequency is ever cut",
            "Tone tilt — darker (left) or brighter (right)",
            "Glue — a slow bus compressor that ties the apps together",
            "Limiter — nothing leaves the tablet above the ceiling",
            "the red bars — how much each frequency region is being tamed right now",
            "drag a fader anywhere · double-tap resets · a 2nd finger makes it fine",
        };
    }

    class Reduction extends TView {
        final float[] ms = new float[Native.MS_COUNT];
        final android.graphics.Paint t = Theme.mono(f.dim, 12, false), big = Theme.text(f.ink, 30, true);
        Reduction(Context c) { super(c); }
        @Override public boolean tick() { Native.getState(Native.MASTER, ms); return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float l = Theme.px(16), r = w - Theme.px(16), top = Theme.px(56), bot = h - Theme.px(28);
            c.drawText(String.format("%.1f db", ms[Native.MS_QUELL_RED]), l, Theme.px(42), big);
            c.drawText("most tamed right now", l + big.measureText("00.0 dB  "), Theme.px(40), t);
            float bw = (r - l) / 16f;
            float max = Math.max(3, Native.getParam(Native.MASTER, Native.MP_QUELL_MAXCUT));
            String[] fl = { "40", "", "100", "", "250", "", "600", "", "1.5k", "", "3.5k", "", "8k", "", "16k", "" };
            for (int i = 0; i < 16; i++) {
                float v = Math.min(1, ms[Native.MS_QUELL_BANDS + i] / max);
                pFill.setColor(f.rule25);
                c.drawRect(l + i * bw + 3, top, l + (i + 1) * bw - 3, top + 1, pFill);
                if (v > 0.005f) skewFill(c, l + i * bw + 3, top, l + (i + 1) * bw - 3, top + (bot - top) * v, 0.08f, accent);
                if (fl[i].length() > 0) c.drawText(fl[i], l + i * bw + 3, h - Theme.px(8), t);
            }
            String s = String.format("glue %.1f db   limiter %.1f db   out %s", ms[Native.MS_GLUE_GR], ms[Native.MS_LIMIT_GR],
                    ms[Native.MS_PEAK_L] > 0 ? String.format("%.1f dbfs", 20 * Math.log10(Math.max(ms[Native.MS_PEAK_L], ms[Native.MS_PEAK_R]))) : "-inf");
            c.drawText(s, r - t.measureText(s), Theme.px(40), t);
        }
    }
}
