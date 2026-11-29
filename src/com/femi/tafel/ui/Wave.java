package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Path;
import com.femi.tafel.Native;

/**
 * Waveform overview: draws 1024 min/max pairs that the module returns from readArray(which)
 * (fill them from SampleBuf::peaks, or from a live ring). Optional markers (0..1 positions) drawn on top:
 * set marks[] each tick (e.g. playheads, loop start/end, grain positions).
 */
public class Wave extends Surface {
    public int which;
    public float[] peaks = new float[2048];
    public int npeaks;
    public float[] marks = new float[64];
    public int nmarks;
    public float selA = -1, selB = -1; // highlighted region
    public boolean live;               // re-read peaks every tick
    private int refreshCountdown;

    public Wave(Context c, int mod, int zone, int which) {
        super(c, mod, zone);
        this.which = which;
    }

    public void reload() { npeaks = Native.readArray(mod, which, peaks) / 2; invalidate(); }

    @Override public boolean tick() {
        if (live || npeaks == 0 || --refreshCountdown <= 0) { reload(); refreshCountdown = 30; }
        return true;
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        zone(c, 0, 0, w, h, false);
        if (selA >= 0 && selB > selA) {
            pFill.setColor(Theme.alpha(accent, 0.45f));
            c.drawRect(selA * w, 0, selB * w, h, pFill);
        }
        if (npeaks > 0) {
            path.reset();
            float mid = h / 2, amp = h * 0.46f;
            for (int i = 0; i < npeaks; i++) {
                float x = i * w / npeaks;
                path.moveTo(x, mid - peaks[2 * i + 1] * amp);
                path.lineTo(x, mid - peaks[2 * i] * amp + 1);
            }
            pLine.setColor(f.ink);
            pLine.setStrokeWidth(Math.max(1, w / npeaks));
            c.drawPath(path, pLine);
            pLine.setStrokeWidth(Theme.px(1));
            pLine.setColor(f.rule35);
        } else if (hint != null) {
            centerText(c, lc(hint), w / 2, h / 2, pLabel);
        }
        pFill.setColor(f.edge);
        for (int i = 0; i < nmarks; i++) {
            float x = marks[i] * w;
            c.drawRect(x - 1, 0, x + 1, h, pFill);
        }
        if (painter != null) painter.paint(this, c, w, h);
        for (int i = 0; i < 10; i++) if (fdown[i]) fingerMark(c, fx[i] * w, fy[i] * h);
    }
}
