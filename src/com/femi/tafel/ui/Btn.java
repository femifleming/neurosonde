package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.Param;

/**
 * Button: mono lowercase text in a rectangular outline (faltung, no slants). Lit / toggled / held = filled with ink,
 * text in the ground colour ("primary"). Kinds:
 *  - action: runs onTap          - toggle bound to a BOOL Param (or a free toggle)
 *  - momentary: onPress/onRelease while held     - onLong: long-press action
 * check = true draws the faltung checkbox (small square + label) instead of a full button.
 */
public class Btn extends TView {
    public String text, sub;
    public Param param;
    public boolean momentary, toggled, held, primary, check;
    public Runnable onTap, onLong, onPress, onRelease;
    private boolean longFired;
    private float shown = -1;
    private final Runnable longCheck = new Runnable() { public void run() {
        if (held && onLong != null) { longFired = true; onLong.run(); invalidate(); }
    } };

    public Btn(Context c, String text) { super(c); this.text = text; }

    public static Btn action(Context c, String text, Runnable r) { Btn b = new Btn(c, text); b.onTap = r; return b; }
    public static Btn toggle(Context c, Param p) { Btn b = new Btn(c, p.label); b.param = p; b.check = true; return b; }
    public static Btn toggle(Context c, Param p, String label) { Btn b = new Btn(c, label); b.param = p; b.check = true; return b; }
    public static Btn hold(Context c, String text, Runnable press, Runnable release) {
        Btn b = new Btn(c, text); b.momentary = true; b.onPress = press; b.onRelease = release; return b;
    }

    public boolean lit() { return param != null ? param.on() : (toggled || primary || (momentary && held)); }

    @Override public boolean tick() {
        if (param == null) return false;
        float v = param.get();
        if (v != shown) { shown = v; return true; }
        return false;
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        boolean on = lit();
        String t = lc(text);
        if (check) {
            // [▱] label  — the checkbox parallelogram, filled when on
            pValue.setTextSize(Math.max(Theme.px(10), Math.min(Theme.px(14), h * 0.42f)));
            float bh = Math.min(h * 0.5f, Theme.px(20)), bw = bh, cy = h / 2;
            if (held) zone(c, 0, 0, w, h, false);
            if (on) skewFill(c, Theme.px(4), cy - bh / 2, Theme.px(4) + bw, cy + bh / 2, 0.6f, f.ink);
            else skewLine(c, Theme.px(4), cy - bh / 2, Theme.px(4) + bw, cy + bh / 2, 0.6f, f.ink, 1.5f);
            pValue.setColor(f.ink);
            leftText(c, fit(t, pValue, w - bw - Theme.px(16)), Theme.px(14) + bw, sub == null ? cy : cy - Theme.px(8), pValue);
            if (sub != null) leftText(c, fit(lc(sub), pLabel, w - bw - Theme.px(16)), Theme.px(14) + bw, cy + Theme.px(10), pLabel);
            return;
        }
        // text fits the cell: smaller type in short buttons
        pValue.setTextSize(Math.max(Theme.px(10), Math.min(Theme.px(14), (sub == null ? h * 0.42f : h * 0.3f))));
        pLabel.setTextSize(Math.max(Theme.px(9), Math.min(Theme.px(13), h * 0.26f)));
        float inset = Theme.px(2);
        if (on) skewFill(c, inset, inset, w - inset, h - inset, Math.min(0.5f, w / h * 0.12f), f.ink);
        else {
            if (held) skewFill(c, inset, inset, w - inset, h - inset, Math.min(0.5f, w / h * 0.12f), f.tint2);
            skewLine(c, inset, inset, w - inset, h - inset, Math.min(0.5f, w / h * 0.12f), f.ink, 1.5f);
        }
        pValue.setColor(on ? f.ground : f.ink);
        float ty = sub == null ? h / 2 : h / 2 - Theme.px(8);
        centerText(c, fit(t, pValue, w - h * 0.6f), w / 2, ty, pValue);
        if (sub != null) {
            pLabel.setColor(on ? Theme.alpha(f.ground, 0.8f) : f.dim);
            centerText(c, fit(lc(sub), pLabel, w - h * 0.6f), w / 2, h / 2 + Theme.px(10), pLabel);
            pLabel.setColor(f.dim);
        }
        pValue.setColor(f.ink);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                held = true;
                longFired = false;
                if (momentary && onPress != null) onPress.run();
                if (onLong != null) postDelayed(longCheck, 650);
                invalidate();
                return true;
            case MotionEvent.ACTION_UP:
                held = false;
                removeCallbacks(longCheck);
                boolean inside = e.getX() >= 0 && e.getY() >= 0 && e.getX() <= getWidth() && e.getY() <= getHeight();
                if (momentary) { if (onRelease != null) onRelease.run(); }
                else if (!longFired && inside) {
                    if (param != null) param.set(param.on() ? 0 : 1);
                    else if (onTap == null) toggled = !toggled;
                    if (onTap != null) onTap.run();
                }
                invalidate();
                return true;
            case MotionEvent.ACTION_CANCEL:
                held = false;
                removeCallbacks(longCheck);
                if (momentary && onRelease != null) onRelease.run();
                invalidate();
                return true;
        }
        return true;
    }
}
