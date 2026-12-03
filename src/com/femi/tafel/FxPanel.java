package com.femi.tafel;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.util.ArrayList;

/**
 * The effects rack for one app ("→ fx" in the top bar). Two lists:
 *   send <this app> to …   — every effect app (anything that hears audio) and the master.
 *                            Turn the master off to make it an INSERT (only heard through the effects),
 *                            leave it on for a SEND (dry + effect).
 *   <this app> hears …     — (effects only) the Tap and every other app, e.g. grainfield → neurosonde.
 * Each row: a square switch and a level bar you drag. Switching a send on starts the effect app.
 * Routes between apps arrive one audio block (~20 ms) late; chains of effects are fine.
 */
public class FxPanel extends TView {
    final int mod;
    final Runnable close;
    final ArrayList<int[]> rows = new ArrayList<int[]>(); // {src, dst, header(0/1)}
    final ArrayList<String> labels = new ArrayList<String>();
    final Paint h1 = Theme.text(0, 24, true), h2 = Theme.mono(0, 13, true), name = Theme.mono(0, 15, true), small = Theme.mono(0, 12, false);
    int dragRow = -1;
    float dragX0, dragV0;
    boolean moved;

    public FxPanel(Context c, int mod, Runnable close) {
        super(c);
        this.mod = mod;
        this.close = close;
        h1.setColor(f.ink); h2.setColor(f.dim); name.setColor(f.ink); small.setColor(f.dim);
        header("send " + HomeActivity.nameOf(mod) + " to");
        for (Object[] a : HomeActivity.APPS) {
            int d = (Integer) a[0];
            if (d == mod || !Native.exists(d) || !Native.takesInput(d)) continue;
            row(mod, d, HomeActivity.nameOf(d));
        }
        row(mod, Native.MASTER, "master (dry)");
        if (Native.takesInput(mod)) {
            header(HomeActivity.nameOf(mod) + " hears");
            row(Native.TAP, mod, "the tap (" + lc(Tap.shortStatus()) + ")");
            for (Object[] a : HomeActivity.APPS) {
                int s = (Integer) a[0];
                if (s == mod || !Native.exists(s)) continue;
                row(s, mod, HomeActivity.nameOf(s));
            }
        }
    }

    void header(String t) { rows.add(new int[] { -1, -1, 1 }); labels.add(lc(t)); }
    void row(int s, int d, String t) { rows.add(new int[] { s, d, 0 }); labels.add(t); }

    float rowH() { return Theme.px(40); }
    float top() { return Theme.px(70); }
    int cols() { return rows.size() > 13 ? 2 : 1; }
    int perCol() { return (int) Math.ceil(rows.size() / (float) cols()); }

    float get(int[] r) {
        if (r[0] == Native.TAP && r[1] == Native.MASTER) return Native.getParam(Native.MASTER, Native.MP_TAP_MONITOR);
        return Native.getRoute(r[0], r[1]);
    }
    void set(int[] r, float v) {
        Native.route(r[0], r[1], v);
        // a send switched on starts the effect; an app sending into the one on screen starts too
        if (v > 0.001f) {
            if (r[1] > 0 && r[1] < 15 && !Native.isOn(r[1])) Native.power(r[1], true);
            if (r[0] > 0 && r[0] < 15 && !Native.isOn(r[0])) Native.power(r[0], true);
        }
    }

