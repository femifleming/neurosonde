package com.femi.tafel.apps;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;

/**
 * sg5 soundgrain (stereo): the sound lies on the surface (left to right = where in the sound), you draw paths
 * and grains sound where their points walk. The surface stays on screen; the right side has four pages:
 * draw / grains / path / out.
 */
public class SoundgrainActivity extends BaseActivity {
    static final int M = Native.SOUNDGRAIN;
    static final int[] TRAJ_COL = { 0xFF1D1C15, 0xFFFFFFFF, 0xFFFFE15A, 0xFF2F7FD1, 0xFFE06A2E, 0xFFCFE6F0, 0xFF8F6BB8, 0xFFE9A0A8 };
    static final String[] SCALES = { "off", "chromatic", "major", "minor", "dorian", "pentatonic", "minor pent", "whole tone", "hirajoshi", "phrygian", "lydian" };
    static final String[] SHAPES = { "free", "circle", "oscil", "line", "spiral", "" };

    Surface floor;
    float lastDrawSlot = -1;

    @Override public int mod() { return M; }
    @Override public String title() { return "soundgrain"; }
    @Override public String[] pages() { return new String[] { "draw", "grains", "path", "out" }; }

    @Override public void build(Grid g) {
        floor = new Surface(this, M, 0);
        floor.painter = new FloorPainter();
        floor.hook = new LongPress();
        g.add(floor, 0, 0, 14, 16);
        addTabs(g, 14, 0, 10, 1);
        switch (page) {
            case 0: buildDraw(g); break;
            case 1: buildGrains(g); break;
            case 2: buildPath(g); break;
            default: buildOut(g); break;
        }
    }

    void buildDraw(Grid g) {
        g.add(new Seg(this, P("draw"), "free", "circle", "oscil", "line", "spiral", "move"), 14, 1, 10, 2);
        g.add(new Seg(this, P("source"), "sound", "live tap"), 14, 3, 10, 2);
        g.add(Btn.action(this, "load sound", new Runnable() { public void run() {
            pickSample(0, new Loaded() { public void loaded(boolean ok, String name) {
                if (ok) { P("source").set(0); toast("on the surface: " + name); }
            } });
        } }), 14, 5, 5, 2);
        Btn grab = Btn.action(this, "grab 10 s", new Runnable() { public void run() {
            if (Native.tapGrab(M, 0, 10)) { P("source").set(0); toast("the last 10 s of the tap are on the surface"); }
        } });
        grab.sub = "from the tap";
        g.add(grab, 19, 5, 5, 2);
        g.add(Btn.toggle(this, P("play")), 14, 7, 5, 1);
        g.add(Btn.toggle(this, P("freeze")), 19, 7, 5, 1);
        g.add(new Fader(this, P("density")), 14, 8, 10, 1);
        g.add(new Fader(this, P("size")), 14, 9, 10, 1);
        g.add(new Fader(this, P("speed")), 14, 10, 10, 1);
        g.add(new Fader(this, P("livewin")), 14, 11, 10, 1);
        g.add(Btn.action(this, "surprise", new Runnable() { public void run() { Native.cmd(M, 4); } }), 14, 12, 5, 2);
        g.add(Btn.action(this, "points to start", new Runnable() { public void run() { Native.cmd(M, 5); } }), 19, 12, 5, 2);
        Btn clear = Btn.action(this, "clear surface", null);
        clear.sub = "hold";
        clear.onLong = new Runnable() { public void run() { Native.cmd(M, 2); toast("every path erased"); } };
        clear.onTap = new Runnable() { public void run() { toast("hold to erase every path"); } };
        g.add(clear, 14, 14, 10, 2);
    }

    void buildGrains(Grid g) {
        g.add(new Seg(this, P("ytarget"), "pitch", "density", "size", "pan", "level", "filter"), 14, 1, 10, 2);
        g.add(new Fader(this, P("ydepth")), 14, 3, 10, 1);
        g.add(new Fader(this, P("density")), 14, 4, 10, 1);
        g.add(new Fader(this, P("size")), 14, 5, 10, 1);
        g.add(new Fader(this, P("spray")), 14, 6, 10, 1);
        g.add(new Fader(this, P("pjitter")), 14, 7, 10, 1);
        final Param sc = P("scale");
        final Btn scale = new Btn(this, "scale · " + SCALES[Math.round(sc.get())]);
        scale.onTap = new Runnable() { public void run() {
            int v = (Math.round(sc.get()) + 1) % SCALES.length;
            sc.set(v);
            scale.text = "scale · " + SCALES[v];
            scale.invalidate();
        } };
        scale.onLong = new Runnable() { public void run() { sc.set(0); scale.text = "scale · off"; scale.invalidate(); } };
        g.add(scale, 14, 8, 10, 2);
        g.add(new Fader(this, P("reverse")), 14, 10, 10, 1);
        g.add(new Fader(this, P("speed")), 14, 11, 10, 1);
        g.add(new Fader(this, P("step")), 14, 12, 10, 1);
        g.add(new Fader(this, P("width")), 14, 13, 10, 1);
        g.add(new Fader(this, P("variation")), 14, 14, 10, 1);
        g.add(new Fader(this, P("pen")), 14, 15, 10, 1);
    }

