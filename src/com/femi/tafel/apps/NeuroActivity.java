package com.femi.tafel.apps;

import android.graphics.Canvas;
import android.graphics.Paint;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Meter;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.util.Locale;

/**
 * ns9 neurosonde: it learns what the tap plays onto a 12 x 12 map of sounds (a self-organising map) and plays
 * from wherever you put your finger on it. Map on the left; pages: learn / engines / move / gain.
 */
public class NeuroActivity extends BaseActivity {
    static final int M = Native.NEURO;
    static final String[] ENGINES = { "harmonic", "modal", "fm", "pulsar", "swarm", "scanned", "bowed" };
    static final String[] ENG_SHORT = { "harm", "modal", "fm", "pulsar", "swarm", "scan", "bowed" };
    static final String[] SCALES = { "off", "chromatic", "major", "minor", "dorian", "pentatonic", "minor pent", "whole tone", "hirajoshi", "phrygian", "lydian" };

    Surface map;
    boolean editRoute;

    @Override public int mod() { return M; }
    @Override public String title() { return "neurosonde"; }
    @Override public String[] pages() { return new String[] { "learn", "engines", "move", "gain" }; }

    @Override public void build(Grid g) {
        map = new Surface(this, M, 0);
        map.painter = new MapPainter();
        map.hook = new Surface.TouchHook() {
            public boolean touch(int action, int pid, float x, float y, float p) {
                if (!editRoute) return false;
                if (action == Native.T_DOWN) Native.cmd(M, 2, x, y, 0, 0);
                return true;
            }
        };
        g.add(map, 0, 0, 14, 16);
        addTabs(g, 14, 0, 10, 1);
        switch (page) {
            case 0: buildLearn(g); break;
            case 1: buildEngines(g); break;
            case 2: buildMove(g); break;
            default: buildGain(g); break;
        }
    }

    void buildLearn(Grid g) {
        g.add(new Readout(this), 14, 1, 10, 3);
        g.add(Btn.toggle(this, P("learn")), 14, 4, 5, 1);
        Btn forget = Btn.action(this, "forget", new Runnable() { public void run() { toast("hold to forget everything learned"); } });
        forget.sub = "hold";
        forget.onLong = new Runnable() { public void run() { Native.cmd(M, 1); toast("the map starts over"); } };
        g.add(forget, 19, 4, 5, 1);
        g.add(new Fader(this, P("rate")), 14, 5, 10, 1);
        g.add(new Fader(this, P("gate")), 14, 6, 10, 1);
        g.add(new Fader(this, P("follow")), 14, 7, 10, 1);
        g.add(new Fader(this, P("wander")), 14, 8, 10, 1);
        g.add(new Fader(this, P("glide")), 14, 9, 10, 1);
        TView lab = new TView(this) { @Override protected void onDraw(Canvas c) { leftText(c, "memories · tap to recall, hold to keep the map", 0, getHeight() / 2f, pLabel); } };
        g.add(lab, 14, 11, 10, 1);
        for (int i = 0; i < 4; i++) {
            final int k = i;
            Btn b = Btn.action(this, "m" + (i + 1), new Runnable() { public void run() { Native.cmd(M, 5, k); toast("recalled memory " + (k + 1)); } });
            b.onLong = new Runnable() { public void run() { Native.cmd(M, 4, k); toast("kept the map as memory " + (k + 1)); } };
            g.add(b, 14 + i * 2 + (i > 1 ? 1 : 0), 12, 2, 2);
        }
    }

    void buildEngines(Grid g) {
        g.add(new Seg(this, P("enga"), ENG_SHORT), 14, 1, 10, 2);
        g.add(new Fader(this, P("chara")), 14, 3, 10, 1);
        g.add(Btn.toggle(this, P("layerb")), 14, 4, 10, 1);
        g.add(new Seg(this, P("engb"), ENG_SHORT), 14, 5, 10, 2);
        g.add(new Fader(this, P("charb")), 14, 7, 10, 1);
        g.add(new Fader(this, P("morph")), 14, 8, 10, 1);
        g.add(new Fader(this, P("density")), 14, 9, 10, 1);
        g.add(new Fader(this, P("transpose")), 14, 10, 10, 1);
        g.add(new Fader(this, P("bright")), 14, 11, 10, 1);
        final Param q = P("quantize");
        final Btn qb = new Btn(this, "pitch scale · " + SCALES[Math.round(q.get())]);
        qb.onTap = new Runnable() { public void run() {
            int v = (Math.round(q.get()) + 1) % SCALES.length;
            q.set(v); qb.text = "pitch scale · " + SCALES[v]; qb.invalidate();
        } };
        qb.onLong = new Runnable() { public void run() { q.set(0); qb.text = "pitch scale · off"; qb.invalidate(); } };
        g.add(qb, 14, 12, 10, 2);
        TView about = new TView(this) { @Override protected void onDraw(Canvas c) {
            int a = Math.round(P("enga").get());
            leftText(c, "a: " + ENGINES[a] + " — " + ABOUT[a], 0, getHeight() / 2f, pLabel);
        } @Override public boolean tick() { return true; } };
        g.add(about, 14, 14, 10, 1);
    }

