package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.View;

/**
 * Base for Tafel widgets in the faltung look. Every widget takes the screen's colour field (Theme.cur)
 * when it is made: ground, ink, hairlines, fill (= the field's accent). tick() runs ~30x/s.
 */
public abstract class TView extends View {
    public Theme.Field f;
    /** the fill colour (slider fills, lit things); defaults to the field's accent, readable on the ground */
    public int accent;
    protected final Paint pFill = Theme.fill(0xFFFFFFFF), pLine = Theme.stroke(0xFF000000, 1);
    protected final Paint pLabel, pValue, pWord;
    protected final RectF rf = new RectF();
    protected final Path path = new Path();

    public TView(Context c) {
        super(c);
        f = Theme.cur;
        accent = Theme.onField(f, f.accent);
        pLabel = Theme.mono(f.dim, 13, false);
        pValue = Theme.mono(f.ink, 14, true);
        pWord = Theme.text(f.ink, 15, true);
        pLine.setColor(f.rule35);
    }

    public TView accent(int color) { accent = color; invalidate(); return this; }
    public TView field(Theme.Field fl) {
        f = fl;
        accent = Theme.onField(f, f.accent);
        pLabel.setColor(f.dim); pValue.setColor(f.ink); pWord.setColor(f.ink); pLine.setColor(f.rule35);
        invalidate();
        return this;
    }

    /** Refresh from the engine; return true to redraw. */
    public boolean tick() { return false; }

    /** a touch zone on the field: flat tint, no rounded card, hairline frame */
    protected void zone(Canvas c, float l, float t, float r, float b, boolean pressed) {
        pFill.setColor(pressed ? f.tint2 : f.tint);
        c.drawRect(l, t, r, b, pFill);
    }

    /** kept for older call sites: draws a flat zone in the given colour */
    protected void panel(Canvas c, float l, float t, float r, float b, int color) {
        pFill.setColor(color);
        c.drawRect(l, t, r, b, pFill);
    }

    protected void skewFill(Canvas c, float l, float t, float r, float b, float skew, int color) {
        pFill.setColor(color);
        c.drawPath(Theme.skew(path, l, t, r, b, skew), pFill);
    }

    protected void skewLine(Canvas c, float l, float t, float r, float b, float skew, int color, float widthDp) {
        pLine.setColor(color);
        pLine.setStrokeWidth(Theme.px(widthDp));
        c.drawPath(Theme.skew(path, l, t, r, b, skew), pLine);
        pLine.setStrokeWidth(Theme.px(1));
        pLine.setColor(f.rule35);
    }

    protected static void centerText(Canvas c, String s, float cx, float cy, Paint p) {
        float w = p.measureText(s);
        c.drawText(s, cx - w / 2, cy - (p.ascent() + p.descent()) / 2, p);
    }

    protected static void leftText(Canvas c, String s, float x, float cy, Paint p) {
        c.drawText(s, x, cy - (p.ascent() + p.descent()) / 2, p);
    }

    protected static void rightText(Canvas c, String s, float r, float cy, Paint p) {
        c.drawText(s, r - p.measureText(s), cy - (p.ascent() + p.descent()) / 2, p);
    }

    protected static String fit(String s, Paint p, float maxW) {
        if (p.measureText(s) <= maxW) return s;
        while (s.length() > 1 && p.measureText(s + "…") > maxW) s = s.substring(0, s.length() - 1);
        return s + "…";
    }

    public static String lc(String s) { return s == null ? "" : s.toLowerCase(java.util.Locale.US); }
}