    @Override public boolean tick() { return true; }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        c.drawColor(Theme.alpha(f.ground, 0.98f));
        c.drawText("→ fx · effects rack", Theme.px(28), Theme.px(40), h1);
        c.drawText("tap a square to connect · drag the bar for level · master off = insert", Theme.px(28), Theme.px(58), small);
        c.drawText("done ×", w - Theme.px(110), Theme.px(40), name);
        int pc = perCol();
        float colW = (w - Theme.px(56)) / cols();
        for (int i = 0; i < rows.size(); i++) {
            int col = i / pc, k = i % pc;
            float x = Theme.px(28) + col * colW, y = top() + k * rowH();
            int[] r = rows.get(i);
            if (r[2] == 1) {
                c.drawText(labels.get(i), x, y + rowH() * 0.7f, h2);
                pFill.setColor(f.rule25);
                c.drawRect(x, y + rowH() - 2, x + colW - Theme.px(20), y + rowH() - 1, pFill);
                continue;
            }
            float v = get(r);
            boolean on = v > 0.001f;
            float sq = rowH() * 0.55f, sy = y + (rowH() - sq) / 2;
            if (on) { pFill.setColor(f.ink); c.drawRect(x, sy, x + sq, sy + sq, pFill); }
            else { pLine.setColor(f.ink); pLine.setStrokeWidth(Theme.px(1.5f)); c.drawRect(x, sy, x + sq, sy + sq, pLine); pLine.setColor(f.rule35); pLine.setStrokeWidth(Theme.px(1)); }
            int other = r[0] == mod ? r[1] : r[0];
            if (other >= 0 && other < 18) { pFill.setColor(Theme.FIELD[other].ground); c.drawRect(x + sq + Theme.px(10), sy + sq * 0.25f, x + sq + Theme.px(18), sy + sq * 0.75f, pFill); }
            name.setColor(on ? f.ink : f.dim);
            c.drawText(fit(labels.get(i), name, colW * 0.42f), x + sq + Theme.px(26), y + rowH() * 0.62f, name);
            float bx0 = x + colW * 0.5f, bx1 = x + colW - Theme.px(80), cy = y + rowH() / 2;
            pFill.setColor(f.rule35);
            c.drawRect(bx0, cy - 0.5f, bx1, cy + 0.5f, pFill);
            if (on) {
                pFill.setColor(accent);
                c.drawRect(bx0, cy - Theme.px(7), bx0 + (bx1 - bx0) * Math.min(1, v), cy + Theme.px(7), pFill);
                pFill.setColor(f.edge);
                float ex = bx0 + (bx1 - bx0) * Math.min(1, v);
                c.drawRect(ex - Theme.px(1), cy - Theme.px(10), ex + Theme.px(1), cy + Theme.px(10), pFill);
            }
            c.drawText(on ? Math.round(v * 100) + "%" : "off", bx1 + Theme.px(10), y + rowH() * 0.62f, small);
        }
    }

    int rowAt(float x, float y) {
        int pc = perCol();
        float colW = (getWidth() - Theme.px(56)) / cols();
        int col = (int) ((x - Theme.px(28)) / colW), k = (int) ((y - top()) / rowH());
        if (col < 0 || col >= cols() || k < 0 || k >= pc || y < top()) return -1;
        int i = col * pc + k;
        return i < rows.size() && rows.get(i)[2] == 0 ? i : -1;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float x = e.getX(), y = e.getY();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                if (y < Theme.px(56) && x > getWidth() - Theme.px(140)) { close.run(); return true; }
                dragRow = rowAt(x, y);
                moved = false;
                if (dragRow >= 0) { dragX0 = x; dragV0 = get(rows.get(dragRow)); }
                return true;
            case MotionEvent.ACTION_MOVE:
                if (dragRow >= 0 && Math.abs(x - dragX0) > Theme.px(8)) {
                    moved = true;
                    float colW = (getWidth() - Theme.px(56)) / cols();
                    float span = colW * 0.5f - Theme.px(80);
                    set(rows.get(dragRow), Math.max(0, Math.min(1, dragV0 + (x - dragX0) / Math.max(1, span))));
                    invalidate();
                }
                return true;
            case MotionEvent.ACTION_UP:
                if (dragRow >= 0 && !moved) {
                    int[] r = rows.get(dragRow);
                    set(r, get(r) > 0.001f ? 0 : (r[1] == Native.MASTER || r[0] == Native.TAP ? 1f : 0.8f));
                }
                dragRow = -1;
                invalidate();
                return true;
        }
        return true;
    }
}
