package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.util.SparseArray;
import android.view.MotionEvent;
import com.femi.tafel.Native;

/**
 * Multitouch keyboard, ten fingers, one voice per finger (tag = base + pointer id).
 *  - layout PIANO: black/white keys; ISO: rows of scale degrees (isomorphic, every key in the scale,
 *    upper rows a 4th up) - easier on glass.
 *  - Glide on: sliding along the row bends the held note continuously (MPE-like). Off: sliding
 *    retriggers on each new key.
 *  - Vertical position inside a key = timbre (0 bottom .. 1 top), sent as z / noteMove.
 *  - Pressure (touch size) = velocity on the first touch.
 * Sends to the module set in mod; noteListener lets a screen see notes too (e.g. to record them).
 */
public class Keys extends TView {
    public static final int PIANO = 0, ISO = 1;
    public int mod, layout = PIANO, base = 48, octaves = 2, scale = 0, root = 0, rowsIso = 3;
    public boolean glide = false;
    public int tagBase = 100;
    public NoteListener noteListener;
    private final SparseArray<float[]> held = new SparseArray<float[]>(); // pid -> {pitch, startPitch}
    private float[] lit = new float[128];

    public interface NoteListener { void note(int tag, float pitch, float vel, boolean on); }

    static final int[][] SCALES = {
        {0,1,2,3,4,5,6,7,8,9,10,11}, {0,2,4,5,7,9,11}, {0,2,3,5,7,8,10}, {0,2,3,5,7,9,10}, {0,2,4,7,9}, {0,3,5,7,10},
        {0,2,4,6,8,10}, {0,2,3,7,8}, {0,1,3,5,7,8,10}, {0,2,4,6,7,9,11} };
    public static final String[] SCALE_NAMES = { "chromatic", "major", "minor", "dorian", "pentatonic", "minor pent", "whole tone", "hirajoshi", "phrygian", "lydian" };

    public Keys(Context c, int mod) { super(c); this.mod = mod; }

    boolean inScale(int note) {
        int d = ((note - root) % 12 + 12) % 12;
        for (int s : SCALES[scale]) if (s == d) return true;
        return false;
    }

    // ----- geometry
    int whiteCount() { int n = 0; for (int k = base; k < base + octaves * 12 + 1; k++) if (!isBlack(k)) n++; return n; }
    static boolean isBlack(int k) { int m = k % 12; return m == 1 || m == 3 || m == 6 || m == 8 || m == 10; }

    /** continuous pitch at x,y */
    float pitchAt(float x, float y, boolean continuous) {
        float w = getWidth(), h = getHeight();
        if (layout == ISO) {
            int[] sc = SCALES[scale];
            int row = Math.max(0, Math.min(rowsIso - 1, (int) ((h - y) / h * rowsIso)));
            int perRow = sc.length * octaves + 1;
            float fx = x / w * perRow - 0.5f;
            int deg = Math.round(fx);
            if (continuous) {
                int d0 = (int) Math.floor(fx);
                float t = fx - d0;
                return degreePitch(d0, row) * (1 - t) + degreePitch(d0 + 1, row) * t;
            }
            return degreePitch(deg, row);
        }
        // piano
        int wc = whiteCount();
        float kw = w / wc;
        if (y < h * 0.58f) {
            // black key hit test
            for (int k = base; k <= base + octaves * 12; k++) {
                if (!isBlack(k)) continue;
                float bx = whiteIndex(k - 1) * kw + kw * 0.68f;
                if (x >= bx && x <= bx + kw * 0.64f) return k;
            }
        }
        int wi = Math.max(0, Math.min(wc - 1, (int) (x / kw)));
        int k = whiteAt(wi);
        if (continuous) {
            float f = x / kw - wi - 0.5f;
            return k + f * 1.6f;
        }
        return k;
    }

    float degreePitch(int deg, int row) {
        int[] sc = SCALES[scale];
        int n = sc.length;
        int oct = (int) Math.floor(deg / (float) n);
        int d = deg - oct * n;
        return base + root + oct * 12 + sc[d] + row * 5;
    }