    static final String[] ABOUT = {
        "harmonics + noise bands (ddsp)", "resonant modes struck and stirred", "four operators from the harmonics",
        "pulsarets at the formants", "partials flocking up the spectrum", "a ring of masses read as a wave", "a bowed string with a body" };

    void buildMove(Grid g) {
        g.add(Btn.toggle(this, P("dream")), 14, 1, 10, 1).sub = "walk the paths the input took";
        g.add(new Fader(this, P("temp")), 14, 2, 10, 1);
        g.add(new Fader(this, P("wander")), 14, 3, 10, 1);
        g.add(new Fader(this, P("follow")), 14, 4, 10, 1);
        g.add(new Fader(this, P("glide")), 14, 5, 10, 1);
        g.add(Btn.toggle(this, P("route")), 14, 7, 5, 1);
        final Btn edit = new Btn(this, editRoute ? "adding points" : "add points");
        edit.toggled = editRoute;
        edit.onTap = new Runnable() { public void run() {
            editRoute = !editRoute; edit.toggled = editRoute; edit.text = editRoute ? "adding points" : "add points"; edit.invalidate();
            if (editRoute) toast("tap the map to add route points");
        } };
        g.add(edit, 19, 7, 5, 1);
        g.add(new Fader(this, P("routespd")), 14, 8, 10, 1);
        g.add(Btn.action(this, "clear route", new Runnable() { public void run() { Native.cmd(M, 3); } }), 14, 9, 10, 1);
        TView how = new TView(this) { @Override protected void onDraw(Canvas c) {
            c.drawText("finger on the map — it plays from there", 0, Theme.px(16), pLabel);
            c.drawText("let go — it wanders (temperature) or dreams", 0, Theme.px(34), pLabel);
            c.drawText("follow — it is pulled to where the input is", 0, Theme.px(52), pLabel);
            c.drawText("route — it flies your points in order", 0, Theme.px(70), pLabel);
        } };
        g.add(how, 14, 11, 10, 3);
    }

    void buildGain(Grid g) {
        g.add(new Fader(this, P("gain")), 14, 1, 10, 1);
        g.add(Btn.toggle(this, P("autogain")), 14, 2, 5, 1);
        g.add(Btn.toggle(this, P("match")), 19, 2, 5, 1);
        g.add(new Fader(this, P("mix")), 14, 3, 10, 1);
        g.add(new Fader(this, P("width")), 14, 4, 10, 1);
        g.add(new Fader(this, P("reverb")), 14, 5, 10, 1);
        g.add(new Fader(this, P("size")), 14, 6, 10, 1);
        g.add(new Fader(this, P("ceiling")), 14, 7, 10, 1);
        g.add(Btn.toggle(this, P("soft")), 14, 8, 10, 1);
        final Meter out = new Meter(this, "out");
        out.db = true;
        final Meter gr = new Meter(this, "limiter") { @Override public boolean tick() { set(st[9]); text = String.format(Locale.US, "%.1f db", st[9]); return false; } };
        gr.max = 12;
        final Meter la = new Meter(this, "layer a") { @Override public boolean tick() { text = String.format(Locale.US, "%+.1f db", st[10]); set(Math.max(0, st[10] + 24)); return false; } };
        la.max = 42;
        final Meter lb = new Meter(this, "layer b") { @Override public boolean tick() { text = String.format(Locale.US, "%+.1f db", st[11]); set(Math.max(0, st[11] + 24)); return false; } };
        lb.max = 42;
        g.add(new Meter(this, "out") { { db = true; } @Override public boolean tick() { set(st[8]); return false; } }, 14, 10, 10, 1);
        g.add(gr, 14, 11, 10, 1);
        g.add(la, 14, 12, 10, 1);
        g.add(lb, 14, 13, 10, 1);
    }

    @Override public String[] help() {
        return new String[] {
            "the map — what it has learned: 12 x 12 kinds of sound; neighbours sound alike",
            "finger on the map — play from there (two fingers: from between them)",
            "lighter walls — borders between kinds of sound it tells apart",
            "small squares — how often the input lands there; hollow square — the input now",
            "learn — it learns from what the tap plays (gate: quieter than this is ignored)",
            "follow / wander / dream / route — how it moves when you let go",
            "engines — seven ways to sing the learned sound; two layers with a morph",
            "gain — every engine matched to the learned loudness, then gain, dry/wet, width, nebula, limiter",
            "memories — hold m1..m4 to keep the map, tap to bring it back",
            "best fed something long and varied: open tap → radio, or the mac link",
        };
    }

