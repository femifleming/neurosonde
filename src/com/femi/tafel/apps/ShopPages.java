package com.femi.tafel.apps;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.view.MotionEvent;
import android.view.View;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import java.util.ArrayList;

/**
 * The Balloon Shop's other rooms, all drawn in the shop's own style (ShopArt): the balloon store (a sweet-shop
 * window), the shelf (the order), the sky (weather settings), the chalkboards (grain shape + master eq), the gumball
 * machine (every control as a gumball) and the library (help, kept by Hoot the owl, an original character).
 * Each is a design space of 960 x 537 like the room; a pink balloon top-left goes back to the shop.
 */
public class ShopPages {
    static final float DW = 960, DH = 537;

    /** shared base: background, the back balloon, a candy-slider and gumball drag helper */
    abstract static class Page extends View {
        final BalloonActivity act;
        final float[] st;
        final ShopArt a = new ShopArt();
        float time; long last;
        // a control being dragged
        Param drag; float dragStartN, dragY, dragX; boolean dragH, moved; long lastTap; Param lastTapP;
        final ArrayList<Object[]> hits = new ArrayList<Object[]>(); // { RectF, Param, Integer kind(0 slider h,1 gumball v,2 toggle,3 step, 4 runnable) , Runnable }

        Page(Context c, BalloonActivity act) { super(c); this.act = act; this.st = act.state(); }

        abstract void paint(Canvas c);
        String title() { return ""; }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            a.fit(w, h, DW, DH);
            long now = System.currentTimeMillis();
            time += last == 0 ? 0.033f : Math.min(0.1f, (now - last) / 1000f);
            last = now;
            a.fill.setShader(new LinearGradient(0, 0, 0, h, ShopArt.DEEP, ShopArt.brighter(ShopArt.DEEP, 0.4f), Shader.TileMode.CLAMP));
            c.drawRect(0, 0, w, h, a.fill);
            a.fill.setShader(null);
            for (int i = 0; i < 30; i++) { a.fill.setColor(ShopArt.alpha(0xffffffff, 0.06f + 0.12f * (0.5f + 0.5f * (float) Math.sin(time + i)))); c.drawCircle(a.X(i * 131 % 960), a.Y(i * 71 % 537), a.S(1.2f), a.fill); }
            hits.clear();
            paint(c);
            a.backBalloon(c, 34, 40);
            a.textL(c, title(), 66, 46, 22, ShopArt.BLUSH);
            postInvalidateDelayed(33);
        }

