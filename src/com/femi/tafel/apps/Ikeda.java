package com.femi.tafel.apps;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import com.femi.tafel.Param;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;

/**
 * Neurosonde's own look on the tablet (after ~/neural-instrument/Source/ui/Theme.h, "after Ryoji Ikeda"):
 * black ground, white hairlines and pixels, tiny lowercase type in greys, numbers in IBM Plex Mono, ruler ticks
 * as the only ornament; things told apart by brightness and solid vs hollow marks. Strictly rectilinear.
 */
final class Ikeda {
    /** where something else pushes a control (the words): drawn as a hollow tick, in the control's units */
    interface Off { float off(Param p); }
    static Off offsets;

    static final int BG = 0xFF000000, EDGE = 0xFF262626, TEXT = 0xFFEEEEEE, TEXT2 = 0xFF999999, MUTED = 0xFF595959, RAISED = 0xFF0A0A0A, SEL = 0xFF1A1A1A;

    static Paint mono(int color, float sp) { return Theme.mono(color, sp, false); }
    static Paint monoMed(int color, float sp) { return Theme.mono(color, sp, true); }

    /** a ruler: fine ticks, longer every 5 / 10 (the gauge strip) */
    static void ruler(Canvas c, Paint p, float l, float t, float r, float b, float step, int color) {
        p.setColor(color);
        int k = 0;
        for (float x = l; x <= r; x += step, ++k) {
            float h = k % 10 == 0 ? (b - t) : (k % 5 == 0 ? (b - t) * 0.6f : (b - t) * 0.3f);
            c.drawRect(x, b - h, x + Math.max(1, Theme.dp * 0.7f), b, p);
        }
    }

