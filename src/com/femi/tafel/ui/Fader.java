package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.Param;

/**
 * The faltung slider for touch, bound to a Param: label · thin rule · rectangular fill · 2 px edge · value.
 * Drag anywhere on it (relative, so a touch never jumps the value). Double-tap = default. A second finger
 * while dragging makes it 5x finer. Bipolar params fill from zero. Vertical variant for tall cells.
 */
public class Fader extends TView {
    public final Param p;
    public boolean vertical;
    public String labelOverride;
    private float startNorm, startPos;
    private long lastTap;
    private boolean fine, dragging;
    private float shown = -999;
    public Listener listener;

    public interface Listener { void changed(Fader f, float value); }

    public Fader(Context c, Param p) { this(c, p, false); }
    public Fader(Context c, Param p, boolean vertical) {
        super(c);
        this.p = p;
        this.vertical = vertical;
    }

    @Override public boolean tick() {
        float v = p.get();
        if (v != shown) { shown = v; return true; }
        return false;
    }

    String label() { return lc(labelOverride != null ? labelOverride : p.label); }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        float n = p.norm();
        boolean bipolar = p.min < 0 && p.max > 0;
        float z = bipolar ? p.toNorm(0) : 0;
        if (dragging) zone(c, 0, 0, w, h, false);
        if (vertical) {
            float top = Theme.px(26), bot = h - Theme.px(26), cx = w / 2;
            pFill.setColor(f.rule35);
            c.drawRect(cx - 0.5f, top, cx + 0.5f, bot, pFill);
            float y = bot - n * (bot - top), y0 = bot - z * (bot - top);
            float bw = Math.min(w * 0.42f, Theme.px(26));
            // slanted fill: a parallelogram leaning right
            float a = Math.min(y, y0), b = Math.max(y, y0);
            if (b - a > 1) {
                pFill.setColor(Theme.alpha(accent, dragging ? 1f : 0.92f));
                c.drawRect(cx - bw / 2, a, cx + bw / 2, b, pFill);
            }
            pFill.setColor(f.edge);
            c.drawRect(cx - bw / 2 - Theme.px(4), y - Theme.px(1), cx + bw / 2 + Theme.px(4), y + Theme.px(1), pFill);
            centerText(c, fit(label(), pLabel, w - 4), w / 2, Theme.px(12), pLabel);
            centerText(c, fit(p.format(p.get()), pValue, w - 4), w / 2, h - Theme.px(12), pValue);
            return;
        }
        // horizontal. Wide: label | rule + fill | value on one line. Narrow (< 300 dp): label and value on top,
        // the bar underneath, so nothing ever runs into the next control.
        String v = p.format(p.get());
        float pad = Theme.px(6);
        boolean stacked = w < Theme.px(300) && h >= Theme.px(26);
        float l, r, cy, barH;
        if (stacked) {
            float ts = Math.max(Theme.px(10), Math.min(Theme.px(13), h * 0.34f));
            pLabel.setTextSize(ts); pValue.setTextSize(ts);
            float ty = h * 0.40f;
            float vw = pValue.measureText(v);
            leftText(c, fit(label(), pLabel, w - vw - pad * 3), 0, ty, pLabel);
            rightText(c, v, w - pad, ty, pValue);
            l = 0; r = w - pad; cy = h * 0.78f; barH = Math.min(h * 0.24f, Theme.px(10));
        } else {
            pLabel.setTextSize(Theme.px(13)); pValue.setTextSize(Theme.px(14));
            float valueW = Math.max(pValue.measureText(v), pValue.measureText("-00.0 db")) + pad * 2;
            float labelW = Math.min(w * 0.34f, pLabel.measureText(label()) + pad * 2);
            cy = h / 2;
            leftText(c, fit(label(), pLabel, labelW - pad), 0, cy, pLabel);
            rightText(c, v, w - pad, cy, pValue);
            l = labelW; r = w - valueW; barH = Math.min(h * 0.42f, Theme.px(18));
        }
        pFill.setColor(f.rule35);
        c.drawRect(l, cy - 0.5f, r, cy + 0.5f, pFill);
        float x = l + n * (r - l), x0 = l + z * (r - l);
        float a = Math.min(x, x0), b = Math.max(x, x0);
        if (b - a > 1) skewFill(c, a, cy - barH / 2, b, cy + barH / 2, 0, Theme.alpha(accent, dragging ? 1f : 0.92f));
        pFill.setColor(f.edge);
        c.drawRect(x - Theme.px(1), cy - barH / 2 - Theme.px(3), x + Theme.px(1), cy + barH / 2 + Theme.px(3), pFill);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float pos = vertical ? -e.getY(0) / Math.max(1, getHeight() - Theme.px(52)) : e.getX(0) / Math.max(1, getWidth() * 0.6f);
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                getParent().requestDisallowInterceptTouchEvent(true);
                long now = e.getEventTime();
                if (now - lastTap < 280) { p.reset(); changed(); lastTap = 0; dragging = false; invalidate(); return true; }
                lastTap = now;
                startNorm = p.norm();
                startPos = pos;
                dragging = true;
                fine = false;
                invalidate();
                return true;
            case MotionEvent.ACTION_POINTER_DOWN:
                fine = true;
                startNorm = p.norm();
                startPos = pos;
                return true;
            case MotionEvent.ACTION_MOVE:
                if (!dragging) return true;
                p.setNorm(startNorm + (pos - startPos) * (fine ? 0.2f : 1.0f));
                changed();
                invalidate();
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                dragging = false;
                invalidate();
                return true;
        }
        return true;
    }

    private void changed() { if (listener != null) listener.changed(this, p.get()); }
}
