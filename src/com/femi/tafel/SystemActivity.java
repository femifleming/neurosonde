package com.femi.tafel;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.util.Locale;

/** System: what the tablet is doing right now (dsp, cpu per core + clock, gpu/frame time, memory, per-app audio cost) + the guard. */
public class SystemActivity extends BaseActivity {
    @Override public int mod() { return Native.MASTER; }
    @Override public int fieldIndex() { return Theme.F_SETUP; }
    @Override public String title() { return "system"; }
    @Override public boolean hasPresets() { return false; }

    @Override public void build(Grid g) {
        g.add(new Gauges(this), 0, 0, 15, 16);
        g.add(new Apps(this), 15, 0, 9, 11);
        Seg cores = new Seg(this, Param.of(Native.MASTER, "threads"), "1 core", "2 cores");
        cores.title = "audio cores";
        g.add(cores, 15, 11, 9, 2);
        g.add(Btn.toggle(this, Param.of(Native.MASTER, "guard"), "overload guard (lowers quality, then stops the hungriest app)"), 15, 13, 9, 1);
        final Param qc = Param.of(Native.MASTER, "qcap");
        Seg q = new Seg(this, "quality · balanced fits more apps at once", new String[] { "light", "balanced", "full" }, new Seg.Pick() {
            public void pick(int i) { qc.set(i == 0 ? 0.5f : (i == 1 ? 0.75f : 1f)); }
        });
        float qv = qc.get();
        q.index = qv < 0.6f ? 0 : (qv < 0.9f ? 1 : 2);
        g.add(q, 0, 14, 15, 2);
        g.add(Btn.action(this, "free memory", new Runnable() { public void run() { Native.gc(); System.gc(); toast("freed"); } }), 15, 14, 4, 2);
        g.add(Btn.action(this, "setup", new Runnable() { public void run() { startActivity(new android.content.Intent(SystemActivity.this, SetupActivity.class)); } }), 20, 14, 4, 2);
    }

    @Override public String[] help() {
        return new String[] {
            "dsp — how much of each audio buffer the engine needs; near 100% the sound would break up",
            "cpu — the whole tablet, per core, with each core's clock speed",
            "gpu — the SGX540 has no load counter without root, so this shows frame time and late frames",
            "mem — RAM in use on the tablet, this app's Java heap and its audio (native) memory",
            "apps — what each running app costs the audio engine",
            "audio cores — 2 spreads the apps over both cores (default)",
            "overload guard — first lowers quality, then stops the app that costs most (never the one on screen)",
        };
    }

    static String pct(float v) { return Math.round(v * 100) + "%"; }

    class Gauges extends TView {
        final Paint big = Theme.text(0, 22, true), lab = Theme.mono(0, 13, false), val = Theme.mono(0, 14, true);
        final float[] ms = new float[Native.MS_COUNT];
        Gauges(Context c) { super(c); big.setColor(f.ink); lab.setColor(f.dim); val.setColor(f.ink); }
        @Override public boolean tick() { Native.getState(Native.MASTER, ms); return true; }

        float bar(Canvas c, float y, String label, float v, String text) {
            float w = getWidth(), l = Theme.px(130), r = w - Theme.px(150);
            c.drawText(label, 0, y + Theme.px(5), lab);
            pFill.setColor(f.rule35);
            c.drawRect(l, y - 0.5f, r, y + 0.5f, pFill);
            float n = Math.max(0, Math.min(1, v));
            pFill.setColor(n > 0.85f ? Theme.WARN : accent);
            c.drawRect(l, y - Theme.px(8), l + (r - l) * n, y + Theme.px(8), pFill);
            pFill.setColor(f.edge);
            c.drawRect(l + (r - l) * n - Theme.px(1), y - Theme.px(11), l + (r - l) * n + Theme.px(1), y + Theme.px(11), pFill);
            c.drawText(text, r + Theme.px(14), y + Theme.px(5), val);
            return y + Theme.px(36);
        }

        void head(Canvas c, float y, String t) {
            c.drawText(t, 0, y, big);
            pFill.setColor(f.rule25);
            c.drawRect(0, y + Theme.px(8), getWidth(), y + Theme.px(9), pFill);
        }

