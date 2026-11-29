package com.femi.tafel.apps;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.view.MotionEvent;
import android.view.View;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import java.util.ArrayList;

/**
 * The Balloon Shop room, laid out for the 1280x800 tablet and fingers (design space 960 x 537, ~1.33x on screen),
 * drawn in the shop's own style (ShopArt). Top: the card (presets, scale, bypass), the weather row, the store sign,
 * gumballs, the burst cloud, help / reset / pop sounds. Middle: the balloons on their strings to the bows. Bottom:
 * the pop pump with Rosie's cart, the helium tank on its rail, the easel, the pincushion, the effects wand, the catch pump.
 * Rosie (an original shopkeeper) reacts to the weather; Marvello (an original magician) visits on surprise zaps.
 */
public class BalloonScene extends View {
    static final float DW = 960, DH = 537;
    static final int BLUE = ShopArt.BLUE, YELLOW = ShopArt.YELLOW, PINK = ShopArt.PINK, MINT = ShopArt.MINT, LILAC = ShopArt.LILAC, ORANGE = ShopArt.ORANGE, TEAL = ShopArt.TEAL;
    static final int[] HUE = ShopArt.HUE;

    final BalloonActivity act;
    final float[] st;
    final ShopArt a = new ShopArt();
    long last, lastTouch = System.currentTimeMillis();
    float time;
    float magicianT = -1, lastZap;
    float coldTime;

    public BalloonScene(Context c, BalloonActivity act, float[] st) { super(c); this.act = act; this.st = st; }

    // ============================================================================ the model
    static class B {
        Param p; int hue; String label; float hx, hy; float x, y, vx, vy; boolean held, flying, moved, spread; int pid = -1;
        long downAt, lastTap; float downX, downY, lastX, lastY, startNorm, startDist; long lastT; int anchor;
        float inflate() { return p.curve == Param.BOOL ? (p.on() ? 1 : 0.15f) : p.norm(); }
        boolean isSwitch() { return p.curve == Param.BOOL; }
        boolean isSetting() { return p.curve == Param.INT; }
    }
    static class Anchor { float x, y; int hue; boolean box; String name; Anchor(float x, float y, int hue, boolean box, String n) { this.x = x; this.y = y; this.hue = hue; this.box = box; name = n; } }
    final ArrayList<B> balloons = new ArrayList<B>();
    final ArrayList<Anchor> anchors = new ArrayList<Anchor>();

    void populate() {
        balloons.clear();
        anchors.clear();
        anchors.add(new Anchor(130, 392, BLUE, false, "smear"));
        anchors.add(new Anchor(300, 392, YELLOW, false, "pitch"));
        anchors.add(new Anchor(500, 392, MINT, false, "grains"));
        anchors.add(new Anchor(715, 392, LILAC, false, "reverb"));
        anchors.add(new Anchor(602, 392, PINK, false, ""));
        anchors.add(new Anchor(836, 392, TEAL, false, ""));
        add(0, "sgmix", "spectral\nsmear", 92, 150);
        add(0, "sgsmear", "smear\nlength", 60, 250);
        add(0, "sgtilt", "spectral\ntilt", 150, 228);
        add(0, "sgfreeze", "spectral\nfreeze", 120, 318);
        add(1, "psshift", "shift", 238, 142);
        add(1, "psmix", "pitch\nmix", 300, 240);
        add(1, "psfb", "pitch\nfeedback", 360, 160);
        add(2, "grmix", "grain\nmix", 432, 118);
        add(2, "grsize", "grain\nsize", 500, 108);
        add(2, "grdensity", "density", 568, 120);
        add(2, "grpos", "position", 420, 198);
        add(2, "grposrand", "position\nrandom", 488, 192);
        add(2, "grpan", "random\npan", 556, 200);
        add(2, "grshape", "shape", 622, 168);
        add(2, "grrev", "reverse", 432, 278);
        add(2, "groct", "octave", 498, 276);
        add(2, "grrandoct", "random\noctave", 562, 280);
        add(2, "grfreeze", "freeze", 466, 344);
        add(2, "grfade", "freeze\nfade", 534, 344);
        add(3, "rvdecay", "decay", 700, 160);
        add(3, "rvmix", "verb\nmix", 742, 236);
        add(4, "fb", "main\nfeedback", 610, 300);
        add(5, "frozenvol", "frozen\nvolume", 808, 250);
        add(5, "pumpvol", "pluck\nvolume", 868, 196);
        int box = 0;
        if (act.P("stut_on").on()) {
            Anchor an = new Anchor(176 + 70 * box++, 470, ORANGE, true, "gumballs");
            anchors.add(an);
            int ai = anchors.size() - 1;
            String[] ps = { "stutter", "bounce", "cutup", "sway" };
            for (int i = 0; i < 4; i++) add(ai, ps[i], ps[i], 70 + 52 * i, 360 - 18 * (i % 2));
        }
        for (int e = 0; e < 11; e++) {
            if (!act.P("st" + e + "_own").on()) continue;
            Anchor an = new Anchor(Math.min(560, 176 + 70 * box++), 470, (e % 2 == 0) ? ORANGE : YELLOW, true, BalloonActivity.STORE[e]);
            anchors.add(an);
            int ai = anchors.size() - 1;
            String[] suff = { "c1", "c2", "lvl", "wid" };
            for (int i = 0; i < 4; i++) {
                Param p = act.P("st" + e + "_" + suff[i]);
                String l = p.label.toLowerCase().replace(BalloonActivity.STORE[e] + " ", "");
                add(ai, "st" + e + "_" + suff[i], BalloonActivity.STORE[e] + "\n" + l, an.x - 70 + 46 * i, 330 + 20 * (i % 2) - 25 * (box % 2));
            }
        }
    }

    void add(int anchor, String param, String label, float x, float y) {
        B b = new B();
        b.p = act.P(param); b.anchor = anchor; b.hue = anchors.get(anchor).hue; b.label = label;
        b.hx = x; b.hy = y; b.x = x; b.y = y;
        balloons.add(b);
    }

    float rxOf(B b) { float s = 0.68f + 0.32f * Math.max(0, Math.min(1, b.inflate())); return 33 * s; }

