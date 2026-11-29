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
 * Balloon Shop (bs2): the user's Balloon Shop multi-effect, played as balloons on glass.
 * Every balloon is a control and how full it is shows its value. Balloons are squares on straight strings.
 *   shop      — the room: drag balloons, hold one to blow it up (a 2nd finger anywhere lets air out), spread two
 *               fingers on it, double-tap to reset, fling hard for the seven-colour burst. The pop pump, the catch
 *               pump, the caught sounds and the canister along the bottom; the weather row on top.
 *   store     — buy effects (they join the shelf with four balloons each) and the gumball machine (the stutter)
 *   order     — drag the effects into the order the sound goes through them
 *   weather   — the whole sky, the fade times, auto weather, lightning, the burst and surprise zaps
 *   chalk     — draw the grain shape and the master eq
 *   gumballs  — every control again as a fader, for when you'd rather not chase a balloon
 */
public class BalloonActivity extends BaseActivity {
    static final int M = Native.GAME;
    static final int C_POP_DOWN = 1, C_POP_UP = 2, C_CATCH_DOWN = 3, C_CATCH_UP = 4, C_POP_CAUGHT = 5, C_RETUNE = 6, C_BURST = 7,
            C_STRIKE = 8, C_ZAP = 9, C_RAINBOW = 10, C_TWISTER = 11, C_POP_ALL = 12;
    static final String[] SHAPES = { "saw", "rev saw", "bell", "triangle", "pulse", "sine", "chalk" };
    static final String[] STORE = { "reverb", "delay", "disto", "waveguide", "resonator", "degrade", "harmonizer", "clipper", "phaser", "detuned", "ring mod" };
    static final String[] SCALES = { "major", "minor", "harmonic minor", "melodic minor", "dorian", "phrygian", "lydian", "mixolydian", "locrian",
        "major pentatonic", "minor pentatonic", "blues", "phrygian dominant", "whole tone", "diminished", "chromatic", "well-tuned piano",
        "raga bhairav", "raga yaman", "raga bhairavi", "raga todi", "raga marwa", "raga kafi", "raga malkauns", "raga bhupali", "maqam rast",
        "maqam bayati", "maqam saba", "slendro", "pelog", "harmonic series 8-16", "bohlen-pierce", "quarter-tone", "19-edo" };
    static final String[] SKY = { "clear", "cloudy", "rain", "storm", "snow", "heatwave", "fog", "windy", "hail storm", "aurora night" };

    // balloon colours (pale, so ink reads on them, on the coral field)
    static final int BLUE = 0xFF8EC3E6, PINK = 0xFFE9A0A8, MINT = 0xFFB9DCBF, LILAC = 0xFFCFC0EA, TEAL = 0xFF7FD3C8, ORANGE = 0xFFF6C590, YELLOW = 0xFFFFE15A, WHITE = 0xFFF6F6F0;

    @Override public int mod() { return M; }
    @Override public String title() { return "balloon shop"; }
    @Override public String[] pages() { return new String[] { "shop", "store", "order", "weather", "chalk", "gumballs" }; }

    /** the shop's own colours (its Mac palette), not a faltung field */
    static final Theme.Field SHOP = new Theme.Field("balloon shop", 0xFF1C2638, 0xFFE79AB9);

    @Override public void build(Grid g) {
        Theme.cur = SHOP;
        g.setBackgroundColor(SHOP.ground);
        addTabs(g, 0, 0, 14, 1);
        if (page == 0) { buildShop(g); return; } // the room has its own burst, bypass and scale card
        Btn burst = Btn.action(this, "burst", new Runnable() { public void run() { Native.cmd(M, C_BURST, 0, 1, 1.6f, 0); } });
        g.add(burst, 14, 0, 3, 1);
        Btn byp = Btn.toggle(this, P("bypass"), "bypass");
        g.add(byp, 17, 0, 3, 1);
        g.add(Btn.action(this, "scale: " + SCALES[Math.round(P("scale").get())], new Runnable() { public void run() { pickScale(); } }), 20, 0, 4, 1);
        switch (page) {
            case 0: buildShop(g); break;
            case 1: buildStore(g); break;
            case 2: g.add(new OrderView(this), 0, 1, 24, 15); break;
            case 3: buildWeather(g); break;
            case 4: buildChalk(g); break;
            default: g.add(new GumballView(this), 0, 1, 24, 15); break;
        }
    }