        @Override protected void onDraw(Canvas c) {
            float y = Theme.px(24);
            head(c, y, "audio");
            y += Theme.px(40);
            y = bar(c, y, "dsp load", SysMon.dsp, pct(SysMon.dsp) + " · peak " + pct(ms[Native.MS_CPU_PEAK]));
            c.drawText(String.format(Locale.US, "%d core%s · quality %s · dropouts %d · tap buffer %d ms", (int) ms[Native.MS_THREADS], ms[Native.MS_THREADS] > 1 ? "s" : "",
                    pct(ms[Native.MS_QUALITY]), (int) ms[Native.MS_UNDERRUNS], (int) (ms[Native.MS_TAP_FILL] / 44.1f)), 0, y, lab);
            y += Theme.px(40);
            head(c, y, "cpu");
            y += Theme.px(40);
            y = bar(c, y, "tablet", SysMon.cpu, pct(SysMon.cpu));
            y = bar(c, y, "core 1", SysMon.cpu0, pct(SysMon.cpu0) + " · " + SysMon.mhz0 + " mhz");
            y = bar(c, y, "core 2", SysMon.cpu1, SysMon.mhz1 > 0 ? pct(SysMon.cpu1) + " · " + SysMon.mhz1 + " mhz" : "asleep");
            head(c, y, "gpu · frames");
            y += Theme.px(40);
            y = bar(c, y, "frame cost", SysMon.gpu, String.format(Locale.US, "%.1f ms · %s late", SysMon.frameMs, pct(SysMon.jank)));
            head(c, y, "memory");
            y += Theme.px(40);
            y = bar(c, y, "tablet ram", SysMon.mem, String.format(Locale.US, "%.0f / %.0f mb", SysMon.memTotalMb - SysMon.memAvailMb, SysMon.memTotalMb));
            c.drawText(String.format(Locale.US, "tafel: java %.1f mb · audio/native %.1f mb%s", SysMon.javaMb, SysMon.nativeMb, SysMon.lowMemory ? " · LOW MEMORY" : ""), 0, y, lab);
        }
    }

    class Apps extends TView {
        final Paint big = Theme.text(0, 22, true), lab = Theme.mono(0, 13, false), val = Theme.mono(0, 13, true);
        final float[] ms = new float[Native.MS_COUNT];
        Apps(Context c) { super(c); big.setColor(f.ink); lab.setColor(f.dim); val.setColor(f.ink); }
        @Override public boolean tick() { Native.getState(Native.MASTER, ms); return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), y = Theme.px(24);
            c.drawText("apps · audio cost", 0, y, big);
            pFill.setColor(f.rule25);
            c.drawRect(0, y + Theme.px(8), w, y + Theme.px(9), pFill);
            y += Theme.px(40);
            boolean any = false;
            for (Object[] a : HomeActivity.APPS) {
                int id = (Integer) a[0];
                if (!Native.exists(id) || !Native.isOn(id)) continue;
                any = true;
                float v = ms[Native.MS_MOD_CPU + id];
                pFill.setColor(Theme.FIELD[id].ground);
                c.drawRect(0, y - Theme.px(9), Theme.px(10), y + Theme.px(5), pFill);
                c.drawText(fit(((String) a[1]).toLowerCase(Locale.US), lab, w * 0.38f), Theme.px(18), y + Theme.px(3), lab);
                float l = w * 0.42f, r = w - Theme.px(56);
                pFill.setColor(f.rule35);
                c.drawRect(l, y - 0.5f, r, y + 0.5f, pFill);
                pFill.setColor(v > 0.5f ? Theme.WARN : accent);
                c.drawRect(l, y - Theme.px(6), l + (r - l) * Math.min(1, v), y + Theme.px(6), pFill);
                c.drawText(pct(v), r + Theme.px(8), y + Theme.px(4), val);
                y += Theme.px(30);
            }
            c.drawText(any ? "+ master (quell · glue · limiter) ≈ " + pct(ms[Native.MS_CPU] > 0 ? 0.12f : 0) : "no app is running", 0, y, lab);
        }
    }
}
