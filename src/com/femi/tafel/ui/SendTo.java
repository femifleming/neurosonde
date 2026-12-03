package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import com.femi.tafel.HomeActivity;
import com.femi.tafel.Native;
import java.util.ArrayList;

/**
 * "send to": feed this app into another one. One rectangular cell per app that takes input (Native.takesInput;
 * Neurosonde first), lit = this app is routed into it (Native.route(from, dst, 1)); tapping a cell connects or
 * disconnects it and starts that app when it was off. The last cell is "direct": this app straight to the master
 * (route from -> 15) - off = only heard through the apps it is sent to. When the last send goes off, direct comes
 * back on by itself, so the app never goes silent by accident. The faltung look: flat rectangles, nothing slanted.
 * One grid row: a strip (label, cells); two rows or more: the label and the current sends on top, the cells below.
 */
public class SendTo extends TView {
    final int from;
    final int[] dst;
    final String[] names;
    final boolean[] on;
    boolean direct = true;
    int pressed = -2;
    final Paint pName = Theme.mono(0, 13, true), pSmall = Theme.mono(0, 11, false), pHead = Theme.mono(0, 13, true);
    static final int[] FIRST = { Native.NEURO, Native.GRAINFIELD, Native.OPENPROC, Native.CASSETTER, Native.ONEIRO };

    public SendTo(Context c, int fromModule) {
        super(c);
        from = fromModule;
        ArrayList<Integer> ids = new ArrayList<Integer>();
        for (int id : FIRST) add(ids, id);
        for (int id = 1; id < Native.MASTER; id++) add(ids, id);
        dst = new int[ids.size()];
        names = new String[ids.size()];
        on = new boolean[ids.size()];
        for (int i = 0; i < dst.length; i++) { dst[i] = ids.get(i); names[i] = HomeActivity.nameOf(dst[i]); }
        pName.setColor(f.ink); pSmall.setColor(f.dim); pHead.setColor(f.ink);
        poll();
    }

    void add(ArrayList<Integer> ids, int id) {
        if (id == from || ids.contains(id) || !Native.exists(id) || !Native.takesInput(id)) return;
        ids.add(id);
    }

    /** read the routes; true when something changed */
    boolean poll() {
        boolean ch = false;
        for (int i = 0; i < dst.length; i++) {
            boolean v = Native.getRoute(from, dst[i]) > 0.0001f;
            if (v != on[i]) { on[i] = v; ch = true; }
        }
        boolean d = Native.getRoute(from, Native.MASTER) > 0.0001f;
        if (d != direct) { direct = d; ch = true; }
        return ch;
    }

    int sends() { int n = 0; for (boolean b : on) if (b) n++; return n; }

    void toggle(int i) {
        if (i == dst.length) {
            // direct to the master: may go off only while something is sent somewhere
            boolean want = !direct;
            if (!want && sends() == 0) return;
            Native.route(from, Native.MASTER, want ? 1 : 0);
        } else {
            boolean want = !on[i];
            Native.route(from, dst[i], want ? 1 : 0);
            if (want && !Native.isOn(dst[i])) Native.power(dst[i], true);
            if (!want && sends() == 1 && !direct) Native.route(from, Native.MASTER, 1);   // the last send off: direct again
        }
        poll();
        invalidate();
    }

    /** what is connected now, as one line */
    public String status() {
        StringBuilder s = new StringBuilder();
        for (int i = 0; i < dst.length; i++) if (on[i]) s.append(s.length() == 0 ? "→ " : " · ").append(names[i]);
        if (s.length() == 0) s.append("not sent anywhere");
        s.append(direct ? "  ·  direct to master" : "  ·  only through the sends");
        return s.toString();
    }

    @Override public boolean tick() { return poll(); }

    // layout: label box, then dst.length + 1 cells
    boolean strip() { return getHeight() < Theme.px(70); }
    float labelW() { return strip() ? Math.min(Theme.px(110), getWidth() * 0.16f) : 0; }
    float cellsTop() { return strip() ? 0 : getHeight() * 0.42f; }
    float cellW() { return (getWidth() - labelW()) / (dst.length + 1); }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        float lw = labelW(), top = cellsTop(), cw = cellW();
        float in = Theme.px(2);
        pName.setTextSize(Math.max(Theme.px(10), Math.min(Theme.px(13), (h - top) * 0.32f)));
        if (strip()) {
            leftText(c, "send to", Theme.px(4), h * 0.36f, pHead);
            leftText(c, fit(direct ? "+ direct" : "sends only", pSmall, lw - Theme.px(6)), Theme.px(4), h * 0.72f, pSmall);
        } else {
            zone(c, 0, 0, w, top - in, false);
            leftText(c, "send to", Theme.px(10), top * 0.32f, pHead);
            leftText(c, fit(status(), pSmall, w - Theme.px(20)), Theme.px(10), top * 0.72f, pSmall);
        }
        for (int i = 0; i <= dst.length; i++) {
            float l = lw + i * cw + in, r = lw + (i + 1) * cw - in, t = top + in, b = h - in;
            boolean lit = i < dst.length ? on[i] : direct;
            String label = i < dst.length ? names[i] : "direct";
            if (pressed == i) { pFill.setColor(f.tint2); c.drawRect(l, t, r, b, pFill); }
            if (lit) { pFill.setColor(f.ink); c.drawRect(l, t, r, b, pFill); }
            pLine.setColor(f.ink);
            pLine.setStrokeWidth(Theme.px(1.5f));
            if (!lit) c.drawRect(l, t, r, b, pLine);
            pLine.setStrokeWidth(Theme.px(1));
            pLine.setColor(f.rule35);
            if (i == dst.length) {
                // the master cell: a small square in front (the faltung checkbox), set apart from the apps
                float sq = Math.min((b - t) * 0.4f, Theme.px(12)), sx = l + Theme.px(6), sy = (t + b) / 2 - sq / 2;
                pFill.setColor(lit ? f.ground : f.ink);
                c.drawRect(sx, sy, sx + sq, sy + sq, pFill);
                pName.setColor(lit ? f.ground : f.ink);
                leftText(c, fit(label, pName, r - sx - sq - Theme.px(10)), sx + sq + Theme.px(6), (t + b) / 2, pName);
            } else {
                pName.setColor(lit ? f.ground : f.ink);
                centerText(c, fit(label, pName, r - l - Theme.px(6)), (l + r) / 2, (t + b) / 2, pName);
            }
        }
        pName.setColor(f.ink);
    }

    int cellAt(float x, float y) {
        if (y < cellsTop() || x < labelW()) return -2;
        int i = (int) ((x - labelW()) / cellW());
        return i >= 0 && i <= dst.length ? i : -2;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                pressed = cellAt(e.getX(), e.getY());
                invalidate();
                return true;
            case MotionEvent.ACTION_UP:
                if (pressed >= 0 && cellAt(e.getX(), e.getY()) == pressed) toggle(pressed);
                pressed = -2;
                invalidate();
                return true;
            case MotionEvent.ACTION_CANCEL:
                pressed = -2;
                invalidate();
                return true;
        }
        return true;
    }
}
