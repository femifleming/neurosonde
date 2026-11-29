package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.Param;

/** XY pad (faltung: tinted zone, hairline grid, a skewed marker with a white edge). Double-tap resets. */
public class XYPad extends TView {
    public final Param px, py;
    private long lastTap;
    private boolean down;
    private float sx = -1, sy = -1;

    public XYPad(Context c, Param x, Param y) { super(c); px = x; py = y; }

    @Override public boolean tick() {
        float a = px.get(), b = py.get();
        if (a != sx || b != sy) { sx = a; sy = b; return true; }
        return false;
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        zone(c, 0, 0, w, h, down);
        pFill.setColor(f.rule15);
        for (int i = 1; i < 4; i++) { c.drawRect(w * i / 4, 0, w * i / 4 + 1, h, pFill); c.drawRect(0, h * i / 4, w, h * i / 4 + 1, pFill); }
        float x = px.norm() * w, y = (1 - py.norm()) * h;
        pFill.setColor(f.rule35);
        c.drawRect(x, 0, x + 1, h, pFill);
        c.drawRect(0, y, w, y + 1, pFill);
        float s = Theme.px(16);
        skewFill(c, x - s, y - s * 0.6f, x + s, y + s * 0.6f, 0.55f, accent);
        pFill.setColor(f.edge);
        c.drawRect(x - Theme.px(1), y - s, x + Theme.px(1), y + s, pFill);
        c.drawText(lc(px.label) + "  " + px.format(px.get()), Theme.px(8), h - Theme.px(8), pLabel);
        c.drawText(lc(py.label) + "  " + py.format(py.get()), Theme.px(8), Theme.px(18), pLabel);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked();
        if (a == MotionEvent.ACTION_DOWN) {
            getParent().requestDisallowInterceptTouchEvent(true);
            if (e.getEventTime() - lastTap < 280) { px.reset(); py.reset(); lastTap = 0; invalidate(); return true; }
            lastTap = e.getEventTime();
            down = true;
        }
        if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
            px.setNorm(e.getX(0) / getWidth());
            py.setNorm(1 - e.getY(0) / getHeight());
            invalidate();
        }
        if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) { down = false; invalidate(); }
        return true;
    }
}