    void pickScale() {
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("the scale (the pitch shifter, plucks and store pitches follow it)")
            .setItems(SCALES, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) { P("scale").set(w); rebuild(); } }).show();
    }

    // ------------------------------------------------------------------------------------ the shop
    static final String[] WEATHER = { "clouds", "rain", "snow", "heat", "fog", "wind", "hail", "aurora", "twister", "helium", "autoweather" };
    static final String[] WEATHER_LABEL = { "cloudy", "rain", "snow", "heat", "fog", "wind", "hail", "aurora", "twister", "helium", "auto" };
    BalloonScene scene;

    void buildShop(Grid g) {
        scene = new BalloonScene(this, this, st);
        g.add(scene, 0, 1, 24, 15);
    }

    /** snow and the heatwave never come together; wind blows the fog away */
    void exclusive(String w) {
        if (w.equals("snow") && P("snow").on()) P("heat").set(0);
        if (w.equals("heat") && P("heat").on()) P("snow").set(0);
        if (w.equals("wind") && P("wind").on()) P("fog").set(0);
        if (w.equals("fog") && P("fog").on()) P("wind").set(0);
    }

    void toggleWeather(String w) {
        Param p = P(w);
        p.set(p.on() ? 0 : 1);
        exclusive(w);
    }

    void goPage(int i) { page = i; rebuild(); }
    void showHelp() { if (bar.onHelp != null) bar.onHelp.run(); }
    void resetShop() {
        // back to normal: every control as it started (caught sounds stay)
        for (Param q : Param.all(M)) if (!q.name.equals("nextpitch")) q.reset();
        toast("reset");
    }
    void pickScaleDialog() { pickScale(); }
    void pickNextPitch() { pitchDialog(-1); }
    void retuneCaught(int i) { pitchDialog(i); }

    void pitchDialog(final int caught) {
        final String[] items = new String[25];
        for (int i = 0; i < 25; i++) items[i] = BalloonScene.semis(i - 12) + " semitones";
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle(caught < 0 ? "the next caught sound's pitch" : "retune this balloon")
            .setItems(items, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                if (caught < 0) P("nextpitch").set(w - 12);
                else Native.event(M, Native.EV_CMD, C_RETUNE, 0, 0, caught, w - 12, 0, 0);
            } }).show();
    }

    // ------------------------------------------------------------------------------------ the store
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
                leftText(c, l >= 0 && l < 11 ? "the lightning lent you the " + STORE[l] + " for a while — buy it to keep it" : "in a storm, lightning lends you an effect now and then", 0, getHeight() / 2f, pLabel);
            }
        };
        g.add(lent, 8, 14, 16, 2);
    }

    // ------------------------------------------------------------------------------------ the order
    static final String[] CORE = { "smear", "pitch", "grains", "reverb", "gumball machine" };

    class OrderView extends TView {
        int[] order = new int[16];
        int dragK = -1; float dragY, dragOff;
        final Paint t = Theme.text(0xFF1D1C15, 16, true);
        OrderView(Context c) { super(c); read(); }
        void read() { for (int k = 0; k < 16; k++) order[k] = Math.round(P("ord" + k).get()); }
        boolean present(int slot) {
            if (slot < 4) return true;
            if (slot == 4) return P("stut_on").on();
            return P("st" + (slot - 5) + "_own").on();
        }
        String name(int slot) { return slot < 5 ? CORE[slot] : STORE[slot - 5]; }
        int color(int slot) { return slot == 0 ? BLUE : slot == 1 ? PINK : slot == 2 ? MINT : slot == 3 ? LILAC : slot == 4 ? ORANGE : YELLOW; }
        ArrayList<Integer> shown() { ArrayList<Integer> l = new ArrayList<Integer>(); for (int k = 0; k < 16; k++) if (present(order[k])) l.add(order[k]); return l; }
        float rowH() { return Math.min(Theme.px(48), (getHeight() - Theme.px(40)) / Math.max(5, shown().size())); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth();
            leftText(c, "your sound goes through the shelf from top to bottom · drag an effect to move it", 0, Theme.px(14), pLabel);
            ArrayList<Integer> l = shown();
            float rh = rowH(), top = Theme.px(32);
            for (int i = 0; i < l.size(); i++) {
                int slot = l.get(i);
                float y = top + i * rh;
                if (i == dragK) continue;
                drawRow(c, slot, y, rh, w, i);
            }
            if (dragK >= 0 && dragK < l.size()) drawRow(c, l.get(dragK), dragY - dragOff, rh, w, dragK);
        }
        void drawRow(Canvas c, int slot, float y, float rh, float w, int i) {
            pFill.setColor(color(slot));
            c.drawRect(Theme.px(40), y + 3, w * 0.6f, y + rh - 3, pFill);
            pLine.setColor(f.ink);
            c.drawRect(Theme.px(40), y + 3, w * 0.6f, y + rh - 3, pLine);
            leftText(c, (i + 1) + "", 0, y + rh / 2, pValue);
            leftText(c, name(slot), Theme.px(54), y + rh / 2, t);
            rightText(c, "≡", w * 0.6f - Theme.px(12), y + rh / 2, t);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float y = e.getY();
            float rh = rowH(), top = Theme.px(32);
            ArrayList<Integer> l = shown();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    dragK = (int) ((y - top) / rh);
                    if (dragK < 0 || dragK >= l.size()) dragK = -1;
                    dragY = y; dragOff = y - (top + dragK * rh);
                    invalidate();
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (dragK < 0) return true;
                    dragY = y;
                    int to = Math.max(0, Math.min(l.size() - 1, (int) ((y - top) / rh)));
                    if (to != dragK) {
                        Integer s = l.remove(dragK);
                        l.add(to, s);
                        write(l);
                        dragK = to;
                    }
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
        /** the shown slots in their new order first, then every other slot in its old order */
        void write(ArrayList<Integer> l) {
            int k = 0;
            boolean[] used = new boolean[16];
            int[] n = new int[16];
            for (int s : l) { n[k++] = s; used[s] = true; }
            for (int j = 0; j < 16; j++) if (!used[order[j]]) n[k++] = order[j];
            order = n;
            for (int j = 0; j < 16; j++) P("ord" + j).set(order[j]);
        }
    }

    // ------------------------------------------------------------------------------------ the weather
    void buildWeather(Grid g) {
        for (int i = 0; i < WEATHER.length; i++) {
            final String w = WEATHER[i];
            final int si = i;
            Btn b = new Btn(this, WEATHER_LABEL[i]) {
                @Override public boolean tick() { super.tick(); return true; }
                @Override protected void onDraw(Canvas c) {
                    super.onDraw(c);
                    float a = amount(si);
                    if (a > 0.01f) { pFill.setColor(Theme.alpha(f.edge, 0.9f)); c.drawRect(Theme.px(6), getHeight() - Theme.px(8), Theme.px(6) + (getWidth() - Theme.px(12)) * Math.min(1, a), getHeight() - Theme.px(4), pFill); }
                }
            };
            b.param = P(w);
            b.onTap = new Runnable() { public void run() { exclusive(w); } };
            g.add(b, (i % 6) * 4, 1 + (i / 6) * 2, 4, 2);
        }
        TView skyName = new TView(this) {
            @Override public boolean tick() { return true; }
            @Override protected void onDraw(Canvas c) {
                String s = P("autoweather").on() ? "the sky: " + SKY[Math.max(0, Math.min(9, Math.round(st[36])))] : "auto weather is off";
                leftText(c, s, Theme.px(4), getHeight() / 2f, pValue);
            }
        };
        g.add(skyName, 20, 3, 4, 2);
        String[] fades = { "snowin", "snowout", "heatin", "heatout" }, fl = { "snow in", "snow out", "heat in", "heat out" };
        for (int i = 0; i < 4; i++) { Fader fd = new Fader(this, P(fades[i])); fd.labelOverride = fl[i]; g.add(fd, i * 6, 5, 6, 1); }
        g.add(Btn.action(this, "lightning", new Runnable() { public void run() { Native.cmd(M, C_STRIKE); } }), 0, 7, 4, 2);
        g.add(Btn.action(this, "rainbow now", new Runnable() { public void run() { Native.cmd(M, C_RAINBOW); } }), 4, 7, 4, 2);
        g.add(Btn.action(this, "a twister", new Runnable() { public void run() { Native.cmd(M, C_TWISTER); } }), 8, 7, 4, 2);
        g.add(Btn.action(this, "burst", new Runnable() { public void run() { Native.cmd(M, C_BURST, 0, 1, 1.6f, 0); } }), 12, 7, 4, 2);
        g.add(Btn.action(this, "a surprise zap", new Runnable() { public void run() { Native.cmd(M, C_ZAP); } }), 16, 7, 4, 2);
        g.add(Btn.toggle(this, P("zaps"), "zaps now and then"), 20, 7, 4, 2);
        g.add(new Fader(this, P("rbvol")), 0, 10, 8, 1);
        g.add(new Fader(this, P("rblen")), 8, 10, 8, 1);
        g.add(Btn.toggle(this, P("rbhit"), "burst on a hit"), 16, 10, 4, 1);
        g.add(Btn.toggle(this, P("rbrain"), "after a storm"), 20, 10, 4, 1);
        TView notes = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                String[] t = {
                    "rain eases a lowpass on; clouds bring thunder and make the balloons wander; rain + clouds = a storm with lightning",
                    "snow freezes the sound still over its fade-in, then thaws; the heatwave melts it into a slow smear (never both)",
                    "fog blurs every attack; wind wavers the pitch in gusts (and blows the fog away); hail bounces slices of the sound",
                    "the aurora rings the sound an octave up in four curtains; a twister whirls it up a fifth and back",
                    "after 20 s of rain under a clear sky, a rainbow: the sound in seven colours, red on the left to violet on the right",
                    "auto weather lets the sky look after itself, a spell every one to twelve minutes",
                };
                for (int i = 0; i < t.length; i++) c.drawText(t[i], 0, Theme.px(16) + i * Theme.px(20), pLabel);
            }
        };
        g.add(notes, 0, 12, 24, 4);
    }

    float amount(int i) {
        switch (i) {
            case 0: return st[4]; case 1: return st[2]; case 2: return st[6]; case 3: return st[7]; case 4: return st[8];
            case 5: return Math.abs(st[9]); case 6: return Math.min(1, st[11] / 3f); case 7: return st[12]; case 8: return st[10]; case 9: return st[3];
            default: return 0;
        }
    }

    // ------------------------------------------------------------------------------------ the chalkboard
    void buildChalk(Grid g) {
        g.add(new Board(this, "ck", "grain shape: draw one grain's life, start to end, loud at the top (switches the grains to chalk)", false), 0, 1, 12, 13);
        g.add(new Board(this, "eq", "master eq: above the line boosts, below cuts, lows on the left (±24 db)", true), 12, 1, 12, 13);
        g.add(Btn.action(this, "sine", new Runnable() { public void run() { setCurve("ck", 0); } }), 0, 14, 2, 2);
        g.add(Btn.action(this, "saw", new Runnable() { public void run() { setCurve("ck", 1); } }), 2, 14, 2, 2);
        g.add(Btn.action(this, "pulse", new Runnable() { public void run() { setCurve("ck", 2); } }), 4, 14, 2, 2);
        g.add(Btn.action(this, "twin", new Runnable() { public void run() { setCurve("ck", 3); } }), 6, 14, 2, 2);
        g.add(Btn.action(this, "smooth", new Runnable() { public void run() { smooth("ck"); } }), 8, 14, 2, 2);
        g.add(Btn.action(this, "use chalk", new Runnable() { public void run() { P("grshape").set(6); } }), 10, 14, 2, 2);
        g.add(Btn.action(this, "flat", new Runnable() { public void run() { setCurve("eq", 10); } }), 12, 14, 2, 2);
        g.add(Btn.action(this, "smile", new Runnable() { public void run() { setCurve("eq", 11); } }), 14, 14, 2, 2);
        g.add(Btn.action(this, "air", new Runnable() { public void run() { setCurve("eq", 12); } }), 16, 14, 2, 2);
        g.add(Btn.action(this, "warm", new Runnable() { public void run() { setCurve("eq", 13); } }), 18, 14, 2, 2);
        g.add(Btn.action(this, "radio", new Runnable() { public void run() { setCurve("eq", 14); } }), 20, 14, 2, 2);
        g.add(Btn.action(this, "smooth", new Runnable() { public void run() { smooth("eq"); } }), 22, 14, 2, 2);
    }

    void setCurve(String pre, int kind) {
        for (int i = 0; i < 24; i++) {
            float t = i / 23f, v;
            switch (kind) {
                case 0: v = (float) Math.sin(Math.PI * t); break;
                case 1: v = t < 0.85f ? t / 0.85f : 0.5f * (1 + (float) Math.cos(Math.PI * (t - 0.85f) / 0.15f)); break;
                case 2: v = (t > 0.08f && t < 0.92f) ? 1 : 0; break;
                case 3: v = (float) Math.abs(Math.sin(2 * Math.PI * t)); break;
                case 11: v = 0.5f + 0.12f * (float) Math.cos(2 * Math.PI * t) ; break;
                case 12: v = 0.5f + (t > 0.6f ? 0.18f * (t - 0.6f) / 0.4f : 0); break;
                case 13: v = 0.5f + 0.1f * (1 - t) - (t > 0.75f ? 0.1f * (t - 0.75f) / 0.25f : 0); break;
                case 14: v = 0.5f - 0.3f * (float) Math.abs(t - 0.55f) * 1.6f + 0.08f; break;
                default: v = 0.5f;
            }
            P(pre + i).set(Math.max(0, Math.min(1, v)));
        }
        if (pre.equals("ck")) P("grshape").set(6);
    }

    void smooth(String pre) {
        float[] v = new float[24];
        for (int i = 0; i < 24; i++) v[i] = P(pre + i).get();
        for (int i = 0; i < 24; i++) P(pre + i).set((v[Math.max(0, i - 1)] + 2 * v[i] + v[Math.min(23, i + 1)]) / 4f);
    }

    class Board extends TView {
        final String pre, text; final boolean eq;
        Board(Context c, String pre, String text, boolean eq) { super(c); this.pre = pre; this.text = text; this.eq = eq; }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), top = Theme.px(22);
            leftText(c, fit(text, pLabel, w), 0, Theme.px(10), pLabel);
            pFill.setColor(0xFF2F4A52);
            c.drawRect(0, top, w, h, pFill);
            pFill.setColor(0x40FFFFFF);
            if (eq) { for (int k = 0; k < 40; k++) c.drawRect(k * w / 40f, top + (h - top) / 2 - 1, k * w / 40f + w / 80f, top + (h - top) / 2 + 1, pFill); }
            float bw = w / 24f;
            for (int i = 0; i < 24; i++) {
                float v = P(pre + i).get();
                float y = top + (h - top) * (1 - v);
                pFill.setColor(0xF0F6F6F0);
                if (eq) { float mid = top + (h - top) / 2; c.drawRect(i * bw + 2, Math.min(y, mid), (i + 1) * bw - 2, Math.max(y, mid) + 1, pFill); }
                else c.drawRect(i * bw + 2, y, (i + 1) * bw - 2, h - 2, pFill);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            getParent().requestDisallowInterceptTouchEvent(true);
            float top = Theme.px(22), h = getHeight();
            for (int k = 0; k < e.getPointerCount(); k++) {
                int i = Math.max(0, Math.min(23, (int) (e.getX(k) / (getWidth() / 24f))));
                float v = 1 - (e.getY(k) - top) / (h - top);
                P(pre + i).set(Math.max(0, Math.min(1, v)));
            }
            if (!eq && e.getActionMasked() == MotionEvent.ACTION_DOWN) P("grshape").set(6);
            invalidate();
            return true;
        }
    }

    // ------------------------------------------------------------------------------------ the gumballs
    static final String[] GROUPS = { "spectral smear", "pitch", "grains", "reverb", "shop", "gumball machine", "pumps", "weather", "burst" };
    static final int[] GROUP_HUE = { BalloonScene.BLUE, BalloonScene.YELLOW, BalloonScene.MINT, BalloonScene.LILAC, BalloonScene.PINK, BalloonScene.ORANGE, BalloonScene.TEAL, BalloonScene.BLUE, BalloonScene.PINK };
    static final String[][] GROUP_PARAMS = {
        { "sgmix", "sgsmear", "sgtilt", "sgattack", "sgcut", "sgknee", "sgblur", "sgscatter", "sgfreeze" },
        { "psmix", "psshift", "psfb", "scale" },
        { "grmix", "grsize", "grdensity", "grpan", "grrev", "grshape", "groct", "grrandoct", "grpos", "grposrand", "grfreeze", "grfade" },
        { "rvmix", "rvdecay" },
        { "fb", "out", "bypass" },
        { "stut_on", "stutter", "bounce", "cutup", "sway" },
        { "pumpvol", "frozenvol", "canister", "catchsrc", "nextpitch", "sfx", "sfxinto" },
        { "rain", "helium", "clouds", "snow", "heat", "fog", "wind", "hail", "aurora", "autoweather", "snowin", "snowout", "heatin", "heatout" },
        { "rbvol", "rblen", "rbhit", "rbrain", "zaps" },
    };

    /** every control as a gumball: a glass ball that fills with its colour as the value goes up (after the Mac app's gumball menu).
     *  drag one up/down to turn it, tap a switch to flip it, tap a setting to step it, double-tap to reset; one row per effect. */
    class GumballView extends TView {
        final Paint t = Theme.text(0xfff6c9dc, 10, true), v = Theme.text(0xffffffff, 10, true), h = Theme.text(0xfff6c9dc, 14, true);
        Param drag; float dragY, dragStart; long lastTap; Param lastTapP; boolean moved;
        final float ball = Theme.px(25);
        GumballView(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float rowH() { return getHeight() / (float) GROUPS.length; }
        float colW() { return Math.min(Theme.px(64), (getWidth() - Theme.px(130)) / 14f); }
        @Override protected void onDraw(Canvas c) {
            float rh = rowH(), cw = colW();
            for (int g = 0; g < GROUPS.length; g++) {
                float y = g * rh, cy = y + rh * 0.42f;
                int base = BalloonScene.HUE[GROUP_HUE[g]];
                c.drawText(GROUPS[g], 0, cy + Theme.px(4), h);
                for (int i = 0; i < GROUP_PARAMS[g].length; i++) {
                    Param p = P(GROUP_PARAMS[g][i]);
                    float cx = Theme.px(130) + i * cw + cw / 2;
                    float n = p.curve == Param.BOOL ? (p.on() ? 1 : 0) : p.norm();
                    pFill.setColor(0x26ffffff);
                    c.drawCircle(cx, cy, ball / 2, pFill);
                    c.save();
                    path.reset();
                    path.addCircle(cx, cy, ball / 2 - 1.5f, android.graphics.Path.Direction.CW);
                    c.clipPath(path);
                    pFill.setColor(base);
                    c.drawRect(cx - ball, cy + ball / 2 - ball * n, cx + ball, cy + ball, pFill);
                    c.restore();
                    pLine.setColor(0xccffffff);
                    pLine.setStrokeWidth(Theme.px(1.2f));
                    c.drawCircle(cx, cy, ball / 2, pLine);
                    pFill.setColor(0xb3ffffff);
                    c.drawCircle(cx - ball * 0.18f, cy - ball * 0.2f, ball * 0.08f, pFill);
                    String val = p.curve == Param.BOOL ? (p.on() ? "on" : "off") : p.name.equals("grshape") ? SHAPES[Math.round(p.get())]
                        : p.name.equals("scale") ? "" + Math.round(p.get()) : p.format(p.get());
                    centerText(c, fit(val, v, cw - 2), cx, cy, v);
                    String lab = p.label.toLowerCase().replace("smear ", "").replace("grain ", "").replace("reverb ", "");
                    centerText(c, fit(lab, t, cw - 2), cx, cy + ball / 2 + Theme.px(9), t);
                }
            }
        }
        Param at(float x, float y) {
            int g = (int) (y / rowH());
            if (g < 0 || g >= GROUPS.length) return null;
            int i = (int) ((x - Theme.px(130)) / colW());
            if (x < Theme.px(130) || i < 0 || i >= GROUP_PARAMS[g].length) return null;
            return P(GROUP_PARAMS[g][i]);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float x = e.getX(), y = e.getY();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    drag = at(x, y); dragY = y; moved = false;
                    if (drag != null) dragStart = drag.norm();
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (drag == null) return true;
                    if (Math.abs(y - dragY) > Theme.px(6)) moved = true;
                    if (moved && drag.curve != Param.BOOL) drag.setNorm(dragStart + (dragY - y) / Theme.px(200));
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                    if (drag != null && !moved) {
                        long now = e.getEventTime();
                        if (lastTapP == drag && now - lastTap < 320) { drag.reset(); lastTapP = null; }
                        else {
                            lastTapP = drag; lastTap = now;
                            if (drag.curve == Param.BOOL) { drag.set(drag.on() ? 0 : 1); exclusive(drag.name); }
                            else if (drag.name.equals("scale")) pickScale();
                            else if (drag.curve == Param.INT) { float vv = drag.get() + 1; if (vv > drag.max) vv = drag.min; drag.set(vv); }
                        }
                    }
                    drag = null;
                    invalidate();
                    return true;
            }
            return true;
        }
    }

    @Override public String[] help() {
        if (page == 1) return new String[] {
            "the balloon store — buy an effect and it joins the shelf, with four balloons in the shop: its two controls, level and width",
            "the gumball machine — the stutter: rolls, flams, bouncing balls, freezes and cut-ups in time with the tempo",
            "give it back — tick it off again (hold the big button to give back everything)",
            "lightning — in a storm a strike lends you an effect for a minute; tick it to keep it",
        };
        if (page == 2) return new String[] { "drag an effect up or down — the sound goes through them from top to bottom", "bought effects and the gumball machine join the list" };
        if (page == 4) return new String[] { "grain shape — draw one grain's life; drawing switches the grains to your shape", "master eq — draw the tone of the whole output: up boosts, down cuts", "smooth / presets — quick curves to start from" };
        if (page == 5) return new String[] { "gumballs — every control again as a fader that stays put", "pick a group along the top · double-tap a fader to reset it" };
        if (page == 3) return new String[] { "tap a token — that weather comes in (and goes) slowly", "fade times — how long snow and heat take to come and go", "auto weather — the sky looks after itself", "lightning / rainbow / twister / burst / zap — make one happen now" };
        return new String[] {
            "drag a balloon — it floats back up on its string when you let go",
            "hold a balloon — blows it up (turns it up) · hold with a 2nd finger anywhere — lets air out",
            "spread two fingers on a balloon — sets it directly · double-tap — back to how it started",
            "tap a switch (freeze) or a setting (shape, octave) — flips / steps it",
            "fling a balloon hard — it breaks the barrier: the seven-colour burst",
            "hold the pump (left) — plucks on the scale while a balloon fills, then a pop",
            "hold catch (right) — catches a sound; let go and it floats off as frozen grains · drag a caught one to retune, double-tap to pop",
            "canister — left: the caught sounds go back through the effects · right: straight out",
            "the weather row — tap to change the sky (snow and heat never together; wind blows fog away)",
        };
    }
}
