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
import com.femi.tafel.ui.Wave;

/**
 * gf2 grainfield — the EX-GF granulator + spectral freeze, played with fingers on the sound itself.
 * The waveform is the last seconds of the Tap (right edge = now). Every finger is a cloud of grains.
 */
public class GrainfieldActivity extends BaseActivity {
    static final int M = Native.GRAINFIELD;
    // commands (Grainfield.cpp)
    static final int C_FZ_TOGGLE = 1, C_FZ_LIVE = 4, C_FZ_ALLOFF = 5, C_CLEAR = 6, C_FZ_AUTO = 7;

    @Override public int mod() { return M; }
    @Override public String title() { return "grainfield"; }
    @Override public String[] pages() { return new String[] { "play", "grains", "freeze", "keys", "fx" }; }

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 12, 1);
        switch (page) {
            case 1: buildGrains(g); break;
            case 2: buildFreeze(g); break;
            case 3: buildKeys(g); break;
            case 4: buildFx(g); break;
            default: buildPlay(g); break;
        }
    }

    Fader F(String name, String label) { Fader f = new Fader(this, P(name)); f.labelOverride = label; return f; }

    // ------------------------------------------------------------------ play
    Wave field(boolean big) {
        final Wave w = new Wave(this, M, 0, 0);
        w.live = true;
        w.hint = big ? "touch the sound · every finger is a cloud · right edge is now" : "touch to play clouds";
        w.painter = new Surface.Painter() { public void paint(Surface s, Canvas c, float cw, float ch) { paintField(s, c, cw, ch); } };
        return w;
    }

    final Paint pTick = Theme.fill(0xFFFFFFFF), pSmall = Theme.mono(0xFF000000, 11, false);

    void paintField(Surface s, Canvas c, float w, float h) {
        Theme.Field f = Theme.cur;
        // the scale lines (pitch mode): one hairline per octave from the centre
        if (P("yaxis").get() < 0.5f) {
            int oct = Math.round(P("yrange").get());
            pTick.setColor(f.rule15);
            for (int o = -oct; o <= oct; o++) {
                float y = h * (0.5f - o / (2f * oct));
                c.drawRect(0, y, w, y + (o == 0 ? 2 : 1), pTick);
            }
        }
        // key / drone position
        float kp = st[94];
        pTick.setColor(f.rule35);
        c.drawRect(kp * w - 1, 0, kp * w + 1, h, pTick);
        // grains: small squares along the bottom, at where they read
        pTick.setColor(f.ink);
        float sq = Theme.px(6);
        for (int i = 0; i < 40; i++) {
            float x = st[10 + i];
            if (x < 0) continue;
            float y = h - Theme.px(10) - (i % 6) * sq * 1.4f;
            c.drawRect(x * w - sq / 2, y - sq / 2, x * w + sq / 2, y + sq / 2, pTick);
        }
        // write head (listening)
        if (st[1] > 0.5f) {
            pTick.setColor(f.edge);
            c.drawRect(w - Theme.px(3), 0, w, h, pTick);
        }
        pSmall.setColor(f.dim);
        String info = String.format("%.1f s · %d grains%s", st[0], (int) st[2], st[1] > 0.5f ? " · listening" : " · held");
        c.drawText(info, Theme.px(6), Theme.px(14), pSmall);
    }

    void buildPlay(Grid g) {
        g.add(field(true), 0, 1, 18, 12);
        g.add(Btn.toggle(this, P("rec"), "listen"), 18, 1, 6, 1);
        g.add(new Fader(this, P("buflen")), 18, 2, 6, 1);
        g.add(new Seg(this, P("yaxis"), "pitch", "size", "density"), 18, 3, 6, 2);
        final Btn scale = new Btn(this, "scale");
        scale.sub = Keys.SCALE_NAMES[Math.round(P("scale").get())];
        scale.onTap = new Runnable() { public void run() {
            Param p = P("scale");
            int v = (Math.round(p.get()) + 1) % 10;
            p.set(v);
            scale.sub = Keys.SCALE_NAMES[v];
            scale.invalidate();
        } };
        g.add(scale, 18, 5, 6, 2);
        g.add(new Seg(this, P("yrange"), "1", "2", "3", "4"), 18, 7, 6, 2);
        g.add(Btn.toggle(this, P("drone"), "drone"), 18, 9, 6, 1);
        Btn load = Btn.action(this, "load a sound", new Runnable() { public void run() {
            pickSample(0, new Loaded() { public void loaded(boolean ok, String name) { if (ok) toast("grainfield ← " + name); } });
        } });
        g.add(load, 18, 10, 6, 1);
        Btn freeze = Btn.hold(this, "hold: freeze", new Runnable() { public void run() { Native.cmd(M, C_FZ_AUTO); } },
                new Runnable() { public void run() { Native.cmd(M, C_FZ_AUTO); } });
        g.add(freeze, 18, 11, 6, 2);
        g.add(new Fader(this, P("rate")), 0, 13, 8, 1);
        g.add(new Fader(this, P("size")), 8, 13, 8, 1);
        g.add(new Fader(this, P("posspread")), 16, 13, 8, 1);
        g.add(F("pitchspread", "pitch ±"), 0, 14, 8, 1);
        g.add(new Fader(this, P("reverse")), 8, 14, 8, 1);
        g.add(F("panspread", "pan ±"), 16, 14, 8, 1);
        g.add(new Fader(this, P("dry")), 0, 15, 8, 1);
        g.add(new Fader(this, P("grain")), 8, 15, 8, 1);
        g.add(new Fader(this, P("rvbmix")), 16, 15, 8, 1);
    }

    // ------------------------------------------------------------------ grains
    void buildGrains(Grid g) {
        String[][] col1 = { { "rate" }, { "ratespread" }, { "size" }, { "sizespread" }, { "pitch" }, { "pitchspread" }, { "pan" }, { "panspread" } };
        int r = 1;
        for (String[] s : col1) g.add(new Fader(this, P(s[0])), 0, r++, 12, 1);
        r = 1;
        String[] col2 = { "pos", "posspread", "opacity", "reverse", "attack", "release", "limit", "natural" };
        for (String s : col2) g.add(new Fader(this, P(s)), 12, r++, 12, 1);
        g.add(new Seg(this, P("quant"), "free", "oct", "4th", "5th", "maj", "min"), 0, 9, 12, 2);
        g.add(new Seg(this, P("shape"), "gauss", "tukey", "tri", "expo", "rexpo", "power"), 12, 9, 12, 2);
        g.add(new Seg(this, P("sync"), "free", "1/4", "1/8", "1/16", "1/32"), 0, 11, 12, 2);
        g.add(new Seg(this, P("lfoshape"), "tri", "up", "down"), 12, 11, 12, 2);
        g.add(new Fader(this, P("lfodepth")), 0, 13, 12, 1);
        g.add(new Fader(this, P("lfospeed")), 12, 13, 12, 1);
        g.add(Btn.toggle(this, P("normalize"), "normalize"), 0, 14, 6, 2);
        g.add(Btn.toggle(this, P("drone"), "drone"), 6, 14, 6, 2);
        g.add(new Fader(this, P("dronepitch")), 12, 14, 12, 1);
        g.add(new Fader(this, P("ingain")), 12, 15, 12, 1);
    }

    // ------------------------------------------------------------------ freeze
    void buildFreeze(Grid g) {
        for (int i = 0; i < 4; i++) g.add(new Layer(this, i), i * 4, 1, 4, 8);
        Btn now = Btn.action(this, "freeze now", new Runnable() { public void run() { Native.cmd(M, C_FZ_AUTO); } });
        now.primary = true;
        g.add(now, 16, 1, 8, 2);
        g.add(Btn.action(this, "unfreeze all", new Runnable() { public void run() { Native.cmd(M, C_FZ_ALLOFF); } }), 16, 3, 8, 2);
        g.add(new Seg(this, P("fz_src"), "the tap", "the grains"), 16, 5, 8, 2);
        g.add(F("fz_gain", "gain"), 16, 7, 8, 1);
        g.add(new Fader(this, P("fz_shimmer")), 16, 8, 8, 1);
        g.add(new Seg(this, P("fz_move"), "fwd", "back", "alt", "walk", "skip"), 0, 9, 16, 2);
        g.add(F("fz_rate", "rate"), 0, 11, 8, 1);
        g.add(F("fz_depth", "depth"), 8, 11, 8, 1);
        g.add(F("fz_offset", "offset"), 16, 11, 8, 1);
        g.add(F("fz_ether", "ether"), 0, 12, 8, 1);
        g.add(F("fz_attack", "attack"), 8, 12, 8, 1);
        g.add(F("fz_release", "release"), 16, 12, 8, 1);
        g.add(field(false), 0, 13, 24, 3);
    }

    /** one freeze layer: tap = freeze / let go, long-press = live, drag up/down = pitch, sideways = pan */
    class Layer extends TView {
        final int v;
        final Param pitch, pan;
        float downX, downY, startPitch, startPan;
        long downAt;
        boolean moved, longDone;
        final Paint big = Theme.text(Theme.cur.ink, 34, true);
        final Runnable longPress = new Runnable() { public void run() {
            if (!moved) { longDone = true; Native.cmd(M, C_FZ_LIVE, v); toast("layer " + (v + 1) + " live"); }
        } };

        Layer(Context c, int v) { super(c); this.v = v; pitch = P("fz_pitch" + (v + 1)); pan = P("fz_pan" + (v + 1)); }

        @Override public boolean tick() { return true; }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            int state = Math.round(st[80 + v]);
            float env = st[84 + v], pos = st[88 + v];
            zone(c, 0, 0, w, h, state == 1 || state == 2);
            if (env > 0.001f) {
                pFill.setColor(Theme.alpha(accent, 0.35f + 0.65f * env));
                c.drawRect(0, h * (1 - env), w, h, pFill);
            }
            pFill.setColor(state == 0 ? f.rule25 : f.ink);
            c.drawRect(0, 0, w, Theme.px(3), pFill);
            centerText(c, String.valueOf(v + 1), w / 2, h * 0.34f, big);
            String s = state == 1 ? "frozen" : state == 2 ? "live" : state == 3 ? "letting go" : "tap to freeze";
            centerText(c, s, w / 2, h * 0.34f + Theme.px(34), pLabel);
            centerText(c, pitch.format(pitch.get()), w / 2, h - Theme.px(42), pValue);
            centerText(c, "pan " + pan.format(pan.get()), w / 2, h - Theme.px(22), pLabel);
            if (state == 1) { // where it is within its window
                pFill.setColor(f.edge);
                float x = Theme.px(8) + (w - Theme.px(16)) * pos;
                c.drawRect(x - 1, h * 0.55f, x + 1, h * 0.62f, pFill);
            }
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    downX = e.getX(); downY = e.getY(); startPitch = pitch.get(); startPan = pan.get();
                    moved = false; longDone = false;
                    postDelayed(longPress, 600);
                    return true;
                case MotionEvent.ACTION_MOVE: {
                    float dx = e.getX() - downX, dy = e.getY() - downY;
                    if (!moved && Math.hypot(dx, dy) > Theme.px(12)) { moved = true; removeCallbacks(longPress); }
                    if (moved) {
                        pitch.set(Math.round(startPitch - dy / Theme.px(10)));
                        pan.set(startPan + dx / Theme.px(140));
                        invalidate();
                    }
                    return true;
                }
                case MotionEvent.ACTION_UP:
                    removeCallbacks(longPress);
                    if (!moved && !longDone) Native.cmd(M, C_FZ_TOGGLE, v);
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    removeCallbacks(longPress);
                    return true;
            }
            return true;
        }
    }

    // ------------------------------------------------------------------ keys
    void buildKeys(Grid g) {
        g.add(field(false), 0, 1, 24, 6);
        g.add(new Fader(this, P("pos")), 0, 7, 8, 1);
        g.add(new Fader(this, P("posspread")), 8, 7, 8, 1);
        g.add(F("natural", "root"), 16, 7, 8, 1);
        g.add(new Fader(this, P("attack")), 0, 8, 8, 1);
        g.add(new Fader(this, P("release")), 8, 8, 8, 1);
        g.add(new Fader(this, P("size")), 16, 8, 8, 1);
        Keys k = new Keys(this, M);
        k.base = 48;
        k.octaves = 2;
        k.glide = true;
        g.add(k, 0, 9, 24, 7);
    }

    // ------------------------------------------------------------------ fx
    void buildFx(Grid g) {
        g.add(new Fader(this, P("dry")), 0, 1, 12, 1);
        g.add(new Fader(this, P("grain")), 12, 1, 12, 1);
        g.add(new Fader(this, P("ingain")), 0, 2, 12, 1);
        g.add(new Fader(this, P("infb")), 12, 2, 12, 1);
        g.add(new Fader(this, P("mainfb")), 0, 3, 12, 1);
        g.add(Btn.action(this, "clear the buffer", new Runnable() { public void run() { Native.cmd(M, C_CLEAR); } }), 12, 3, 12, 1);
        g.add(new Seg(this, P("dlymode"), "no delay", "stereo", "ping-pong"), 0, 5, 24, 2);
        g.add(F("dlytime", "time"), 0, 7, 8, 1);
        g.add(F("dlyfb", "feedback"), 8, 7, 8, 1);
        g.add(F("dlylevel", "level"), 16, 7, 8, 1);
        g.add(new Fader(this, P("rvbmix")), 0, 9, 8, 1);
        g.add(F("rvbsize", "size"), 8, 9, 8, 1);
        g.add(F("rvbdamp", "damp"), 16, 9, 8, 1);
        g.add(field(false), 0, 11, 24, 5);
    }

    @Override public String[] help() {
        return new String[] {
            "the waveform — the last seconds of the tap (or a loaded sound); the right edge is now",
            "a finger on it — a cloud of grains read from there; hold to keep it, lift and it fades",
            "up / down — pitch on the chosen scale (or grain size, or density: finger y)",
            "press harder — louder cloud · ten fingers, ten clouds",
            "listen — off holds the buffer still so you can play it like an instrument",
            "freeze — tap a layer square to freeze what's playing; drag it up/down for pitch, sideways for pan",
            "long-press a layer — it follows the live sound instead (a spectral blur)",
            "keys — play clouds from the keyboard (or from seaflake grid) at the position fader",
            "clock — on the grains page: grains land on the beat (1/4 .. 1/32) instead of at random",
            "double-tap a fader — back to its default · second finger — fine",
        };
    }
}
