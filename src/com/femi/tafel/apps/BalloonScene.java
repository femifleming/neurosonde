package com.femi.tafel.apps;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.view.MotionEvent;
import android.view.View;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.ui.Theme;
import java.util.ArrayList;

/**
 * The Balloon Shop room, drawn the way the user's Mac app draws it (~/PinkiePiesBalloonShop/Source/PluginEditor.cpp:
 * the latex balloons, satin bows, strings, hand pumps, helium tank on its rail, easel, pincushion, the weather row, the
 * store sign, help / reset / burst / gumballs), in its 1060 x 600 design space scaled to the tablet.
 * The cartoon characters of the original are left out; an original balloon cart stands where one sat, and the
 * background is an original evening scene (no pictures from elsewhere).
 */
public class BalloonScene extends View {
    // ---- the original's colours
    static final int[] HUE = { 0xff2f8fe0, 0xffffcf2e, 0xffff5d9e, 0xff35cf92, 0xff9a6cf0, 0xffff8a2a, 0xff1fc4c6 }; // blue yellow pink mint lilac orange teal
    static final int BLUE = 0, YELLOW = 1, PINK = 2, MINT = 3, LILAC = 4, ORANGE = 5, TEAL = 6;
    static final int DEEP = 0xff1c2638, BLUSH = 0xfff6c9dc, DUSTY = 0xffe79ab9, ROSE = 0xffc26b93;
    static final int[] RAINBOW = { 0xffe0453a, 0xfff28c28, 0xfff6d53c, 0xff5bbf4a, 0xff3e8fd8, 0xff4b4bb8, 0xff8f55c8 };
    static final float DW = 1060, DH = 600;

    final BalloonActivity act;
    final float[] st;
    float k = 1, ox = 0, oy = 0;      // design -> screen
    long last;
    float time;

