package com.femi.tafel.apps;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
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
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.util.ArrayList;

/**
 * Balloon Shop (bs2): the user's Balloon Shop multi-effect on the coral faltung field, calm and readable.
 * The balloon idea stays where it helps playing: on the play page every main control is a square that fills with
 * its value; drag it up or down, double-tap to reset, fling it hard for the seven-colour burst.
 *   play     — the balloon squares, the pumps, the caught sounds, the canister, bypass, scale
 *   chain    — the order of the effects (drag rows) and the main feedback
 *   weather  — square tokens for the sky, fade times, the burst, lightning, rainbow, twister, zaps
 *   grains   — the grain controls and the grain shape you draw
 *   store    — the eleven store effects and the gumball machine (stutter)
 *   eq       — the master eq you draw, and the smear's finer controls
 */
public class BalloonActivity extends BaseActivity {
    static final int M = Native.GAME;
    static final int C_POP_DOWN = 1, C_POP_UP = 2, C_CATCH_DOWN = 3, C_CATCH_UP = 4, C_POP_CAUGHT = 5, C_RETUNE = 6, C_BURST = 7,
            C_STRIKE = 8, C_ZAP = 9, C_RAINBOW = 10, C_TWISTER = 11, C_POP_ALL = 12;
    static final String[] SHAPES = { "saw", "rev saw", "bell", "tri", "pulse", "sine", "drawn" };
    static final String[] STORE = { "reverb", "delay", "disto", "waveguide", "resonator", "degrade", "harmonizer", "clipper", "phaser", "detuned", "ring mod" };
    static final String[] SCALES = { "major", "minor", "harmonic minor", "melodic minor", "dorian", "phrygian", "lydian", "mixolydian", "locrian",
        "major pentatonic", "minor pentatonic", "blues", "phrygian dominant", "whole tone", "diminished", "chromatic", "well-tuned piano",
        "raga bhairav", "raga yaman", "raga bhairavi", "raga todi", "raga marwa", "raga kafi", "raga malkauns", "raga bhupali", "maqam rast",
        "maqam bayati", "maqam saba", "slendro", "pelog", "harmonic series 8-16", "bohlen-pierce", "quarter-tone", "19-edo" };
    static final String[] SKY = { "clear", "cloudy", "rain", "storm", "snow", "heatwave", "fog", "windy", "hail storm", "aurora night" };

