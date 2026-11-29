package com.femi.tafel.apps;

import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import com.femi.tafel.ui.Theme;

/**
 * The Balloon Shop's art, drawn in code the way the user's Mac app draws it (PluginEditor.cpp / MoreUi.h):
 * latex balloons, satin bows, gift boxes, cartoon clouds, round toy tokens, glass gumballs, candy sliders, the weather
 * icons, the easel and chalkboard. Coordinates are in a design space; X()/Y()/S() map to the screen.
 *
 * The characters are ORIGINAL: Rosie the balloon seller (with moods for snow, cold, heat, rain, sleep, pops and
 * bursts), Marvello the visiting magician and Hoot the owl librarian. No pictures, fonts or characters from elsewhere.
 */
public class ShopArt {
    // the original's colours
    public static final int[] HUE = { 0xff2f8fe0, 0xffffcf2e, 0xffff5d9e, 0xff35cf92, 0xff9a6cf0, 0xffff8a2a, 0xff1fc4c6 };
    public static final int BLUE = 0, YELLOW = 1, PINK = 2, MINT = 3, LILAC = 4, ORANGE = 5, TEAL = 6;
    public static final int DEEP = 0xff1c2638, BLUSH = 0xfff6c9dc, DUSTY = 0xffe79ab9, ROSE = 0xffc26b93, PLUM = 0xff3a2a4c, SIGN = 0xffff9fc8;
    public static final int[] RAINBOW = { 0xffe0453a, 0xfff28c28, 0xfff6d53c, 0xff5bbf4a, 0xff3e8fd8, 0xff4b4bb8, 0xff8f55c8 };

