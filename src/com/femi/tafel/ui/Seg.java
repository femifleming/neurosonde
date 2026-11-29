package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.Param;

/**
 * faltung tabs: every option in mono, the current one a skewed fill of the field's accent with ink text.
 * Bound to an INT Param or free (index + onPick). Tap or slide across to choose. Optional title above.
 */
public class Seg extends TView {
    public final String[] items;
    public Param param;
    public int index;
    public String title;
    public boolean vertical;
    public Pick onPick;
    private float shown = -1;

    public interface Pick { void pick(int i); }

    public Seg(Context c, Param p, String... items) {
        super(c);
        param = p;
        this.items = items;
        title = p != null ? p.label : null;
    }
    public Seg(Context c, String title, String[] items, Pick pick) {
        super(c);
        this.items = items;
        this.title = title;
        onPick = pick;
    }

    int cur() { return param != null ? Math.round(param.get() - param.min) : index; }

    @Override public boolean tick() {
        if (param == null) return false;
        float v = param.get();
        if (v != shown) { shown = v; return true; }
        return false;
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        float top = 0;
        if (title != null && !vertical) {
            top = Theme.px(18);
            c.drawText(lc(title), 0, Theme.px(12), pLabel);
        }
        int n = items.length, sel = cur();
        pFill.setColor(f.rule25);
        if (!vertical) c.drawRect(0, h - 1, w, h, pFill);
        for (int i = 0; i < n; i++) {
            float l, t, r, b;
            if (vertical) { l = 0; r = w; t = top + (h - top) * i / n + 2; b = top + (h - top) * (i + 1) / n - 2; }
            else { t = top + 2; b = h - 3; l = w * i / n + 2; r = w * (i + 1) / n - 2; }
            if (i == sel) skewFill(c, l, t, r, b, Math.min(0.35f, (r - l) / (b - t) * 0.1f), accent);
            // the selected tab's text sits on the fill: pick its ink (the fill becomes ink on some fields)
            pValue.setColor(i == sel ? Theme.inkFor(accent) : f.ink);
            centerText(c, fit(lc(items[i]), pValue, r - l - 6), (l + r) / 2, (t + b) / 2, pValue);
        }
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked();
        if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
        if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
            int n = items.length;
            float fr = vertical ? e.getY() / getHeight() : e.getX() / getWidth();
            int i = Math.max(0, Math.min(n - 1, (int) (fr * n)));
            if (i != cur()) {
                if (param != null) param.set(param.min + i);
                else index = i;
                if (onPick != null) onPick.pick(i);
                invalidate();
            }
        }
        return true;
    }
}
