package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.Native;
import java.util.ArrayList;

/**
 * "send to": route one app's output into the apps that take audio in (neurosonde first), and keep or mute its
 * direct output to the master. A title line with what it is sent to now, then one rectangular switch per
 * destination (filled = sent) and a "direct" switch at the end. Switching a send on starts that app.
 * Self-contained: it only talks to Native (routes, power) and draws in the screen's colour field.
 *   new SendTo(context, Native.TANTRI)
 */
public class SendTo extends TView {
    /** preferred order of destinations; any other app that takes input is appended after these */
    static final int[] ORDER = { Native.NEURO, Native.GRAINFIELD, Native.OPENPROC, Native.CASSETTER, Native.ONEIRO };
    static final String[] NAMES = { "neurosonde", "grainfield", "openprocess", "cassetter", "oneirophone" };

    public final int src;
    public String title = "send to";
    final ArrayList<Integer> dst = new ArrayList<Integer>();
    final ArrayList<String> names = new ArrayList<String>();
    final boolean[] on;
    boolean direct;
    int pressed = -1;
    long sig = -1;

    public SendTo(Context c, int src) {
        super(c);
        this.src = src;
        for (int i = 0; i < ORDER.length; i++) add(ORDER[i], NAMES[i]);
        for (int id = 1; id < Native.MASTER; id++) if (!dst.contains(id)) add(id, null);
        on = new boolean[dst.size()];
        read();
    }

    void add(int id, String name) {
        if (id == src || !Native.exists(id) || !Native.takesInput(id)) return;
        dst.add(id);
        names.add(name != null ? name : "app " + id);
    }

    /** read the routes; returns a signature so tick() redraws only when something changed */
    long read() {
        long s = 0;
        for (int i = 0; i < on.length; i++) { on[i] = Native.getRoute(src, dst.get(i)) > 0.001f; if (on[i]) s |= 1L << i; }
        direct = Native.getRoute(src, Native.MASTER) > 0.001f;
        if (direct) s |= 1L << 40;
        return s;
    }

    @Override public boolean tick() {
        long s = read();
        if (s != sig) { sig = s; return true; }
        return false;
    }

    int cells() { return on.length + 1; }   // destinations + "direct"

    float top() { return Math.min(getHeight() * 0.4f, Theme.px(24)); }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), t = top();
        // title: what it is sent to now
        StringBuilder now = new StringBuilder();
        for (int i = 0; i < on.length; i++) if (on[i]) now.append(now.length() > 0 ? " + " : "").append(names.get(i));
        String state = now.length() == 0 ? (direct ? "master only" : "nowhere (muted)")
                : now + (direct ? " + master" : " only (direct muted)");
        pLabel.setColor(f.dim);
        c.drawText(fit(lc(title) + " · now: " + state, pLabel, w), 0, t * 0.6f, pLabel);
        pFill.setColor(f.rule25);
        c.drawRect(0, h - 1, w, h, pFill);
        int n = cells();
        float cw = w / n;
        pValue.setTextSize(Math.max(Theme.px(10), Math.min(Theme.px(14), (h - t) * 0.32f)));
        for (int i = 0; i < n; i++) {
            float l = i * cw + Theme.px(2), r = (i + 1) * cw - Theme.px(2), tp = t + Theme.px(2), b = h - Theme.px(4);
            boolean lit = i < on.length ? on[i] : direct;
            String label = i < on.length ? names.get(i) : (direct ? "direct: on" : "direct: off");
            if (i == on.length) { pFill.setColor(f.rule35); c.drawRect(l - Theme.px(2), tp, l - Theme.px(1), b, pFill); } // separator before "direct"
            if (lit) { pFill.setColor(f.ink); c.drawRect(l, tp, r, b, pFill); }
            else {
                if (i == pressed) { pFill.setColor(f.tint2); c.drawRect(l, tp, r, b, pFill); }
                pLine.setColor(f.ink);
                pLine.setStrokeWidth(Theme.px(1.5f));
                c.drawRect(l, tp, r, b, pLine);
                pLine.setStrokeWidth(Theme.px(1));
                pLine.setColor(f.rule35);
            }
            pValue.setColor(lit ? f.ground : f.ink);
            centerText(c, fit(label, pValue, r - l - Theme.px(8)), (l + r) / 2, (tp + b) / 2, pValue);
        }
        pValue.setColor(f.ink);
    }

    int cellAt(float x, float y) {
        if (y < top() || x < 0 || x > getWidth()) return -1;
        return Math.max(0, Math.min(cells() - 1, (int) (x / (getWidth() / cells()))));
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                getParent().requestDisallowInterceptTouchEvent(true);
                pressed = cellAt(e.getX(), e.getY());
                invalidate();
                return true;
            case MotionEvent.ACTION_UP: {
                int i = cellAt(e.getX(), e.getY());
                if (i >= 0 && i == pressed) toggle(i);
                pressed = -1;
                invalidate();
                return true;
            }
            case MotionEvent.ACTION_CANCEL:
                pressed = -1;
                invalidate();
                return true;
        }
        return true;
    }

    void toggle(int i) {
        if (i < on.length) {
            int d = dst.get(i);
            boolean now = !on[i];
            Native.route(src, d, now ? 1f : 0f);
            if (now && !Native.isOn(d)) Native.power(d, true);   // the effect has to run to be heard
        } else {
            Native.route(src, Native.MASTER, direct ? 0f : 1f);
        }
        sig = -1;
        read();
    }
}