        // ---- registering controls while painting
        void slider(Canvas c, String name, float l, float t, float r, int hue) {
            Param p = act.P(name);
            a.candy(c, l, t, r, t + 22, hue, p.norm(), label(p), value(p));
            hits.add(new Object[] { new RectF(l - 10, t - 18, r + 10, t + 28), p, 0, null });
        }
        void gum(Canvas c, String name, float cx, float cy, float r, int hue, String lab) {
            Param p = act.P(name);
            float n = p.curve == Param.BOOL ? (p.on() ? 1 : 0) : p.norm();
            a.gumball(c, cx, cy, r, hue, n, value(p));
            a.textC(c, lab != null ? lab : label(p), cx, cy + r + 13, 10, ShopArt.alpha(ShopArt.BLUSH, 0.85f));
            hits.add(new Object[] { new RectF(cx - r - 6, cy - r - 6, cx + r + 6, cy + r + 16), p, p.curve == Param.BOOL ? 2 : (p.curve == Param.INT ? 3 : 1), null });
        }
        void toggle(Canvas c, String name, float cx, float cy, float r, int hue, String lab) {
            Param p = act.P(name);
            a.token(c, cx, cy, r, hue, p.on());
            a.textL(c, lab, cx + r + 8, cy + 4, 12, ShopArt.alpha(ShopArt.BLUSH, p.on() ? 0.95f : 0.7f));
            hits.add(new Object[] { new RectF(cx - r - 4, cy - r - 4, cx + r + 8 + a.textW(lab, 12), cy + r + 4), p, 2, null });
        }
        void button(Canvas c, String lab, float cx, float cy, float r, int hue, Runnable run) {
            a.token(c, cx, cy, r, hue, true);
            a.textC(c, lab, cx, cy + r + 14, 11, ShopArt.alpha(ShopArt.BLUSH, 0.9f));
            hits.add(new Object[] { new RectF(cx - r - 6, cy - r - 6, cx + r + 6, cy + r + 18), null, 4, run });
        }
        static String label(Param p) { return p.label.toLowerCase(); }
        static String value(Param p) {
            if (p.curve == Param.BOOL) return p.on() ? "on" : "off";
            if (p.name.equals("grshape")) return BalloonActivity.SHAPES[Math.round(p.get())];
            return p.format(p.get());
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            float x = a.dx(e.getX()), y = a.dy(e.getY());
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    if (Math.hypot(x - 34, y - 44) < 36) { act.goPage(0); return true; }
                    if (touchDown(x, y)) return true;
                    for (Object[] h : hits) {
                        RectF r = (RectF) h[0];
                        if (!r.contains(x, y)) continue;
                        int kind = (Integer) h[2];
                        if (kind == 4) { ((Runnable) h[3]).run(); return true; }
                        drag = (Param) h[1]; dragStartN = drag.norm(); dragX = x; dragY = y; dragH = kind == 0; moved = false;
                        dragKind = kind;
                        if (kind == 0) { drag.setNorm((x - r.left - 10) / (r.width() - 20)); moved = true; }
                        return true;
                    }
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (touchMove(x, y)) return true;
                    if (drag == null) return true;
                    if (dragKind == 0) { for (Object[] h : hits) if (h[1] == drag) { RectF r = (RectF) h[0]; drag.setNorm((x - r.left - 10) / (r.width() - 20)); } }
                    else if (dragKind == 1) { if (Math.abs(y - dragY) > 6) moved = true; if (moved) drag.setNorm(dragStartN + (dragY - y) / 180f); }
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    if (touchUp(x, y)) { drag = null; return true; }
                    if (drag != null && !moved && dragKind != 0) {
                        long now = e.getEventTime();
                        if (lastTapP == drag && now - lastTap < 320) { drag.reset(); lastTapP = null; }
                        else {
                            lastTapP = drag; lastTap = now;
                            if (dragKind == 2) { drag.set(drag.on() ? 0 : 1); act.exclusive(drag.name); }
                            else if (dragKind == 3) { if (drag.name.equals("scale")) act.pickScaleDialog(); else { float v = drag.get() + 1; if (v > drag.max) v = drag.min; drag.set(v); } }
                        }
                    }
                    drag = null;
                    return true;
            }
            return true;
        }
        int dragKind;
        boolean touchDown(float x, float y) { return false; }
        boolean touchMove(float x, float y) { return false; }
        boolean touchUp(float x, float y) { return false; }
    }

    // ============================================================================ the balloon store
    static class Store extends Page {
        Store(Context c, BalloonActivity act) { super(c, act); }
        @Override String title() { return "the balloon store"; }
        @Override void paint(Canvas c) {
            a.panel(c, 20, 76, 940, 528);
            // a sweet-shop window: each effect a gift box; buy it with its token, its four balloons as gumballs
            for (int e = 0; e < 11; e++) {
                int col = e % 2, row = e / 2;
                float x0 = 34 + col * 456, y0 = 96 + row * 72;
                int hue = e % 2 == 0 ? ShopArt.ORANGE : ShopArt.YELLOW;
                String p = "st" + e + "_";
                boolean own = act.P(p + "own").on();
                a.giftBox(c, x0 + 18, y0 + 6, own ? hue : ShopArt.LILAC, 1.0f);
                toggle(c, p + "own", x0 + 52, y0 + 22, 11, hue, BalloonActivity.STORE[e]);
                String[] suff = { "c1", "c2", "lvl", "wid" };
                for (int i = 0; i < 4; i++) {
                    Param q = act.P(p + suff[i]);
                    String lab = q.label.toLowerCase().replace(BalloonActivity.STORE[e] + " ", "");
                    gum(c, p + suff[i], x0 + 214 + i * 58, y0 + 18, 17, own ? hue : ShopArt.BLUE, lab);
                }
            }
            // the gumball machine (the stutter)
            float x0 = 34 + 456, y0 = 96 + 5 * 72;
            machine(c, x0 + 18, y0 + 18, 0.8f);
            toggle(c, "stut_on", x0 + 52, y0 + 22, 11, ShopArt.PINK, "gumball machine");
            gum(c, "stutter", x0 + 214, y0 + 18, 17, ShopArt.ORANGE, null);
            gum(c, "bounce", x0 + 272, y0 + 18, 17, ShopArt.ORANGE, null);
            gum(c, "cutup", x0 + 330, y0 + 18, 17, ShopArt.ORANGE, null);
            gum(c, "sway", x0 + 388, y0 + 18, 17, ShopArt.ORANGE, null);
            int l = Math.round(st[38]);
            a.textL(c, l >= 0 && l < 11 ? "the lightning lent you the " + BalloonActivity.STORE[l] + " — buy it to keep it" : "tap a token to buy an effect · drag a gumball up or down · double-tap resets",
                    34, 520, 11, ShopArt.alpha(ShopArt.BLUSH, 0.75f));
        }
        void machine(Canvas c, float x, float y, float s) {
            a.fill.setColor(0x38ffffff); c.drawCircle(a.X(x), a.Y(y - 6 * s), a.S(16 * s), a.fill);
            int[] gh = { ShopArt.PINK, ShopArt.YELLOW, ShopArt.MINT, ShopArt.BLUE, ShopArt.ORANGE, ShopArt.LILAC };
            for (int j = 0; j < 6; j++) { double an = j * 1.05 + 0.3 * Math.sin(time); a.fill.setColor(ShopArt.HUE[gh[j]]); c.drawCircle(a.X(x + 8 * s * (float) Math.cos(an)), a.Y(y - 6 * s + 8 * s * (float) Math.sin(an)), a.S(4 * s), a.fill); }
            a.line.setColor(0xccffffff); a.line.setStrokeWidth(a.S(1.4f)); c.drawCircle(a.X(x), a.Y(y - 6 * s), a.S(16 * s), a.line);
            a.fill.setColor(0xffe2477f); a.rect(c, x - 11 * s, y + 8 * s, x + 11 * s, y + 22 * s); c.drawRoundRect(a.rf, a.S(3), a.S(3), a.fill);
        }
    }

    // ============================================================================ the shelf (the order)
    static class Order extends Page {
        static final String[] CORE = { "spectral smear", "pitch", "grains", "reverb", "gumball machine" };
        int[] order = new int[16];
        int dragK = -1; float dragXX;
        Order(Context c, BalloonActivity act) { super(c, act); }
        @Override String title() { return "the order"; }
        boolean present(int s) { return s < 4 || (s == 4 ? act.P("stut_on").on() : act.P("st" + (s - 5) + "_own").on()); }
        String name(int s) { return s < 5 ? CORE[s] : BalloonActivity.STORE[s - 5]; }
        int hue(int s) { return s == 0 ? ShopArt.BLUE : s == 1 ? ShopArt.YELLOW : s == 2 ? ShopArt.MINT : s == 3 ? ShopArt.LILAC : s == 4 ? ShopArt.ORANGE : (s % 2 == 0 ? ShopArt.ORANGE : ShopArt.YELLOW); }
        ArrayList<Integer> shown() { ArrayList<Integer> l = new ArrayList<Integer>(); for (int k = 0; k < 16; k++) if (present(order[k])) l.add(order[k]); return l; }
        float slotW() { return Math.min(150, 880f / Math.max(5, shown().size())); }
        @Override void paint(Canvas c) {
            for (int k = 0; k < 16; k++) order[k] = Math.round(act.P("ord" + k).get());
            a.textL(c, "your sound goes along the shelf from left to right · drag an effect to move it", 40, 110, 13, ShopArt.alpha(ShopArt.BLUSH, 0.8f));
            // the wooden shelf
            a.fill.setColor(0xff5e3a1e); a.rect(c, 30, 360, 930, 378); c.drawRoundRect(a.rf, a.S(4), a.S(4), a.fill);
            a.fill.setColor(0xffa8723f); a.rect(c, 30, 356, 930, 370); c.drawRoundRect(a.rf, a.S(4), a.S(4), a.fill);
            for (float bx : new float[] { 80, 880 }) { a.fill.setColor(0xff5e3a1e); a.rect(c, bx - 6, 378, bx + 6, 430); c.drawRect(a.rf, a.fill); }
            ArrayList<Integer> l = shown();
            float sw = slotW();
            for (int i = 0; i < l.size(); i++) {
                int s = l.get(i);
                float x = 50 + sw * i + sw / 2;
                if (i == dragK) x = dragXX;
                // its balloon above its bow on the shelf
                a.line.setColor(0xcc6c6478); a.line.setStrokeWidth(a.S(1.5f)); c.drawLine(a.X(x), a.Y(250), a.X(x), a.Y(336), a.line);
                a.balloon(c, x, 210, 34, hue(s), name(s).replace(" ", "\n"), "", i == dragK, 0, 0, 0, 10);
                if (s < 5) a.bow(c, x, 340, hue(s), 1.1f); else a.giftBox(c, x, 330, hue(s), 1.1f);
                a.textC(c, String.valueOf(i + 1), x, 410, 16, ShopArt.BLUSH);
                if (i < l.size() - 1 && i != dragK) a.textC(c, "→", x + sw / 2, 300, 18, ShopArt.alpha(ShopArt.BLUSH, 0.5f));
            }
            a.textL(c, "buy effects at the store and they join the shelf", 40, 470, 12, ShopArt.alpha(ShopArt.BLUSH, 0.6f));
        }
        @Override boolean touchDown(float x, float y) {
            if (y < 140 || y > 430) return false;
            ArrayList<Integer> l = shown();
            int k = (int) ((x - 50) / slotW());
            if (k < 0 || k >= l.size()) return false;
            dragK = k; dragXX = x;
            return true;
        }
        @Override boolean touchMove(float x, float y) {
            if (dragK < 0) return false;
            dragXX = x;
            ArrayList<Integer> l = shown();
            int to = Math.max(0, Math.min(l.size() - 1, (int) ((x - 50) / slotW())));
            if (to != dragK) { Integer s = l.remove(dragK); l.add(to, s); write(l); dragK = to; }
            return true;
        }
        @Override boolean touchUp(float x, float y) { if (dragK < 0) return false; dragK = -1; return true; }
        void write(ArrayList<Integer> l) {
            int k = 0; boolean[] used = new boolean[16]; int[] n = new int[16];
            for (int s : l) { n[k++] = s; used[s] = true; }
            for (int j = 0; j < 16; j++) if (!used[order[j]]) n[k++] = order[j];
            order = n;
            for (int j = 0; j < 16; j++) act.P("ord" + j).set(order[j]);
        }
    }

    // ============================================================================ the sky
    static class Sky extends Page {
        static final String[] PARAMS = { "clouds", "rain", "snow", "heat", "fog", "wind", "hail", "aurora", "twister", "autoweather" };
        static final String[] NAMES = { "cloudy", "rain", "snow", "heatwave", "fog", "wind", "hail", "aurora", "twister", "auto" };
        Sky(Context c, BalloonActivity act) { super(c, act); }
        @Override String title() { return "the sky"; }
        float amount(int i) {
            switch (i) { case 0: return st[4]; case 1: return st[2]; case 2: return st[6]; case 3: return st[7]; case 4: return st[8]; case 5: return Math.abs(st[9]); case 6: return Math.min(1, st[11] / 3f); case 7: return st[12]; case 8: return st[10]; default: return 0; }
        }
        @Override void paint(Canvas c) {
            // ten big weather tokens
            for (int i = 0; i < 10; i++) {
                float cx = 70 + i * 90, cy = 140;
                boolean on = i == 8 ? st[10] > 0.01f : act.P(PARAMS[i]).on();
                a.fill.setColor(on ? ShopArt.alpha(ShopArt.DUSTY, 0.25f) : 0x18ffffff);
                a.rect(c, cx - 38, cy - 42, cx + 38, cy + 42); c.drawRoundRect(a.rf, a.S(14), a.S(14), a.fill);
                if (on) { a.line.setColor(ShopArt.alpha(ShopArt.DUSTY, 0.85f)); a.line.setStrokeWidth(a.S(1.5f)); c.drawRoundRect(a.rf, a.S(14), a.S(14), a.line); }
                a.weatherIcon(c, i, cx, cy - 8, 52, on, time);
                a.textC(c, i == 9 && on ? BalloonActivity.SKY[Math.max(0, Math.min(9, Math.round(st[36])))] : NAMES[i], cx, cy + 34, 11, ShopArt.alpha(ShopArt.BLUSH, on ? 1 : 0.7f));
                float am = amount(i);
                if (am > 0.01f) { a.fill.setColor(ShopArt.alpha(0xffffffff, 0.8f)); a.rect(c, cx - 30, cy + 40, cx - 30 + 60 * Math.min(1, am), cy + 43); c.drawRect(a.rf, a.fill); }
                final int fi = i;
                hits.add(new Object[] { new RectF(cx - 40, cy - 44, cx + 40, cy + 44), null, 4, new Runnable() { public void run() { act.toggleWeather(PARAMS[fi]); } } });
            }
            a.panel(c, 30, 210, 470, 420);
            a.textL(c, "how slowly the snow and the heat come and go", 48, 238, 12, ShopArt.alpha(ShopArt.BLUSH, 0.8f));
            slider(c, "snowin", 48, 270, 450, ShopArt.BLUE);
            slider(c, "snowout", 48, 315, 450, ShopArt.BLUE);
            slider(c, "heatin", 48, 360, 450, ShopArt.ORANGE);
            slider(c, "heatout", 48, 405, 450, ShopArt.ORANGE);
            a.panel(c, 490, 210, 930, 420);
            a.textL(c, "the seven-colour burst", 508, 238, 12, ShopArt.alpha(ShopArt.BLUSH, 0.8f));
            slider(c, "rbvol", 508, 270, 910, ShopArt.PINK);
            slider(c, "rblen", 508, 315, 910, ShopArt.PINK);
            toggle(c, "rbhit", 520, 372, 11, ShopArt.PINK, "on a hit");
            toggle(c, "rbrain", 660, 372, 11, ShopArt.PINK, "after a storm");
            toggle(c, "zaps", 800, 372, 11, ShopArt.LILAC, "magician visits");
            button(c, "lightning", 90, 470, 20, ShopArt.YELLOW, new Runnable() { public void run() { Native.cmd(BalloonActivity.M, BalloonActivity.C_STRIKE); } });
            button(c, "rainbow", 230, 470, 20, ShopArt.MINT, new Runnable() { public void run() { Native.cmd(BalloonActivity.M, BalloonActivity.C_RAINBOW); } });
            button(c, "a twister", 370, 470, 20, ShopArt.BLUE, new Runnable() { public void run() { Native.cmd(BalloonActivity.M, BalloonActivity.C_TWISTER); } });
            button(c, "burst", 510, 470, 20, ShopArt.PINK, new Runnable() { public void run() { Native.cmd(BalloonActivity.M, BalloonActivity.C_BURST, 0, 1, 1.6f, 0); } });
            button(c, "the magician", 650, 470, 20, ShopArt.LILAC, new Runnable() { public void run() { Native.cmd(BalloonActivity.M, BalloonActivity.C_ZAP); act.goPage(0); } });
            toggle(c, "helium", 760, 470, 14, ShopArt.TEAL, "helium");
        }
    }

    // ============================================================================ the chalkboards
    static class Chalk extends Page {
        Chalk(Context c, BalloonActivity act) { super(c, act); }
        @Override String title() { return "the chalkboard"; }
        final RectF[] plots = { new RectF(), new RectF() };
        @Override void paint(Canvas c) {
            String[] pre = { "ck", "eq" };
            String[] head = { "grain shape", "master eq" };
            for (int b = 0; b < 2; b++) {
                float l = 30 + b * 462;
                a.easel(c, l, 80, 440, false);
                plots[b].set(a.plot);
                RectF p = plots[b];
                a.textC(c, head[b], p.centerX(), p.top - 12, 16, 0xddf3f0e6);
                if (b == 1) { a.line.setColor(0x55f3f0e6); a.line.setStrokeWidth(a.S(1)); for (int k = 0; k < 30; k++) c.drawLine(a.X(p.left + k * p.width() / 30), a.Y(p.centerY()), a.X(p.left + k * p.width() / 30 + p.width() / 60), a.Y(p.centerY()), a.line); }
                a.path.reset();
                for (int i = 0; i < 24; i++) {
                    float v = act.P(pre[b] + i).get(), px = p.left + p.width() * i / 23f, py = p.top + p.height() * (1 - v);
                    if (i == 0) a.path.moveTo(a.X(px), a.Y(py)); else a.path.lineTo(a.X(px), a.Y(py));
                }
                a.line.setColor(0xf0f3f0e6); a.line.setStrokeWidth(a.S(3)); c.drawPath(a.path, a.line);
                if (b == 1) { a.textL(c, "lows", p.left, p.bottom + 14, 10, 0xaaf3f0e6); a.textL(c, "highs", p.right - 30, p.bottom + 14, 10, 0xaaf3f0e6); }
            }
            String[] gl = { "sine", "saw", "pulse", "twin", "smooth", "use chalk" };
            for (int i = 0; i < gl.length; i++) { final int fi = i; button(c, gl[i], 70 + i * 66, 470, 16, ShopArt.MINT, new Runnable() { public void run() { act.chalkPreset(fi); } }); }
            String[] el = { "flat", "smile", "air", "warm", "radio", "smooth" };
            for (int i = 0; i < el.length; i++) { final int fi = i; button(c, el[i], 532 + i * 66, 470, 16, ShopArt.LILAC, new Runnable() { public void run() { act.eqPreset(fi); } }); }
        }
        int drawing = -1;
        @Override boolean touchDown(float x, float y) { for (int b = 0; b < 2; b++) if (plots[b].contains(x, y)) { drawing = b; drawAt(x, y); return true; } return false; }
        @Override boolean touchMove(float x, float y) { if (drawing < 0) return false; drawAt(x, y); return true; }
        @Override boolean touchUp(float x, float y) { if (drawing < 0) return false; drawing = -1; return true; }
        void drawAt(float x, float y) {
            RectF p = plots[drawing];
            int i = Math.max(0, Math.min(23, Math.round((x - p.left) / p.width() * 23)));
            float v = Math.max(0, Math.min(1, 1 - (y - p.top) / p.height()));
            act.P((drawing == 0 ? "ck" : "eq") + i).set(v);
            if (drawing == 0) act.P("grshape").set(6);
        }
    }

    // ============================================================================ the gumball machine (every control)
    static class Gumballs extends Page {
        static final String[] GROUPS = { "smear", "pitch", "grains", "reverb", "shop", "machine", "pumps", "weather", "burst" };
        static final int[] HUES = { ShopArt.BLUE, ShopArt.YELLOW, ShopArt.MINT, ShopArt.LILAC, ShopArt.PINK, ShopArt.ORANGE, ShopArt.TEAL, ShopArt.BLUE, ShopArt.PINK };
        static final String[][] PARAMS = {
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
        Gumballs(Context c, BalloonActivity act) { super(c, act); }
        @Override String title() { return "gumballs"; }
        @Override void paint(Canvas c) {
            float rh = 49;
            for (int g = 0; g < GROUPS.length; g++) {
                float cy = 98 + g * rh;
                a.textL(c, GROUPS[g], 30, cy + 5, 13, ShopArt.HUE[HUES[g]]);
                for (int i = 0; i < PARAMS[g].length; i++) {
                    Param p = act.P(PARAMS[g][i]);
                    String lab = p.label.toLowerCase().replace("smear ", "").replace("grain ", "").replace("reverb ", "").replace("spectral ", "");
                    gum(c, PARAMS[g][i], 140 + i * 58, cy - 4, 15, HUES[g], lab.length() > 11 ? lab.substring(0, 10) + "…" : lab);
                }
            }
        }
    }

    // ============================================================================ the library (help)
    static class Library extends Page {
        String[] lines;
        Library(Context c, BalloonActivity act, String[] lines) { super(c, act); this.lines = lines; }
        @Override String title() { return "the library"; }
        @Override void paint(Canvas c) {
            // a parchment page
            a.fill.setColor(0xfff7efdc); a.rect(c, 120, 80, 840, 520); c.drawRoundRect(a.rf, a.S(12), a.S(12), a.fill);
            a.line.setColor(0xffcbb48a); a.line.setStrokeWidth(a.S(2)); c.drawRoundRect(a.rf, a.S(12), a.S(12), a.line);
            a.textL(c, "how to play the balloon shop", 150, 122, 20, 0xff6b3f8f);
            float y = 156;
            for (String s : lines) {
                int k = s.indexOf(" — ");
                if (k > 0) {
                    a.textL(c, s.substring(0, k), 150, y, 12.5f, 0xffc2386b);
                    a.textL(c, s.substring(k + 3), 380, y, 12, 0xff3a2a4c);
                } else a.textL(c, s, 150, y, 12, 0xff3a2a4c);
                y += 30;
            }
            a.owl(c, 880, 440, time, 1.3f);
            a.textC(c, "hoot keeps the library", 880, 532, 10, ShopArt.alpha(ShopArt.BLUSH, 0.7f));
        }
    }
}
