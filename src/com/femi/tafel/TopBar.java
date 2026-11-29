package com.femi.tafel;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.MotionEvent;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;

/**
 * The header of every screen, faltung style, on the screen's own colour field:
 *   [‹ home]  gf2 grainfield  · preset ▾ ......  tap · mac  ● 110 bpm  ● rec  cpu 23%  [?]  (polyhedron)
 * Code in mono above the title, everything lowercase, chips are mono text in skewed outlines, a 25% ink
 * rule underneath. A square on the right fills with the output level. Nothing is slanted.
 * Tap chip -> Tap screen. bpm: tap in time / drag sideways. rec: record the master.
 */
public class TopBar extends TView {
    public String title = "", preset = "", code = "";
    public final int mod;
    public Runnable onHome, onPreset, onTap, onHelp;
    final float[] ms = new float[Native.MS_COUNT];
    final Paint tTitle, tCode, tChip, tSmall;
    final RectF rHome = new RectF(), rPreset = new RectF(), rTap = new RectF(), rBpm = new RectF(), rRec = new RectF(), rHelp = new RectF();
    float bpmDragX, bpmStart;
    boolean bpmDragging;
    long[] taps = new long[4];
    int ntaps;
    float spin;
    long lastFrame;

    public TopBar(Context c, int mod, String title, String code) {
        super(c);
        this.mod = mod;
        this.title = lc(title);
        this.code = code;
        tTitle = Theme.text(f.ink, 24, true);
        tCode = Theme.mono(f.dim, 11, false);
        tChip = Theme.mono(f.ink, 13, true);
        tSmall = Theme.mono(f.dim, 12, false);
    }

    @Override public boolean tick() { Native.getState(Native.MASTER, ms); return true; }

    void chip(Canvas c, RectF r, String s, boolean filled) {
        if (filled) skewFill(c, r.left, r.top, r.right, r.bottom, 0.5f, f.ink);
        else skewLine(c, r.left, r.top, r.right, r.bottom, 0.5f, f.ink, 1.2f);
        tChip.setColor(filled ? f.ground : f.ink);
        centerText(c, s, r.centerX(), r.centerY(), tChip);
        tChip.setColor(f.ink);
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        c.drawColor(f.ground);
        pFill.setColor(f.rule25);
        c.drawRect(Theme.px(10), h - 1, w - Theme.px(10), h, pFill);
        float top = Theme.px(12), bot = h - Theme.px(12);
        float x = Theme.px(10);
        if (onHome != null) {
            rHome.set(x, top, x + Theme.px(74), bot);
            chip(c, rHome, "‹ home", false);
            x = rHome.right + Theme.px(16);
        } else rHome.setEmpty();
        c.drawText(code, x, Theme.px(18), tCode);
        c.drawText(title, x, h - Theme.px(10), tTitle);
        x += Math.max(tTitle.measureText(title), tCode.measureText(code)) + Theme.px(18);
        if (onPreset != null) {
            String p = (preset.length() == 0 ? "presets" : lc(preset)) + " ▾";
            float pw = Math.max(tChip.measureText(p) + Theme.px(34), Theme.px(120));
            rPreset.set(x, top, x + pw, bot);
            chip(c, rPreset, p, false);
        } else rPreset.setEmpty();

        // right side, right to left: polyhedron, ?, cpu, rec, bpm, tap
        float r = w - Theme.px(8);
        float playing = Math.max(ms[Native.MS_PEAK_L], ms[Native.MS_PEAK_R]);
        long now = System.currentTimeMillis();
        if (playing > 0.003f && lastFrame > 0) spin += (now - lastFrame) * 0.0012f;
        lastFrame = now;
        levelSquare(c, r - h * 0.42f, h / 2, h * 0.3f, playing);
        r -= h * 0.95f;
        rHelp.set(r - Theme.px(40), top, r, bot);
        chip(c, rHelp, "?", false);
        r = rHelp.left - Theme.px(10);
        float cpu = ms[Native.MS_CPU];
        String cs = "cpu " + Math.round(cpu * 100) + "%";
        tSmall.setColor(cpu > 0.8f ? Theme.WARN : f.dim);
        float cw = tSmall.measureText("cpu 100%");
        leftText(c, cs, r - cw, h / 2, tSmall);
        tSmall.setColor(f.dim);
        r -= cw + Theme.px(12);
        boolean rec = Recorder.active();
        rRec.set(r - Theme.px(96), top, r, bot);
        chip(c, rRec, rec ? "● " + Recorder.timeText(ms[Native.MS_REC_SECONDS]) : "● rec", rec);
        r = rRec.left - Theme.px(8);
        float bpm = Native.getParam(Native.MASTER, Native.MP_BPM);
        rBpm.set(r - Theme.px(104), top, r, bot);
        chip(c, rBpm, Math.round(bpm) + " bpm", bpmDragging);
        float beat = ms[Native.MS_BEAT], frac = beat - (float) Math.floor(beat);
        if (frac < 0.15f) { pFill.setColor(f.edge); c.drawRect(rBpm.left + Theme.px(12), rBpm.bottom - Theme.px(4), rBpm.left + Theme.px(24), rBpm.bottom - Theme.px(2), pFill); }
        r = rBpm.left - Theme.px(8);
        String ts = "tap · " + lc(Tap.shortStatus());
        rTap.set(r - Theme.px(130), top, r, bot);
        chip(c, rTap, ts, false);
        float lvl = Math.min(1f, ms[Native.MS_TAP_PEAK]);
        if (lvl > 0.001f) skewFill(c, rTap.left + Theme.px(10), rTap.bottom - Theme.px(5), rTap.left + Theme.px(10) + (rTap.width() - Theme.px(24)) * lvl, rTap.bottom - Theme.px(2), 0.5f, f.ink);
    }

