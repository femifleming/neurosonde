package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;

/** A level / amount: mono label · thin rule · slanted fill · value (faltung). Feed with set(). */
public class Meter extends TView {
    public String label;
    public float value, max = 1, warnAt = 2;
    public boolean db;
    public String text;

    public Meter(Context c, String label) { super(c); this.label = label; }

    public void set(float v) { if (Math.abs(v - value) > 1e-4f) { value = v; invalidate(); } }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), cy = h / 2;
        float n = Math.max(0, Math.min(1, value / max));
        if (db) n = value <= 1e-5f ? 0 : Math.max(0, Math.min(1, (float) (20 * Math.log10(value) + 48) / 48f));
        float labelW = Math.min(w * 0.3f, pLabel.measureText(lc(label)) + Theme.px(12)), valueW = Theme.px(80);
        float l = labelW, r = w - valueW, barH = Math.min(h * 0.4f, Theme.px(14));
        pFill.setColor(f.rule35);
        c.drawRect(l, cy - 0.5f, r, cy + 0.5f, pFill);
        if (n > 0.001f) skewFill(c, l, cy - barH / 2, l + n * (r - l), cy + barH / 2, 0.55f, value >= warnAt ? Theme.WARN : accent);
        String s = text != null ? text : (db ? (value <= 1e-5f ? "-inf" : String.format("%.1f db", 20 * Math.log10(value))) : String.format("%.1f", value));
        leftText(c, lc(label), 0, cy, pLabel);
        rightText(c, lc(s), w, cy, pValue);
    }
}