    // ============================================================================ layout of the fixed things
    static final String[] SLOT_NAMES = { "cloudy", "rain", "snow", "heatwave", "fog", "wind", "hail", "aurora", "twister", "auto" };
    static final String[] SLOT_PARAM = { "clouds", "rain", "snow", "heat", "fog", "wind", "hail", "aurora", "twister", "autoweather" };
    RectF slot(int i) { return new RectF(198 + 52 * i, 2, 198 + 52 * i + 52, 66); }
    final RectF card = new RectF(6, 6, 188, 70), storeSign = new RectF(726, 8, 848, 42), gumR = new RectF(726, 46, 848, 70),
            burstR = new RectF(856, 2, 956, 70), popsR = new RectF(880, 84, 958, 112), helpR = new RectF(880, 116, 958, 144),
            resetR = new RectF(880, 148, 958, 176), effectsR = new RectF(646, 462, 694, 510), badge = new RectF(760, 470, 846, 494);
    final float popX = 46, catchX = 912, pumpTop = 420;
    final float railL = 276, railR = 388;
    final float easelL = 440, easelT = 418, easelW = 120;
    final float pinX = 600, pinY = 470;
    final float[][] caughtPos = { { 820, 118 }, { 778, 150 }, { 870, 268 }, { 40, 120 }, { 190, 100 }, { 760, 318 } };

