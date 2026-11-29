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
    public Runnable onHome, onPreset, onTap, onHelp, onFx, onSys;
    final float[] ms = new float[Native.MS_COUNT];
    final Paint tTitle, tCode, tChip, tSmall;
    final RectF rHome = new RectF(), rPreset = new RectF(), rTap = new RectF(), rBpm = new RectF(), rRec = new RectF(), rHelp = new RectF(), rFx = new RectF(), rSys = new RectF();
    int guardSeq = -1;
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
        // right group first (fixed), right to left: level square, ?, meters, rec, bpm, tap
        float r = w - Theme.px(8);
        float playing = Math.max(ms[Native.MS_PEAK_L], ms[Native.MS_PEAK_R]);
        levelSquare(c, r - h * 0.42f, h / 2, h * 0.3f, playing);
        r -= h * 0.95f;
        rHelp.set(r - Theme.px(40), top, r, bot);
        chip(c, rHelp, "?", false);
        r = rHelp.left - Theme.px(10);
        rSys.set(r - Theme.px(128), top, r, bot);
        meters(c, rSys);
        r = rSys.left - Theme.px(10);
        boolean rec = Recorder.active();
        rRec.set(r - Theme.px(76), top, r, bot);
        chip(c, rRec, rec ? "● " + Recorder.timeText(ms[Native.MS_REC_SECONDS]) : "● rec", rec);
        r = rRec.left - Theme.px(8);
        float bpm = Native.getParam(Native.MASTER, Native.MP_BPM);
        rBpm.set(r - Theme.px(84), top, r, bot);
        chip(c, rBpm, Math.round(bpm) + " bpm", bpmDragging);
        float beat = ms[Native.MS_BEAT], frac = beat - (float) Math.floor(beat);
        if (frac < 0.15f) { pFill.setColor(f.edge); c.drawRect(rBpm.left + Theme.px(10), rBpm.bottom - Theme.px(4), rBpm.left + Theme.px(22), rBpm.bottom - Theme.px(2), pFill); }
        r = rBpm.left - Theme.px(8);
        String ts = "tap · " + lc(Tap.shortStatus());
        rTap.set(r - Theme.px(112), top, r, bot);
        chip(c, rTap, ts, false);
        float lvl = Math.min(1f, ms[Native.MS_TAP_PEAK]);
        if (lvl > 0.001f) skewFill(c, rTap.left + Theme.px(10), rTap.bottom - Theme.px(5), rTap.left + Theme.px(10) + (rTap.width() - Theme.px(24)) * lvl, rTap.bottom - Theme.px(2), 0, f.ink);
        float rightEdge = rTap.left - Theme.px(10);

        // left group: home, code + title, presets (shrinks to fit), → fx
        float x = Theme.px(10);
        if (onHome != null) {
            rHome.set(x, top, x + Theme.px(44), bot);
            chip(c, rHome, "‹", false);
            x = rHome.right + Theme.px(14);
        } else rHome.setEmpty();
        float tw = Math.max(tTitle.measureText(title), tCode.measureText(code));
        float fxW = onFx != null ? Theme.px(62) : 0;
        float room = rightEdge - x - fxW - Theme.px(20);
        String tt = title;
        // the presets chip always shows (min 96 dp): the title gives way first
        float titleRoom = onPreset != null ? room - Theme.px(104) : room;
        // shrink the title type before cutting it (24 -> 15 sp), then truncate as a last resort
        tTitle.setTextSize(Theme.px(24));
        while (tTitle.measureText(title) > titleRoom && tTitle.getTextSize() > Theme.px(13)) tTitle.setTextSize(tTitle.getTextSize() - Theme.px(1));
        tw = Math.max(tTitle.measureText(title), tCode.measureText(code));
        if (tw > titleRoom) { tt = fit(title, tTitle, titleRoom); tw = Math.max(tTitle.measureText(tt), tCode.measureText(code)); }
        c.drawText(code, x, Theme.px(18), tCode);
        c.drawText(tt, x, h - Theme.px(10), tTitle);
        x += tw + Theme.px(16);
        if (onPreset != null) {
            String p = (preset.length() == 0 ? "presets" : lc(preset)) + " ▾";
            float avail = rightEdge - x - fxW - Theme.px(10);
            float pw = Math.min(Math.max(tChip.measureText(p) + Theme.px(30), Theme.px(110)), Math.max(avail, Theme.px(96)));
            if (pw > Theme.px(40)) {
                rPreset.set(x, top, x + pw, bot);
                chip(c, rPreset, fit(p, tChip, pw - Theme.px(14)), false);
                x = rPreset.right + Theme.px(8);
            } else rPreset.setEmpty();
        } else rPreset.setEmpty();
        if (onFx != null) {
            rFx.set(x, top, x + fxW, bot);
            chip(c, rFx, "→ fx", false);
        } else rFx.setEmpty();

        // overload guard notices
        int seq = (int) ms[Native.MS_GUARD_SEQ];
        if (guardSeq < 0) guardSeq = seq;
        else if (seq != guardSeq) {
            guardSeq = seq;
            int what = (int) ms[Native.MS_GUARD_WHAT];
            String msg = what == 1 ? "cpu is busy: quality lowered to keep the sound smooth"
                       : what == 2 ? "quality back up"
                       : what >= 100 ? "stopped " + HomeActivity.nameOf(what - 100) + " to keep the sound smooth" : null;
            if (msg != null) android.widget.Toast.makeText(getContext(), msg, android.widget.Toast.LENGTH_SHORT).show();
        }
    }

    /** dsp / cpu / gpu / mem as four small bars with mono labels; tap for the system page */
    final Paint tMeter = Theme.mono(0, 10, false);
    void meters(Canvas c, RectF r) {
        float[] v = { SysMon.dsp, SysMon.cpu, SysMon.gpu, SysMon.mem };
        String[] l = { "dsp", "cpu", "gpu", "mem" };
        float cw = r.width() / 4f;
        tMeter.setColor(f.dim);
        for (int i = 0; i < 4; i++) {
            float x0 = r.left + i * cw + Theme.px(2), x1 = x0 + cw - Theme.px(6);
            float y1 = r.bottom - Theme.px(2), y0 = r.top + Theme.px(12);
            pFill.setColor(f.rule25);
            c.drawRect(x0, y0, x1, y1, pFill);
            float n = Math.max(0, Math.min(1, v[i]));
            pFill.setColor(n > 0.85f ? Theme.WARN : f.ink);
            c.drawRect(x0, y1 - (y1 - y0) * n, x1, y1, pFill);
            c.drawText(l[i], x0, r.top + Theme.px(9), tMeter);
        }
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
                else if (rFx.contains(x, y) && onFx != null) onFx.run();
                else if (rSys.contains(x, y) && onSys != null) onSys.run();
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