    /** a window: hairline frame, corner crosses, index + lowercase title, a ruler under the title (no fill) */
    static class Win extends TView {
        final String title, right;
        final int index;
        Win(Context c, int index, String title, String right) { super(c); this.index = index; this.title = title; this.right = right; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), a = Theme.px(4);
            pFill.setColor(EDGE);
            c.drawRect(0, 0, w, 1, pFill); c.drawRect(0, h - 1, w, h, pFill); c.drawRect(0, 0, 1, h, pFill); c.drawRect(w - 1, 0, w, h, pFill);
            pFill.setColor(Theme.alpha(0xFFFFFFFF, 0.7f));
            float[][] cs = { { 0, 0 }, { w - 1, 0 }, { 0, h - 1 }, { w - 1, h - 1 } };
            for (float[] p : cs) { c.drawRect(p[0] - a, p[1], p[0] + a + 1, p[1] + 1, pFill); c.drawRect(p[0], p[1] - a, p[0] + 1, p[1] + a + 1, pFill); }
            Paint t = mono(TEXT2, 11);
            c.drawText(String.format("%02x  %s", index, title), Theme.px(8), Theme.px(15), t);
            if (right != null) { t.setColor(MUTED); c.drawText(right, w - Theme.px(8) - t.measureText(right), Theme.px(15), t); }
            ruler(c, pFill, Theme.px(8), Theme.px(20), w - Theme.px(8), Theme.px(24), Theme.px(4), Theme.alpha(0xFFFFFFFF, 0.16f));
        }
    }

    /** label · value above, a ruler of ticks below; the ticks up to the value lit, a tall white tick at the value */
    static class Slider extends TView {
        final Param p;
        String label;
        float startN, startX;
        long lastTap;
        boolean drag, fine;
        float shown = -999;
        final Paint lab = mono(TEXT2, 12), val = mono(TEXT, 12);
        Slider(Context c, Param p) { super(c); this.p = p; label = lc(p.label); }
        @Override public boolean tick() { float v = p.get(); if (v != shown || offsets != null) { shown = v; return true; } return false; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            if (drag) { pFill.setColor(SEL); c.drawRect(0, 0, w, h, pFill); }
            float ty = h * 0.38f;
            c.drawText(label, Theme.px(2), ty, lab);
            String v = p.format(p.get());
            c.drawText(v, w - Theme.px(2) - val.measureText(v), ty, val);
            float t0 = h * 0.55f, b = h - Theme.px(5), step = Theme.px(4);
            float n = p.norm();
            float l = Theme.px(2), r = w - Theme.px(2);
            boolean bip = p.min < 0 && p.max > 0;
            float z = bip ? l + p.toNorm(0) * (r - l) : l;
            float xv = l + n * (r - l);
            int k = 0;
            for (float x = l; x <= r; x += step, ++k) {
                float hh = k % 10 == 0 ? (b - t0) : (k % 5 == 0 ? (b - t0) * 0.6f : (b - t0) * 0.35f);
                boolean lit = x >= Math.min(z, xv) && x <= Math.max(z, xv);
                pFill.setColor(lit ? Theme.alpha(0xFFFFFFFF, 0.75f) : Theme.alpha(0xFFFFFFFF, 0.2f));
                c.drawRect(x, b - hh, x + Math.max(1, Theme.dp * 0.7f), b, pFill);
            }
            pFill.setColor(0xFFFFFFFF);
            c.drawRect(xv - Theme.px(1), t0 - Theme.px(4), xv + Theme.px(1), b + Theme.px(2), pFill);
            float o = offsets != null ? offsets.off(p) : 0;
            if (Math.abs(o) > 1e-4f * Math.max(1, Math.abs(p.max - p.min))) {
                float xo = l + p.toNorm(p.clamp(p.get() + o)) * (r - l);
                pLine.setColor(0xFFFFFFFF); pLine.setStrokeWidth(Theme.px(1));
                c.drawRect(xo - Theme.px(3), t0 - Theme.px(6), xo + Theme.px(3), b + Theme.px(2), pLine);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float x = e.getX(0) / Math.max(1, getWidth());
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    if (e.getEventTime() - lastTap < 280) { p.reset(); lastTap = 0; invalidate(); return true; }
                    lastTap = e.getEventTime();
                    startN = p.norm(); startX = x; drag = true; fine = false; invalidate(); return true;
                case MotionEvent.ACTION_POINTER_DOWN: fine = true; startN = p.norm(); startX = x; return true;
                case MotionEvent.ACTION_MOVE: if (drag) { p.setNorm(startN + (x - startX) * (fine ? 0.2f : 1f)); invalidate(); } return true;
                case MotionEvent.ACTION_UP: case MotionEvent.ACTION_CANCEL: drag = false; invalidate(); return true;
            }
            return true;
        }
    }

    /** a switch: a box; on = white filled with black text, off = hollow; a small square marks it */
    static class Toggle extends TView {
        final Param p;
        final String text;
        boolean held;
        float shown = -1;
        Runnable after;
        final Paint t = mono(TEXT, 12);
        Toggle(Context c, Param p, String text) { super(c); this.p = p; this.text = text; }
        @Override public boolean tick() { float v = p.get(); if (v != shown) { shown = v; return true; } return false; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), in = Theme.px(3);
            boolean on = p.on();
            if (on) { pFill.setColor(0xFFFFFFFF); c.drawRect(in, in, w - in, h - in, pFill); }
            else {
                pFill.setColor(held ? SEL : BG); c.drawRect(in, in, w - in, h - in, pFill);
                pLine.setColor(Theme.alpha(0xFFFFFFFF, 0.55f)); pLine.setStrokeWidth(1); c.drawRect(in, in, w - in, h - in, pLine);
            }
            float q = Theme.px(3);
            pFill.setColor(on ? BG : Theme.alpha(0xFFFFFFFF, 0.6f));
            float cx = in + Theme.px(12), cy = h / 2;
            if (on) c.drawRect(cx - q, cy - q, cx + q, cy + q, pFill);
            else { pLine.setColor(Theme.alpha(0xFFFFFFFF, 0.6f)); c.drawRect(cx - q, cy - q, cx + q, cy + q, pLine); }
            t.setColor(on ? BG : TEXT);
            centerText(c, fit(text, t, w - Theme.px(40)), w / 2 + Theme.px(8), h / 2, t);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) { held = true; invalidate(); }
            if (a == MotionEvent.ACTION_UP) { held = false; p.set(p.on() ? 0 : 1); if (after != null) after.run(); invalidate(); }
            if (a == MotionEvent.ACTION_CANCEL) { held = false; invalidate(); }
            return true;
        }
    }

    /** a button: hairline box, mono text; primary = white filled. onLong for hold actions */
    static class Button extends TView {
        String text;
        boolean primary, held, longDone;
        Runnable onTap, onLong;
        final Paint t = mono(TEXT, 12);
        final Runnable lp = new Runnable() { public void run() { if (held && onLong != null) { longDone = true; onLong.run(); invalidate(); } } };
        Button(Context c, String text, Runnable onTap) { super(c); this.text = text; this.onTap = onTap; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), in = Theme.px(3);
            boolean fill = primary || held;
            pFill.setColor(fill ? 0xFFFFFFFF : BG);
            c.drawRect(in, in, w - in, h - in, pFill);
            if (!fill) { pLine.setColor(Theme.alpha(0xFFFFFFFF, 0.55f)); pLine.setStrokeWidth(1); c.drawRect(in, in, w - in, h - in, pLine); }
            t.setColor(fill ? BG : TEXT);
            centerText(c, fit(text, t, w - Theme.px(12)), w / 2, h / 2, t);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: held = true; longDone = false; if (onLong != null) postDelayed(lp, 650); invalidate(); return true;
                case MotionEvent.ACTION_UP: removeCallbacks(lp); if (held && !longDone && onTap != null) onTap.run(); held = false; invalidate(); return true;
                case MotionEvent.ACTION_CANCEL: removeCallbacks(lp); held = false; invalidate(); return true;
            }
            return true;
        }
    }

    /** tabs / a choice: the current one a white bar with black text, the others grey text */
    static class Tabs extends TView {
        final String[] items;
        final Param p;
        int index;
        Pick pick;
        float shown = -1;
        final Paint t = mono(TEXT2, 12);
        interface Pick { void pick(int i); }
        Tabs(Context c, Param p, String[] items, Pick pick) { super(c); this.p = p; this.items = items; this.pick = pick; if (p != null) index = Math.round(p.get() - p.min); }
        int cur() { return p != null ? Math.round(p.get() - p.min) : index; }
        @Override public boolean tick() { if (p == null) return false; float v = p.get(); if (v != shown) { shown = v; return true; } return false; }
        /** tab edges: equal widths when every label fits; otherwise each as wide as its label (the rest shared out),
         *  and only if even that is too wide does the text get smaller */
        float[] edges(float w) {
            int n = items.length;
            float[] e = new float[n + 1];
            float pad = Theme.px(10), sum = 0;
            t.setTextSize(Theme.px(12));
            float[] nat = new float[n];
            boolean fitsEqual = true;
            for (int i = 0; i < n; i++) { nat[i] = t.measureText(items[i]) + pad; sum += nat[i]; if (nat[i] > w / n) fitsEqual = false; }
            if (!fitsEqual && sum > w) { float k = Math.max(0.6f, w / sum); t.setTextSize(Theme.px(12) * k); sum = 0; for (int i = 0; i < n; i++) { nat[i] = t.measureText(items[i]) + pad * k; sum += nat[i]; } }
            float extra = fitsEqual ? 0 : Math.max(0, (w - sum) / n);
            for (int i = 0; i < n; i++) e[i + 1] = fitsEqual ? w * (i + 1) / n : e[i] + nat[i] + extra;
            return e;
        }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            int n = items.length, s = cur();
            float[] e = edges(w);
            for (int i = 0; i < n; i++) {
                float l = e[i] + 2, r = e[i + 1] - 2;
                if (i == s) { pFill.setColor(0xFFFFFFFF); c.drawRect(l, Theme.px(4), r, h - Theme.px(4), pFill); }
                t.setColor(i == s ? BG : TEXT2);
                centerText(c, fit(items[i], t, r - l - 2), (l + r) / 2, h / 2, t);
            }
        }
        int hit(float x) { float[] e = edges(getWidth()); for (int i = 0; i < items.length; i++) if (x < e[i + 1]) return i; return items.length - 1; }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                int i = Math.max(0, Math.min(items.length - 1, hit(e.getX())));
                if (i != cur()) { if (p != null) p.set(p.min + i); else index = i; if (pick != null) pick.pick(i); invalidate(); }
            }
            return true;
        }
    }

    /** a line of read-out text (mono, grey label + white value), refreshed every tick */
    static class Text extends TView {
        interface Src { String text(); }
        final Src src;
        final Paint t;
        Text(Context c, Src src, float sp, boolean bright) { super(c); this.src = src; t = mono(bright ? TEXT : TEXT2, sp); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) { leftText(c, fit(src.text(), t, getWidth() - Theme.px(4)), Theme.px(2), getHeight() / 2f, t); }
    }

    private Ikeda() {}
}
