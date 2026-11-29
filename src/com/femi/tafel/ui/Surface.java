package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.Native;

/**
 * A multitouch play surface that forwards every finger to the module as EV_TOUCH on a zone
 * (x, y normalised 0..1 with y = 0 at the TOP, pressure from touch size). Subclass or set a Painter to
 * draw module state (positions read from the module's state array in tick()).
 */
public class Surface extends TView {
    public int mod, zone;
    public Painter painter;
    public TouchHook hook;
    public final float[] fx = new float[10], fy = new float[10];
    public final boolean[] fdown = new boolean[10];
    public String hint;

    public interface Painter { void paint(Surface s, Canvas c, float w, float h); }
    /** return true to consume (not forward) a touch */
    public interface TouchHook { boolean touch(int action, int pid, float x, float y, float p); }

    public Surface(Context c, int mod, int zone) { super(c); this.mod = mod; this.zone = zone; }

    @Override public boolean tick() { return true; }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        zone(c, 0, 0, w, h, false);
        if (painter != null) painter.paint(this, c, w, h);
        boolean any = false;
        for (int i = 0; i < 10; i++) if (fdown[i]) {
            any = true;
            fingerMark(c, fx[i] * w, fy[i] * h);
        }
        if (!any && hint != null) centerText(c, lc(hint), w / 2, h / 2, pLabel);
    }

    void send(int action, int pid, float x, float y, float p) {
        if (hook != null && hook.touch(action, pid, x, y, p)) return;
        Native.touch(mod, zone, action, pid, x, y, p);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked();
        float w = getWidth(), h = getHeight();
        if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
        switch (a) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                int i = e.getActionIndex(), pid = e.getPointerId(i);
                if (pid >= 10) break;
                float x = clamp(e.getX(i) / w), y = clamp(e.getY(i) / h);
                fx[pid] = x; fy[pid] = y; fdown[pid] = true;
                send(Native.T_DOWN, pid, x, y, pressure(e, i));
                break;
            }
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < e.getPointerCount(); i++) {
                    int pid = e.getPointerId(i);
                    if (pid >= 10 || !fdown[pid]) continue;
                    float x = clamp(e.getX(i) / w), y = clamp(e.getY(i) / h);
                    if (x == fx[pid] && y == fy[pid]) continue;
                    fx[pid] = x; fy[pid] = y;
                    send(Native.T_MOVE, pid, x, y, pressure(e, i));
                }
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP: {
                int i = e.getActionIndex(), pid = e.getPointerId(i);
                if (pid >= 10) break;
                fdown[pid] = false;
                send(Native.T_UP, pid, fx[pid], fy[pid], 0);
                break;
            }
            case MotionEvent.ACTION_CANCEL:
                for (int pid = 0; pid < 10; pid++) if (fdown[pid]) { fdown[pid] = false; send(Native.T_CANCEL, pid, fx[pid], fy[pid], 0); }
                break;
        }
        invalidate();
        return true;
    }

    /** faltung finger mark: hairline cross + a small skewed tab with a white edge */
    public void fingerMark(Canvas c, float x, float y) {
        float s = Theme.px(22);
        pFill.setColor(f.rule35);
        c.drawRect(x - s * 1.6f, y, x + s * 1.6f, y + 1, pFill);
        c.drawRect(x, y - s * 1.6f, x + 1, y + s * 1.6f, pFill);
        skewFill(c, x - s * 0.7f, y - s * 0.35f, x + s * 0.7f, y + s * 0.35f, 0.55f, Theme.alpha(accent, 0.9f));
        pFill.setColor(f.edge);
        c.drawRect(x - Theme.px(1), y - s * 0.55f, x + Theme.px(1), y + s * 0.55f, pFill);
    }

    static float clamp(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
    static float pressure(MotionEvent e, int i) { return Math.max(0.2f, Math.min(1f, 0.4f + e.getSize(i) * 3f)); }
    public int fingers() { int n = 0; for (boolean b : fdown) if (b) n++; return n; }
}