    int whiteIndex(int k) { int n = 0; for (int j = base; j < k; j++) if (!isBlack(j)) n++; return n; }
    int whiteAt(int wi) { int n = 0; for (int j = base; j <= base + octaves * 12; j++) { if (isBlack(j)) continue; if (n == wi) return j; n++; } return base; }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        int keyW = Theme.mix(f.ground, 0xFFFFFFFF, 0.55f), keyOut = Theme.mix(f.ground, 0xFFFFFFFF, 0.2f), keyB = f.ink, keyBOut = Theme.alpha(f.ink, 0.55f);
        if (layout == ISO) {
            int[] sc = SCALES[scale];
            int perRow = sc.length * octaves + 1;
            float kw = w / perRow, rh = h / rowsIso;
            for (int r = 0; r < rowsIso; r++)
                for (int d = 0; d < perRow; d++) {
                    float p = degreePitch(d, r);
                    int note = Math.round(p);
                    boolean isRoot = ((note - root) % 12 + 12) % 12 == 0;
                    float l = d * kw + 2, t = h - (r + 1) * rh + 2;
                    boolean on = lit[note & 127] > 0;
                    if (on) skewFill(c, l, t, l + kw - 4, t + rh - 4, 0.12f, accent);
                    else { pFill.setColor(isRoot ? f.tint2 : f.tint); c.drawRect(l, t, l + kw - 4, t + rh - 4, pFill); }
                    if (isRoot) centerText(c, lc(noteName(note)), l + kw / 2 - 2, t + rh - Theme.px(12), pLabel);
                }
            return;
        }
        int wc = whiteCount();
        float kw = w / wc;
        for (int i = 0; i < wc; i++) {
            int k = whiteAt(i);
            boolean on = lit[k & 127] > 0;
            boolean out = !inScale(k);
            pFill.setColor(on ? accent : (out ? keyOut : keyW));
            c.drawRect(i * kw + 1, 0, (i + 1) * kw - 1, h, pFill);
            if (k % 12 == 0) centerText(c, lc(noteName(k)), i * kw + kw / 2, h - Theme.px(14), pLabel);
        }
        for (int k = base; k <= base + octaves * 12; k++) {
            if (!isBlack(k)) continue;
            float bx = whiteIndex(k - 1) * kw + kw * 0.68f;
            boolean on = lit[k & 127] > 0;
            pFill.setColor(on ? accent : (inScale(k) ? keyB : keyBOut));
            c.drawRect(bx, 0, bx + kw * 0.64f, h * 0.58f, pFill);
        }
    }

    static final String[] NN = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    public static String noteName(int k) { return NN[((k % 12) + 12) % 12] + (k / 12 - 1); }

    float timbre(float y, float pitchY) { return Math.max(0, Math.min(1, 1 - y / getHeight())); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked();
        if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
        switch (a) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                int i = e.getActionIndex(), pid = e.getPointerId(i);
                float x = e.getX(i), y = e.getY(i);
                float p = pitchAt(x, y, false);
                float vel = Math.max(0.35f, Math.min(1f, 0.5f + e.getSize(i) * 2.5f));
                held.put(pid, new float[] { p, p });
                Native.noteOn(mod, tagBase + pid, p, vel, timbre(y, 0));
                if (noteListener != null) noteListener.note(tagBase + pid, p, vel, true);
                lit[Math.round(p) & 127]++;
                invalidate();
                break;
            }
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < e.getPointerCount(); i++) {
                    int pid = e.getPointerId(i);
                    float[] hd = held.get(pid);
                    if (hd == null) continue;
                    float x = e.getX(i), y = e.getY(i);
                    if (glide) {
                        float p = pitchAt(x, y, true);
                        Native.noteMove(mod, tagBase + pid, p, 1f, timbre(y, 0));
                        int oldK = Math.round(hd[0]) & 127, newK = Math.round(p) & 127;
                        if (oldK != newK) { lit[oldK] = Math.max(0, lit[oldK] - 1); lit[newK]++; invalidate(); }
                        hd[0] = p;
                    } else {
                        float p = pitchAt(x, y, false);
                        if (p != hd[0]) {
                            Native.noteOff(mod, tagBase + pid);
                            if (noteListener != null) noteListener.note(tagBase + pid, hd[0], 0, false);
                            lit[Math.round(hd[0]) & 127] = Math.max(0, lit[Math.round(hd[0]) & 127] - 1);
                            Native.noteOn(mod, tagBase + pid, p, 0.8f, timbre(y, 0));
                            if (noteListener != null) noteListener.note(tagBase + pid, p, 0.8f, true);
                            lit[Math.round(p) & 127]++;
                            hd[0] = p;
                            invalidate();
                        } else Native.noteMove(mod, tagBase + pid, p, 1f, timbre(y, 0));
                    }
                }
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
            case MotionEvent.ACTION_CANCEL: {
                if (a == MotionEvent.ACTION_CANCEL) { allOff(); break; }
                int i = e.getActionIndex(), pid = e.getPointerId(i);
                float[] hd = held.get(pid);
                if (hd != null) {
                    Native.noteOff(mod, tagBase + pid);
                    if (noteListener != null) noteListener.note(tagBase + pid, hd[0], 0, false);
                    lit[Math.round(hd[0]) & 127] = Math.max(0, lit[Math.round(hd[0]) & 127] - 1);
                    held.remove(pid);
                }
                invalidate();
                break;
            }
        }
        return true;
    }

    public void allOff() {
        for (int i = 0; i < held.size(); i++) Native.noteOff(mod, tagBase + held.keyAt(i));
        held.clear();
        lit = new float[128];
        invalidate();
    }

    /** light keys from outside (sequencer playback) */
    public void flash(int note, boolean on) { lit[note & 127] = on ? 1 : 0; invalidate(); }
}