    /** a square outline that fills from the bottom with the output level (replaces the spinning polyhedron: nothing slanted) */
    void levelSquare(Canvas c, float cx, float cy, float half, float level) {
        float n = Math.min(1f, level);
        if (n > 0.002f) { pFill.setColor(f.edge); c.drawRect(cx - half, cy + half - 2 * half * n, cx + half, cy + half, pFill); }
        pLine.setColor(f.ink);
        pLine.setStrokeWidth(Theme.px(1.2f));
        c.drawRect(cx - half, cy - half, cx + half, cy + half, pLine);
        pLine.setStrokeWidth(Theme.px(1));
        pLine.setColor(f.rule35);
    }

    // (unused) a thin wireframe octahedron with one white face (the Fell sleeves)
    final float[][] V = { {0,1,0}, {0,-1,0}, {1,0,0}, {-1,0,0}, {0,0,1}, {0,0,-1} };
    final int[][] E = { {0,2},{0,3},{0,4},{0,5},{1,2},{1,3},{1,4},{1,5},{2,4},{4,3},{3,5},{5,2} };
    final float[] sx = new float[6], sy = new float[6], sz = new float[6];
    void polyhedron(Canvas c, float cx, float cy, float rad, float a) {
        float ca = (float) Math.cos(a), sa = (float) Math.sin(a), cb = (float) Math.cos(0.5f), sb = (float) Math.sin(0.5f);
        for (int i = 0; i < 6; i++) {
            float x = V[i][0], y = V[i][1], z = V[i][2];
            float x1 = x * ca + z * sa, z1 = -x * sa + z * ca;
            float y2 = y * cb - z1 * sb, z2 = y * sb + z1 * cb;
            sx[i] = cx + x1 * rad; sy[i] = cy - y2 * rad; sz[i] = z2;
        }
        // white face: top, +x, +z
        path.reset();
        path.moveTo(sx[0], sy[0]); path.lineTo(sx[2], sy[2]); path.lineTo(sx[4], sy[4]); path.close();
        pFill.setColor(Theme.alpha(0xFFFFFFFF, 0.85f));
        c.drawPath(path, pFill);
        pLine.setColor(f.ink);
        pLine.setStrokeWidth(Theme.px(1));
        for (int[] e : E) c.drawLine(sx[e[0]], sy[e[0]], sx[e[1]], sy[e[1]], pLine);
        pLine.setColor(f.rule35);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float x = e.getX(), y = e.getY();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                if (rBpm.contains(x, y)) { bpmDragging = true; bpmDragX = x; bpmStart = Native.getParam(Native.MASTER, Native.MP_BPM); }
                return true;
            case MotionEvent.ACTION_MOVE:
                if (bpmDragging && Math.abs(x - bpmDragX) > Theme.px(6)) {
                    float b = Math.max(40, Math.min(240, Math.round(bpmStart + (x - bpmDragX) / Theme.px(4))));
                    Native.setParam(Native.MASTER, Native.MP_BPM, b);
                    ntaps = 0;
                    invalidate();
                }
                return true;
            case MotionEvent.ACTION_UP:
                if (bpmDragging) {
                    bpmDragging = false;
                    if (Math.abs(x - bpmDragX) <= Theme.px(6)) tapTempo(e.getEventTime());
                } else if (rHome.contains(x, y) && onHome != null) onHome.run();
                else if (rPreset.contains(x, y) && onPreset != null) onPreset.run();
                else if (rTap.contains(x, y) && onTap != null) onTap.run();
                else if (rRec.contains(x, y)) Recorder.toggle(getContext());
                else if (rHelp.contains(x, y) && onHelp != null) onHelp.run();
                invalidate();
                return true;
        }
        return true;
    }

    void tapTempo(long t) {
        if (ntaps > 0 && t - taps[(ntaps - 1) % 4] > 2000) ntaps = 0;
        taps[ntaps % 4] = t;
        ntaps++;
        if (ntaps >= 2) {
            int n = Math.min(ntaps, 4);
            long first = taps[(ntaps - n) % 4], last = taps[(ntaps - 1) % 4];
            float bpm = 60000f * (n - 1) / Math.max(1, last - first);
            Native.setParam(Native.MASTER, Native.MP_BPM, Math.max(40, Math.min(240, Math.round(bpm))));
        }
        if (ntaps == 1) Native.clockReset();
    }
}