    public float k = 1, ox = 0, oy = 0;
    public final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG), text = new Paint(Paint.ANTI_ALIAS_FLAG);
    public final Path path = new Path();
    public final RectF rf = new RectF();
    final Path unitBody = new Path(), unitWin = new Path(), body = new Path(), win = new Path();
    final Matrix mtx = new Matrix();
    final Shader[] latex = new Shader[7], glow = new Shader[7], sheen = new Shader[7];

    public ShopArt() {
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeCap(Paint.Cap.ROUND);
        line.setStrokeJoin(Paint.Join.ROUND);
        text.setTypeface(Theme.sansMed);
        float ry = 1.18f;
        unitBody.moveTo(0, -ry);
        unitBody.cubicTo(0.58f, -ry, 1, -ry * 0.52f, 1, -ry * 0.02f);
        unitBody.cubicTo(1, ry * 0.48f, 0.42f, ry * 0.90f, 0.08f, ry * 0.99f);
        unitBody.lineTo(-0.08f, ry * 0.99f);
        unitBody.cubicTo(-0.42f, ry * 0.90f, -1, ry * 0.48f, -1, -ry * 0.02f);
        unitBody.cubicTo(-1, -ry * 0.52f, -0.58f, -ry, 0, -ry);
        unitBody.close();
        unitWin.addRoundRect(new RectF(-0.21f, -0.13f, 0.21f, 0.13f), 0.1f, 0.1f, Path.Direction.CW);
        Matrix m = new Matrix();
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

    // ---- mapping and colour helpers
    public void fit(float w, float h, float dw, float dh) { k = Math.min(w / dw, h / dh); ox = (w - dw * k) / 2; oy = (h - dh * k) / 2; }
    public float X(float x) { return ox + x * k; }
    public float Y(float y) { return oy + y * k; }
    public float S(float s) { return s * k; }
    public float dx(float sx) { return (sx - ox) / k; }
    public float dy(float sy) { return (sy - oy) / k; }
    public static int brighter(int c, float a) { float t = Math.min(1, a / (1 + a)); return Theme.mix(c, 0xffffffff, t * 0.9f); }
    public static int darker(int c, float a) { float t = Math.min(1, a / (1 + a)); return Theme.mix(c, 0xff000000, t); }
    public static int alpha(int c, float a) { return (c & 0x00ffffff) | (Math.max(0, Math.min(255, (int) (a * 255))) << 24); }
    static int inkOn(int base) { return Theme.brightness(base) > 0.72f ? darker(base, 0.9f) : 0xffffffff; }

    public void rect(Canvas c, float l, float t, float r, float b) { rf.set(X(l), Y(t), X(r), Y(b)); }
    public void textC(Canvas c, String s, float x, float y, float size, int col) { text.setTextSize(S(size)); text.setColor(col); c.drawText(s, X(x) - text.measureText(s) / 2, Y(y), text); }
    public void textL(Canvas c, String s, float x, float y, float size, int col) { text.setTextSize(S(size)); text.setColor(col); c.drawText(s, X(x), Y(y), text); }
    public float textW(String s, float size) { text.setTextSize(S(size)); return text.measureText(s) / k; }

    // ============================================================================ balloons
    /** a latex balloon (after SadLookAndFeel::drawBalloon). rx in design units */
    public void balloon(Canvas c, float cx, float cy, float rx, int hue, String label, String value, boolean hot, float frost, float murk, float wet, float labelSize) {
        int base = HUE[hue];
        float sx = X(cx), sy = Y(cy), srx = S(rx), kn = Math.max(3, rx * 0.18f);
        if (hot) { fill.setColor(alpha(base, 0.3f)); c.drawCircle(sx, sy, srx * 1.55f, fill); }
        path.reset();
        path.moveTo(sx - srx * 0.09f, sy + srx * 1.18f * 0.97f);
        path.quadTo(sx - srx * 0.02f, sy + srx * 1.18f + S(kn) * 0.25f, sx - srx * 0.06f, sy + srx * 1.18f + S(kn) * 0.6f);
        path.lineTo(sx + srx * 0.06f, sy + srx * 1.18f + S(kn) * 0.6f);
        path.quadTo(sx + srx * 0.02f, sy + srx * 1.18f + S(kn) * 0.25f, sx + srx * 0.09f, sy + srx * 1.18f * 0.97f);
        path.close();
        fill.setColor(darker(base, 0.45f));
        c.drawPath(path, fill);
        fill.setColor(darker(base, 0.3f));
        float kw = Math.max(2.3f * k, srx * 0.13f), kh = Math.max(1.5f * k, srx * 0.075f), ky = sy + srx * 1.18f + S(kn) * 0.72f;
        rf.set(sx - kw, ky - kh, sx + kw, ky + kh);
        c.drawOval(rf, fill);
        mtx.reset();
        mtx.setScale(srx, srx);
        mtx.postTranslate(sx, sy);
        unitBody.transform(mtx, body);
        unitWin.transform(mtx, win);
        latex[hue].setLocalMatrix(mtx); glow[hue].setLocalMatrix(mtx); sheen[hue].setLocalMatrix(mtx);
        fill.setShader(latex[hue]); fill.setAlpha(242); c.drawPath(body, fill); fill.setAlpha(255);
        fill.setShader(glow[hue]); c.drawPath(body, fill); fill.setShader(null);
        c.save();
        c.clipPath(body);
        line.setStrokeWidth(0.18f * srx);
        line.setColor(alpha(darker(base, 1.0f), 0.38f));
        c.drawPath(body, line);
        if (murk > 0) { fill.setColor(alpha(0xff0a0f1c, 0.62f * Math.min(1, murk))); c.drawPath(body, fill); }
        if (wet > 0.01f) {
            fill.setColor(alpha(0xff000000, 0.14f * wet)); c.drawPath(body, fill);
            float[][] beads = { { -0.35f, -0.30f, 0.11f }, { 0.30f, -0.45f, 0.08f }, { 0.42f, 0.10f, 0.10f }, { -0.10f, 0.35f, 0.09f }, { -0.48f, 0.18f, 0.07f }, { 0.12f, -0.05f, 0.07f } };
            int n = Math.min(6, (int) Math.ceil(wet * 6));
            for (int i = 0; i < n; i++) {
                float bx = sx + beads[i][0] * srx, by = sy + beads[i][1] * srx * 1.18f, br = beads[i][2] * srx;
                fill.setColor(alpha(brighter(base, 0.6f), 0.55f * wet)); c.drawCircle(bx, by, br, fill);
                fill.setColor(alpha(0xffffffff, 0.95f * wet)); c.drawCircle(bx - br * 0.35f, by - br * 0.5f, br * 0.25f, fill);
            }
        }
        if (frost > 0) { fill.setColor(alpha(0xffeef8ff, 0.5f * frost)); c.drawPath(body, fill); }
        fill.setShader(sheen[hue]); c.drawPath(body, fill); fill.setShader(null);
        fill.setColor(0xd0ffffff); c.drawPath(win, fill);
        fill.setColor(0xf2ffffff);
        rf.set(sx - 0.155f * srx, sy + (-0.755f - 0.045f) * srx, sx - 0.045f * srx, sy + (-0.755f + 0.045f) * srx);
        c.drawOval(rf, fill);
        line.setStrokeWidth(0.07f * srx); line.setColor(0x38ffffff);
        rf.set(sx - 0.84f * srx, sy - 0.99f * srx, sx + 0.84f * srx, sy + 0.99f * srx);
        c.drawArc(rf, 104, 61, false, line);
        c.restore();
        // printed on it
        int ik = inkOn(base);
        String[] lines = label.split("\n");
        float ls = S(labelSize), lh = ls * 1.05f;
        text.setTextSize(ls);
        float total = lines.length * lh + (value.length() > 0 ? S(labelSize + 2) : 0);
        float y = sy + srx * 0.07f - total * 0.5f;
        for (String l : lines) {
            if (l.length() == 0) continue;
            text.setTextSize(ls);
            float tw = text.measureText(l);
            if (ik == 0xffffffff) { text.setColor(0x4d000000); c.drawText(l, sx - tw / 2, y + lh * 0.8f + S(0.8f), text); }
            text.setColor(alpha(ik, 0.9f));
            c.drawText(l, sx - tw / 2, y + lh * 0.8f, text);
            y += lh;
        }
        if (value.length() > 0) {
            text.setTextSize(S(labelSize + 1));
            text.setColor(alpha(ik, 0.85f));
            float tw = text.measureText(value);
            c.drawText(value, sx - tw / 2, y + S(labelSize + 1), text);
        }
    }

    /** a satin ribbon bow (after BalloonEditor::drawBow); sc = size */
    public void bow(Canvas c, float x, float y, int hue, float sc) {
        int base = HUE[hue];
        fill.setColor(0x47000000);
        rect(c, x - 22 * sc, y + 14 * sc, x + 22 * sc, y + 21 * sc); c.drawOval(rf, fill);
        for (int s = -1; s <= 1; s += 2) {
            path.reset();
            path.moveTo(X(x + s * 2 * sc), Y(y + 3 * sc));
            path.cubicTo(X(x + s * 8 * sc), Y(y + 12 * sc), X(x + s * 10 * sc), Y(y + 18 * sc), X(x + s * 15 * sc), Y(y + 26 * sc));
            path.lineTo(X(x + s * 8 * sc), Y(y + 24 * sc));
            path.lineTo(X(x + s * 4 * sc), Y(y + 29 * sc));
            path.cubicTo(X(x + s * 2 * sc), Y(y + 20 * sc), X(x), Y(y + 12 * sc), X(x - s * 2 * sc), Y(y + 4 * sc));
            path.close();
            fill.setColor(darker(base, 0.45f));
            c.drawPath(path, fill);
        }
        for (int s = -1; s <= 1; s += 2) {
            path.reset();
            path.moveTo(X(x), Y(y));
            path.cubicTo(X(x + s * 10 * sc), Y(y - 20 * sc), X(x + s * 30 * sc), Y(y - 16 * sc), X(x + s * 28 * sc), Y(y - 2 * sc));
            path.cubicTo(X(x + s * 27 * sc), Y(y + 10 * sc), X(x + s * 12 * sc), Y(y + 8 * sc), X(x), Y(y));
            path.close();
            fill.setShader(new LinearGradient(X(x + s * 16 * sc), Y(y - 12 * sc), X(x + s * 6 * sc), Y(y + 8 * sc), brighter(base, 0.35f), darker(base, 0.6f), Shader.TileMode.CLAMP));
            c.drawPath(path, fill);
            fill.setShader(null);
            line.setStrokeWidth(S(1)); line.setColor(0x73ffffff);
            c.drawPath(path, line);
        }
        fill.setColor(brighter(base, 0.1f));
        rect(c, x - 5 * sc, y - 5.5f * sc, x + 5 * sc, y + 5.5f * sc); c.drawOval(rf, fill);
    }

    /** a gift box from the balloon store (after BalloonEditor::drawGiftBox) */
    public void giftBox(Canvas c, float x, float knotY, int hue, float sc) {
        int base = HUE[hue];
        float by = knotY + 15 * sc;
        fill.setColor(0x4d000000); rect(c, x - 17 * sc, by + 9 * sc, x + 17 * sc, by + 13 * sc); c.drawOval(rf, fill);
        fill.setColor(base); rect(c, x - 13 * sc, by - 10 * sc, x + 13 * sc, by + 10 * sc); c.drawRoundRect(rf, S(2.5f), S(2.5f), fill);
        fill.setColor(darker(base, 0.3f)); rect(c, x - 12 * sc, by + 2 * sc, x + 12 * sc, by + 9 * sc); c.drawRect(rf, fill);
        fill.setColor(brighter(base, 0.25f)); rect(c, x - 15 * sc, by - 13.5f * sc, x + 15 * sc, by - 6.5f * sc); c.drawRoundRect(rf, S(2), S(2), fill);
        fill.setColor(0xebffffff); rect(c, x - 2 * sc, by - 13.5f * sc, x + 2 * sc, by + 10 * sc); c.drawRect(rf, fill);
        line.setColor(0xebffffff); line.setStrokeWidth(S(2 * sc));
        rect(c, x - 9.5f * sc, by - 18.5f * sc, x - 0.5f * sc, by - 12.5f * sc); c.drawOval(rf, line);
        rect(c, x + 0.5f * sc, by - 18.5f * sc, x + 9.5f * sc, by - 12.5f * sc); c.drawOval(rf, line);
    }

    /** a flat cartoon cloud (after BalloonEditor::drawCloud) */
    public void cloud(Canvas c, float cx, float cy, float s, float dark) {
        float[][] puffs = { { -30, 4, 18 }, { -12, -8, 22 }, { 12, -12, 24 }, { 32, 0, 18 }, { 0, 8, 20 } };
        int fc = Theme.mix(0xffc7d2ea, 0xff4a5677, dark), lc = Theme.mix(0xff7d8db3, 0xff262f47, dark);
        line.setColor(lc); line.setStrokeWidth(S(2.8f));
        for (float[] p : puffs) c.drawCircle(X(cx + p[0] * s), Y(cy + p[1] * s), S(p[2] * s), line);
        fill.setColor(fc);
        for (float[] p : puffs) c.drawCircle(X(cx + p[0] * s), Y(cy + p[1] * s), S(p[2] * s), fill);
        fill.setColor(brighter(fc, 0.25f));
        rect(c, cx - 22 * s, cy - 30 * s, cx + 4 * s, cy - 18 * s); c.drawOval(rf, fill);
    }

    /** a round toy token (after BalloonEditor::drawToken): a glossy disc, lit when on */
    public void token(Canvas c, float cx, float cy, float r, int hue, boolean lit) {
        int base = lit ? HUE[hue] : darker(Theme.mix(HUE[hue], 0xff808080, 0.8f), 0.5f);
        fill.setColor(0x59000000); rect(c, cx - r * 0.85f, cy + r - 1, cx + r * 0.85f, cy + r + 4); c.drawOval(rf, fill);
        fill.setShader(new RadialGradient(X(cx - r * 0.35f), Y(cy - r * 0.4f), S(r * 1.5f), new int[] { brighter(base, 0.45f), base, darker(base, 0.7f) }, new float[] { 0, 0.5f, 1 }, Shader.TileMode.CLAMP));
        c.drawCircle(X(cx), Y(cy), S(r), fill);
        fill.setShader(null);
        line.setColor(alpha(darker(base, 0.9f), 0.5f)); line.setStrokeWidth(S(1.6f));
        c.drawCircle(X(cx), Y(cy), S(r - 0.8f), line);
        fill.setColor(0x80ffffff); c.drawCircle(X(cx - r * 0.35f), Y(cy - r * 0.4f), S(r * 0.18f), fill);
    }

    /** a glass gumball that fills with colour as the value goes up, its value written inside */
    public void gumball(Canvas c, float cx, float cy, float r, int hue, float n, String value) {
        fill.setColor(0x26ffffff); c.drawCircle(X(cx), Y(cy), S(r), fill);
        c.save();
        path.reset(); path.addCircle(X(cx), Y(cy), S(r - 1.5f), Path.Direction.CW);
        c.clipPath(path);
        fill.setShader(new RadialGradient(X(cx - r * 0.3f), Y(cy - r * 0.3f), S(r * 1.6f), brighter(HUE[hue], 0.3f), darker(HUE[hue], 0.4f), Shader.TileMode.CLAMP));
        rect(c, cx - r, cy + r - 2 * r * Math.max(0, Math.min(1, n)), cx + r, cy + r); c.drawRect(rf, fill);
        fill.setShader(null);
        c.restore();
        line.setColor(0xccffffff); line.setStrokeWidth(S(1.4f)); c.drawCircle(X(cx), Y(cy), S(r), line);
        fill.setColor(0xb3ffffff); c.drawCircle(X(cx - r * 0.38f), Y(cy - r * 0.42f), S(r * 0.14f), fill);
        if (value != null) {
            text.setTextSize(S(Math.min(12, r * 0.55f)));
            text.setColor(0x66000000);
            float tw = text.measureText(value);
            c.drawText(value, X(cx) - tw / 2 + S(0.8f), Y(cy) + S(4.8f), text);
            text.setColor(0xffffffff);
            c.drawText(value, X(cx) - tw / 2, Y(cy) + S(4), text);
        }
    }

    /** a candy slider: a rounded track, the filled part striped like candy, a gumball thumb */
    public void candy(Canvas c, float l, float t, float r, float b, int hue, float n, String label, String value) {
        float cy = (t + b) / 2, h = b - t;
        textL(c, label, l, t - 4, 11, alpha(BLUSH, 0.85f));
        float tw = textW(value, 11);
        textL(c, value, r - tw, t - 4, 11, BLUSH);
        fill.setColor(0x40000000); rect(c, l, cy - h * 0.28f, r, cy + h * 0.28f); c.drawRoundRect(rf, S(h * 0.28f), S(h * 0.28f), fill);
        float x = l + (r - l) * Math.max(0, Math.min(1, n));
        c.save();
        rect(c, l, cy - h * 0.28f, x, cy + h * 0.28f);
        c.clipRect(rf);
        for (float sx = l - h; sx < x + h; sx += h * 0.6f) {
            fill.setColor(((int) ((sx - l) / (h * 0.6f)) & 1) == 0 ? HUE[hue] : brighter(HUE[hue], 0.6f));
            path.reset();
            path.moveTo(X(sx), Y(cy + h * 0.3f)); path.lineTo(X(sx + h * 0.3f), Y(cy - h * 0.3f)); path.lineTo(X(sx + h * 0.6f), Y(cy - h * 0.3f)); path.lineTo(X(sx + h * 0.3f), Y(cy + h * 0.3f)); path.close();
            c.drawPath(path, fill);
        }
        c.restore();
        gumball(c, x, cy, h * 0.42f, hue, 1, null);
    }

    /** a dark sweet-shop panel with a pink rim */
    public void panel(Canvas c, float l, float t, float r, float b) {
        fill.setColor(alpha(PLUM, 0.92f)); rect(c, l, t, r, b); c.drawRoundRect(rf, S(10), S(10), fill);
        line.setColor(alpha(SIGN, 0.7f)); line.setStrokeWidth(S(1.5f)); c.drawRoundRect(rf, S(10), S(10), line);
    }

    /** a back-to-the-shop balloon button */
    public void backBalloon(Canvas c, float x, float y) {
        balloon(c, x, y, 20, PINK, "shop", "", false, 0, 0, 0, 9);
        line.setColor(0x99eae4f0); line.setStrokeWidth(S(1));
        c.drawLine(X(x), Y(y + 26), X(x + 3), Y(y + 46), line);
    }

    // ============================================================================ weather icons (after SkyArt::drawSlot)
    public void weatherIcon(Canvas c, int i, float cx, float cy, float s, boolean on, float time) {
        float a = on ? 1 : 0.72f, move = on ? time : 0;
        int white = alpha(0xfff3f4fa, a);
        switch (i) {
            case 0: sun(c, cx - s * 0.22f, cy - s * 0.2f, s * 0.2f, alpha(0xffffcf3a, a), move * 0.5f); iconCloud(c, cx + s * 0.08f, cy + s * 0.1f, s * 0.8f, alpha(0xffc9cfe4, a)); break;
            case 1:
                iconCloud(c, cx, cy - s * 0.12f, s * 0.85f, alpha(0xffaab2cf, a));
                line.setStrokeWidth(S(s * 0.07f));
                for (int j = 0; j < 3; j++) {
                    float u = on ? (move * 1.6f + j * 0.33f) % 1 : 0;
                    float x = cx - s * 0.25f + j * s * 0.25f, y = cy + s * 0.3f + u * s * 0.16f;
                    line.setColor(alpha(0xffbcd6ff, a * (on ? 1 - 0.6f * u : 1)));
                    c.drawLine(X(x), Y(y), X(x - s * 0.06f), Y(y + s * 0.2f), line);
                }
                break;
            case 2:
                line.setColor(white); line.setStrokeWidth(S(s * 0.08f));
                for (int j = 0; j < 3; j++) {
                    double ang = j * 1.0472 + move * 0.4;
                    c.drawLine(X(cx - (float) Math.cos(ang) * s * 0.42f), Y(cy - (float) Math.sin(ang) * s * 0.42f), X(cx + (float) Math.cos(ang) * s * 0.42f), Y(cy + (float) Math.sin(ang) * s * 0.42f), line);
                }
                break;
            case 3:
                sun(c, cx, cy - s * 0.12f, s * 0.2f, alpha(0xffffb02e, a), move * 0.6f);
                line.setColor(alpha(0xffffb02e, a)); line.setStrokeWidth(S(s * 0.06f));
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
                line.setColor(white); line.setStrokeWidth(S(s * 0.1f));
                for (int j = 0; j < 3; j++) {
                    float d = on ? 2 * (float) Math.sin(time * 1.3f + j * 2) : 0;
                    c.drawLine(X(cx + rows[j][0] * s + d), Y(cy + rows[j][2] * s), X(cx + rows[j][1] * s + d), Y(cy + rows[j][2] * s), line);
                }
                break;
            }
            case 5:
                line.setColor(white); line.setStrokeWidth(S(s * 0.08f));
                for (int j = 0; j < 2; j++) {
                    float d = on ? 2.5f * (float) Math.sin(time * 4 + j * 1.5f) : 0;
                    float y = cy - s * 0.12f + j * s * 0.26f, ccy = y + (j == 0 ? -s * 0.13f : s * 0.13f);
                    c.drawLine(X(cx - s * 0.42f + d), Y(y), X(cx + s * 0.18f + d), Y(y), line);
                    rect(c, cx + s * 0.05f + d, ccy - s * 0.13f, cx + s * 0.31f + d, ccy + s * 0.13f);
                    c.drawArc(rf, j == 0 ? 90 : 270, j == 0 ? -240 : 240, false, line);
                }
                break;
            case 6:
                iconCloud(c, cx, cy - s * 0.15f, s * 0.8f, alpha(0xffaab2cf, a));
                fill.setColor(white);
                for (int j = 0; j < 3; j++) {
                    float bounce = on ? Math.abs((float) Math.sin(time * 5 + j * 1.1f)) * s * 0.12f : 0;
                    c.drawCircle(X(cx - s * 0.24f + j * s * 0.24f), Y(cy + s * 0.42f + (j % 2) * s * 0.06f - bounce), S(s * 0.07f), fill);
                }
                break;
            case 7: {
                int[] cols = { 0xff4cffa0, 0xff59e0ff, 0xffa77bff };
                line.setStrokeWidth(S(s * 0.12f));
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
                line.setColor(white); line.setStrokeWidth(S(s * 0.07f));
                for (int j = 0; j < 4; j++) {
                    float ww = s * (0.42f - j * 0.09f), y = cy - s * 0.3f + j * s * 0.19f, d = on ? 3 * (float) Math.sin(time * 6 + j) : 0;
                    c.drawLine(X(cx - ww + d), Y(y), X(cx + ww + d), Y(y), line);
                }
                break;
            default:
                rect(c, cx - s * 0.36f, cy - s * 0.2f, cx + s * 0.36f, cy + s * 0.2f);
                fill.setColor(on ? alpha(0xff7fd96a, 0.9f) : 0x66ffffff);
                c.drawRoundRect(rf, S(s * 0.2f), S(s * 0.2f), fill);
                fill.setColor(0xfff3f4fa);
                c.drawCircle(X(on ? cx + s * 0.16f : cx - s * 0.16f), Y(cy), S(s * 0.16f), fill);
        }
    }
    void iconCloud(Canvas c, float x, float y, float size, int col) {
        fill.setColor(col);
        c.drawCircle(X(x - size * 0.35f), Y(y + size * 0.1f), S(size * 0.3f), fill);
        c.drawCircle(X(x), Y(y - size * 0.12f), S(size * 0.4f), fill);
        c.drawCircle(X(x + size * 0.38f), Y(y + size * 0.1f), S(size * 0.28f), fill);
        rect(c, x - size * 0.35f, y + size * 0.1f, x + size * 0.38f, y + size * 0.4f); c.drawRect(rf, fill);
    }
    void sun(Canvas c, float x, float y, float rad, int col, float turn) {
        fill.setColor(col);
        c.drawCircle(X(x), Y(y), S(rad), fill);
        line.setColor(col); line.setStrokeWidth(S(Math.max(1.2f, rad * 0.22f)));
        for (int j = 0; j < 8; j++) {
            double a = j * 0.7854 + turn;
            c.drawLine(X(x + (float) Math.cos(a) * rad * 1.4f), Y(y + (float) Math.sin(a) * rad * 1.4f), X(x + (float) Math.cos(a) * rad * 1.85f), Y(y + (float) Math.sin(a) * rad * 1.85f), line);
        }
    }

    // ============================================================================ the easel + chalkboard (after Chalkboard::drawEasel)
    /** the easel with its slate at (l,t) w wide (design units); returns the slate's plot rect in rf2 */
    public final RectF plot = new RectF();
    public void easel(Canvas c, float l, float t, float w, boolean legs) {
        float kk = w / 640f;
        if (legs) {
            float[][] lg = { { 70, 300, 40, 428 }, { 570, 300, 600, 428 }, { 320, 300, 320, 410 }, { 48, 392, 592, 392 } };
            line.setStrokeWidth(S(13 * kk)); line.setColor(0xff5e3a1e);
            for (float[] q : lg) c.drawLine(X(l + q[0] * kk), Y(t + q[1] * kk), X(l + q[2] * kk), Y(t + q[3] * kk), line);
            line.setStrokeWidth(S(9 * kk)); line.setColor(0xffa8723f);
            for (float[] q : lg) c.drawLine(X(l + q[0] * kk), Y(t + q[1] * kk), X(l + q[2] * kk), Y(t + q[3] * kk), line);
        }
        fill.setColor(0xff5e3a1e); rect(c, l + 18 * kk, t + 18 * kk, l + 622 * kk, t + 322 * kk); c.drawRoundRect(rf, S(10 * kk), S(10 * kk), fill);
        fill.setColor(0xffa8723f); rect(c, l + 20 * kk, t + 20 * kk, l + 620 * kk, t + 320 * kk); c.drawRoundRect(rf, S(9 * kk), S(9 * kk), fill);
        rect(c, l + 36 * kk, t + 36 * kk, l + 604 * kk, t + 304 * kk);
        fill.setShader(new LinearGradient(rf.left, rf.top, rf.right, rf.bottom, 0xff35574a, 0xff27443a, Shader.TileMode.CLAMP));
        c.drawRect(rf, fill);
        fill.setShader(null);
        fill.setColor(0x09ffffff);
        for (int i = 0; i < 6; i++) { rect(c, l + (80 + i * 90) * kk, t + (60 + (i * 53) % 180) * kk, l + (180 + i * 90) * kk, t + (100 + (i * 53) % 180) * kk); c.drawOval(rf, fill); }
        fill.setColor(0xff8a5a32); rect(c, l + 40 * kk, t + 318 * kk, l + 600 * kk, t + 328 * kk); c.drawRoundRect(rf, S(3 * kk), S(3 * kk), fill);
        fill.setColor(0xfff3f0e6); rect(c, l + 440 * kk, t + 311 * kk, l + 474 * kk, t + 318 * kk); c.drawRoundRect(rf, S(3 * kk), S(3 * kk), fill);
        fill.setColor(SIGN); rect(c, l + 490 * kk, t + 307 * kk, l + 536 * kk, t + 318 * kk); c.drawRoundRect(rf, S(2 * kk), S(2 * kk), fill);
        plot.set(l + 80 * kk, t + 70 * kk, l + 560 * kk, t + 280 * kk);
    }

    // ============================================================================ the original characters
    /**
     * Rosie, the balloon seller (an original character): behind her striped cart, polka-dot headscarf, striped apron.
     * mood: 0 happy, 1 cold, 2 heat, 3 wet (umbrella), 4 snow, 5 sleep, 6 scared, 7 wow, 8 floaty (helium)
     */
    public void rosie(Canvas c, float x, float y, int mood, float time, float s) {
        float shiver = mood == 1 ? 1.5f * (float) Math.sin(time * 40) : 0;
        float lift = mood == 8 ? 6 + 3 * (float) Math.sin(time * 2) : (mood == 6 ? 4 : 0);
        float hx = x + shiver, hy = y - 54 * s - lift;
        // the cart (in front of her)
        // her: dress, apron, arms
        fill.setColor(0xff5b7bd6); rect(c, hx - 16 * s, hy + 18 * s, hx + 16 * s, hy + 58 * s); c.drawRoundRect(rf, S(8 * s), S(8 * s), fill);
        for (int i = 0; i < 4; i++) { fill.setColor(i % 2 == 0 ? 0xfffff4f8 : 0xffff8fb8); rect(c, hx - 11 * s + i * 5.5f * s, hy + 26 * s, hx - 5.5f * s + i * 5.5f * s, hy + 56 * s); c.drawRect(rf, fill); }
        line.setColor(0xfff2c29c); line.setStrokeWidth(S(5 * s));
        if (mood == 6) { c.drawLine(X(hx - 14 * s), Y(hy + 24 * s), X(hx - 24 * s), Y(hy + 4 * s), line); c.drawLine(X(hx + 14 * s), Y(hy + 24 * s), X(hx + 24 * s), Y(hy + 4 * s), line); }
        else if (mood == 2) { c.drawLine(X(hx + 14 * s), Y(hy + 24 * s), X(hx + 26 * s), Y(hy + 10 * s), line); }
        else if (mood == 3) { c.drawLine(X(hx + 14 * s), Y(hy + 24 * s), X(hx + 22 * s), Y(hy + 14 * s), line); }
        else { c.drawLine(X(hx + 14 * s), Y(hy + 24 * s), X(hx + 24 * s), Y(hy + 36 * s), line); }
        // head
        fill.setColor(mood == 1 ? 0xffe8c7b4 : 0xfff2c29c);
        c.drawCircle(X(hx), Y(hy), S(15 * s), fill);
        // hair + headscarf with dots
        fill.setColor(0xff8a3b1e);
        rect(c, hx - 16 * s, hy - 16 * s, hx + 16 * s, hy + 2 * s); c.drawArc(rf, 180, 180, true, fill);
        c.drawCircle(X(hx - 14 * s), Y(hy + 4 * s), S(4.5f * s), fill);
        c.drawCircle(X(hx + 14 * s), Y(hy + 4 * s), S(4.5f * s), fill);
        fill.setColor(mood == 4 ? 0xffeef6ff : 0xffff5d9e);
        rect(c, hx - 15 * s, hy - 17 * s, hx + 15 * s, hy - 4 * s); c.drawArc(rf, 180, 180, true, fill);
        fill.setColor(0xfffff4f8);
        for (int i = 0; i < 4; i++) c.drawCircle(X(hx - 9 * s + i * 6 * s), Y(hy - 11 * s + (i % 2) * 2 * s), S(1.3f * s), fill);
        // cheeks
        fill.setColor(mood == 2 ? 0x99ff4d4d : 0x66ff7a8a);
        c.drawCircle(X(hx - 8 * s), Y(hy + 4 * s), S(3 * s), fill);
        c.drawCircle(X(hx + 8 * s), Y(hy + 4 * s), S(3 * s), fill);
        // eyes
        fill.setColor(0xff2b2233); line.setColor(0xff2b2233); line.setStrokeWidth(S(1.4f * s));
        if (mood == 5) {
            rect(c, hx - 8 * s, hy - 3 * s, hx - 3 * s, hy + 2 * s); c.drawArc(rf, 0, 180, false, line);
            rect(c, hx + 3 * s, hy - 3 * s, hx + 8 * s, hy + 2 * s); c.drawArc(rf, 0, 180, false, line);
        } else if (mood == 6 || mood == 7) {
            fill.setColor(0xffffffff); c.drawCircle(X(hx - 5.5f * s), Y(hy - 1 * s), S(3.2f * s), fill); c.drawCircle(X(hx + 5.5f * s), Y(hy - 1 * s), S(3.2f * s), fill);
            fill.setColor(mood == 7 ? 0xffffb02e : 0xff2b2233); c.drawCircle(X(hx - 5.5f * s), Y(hy - 1 * s), S(1.6f * s), fill); c.drawCircle(X(hx + 5.5f * s), Y(hy - 1 * s), S(1.6f * s), fill);
        } else {
            c.drawCircle(X(hx - 5.5f * s), Y(hy - 1 * s), S(1.7f * s), fill);
            c.drawCircle(X(hx + 5.5f * s), Y(hy - 1 * s), S(1.7f * s), fill);
        }
        // mouth
        if (mood == 7 || mood == 6) { fill.setColor(0xff7a2a3a); rect(c, hx - 3 * s, hy + 5 * s, hx + 3 * s, hy + 11 * s); c.drawOval(rf, fill); }
        else if (mood == 1) { line.setColor(0xff2b2233); path.reset(); for (int i = 0; i <= 4; i++) { float px = hx - 5 * s + i * 2.5f * s, py = hy + 8 * s + (i % 2) * 1.5f * s; if (i == 0) path.moveTo(X(px), Y(py)); else path.lineTo(X(px), Y(py)); } c.drawPath(path, line); }
        else if (mood == 5) { line.setColor(0xff2b2233); c.drawLine(X(hx - 2 * s), Y(hy + 8 * s), X(hx + 2 * s), Y(hy + 8 * s), line); }
        else { line.setColor(0xff7a2a3a); rect(c, hx - 5 * s, hy + 2 * s, hx + 5 * s, hy + 10 * s); c.drawArc(rf, 20, 140, false, line); }
        // moods' extras
        if (mood == 1 || mood == 4) { // scarf, red nose
            fill.setColor(0xff4cb0a0); rect(c, hx - 14 * s, hy + 12 * s, hx + 14 * s, hy + 19 * s); c.drawRoundRect(rf, S(3 * s), S(3 * s), fill);
            rect(c, hx + 6 * s, hy + 16 * s, hx + 12 * s, hy + 32 * s); c.drawRoundRect(rf, S(2 * s), S(2 * s), fill);
            fill.setColor(0xffff6b6b); c.drawCircle(X(hx), Y(hy + 3 * s), S(2.2f * s), fill);
        }
        if (mood == 4) { fill.setColor(0xffffffff); for (int i = 0; i < 5; i++) c.drawCircle(X(hx - 12 * s + i * 6 * s), Y(hy - 16 * s - (i % 2) * 2 * s), S(2.2f * s), fill); }
        if (mood == 2) { // sweat + a paper fan
            fill.setColor(0xcc8fd0ff); c.drawCircle(X(hx - 13 * s), Y(hy - 4 * s + (time * 20 % 10) * s), S(2 * s), fill);
            float fa = 20 * (float) Math.sin(time * 9);
            c.save(); c.rotate(fa, X(hx + 27 * s), Y(hy + 10 * s));
            fill.setColor(0xfff6d53c); rect(c, hx + 20 * s, hy - 6 * s, hx + 40 * s, hy + 14 * s); c.drawArc(rf, 200, 140, true, fill);
            c.restore();
        }
        if (mood == 3) { // an umbrella
            float ux = hx + 22 * s, uy = hy - 22 * s;
            line.setColor(0xff2b3247); line.setStrokeWidth(S(2 * s)); c.drawLine(X(ux), Y(uy), X(ux), Y(hy + 16 * s), line);
            fill.setColor(0xff35cf92); rect(c, ux - 26 * s, uy - 14 * s, ux + 26 * s, uy + 14 * s); c.drawArc(rf, 180, 180, true, fill);
            fill.setColor(0xfffff4f8); for (int i = 0; i < 3; i++) { rect(c, ux - 26 * s + i * 17 * s, uy - 3 * s, ux - 9 * s + i * 17 * s, uy + 3 * s); c.drawArc(rf, 0, 180, true, fill); }
        }
        if (mood == 5) { textL(c, "z", hx + 14 * s, hy - 14 * s - (time * 6 % 8) * s, 10 * s, alpha(BLUSH, 0.8f)); textL(c, "z", hx + 20 * s, hy - 22 * s - (time * 6 % 8) * s, 13 * s, alpha(BLUSH, 0.6f)); }
        if (mood == 7) for (int i = 0; i < 5; i++) { fill.setColor(RAINBOW[i]); double a = time * 3 + i * 1.26; c.drawCircle(X(hx + (float) Math.cos(a) * 24 * s), Y(hy - 6 * s + (float) Math.sin(a) * 12 * s), S(2 * s), fill); }
        if (mood == 8) { fill.setColor(0xaad8f3ff); for (int i = 0; i < 4; i++) c.drawCircle(X(hx - 18 * s + i * 12 * s), Y(hy + 40 * s + 4 * (float) Math.sin(time * 3 + i) * s), S(1.8f * s), fill); }
    }

    /** her cart: a striped awning and a plum body, wheels, a bunch of little balloons on top */
    public void cart(Canvas c, float x, float y, float time, float s) {
        fill.setColor(0x47000000); rect(c, x - 52 * s, y + 48 * s, x + 52 * s, y + 56 * s); c.drawOval(rf, fill);
        fill.setColor(0xff7a4b8c); rect(c, x - 44 * s, y + 6 * s, x + 44 * s, y + 42 * s); c.drawRoundRect(rf, S(5 * s), S(5 * s), fill);
        fill.setColor(BLUSH); for (int i = 0; i < 5; i++) { rect(c, x - 40 * s + i * 17.5f * s, y + 10 * s, x - 32 * s + i * 17.5f * s, y + 38 * s); c.drawRect(rf, fill); }
        textC(c, "balloons", x, y + 30 * s, 9 * s, 0xff3a2a4c);
        for (int i = 0; i < 6; i++) {
            fill.setColor(i % 2 == 0 ? 0xffff5d9e : 0xfffff4f8);
            rect(c, x - 50 * s + i * 16.7f * s, y - 32 * s, x - 33.3f * s + i * 16.7f * s, y - 18 * s); c.drawRect(rf, fill);
            rect(c, x - 50 * s + i * 16.7f * s, y - 24 * s, x - 33.3f * s + i * 16.7f * s, y - 12 * s); c.drawArc(rf, 0, 180, true, fill);
        }
        fill.setColor(0xff5e3a1e);
        rect(c, x - 46 * s, y - 18 * s, x - 42 * s, y + 6 * s); c.drawRect(rf, fill);
        rect(c, x + 42 * s, y - 18 * s, x + 46 * s, y + 6 * s); c.drawRect(rf, fill);
        for (int sd = -1; sd <= 1; sd += 2) {
            fill.setColor(0xff2b3247); c.drawCircle(X(x + sd * 28 * s), Y(y + 46 * s), S(10 * s), fill);
            fill.setColor(0xffb7bfd3); c.drawCircle(X(x + sd * 28 * s), Y(y + 46 * s), S(3 * s), fill);
        }
        int[] hs = { PINK, YELLOW, MINT, BLUE, LILAC };
        for (int i = 0; i < 5; i++) {
            float bx = x - 30 * s + i * 15 * s, by = y - 64 * s - (i % 2) * 10 * s + 2 * s * (float) Math.sin(time * 1.4f + i);
            line.setColor(0x99eae4f0); line.setStrokeWidth(S(0.8f));
            c.drawLine(X(bx), Y(by + 8 * s), X(x - 10 * s + i * 5 * s), Y(y - 32 * s), line);
            fill.setColor(HUE[hs[i]]); rect(c, bx - 6 * s, by - 8 * s, bx + 6 * s, by + 7 * s); c.drawOval(rf, fill);
            fill.setColor(0xb3ffffff); c.drawCircle(X(bx - 2 * s), Y(by - 3 * s), S(1.6f * s), fill);
        }
    }

    /** Marvello, the visiting magician (original): top hat, star-spangled cape, a wand that zaps */
    public void magician(Canvas c, float x, float y, float time, float alphaV, float s) {
        int a8 = (int) (255 * Math.max(0, Math.min(1, alphaV)));
        // a puff of smoke he arrives in
        fill.setColor(alpha(0xffe8e4f0, 0.5f * alphaV));
        for (int i = 0; i < 6; i++) c.drawCircle(X(x - 30 * s + i * 12 * s), Y(y + 6 * s + 4 * s * (float) Math.sin(i + time)), S(12 * s), fill);
        // cape
        fill.setColor(alpha(0xff2a1f5c, alphaV));
        path.reset();
        path.moveTo(X(x - 8 * s), Y(y - 70 * s)); path.lineTo(X(x - 30 * s), Y(y)); path.lineTo(X(x + 30 * s), Y(y)); path.lineTo(X(x + 8 * s), Y(y - 70 * s)); path.close();
        c.drawPath(path, fill);
        fill.setColor(alpha(0xffffd65c, alphaV));
        for (int i = 0; i < 6; i++) c.drawCircle(X(x - 18 * s + (i % 3) * 18 * s), Y(y - 40 * s + (i / 3) * 24 * s), S(1.8f * s), fill);
        // face, moustache, bow tie
        fill.setColor(alpha(0xffe9c1a0, alphaV)); c.drawCircle(X(x), Y(y - 80 * s), S(12 * s), fill);
        fill.setColor(alpha(0xff2b2233, alphaV));
        c.drawCircle(X(x - 4 * s), Y(y - 83 * s), S(1.6f * s), fill); c.drawCircle(X(x + 4 * s), Y(y - 83 * s), S(1.6f * s), fill);
        line.setColor(alpha(0xff2b2233, alphaV)); line.setStrokeWidth(S(2.2f * s));
        rect(c, x - 9 * s, y - 80 * s, x, y - 72 * s); c.drawArc(rf, 0, 180, false, line);
        rect(c, x, y - 80 * s, x + 9 * s, y - 72 * s); c.drawArc(rf, 0, 180, false, line);
        fill.setColor(alpha(0xffe0453a, alphaV));
        path.reset(); path.moveTo(X(x), Y(y - 67 * s)); path.lineTo(X(x - 7 * s), Y(y - 71 * s)); path.lineTo(X(x - 7 * s), Y(y - 63 * s)); path.close(); c.drawPath(path, fill);
        path.reset(); path.moveTo(X(x), Y(y - 67 * s)); path.lineTo(X(x + 7 * s), Y(y - 71 * s)); path.lineTo(X(x + 7 * s), Y(y - 63 * s)); path.close(); c.drawPath(path, fill);
        // top hat with a band
        fill.setColor(alpha(0xff1d1830, alphaV));
        rect(c, x - 16 * s, y - 94 * s, x + 16 * s, y - 89 * s); c.drawRoundRect(rf, S(2 * s), S(2 * s), fill);
        rect(c, x - 10 * s, y - 120 * s, x + 10 * s, y - 92 * s); c.drawRect(rf, fill);
        fill.setColor(alpha(0xff9a6cf0, alphaV)); rect(c, x - 10 * s, y - 100 * s, x + 10 * s, y - 95 * s); c.drawRect(rf, fill);
        // the wand and its sparkle
        float wa = (float) Math.sin(time * 6) * 0.3f;
        float wx = x + 34 * s, wy = y - 70 * s - 16 * s * wa;
        line.setColor(alpha(0xff2b2233, alphaV)); line.setStrokeWidth(S(2.5f * s)); c.drawLine(X(x + 14 * s), Y(y - 52 * s), X(wx), Y(wy), line);
        fill.setColor(alpha(0xffffffff, alphaV)); c.drawCircle(X(wx), Y(wy), S(2.5f * s), fill);
        for (int i = 0; i < 6; i++) {
            fill.setColor(alpha(RAINBOW[i], alphaV));
            double an = time * 5 + i;
            c.drawCircle(X(wx + (float) Math.cos(an) * 9 * s), Y(wy + (float) Math.sin(an) * 9 * s), S(1.6f * s), fill);
        }
        textC(c, "marvello!", x, y + 22 * s, 11 * s, alpha(BLUSH, alphaV));
        fill.setAlpha(255);
        if (a8 < 0) a8 = 0;
    }

    /** Hoot, the owl librarian (original): round glasses, a book under one wing, perched on a stack of books */
    public void owl(Canvas c, float x, float y, float time, float s) {
        int[] books = { 0xff6b3f8f, 0xff2f8fe0, 0xffe5409a };
        for (int i = 0; i < 3; i++) { fill.setColor(books[i]); rect(c, x - 30 * s + i * 2 * s, y + 10 * s + i * 10 * s, x + 30 * s - i * 3 * s, y + 20 * s + i * 10 * s); c.drawRoundRect(rf, S(2 * s), S(2 * s), fill); fill.setColor(0xfffdf6e3); rect(c, x + 24 * s - i * 3 * s, y + 12 * s + i * 10 * s, x + 28 * s - i * 3 * s, y + 18 * s + i * 10 * s); c.drawRect(rf, fill); }
        fill.setColor(0xff8a6a4a); rect(c, x - 22 * s, y - 40 * s, x + 22 * s, y + 14 * s); c.drawOval(rf, fill);
        fill.setColor(0xffd9c2a0); rect(c, x - 14 * s, y - 18 * s, x + 14 * s, y + 12 * s); c.drawOval(rf, fill);
        fill.setColor(0xff8a6a4a);
        path.reset(); path.moveTo(X(x - 18 * s), Y(y - 34 * s)); path.lineTo(X(x - 12 * s), Y(y - 48 * s)); path.lineTo(X(x - 6 * s), Y(y - 36 * s)); path.close(); c.drawPath(path, fill);
        path.reset(); path.moveTo(X(x + 18 * s), Y(y - 34 * s)); path.lineTo(X(x + 12 * s), Y(y - 48 * s)); path.lineTo(X(x + 6 * s), Y(y - 36 * s)); path.close(); c.drawPath(path, fill);
        boolean blink = (time % 4) < 0.15f;
        for (int sd = -1; sd <= 1; sd += 2) {
            fill.setColor(0xffffffff); c.drawCircle(X(x + sd * 8 * s), Y(y - 24 * s), S(7 * s), fill);
            line.setColor(0xff2b2233); line.setStrokeWidth(S(1.6f * s)); c.drawCircle(X(x + sd * 8 * s), Y(y - 24 * s), S(8 * s), line);
            fill.setColor(0xff2b2233);
            if (blink) c.drawLine(X(x + sd * 8 * s - 4 * s), Y(y - 24 * s), X(x + sd * 8 * s + 4 * s), Y(y - 24 * s), line);
            else c.drawCircle(X(x + sd * 8 * s), Y(y - 24 * s), S(3 * s), fill);
        }
        line.setColor(0xff2b2233); c.drawLine(X(x - 1 * s), Y(y - 24 * s), X(x + 1 * s), Y(y - 24 * s), line);
        fill.setColor(0xffffb02e);
        path.reset(); path.moveTo(X(x - 3 * s), Y(y - 18 * s)); path.lineTo(X(x + 3 * s), Y(y - 18 * s)); path.lineTo(X(x), Y(y - 12 * s)); path.close(); c.drawPath(path, fill);
        fill.setColor(0xffe5409a); rect(c, x + 12 * s, y - 6 * s, x + 30 * s, y + 8 * s); c.drawRoundRect(rf, S(2 * s), S(2 * s), fill);
    }
}