    @Override public int mod() { return M; }
    @Override public String title() { return "balloon shop"; }
    @Override public String[] pages() { return new String[] { "play", "chain", "weather", "grains", "store", "eq" }; }

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 16, 1);
        g.add(Btn.toggle(this, P("bypass"), "bypass"), 16, 0, 3, 1);
        Btn sc = Btn.action(this, "scale: " + SCALES[Math.round(P("scale").get())], new Runnable() { public void run() { pickScale(); } });
        g.add(sc, 19, 0, 5, 1);
        switch (page) {
            case 1: buildChain(g); break;
            case 2: buildWeather(g); break;
            case 3: buildGrains(g); break;
            case 4: buildStore(g); break;
            case 5: buildEq(g); break;
            default: buildPlay(g); break;
        }
    }

    // ------------------------------------------------------------------------------------ play
    static final String[] PLAY = { "sgmix", "sgsmear", "sgtilt", "psmix", "psshift", "psfb", "grmix", "grsize", "grdensity", "grpos", "rvmix", "rvdecay", "fb", "frozenvol" };
    static final String[] PLAY_LABEL = { "smear", "length", "tilt", "pitch", "shift", "climb", "grains", "size", "density", "position", "reverb", "decay", "feedback", "frozen" };

    void buildPlay(Grid g) {
        g.add(new Squares(this), 0, 1, 18, 11);
        Btn pump = Btn.hold(this, "hold: pump", new Runnable() { public void run() { Native.cmd(M, C_POP_DOWN); } }, new Runnable() { public void run() { Native.cmd(M, C_POP_UP); } });
        pump.sub = "plucks, then a pop";
        g.add(pump, 18, 1, 6, 2);
        Btn catcher = Btn.hold(this, "hold: catch", new Runnable() { public void run() { Native.cmd(M, C_CATCH_DOWN); } }, new Runnable() { public void run() { Native.cmd(M, C_CATCH_UP); } });
        catcher.sub = "a sound into a balloon";
        g.add(catcher, 18, 3, 6, 2);
        Btn burst = Btn.action(this, "burst", new Runnable() { public void run() { Native.cmd(M, C_BURST, 0, 1, 1.6f, 0); } });
        burst.sub = "seven colours";
        g.add(burst, 18, 5, 6, 2);
        g.add(Btn.toggle(this, P("catchsrc"), "catch the plain input"), 18, 7, 6, 1);
        g.add(Btn.toggle(this, P("sfx"), "pop sounds"), 18, 8, 6, 1);
        g.add(Btn.toggle(this, P("helium"), "helium"), 18, 9, 6, 1);
        Fader np = new Fader(this, P("nextpitch"));
        np.labelOverride = "next catch";
        g.add(np, 18, 10, 6, 1);
        g.add(new Caught(this), 0, 12, 18, 4);
        Fader can = new Fader(this, P("canister"));
        can.labelOverride = "caught: fx ← · → out";
        g.add(can, 18, 12, 6, 1);
        g.add(new Fader(this, P("pumpvol")), 18, 13, 6, 1);
        g.add(new Fader(this, P("out")), 18, 14, 6, 1);
        Btn popAll = Btn.action(this, "hold: pop all", new Runnable() { public void run() { toast("hold to pop every caught sound"); } });
        popAll.onLong = new Runnable() { public void run() { Native.cmd(M, C_POP_ALL); } };
        g.add(popAll, 18, 15, 6, 1);
    }

    /** the balloon squares: each fills from the bottom with its value; drag up/down, double-tap resets, fling for the burst */
    class Squares extends TView {
        final Param[] ps = new Param[PLAY.length];
        int held = -1; float startN, downY, lastY, vy; long lastT, lastTap; int lastTapI = -1; boolean moved;
        final Paint big = Theme.mono(f.ink, 13, true);
        Squares(Context c) { super(c); for (int i = 0; i < PLAY.length; i++) ps[i] = P(PLAY[i]); }
        @Override public boolean tick() { return true; }
        int cols() { return 7; }
        float cw() { return getWidth() / (float) cols(); }
        float rh() { return getHeight() / 2f; }
        @Override protected void onDraw(Canvas c) {
            float cw = cw(), rh = rh();
            float side = Math.min(cw - Theme.px(18), rh - Theme.px(48));
            for (int i = 0; i < ps.length; i++) {
                float cx = (i % cols()) * cw + cw / 2, top = (i / cols()) * rh + Theme.px(8);
                float l = cx - side / 2, t = top, r = cx + side / 2, b = top + side;
                Param p = ps[i];
                float n = p.curve == Param.BOOL ? (p.on() ? 1 : 0) : p.norm();
                zone(c, l, t, r, b, i == held);
                // fill from the bottom; bipolar values fill from the middle
                boolean bip = p.min < 0 && p.max > 0;
                float z = bip ? b - (b - t) * p.toNorm(0) : b, y = b - (b - t) * n;
                pFill.setColor(Theme.alpha(accent, i == held ? 1f : 0.9f));
                c.drawRect(l, Math.min(y, z), r, Math.max(y, z), pFill);
                pFill.setColor(f.edge);
                c.drawRect(l, y - Theme.px(1), r, y + Theme.px(1), pFill);
                pLine.setColor(f.rule35);
                c.drawRect(l, t, r, b, pLine);
                centerText(c, PLAY_LABEL[i], cx, b + Theme.px(14), pLabel);
                centerText(c, fit(p.format(p.get()), big, cw - 4), cx, b + Theme.px(32), big);
            }
        }
        int at(float x, float y) {
            int col = (int) (x / cw()), row = (int) (y / rh());
            int i = row * cols() + col;
            return col >= 0 && col < cols() && row >= 0 && row < 2 && i < ps.length ? i : -1;
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    held = at(e.getX(), e.getY());
                    if (held < 0) return true;
                    startN = ps[held].norm(); downY = lastY = e.getY(); lastT = e.getEventTime(); vy = 0; moved = false;
                    invalidate();
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (held < 0) return true;
                    float dt = Math.max(1, e.getEventTime() - lastT) / 1000f;
                    vy = 0.6f * vy + 0.4f * (e.getY() - lastY) / dt;
                    lastY = e.getY(); lastT = e.getEventTime();
                    if (Math.abs(e.getY() - downY) > Theme.px(8)) moved = true;
                    if (moved) ps[held].setNorm(startN + (downY - e.getY()) / (rh() * 0.9f));
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    if (held >= 0) {
                        long now = e.getEventTime();
                        if (Math.abs(vy) > Theme.px(2600)) {
                            // flung: the burst, from where the square sits; the value goes back to where it was
                            ps[held].setNorm(startN);
                            float pan = ((held % cols()) + 0.5f) / cols() * 2 - 1;
                            Native.cmd(M, C_BURST, pan, Math.min(1.5f, Math.abs(vy) / Theme.px(3200)), 1.0f, 0);
                        } else if (!moved) {
                            if (lastTapI == held && now - lastTap < 320) { ps[held].reset(); lastTapI = -1; }
                            else { lastTapI = held; lastTap = now; }
                        }
                    }
                    held = -1;
                    invalidate();
                    return true;
            }
            return true;
        }
    }

    /** the six caught sounds: a square each, filled with its level; tap to retune, hold to pop */
    class Caught extends TView {
        int down = -1; long downAt; boolean longDone;
        Caught(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = w / 6f;
            leftText(c, "caught sounds · " + (int) st[18] + " of 6 · tap to retune · hold to pop", 0, Theme.px(10), pLabel);
            for (int i = 0; i < 6; i++) {
                float mode = st[50 + i], lvl = st[19 + i];
                float l = i * cw + Theme.px(4), t = Theme.px(24), r = (i + 1) * cw - Theme.px(4), b = h - Theme.px(4);
                zone(c, l, t, r, b, i == down);
                if (mode == 0) { centerText(c, "·", (l + r) / 2, (t + b) / 2, pLabel); continue; }
                float fill = mode == 1 ? st[56 + i] : Math.min(1, 0.25f + lvl * 2);
                pFill.setColor(Theme.alpha(accent, mode == 3 ? 0.4f : 0.9f));
                c.drawRect(l, b - (b - t) * fill, r, b, pFill);
                float sm = st[25 + i];
                centerText(c, (sm >= 0 ? "+" : "") + Math.round(sm) + " st", (l + r) / 2, (t + b) / 2 - Theme.px(8), pValue);
                centerText(c, mode == 1 ? "catching" : "frozen", (l + r) / 2, (t + b) / 2 + Theme.px(12), pLabel);
            }
        }
        final Runnable pop = new Runnable() { public void run() { if (down >= 0) { Native.cmd(M, C_POP_CAUGHT, down); longDone = true; invalidate(); } } };
        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    down = Math.max(0, Math.min(5, (int) (e.getX() / (getWidth() / 6f))));
                    longDone = false;
                    if (st[50 + down] == 0) { down = -1; return true; }
                    postDelayed(pop, 600);
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    removeCallbacks(pop);
                    if (down >= 0 && !longDone) pitchDialog(down);
                    down = -1;
                    invalidate();
                    return true;
            }
            return true;
        }
    }

    // ------------------------------------------------------------------------------------ chain
    void buildChain(Grid g) {
        g.add(new OrderView(this), 0, 1, 12, 15);
        g.add(new Fader(this, P("sgmix")), 12, 1, 12, 1);
        g.add(new Fader(this, P("sgsmear")), 12, 2, 12, 1);
        g.add(Btn.toggle(this, P("sgfreeze"), "spectral freeze"), 12, 3, 12, 1);
        g.add(new Fader(this, P("psmix")), 12, 5, 12, 1);
        g.add(new Fader(this, P("psshift")), 12, 6, 12, 1);
        g.add(new Fader(this, P("psfb")), 12, 7, 12, 1);
        g.add(new Fader(this, P("rvmix")), 12, 9, 12, 1);
        g.add(new Fader(this, P("rvdecay")), 12, 10, 12, 1);
        g.add(new Fader(this, P("fb")), 12, 12, 12, 1);
        g.add(Btn.toggle(this, P("stut_on"), "gumball machine (stutter)"), 12, 14, 12, 1);
    }

    static final String[] CORE = { "smear", "pitch", "grains", "reverb", "gumball machine" };

    /** the order: the shelf as rows, top to bottom; drag a row to move it */
    class OrderView extends TView {
        int[] order = new int[16];
        int dragK = -1; float dragY, dragOff;
        OrderView(Context c) { super(c); read(); }
        void read() { for (int k = 0; k < 16; k++) order[k] = Math.round(P("ord" + k).get()); }
        boolean present(int s) { return s < 4 || (s == 4 ? P("stut_on").on() : P("st" + (s - 5) + "_own").on()); }
        String name(int s) { return s < 5 ? CORE[s] : STORE[s - 5]; }
        ArrayList<Integer> shown() { ArrayList<Integer> l = new ArrayList<Integer>(); for (int k = 0; k < 16; k++) if (present(order[k])) l.add(order[k]); return l; }
        float rowH() { return Math.min(Theme.px(46), (getHeight() - Theme.px(30)) / Math.max(5, shown().size())); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth();
            leftText(c, "the sound goes through these from top to bottom · drag one to move it", 0, Theme.px(10), pLabel);
            ArrayList<Integer> l = shown();
            float rh = rowH(), top = Theme.px(26);
            for (int i = 0; i < l.size(); i++) if (i != dragK) row(c, l.get(i), top + i * rh, rh, w, i);
            if (dragK >= 0 && dragK < l.size()) row(c, l.get(dragK), dragY - dragOff, rh, w, dragK);
        }
        void row(Canvas c, int s, float y, float rh, float w, int i) {
            zone(c, Theme.px(36), y + 2, w, y + rh - 2, i == dragK);
            pFill.setColor(accent);
            c.drawRect(Theme.px(36), y + 2, Theme.px(42), y + rh - 2, pFill);
            leftText(c, String.valueOf(i + 1), Theme.px(8), y + rh / 2, pValue);
            leftText(c, name(s), Theme.px(54), y + rh / 2, pValue);
            rightText(c, "drag", w - Theme.px(10), y + rh / 2, pLabel);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float y = e.getY(), rh = rowH(), top = Theme.px(26);
            ArrayList<Integer> l = shown();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    dragK = (int) ((y - top) / rh);
                    if (dragK < 0 || dragK >= l.size()) dragK = -1;
                    dragY = y; dragOff = y - (top + Math.max(0, dragK) * rh);
                    invalidate();
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (dragK < 0) return true;
                    dragY = y;
                    int to = Math.max(0, Math.min(l.size() - 1, (int) ((y - top) / rh)));
                    if (to != dragK) { Integer s = l.remove(dragK); l.add(to, s); write(l); dragK = to; }
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    dragK = -1;
                    invalidate();
                    return true;
            }
            return true;
        }
        void write(ArrayList<Integer> l) {
            int k = 0; boolean[] used = new boolean[16]; int[] n = new int[16];
            for (int s : l) { n[k++] = s; used[s] = true; }
            for (int j = 0; j < 16; j++) if (!used[order[j]]) n[k++] = order[j];
            order = n;
            for (int j = 0; j < 16; j++) P("ord" + j).set(order[j]);
        }
    }

    // ------------------------------------------------------------------------------------ weather
    static final String[] WEATHER = { "clouds", "rain", "snow", "heat", "fog", "wind", "hail", "aurora", "twister", "helium", "autoweather" };
    static final String[] WEATHER_LABEL = { "cloudy", "rain", "snow", "heatwave", "fog", "wind", "hail", "aurora", "twister", "helium", "auto" };

    void buildWeather(Grid g) {
        for (int i = 0; i < WEATHER.length; i++) {
            final String w = WEATHER[i];
            final int si = i;
            Btn b = new Btn(this, WEATHER_LABEL[i]) {
                @Override public boolean tick() { super.tick(); return true; }
                @Override protected void onDraw(Canvas c) {
                    super.onDraw(c);
                    float a = amount(si);
                    if (a > 0.01f) { pFill.setColor(f.edge); c.drawRect(Theme.px(6), getHeight() - Theme.px(8), Theme.px(6) + (getWidth() - Theme.px(12)) * Math.min(1, a), getHeight() - Theme.px(5), pFill); }
                }
            };
            b.param = P(w);
            b.onTap = new Runnable() { public void run() { exclusive(w); } };
            g.add(b, (i % 6) * 4, 1 + (i / 6) * 2, 4, 2);
        }
        TView skyName = new TView(this) {
            @Override public boolean tick() { return true; }
            @Override protected void onDraw(Canvas c) {
                String s = P("autoweather").on() ? "the sky: " + SKY[Math.max(0, Math.min(9, Math.round(st[36])))] : "auto weather off";
                leftText(c, s, Theme.px(4), getHeight() / 2f, pValue);
            }
        };
        g.add(skyName, 20, 3, 4, 2);
        String[] fades = { "snowin", "snowout", "heatin", "heatout" }, fl = { "snow in", "snow out", "heat in", "heat out" };
        for (int i = 0; i < 4; i++) { Fader fd = new Fader(this, P(fades[i])); fd.labelOverride = fl[i]; g.add(fd, (i % 2) * 12, 6 + i / 2, 12, 1); }
        g.add(Btn.action(this, "lightning", new Runnable() { public void run() { Native.cmd(M, C_STRIKE); } }), 0, 9, 4, 2);
        g.add(Btn.action(this, "rainbow", new Runnable() { public void run() { Native.cmd(M, C_RAINBOW); } }), 4, 9, 4, 2);
        g.add(Btn.action(this, "twister", new Runnable() { public void run() { Native.cmd(M, C_TWISTER); } }), 8, 9, 4, 2);
        g.add(Btn.action(this, "burst", new Runnable() { public void run() { Native.cmd(M, C_BURST, 0, 1, 1.6f, 0); } }), 12, 9, 4, 2);
        g.add(Btn.action(this, "zap", new Runnable() { public void run() { Native.cmd(M, C_ZAP); } }), 16, 9, 4, 2);
        g.add(Btn.toggle(this, P("zaps"), "zaps now and then"), 20, 9, 4, 2);
        g.add(new Fader(this, P("rbvol")), 0, 12, 12, 1);
        g.add(new Fader(this, P("rblen")), 12, 12, 12, 1);
        g.add(Btn.toggle(this, P("rbhit"), "burst on a hit"), 0, 13, 12, 1);
        g.add(Btn.toggle(this, P("rbrain"), "burst after a storm"), 12, 13, 12, 1);
        TView notes = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                c.drawText("rain + cloudy = a storm (lightning lends a store effect) · snow and heat never together · wind blows fog away", 0, Theme.px(14), pLabel);
                c.drawText("after 20 s of rain under a clear sky: a rainbow, the sound in seven bands", 0, Theme.px(32), pLabel);
            }
        };
        g.add(notes, 0, 14, 24, 2);
    }

    float amount(int i) {
        switch (i) {
            case 0: return st[4]; case 1: return st[2]; case 2: return st[6]; case 3: return st[7]; case 4: return st[8];
            case 5: return Math.abs(st[9]); case 6: return Math.min(1, st[11] / 3f); case 7: return st[12]; case 8: return st[10]; case 9: return st[3];
            default: return 0;
        }
    }

    void exclusive(String w) {
        if (w.equals("snow") && P("snow").on()) P("heat").set(0);
        if (w.equals("heat") && P("heat").on()) P("snow").set(0);
        if (w.equals("wind") && P("wind").on()) P("fog").set(0);
        if (w.equals("fog") && P("fog").on()) P("wind").set(0);
    }

    // ------------------------------------------------------------------------------------ grains
    void buildGrains(Grid g) {
        String[] ps = { "grmix", "grsize", "grdensity", "grpan", "grrev", "grpos", "grposrand", "grfade" };
        for (int i = 0; i < ps.length; i++) g.add(new Fader(this, P(ps[i])), (i % 2) * 6, 1 + i / 2, 6, 1);
        Seg shape = new Seg(this, P("grshape"), SHAPES);
        g.add(shape, 0, 6, 12, 2);
        Seg oct = new Seg(this, P("groct"), "-2", "-1", "0", "+1", "+2");
        g.add(oct, 0, 8, 6, 2);
        g.add(Btn.toggle(this, P("grrandoct"), "random octave"), 6, 8, 6, 1);
        g.add(Btn.toggle(this, P("grfreeze"), "freeze the grains"), 6, 9, 6, 1);
        g.add(new Board(this, "ck", "the grain shape: draw one grain's life, start to end, loud at the top", false), 12, 1, 12, 13);
        g.add(Btn.action(this, "sine", new Runnable() { public void run() { chalk(0); } }), 12, 14, 3, 2);
        g.add(Btn.action(this, "saw", new Runnable() { public void run() { chalk(1); } }), 15, 14, 3, 2);
        g.add(Btn.action(this, "pulse", new Runnable() { public void run() { chalk(2); } }), 18, 14, 3, 2);
        g.add(Btn.action(this, "smooth", new Runnable() { public void run() { smooth("ck"); } }), 21, 14, 3, 2);
    }

    void chalk(int kind) {
        for (int i = 0; i < 24; i++) {
            float t = i / 23f, v;
            switch (kind) {
                case 1: v = t < 0.85f ? t / 0.85f : 0.5f * (1 + (float) Math.cos(Math.PI * (t - 0.85f) / 0.15f)); break;
                case 2: v = (t > 0.08f && t < 0.92f) ? 1 : 0; break;
                default: v = (float) Math.sin(Math.PI * t);
            }
            P("ck" + i).set(v);
        }
        P("grshape").set(6);
    }

    // ------------------------------------------------------------------------------------ store
    void buildStore(Grid g) {
        String[] heads = { "effect", "control 1", "control 2", "level", "width" };
        int[] hc = { 0, 6, 11, 16, 20 };
        for (int k = 0; k < heads.length; k++) {
            final String h = heads[k];
            g.add(new TView(this) { @Override protected void onDraw(Canvas c) { leftText(c, h, Theme.px(2), getHeight() * 0.6f, pLabel); } }, hc[k], 1, 4, 1);
        }
        for (int e = 0; e < 11; e++) {
            String p = "st" + e + "_";
            int r = 2 + e;
            g.add(Btn.toggle(this, P(p + "own"), STORE[e]), 0, r, 6, 1);
            Fader c1 = new Fader(this, P(p + "c1")); c1.labelOverride = P(p + "c1").label.replace(STORE[e] + " ", "");
            Fader c2 = new Fader(this, P(p + "c2")); c2.labelOverride = P(p + "c2").label.replace(STORE[e] + " ", "");
            g.add(c1, 6, r, 5, 1);
            g.add(c2, 11, r, 5, 1);
            Fader lv = new Fader(this, P(p + "lvl")); lv.labelOverride = "";
            Fader wd = new Fader(this, P(p + "wid")); wd.labelOverride = "";
            g.add(lv, 16, r, 4, 1);
            g.add(wd, 20, r, 4, 1);
        }
        g.add(Btn.toggle(this, P("stut_on"), "gumball machine"), 0, 13, 6, 1);
        g.add(new Fader(this, P("stutter")), 6, 13, 5, 1);
        g.add(new Fader(this, P("bounce")), 11, 13, 5, 1);
        g.add(new Fader(this, P("cutup")), 16, 13, 4, 1);
        g.add(new Fader(this, P("sway")), 20, 13, 4, 1);
        Btn back = Btn.action(this, "hold: give everything back", new Runnable() { public void run() { toast("hold to give back every effect"); } });
        back.onLong = new Runnable() { public void run() { for (int e = 0; e < 11; e++) P("st" + e + "_own").set(0); P("stut_on").set(0); } };
        g.add(back, 0, 14, 8, 2);
        TView lent = new TView(this) {
            @Override public boolean tick() { return true; }
            @Override protected void onDraw(Canvas c) {
                int l = Math.round(st[38]);
                leftText(c, l >= 0 && l < 11 ? "the lightning lent you the " + STORE[l] + " for a while · tick it to keep it" : "in a storm, lightning lends you an effect now and then", 0, getHeight() / 2f, pLabel);
            }
        };
        g.add(lent, 8, 14, 16, 2);
    }

    // ------------------------------------------------------------------------------------ eq
    void buildEq(Grid g) {
        g.add(new Board(this, "eq", "master eq: above the middle line boosts, below cuts (±24 db), lows on the left", true), 0, 1, 16, 13);
        String[] names = { "flat", "smile", "air", "warm", "radio", "smooth" };
        for (int i = 0; i < names.length; i++) { final int k = i; g.add(Btn.action(this, names[i], new Runnable() { public void run() { eq(k); } }), i * 16 / 6, 14, 16 / 6 + (i == 5 ? 1 : 0), 2); }
        String[] ps = { "sgtilt", "sgattack", "sgcut", "sgknee", "sgblur", "sgscatter" };
        for (int i = 0; i < ps.length; i++) g.add(new Fader(this, P(ps[i])), 16, 1 + i, 8, 1);
        g.add(Btn.toggle(this, P("sfxinto"), "pops through the effects"), 16, 8, 8, 1);
        g.add(Btn.toggle(this, P("autoweather"), "auto weather"), 16, 9, 8, 1);
    }

    void eq(int kind) {
        if (kind == 5) { smooth("eq"); return; }
        for (int i = 0; i < 24; i++) {
            float t = i / 23f, v;
            switch (kind) {
                case 1: v = 0.5f + 0.12f * (float) Math.cos(2 * Math.PI * t); break;
                case 2: v = 0.5f + (t > 0.6f ? 0.18f * (t - 0.6f) / 0.4f : 0); break;
                case 3: v = 0.5f + 0.1f * (1 - t) - (t > 0.75f ? 0.1f * (t - 0.75f) / 0.25f : 0); break;
                case 4: v = 0.58f - 0.48f * Math.abs(t - 0.55f); break;
                default: v = 0.5f;
            }
            P("eq" + i).set(Math.max(0, Math.min(1, v)));
        }
    }

    void smooth(String pre) {
        float[] v = new float[24];
        for (int i = 0; i < 24; i++) v[i] = P(pre + i).get();
        for (int i = 0; i < 24; i++) P(pre + i).set((v[Math.max(0, i - 1)] + 2 * v[i] + v[Math.min(23, i + 1)]) / 4f);
    }

    /** a board you draw on: 24 square-topped bars, drag across with one or more fingers */
    class Board extends TView {
        final String pre, text; final boolean centred;
        Board(Context c, String pre, String text, boolean centred) { super(c); this.pre = pre; this.text = text; this.centred = centred; }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), top = Theme.px(22);
            leftText(c, fit(text, pLabel, w), 0, Theme.px(10), pLabel);
            zone(c, 0, top, w, h, false);
            float mid = top + (h - top) / 2, bw = w / 24f;
            if (centred) { pFill.setColor(f.rule35); c.drawRect(0, mid, w, mid + 1, pFill); }
            for (int i = 0; i < 24; i++) {
                float v = P(pre + i).get(), y = top + (h - top) * (1 - v);
                pFill.setColor(accent);
                if (centred) c.drawRect(i * bw + 2, Math.min(y, mid), (i + 1) * bw - 2, Math.max(y, mid) + 1, pFill);
                else c.drawRect(i * bw + 2, y, (i + 1) * bw - 2, h, pFill);
                pFill.setColor(f.edge);
                c.drawRect(i * bw + 2, y - Theme.px(1), (i + 1) * bw - 2, y + Theme.px(1), pFill);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            getParent().requestDisallowInterceptTouchEvent(true);
            float top = Theme.px(22), h = getHeight();
            for (int k = 0; k < e.getPointerCount(); k++) {
                int i = Math.max(0, Math.min(23, (int) (e.getX(k) / (getWidth() / 24f))));
                P(pre + i).set(Math.max(0, Math.min(1, 1 - (e.getY(k) - top) / (h - top))));
            }
            if (!centred && e.getActionMasked() == MotionEvent.ACTION_DOWN) P("grshape").set(6);
            invalidate();
            return true;
        }
    }

    // ------------------------------------------------------------------------------------ dialogs
    void pickScale() {
        new AlertDialog.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("the scale (the pitch shifter, plucks and store pitches follow it)")
            .setItems(SCALES, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) { P("scale").set(w); rebuild(); } }).show();
    }

    void pitchDialog(final int caught) {
        final String[] items = new String[25];
        for (int i = 0; i < 25; i++) { int v = i - 12; items[i] = (v > 0 ? "+" : "") + v + " semitones"; }
        new AlertDialog.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("retune this caught sound")
            .setItems(items, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                Native.event(M, Native.EV_CMD, C_RETUNE, 0, 0, caught, w - 12, 0, 0);
            } }).show();
    }

    @Override public String[] help() {
        if (page == 1) return new String[] { "drag a row — the order the sound goes through the effects", "the faders — each effect's mix and its main controls", "gumball machine — the stutter: rolls, flams, bounces, cut-ups in time" };
        if (page == 2) return new String[] { "tap a square — that weather comes in (and goes) slowly; the line shows how much", "fade times — how long snow and heat take", "lightning / rainbow / twister / burst / zap — one now" };
        if (page == 3) return new String[] { "the faders — size, density, spread, reverse, where in the last 4 s", "shape — the grain's envelope; draw your own on the board", "freeze — hold the grains on what they have now" };
        if (page == 4) return new String[] { "tick an effect — it joins the chain (move it on the chain page)", "level / width — how loud and how wide it adds itself", "gumball machine — the stutter" };
        if (page == 5) return new String[] { "draw the eq — up boosts, down cuts, lows on the left", "presets — quick curves to start from", "the smear's finer controls on the right" };
        return new String[] {
            "drag a square up or down — turn that control (the fill shows the value)",
            "double-tap a square — back to how it started",
            "fling a square hard — the seven-colour burst",
            "hold the pump — plucks on the scale, then a pop",
            "hold catch — catches a sound; it floats on as frozen grains",
            "caught sounds — tap one to retune, hold to pop",
            "canister — caught sounds back through the effects (left) or straight out (right)",
        };
    }
}