    final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG), text = new Paint(Paint.ANTI_ALIAS_FLAG);
    final Path path = new Path(), unitBody = new Path(), unitWin = new Path(), body = new Path(), win = new Path();
    final android.graphics.Matrix mtx = new android.graphics.Matrix();
    final RectF rf = new RectF();
    final Shader[] latex = new Shader[7], glow = new Shader[7], sheen = new Shader[7];

    public BalloonScene(Context c, BalloonActivity a, float[] st) {
        super(c);
        act = a;
        this.st = st;
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeCap(Paint.Cap.ROUND);
        line.setStrokeJoin(Paint.Join.ROUND);
        text.setTypeface(Theme.sansMed);
        // a latex balloon of radius 1 (rx), body 1.18 tall: round on top, tapering into the neck
        float rx = 1, ry = 1.18f;
        unitBody.moveTo(0, -ry);
        unitBody.cubicTo(rx * 0.58f, -ry, rx, -ry * 0.52f, rx, -ry * 0.02f);
        unitBody.cubicTo(rx, ry * 0.48f, rx * 0.42f, ry * 0.90f, rx * 0.08f, ry * 0.99f);
        unitBody.lineTo(-rx * 0.08f, ry * 0.99f);
        unitBody.cubicTo(-rx * 0.42f, ry * 0.90f, -rx, ry * 0.48f, -rx, -ry * 0.02f);
        unitBody.cubicTo(-rx, -ry * 0.52f, -rx * 0.58f, -ry, 0, -ry);
        unitBody.close();
        // the window-shaped highlight
        RectF w = new RectF(-0.21f, -0.13f, 0.21f, 0.13f);
        unitWin.addRoundRect(w, 0.1f, 0.1f, Path.Direction.CW);
        android.graphics.Matrix m = new android.graphics.Matrix();
        m.postRotate(-34.4f);
        m.postTranslate(-0.42f, -0.44f * ry);
        unitWin.transform(m);
        for (int h = 0; h < 7; h++) {
            int b = HUE[h];
            latex[h] = new RadialGradient(-0.35f, -0.40f * ry, 1.9f, new int[] { brighter(b, 0.38f), b, darker(b, 0.35f), darker(b, 0.85f) },
                    new float[] { 0, 0.42f, 0.8f, 1 }, Shader.TileMode.CLAMP);
            glow[h] = new RadialGradient(0.12f, 0.55f * ry, 0.85f, alpha(brighter(b, 0.7f), 0.45f), alpha(b, 0), Shader.TileMode.CLAMP);
            sheen[h] = new RadialGradient(-0.3f, -0.3f * ry, 0.9f, 0x33ffffff, 0x00ffffff, Shader.TileMode.CLAMP);
        }
    }

    // ---- colour helpers (JUCE brighter/darker approximations)
    static int brighter(int c, float a) { float t = Math.min(1, a / (1 + a)); return Theme.mix(c, 0xffffffff, t * 0.9f); }
    static int darker(int c, float a) { float t = Math.min(1, a / (1 + a)); return Theme.mix(c, 0xff000000, t); }
    static int alpha(int c, float a) { return (c & 0x00ffffff) | (Math.max(0, Math.min(255, (int) (a * 255))) << 24); }
    static int ink(int base) { return Theme.brightness(base) > 0.72f ? darker(base, 0.9f) : 0xffffffff; }

    float X(float x) { return ox + x * k; }
    float Y(float y) { return oy + y * k; }
    float dx(float sx) { return (sx - ox) / k; }
    float dy(float sy) { return (sy - oy) / k; }

    // ============================================================================ the model
    static class B {
        Param p; int hue; String label; float hx, hy; // home
        float x, y, vx, vy; boolean held, flying, moved, spread; int pid = -1;
        long downAt, lastTap; float downX, downY, lastX, lastY, startNorm, startDist; long lastT;
        int anchor;
        float inflate() { return p.curve == Param.BOOL ? (p.on() ? 1 : 0.15f) : p.norm(); }
        boolean isSwitch() { return p.curve == Param.BOOL; }
        boolean isSetting() { return p.curve == Param.INT; }
    }
    static class Anchor { float x, y; int hue; boolean box; String name; Anchor(float x, float y, int hue, boolean box, String n) { this.x = x; this.y = y; this.hue = hue; this.box = box; name = n; } }

    final ArrayList<B> balloons = new ArrayList<B>();
    final ArrayList<Anchor> anchors = new ArrayList<Anchor>();

    /** the balloons: (anchor index, param, label, home x, home y) */
    void populate() {
        balloons.clear();
        anchors.clear();
        anchors.add(new Anchor(233, 455, BLUE, false, "smear"));
        anchors.add(new Anchor(420, 455, YELLOW, false, "pitch"));
        anchors.add(new Anchor(608, 455, MINT, false, "grains"));
        anchors.add(new Anchor(795, 455, LILAC, false, "reverb"));
        anchors.add(new Anchor(598, 568, PINK, false, ""));
        anchors.add(new Anchor(857, 570, TEAL, false, ""));
        add(0, "sgmix", "spectral\nsmear", 248, 170);
        add(0, "sgtilt", "spectral\ntilt", 310, 250);
        add(0, "sgfreeze", "spectral\nfreeze", 310, 322);
        add(0, "sgsmear", "smear\nlength", 200, 255);
        add(1, "psshift", "shift", 297, 155);
        add(1, "psmix", "pitch\nmix", 430, 252);
        add(1, "psfb", "pitch\nfeedback", 505, 207);
        add(2, "grpos", "position", 460, 112);
        add(2, "grmix", "grain\nmix", 512, 117);
        add(2, "grsize", "grain\nsize", 546, 160);
        add(2, "grshape", "shape", 590, 122);
        add(2, "grdensity", "density", 593, 202);
        add(2, "grfade", "freeze\nfade", 545, 228);
        add(2, "grrev", "reverse", 631, 172);
        add(2, "grposrand", "position\nrandom", 682, 148);
        add(2, "grpan", "random\npan", 643, 243);
        add(2, "groct", "octave", 581, 270);
        add(2, "grfreeze", "freeze", 624, 303);
        add(2, "grrandoct", "random\noctave", 657, 330);
        add(3, "rvdecay", "decay", 737, 168);
        add(3, "rvmix", "verb\nmix", 880, 248);
        add(4, "fb", "main\nfeedback", 480, 325);
        add(5, "frozenvol", "frozen\nvolume", 752, 343);
        add(5, "pumpvol", "pluck\nvolume", 820, 300);
        // bought: the gumball machine and the store's effects arrive in gift boxes along the floor
        int box = 0;
        if (act.P("stut_on").on()) {
            Anchor a = new Anchor(130 + 60 * box++, 505, ORANGE, true, "gumballs");
            anchors.add(a);
            int ai = anchors.size() - 1;
            String[] ps = { "stutter", "bounce", "cutup", "sway" };
            for (int i = 0; i < 4; i++) add(ai, ps[i], ps[i], a.x - 45 + 30 * i, 360 - 20 * (i % 2));
        }
        for (int e = 0; e < 11; e++) {
            if (!act.P("st" + e + "_own").on()) continue;
            Anchor a = new Anchor(Math.min(1000, 130 + 60 * box++), 505, (e % 2 == 0) ? ORANGE : YELLOW, true, BalloonActivity.STORE[e]);
            anchors.add(a);
            int ai = anchors.size() - 1;
            String[] suff = { "c1", "c2", "lvl", "wid" };
            for (int i = 0; i < 4; i++) {
                Param p = act.P("st" + e + "_" + suff[i]);
                String l = p.label.toLowerCase().replace(BalloonActivity.STORE[e] + " ", "");
                add(ai, "st" + e + "_" + suff[i], BalloonActivity.STORE[e] + "\n" + l, a.x - 50 + 33 * i, 380 + 18 * (i % 2));
            }
        }
    }

    void add(int anchor, String param, String label, float x, float y) {
        B b = new B();
        b.p = act.P(param);
        b.anchor = anchor;
        b.hue = anchors.get(anchor).hue;
        b.label = label;
        b.hx = x; b.hy = y; b.x = x; b.y = y;
        balloons.add(b);
    }

    float rxOf(B b) { float full = 34; float s = 0.68f + 0.32f * Math.max(0, Math.min(1, b.inflate())); return full * 0.9f * s; }

    // ============================================================================ drawing
    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        k = Math.min(w / DW, h / DH);
        ox = (w - DW * k) / 2; oy = (h - DH * k) / 2;
        long now = System.currentTimeMillis();
        float dt = last == 0 ? 0.033f : Math.min(0.1f, (now - last) / 1000f);
        last = now;
        time += dt;
        if (balloons.isEmpty()) populate();

        drawBackground(c, w, h);
        drawWeatherVeils(c, w, h);
        drawTank(c);
        drawPump(c, 92, false);
        drawPump(c, 968, true);
        drawPumpBalloons(c);
        drawCart(c);
        drawEasel(c);
        drawPincushion(c);
        // strings, bows, balloons
        step(dt);
        for (B b : balloons) drawString(c, b);
        for (Anchor a : anchors) { if (a.box) drawGiftBox(c, a.x, a.y, a.hue); else drawBow(c, a.x, a.y, a.hue); }
        for (B b : balloons) drawBalloonFor(c, b);
        drawCaught(c);
        drawWeatherRow(c);
        drawRightColumn(c);
        drawEffectsButton(c);
        drawBurst(c, w, h);
        if (pinDrag) drawPin(c, pinX, pinY);
        postInvalidateDelayed(33);
    }

    void drawBackground(Canvas c, float w, float h) {
        // an original evening: deep sky, soft hills, a row of little rooftops, a picket of posts
        fill.setShader(new LinearGradient(0, 0, 0, h, DEEP, brighter(DEEP, 0.45f), Shader.TileMode.CLAMP));
        c.drawRect(0, 0, w, h, fill);
        fill.setShader(null);
        fill.setColor(0x22ffffff);
        for (int i = 0; i < 40; i++) {
            float sx = (i * 97 % 1060), sy = (i * 53 % 200);
            float tw = 0.5f + 0.5f * (float) Math.sin(time * 1.3f + i);
            fill.setColor(alpha(0xffffffff, 0.08f + 0.18f * tw));
            c.drawCircle(X(sx), Y(sy), k * (1 + (i % 3) * 0.5f), fill);
        }
        path.reset();
        path.moveTo(X(0), Y(400));
        path.cubicTo(X(180), Y(300), X(360), Y(330), X(520), Y(380));
        path.cubicTo(X(700), Y(430), X(860), Y(300), X(1060), Y(360));
        path.lineTo(X(1060), Y(600)); path.lineTo(X(0), Y(600)); path.close();
        fill.setColor(0xff26334a);
        c.drawPath(path, fill);
        path.reset();
        path.moveTo(X(0), Y(450));
        path.cubicTo(X(260), Y(400), X(540), Y(470), X(760), Y(430));
        path.cubicTo(X(900), Y(410), X(1000), Y(440), X(1060), Y(430));
        path.lineTo(X(1060), Y(600)); path.lineTo(X(0), Y(600)); path.close();
        fill.setColor(0xff2d4a46);
        c.drawPath(path, fill);
        // little houses on the far hill: a box and a pitched roof each, windows lit
        float[][] houses = { { 40, 340, 70, 60 }, { 120, 330, 54, 70 }, { 880, 330, 80, 70 }, { 975, 340, 60, 60 } };
        for (float[] hs : houses) {
            fill.setColor(0xff3a3550);
            c.drawRect(X(hs[0]), Y(hs[1]), X(hs[0] + hs[2]), Y(hs[1] + hs[3]), fill);
            path.reset();
            path.moveTo(X(hs[0] - 6), Y(hs[1])); path.lineTo(X(hs[0] + hs[2] / 2), Y(hs[1] - hs[3] * 0.55f)); path.lineTo(X(hs[0] + hs[2] + 6), Y(hs[1])); path.close();
            fill.setColor(0xff57415f);
            c.drawPath(path, fill);
            fill.setColor(0xffffd98a);
            c.drawRect(X(hs[0] + hs[2] * 0.2f), Y(hs[1] + hs[3] * 0.3f), X(hs[0] + hs[2] * 0.42f), Y(hs[1] + hs[3] * 0.55f), fill);
            c.drawRect(X(hs[0] + hs[2] * 0.58f), Y(hs[1] + hs[3] * 0.3f), X(hs[0] + hs[2] * 0.8f), Y(hs[1] + hs[3] * 0.55f), fill);
        }
        // the floor and its shade
        fill.setShader(new LinearGradient(0, Y(530), 0, Y(600), 0x00000000, 0x55000000, Shader.TileMode.CLAMP));
        c.drawRect(0, Y(530), w, h, fill);
        fill.setShader(null);
        fill.setShader(new RadialGradient(X(530), Y(360), 520 * k, alpha(DUSTY, 0.07f), 0x00000000, Shader.TileMode.CLAMP));
        c.drawRect(0, 0, w, h, fill);
        fill.setShader(null);
    }

    void drawWeatherVeils(Canvas c, float w, float h) {
        float rain = st[2], helium = st[3], clouds = st[4], snow = st[6], heat = st[7], fog = st[8], flash = st[35];
        if (rain > 0) {
            fill.setColor(alpha(0xff070b14, 0.38f * rain));
            c.drawRect(0, 0, w, h, fill);
            float drop = -60 + 100 * rain;
            float[] xs = { 90, 260, 440, 620, 800, 980 };
            for (int i = 0; i < 6; i++) drawCloud(c, xs[i] + 14 * (float) Math.sin(time * 0.12f + i), drop + (i * 37) % 23, 1.4f + 0.25f * (i % 3), 1);
            line.setStrokeWidth(1.4f * k);
            line.setColor(alpha(0xffbcd6ff, 0.5f * rain));
            for (int i = 0; i < 70; i++) {
                float x = (i * 151 + time * 40) % 1060, y = (i * 83 + time * 520) % 600;
                c.drawLine(X(x), Y(y), X(x - 3), Y(y + 14), line);
            }
        }
        if (clouds > 0) { fill.setColor(alpha(0xff0d1220, 0.16f * clouds)); c.drawRect(0, 0, w, h, fill); }
        if (snow > 0) {
            fill.setColor(alpha(0xffcfe6ff, 0.06f + 0.1f * snow));
            c.drawRect(0, 0, w, h, fill);
            fill.setColor(alpha(0xffffffff, 0.8f * Math.min(1, snow * 3)));
            for (int i = 0; i < 60; i++) {
                float x = (i * 131 + 20 * (float) Math.sin(time + i)) % 1060, y = (i * 71 + time * 30) % 600;
                c.drawCircle(X(Math.abs(x)), Y(y), 2 * k, fill);
            }
            // the snowbank along the floor
            fill.setColor(alpha(0xfff2f6ff, Math.min(1, snow)));
            c.drawRect(0, Y(600 - 14 * snow), w, h, fill);
        }
        if (heat > 0) {
            line.setColor(alpha(0xffffc46a, 0.25f * heat));
            line.setStrokeWidth(2 * k);
            for (int r = 0; r < 6; r++) {
                path.reset();
                for (int j = 0; j <= 40; j++) {
                    float x = j * 1060 / 40f, y = 80 + r * 70 + 6 * (float) Math.sin(j * 0.6f + time * 3 + r);
                    if (j == 0) path.moveTo(X(x), Y(y)); else path.lineTo(X(x), Y(y));
                }
                c.drawPath(path, line);
            }
        }
        if (fog > 0) { fill.setColor(alpha(0xffdfe6f0, 0.32f * fog)); c.drawRect(0, 0, w, h, fill); }
        if (helium > 0) {
            fill.setShader(new RadialGradient(X(233), Y(335), 420 * k, alpha(0xffd8f3ff, 0.10f * helium), 0x00d8f3ff, Shader.TileMode.CLAMP));
            c.drawRect(0, 0, w, h, fill);
            fill.setShader(null);
        }
        if (flash > 0.05f) { fill.setColor(alpha(0xffffffff, 0.5f * flash)); c.drawRect(0, 0, w, h, fill); }
        // the rainbow after rain, the aurora: in the sky behind
        float rb = st[13], au = st[12];
        if (rb > 0.01f) {
            for (int b = 0; b < 7; b++) {
                line.setColor(alpha(RAINBOW[b], 0.55f * Math.min(1, rb * 2)));
                line.setStrokeWidth(9 * k);
                rf.set(X(530 - 360 + b * 10), Y(380 - 300 + b * 10), X(530 + 360 - b * 10), Y(380 + 300 - b * 10));
                c.drawArc(rf, 180, 180, false, line);
            }
        }
        if (au > 0.01f) {
            int[] cols = { 0xff4cffa0, 0xff59e0ff, 0xffa77bff, 0xff4cffa0 };
            for (int j = 0; j < 4; j++) {
                fill.setShader(new LinearGradient(0, Y(40), 0, Y(260), alpha(cols[j], 0.32f * au * (0.5f + 0.5f * (float) Math.sin(time * 0.4f + j))), 0x00000000, Shader.TileMode.CLAMP));
                float x0 = 100 + j * 230 + 30 * (float) Math.sin(time * 0.2f + j);
                c.drawRect(X(x0), Y(40), X(x0 + 180), Y(260), fill);
            }
            fill.setShader(null);
        }
    }

    void drawCloud(Canvas c, float cx, float cy, float s, float dark) {
        float[][] puffs = { { -30, 4, 18 }, { -12, -8, 22 }, { 12, -12, 24 }, { 32, 0, 18 }, { 0, 8, 20 } };
        int fc = Theme.mix(0xffc7d2ea, 0xff4a5677, dark), lc = Theme.mix(0xff7d8db3, 0xff262f47, dark);
        line.setColor(lc);
        line.setStrokeWidth(2.8f * k);
        for (float[] p : puffs) c.drawCircle(X(cx + p[0] * s), Y(cy + p[1] * s), p[2] * s * k, line);
        fill.setColor(fc);
        for (float[] p : puffs) c.drawCircle(X(cx + p[0] * s), Y(cy + p[1] * s), p[2] * s * k, fill);
        fill.setColor(brighter(fc, 0.25f));
        rf.set(X(cx - 22 * s), Y(cy - 30 * s), X(cx + 4 * s), Y(cy - 18 * s));
        c.drawOval(rf, fill);
    }

    /** the latex balloon (after SadLookAndFeel::drawBalloon) */
    void drawBalloon(Canvas c, float cx, float cy, float rx, int hue, String label, String value, boolean hot, float frost, float murk, float labelSize) {
        int base = HUE[hue];
        float ry = rx * 1.18f, kn = Math.max(3, rx * 0.18f);
        float sx = X(cx), sy = Y(cy), srx = rx * k;
        if (hot) { fill.setColor(alpha(base, 0.35f)); c.drawCircle(sx, sy, srx * 1.5f, fill); }
        // neck and knot
        path.reset();
        path.moveTo(sx - srx * 0.09f, sy + srx * 1.18f * 0.97f);
        path.quadTo(sx - srx * 0.02f, sy + srx * 1.18f + kn * k * 0.25f, sx - srx * 0.06f, sy + srx * 1.18f + kn * k * 0.6f);
        path.lineTo(sx + srx * 0.06f, sy + srx * 1.18f + kn * k * 0.6f);
        path.quadTo(sx + srx * 0.02f, sy + srx * 1.18f + kn * k * 0.25f, sx + srx * 0.09f, sy + srx * 1.18f * 0.97f);
        path.close();
        fill.setColor(darker(base, 0.45f));
        c.drawPath(path, fill);
        fill.setColor(darker(base, 0.3f));
        rf.set(sx - Math.max(2.3f, srx * 0.13f), sy + srx * 1.18f + kn * k * 0.72f - Math.max(1.5f, srx * 0.075f), sx + Math.max(2.3f, srx * 0.13f), sy + srx * 1.18f + kn * k * 0.72f + Math.max(1.5f, srx * 0.075f));
        c.drawOval(rf, fill);
        // the body: the unit shapes moved to their real size (scaling the canvas would let the GPU blur the cached path)
        mtx.reset();
        mtx.setScale(srx, srx);
        mtx.postTranslate(sx, sy);
        unitBody.transform(mtx, body);
        unitWin.transform(mtx, win);
        latex[hue].setLocalMatrix(mtx);
        glow[hue].setLocalMatrix(mtx);
        sheen[hue].setLocalMatrix(mtx);
        fill.setShader(latex[hue]);
        fill.setAlpha(242);
        c.drawPath(body, fill);
        fill.setAlpha(255);
        fill.setShader(glow[hue]);
        c.drawPath(body, fill);
        fill.setShader(null);
        c.save();
        c.clipPath(body);
        line.setStrokeWidth(0.18f * srx);
        line.setColor(alpha(darker(base, 1.0f), 0.38f));
        c.drawPath(body, line);
        if (murk > 0) { fill.setColor(alpha(0xff0a0f1c, 0.62f * Math.min(1, murk))); c.drawPath(body, fill); }
        if (frost > 0) { fill.setColor(alpha(0xffeef8ff, 0.5f * frost)); c.drawPath(body, fill); }
        fill.setShader(sheen[hue]);
        c.drawPath(body, fill);
        fill.setShader(null);
        fill.setColor(0xd0ffffff);
        c.drawPath(win, fill);
        fill.setColor(0xf2ffffff);
        rf.set(sx - 0.155f * srx, sy + (-0.64f * 1.18f - 0.045f) * srx, sx - 0.045f * srx, sy + (-0.64f * 1.18f + 0.045f) * srx);
        c.drawOval(rf, fill);
        line.setStrokeWidth(0.07f * srx);
        line.setColor(0x38ffffff);
        rf.set(sx - 0.84f * srx, sy - 0.84f * 1.18f * srx, sx + 0.84f * srx, sy + 0.84f * 1.18f * srx);
        c.drawArc(rf, 104, 61, false, line);
        c.restore();
        // printed on it
        int ik = ink(base);
        String[] lines = label.split("\n");
        float ls = labelSize * k, lh = ls + 0.5f * k;
        text.setTextSize(ls);
        float total = lines.length * lh + (value.length() > 0 ? 12 * k : 0);
        float y = sy + srx * 1.18f * 0.06f - total * 0.5f;
        for (String l : lines) {
            float tw = text.measureText(l);
            if (ik == 0xffffffff) { text.setColor(0x4d000000); c.drawText(l, sx - tw / 2, y + lh * 0.8f + 0.8f * k, text); }
            text.setColor(alpha(ik, 0.88f));
            c.drawText(l, sx - tw / 2, y + lh * 0.8f, text);
            y += lh;
        }
        if (value.length() > 0) {
            text.setTextSize(10 * k);
            text.setColor(alpha(ik, 0.8f));
            float tw = text.measureText(value);
            c.drawText(value, sx - tw / 2, y + 10 * k, text);
        }
    }

    void drawBalloonFor(Canvas c, B b) {
        String v;
        if (b.isSwitch()) v = b.p.on() ? "on" : "off";
        else if (b.p.name.equals("grshape")) v = BalloonActivity.SHAPES[Math.round(b.p.get())];
        else v = b.p.format(b.p.get());
        float frost = st[6] > 0.5f ? st[6] : 0;
        drawBalloon(c, b.x, b.y, rxOf(b), b.hue, b.label, v, b.held, frost, 0, 9.5f);
    }

    void drawString(Canvas c, B b) {
        Anchor a = anchors.get(b.anchor);
        float rx = rxOf(b);
        float kx = b.x, ky = b.y + rx * 1.18f + Math.max(3, rx * 0.18f);
        float dist = (float) Math.hypot(a.x - kx, a.y - ky), len = 330;
        float slack = Math.max(0, len - dist);
        float mx = (kx + a.x) / 2, my = Math.min(597, (ky + a.y) / 2 + (float) Math.sqrt(slack * (len + dist)) * 0.5f);
        path.reset();
        path.moveTo(X(kx), Y(ky));
        path.quadTo(X(mx), Y(my), X(a.x), Y(a.y));
        line.setStrokeWidth(1.6f * k);
        line.setColor(0xcc6c6478);
        c.drawPath(path, line);
        line.setStrokeWidth(0.7f * k);
        line.setColor(0x8ceae4f0);
        c.drawPath(path, line);
    }

    /** a satin ribbon bow (after BalloonEditor::drawBow) */
    void drawBow(Canvas c, float x, float y, int hue) {
        int base = HUE[hue];
        fill.setColor(0x47000000);
        rf.set(X(x - 22), Y(y + 14), X(x + 22), Y(y + 21));
        c.drawOval(rf, fill);
        for (int s = -1; s <= 1; s += 2) {
            path.reset();
            path.moveTo(X(x + s * 2), Y(y + 3));
            path.cubicTo(X(x + s * 8), Y(y + 12), X(x + s * 10), Y(y + 18), X(x + s * 15), Y(y + 26));
            path.lineTo(X(x + s * 8), Y(y + 24));
            path.lineTo(X(x + s * 4), Y(y + 29));
            path.cubicTo(X(x + s * 2), Y(y + 20), X(x), Y(y + 12), X(x - s * 2), Y(y + 4));
            path.close();
            fill.setColor(darker(base, 0.45f));
            c.drawPath(path, fill);
        }
        for (int s = -1; s <= 1; s += 2) {
            path.reset();
            path.moveTo(X(x), Y(y));
            path.cubicTo(X(x + s * 10), Y(y - 20), X(x + s * 30), Y(y - 16), X(x + s * 28), Y(y - 2));
            path.cubicTo(X(x + s * 27), Y(y + 10), X(x + s * 12), Y(y + 8), X(x), Y(y));
            path.close();
            fill.setShader(new LinearGradient(X(x + s * 16), Y(y - 12), X(x + s * 6), Y(y + 8), brighter(base, 0.35f), darker(base, 0.6f), Shader.TileMode.CLAMP));
            c.drawPath(path, fill);
            fill.setShader(null);
            line.setStrokeWidth(1 * k);
            line.setColor(0x73ffffff);
            c.drawPath(path, line);
        }
        fill.setColor(brighter(base, 0.1f));
        rf.set(X(x - 5), Y(y - 5.5f), X(x + 5), Y(y + 5.5f));
        c.drawOval(rf, fill);
    }

    void drawGiftBox(Canvas c, float x, float knotY, int hue) {
        int base = HUE[hue];
        float by = knotY + 15;
        fill.setColor(0x4d000000);
        rf.set(X(x - 17), Y(by + 9), X(x + 17), Y(by + 13));
        c.drawOval(rf, fill);
        fill.setColor(base);
        rf.set(X(x - 13), Y(by - 10), X(x + 13), Y(by + 10));
        c.drawRoundRect(rf, 2.5f * k, 2.5f * k, fill);
        fill.setColor(darker(base, 0.3f));
        c.drawRect(X(x - 12), Y(by + 2), X(x + 12), Y(by + 9), fill);
        fill.setColor(brighter(base, 0.25f));
        rf.set(X(x - 15), Y(by - 13.5f), X(x + 15), Y(by - 6.5f));
        c.drawRoundRect(rf, 2 * k, 2 * k, fill);
        fill.setColor(0xebffffff);
        c.drawRect(X(x - 2), Y(by - 13.5f), X(x + 2), Y(by + 10), fill);
        line.setColor(0xebffffff);
        line.setStrokeWidth(2 * k);
        rf.set(X(x - 9.5f), Y(by - 18.5f), X(x - 0.5f), Y(by - 12.5f)); c.drawOval(rf, line);
        rf.set(X(x + 0.5f), Y(by - 18.5f), X(x + 9.5f), Y(by - 12.5f)); c.drawOval(rf, line);
    }

    /** a hand pump: cylinder, a T-handle that pumps while held, a spout (after BalloonEditor::drawPump) */
    void drawPump(Canvas c, float nozzleX, boolean sound) {
        float baseX = nozzleX - 22, floorY = DH - 6, nozzleY = 500;
        float bx = baseX - 12, by = nozzleY + 8, bw = 24, bh = floorY - nozzleY - 14;
        int col = sound ? 0xff1aa7a9 : 0xffe8537f;
        boolean holding = sound ? catchHeld : pumpHeld;
        fill.setColor(0x59000000);
        rf.set(X(baseX - 30), Y(floorY - 4), X(baseX + 30), Y(floorY + 4)); c.drawOval(rf, fill);
        fill.setColor(0xff2b3247);
        rf.set(X(baseX - 23), Y(floorY - 6.5f), X(baseX + 23), Y(floorY + 0.5f)); c.drawRoundRect(rf, 3 * k, 3 * k, fill);
        float pumpY = holding ? 8 * (0.5f + 0.5f * (float) Math.sin(time * 9)) : 0;
        float rodTop = by - 22 + pumpY;
        fill.setColor(0xffb7bfd3);
        c.drawRect(X(baseX - 1.5f), Y(rodTop), X(baseX + 1.5f), Y(by + 2), fill);
        fill.setColor(0xff2b3247);
        rf.set(X(baseX - 15), Y(rodTop - 3.5f), X(baseX + 15), Y(rodTop + 3.5f)); c.drawRoundRect(rf, 3.5f * k, 3.5f * k, fill);
        fill.setShader(new LinearGradient(X(bx), 0, X(bx + bw), 0, brighter(col, 0.35f), darker(col, 0.6f), Shader.TileMode.CLAMP));
        rf.set(X(bx), Y(by), X(bx + bw), Y(by + bh)); c.drawRoundRect(rf, 6 * k, 6 * k, fill);
        fill.setShader(null);
        fill.setColor(0x8cffffff);
        rf.set(X(bx + 4), Y(by + 6), X(bx + 7), Y(by + bh - 8)); c.drawRoundRect(rf, 1.5f * k, 1.5f * k, fill);
        if (sound) {
            fill.setColor(0xff0d2a33);
            c.drawCircle(X(bx + bw / 2), Y(by + 20), 7 * k, fill);
            line.setColor(0x66ffffff);
            line.setStrokeWidth(0.8f * k);
            for (int i = -1; i <= 1; i++) c.drawLine(X(bx + bw / 2 - 5), Y(by + 20 + i * 3), X(bx + bw / 2 + 5), Y(by + 20 + i * 3), line);
        }
        path.reset();
        path.moveTo(X(bx + bw - 2), Y(by + 6));
        path.quadTo(X(nozzleX), Y(by + 6), X(nozzleX), Y(nozzleY + 2));
        line.setColor(0xff2b3247);
        line.setStrokeWidth(5 * k);
        c.drawPath(path, line);
        text.setTextSize(10.5f * k);
        text.setColor(alpha(BLUSH, 0.8f));
        String l = sound ? "hold: catch" : "hold: pump";
        c.drawText(l, X(baseX) - text.measureText(l) / 2, Y(floorY + 5), text);
    }

    boolean pumpHeld, catchHeld;

    void drawPumpBalloons(Canvas c) {
        float pf = st[15], cf = st[17];
        if (pf > 0.01f || pumpHeld) {
            float rx = 8 + 30 * pf;
            drawBalloon(c, 92, 500 - rx * 1.4f, rx, PINK, pumpHeld ? semis(st[39]) : "", "", false, 0, 0, 10);
        }
        if (st[16] > 0.3f) { // the pop: a burst of confetti
            for (int i = 0; i < 14; i++) {
                fill.setColor(alpha(RAINBOW[i % 7], st[16]));
                double a = i * 0.45;
                float r = (1 - st[16]) * 120;
                c.drawCircle(X(92 + (float) Math.cos(a) * r), Y(440 + (float) Math.sin(a) * r), 3 * k, fill);
            }
        }
        if (catchHeld || cf > 0.01f) {
            float rx = 8 + 30 * cf;
            float murk = (1 - (float) Math.pow(cf, 0.85f)) * 0.85f;
            drawBalloon(c, 968, 500 - rx * 1.4f, rx, TEAL, semis(act.P("nextpitch").get()), "", false, 0, murk, 11);
            fill.setColor(alpha(0xffff4a4a, 0.6f + 0.4f * (float) Math.sin(time * 8)));
            c.drawCircle(X(968 + rx * 0.55f), Y(500 - rx * 1.4f - rx * 0.65f), 3.5f * k, fill);
        }
        // next pitch badge
        rf.set(X(925), Y(532), X(1010), Y(550));
        fill.setColor(0x59000000);
        c.drawRoundRect(rf, 10 * k, 10 * k, fill);
        line.setColor(alpha(HUE[TEAL], 0.6f));
        line.setStrokeWidth(1 * k);
        c.drawRoundRect(rf, 10 * k, 10 * k, line);
        text.setTextSize(10.5f * k);
        text.setColor(alpha(BLUSH, 0.9f));
        String s = "next " + semis(act.P("nextpitch").get());
        c.drawText(s, rf.centerX() - text.measureText(s) / 2, rf.centerY() + 4 * k, text);
    }

    static String semis(float s) { int v = Math.round(s); return v == 0 ? "0" : (v > 0 ? "+" + v : String.valueOf(v)); }

    /** the helium tank on its rail, with its hose (after BalloonEditor::drawTank) */
    float railLeft = 330, railRight = 470;
    float tankX() { return railLeft + (railRight - railLeft) * act.P("canister").get(); }
    void drawTank(Canvas c) {
        float y = DH - 9, x0 = railLeft + 8, x1 = railRight + 46 - 8;
        fill.setColor(0x59000000);
        rf.set(X(x0), Y(y - 2), X(x1), Y(y + 2)); c.drawRoundRect(rf, 2 * k, 2 * k, fill);
        float kk = act.P("canister").get();
        text.setTextSize(8.5f * k);
        text.setColor(alpha(BLUSH, 0.35f + 0.5f * (1 - kk)));
        c.drawText("< thru fx", X(x0 - 52), Y(y + 3), text);
        text.setColor(alpha(BLUSH, 0.35f + 0.5f * kk));
        c.drawText("out >", X(x1 + 3), Y(y + 3), text);
        float tx = tankX();
        Anchor bow = anchors.get(0);
        float bodyX = tx + 4, bodyY = 520 + 20 - 12, bw = 38, bh = 54;
        float nx = bodyX + bw / 2 + 12, ny = bodyY - 10;
        path.reset();
        path.moveTo(X(nx), Y(ny));
        path.cubicTo(X(nx + 30), Y(ny - 30), X(bow.x - 60), Y(bow.y + 30), X(bow.x - 6), Y(bow.y + 4));
        line.setColor(0xff3e4a68); line.setStrokeWidth(4 * k); c.drawPath(path, line);
        boolean he = act.P("helium").on();
        line.setColor(alpha(0xff8a9bc4, 0.6f + 0.4f * st[3])); line.setStrokeWidth(2 * k); c.drawPath(path, line);
        int tf = 0xffb9c6e0, tl = 0xff5c6b8c;
        fill.setShader(new LinearGradient(X(bodyX), 0, X(bodyX + bw), 0, brighter(tf, 0.2f), darker(tf, 0.35f), Shader.TileMode.CLAMP));
        rf.set(X(bodyX), Y(bodyY), X(bodyX + bw), Y(bodyY + bh)); c.drawRoundRect(rf, 10 * k, 10 * k, fill);
        fill.setShader(null);
        fill.setColor(0xccffffff);
        RectF hl = new RectF(X(bodyX + 6), Y(bodyY + 8), X(bodyX + 10), Y(bodyY + bh - 10)); c.drawRoundRect(hl, 2 * k, 2 * k, fill);
        line.setColor(tl); line.setStrokeWidth(1.4f * k); c.drawRoundRect(rf, 10 * k, 10 * k, line);
        text.setTextSize(13 * k); text.setColor(tl);
        c.drawText("He", X(bodyX + bw / 2) - text.measureText("He") / 2, Y(bodyY + 30), text);
        fill.setColor(tf); c.drawRect(X(bodyX + bw / 2 - 5), Y(bodyY - 8), X(bodyX + bw / 2 + 5), Y(bodyY + 1), fill);
        float vcx = bodyX + bw / 2, vcy = bodyY - 14;
        fill.setColor(he ? 0xff7fd96a : 0xffe8607a);
        c.drawCircle(X(vcx), Y(vcy), 8 * k, fill);
        line.setColor(tl); c.drawCircle(X(vcx), Y(vcy), 8 * k, line);
        for (int i = 0; i < 3; i++) {
            double a = time * (he ? 2 : 0) + i * Math.PI * 2 / 3;
            c.drawLine(X(vcx), Y(vcy), X(vcx + (float) Math.cos(a) * 7), Y(vcy + (float) Math.sin(a) * 7), line);
        }
        text.setTextSize(10.5f * k);
        text.setColor(alpha(BLUSH, he ? 0.95f : 0.6f));
        String l = he ? "helium: on" : "helium";
        c.drawText(l, X(bodyX + bw / 2) - text.measureText(l) / 2, Y(bodyY + bh + 13), text);
    }

    /** an original stand-in where the original's character sat: a little striped balloon cart */
    void drawCart(Canvas c) {
        float x = 205, y = 540;
        fill.setColor(0x47000000);
        rf.set(X(x - 50), Y(y + 48), X(x + 50), Y(y + 56)); c.drawOval(rf, fill);
        // the cart body
        fill.setColor(0xff7a4b8c);
        rf.set(X(x - 42), Y(y + 6), X(x + 42), Y(y + 40)); c.drawRoundRect(rf, 5 * k, 5 * k, fill);
        fill.setColor(0xfff6c9dc);
        for (int i = 0; i < 5; i++) c.drawRect(X(x - 38 + i * 17), Y(y + 10), X(x - 30 + i * 17), Y(y + 36), fill);
        // the awning: stripes, scalloped
        for (int i = 0; i < 6; i++) {
            fill.setColor(i % 2 == 0 ? 0xffff5d9e : 0xfffff4f8);
            c.drawRect(X(x - 48 + i * 16), Y(y - 30), X(x - 32 + i * 16), Y(y - 16), fill);
            rf.set(X(x - 48 + i * 16), Y(y - 22), X(x - 32 + i * 16), Y(y - 10));
            c.drawArc(rf, 0, 180, true, fill);
        }
        fill.setColor(0xff5e3a1e);
        c.drawRect(X(x - 44), Y(y - 16), X(x - 40), Y(y + 6), fill);
        c.drawRect(X(x + 40), Y(y - 16), X(x + 44), Y(y + 6), fill);
        // wheels
        for (int s = -1; s <= 1; s += 2) {
            fill.setColor(0xff2b3247); c.drawCircle(X(x + s * 26), Y(y + 44), 10 * k, fill);
            fill.setColor(0xffb7bfd3); c.drawCircle(X(x + s * 26), Y(y + 44), 3 * k, fill);
        }
        // a few little balloons tied on top, bobbing
        int[] hs = { PINK, YELLOW, MINT, BLUE, LILAC };
        for (int i = 0; i < 5; i++) {
            float bx = x - 30 + i * 15, byy = y - 62 - (i % 2) * 10 + 2 * (float) Math.sin(time * 1.4f + i);
            line.setColor(0x99eae4f0); line.setStrokeWidth(0.8f * k);
            c.drawLine(X(bx), Y(byy + 8), X(x - 10 + i * 5), Y(y - 30), line);
            fill.setColor(HUE[hs[i]]);
            rf.set(X(bx - 6), Y(byy - 8), X(bx + 6), Y(byy + 7)); c.drawOval(rf, fill);
            fill.setColor(0xb3ffffff);
            c.drawCircle(X(bx - 2), Y(byy - 3), 1.6f * k, fill);
        }
    }

    /** the chalkboard on its easel (after Chalkboard::drawEasel, at its resting size) */
    void drawEasel(Canvas c) {
        float bx = 650, by = 522, kk = 100 / 640f;
        line.setStrokeWidth(13 * kk * k); line.setColor(0xff5e3a1e);
        float[][] legs = { { 70, 300, 40, 428 }, { 570, 300, 600, 428 }, { 320, 300, 320, 410 }, { 48, 392, 592, 392 } };
        for (float[] l : legs) c.drawLine(X(bx + l[0] * kk), Y(by - 30 + l[1] * kk), X(bx + l[2] * kk), Y(by - 30 + l[3] * kk), line);
        line.setStrokeWidth(9 * kk * k); line.setColor(0xffa8723f);
        for (float[] l : legs) c.drawLine(X(bx + l[0] * kk), Y(by - 30 + l[1] * kk), X(bx + l[2] * kk), Y(by - 30 + l[3] * kk), line);
        fill.setColor(0xffa8723f);
        rf.set(X(bx + 20 * kk), Y(by - 30 + 20 * kk), X(bx + 620 * kk), Y(by - 30 + 320 * kk)); c.drawRoundRect(rf, 9 * kk * k, 9 * kk * k, fill);
        fill.setShader(new LinearGradient(X(bx + 36 * kk), Y(by - 30 + 36 * kk), X(bx + 604 * kk), Y(by - 30 + 304 * kk), 0xff35574a, 0xff27443a, Shader.TileMode.CLAMP));
        c.drawRect(X(bx + 36 * kk), Y(by - 30 + 36 * kk), X(bx + 604 * kk), Y(by - 30 + 304 * kk), fill);
        fill.setShader(null);
        // the grain shape in chalk
        path.reset();
        for (int i = 0; i < 24; i++) {
            float v = act.P("ck" + i).get();
            float px = bx + (80 + 480 * i / 23f) * kk, py = by - 30 + (78 + 190 * (1 - v)) * kk;
            if (i == 0) path.moveTo(X(px), Y(py)); else path.lineTo(X(px), Y(py));
        }
        line.setColor(0xccf3f0e6); line.setStrokeWidth(1.6f * k); c.drawPath(path, line);
        text.setTextSize(9 * k); text.setColor(alpha(BLUSH, 0.6f));
        c.drawText("grains + eq", X(bx + 50) - text.measureText("grains + eq") / 2, Y(by + 52), text);
    }

    /** the pincushion (a little tomato) and the pin */
    float pinHomeX = 799, pinHomeY = 538;
    boolean pinDrag;
    float pinX, pinY;
    void drawPincushion(Canvas c) {
        float cx = pinHomeX - 14, cy = pinHomeY + 30;
        fill.setColor(0x59000000);
        rf.set(X(cx - 22), Y(cy + 8), X(cx + 22), Y(cy + 18)); c.drawOval(rf, fill);
        fill.setShader(new RadialGradient(X(cx - 10), Y(cy - 9), 30 * k, 0xffff6b6b, 0xffa0182c, Shader.TileMode.CLAMP));
        rf.set(X(cx - 20), Y(cy - 13), X(cx + 20), Y(cy + 13)); c.drawOval(rf, fill);
        fill.setShader(null);
        line.setColor(0x997a1022); line.setStrokeWidth(1 * k);
        for (int i = -1; i <= 1; i++) c.drawLine(X(cx + i * 9), Y(cy - 10), X(cx + i * 11), Y(cy + 10), line);
        fill.setColor(0x8cffffff);
        rf.set(X(cx - 12), Y(cy - 9), X(cx - 3), Y(cy - 4)); c.drawOval(rf, fill);
        fill.setColor(0xff3fae5a);
        path.reset();
        for (int i = 0; i < 10; i++) {
            double a = -Math.PI / 2 + i * Math.PI / 5;
            float r = i % 2 == 0 ? 9 : 3;
            float px = cx + (float) Math.cos(a) * r, py = cy - 12 + (float) Math.sin(a) * r;
            if (i == 0) path.moveTo(X(px), Y(py)); else path.lineTo(X(px), Y(py));
        }
        path.close();
        c.drawPath(path, fill);
        if (!pinDrag) drawPin(c, X(pinHomeX), Y(pinHomeY));
        text.setTextSize(10 * k); text.setColor(alpha(BLUSH, 0.7f));
        c.drawText("pin", X(cx) - text.measureText("pin") / 2, Y(cy + 24), text);
    }
    void drawPin(Canvas c, float sx, float sy) {
        line.setColor(0xffd8dbe4); line.setStrokeWidth(2 * k);
        c.drawLine(sx, sy, sx - 14 * k, sy + 28 * k, line);
        fill.setColor(0xffe2304a);
        c.drawCircle(sx, sy, 7 * k, fill);
        fill.setColor(0xb3ffffff);
        c.drawCircle(sx - 2 * k, sy - 2 * k, 2 * k, fill);
    }

    // the caught balloons: teal, floating where they were let go
    final float[][] caughtPos = { { 700, 100 }, { 770, 125 }, { 845, 100 }, { 940, 205 }, { 880, 395 }, { 155, 140 } };
    void drawCaught(Canvas c) {
        for (int i = 0; i < 6; i++) {
            float mode = st[50 + i];
            if (mode == 0) continue;
            float x = caughtPos[i][0] + 8 * (float) Math.sin(time * 0.5f + i), y = caughtPos[i][1] + 6 * (float) Math.sin(time * 0.7f + i * 2);
            float size = st[56 + i];
            float rx = 14 + 16 * Math.min(1, size);
            float lvl = st[19 + i];
            line.setColor(0x99eae4f0); line.setStrokeWidth(0.8f * k);
            c.drawLine(X(x), Y(y + rx * 1.3f), X(x + 4), Y(y + rx * 1.3f + 40), line);
            float murk = mode == 1 ? (1 - (float) Math.pow(size, 0.85f)) * 0.85f : 0;
            drawBalloon(c, x, y - 2 * Math.min(1, lvl * 4), rx * (mode == 3 ? 0.8f : 1), TEAL, semis(st[25 + i]), mode == 1 ? "catching" : "", lvl > 0.05f, 0, murk, 10.5f);
        }
    }

    // the weather row (after SkyArt::drawSlot)
    static final String[] SLOT_NAMES = { "cloudy", "rain", "snow", "heatwave", "fog", "wind", "hail", "aurora", "twister", "auto" };
    static final String[] SLOT_PARAM = { "clouds", "rain", "snow", "heat", "fog", "wind", "hail", "aurora", "twister", "autoweather" };
    RectF slot(int i) { return new RectF(296 + 52 * i, 2, 296 + 52 * i + 52, 60); }
    void drawWeatherRow(Canvas c) {
        for (int i = 0; i < 10; i++) {
            RectF r = slot(i);
            boolean on = i == 8 ? st[10] > 0.01f : act.P(SLOT_PARAM[i]).on();
            float a = on ? 1 : 0.72f, s = 30, cx = r.centerX(), cy = r.top + 22;
            if (on) {
                rf.set(X(r.left + 3), Y(r.top + 1), X(r.right - 3), Y(r.bottom - 1));
                fill.setColor(alpha(DUSTY, 0.22f)); c.drawRoundRect(rf, 10 * k, 10 * k, fill);
                line.setColor(alpha(DUSTY, 0.8f)); line.setStrokeWidth(1.2f * k); c.drawRoundRect(rf, 10 * k, 10 * k, line);
            }
            int white = alpha(0xfff3f4fa, a);
            float move = on ? time : 0;
            switch (i) {
                case 0: sun(c, cx - s * 0.22f, cy - s * 0.2f, s * 0.2f, alpha(0xffffcf3a, a), move * 0.5f); iconCloud(c, cx + s * 0.08f, cy + s * 0.1f, s * 0.8f, alpha(0xffc9cfe4, a)); break;
                case 1:
                    iconCloud(c, cx, cy - s * 0.12f, s * 0.85f, alpha(0xffaab2cf, a));
                    line.setStrokeWidth(s * 0.07f * k);
                    for (int j = 0; j < 3; j++) {
                        float u = on ? (move * 1.6f + j * 0.33f) % 1 : 0;
                        float x = cx - s * 0.25f + j * s * 0.25f, y = cy + s * 0.3f + u * s * 0.16f;
                        line.setColor(alpha(0xffbcd6ff, a * (on ? 1 - 0.6f * u : 1)));
                        c.drawLine(X(x), Y(y), X(x - s * 0.06f), Y(y + s * 0.2f), line);
                    }
                    break;
                case 2:
                    line.setColor(white); line.setStrokeWidth(s * 0.08f * k);
                    for (int j = 0; j < 3; j++) {
                        double ang = j * 1.0472 + move * 0.4;
                        c.drawLine(X(cx - (float) Math.cos(ang) * s * 0.42f), Y(cy - (float) Math.sin(ang) * s * 0.42f), X(cx + (float) Math.cos(ang) * s * 0.42f), Y(cy + (float) Math.sin(ang) * s * 0.42f), line);
                    }
                    break;
                case 3:
                    sun(c, cx, cy - s * 0.12f, s * 0.2f, alpha(0xffffb02e, a), move * 0.6f);
                    line.setColor(alpha(0xffffb02e, a)); line.setStrokeWidth(s * 0.06f * k);
                    for (int j = 0; j < 2; j++) {
                        path.reset();
                        for (int q = 0; q <= 8; q++) {
                            float px = cx - s * 0.35f + q * s * 0.0875f, py = cy + s * 0.32f + j * s * 0.14f + (float) Math.sin(q * 1.5f + move * 4) * s * 0.04f;
                            if (q == 0) path.moveTo(X(px), Y(py)); else path.lineTo(X(px), Y(py));
                        }
                        c.drawPath(path, line);
                    }
                    break;
                case 4: {
                    float[][] rows = { { -0.4f, 0.4f, -0.22f }, { -0.28f, 0.44f, 0 }, { -0.4f, 0.2f, 0.22f } };
                    line.setColor(white); line.setStrokeWidth(s * 0.1f * k);
                    for (int j = 0; j < 3; j++) {
                        float d = on ? 2 * (float) Math.sin(time * 1.3f + j * 2) : 0;
                        c.drawLine(X(cx + rows[j][0] * s + d), Y(cy + rows[j][2] * s), X(cx + rows[j][1] * s + d), Y(cy + rows[j][2] * s), line);
                    }
                    break;
                }
                case 5:
                    line.setColor(white); line.setStrokeWidth(s * 0.08f * k);
                    for (int j = 0; j < 2; j++) {
                        float d = on ? 2.5f * (float) Math.sin(time * 4 + j * 1.5f) : 0;
                        float y = cy - s * 0.12f + j * s * 0.26f, ccy = y + (j == 0 ? -s * 0.13f : s * 0.13f);
                        c.drawLine(X(cx - s * 0.42f + d), Y(y), X(cx + s * 0.18f + d), Y(y), line);
                        rf.set(X(cx + s * 0.05f + d), Y(ccy - s * 0.13f), X(cx + s * 0.31f + d), Y(ccy + s * 0.13f));
                        c.drawArc(rf, j == 0 ? 90 : 270, j == 0 ? -240 : 240, false, line);
                    }
                    break;
                case 6:
                    iconCloud(c, cx, cy - s * 0.15f, s * 0.8f, alpha(0xffaab2cf, a));
                    fill.setColor(white);
                    for (int j = 0; j < 3; j++) {
                        float bounce = on ? Math.abs((float) Math.sin(time * 5 + j * 1.1f)) * s * 0.12f : 0;
                        c.drawCircle(X(cx - s * 0.24f + j * s * 0.24f), Y(cy + s * 0.42f + (j % 2) * s * 0.06f - bounce), s * 0.07f * k, fill);
                    }
                    break;
                case 7: {
                    int[] cols = { 0xff4cffa0, 0xff59e0ff, 0xffa77bff };
                    line.setStrokeWidth(s * 0.12f * k);
                    for (int j = 0; j < 3; j++) {
                        float x = cx - s * 0.26f + j * s * 0.26f, sw = on ? 2 * (float) Math.sin(time * 1.5f + j) : 0;
                        path.reset();
                        path.moveTo(X(x + sw), Y(cy - s * 0.38f));
                        path.quadTo(X(x + s * 0.16f - sw), Y(cy), X(x + sw), Y(cy + s * 0.38f));
                        line.setColor(alpha(cols[j], a));
                        c.drawPath(path, line);
                    }
                    break;
                }
                case 8:
                    line.setColor(white); line.setStrokeWidth(s * 0.07f * k);
                    for (int j = 0; j < 4; j++) {
                        float ww = s * (0.42f - j * 0.09f), y = cy - s * 0.3f + j * s * 0.19f, d = on ? 3 * (float) Math.sin(time * 6 + j) : 0;
                        c.drawLine(X(cx - ww + d), Y(y), X(cx + ww + d), Y(y), line);
                    }
                    break;
                default: {
                    // the auto switch: a little toggle
                    rf.set(X(cx - 11), Y(cy - 6), X(cx + 11), Y(cy + 6));
                    fill.setColor(on ? alpha(0xff7fd96a, 0.9f) : 0x66ffffff);
                    c.drawRoundRect(rf, 6 * k, 6 * k, fill);
                    fill.setColor(0xfff3f4fa);
                    c.drawCircle(X(on ? cx + 5 : cx - 5), Y(cy), 5 * k, fill);
                }
            }
            String label = SLOT_NAMES[i];
            if (i == 2 && on && st[6] >= 0.99f) label = "frozen";
            if (i == 9 && on) label = BalloonActivity.SKY[Math.max(0, Math.min(9, Math.round(st[36])))];
            text.setTextSize(8.5f * k);
            text.setColor(alpha(BLUSH, on ? 0.95f : 0.7f));
            c.drawText(label, X(cx) - text.measureText(label) / 2, Y(r.bottom - 6), text);
        }
    }
    void iconCloud(Canvas c, float x, float y, float size, int col) {
        fill.setColor(col);
        c.drawCircle(X(x - size * 0.35f), Y(y + size * 0.1f), size * 0.3f * k, fill);
        c.drawCircle(X(x), Y(y - size * 0.12f), size * 0.4f * k, fill);
        c.drawCircle(X(x + size * 0.38f), Y(y + size * 0.1f), size * 0.28f * k, fill);
        c.drawRect(X(x - size * 0.35f), Y(y + size * 0.1f), X(x + size * 0.38f), Y(y + size * 0.4f), fill);
    }
    void sun(Canvas c, float x, float y, float rad, int col, float turn) {
        fill.setColor(col);
        c.drawCircle(X(x), Y(y), rad * k, fill);
        line.setColor(col); line.setStrokeWidth(Math.max(1.2f, rad * 0.22f) * k);
        for (int j = 0; j < 8; j++) {
            double a = j * 0.7854 + turn;
            c.drawLine(X(x + (float) Math.cos(a) * rad * 1.4f), Y(y + (float) Math.sin(a) * rad * 1.4f), X(x + (float) Math.cos(a) * rad * 1.85f), Y(y + (float) Math.sin(a) * rad * 1.85f), line);
        }
    }

    // the store sign, pop sounds, help, reset, the burst's cloud, gumballs
    final RectF storeSign = new RectF(832, 8, 958, 46), popsR = new RectF(955, 6, 1058, 24), helpR = new RectF(955, 28, 1058, 50), resetR = new RectF(955, 52, 1058, 74),
            burstR = new RectF(962, 80, 1040, 140), gumR = new RectF(955, 145, 1058, 169), effectsR = new RectF(858, 470, 904, 516);
    void drawRightColumn(Canvas c) {
        // the store sign
        rf.set(X(storeSign.left), Y(storeSign.top), X(storeSign.right), Y(storeSign.bottom));
        fill.setColor(0xff3a2a4c); c.drawRoundRect(rf, 6 * k, 6 * k, fill);
        line.setColor(alpha(0xffff9fc8, 0.8f)); line.setStrokeWidth(1.5f * k); c.drawRoundRect(rf, 6 * k, 6 * k, line);
        text.setTextSize(11 * k); text.setColor(BLUSH);
        c.drawText("balloon store", X(storeSign.left + 18 + 54) - text.measureText("balloon store") / 2, Y(storeSign.centerY() + 4), text);
        float bcx = storeSign.left + 14, bcy = storeSign.centerY() - 2 + 2 * (float) Math.sin(time * 1.7f);
        fill.setColor(HUE[LILAC]); rf.set(X(bcx - 5.5f), Y(bcy - 6.5f), X(bcx + 5.5f), Y(bcy + 6.5f)); c.drawOval(rf, fill);
        fill.setColor(0xb3ffffff); c.drawCircle(X(bcx - 2), Y(bcy - 3), 1.5f * k, fill);
        // pop sounds: a party blower
        boolean on = act.P("sfx").on();
        float px = popsR.left + 16, py = popsR.centerY();
        if (on) { for (int i = 0; i < 4; i++) { fill.setColor(i % 2 == 0 ? 0xffe5409a : 0xffffd65c); c.drawRect(X(px - 4 + 3.2f * i), Y(py - 2), X(px - 0.8f + 3.2f * i), Y(py + 2), fill); } }
        else { line.setColor(alpha(0xffe5409a, 0.6f)); line.setStrokeWidth(1.8f * k); c.drawCircle(X(px + 1), Y(py), 4 * k, line); }
        fill.setColor(alpha(BLUSH, 0.85f)); c.drawRect(X(px - 9), Y(py - 2.5f), X(px - 4), Y(py + 2.5f), fill);
        label(c, on ? "pop sounds on" : "pop sounds off", popsR);
        // help: a little book with a star
        float hb = helpR.left + 16, hy = helpR.centerY() + 1 + 1.5f * (float) Math.sin(time * 1.3f);
        fill.setColor(0xff6b3f8f); rf.set(X(hb - 10), Y(hy - 12), X(hb + 10), Y(hy + 12)); c.drawRoundRect(rf, 3 * k, 3 * k, fill);
        fill.setColor(0xfffdf6e3); c.drawRect(X(hb + 6), Y(hy - 10), X(hb + 10), Y(hy + 10), fill);
        fill.setColor(0xffe5409a); c.drawCircle(X(hb - 1), Y(hy), 4 * k, fill);
        label(c, "help", helpR);
        // reset: a round arrow
        float rx = resetR.left + 16, ry = resetR.centerY();
        line.setColor(alpha(BLUSH, 0.85f)); line.setStrokeWidth(2 * k);
        rf.set(X(rx - 7), Y(ry - 7), X(rx + 7), Y(ry + 7)); c.drawArc(rf, -60, 300, false, line);
        label(c, "reset", resetR);
        // the burst: a rainbow arching out of a little cloud
        float bx = burstR.centerX() + 4, by = burstR.centerY() - 2;
        float sweep = 1.2f + 0.5f * (float) Math.sin(time * 1.3f);
        for (int j = 0; j < 7; j++) {
            float rr = 26 - j * 2.6f;
            rf.set(X(bx - rr), Y(by - rr), X(bx + rr), Y(by + rr));
            line.setColor(alpha(RAINBOW[j], 0.85f)); line.setStrokeWidth(2.8f * k);
            c.drawArc(rf, (float) Math.toDegrees(-sweep), (float) Math.toDegrees(sweep * 1.2f), false, line);
        }
        drawCloud(c, bx - 12, by + 2, 0.36f, 0);
        text.setTextSize(9.5f * k); text.setColor(alpha(BLUSH, 0.75f));
        c.drawText("burst", X(burstR.centerX()) - text.measureText("burst") / 2, Y(burstR.bottom + 4), text);
        // gumballs: a little machine
        float gx = gumR.left + 16, gy = gumR.centerY();
        fill.setColor(0x38ffffff); c.drawCircle(X(gx), Y(gy - 3), 9 * k, fill);
        int[] gh = { PINK, YELLOW, MINT, BLUE, ORANGE };
        for (int j = 0; j < 5; j++) {
            double a = j * 1.2566 + 0.3 * Math.sin(time * 0.9);
            fill.setColor(HUE[gh[j]]);
            c.drawCircle(X(gx + 4.4f * (float) Math.cos(a)), Y(gy - 3 + 4.4f * (float) Math.sin(a)), 2.8f * k, fill);
        }
        line.setColor(0xccffffff); line.setStrokeWidth(1.2f * k); c.drawCircle(X(gx), Y(gy - 3), 9 * k, line);
        fill.setColor(0xffe2477f); rf.set(X(gx - 7), Y(gy + 5), X(gx + 7), Y(gy + 12)); c.drawRoundRect(rf, 2 * k, 2 * k, fill);
        label(c, "gumballs", gumR);
        // bypass, under the card spot (top left)
        boolean byp = act.P("bypass").on();
        rf.set(X(8), Y(8), X(30), Y(20));
        fill.setColor(byp ? alpha(0xffe8607a, 0.9f) : 0x55ffffff); c.drawRoundRect(rf, 6 * k, 6 * k, fill);
        fill.setColor(0xfff3f4fa); c.drawCircle(X(byp ? 24 : 14), Y(14), 5 * k, fill);
        text.setTextSize(10 * k); text.setColor(alpha(BLUSH, 0.85f));
        c.drawText(byp ? "bypassed" : "bypass", X(36), Y(18), text);
        String sc = "scale: " + BalloonActivity.SCALES[Math.round(act.P("scale").get())];
        c.drawText(sc, X(8), Y(40), text);
    }
    void label(Canvas c, String s, RectF r) {
        text.setTextSize(11 * k); text.setColor(alpha(BLUSH, 0.85f));
        c.drawText(s, X(r.left + 30), Y(r.centerY() + 4), text);
    }
    void drawEffectsButton(Canvas c) {
        float cx = effectsR.centerX(), cy = effectsR.centerY();
        fill.setShader(new RadialGradient(X(cx - 7), Y(cy - 8), 26 * k, brighter(HUE[TEAL], 0.45f), darker(HUE[TEAL], 0.7f), Shader.TileMode.CLAMP));
        c.drawCircle(X(cx), Y(cy), 20 * k, fill);
        fill.setShader(null);
        line.setColor(0xfff3f4fa); line.setStrokeWidth(2.5f * k);
        c.drawLine(X(cx - 8), Y(cy + 8), X(cx + 6), Y(cy - 6), line);
        fill.setColor(0xffffd65c); c.drawCircle(X(cx + 7), Y(cy - 7), 3 * k, fill);
        text.setTextSize(9.5f * k); text.setColor(alpha(BLUSH, 0.75f));
        c.drawText("effects", X(cx) - text.measureText("effects") / 2, Y(effectsR.bottom + 12), text);
    }

    void drawBurst(Canvas c, float w, float h) {
        float ph = st[14];
        if (ph <= 0) return;
        if (ph < 1) {
            // the dive: a bright streak falling in from the sky, faster and faster (an original comet, no rider)
            float e = ph * ph;
            float x = 200 + 600 * ph, y = -40 + 300 * e;
            for (int j = 0; j < 7; j++) {
                line.setColor(alpha(RAINBOW[j], 0.7f)); line.setStrokeWidth(4 * k);
                c.drawLine(X(x - 160 * ph), Y(y - 80 * e + j * 4 - 40), X(x), Y(y + j * 4), line);
            }
            fill.setColor(0xffffffff);
            c.drawCircle(X(x), Y(y + 12), 7 * k, fill);
        } else {
            // the rings open out from the middle, red outermost
            float p = Math.min(1, ph - 1);
            for (int j = 0; j < 7; j++) {
                float r = (80 + 900 * p) * (1 - j * 0.05f);
                line.setColor(alpha(RAINBOW[j], 0.6f * (1 - p)));
                line.setStrokeWidth(10 * k);
                c.drawCircle(X(530), Y(300), r * k, line);
            }
        }
    }

    // ============================================================================ physics + touch
    void step(float dt) {
        float gust = st[9], twist = st[10], snow = st[6], helium = st[3];
        for (B b : balloons) {
            if (b.held) continue;
            float tx = b.hx + gust * 40 + (float) Math.sin(time * 3 + b.hx * 0.05f) * twist * 70;
            float ty = b.hy - helium * 25 + 3 * (float) Math.sin(time * 0.9f + b.hx * 0.01f);
            if (b.flying) {
                b.x += b.vx * dt; b.y += b.vy * dt; b.vx *= 0.94f; b.vy *= 0.94f;
                if (Math.abs(b.vx) + Math.abs(b.vy) < 60) b.flying = false;
            } else if (snow < 0.9f) {
                b.vx += (tx - b.x) * 16 * dt; b.vy += (ty - b.y) * 16 * dt;
                b.vx *= 0.88f; b.vy *= 0.88f;
                b.x += b.vx * dt; b.y += b.vy * dt;
            }
        }
    }

    B hit(float x, float y) {
        B best = null;
        float bd = 1e9f;
        for (B b : balloons) {
            float r = Math.max(rxOf(b), 22) + 8;
            float ddx = x - b.x, ddy = y - b.y;
            float d = ddx * ddx + ddy * ddy;
            if (d < r * r * 1.4f && d < bd) { bd = d; best = b; }
        }
        return best;
    }
    B byPid(int pid) { for (B b : balloons) if (b.held && b.pid == pid) return b; return null; }

    int fingers, spreadPid = -1;
    B spreadOwner;
    int pumpPid = -1, catchPid = -1, tankPid = -1, pinPid = -1;
    long lastCaughtTap; int lastCaughtIdx = -1;

    final Runnable inflater = new Runnable() { public void run() {
        boolean any = false;
        long now = System.currentTimeMillis();
        for (B b : balloons) {
            if (!b.held || b.moved || b.spread || b.isSwitch() || b.isSetting()) continue;
            any = true;
            if (now - b.downAt < 350) continue;
            b.p.setNorm(b.p.norm() + (fingers >= 2 ? -0.012f : 0.012f));
        }
        if (any) postDelayed(this, 33);
    } };

    int caughtAt(float x, float y) {
        for (int i = 0; i < 6; i++) {
            if (st[50 + i] == 0) continue;
            float cx = caughtPos[i][0], cy = caughtPos[i][1];
            if (Math.abs(x - cx) < 34 && Math.abs(y - cy) < 40) return i;
        }
        return -1;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked();
        fingers = e.getPointerCount() - ((a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP) ? 1 : 0);
        switch (a) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                getParent().requestDisallowInterceptTouchEvent(true);
                int i = e.getActionIndex(), pid = e.getPointerId(i);
                float x = dx(e.getX(i)), y = dy(e.getY(i));
                // the weather row
                for (int s = 0; s < 10; s++) if (slot(s).contains(x, y)) { act.toggleWeather(SLOT_PARAM[s]); return true; }
                if (storeSign.contains(x, y)) { act.goPage(1); return true; }
                if (popsR.contains(x, y)) { Param p = act.P("sfx"); p.set(p.on() ? 0 : 1); return true; }
                if (helpR.contains(x, y)) { act.showHelp(); return true; }
                if (resetR.contains(x, y)) { act.resetShop(); populate(); return true; }
                if (burstR.contains(x, y)) { Native.cmd(BalloonActivity.M, BalloonActivity.C_BURST, 0, 1, 1.6f, 0); return true; }
                if (gumR.contains(x, y)) { act.goPage(5); return true; }
                if (effectsR.contains(x, y)) { act.goPage(2); return true; }
                if (x < 60 && y < 46) { if (y < 26) { Param p = act.P("bypass"); p.set(p.on() ? 0 : 1); } else act.pickScaleDialog(); return true; }
                if (x > 610 && x < 760 && y > 480 && y < 590) { act.goPage(4); return true; }
                // the pumps
                if (x > 40 && x < 110 && y > 470) { pumpPid = pid; pumpHeld = true; Native.cmd(BalloonActivity.M, BalloonActivity.C_POP_DOWN); return true; }
                if (x > 916 && x < 990 && y > 470 && y < 600 && !(y > 530 && y < 552)) { catchPid = pid; catchHeld = true; Native.cmd(BalloonActivity.M, BalloonActivity.C_CATCH_DOWN); return true; }
                if (x >= 925 && x <= 1010 && y >= 528 && y <= 554) { act.pickNextPitch(); return true; }
                // the tank: drag along its rail; tap the valve for helium
                float tx = tankX();
                if (x > tx - 10 && x < tx + 56 && y > 490 && y < 600) {
                    if (y < 525) { Param p = act.P("helium"); p.set(p.on() ? 0 : 1); return true; }
                    tankPid = pid; return true;
                }
                // the pin
                if (Math.abs(x - pinHomeX) < 26 && Math.abs(y - pinHomeY - 10) < 34) { pinPid = pid; pinDrag = true; pinX = e.getX(i); pinY = e.getY(i); return true; }
                // a caught balloon: tap to retune, double-tap to pop
                int ci = caughtAt(x, y);
                if (ci >= 0) {
                    long now = e.getEventTime();
                    if (ci == lastCaughtIdx && now - lastCaughtTap < 320) { Native.cmd(BalloonActivity.M, BalloonActivity.C_POP_CAUGHT, ci); lastCaughtIdx = -1; }
                    else { lastCaughtIdx = ci; lastCaughtTap = now; final int fi = ci; postDelayed(new Runnable() { public void run() { if (lastCaughtIdx == fi) act.retuneCaught(fi); } }, 340); }
                    return true;
                }
                // a second finger on a held balloon: spread
                for (B b : balloons) if (b.held && !b.moved) {
                    float r = Math.max(rxOf(b), 30) * 2;
                    if (Math.abs(x - b.x) < r && Math.abs(y - b.y) < r) {
                        b.spread = true; b.startNorm = b.p.norm(); b.startDist = Math.max(20, (float) Math.hypot(x - b.x, y - b.y));
                        spreadPid = pid; spreadOwner = b;
                        return true;
                    }
                }
                B b = hit(x, y);
                if (b == null) return true;
                b.held = true; b.pid = pid; b.moved = false; b.spread = false; b.flying = false;
                b.downAt = System.currentTimeMillis(); b.downX = x; b.downY = y; b.lastX = x; b.lastY = y; b.lastT = e.getEventTime();
                b.vx = b.vy = 0;
                removeCallbacks(inflater);
                postDelayed(inflater, 33);
                return true;
            }
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < e.getPointerCount(); i++) {
                    int pid = e.getPointerId(i);
                    float x = dx(e.getX(i)), y = dy(e.getY(i));
                    if (pid == tankPid) { act.P("canister").set(Math.max(0, Math.min(1, (x - 23 - railLeft) / (railRight - railLeft)))); continue; }
                    if (pid == pinPid) { pinX = e.getX(i); pinY = e.getY(i); continue; }
                    if (pid == spreadPid && spreadOwner != null) { spreadOwner.p.setNorm(spreadOwner.startNorm + ((float) Math.hypot(x - spreadOwner.x, y - spreadOwner.y) - spreadOwner.startDist) / 180f); continue; }
                    B b = byPid(pid);
                    if (b == null || b.spread) continue;
                    if (!b.moved && Math.hypot(x - b.downX, y - b.downY) > 10) b.moved = true;
                    if (b.moved) {
                        float dtt = Math.max(1, e.getEventTime() - b.lastT) / 1000f;
                        b.vx = 0.6f * b.vx + 0.4f * (x - b.lastX) / dtt;
                        b.vy = 0.6f * b.vy + 0.4f * (y - b.lastY) / dtt;
                        b.x += x - b.lastX; b.y += y - b.lastY;
                        b.lastX = x; b.lastY = y; b.lastT = e.getEventTime();
                    }
                }
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
            case MotionEvent.ACTION_CANCEL: {
                int i = e.getActionIndex(), pid = e.getPointerId(i);
                if (a == MotionEvent.ACTION_CANCEL || pid == pumpPid) { if (pumpHeld) Native.cmd(BalloonActivity.M, BalloonActivity.C_POP_UP); pumpHeld = false; pumpPid = -1; }
                if (a == MotionEvent.ACTION_CANCEL || pid == catchPid) { if (catchHeld) Native.cmd(BalloonActivity.M, BalloonActivity.C_CATCH_UP); catchHeld = false; catchPid = -1; }
                if (pid == tankPid) tankPid = -1;
                if (pid == pinPid) {
                    // the pin dropped on a caught balloon pops it
                    int ci = caughtAt(dx(pinX), dy(pinY + 14 * k));
                    if (ci >= 0) Native.cmd(BalloonActivity.M, BalloonActivity.C_POP_CAUGHT, ci);
                    pinPid = -1; pinDrag = false;
                }
                if (pid == spreadPid) { spreadPid = -1; if (spreadOwner != null) spreadOwner.spread = false; spreadOwner = null; }
                B b = byPid(pid);
                if (b != null) {
                    b.held = false;
                    long now = System.currentTimeMillis();
                    if (b.moved) {
                        float speed = (float) Math.hypot(b.vx, b.vy);
                        if (speed > 1400) {
                            // flung hard enough: it breaks the barrier, and the burst comes from where it was thrown
                            b.flying = true;
                            Native.cmd(BalloonActivity.M, BalloonActivity.C_BURST, b.x / DW * 2 - 1, Math.min(1.5f, speed / 2000f), 1.0f, 0);
                        }
                    } else if (!b.spread && now - b.downAt < 300) {
                        if (now - b.lastTap < 320) { b.p.reset(); b.lastTap = 0; }
                        else {
                            b.lastTap = now;
                            if (b.isSwitch()) b.p.set(b.p.on() ? 0 : 1);
                            else if (b.isSetting()) { float v = b.p.get() + 1; if (v > b.p.max) v = b.p.min; b.p.set(v); }
                        }
                    }
                }
                if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) for (B q : balloons) q.held = false;
                return true;
            }
        }
        return true;
    }
}