    class Readout extends TView {
        final Paint big = Theme.text(Theme.cur.ink, 22, true);
        Readout(android.content.Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float f0 = st[7];
            String note = f0 > 0 ? noteName(f0) : "—";
            c.drawText(String.format(Locale.US, "%s · %.0f hz", note, f0), 0, Theme.px(26), big);
            c.drawText(String.format(Locale.US, "learned %d frames · input %.0f db %s", (int) st[5], st[6], st[16] > 0.5f ? "· learning" : "· (below the gate)"), 0, Theme.px(50), pLabel);
            c.drawText(String.format(Locale.US, "distance to the map %.2f · neighbourhood %.1f", st[4], st[17]), 0, Theme.px(70), pLabel);
        }
    }

    static final String[] NN = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
    static String noteName(float hz) {
        int m = Math.round((float) (69 + 12 * Math.log(hz / 440.0) / Math.log(2)));
        return NN[((m % 12) + 12) % 12] + (m / 12 - 1);
    }

    /** the self-organising map: cells shaded by brightness, walls by the u-matrix, hits, the probe, the input */
    class MapPainter implements Surface.Painter {
        final float[] um = new float[144], hits = new float[144], bright = new float[144], route = new float[32];
        final Paint fill = new Paint(), txt = Theme.mono(Theme.cur.dim, 11, false);
        int frame, nRoute;
        float trailX[] = new float[40], trailY[] = new float[40];
        int trailN;

        public void paint(Surface s, Canvas c, float w, float h) {
            Theme.Field f = s.f;
            if (frame++ % 6 == 0) {
                Native.readArray(M, 0, um);
                Native.readArray(M, 1, hits);
                Native.readArray(M, 2, bright);
                nRoute = Native.readArray(M, 4, route) / 2;
            }
            float cw = w / 12f, ch = h / 12f;
            for (int r = 0; r < 12; r++)
                for (int col = 0; col < 12; col++) {
                    int n = r * 12 + col;
                    float wall = Math.min(1, um[n]) * Theme.px(7);
                    fill.setColor(Theme.mix(f.ground, f.accent, 0.12f + 0.6f * bright[n]));
                    c.drawRect(col * cw + wall * 0.5f + 1, r * ch + wall * 0.5f + 1, (col + 1) * cw - wall * 0.5f - 1, (r + 1) * ch - wall * 0.5f - 1, fill);
                    if (hits[n] > 0.02f) {
                        float q = Theme.px(2) + hits[n] * Math.min(cw, ch) * 0.22f;
                        fill.setColor(Theme.alpha(f.ink, 0.35f + 0.6f * hits[n]));
                        float cx = (col + 0.5f) * cw, cy = (r + 0.5f) * ch;
                        c.drawRect(cx - q, cy - q, cx + q, cy + q, fill);
                    }
                }
            // route
            for (int i = 0; i < nRoute; i++) {
                float x = route[2 * i] * w, y = route[2 * i + 1] * h, q = Theme.px(8);
                fill.setColor(Theme.alpha(0xFFFFE15A, 0.9f));
                c.drawRect(x - q, y - q, x + q, y + q, fill);
                c.drawText(String.valueOf(i + 1), x + q + 2, y, txt);
            }
            // the input: a hollow square
            float ix = map(st[2], w), iy = map(st[3], h), q = Theme.px(11);
            Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
            line.setStyle(Paint.Style.STROKE);
            line.setStrokeWidth(Theme.px(2));
            line.setColor(f.ink);
            c.drawRect(ix - q, iy - q, ix + q, iy + q, line);
            // the probe: its trail, then a filled square with a white edge
            float px = map(st[0], w), py = map(st[1], h);
            if (frame % 3 == 0) {
                System.arraycopy(trailX, 0, trailX, 1, 39); System.arraycopy(trailY, 0, trailY, 1, 39);
                trailX[0] = px; trailY[0] = py; trailN = Math.min(40, trailN + 1);
            }
            for (int i = 1; i < trailN; i++) {
                fill.setColor(Theme.alpha(0xFFFFFFFF, 0.5f * (1 - i / 40f)));
                c.drawRect(trailX[i] - 2, trailY[i] - 2, trailX[i] + 2, trailY[i] + 2, fill);
            }
            float on = Math.min(1, st[14]);
            float pq = Theme.px(12 + 6 * on);
            fill.setColor(0xFFFFFFFF);
            c.drawRect(px - pq, py - pq, px + pq, py + pq, fill);
            fill.setColor(f.ink);
            c.drawRect(px - pq + Theme.px(3), py - pq + Theme.px(3), px + pq - Theme.px(3), py + pq - Theme.px(3), fill);
            c.drawText(ENGINES[Math.max(0, Math.min(6, Math.round(st[18])))] + (editRoute ? " · tap to add route points" : ""), Theme.px(8), h - Theme.px(8), txt);
        }

        float map(float v, float size) { return (v * 11f + 0.5f) / 12f * size; }
    }
}