    // ============================================================================ drawing
    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        a.fit(w, h, DW, DH);
        long now = System.currentTimeMillis();
        float dt = last == 0 ? 0.033f : Math.min(0.1f, (now - last) / 1000f);
        last = now;
        time += dt;
        if (balloons.isEmpty()) populate();
        background(c, w, h);
        weatherVeils(c, w, h);
        tank(c);
        pump(c, popX, false);
        pump(c, catchX, true);
        pumpBalloons(c);
        a.rosie(c, 222, 478, mood(dt), time, 1.0f);
        a.cart(c, 150, 466, time, 1.0f);
        a.easel(c, easelL, easelT, easelW, true);
        chalkCurve(c);
        a.textC(c, "grains + eq", easelL + easelW / 2, DH - 1, 9, ShopArt.alpha(ShopArt.BLUSH, 0.65f));
        pincushion(c);
        step(dt);
        for (B b : balloons) string(c, b);
        for (Anchor an : anchors) { if (an.box) a.giftBox(c, an.x, an.y, an.hue, 1.1f); else a.bow(c, an.x, an.y, an.hue, 1.1f); }
        for (B b : balloons) balloonFor(c, b);
        caught(c);
        topRow(c);
        rightColumn(c);
        effects(c);
        magician(c, dt);
        burst(c, w, h);
        if (pinDrag) pin(c, pinSX, pinSY);
        postInvalidateDelayed(33);
    }

    /** Rosie's mood from the weather and what just happened */
    int mood(float dt) {
        float snow = st[6], heat = st[7], rain = st[2], pop = st[16], burst = st[14], helium = st[3];
        coldTime = snow > 0.3f ? coldTime + dt : Math.max(0, coldTime - dt * 2);
        if (burst > 0.2f) return 7;
        if (pop > 0.4f) return 6;
        if (snow > 0.3f) return coldTime > 60 ? 1 : 4;
        if (heat > 0.3f) return rain > 0.2f ? 3 : 2;
        if (rain > 0.2f) return 3;
        if (helium > 0.4f) return 8;
        if (System.currentTimeMillis() - lastTouch > 120000) return 5;
        return 0;
    }

    void background(Canvas c, float w, float h) {
        // an original evening: deep sky, stars, two lines of hills, little lit houses and a lamp post
        a.fill.setShader(new LinearGradient(0, 0, 0, h, ShopArt.DEEP, ShopArt.brighter(ShopArt.DEEP, 0.45f), Shader.TileMode.CLAMP));
        c.drawRect(0, 0, w, h, a.fill);
        a.fill.setShader(null);
        for (int i = 0; i < 46; i++) {
            float tw = 0.5f + 0.5f * (float) Math.sin(time * 1.3f + i);
            a.fill.setColor(ShopArt.alpha(0xffffffff, 0.07f + 0.17f * tw));
            c.drawCircle(a.X(i * 97 % 960), a.Y(70 + i * 53 % 180), a.S(1 + (i % 3) * 0.5f), a.fill);
        }
        a.path.reset();
        a.path.moveTo(a.X(0), a.Y(350)); a.path.cubicTo(a.X(160), a.Y(270), a.X(330), a.Y(300), a.X(470), a.Y(340));
        a.path.cubicTo(a.X(640), a.Y(385), a.X(780), a.Y(270), a.X(960), a.Y(320)); a.path.lineTo(a.X(960), a.Y(537)); a.path.lineTo(a.X(0), a.Y(537)); a.path.close();
        a.fill.setColor(0xff26334a); c.drawPath(a.path, a.fill);
        a.path.reset();
        a.path.moveTo(a.X(0), a.Y(400)); a.path.cubicTo(a.X(240), a.Y(360), a.X(490), a.Y(420), a.X(690), a.Y(385));
        a.path.cubicTo(a.X(820), a.Y(365), a.X(910), a.Y(392), a.X(960), a.Y(385)); a.path.lineTo(a.X(960), a.Y(537)); a.path.lineTo(a.X(0), a.Y(537)); a.path.close();
        a.fill.setColor(0xff2d4a46); c.drawPath(a.path, a.fill);
        float[][] houses = { { 18, 300, 62, 52 }, { 88, 292, 46, 62 }, { 790, 288, 70, 62 }, { 872, 298, 54, 52 } };
        for (float[] hs : houses) {
            a.fill.setColor(0xff3a3550); a.rect(c, hs[0], hs[1], hs[0] + hs[2], hs[1] + hs[3]); c.drawRect(a.rf, a.fill);
            a.path.reset();
            a.path.moveTo(a.X(hs[0] - 6), a.Y(hs[1])); a.path.lineTo(a.X(hs[0] + hs[2] / 2), a.Y(hs[1] - hs[3] * 0.55f)); a.path.lineTo(a.X(hs[0] + hs[2] + 6), a.Y(hs[1])); a.path.close();
            a.fill.setColor(0xff57415f); c.drawPath(a.path, a.fill);
            a.fill.setColor(0xffffd98a);
            a.rect(c, hs[0] + hs[2] * 0.2f, hs[1] + hs[3] * 0.3f, hs[0] + hs[2] * 0.42f, hs[1] + hs[3] * 0.55f); c.drawRect(a.rf, a.fill);
            a.rect(c, hs[0] + hs[2] * 0.58f, hs[1] + hs[3] * 0.3f, hs[0] + hs[2] * 0.8f, hs[1] + hs[3] * 0.55f); c.drawRect(a.rf, a.fill);
        }
        a.fill.setShader(new LinearGradient(0, a.Y(470), 0, a.Y(537), 0x00000000, 0x55000000, Shader.TileMode.CLAMP));
        c.drawRect(0, a.Y(470), w, h, a.fill);
        a.fill.setShader(new RadialGradient(a.X(480), a.Y(320), a.S(470), ShopArt.alpha(ShopArt.DUSTY, 0.07f), 0x00000000, Shader.TileMode.CLAMP));
        c.drawRect(0, 0, w, h, a.fill);
        a.fill.setShader(null);
    }

    void weatherVeils(Canvas c, float w, float h) {
        float rain = st[2], helium = st[3], clouds = st[4], snow = st[6], heat = st[7], fog = st[8], flash = st[35];
        if (rain > 0) {
            a.fill.setColor(ShopArt.alpha(0xff070b14, 0.38f * rain)); c.drawRect(0, 0, w, h, a.fill);
            float drop = 20 + 70 * rain;
            float[] xs = { 90, 250, 420, 590, 760 };
            for (int i = 0; i < 5; i++) a.cloud(c, xs[i] + 14 * (float) Math.sin(time * 0.12f + i), drop + (i * 37) % 23, 1.2f + 0.2f * (i % 3), 1);
            a.line.setStrokeWidth(a.S(1.4f)); a.line.setColor(ShopArt.alpha(0xffbcd6ff, 0.5f * rain));
            for (int i = 0; i < 70; i++) { float x = (i * 151 + time * 40) % 960, y = (i * 83 + time * 520) % 537; c.drawLine(a.X(x), a.Y(y), a.X(x - 3), a.Y(y + 13), a.line); }
        }
        if (clouds > 0) { a.fill.setColor(ShopArt.alpha(0xff0d1220, 0.16f * clouds)); c.drawRect(0, 0, w, h, a.fill); }
        if (snow > 0) {
            a.fill.setColor(ShopArt.alpha(0xffcfe6ff, 0.06f + 0.1f * snow)); c.drawRect(0, 0, w, h, a.fill);
            a.fill.setColor(ShopArt.alpha(0xffffffff, 0.8f * Math.min(1, snow * 3)));
            for (int i = 0; i < 60; i++) { float x = Math.abs((i * 131 + 20 * (float) Math.sin(time + i)) % 960), y = (i * 71 + time * 30) % 537; c.drawCircle(a.X(x), a.Y(y), a.S(2), a.fill); }
            a.fill.setColor(ShopArt.alpha(0xfff2f6ff, Math.min(1, snow))); c.drawRect(0, a.Y(537 - 12 * snow), w, h, a.fill);
        }
        if (heat > 0) {
            a.line.setColor(ShopArt.alpha(0xffffc46a, 0.25f * heat)); a.line.setStrokeWidth(a.S(2));
            for (int r = 0; r < 6; r++) {
                a.path.reset();
                for (int j = 0; j <= 40; j++) { float x = j * 960 / 40f, y = 90 + r * 60 + 6 * (float) Math.sin(j * 0.6f + time * 3 + r); if (j == 0) a.path.moveTo(a.X(x), a.Y(y)); else a.path.lineTo(a.X(x), a.Y(y)); }
                c.drawPath(a.path, a.line);
            }
        }
        if (fog > 0) { a.fill.setColor(ShopArt.alpha(0xffdfe6f0, 0.32f * fog)); c.drawRect(0, 0, w, h, a.fill); }
        if (helium > 0) { a.fill.setShader(new RadialGradient(a.X(130), a.Y(300), a.S(380), ShopArt.alpha(0xffd8f3ff, 0.10f * helium), 0x00d8f3ff, Shader.TileMode.CLAMP)); c.drawRect(0, 0, w, h, a.fill); a.fill.setShader(null); }
        if (flash > 0.05f) { a.fill.setColor(ShopArt.alpha(0xffffffff, 0.5f * flash)); c.drawRect(0, 0, w, h, a.fill); }
        float rb = st[13], au = st[12];
        if (rb > 0.01f) for (int b = 0; b < 7; b++) {
            a.line.setColor(ShopArt.alpha(ShopArt.RAINBOW[b], 0.55f * Math.min(1, rb * 2))); a.line.setStrokeWidth(a.S(9));
            a.rect(c, 480 - 330 + b * 10, 340 - 270 + b * 10, 480 + 330 - b * 10, 340 + 270 - b * 10); c.drawArc(a.rf, 180, 180, false, a.line);
        }
        if (au > 0.01f) {
            int[] cols = { 0xff4cffa0, 0xff59e0ff, 0xffa77bff, 0xff4cffa0 };
            for (int j = 0; j < 4; j++) {
                float x0 = 90 + j * 210 + 30 * (float) Math.sin(time * 0.2f + j);
                a.fill.setShader(new LinearGradient(0, a.Y(70), 0, a.Y(260), ShopArt.alpha(cols[j], 0.32f * au * (0.5f + 0.5f * (float) Math.sin(time * 0.4f + j))), 0x00000000, Shader.TileMode.CLAMP));
                a.rect(c, x0, 70, x0 + 160, 260); c.drawRect(a.rf, a.fill);
            }
            a.fill.setShader(null);
        }
    }

    void balloonFor(Canvas c, B b) {
        String v;
        if (b.isSwitch()) v = b.p.on() ? "on" : "off";
        else if (b.p.name.equals("grshape")) v = BalloonActivity.SHAPES[Math.round(b.p.get())];
        else v = b.p.format(b.p.get());
        float frost = st[6] > 0.5f ? st[6] : 0, wet = st[2] > 0.3f ? st[2] : 0;
        a.balloon(c, b.x, b.y, rxOf(b), b.hue, b.label, v, b.held, frost, 0, wet, 9.5f);
    }

    void string(Canvas c, B b) {
        Anchor an = anchors.get(b.anchor);
        float rx = rxOf(b), kx = b.x, ky = b.y + rx * 1.18f + Math.max(3, rx * 0.18f);
        float dist = (float) Math.hypot(an.x - kx, an.y - ky), len = 300;
        float slack = Math.max(0, len - dist);
        float mx = (kx + an.x) / 2, my = Math.min(534, (ky + an.y) / 2 + (float) Math.sqrt(slack * (len + dist)) * 0.5f);
        a.path.reset(); a.path.moveTo(a.X(kx), a.Y(ky)); a.path.quadTo(a.X(mx), a.Y(my), a.X(an.x), a.Y(an.y));
        a.line.setStrokeWidth(a.S(1.6f)); a.line.setColor(0xcc6c6478); c.drawPath(a.path, a.line);
        a.line.setStrokeWidth(a.S(0.7f)); a.line.setColor(0x8ceae4f0); c.drawPath(a.path, a.line);
    }

    boolean pumpHeld, catchHeld;

    /** a hand pump (after BalloonEditor::drawPump), bigger for fingers */
    void pump(Canvas c, float nozzleX, boolean sound) {
        float baseX = nozzleX, floorY = DH - 8, nozzleY = pumpTop;
        float bx = baseX - 16, by = nozzleY + 26, bw = 32, bh = floorY - by - 6;
        int col = sound ? 0xff1aa7a9 : 0xffe8537f;
        boolean holding = sound ? catchHeld : pumpHeld;
        a.fill.setColor(0x59000000); a.rect(c, baseX - 36, floorY - 4, baseX + 36, floorY + 4); c.drawOval(a.rf, a.fill);
        a.fill.setColor(0xff2b3247); a.rect(c, baseX - 28, floorY - 8, baseX + 28, floorY); c.drawRoundRect(a.rf, a.S(3), a.S(3), a.fill);
        float pumpY = holding ? 10 * (0.5f + 0.5f * (float) Math.sin(time * 9)) : 0, rodTop = by - 26 + pumpY;
        a.fill.setColor(0xffb7bfd3); a.rect(c, baseX - 2, rodTop, baseX + 2, by + 2); c.drawRect(a.rf, a.fill);
        a.fill.setColor(0xff2b3247); a.rect(c, baseX - 19, rodTop - 4.5f, baseX + 19, rodTop + 4.5f); c.drawRoundRect(a.rf, a.S(4), a.S(4), a.fill);
        a.rect(c, bx, by, bx + bw, by + bh);
        a.fill.setShader(new LinearGradient(a.rf.left, 0, a.rf.right, 0, ShopArt.brighter(col, 0.35f), ShopArt.darker(col, 0.6f), Shader.TileMode.CLAMP));
        c.drawRoundRect(a.rf, a.S(8), a.S(8), a.fill); a.fill.setShader(null);
        a.fill.setColor(0x8cffffff); a.rect(c, bx + 5, by + 8, bx + 9, by + bh - 10); c.drawRoundRect(a.rf, a.S(2), a.S(2), a.fill);
        if (sound) {
            a.fill.setColor(0xff0d2a33); c.drawCircle(a.X(baseX), a.Y(by + 24), a.S(9), a.fill);
            a.line.setColor(0x66ffffff); a.line.setStrokeWidth(a.S(1));
            for (int i = -1; i <= 1; i++) c.drawLine(a.X(baseX - 6), a.Y(by + 24 + i * 3.5f), a.X(baseX + 6), a.Y(by + 24 + i * 3.5f), a.line);
        }
        a.textC(c, sound ? "hold: catch" : "hold: pump", baseX + (sound ? -6 : 6), nozzleY - 4 + (holding ? -60 : 0) + 0 * bh, 10.5f, holding ? ShopArt.BLUSH : ShopArt.alpha(ShopArt.BLUSH, 0.85f));
    }

    void pumpBalloons(Canvas c) {
        float pf = st[15], cf = st[17];
        if (pf > 0.01f || pumpHeld) { float rx = 10 + 34 * pf; a.balloon(c, popX, pumpTop - rx * 1.3f, rx, PINK, pumpHeld ? semis(st[39]) : "", "", false, 0, 0, 0, 10); }
        if (st[16] > 0.3f) for (int i = 0; i < 16; i++) {
            a.fill.setColor(ShopArt.alpha(ShopArt.RAINBOW[i % 7], st[16]));
            double an = i * 0.4; float r = (1 - st[16]) * 120;
            c.drawCircle(a.X(popX + (float) Math.cos(an) * r), a.Y(pumpTop - 40 + (float) Math.sin(an) * r), a.S(3), a.fill);
        }
        if (catchHeld || cf > 0.01f) {
            float rx = 10 + 34 * cf, murk = (1 - (float) Math.pow(cf, 0.85f)) * 0.85f;
            a.balloon(c, catchX, pumpTop - rx * 1.3f, rx, TEAL, semis(act.P("nextpitch").get()), "", false, 0, murk, 0, 11);
            a.fill.setColor(ShopArt.alpha(0xffff4a4a, 0.6f + 0.4f * (float) Math.sin(time * 8)));
            c.drawCircle(a.X(catchX + rx * 0.55f), a.Y(pumpTop - rx * 1.3f - rx * 0.65f), a.S(4), a.fill);
        }
        a.rect(c, badge.left, badge.top, badge.right, badge.bottom);
        a.fill.setColor(0x59000000); c.drawRoundRect(a.rf, a.S(12), a.S(12), a.fill);
        a.line.setColor(ShopArt.alpha(HUE[TEAL], 0.7f)); a.line.setStrokeWidth(a.S(1.2f)); c.drawRoundRect(a.rf, a.S(12), a.S(12), a.line);
        a.textC(c, "next " + semis(act.P("nextpitch").get()), badge.centerX(), badge.centerY() + 4, 11, ShopArt.BLUSH);
    }

    static String semis(float s) { int v = Math.round(s); return v == 0 ? "0" : (v > 0 ? "+" + v : String.valueOf(v)); }

    float tankX() { return railL + (railR - railL) * act.P("canister").get(); }

    /** the helium tank on its rail, its hose to the first bow (after BalloonEditor::drawTank) */
    void tank(Canvas c) {
        float y = DH - 9, x0 = railL + 8, x1 = railR + 46 - 8;
        a.fill.setColor(0x59000000); a.rect(c, x0, y - 2.5f, x1, y + 2.5f); c.drawRoundRect(a.rf, a.S(2), a.S(2), a.fill);
        float kk = act.P("canister").get();
        a.textL(c, "< thru fx", x0 - 50, y + 3, 9, ShopArt.alpha(ShopArt.BLUSH, 0.35f + 0.5f * (1 - kk)));
        a.textL(c, "out >", x1 + 4, y + 3, 9, ShopArt.alpha(ShopArt.BLUSH, 0.35f + 0.5f * kk));
        float tx = tankX();
        Anchor bow = anchors.isEmpty() ? new Anchor(130, 392, 0, false, "") : anchors.get(0);
        float bodyX = tx + 2, bodyY = 450, bw = 42, bh = 64;
        float nx = bodyX + bw / 2 + 12, ny = bodyY - 12;
        a.path.reset(); a.path.moveTo(a.X(nx), a.Y(ny));
        a.path.cubicTo(a.X(nx + 30), a.Y(ny - 30), a.X(bow.x + 60), a.Y(bow.y + 40), a.X(bow.x + 6), a.Y(bow.y + 4));
        a.line.setColor(0xff3e4a68); a.line.setStrokeWidth(a.S(4)); c.drawPath(a.path, a.line);
        boolean he = act.P("helium").on();
        a.line.setColor(ShopArt.alpha(0xff8a9bc4, 0.6f + 0.4f * st[3])); a.line.setStrokeWidth(a.S(2)); c.drawPath(a.path, a.line);
        int tf = 0xffb9c6e0, tl = 0xff5c6b8c;
        a.rect(c, bodyX, bodyY, bodyX + bw, bodyY + bh);
        a.fill.setShader(new LinearGradient(a.rf.left, 0, a.rf.right, 0, ShopArt.brighter(tf, 0.2f), ShopArt.darker(tf, 0.35f), Shader.TileMode.CLAMP));
        c.drawRoundRect(a.rf, a.S(11), a.S(11), a.fill); a.fill.setShader(null);
        RectF body = new RectF(a.rf);
        a.fill.setColor(0xccffffff); a.rect(c, bodyX + 6, bodyY + 8, bodyX + 10, bodyY + bh - 10); c.drawRoundRect(a.rf, a.S(2), a.S(2), a.fill);
        a.line.setColor(tl); a.line.setStrokeWidth(a.S(1.4f)); c.drawRoundRect(body, a.S(11), a.S(11), a.line);
        a.textC(c, "He", bodyX + bw / 2, bodyY + 36, 15, tl);
        a.fill.setColor(tf); a.rect(c, bodyX + bw / 2 - 5, bodyY - 8, bodyX + bw / 2 + 5, bodyY + 1); c.drawRect(a.rf, a.fill);
        float vcx = bodyX + bw / 2, vcy = bodyY - 15;
        a.fill.setColor(he ? 0xff7fd96a : 0xffe8607a); c.drawCircle(a.X(vcx), a.Y(vcy), a.S(10), a.fill);
        a.line.setColor(tl); c.drawCircle(a.X(vcx), a.Y(vcy), a.S(10), a.line);
        for (int i = 0; i < 3; i++) { double an = time * (he ? 2 : 0) + i * Math.PI * 2 / 3; c.drawLine(a.X(vcx), a.Y(vcy), a.X(vcx + (float) Math.cos(an) * 8), a.Y(vcy + (float) Math.sin(an) * 8), a.line); }
        a.textC(c, he ? "helium: on" : "helium", bodyX + bw / 2, bodyY - 30, 10.5f, ShopArt.alpha(ShopArt.BLUSH, he ? 0.95f : 0.65f));
    }

    void chalkCurve(Canvas c) {
        RectF p = a.plot;
        a.path.reset();
        for (int i = 0; i < 24; i++) {
            float v = act.P("ck" + i).get(), px = p.left + p.width() * i / 23f, py = p.top + p.height() * (1 - v);
            if (i == 0) a.path.moveTo(a.X(px), a.Y(py)); else a.path.lineTo(a.X(px), a.Y(py));
        }
        a.line.setColor(0xccf3f0e6); a.line.setStrokeWidth(a.S(1.6f)); c.drawPath(a.path, a.line);
    }

    boolean pinDrag;
    float pinSX, pinSY;
    void pincushion(Canvas c) {
        float cx = pinX - 14, cy = pinY + 34;
        a.fill.setColor(0x59000000); a.rect(c, cx - 24, cy + 9, cx + 24, cy + 19); c.drawOval(a.rf, a.fill);
        a.fill.setShader(new RadialGradient(a.X(cx - 10), a.Y(cy - 9), a.S(32), 0xffff6b6b, 0xffa0182c, Shader.TileMode.CLAMP));
        a.rect(c, cx - 22, cy - 14, cx + 22, cy + 14); c.drawOval(a.rf, a.fill); a.fill.setShader(null);
        a.line.setColor(0x997a1022); a.line.setStrokeWidth(a.S(1));
        for (int i = -1; i <= 1; i++) c.drawLine(a.X(cx + i * 10), a.Y(cy - 11), a.X(cx + i * 12), a.Y(cy + 11), a.line);
        a.fill.setColor(0x8cffffff); a.rect(c, cx - 13, cy - 10, cx - 3, cy - 4); c.drawOval(a.rf, a.fill);
        a.fill.setColor(0xff3fae5a); a.path.reset();
        for (int i = 0; i < 10; i++) { double an = -Math.PI / 2 + i * Math.PI / 5; float r = i % 2 == 0 ? 10 : 3.5f; float px = cx + (float) Math.cos(an) * r, py = cy - 13 + (float) Math.sin(an) * r; if (i == 0) a.path.moveTo(a.X(px), a.Y(py)); else a.path.lineTo(a.X(px), a.Y(py)); }
        a.path.close(); c.drawPath(a.path, a.fill);
        if (!pinDrag) pin(c, a.X(pinX), a.Y(pinY));
        a.textC(c, "pin", cx, cy + 28, 10, ShopArt.alpha(ShopArt.BLUSH, 0.7f));
    }
    void pin(Canvas c, float sx, float sy) {
        a.line.setColor(0xffd8dbe4); a.line.setStrokeWidth(a.S(2.2f)); c.drawLine(sx, sy, sx - a.S(15), sy + a.S(30), a.line);
        a.fill.setColor(0xffe2304a); c.drawCircle(sx, sy, a.S(8), a.fill);
        a.fill.setColor(0xb3ffffff); c.drawCircle(sx - a.S(2.5f), sy - a.S(2.5f), a.S(2.2f), a.fill);
    }

    float cpX(int i) { return caughtPos[i][0] + 8 * (float) Math.sin(time * 0.5f + i); }
    float cpY(int i) { return caughtPos[i][1] + 6 * (float) Math.sin(time * 0.7f + i * 2); }
    void caught(Canvas c) {
        for (int i = 0; i < 6; i++) {
            float mode = st[50 + i];
            if (mode == 0) continue;
            float x = cpX(i), y = cpY(i), size = st[56 + i], lvl = st[19 + i];
            float rx = 16 + 16 * Math.min(1, size);
            a.line.setColor(0x99eae4f0); a.line.setStrokeWidth(a.S(0.8f));
            c.drawLine(a.X(x), a.Y(y + rx * 1.3f), a.X(x + 4), a.Y(y + rx * 1.3f + 40), a.line);
            float murk = mode == 1 ? (1 - (float) Math.pow(size, 0.85f)) * 0.85f : 0;
            a.balloon(c, x, y - 2 * Math.min(1, lvl * 4), rx * (mode == 3 ? 0.8f : 1), TEAL, semis(st[25 + i]), mode == 1 ? "catching" : "", lvl > 0.05f, 0, murk, 0, 11);
        }
    }

    void topRow(Canvas c) {
        // the card: presets and the scale (it waited above the top-left corner in the Mac app)
        a.rect(c, card.left, card.top, card.right, card.bottom);
        a.fill.setColor(0xfffff0f7); c.drawRoundRect(a.rf, a.S(8), a.S(8), a.fill);
        a.line.setColor(ShopArt.DUSTY); a.line.setStrokeWidth(a.S(1.5f)); c.drawRoundRect(a.rf, a.S(8), a.S(8), a.line);
        String pre = act.presetName();
        a.textL(c, pre.length() == 0 ? "the card · presets" : pre, card.left + 10, card.top + 24, 13, ShopArt.PLUM);
        a.textL(c, "scale: " + BalloonActivity.SCALES[Math.round(act.P("scale").get())], card.left + 10, card.top + 44, 11, ShopArt.ROSE);
        boolean byp = act.P("bypass").on();
        a.rect(c, card.right - 44, card.bottom - 20, card.right - 12, card.bottom - 6);
        a.fill.setColor(byp ? 0xffe8607a : 0xffd6c8d0); c.drawRoundRect(a.rf, a.S(7), a.S(7), a.fill);
        a.fill.setColor(0xffffffff); c.drawCircle(a.X(byp ? card.right - 19 : card.right - 37), a.Y(card.bottom - 13), a.S(6), a.fill);
        a.textL(c, byp ? "bypassed" : "bypass", card.right - 100, card.bottom - 9, 10, ShopArt.PLUM);
        // the weather row
        for (int i = 0; i < 10; i++) {
            RectF r = slot(i);
            boolean on = i == 8 ? st[10] > 0.01f : act.P(SLOT_PARAM[i]).on();
            if (on) {
                a.rect(c, r.left + 3, r.top + 1, r.right - 3, r.bottom - 1);
                a.fill.setColor(ShopArt.alpha(ShopArt.DUSTY, 0.22f)); c.drawRoundRect(a.rf, a.S(10), a.S(10), a.fill);
                a.line.setColor(ShopArt.alpha(ShopArt.DUSTY, 0.8f)); a.line.setStrokeWidth(a.S(1.2f)); c.drawRoundRect(a.rf, a.S(10), a.S(10), a.line);
            }
            a.weatherIcon(c, i, r.centerX(), r.top + 26, 36, on, time);
            String label = SLOT_NAMES[i];
            if (i == 2 && on && st[6] >= 0.99f) label = "frozen";
            if (i == 9 && on) label = BalloonActivity.SKY[Math.max(0, Math.min(9, Math.round(st[36])))];
            a.textC(c, label, r.centerX(), r.bottom - 6, 9, ShopArt.alpha(ShopArt.BLUSH, on ? 0.95f : 0.7f));
        }
        // the store sign
        a.rect(c, storeSign.left, storeSign.top, storeSign.right, storeSign.bottom);
        a.fill.setColor(ShopArt.PLUM); c.drawRoundRect(a.rf, a.S(6), a.S(6), a.fill);
        a.line.setColor(ShopArt.alpha(ShopArt.SIGN, 0.8f)); a.line.setStrokeWidth(a.S(1.5f)); c.drawRoundRect(a.rf, a.S(6), a.S(6), a.line);
        a.textC(c, "balloon store", storeSign.centerX() + 10, storeSign.centerY() + 5, 13, ShopArt.BLUSH);
        float bcx = storeSign.left + 14, bcy = storeSign.centerY() - 2 + 2 * (float) Math.sin(time * 1.7f);
        a.fill.setColor(HUE[LILAC]); a.rect(c, bcx - 6, bcy - 7.5f, bcx + 6, bcy + 7.5f); c.drawOval(a.rf, a.fill);
        a.fill.setColor(0xb3ffffff); c.drawCircle(a.X(bcx - 2), a.Y(bcy - 3), a.S(1.6f), a.fill);
        // gumballs: a little machine
        float gx = gumR.left + 14, gy = gumR.centerY();
        a.fill.setColor(0x38ffffff); c.drawCircle(a.X(gx), a.Y(gy - 2), a.S(10), a.fill);
        int[] gh = { PINK, YELLOW, MINT, BLUE, ORANGE };
        for (int j = 0; j < 5; j++) { double an = j * 1.2566 + 0.3 * Math.sin(time * 0.9); a.fill.setColor(HUE[gh[j]]); c.drawCircle(a.X(gx + 5 * (float) Math.cos(an)), a.Y(gy - 2 + 5 * (float) Math.sin(an)), a.S(3), a.fill); }
        a.line.setColor(0xccffffff); a.line.setStrokeWidth(a.S(1.2f)); c.drawCircle(a.X(gx), a.Y(gy - 2), a.S(10), a.line);
        a.textL(c, "gumballs", gumR.left + 30, gumR.centerY() + 4, 12, ShopArt.alpha(ShopArt.BLUSH, 0.9f));
        // the burst: a rainbow arching out of a little cloud
        float bx = burstR.centerX() + 6, by = burstR.centerY() + 2, sweep = 1.2f + 0.5f * (float) Math.sin(time * 1.3f);
        for (int j = 0; j < 7; j++) {
            float rr = 28 - j * 2.8f;
            a.rect(c, bx - rr, by - rr, bx + rr, by + rr);
            a.line.setColor(ShopArt.alpha(ShopArt.RAINBOW[j], 0.9f)); a.line.setStrokeWidth(a.S(3));
            c.drawArc(a.rf, (float) Math.toDegrees(-sweep), (float) Math.toDegrees(sweep * 1.2f), false, a.line);
        }
        a.cloud(c, bx - 14, by + 8, 0.38f, 0);
        a.textC(c, "burst", burstR.centerX(), burstR.bottom - 1, 10, ShopArt.alpha(ShopArt.BLUSH, 0.8f));
    }

    void rightColumn(Canvas c) {
        boolean on = act.P("sfx").on();
        a.token(c, popsR.left + 14, popsR.centerY(), 12, PINK, on);
        a.textL(c, on ? "pops on" : "pops off", popsR.left + 32, popsR.centerY() + 4, 11, ShopArt.alpha(ShopArt.BLUSH, 0.85f));
        float hb = helpR.left + 14, hy = helpR.centerY() + 1.5f * (float) Math.sin(time * 1.3f);
        a.fill.setColor(0xff6b3f8f); a.rect(c, hb - 11, hy - 13, hb + 11, hy + 13); c.drawRoundRect(a.rf, a.S(3), a.S(3), a.fill);
        a.fill.setColor(0xfffdf6e3); a.rect(c, hb + 7, hy - 11, hb + 11, hy + 11); c.drawRect(a.rf, a.fill);
        a.fill.setColor(0xffe5409a); c.drawCircle(a.X(hb - 1), a.Y(hy), a.S(4.5f), a.fill);
        a.textL(c, "help", helpR.left + 32, helpR.centerY() + 4, 11, ShopArt.alpha(ShopArt.BLUSH, 0.85f));
        float rx = resetR.left + 14, ry = resetR.centerY();
        a.line.setColor(ShopArt.alpha(ShopArt.BLUSH, 0.85f)); a.line.setStrokeWidth(a.S(2.2f));
        a.rect(c, rx - 8, ry - 8, rx + 8, ry + 8); c.drawArc(a.rf, -60, 300, false, a.line);
        a.textL(c, "reset", resetR.left + 32, resetR.centerY() + 4, 11, ShopArt.alpha(ShopArt.BLUSH, 0.85f));
    }

    void effects(Canvas c) {
        float cx = effectsR.centerX(), cy = effectsR.centerY();
        a.token(c, cx, cy, 22, TEAL, true);
        a.line.setColor(0xfff3f4fa); a.line.setStrokeWidth(a.S(3)); c.drawLine(a.X(cx - 9), a.Y(cy + 9), a.X(cx + 7), a.Y(cy - 7), a.line);
        a.fill.setColor(0xffffd65c); c.drawCircle(a.X(cx + 8), a.Y(cy - 8), a.S(3.5f), a.fill);
        a.textC(c, "the order", cx, effectsR.bottom + 16, 10, ShopArt.alpha(ShopArt.BLUSH, 0.8f));
    }

    void magician(Canvas c, float dt) {
        float z = st[37];
        if (z > 0.6f && lastZap <= 0.6f) magicianT = 0;
        lastZap = z;
        if (magicianT < 0) return;
        magicianT += dt;
        float alphaV = magicianT < 0.4f ? magicianT / 0.4f : magicianT > 3.6f ? Math.max(0, (4.2f - magicianT) / 0.6f) : 1;
        a.magician(c, 860, 470, time, alphaV, 1.1f);
        if (magicianT < 2.5f) { // zaps from the wand to a few balloons
            a.line.setColor(ShopArt.alpha(0xffffe15a, 0.8f * alphaV)); a.line.setStrokeWidth(a.S(2));
            for (int i = 0; i < Math.min(4, balloons.size()); i++) {
                B b = balloons.get((int) (i * 7 + magicianT * 3) % balloons.size());
                c.drawLine(a.X(898), a.Y(392), a.X(b.x), a.Y(b.y), a.line);
            }
        }
        if (magicianT > 4.2f) magicianT = -1;
    }

    void burst(Canvas c, float w, float h) {
        float ph = st[14];
        if (ph <= 0) return;
        if (ph < 1) {
            // the dive: a bright comet falling in from the sky, faster and faster, a rainbow trail behind it
            float e = ph * ph, x = 180 + 560 * ph, y = -40 + 280 * e;
            for (int j = 0; j < 7; j++) { a.line.setColor(ShopArt.alpha(ShopArt.RAINBOW[j], 0.7f)); a.line.setStrokeWidth(a.S(4)); c.drawLine(a.X(x - 150 * ph), a.Y(y - 75 * e + j * 4 - 40), a.X(x), a.Y(y + j * 4), a.line); }
            a.fill.setColor(0xffffffff); c.drawCircle(a.X(x), a.Y(y + 12), a.S(7), a.fill);
        } else {
            float p = Math.min(1, ph - 1);
            for (int j = 0; j < 7; j++) { float r = (80 + 820 * p) * (1 - j * 0.05f); a.line.setColor(ShopArt.alpha(ShopArt.RAINBOW[j], 0.6f * (1 - p))); a.line.setStrokeWidth(a.S(10)); c.drawCircle(a.X(480), a.Y(270), a.S(r), a.line); }
        }
    }

    // ============================================================================ physics + touch
    void step(float dt) {
        float gust = st[9], twist = st[10], snow = st[6], helium = st[3];
        for (B b : balloons) {
            if (b.held) continue;
            float tx = b.hx + gust * 40 + (float) Math.sin(time * 3 + b.hx * 0.05f) * twist * 70;
            float ty = b.hy - helium * 25 + 3 * (float) Math.sin(time * 0.9f + b.hx * 0.01f);
            if (b.flying) { b.x += b.vx * dt; b.y += b.vy * dt; b.vx *= 0.94f; b.vy *= 0.94f; if (Math.abs(b.vx) + Math.abs(b.vy) < 60) b.flying = false; }
            else if (snow < 0.9f) { b.vx += (tx - b.x) * 16 * dt; b.vy += (ty - b.y) * 16 * dt; b.vx *= 0.88f; b.vy *= 0.88f; b.x += b.vx * dt; b.y += b.vy * dt; }
        }
    }

    B hit(float x, float y) {
        B best = null; float bd = 1e9f;
        for (B b : balloons) {
            float r = Math.max(rxOf(b), 26) + 6, ddx = x - b.x, ddy = y - b.y, d = ddx * ddx + ddy * ddy;
            if (d < r * r * 1.4f && d < bd) { bd = d; best = b; }
        }
        return best;
    }
    B byPid(int pid) { for (B b : balloons) if (b.held && b.pid == pid) return b; return null; }

    int fingers, spreadPid = -1, pumpPid = -1, catchPid = -1, tankPid = -1, pinPid = -1;
    B spreadOwner;
    long lastCaughtTap, slotDownAt; int lastCaughtIdx = -1, slotDown = -1;

    final Runnable inflater = new Runnable() { public void run() {
        boolean any = false; long now = System.currentTimeMillis();
        for (B b : balloons) {
            if (!b.held || b.moved || b.spread || b.isSwitch() || b.isSetting()) continue;
            any = true;
            if (now - b.downAt < 350) continue;
            b.p.setNorm(b.p.norm() + (fingers >= 2 ? -0.012f : 0.012f));
        }
        if (any) postDelayed(this, 33);
    } };

    final Runnable slotLong = new Runnable() { public void run() { if (slotDown >= 0) { slotDown = -2; act.goPage(3); } } };

    int caughtAt(float x, float y) {
        for (int i = 0; i < 6; i++) { if (st[50 + i] == 0) continue; if (Math.abs(x - cpX(i)) < 36 && Math.abs(y - cpY(i)) < 42) return i; }
        return -1;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int ac = e.getActionMasked();
        lastTouch = System.currentTimeMillis();
        fingers = e.getPointerCount() - ((ac == MotionEvent.ACTION_UP || ac == MotionEvent.ACTION_POINTER_UP) ? 1 : 0);
        switch (ac) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                getParent().requestDisallowInterceptTouchEvent(true);
                int i = e.getActionIndex(), pid = e.getPointerId(i);
                float x = a.dx(e.getX(i)), y = a.dy(e.getY(i));
                for (int s = 0; s < 10; s++) if (slot(s).contains(x, y)) { slotDown = s; postDelayed(slotLong, 600); return true; }
                if (card.contains(x, y)) {
                    if (x > card.right - 104 && y > card.bottom - 26) { Param p = act.P("bypass"); p.set(p.on() ? 0 : 1); }
                    else if (y > card.top + 30) act.pickScaleDialog();
                    else act.presetMenuDialog();
                    return true;
                }
                if (storeSign.contains(x, y)) { act.goPage(1); return true; }
                if (gumR.contains(x, y)) { act.goPage(5); return true; }
                if (burstR.contains(x, y)) { Native.cmd(BalloonActivity.M, BalloonActivity.C_BURST, 0, 1, 1.6f, 0); return true; }
                if (popsR.contains(x, y)) { Param p = act.P("sfx"); p.set(p.on() ? 0 : 1); return true; }
                if (helpR.contains(x, y)) { act.showLibrary(); return true; }
                if (resetR.contains(x, y)) { act.resetShop(); populate(); return true; }
                if (effectsR.contains(x, y)) { act.goPage(2); return true; }
                if (badge.contains(x, y)) { act.pickNextPitch(); return true; }
                if (x > easelL && x < easelL + easelW && y > easelT) { act.goPage(4); return true; }
                if (Math.abs(x - popX) < 40 && y > pumpTop - 10) { pumpPid = pid; pumpHeld = true; Native.cmd(BalloonActivity.M, BalloonActivity.C_POP_DOWN); return true; }
                if (Math.abs(x - catchX) < 40 && y > pumpTop - 10) { catchPid = pid; catchHeld = true; Native.cmd(BalloonActivity.M, BalloonActivity.C_CATCH_DOWN); return true; }
                float tx = tankX();
                if (x > tx - 8 && x < tx + 56 && y > 420) {
                    if (y < 446) { Param p = act.P("helium"); p.set(p.on() ? 0 : 1); return true; }
                    tankPid = pid; return true;
                }
                if (Math.abs(x - pinX) < 30 && Math.abs(y - pinY - 12) < 38) { pinPid = pid; pinDrag = true; pinSX = e.getX(i); pinSY = e.getY(i); return true; }
                int ci = caughtAt(x, y);
                if (ci >= 0) {
                    long now = e.getEventTime();
                    if (ci == lastCaughtIdx && now - lastCaughtTap < 320) { Native.cmd(BalloonActivity.M, BalloonActivity.C_POP_CAUGHT, ci); lastCaughtIdx = -1; }
                    else { lastCaughtIdx = ci; lastCaughtTap = now; final int fi = ci; postDelayed(new Runnable() { public void run() { if (lastCaughtIdx == fi) { lastCaughtIdx = -1; act.retuneCaught(fi); } } }, 340); }
                    return true;
                }
                for (B b : balloons) if (b.held && !b.moved) {
                    float r = Math.max(rxOf(b), 30) * 2;
                    if (Math.abs(x - b.x) < r && Math.abs(y - b.y) < r) { b.spread = true; b.startNorm = b.p.norm(); b.startDist = Math.max(20, (float) Math.hypot(x - b.x, y - b.y)); spreadPid = pid; spreadOwner = b; return true; }
                }
                B b = hit(x, y);
                if (b == null) return true;
                b.held = true; b.pid = pid; b.moved = false; b.spread = false; b.flying = false;
                b.downAt = System.currentTimeMillis(); b.downX = x; b.downY = y; b.lastX = x; b.lastY = y; b.lastT = e.getEventTime(); b.vx = b.vy = 0;
                removeCallbacks(inflater); postDelayed(inflater, 33);
                return true;
            }
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < e.getPointerCount(); i++) {
                    int pid = e.getPointerId(i);
                    float x = a.dx(e.getX(i)), y = a.dy(e.getY(i));
                    if (pid == tankPid) { act.P("canister").set(Math.max(0, Math.min(1, (x - 23 - railL) / (railR - railL)))); continue; }
                    if (pid == pinPid) { pinSX = e.getX(i); pinSY = e.getY(i); continue; }
                    if (pid == spreadPid && spreadOwner != null) { spreadOwner.p.setNorm(spreadOwner.startNorm + ((float) Math.hypot(x - spreadOwner.x, y - spreadOwner.y) - spreadOwner.startDist) / 160f); continue; }
                    B b = byPid(pid);
                    if (b == null || b.spread) continue;
                    if (!b.moved && Math.hypot(x - b.downX, y - b.downY) > 10) b.moved = true;
                    if (b.moved) {
                        float dtt = Math.max(1, e.getEventTime() - b.lastT) / 1000f;
                        b.vx = 0.6f * b.vx + 0.4f * (x - b.lastX) / dtt; b.vy = 0.6f * b.vy + 0.4f * (y - b.lastY) / dtt;
                        b.x += x - b.lastX; b.y += y - b.lastY; b.lastX = x; b.lastY = y; b.lastT = e.getEventTime();
                    }
                }
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
            case MotionEvent.ACTION_CANCEL: {
                int i = e.getActionIndex(), pid = e.getPointerId(i);
                if (slotDown >= 0) { removeCallbacks(slotLong); act.toggleWeather(SLOT_PARAM[slotDown]); }
                slotDown = -1;
                if (ac == MotionEvent.ACTION_CANCEL || pid == pumpPid) { if (pumpHeld) Native.cmd(BalloonActivity.M, BalloonActivity.C_POP_UP); pumpHeld = false; pumpPid = -1; }
                if (ac == MotionEvent.ACTION_CANCEL || pid == catchPid) { if (catchHeld) Native.cmd(BalloonActivity.M, BalloonActivity.C_CATCH_UP); catchHeld = false; catchPid = -1; }
                if (pid == tankPid) tankPid = -1;
                if (pid == pinPid) { int ci = caughtAt(a.dx(pinSX), a.dy(pinSY + a.S(14))); if (ci >= 0) Native.cmd(BalloonActivity.M, BalloonActivity.C_POP_CAUGHT, ci); pinPid = -1; pinDrag = false; }
                if (pid == spreadPid) { spreadPid = -1; if (spreadOwner != null) spreadOwner.spread = false; spreadOwner = null; }
                B b = byPid(pid);
                if (b != null) {
                    b.held = false;
                    long now = System.currentTimeMillis();
                    if (b.moved) {
                        float speed = (float) Math.hypot(b.vx, b.vy);
                        if (speed > 1300) { b.flying = true; Native.cmd(BalloonActivity.M, BalloonActivity.C_BURST, b.x / DW * 2 - 1, Math.min(1.5f, speed / 1800f), 1.0f, 0); }
                    } else if (!b.spread && now - b.downAt < 300) {
                        if (now - b.lastTap < 320) { b.p.reset(); b.lastTap = 0; }
                        else {
                            b.lastTap = now;
                            if (b.isSwitch()) b.p.set(b.p.on() ? 0 : 1);
                            else if (b.isSetting()) { float v = b.p.get() + 1; if (v > b.p.max) v = b.p.min; b.p.set(v); }
                        }
                    }
                }
                if (ac == MotionEvent.ACTION_UP || ac == MotionEvent.ACTION_CANCEL) for (B q : balloons) q.held = false;
                return true;
            }
        }
        return true;
    }
}