    void buildPath(Grid g) {
        final Param sel = P("sel");
        Seg s = new Seg(this, sel, "1", "2", "3", "4", "5", "6", "7", "8");
        s.onPick = new Seg.Pick() { public void pick(int i) { rebuild(); } };
        g.add(s, 14, 1, 10, 2);
        int t = Math.round(sel.get()) + 1;
        g.add(new Swatch(this, t - 1), 14, 3, 10, 1);
        g.add(new Fader(this, P("t" + t + "pitch")), 14, 4, 10, 2);
        g.add(new Fader(this, P("t" + t + "speed")), 14, 6, 10, 2);
        g.add(new Fader(this, P("t" + t + "amp")), 14, 8, 10, 2);
        g.add(new Seg(this, P("t" + t + "dir"), "forward", "back", "ping-pong"), 14, 10, 10, 2);
        final int ti = t - 1;
        g.add(Btn.action(this, "erase path " + t, new Runnable() { public void run() { Native.cmd(M, 3, ti); } }), 14, 13, 10, 2);
    }

    void buildOut(Grid g) {
        g.add(new Fader(this, P("spread")), 14, 1, 10, 1);
        g.add(new Fader(this, P("xpan")), 14, 2, 10, 1);
        g.add(new Fader(this, P("cutoff")), 14, 4, 10, 1);
        g.add(new Fader(this, P("grains")), 14, 5, 10, 1);
        g.add(new Fader(this, P("level")), 14, 7, 10, 1);
        TView note = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                c.drawText("stereo: each grain is panned at random round the", 0, Theme.px(16), pLabel);
                c.drawText("middle (pan spread), leaning with x (x → pan).", 0, Theme.px(34), pLabel);
                c.drawText("max grains limits how many sound at once (cpu).", 0, Theme.px(52), pLabel);
            }
        };
        g.add(note, 14, 9, 10, 3);
    }

    @Override public void onTick() {
        float slot = st[80];
        if (slot != lastDrawSlot) {
            lastDrawSlot = slot;
            Param sel = P("sel");
            if (Math.round(sel.get()) != (int) slot && page != 2) sel.set(slot);
        }
    }

    @Override public String[] help() {
        return new String[] {
            "draw on the surface — a path; its point walks it over and over and grains sound where it is",
            "left → right — where in the sound the grains read",
            "up / down — what y drives (grains page): pitch by default, or density, size, pan, level, filter",
            "free · circle · oscil · line · spiral — what a finger draws (shapes: touch the centre, drag out)",
            "move — drag a path somewhere else",
            "hold still on a path — erase it",
            "up to 8 paths, several fingers at once; a 9th replaces the oldest",
            "sound — the surface holds a loaded sound or a grab; live tap — the last seconds of the tap",
            "timer + point step — how fast points walk; width + variation — how they wander off the path",
            "path page — pitch, speed, level and direction of each path",
        };
    }

    class Swatch extends TView {
        final int t;
        Swatch(android.content.Context c, int t) { super(c); this.t = t; }
        @Override protected void onDraw(Canvas c) {
            pFill.setColor(TRAJ_COL[t]);
            c.drawRect(0, getHeight() * 0.3f, Theme.px(40), getHeight() * 0.7f, pFill);
            int n = Math.round(st[48 + t]);
            String s = st[t * 4] > 0.5f ? ("path " + (t + 1) + " · " + n + " points · " + SHAPES[Math.max(0, Math.min(5, Math.round(st[40 + t])))]) : "path " + (t + 1) + " · empty — draw one";
            leftText(c, s, Theme.px(52), getHeight() / 2f, pValue);
        }
        @Override public boolean tick() { return true; }
    }

    /** hold still for 0.6 s on a path = erase it */
    class LongPress implements Surface.TouchHook {
        final float[] dx = new float[10], dy = new float[10];
        final boolean[] eaten = new boolean[10];
        final Runnable[] timers = new Runnable[10];
        public boolean touch(final int action, final int pid, final float x, final float y, float pr) {
            if (pid >= 10) return false;
            if (action == Native.T_DOWN) {
                dx[pid] = x; dy[pid] = y; eaten[pid] = false;
                final Runnable r = new Runnable() { public void run() {
                    Native.touch(M, 0, Native.T_CANCEL, pid, x, y, 0);
                    Native.cmd(M, 1, dx[pid], dy[pid], 0, 0);
                    eaten[pid] = true;
                } };
                timers[pid] = r;
                floor.postDelayed(r, 600);
                return false;
            }
            if (eaten[pid]) return true;
            if (action == Native.T_MOVE) {
                float ddx = (x - dx[pid]) * floor.getWidth(), ddy = (y - dy[pid]) * floor.getHeight();
                if (ddx * ddx + ddy * ddy > Theme.px(12) * Theme.px(12) && timers[pid] != null) { floor.removeCallbacks(timers[pid]); timers[pid] = null; }
                return false;
            }
            if (timers[pid] != null) { floor.removeCallbacks(timers[pid]); timers[pid] = null; }
            return false;
        }
    }

    /** the surface: the sound's waveform across x, the paths, their points and the grains */
    class FloorPainter implements Surface.Painter {
        final float[] peaks = new float[2048];
        final float[] pts = new float[2048];
        final Path path = new Path();
        final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG), fill = new Paint(), txt = Theme.mono(Theme.cur.dim, 11, false);
        int frame, npeaks;
        { line.setStyle(Paint.Style.STROKE); line.setStrokeJoin(Paint.Join.ROUND); }

        public void paint(Surface s, Canvas c, float w, float h) {
            Theme.Field f = s.f;
            if (frame++ % 15 == 0) npeaks = Native.readArray(M, 0, peaks) / 2;
            fill.setColor(f.rule25);
            float mid = h / 2;
            for (int i = 0; i < npeaks; i += 2) {
                float x = i * w / npeaks;
                float a = Math.max(Math.abs(peaks[2 * i]), Math.abs(peaks[2 * i + 1]));
                float hh = Math.max(1, Math.min(1, a * 2.5f) * h * 0.48f);
                c.drawRect(x, mid - hh, x + Math.max(1, w / npeaks * 1.5f), mid + hh, fill);
            }
            fill.setColor(f.rule15);
            for (int i = 1; i < 4; i++) { c.drawRect(w * i / 4, 0, w * i / 4 + 1, h, fill); c.drawRect(0, h * i / 4, w, h * i / 4 + 1, fill); }
            c.drawText(st[36] > 0.5f ? String.format("sound · %.1f s", st[33]) : String.format("live tap · last %.0f s", st[33]), Theme.px(8), h - Theme.px(8), txt);
            String[] yt = { "pitch", "density", "size", "pan", "level", "filter" };
            c.drawText("↑ " + yt[Math.max(0, Math.min(5, Math.round(Param.of(M, "ytarget").get())))], Theme.px(8), Theme.px(16), txt);
            int sel = Math.round(Param.of(M, "sel").get());
            for (int t = 0; t < 8; t++) {
                if (st[t * 4] < 0.5f) continue;
                int n = Native.readArray(M, 1 + t, pts) / 2;
                if (n < 2) continue;
                path.reset();
                path.moveTo(pts[0] * w, pts[1] * h);
                for (int i = 1; i < n; i++) path.lineTo(pts[2 * i] * w, pts[2 * i + 1] * h);
                line.setColor(TRAJ_COL[t]);
                line.setStrokeWidth(Theme.px(t == sel ? 3f : 1.6f));
                c.drawPath(path, line);
                float hx = st[t * 4 + 1] * w, hy = st[t * 4 + 2] * h, q = Theme.px(t == sel ? 9 : 7);
                fill.setColor(TRAJ_COL[t]);
                c.drawRect(hx - q, hy - q, hx + q, hy + q, fill);
                fill.setColor(f.edge);
                c.drawRect(hx - q, hy - q, hx + q, hy - q + Theme.px(2), fill);
                c.drawText(String.valueOf(t + 1), pts[0] * w + Theme.px(6), pts[1] * h - Theme.px(6), txt);
            }
            int ng = Math.round(st[99]);
            for (int i = 0; i < ng; i++) {
                float gx = st[100 + i * 3] * w, gy = st[101 + i * 3] * h;
                int t = Math.round(st[102 + i * 3]);
                fill.setColor(Theme.alpha(t >= 0 && t < 8 ? TRAJ_COL[t] : f.ink, 0.55f));
                c.drawRect(gx - Theme.px(2.5f), gy - Theme.px(2.5f), gx + Theme.px(2.5f), gy + Theme.px(2.5f), fill);
            }
        }
    }
}
