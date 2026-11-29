package com.femi.tafel.apps;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.Player;
import com.femi.tafel.Presets;
import com.femi.tafel.TafelApp;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.Random;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * op7 openprocess — after Oval's ovalprocess (~/poppsphere-bundle/openprocess). Everything loops.
 * play: drag loops from the 8x8 browser into the play area (left/right = pan, up = louder), tap one
 * for its two loop pointers, throw it out to stop it, drag effects onto sounds, brackets make new
 * mixes, operators shuffle lengths and places, snapshot keeps the scene.
 * timeline: snapshots become reels; cut or glide from one to the next.
 * bank: grab loops from the tap, load files, re-skip, freeze settings.
 */
public class OpenprocActivity extends BaseActivity {
    static final int ITEMS = 24, LIVE = 64;
    static final int[] PALETTE = { 0xff2848a8, 0xffe07828, 0xff2e9a48, 0xffe878a8, 0xff1e1e1e, 0xfff0c818, 0xffd83030, 0xff48a8c8 };
    static final String[] FAMILY = { "organ", "guitar", "feedback", "skips", "glass", "low", "noise", "skipped" };
    static final String[] FX = { "in + out", "fade in", "fade out", "mute", "solo", "freeze" };
    static final int C_SNAP_ITEM = 1, C_SNAP_CLEAR = 2, C_SEG_CLEAR = 3, C_SEG_ADD = 4, C_TL_SEEK = 5, C_REGEN = 6, C_FREEZE_AGAIN = 7, C_RESTORE = 8, C_PREFETCH = 9;

    static int outer(int cell) { return cell == LIVE ? 0xff1d1c15 : PALETTE[(cell / 8) % 8]; }
    static int inner(int cell) {
        if (cell == LIVE) return 0xffffffff;
        int row = cell / 8, col = cell % 8, k = (row + col * 3 + 1) % 8;
        if (k == row) k = (k + 1) % 8;
        return PALETTE[k];
    }
    static String cellName(int cell) { return cell == LIVE ? "live tap" : FAMILY[cell / 8] + " " + (cell % 8 + 1); }

    // the composition (kept here, sent to the engine, saved in Tafel/openprocess/model.json)
    static class SItem { int cell, fx; float x, y, s, e; }
    static class Snap { ArrayList<SItem> items = new ArrayList<SItem>(); }
    static class Reel { int snap; float start, len, morph; }
    static final Snap[] snaps = new Snap[10];
    static final ArrayList<Reel> reels = new ArrayList<Reel>();
    static final JSONObject custom = new JSONObject(); // cell -> {kind, path}
    static boolean modelLoaded;
    static int selected = -1, bankSel = 0;
    final Random rnd = new Random();

    @Override public int mod() { return Native.OPENPROC; }
    @Override public String title() { return "openprocess"; }
    @Override public String[] pages() { return new String[] { "play", "timeline", "bank" }; }

    @Override protected void onCreate(android.os.Bundle b) {
        super.onCreate(b);
        if (Native.getRoute(Native.TAP, mod()) < 0.001f && Native.getRoute(mod(), Native.MASTER) < 0.001f) {
            Native.route(Native.TAP, mod(), 1f);
            Native.route(mod(), Native.MASTER, 1f);
        }
        if (!modelLoaded) { loadModel(); modelLoaded = true; }
        pushAll();
    }

    // ---------------------------------------------------------------- item params
    Param ip(int k, String f) { return P("i" + (k + 1) + f); }
    int cellOf(int k) { return Math.round(ip(k, "c").get()); }
    int freeItem() { for (int k = 0; k < ITEMS; k++) if (cellOf(k) < 0) return k; return -1; }

    int addItem(int cell, float x, float y) {
        int k = freeItem();
        if (k < 0) { toast("the play area is full (24 sounds)"); return -1; }
        Native.event(mod(), Native.EV_CMD, C_PREFETCH, cell, 0, 0, 0, 0, 0);
        ip(k, "s").set(0); ip(k, "e").set(1); ip(k, "f").set(-1);
        ip(k, "x").set(x); ip(k, "y").set(y);
        ip(k, "c").set(cell);
        return k;
    }
    void removeItem(int k) { ip(k, "c").set(-1); ip(k, "f").set(-1); if (selected == k) selected = -1; }

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 9, 1);
        if (page == 0) buildPlay(g);
        else if (page == 1) buildTimeline(g);
        else buildBank(g);
    }

    // ================================================================= play
    void buildPlay(Grid g) {
        Btn clear = Btn.action(this, "clear", new Runnable() { public void run() { toast("hold to empty the play area"); } });
        clear.sub = "hold";
        clear.onLong = new Runnable() { public void run() { for (int k = 0; k < ITEMS; k++) removeItem(k); toast("play area emptied"); } };
        g.add(clear, 19, 0, 5, 1);
        g.add(new TView(this) {
            @Override public boolean tick() { return true; }
            @Override protected void onDraw(Canvas c) {
                if (P("tlplay").on()) {
                    pFill.setColor(f.ink);
                    c.drawRect(0, 0, getWidth(), getHeight(), pFill);
                    pValue.setColor(f.ground);
                    leftText(c, "the timeline is playing · touch the area to take over", Theme.px(8), getHeight() / 2f, pValue);
                    pValue.setColor(f.ink);
                } else leftText(c, "drag loops in · throw them out · effects on the right", Theme.px(8), getHeight() / 2f, pLabel);
            }
            @Override public boolean onTouchEvent(MotionEvent e) { if (e.getActionMasked() == MotionEvent.ACTION_UP) takeOver(); return true; } }, 9, 0, 10, 1);
        g.add(new OpView(this), 0, 1, 24, 10);
        g.add(new PtrEdit(this), 0, 11, 12, 5);
        g.add(new Brackets(this), 12, 11, 12, 2);
        g.add(Btn.action(this, "random lengths", new Runnable() { public void run() { randomLengths(); } }), 12, 13, 4, 1);
        g.add(Btn.action(this, "random places", new Runnable() { public void run() { randomPlaces(); } }), 16, 13, 4, 1);
        g.add(new Fader(this, P("level")), 12, 14, 8, 1);
        g.add(new Fader(this, P("speed")), 12, 15, 8, 1);
        Btn snap = Btn.action(this, "snapshot", new Runnable() { public void run() { takeSnapshot(); } });
        snap.primary = true;
        snap.sub = "keep this scene";
        g.add(snap, 20, 13, 4, 3);
    }

    /** playing the mix while the timeline runs: the mix takes over (as in the original, the play area is live) */
    void takeOver() {
        if (P("tlplay").on()) { P("tlplay").set(0); toast("timeline stopped · you're playing the mix"); }
    }

    void randomLengths() {
        takeOver();
        for (int k = 0; k < ITEMS; k++) {
            if (cellOf(k) < 0) continue;
            float s = rnd.nextFloat() * 0.7f, e = s + 0.08f + rnd.nextFloat() * (1 - s - 0.08f);
            ip(k, "s").set(s); ip(k, "e").set(Math.min(1, e));
        }
    }
    void randomPlaces() {
        takeOver();
        for (int k = 0; k < ITEMS; k++) {
            if (cellOf(k) < 0) continue;
            ip(k, "x").set(0.05f + rnd.nextFloat() * 0.9f); ip(k, "y").set(0.35f + rnd.nextFloat() * 0.6f);
        }
    }

    /** brackets: each draws a new mix from its own pre-sorted pool of families */
    static final int[][] POOLS = { { 0, 5 }, { 1, 2 }, { 4, 6 }, { 3, 7 }, { 0, 4 }, { 2, 6 }, { 1, 3, 5 }, { 0, 1, 2, 3, 4, 5, 6, 7 } };
    void bracket(int b, boolean add) {
        takeOver();
        if (!add) for (int k = 0; k < ITEMS; k++) if (cellOf(k) != LIVE) removeItem(k);
        int n = add ? 2 : 3 + rnd.nextInt(4);
        for (int i = 0; i < n; i++) {
            int[] pool = POOLS[b];
            int row = pool[rnd.nextInt(pool.length)], col = rnd.nextInt(8);
            int k = addItem(row * 8 + col, 0.08f + rnd.nextFloat() * 0.84f, 0.4f + rnd.nextFloat() * 0.5f);
            if (k >= 0 && rnd.nextFloat() < 0.45f) {
                float s = rnd.nextFloat() * 0.6f;
                ip(k, "s").set(s); ip(k, "e").set(Math.min(1, s + 0.15f + rnd.nextFloat() * 0.5f));
            }
            if (k >= 0 && rnd.nextFloat() < 0.2f) ip(k, "f").set(rnd.nextInt(3));
        }
    }

    void takeSnapshot() {
        int slot = -1;
        for (int i = 0; i < snaps.length; i++) if (snaps[i] == null) { slot = i; break; }
        if (slot < 0) { toast("10 snapshots already — long-press one on the timeline page to free it"); return; }
        Snap s = new Snap();
        for (int k = 0; k < ITEMS; k++) {
            int c = cellOf(k);
            if (c < 0) continue;
            SItem it = new SItem();
            it.cell = c; it.fx = Math.round(ip(k, "f").get());
            it.x = ip(k, "x").get(); it.y = ip(k, "y").get(); it.s = ip(k, "s").get(); it.e = ip(k, "e").get();
            s.items.add(it);
        }
        if (s.items.isEmpty()) { toast("nothing in the play area to keep"); return; }
        snaps[slot] = s;
        pushSnap(slot);
        saveModel();
        toast("snapshot " + (slot + 1) + " kept · place it on the timeline");
    }

    void recall(int slot) {
        Snap s = snaps[slot];
        if (s == null) return;
        takeOver();
        for (int k = 0; k < ITEMS; k++) removeItem(k);
        for (SItem it : s.items) {
            int k = addItem(it.cell, it.x, it.y);
            if (k < 0) break;
            ip(k, "s").set(it.s); ip(k, "e").set(it.e); ip(k, "f").set(it.fx);
        }
    }

    /** browser + play area + effect tokens in one view, so a finger can carry things between them */
    class OpView extends TView {
        static final int T_NONE = 0, T_BROWSER = 1, T_ITEM = 2, T_TOKEN = 3;
        final int[] type = new int[10], what = new int[10];
        final float[] sx = new float[10], sy = new float[10], cx = new float[10], cy = new float[10], ox = new float[10], oy = new float[10];
        final boolean[] moved = new boolean[10];
        final long[] downAt = new long[10];
        long lastTapItemAt;
        int lastTapItem = -1;
        final Paint small = Theme.mono(f.ink, 11, false), tok = Theme.mono(f.ink, 13, true), white = Theme.mono(0xffffffff, 11, true);
        OpView(Context c) { super(c); }
        @Override public boolean tick() { return true; }

        float bsize() { return Math.min(getHeight(), getWidth() * 0.34f); }
        float cs() { return bsize() / 8f; }
        float tokW() { return getWidth() * 0.12f; }
        float ax0() { return bsize() + Theme.px(10); }
        float ax1() { return getWidth() - tokW() - Theme.px(10); }
        float iw() { return cs() * 1.35f; }
        float ih() { return cs() * 0.95f; }
        float itemX(float x) { return ax0() + iw() / 2 + x * (ax1() - ax0() - iw()); }
        float itemY(float y) { return ih() / 2 + (1 - y) * (getHeight() - ih()); }
        float toX(float px) { return Math.max(0, Math.min(1, (px - ax0() - iw() / 2) / (ax1() - ax0() - iw()))); }
        float toY(float py) { return Math.max(0, Math.min(1, 1 - (py - ih() / 2) / (getHeight() - ih()))); }
        boolean inArea(float x, float y) { return x >= ax0() && x <= ax1() && y >= 0 && y <= getHeight(); }
        int tokenAt(float x, float y) {
            if (x < getWidth() - tokW()) return -1;
            int t = (int) (y / (getHeight() / 7f));
            return t >= 0 && t < 7 ? t : -1;
        }
        int browserAt(float x, float y) {
            if (x < 0 || y < 0 || x >= bsize() || y >= bsize()) return -1;
            return (int) (y / cs()) * 8 + (int) (x / cs());
        }
        int itemAt(float x, float y) {
            for (int k = ITEMS - 1; k >= 0; k--) {
                if (cellOf(k) < 0) continue;
                float px = itemX(ip(k, "x").get()), py = itemY(ip(k, "y").get());
                if (Math.abs(x - px) <= iw() / 2 + Theme.px(6) && Math.abs(y - py) <= ih() / 2 + Theme.px(6)) return k;
            }
            return -1;
        }

        void drawItem(Canvas c, int cell, float x, float y, float alpha, boolean sel, float frac, int fx, float level) {
            float w = iw(), h = ih();
            float l = x - w / 2, t = y - h / 2;
            pFill.setColor(Theme.alpha(outer(cell), alpha));
            c.drawRect(l, t, l + w, t + h, pFill);
            float q = h * 0.42f;
            pFill.setColor(Theme.alpha(inner(cell), alpha));
            c.drawRect(x - q / 2, y - q / 2, x + q / 2, y + q / 2, pFill);
            if (cell == LIVE) centerText(c, "tap", x, y, small);
            if (frac >= 0) {
                pFill.setColor(0xffffffff);
                float px = l + frac * w;
                c.drawRect(px - Theme.px(1), t, px + Theme.px(1), t + h, pFill);
            }
            if (level > 0.001f) {
                pFill.setColor(0xffffffff);
                c.drawRect(l, t + h - Theme.px(3), l + w * Math.min(1, level), t + h, pFill);
            }
            if (sel) skewLine(c, l - Theme.px(3), t - Theme.px(3), l + w + Theme.px(3), t + h + Theme.px(3), 0, f.ink, 2.5f);
            if (fx >= 0 && fx < FX.length) leftText(c, FX[fx], l, t + h + Theme.px(9), small);
        }

        @Override protected void onDraw(Canvas c) {
            float W = getWidth(), H = getHeight(), cs = cs();
            // browser: outer colour square with an inner colour square, like the original's cells
            for (int i = 0; i < 64; i++) {
                float l = (i % 8) * cs, t = (i / 8) * cs;
                pFill.setColor(outer(i));
                c.drawRect(l + 1, t + 1, l + cs - 1, t + cs - 1, pFill);
                float q = cs * 0.34f;
                pFill.setColor(inner(i));
                c.drawRect(l + cs / 2 - q / 2, t + cs / 2 - q / 2, l + cs / 2 + q / 2, t + cs / 2 + q / 2, pFill);
                if (cellInfo[i * 3 + 2] > 0.5f) { pFill.setColor(0xffffffff); c.drawRect(l + 3, t + 3, l + 9, t + 9, pFill); }
            }
            // play area
            zone(c, ax0(), 0, ax1(), H, false);
            pFill.setColor(f.rule25);
            float mx = (ax0() + ax1()) / 2;
            c.drawRect(mx, 0, mx + 1, H, pFill);
            leftText(c, "left", ax0() + Theme.px(6), H - Theme.px(10), pLabel);
            rightText(c, "right", ax1() - Theme.px(6), H - Theme.px(10), pLabel);
            leftText(c, "loud", ax0() + Theme.px(6), Theme.px(10), pLabel);
            for (int k = 0; k < ITEMS; k++) {
                int cell = cellOf(k);
                if (cell < 0) continue;
                boolean dragging = false;
                for (int p = 0; p < 10; p++) if (type[p] == T_ITEM && what[p] == k && moved[p] && !inArea(cx[p], cy[p])) dragging = true;
                drawItem(c, cell, itemX(ip(k, "x").get()), itemY(ip(k, "y").get()), dragging ? 0.35f : 1f, k == selected,
                         st[k], Math.round(ip(k, "f").get()), st[24 + k]);
            }
            // tokens
            float th = H / 7f;
            for (int t = 0; t < 7; t++) {
                float l = W - tokW(), top = t * th + 2, b = (t + 1) * th - 2;
                skewLine(c, l, top, W - 1, b, 0, f.ink, 1.2f);
                centerText(c, t < 6 ? FX[t] : "live tap", (l + W) / 2, (top + b) / 2, tok);
            }
            // things being carried
            for (int p = 0; p < 10; p++) {
                if (type[p] == T_BROWSER && moved[p]) drawItem(c, what[p], cx[p], cy[p], inArea(cx[p], cy[p]) ? 0.9f : 0.5f, false, -1, -1, 0);
                if (type[p] == T_TOKEN && moved[p]) {
                    if (what[p] == 6) drawItem(c, LIVE, cx[p], cy[p], 0.8f, false, -1, -1, 0);
                    else {
                        float w = tokW() * 0.9f, h = th * 0.6f;
                        pFill.setColor(f.ink);
                        c.drawRect(cx[p] - w / 2, cy[p] - h / 2, cx[p] + w / 2, cy[p] + h / 2, pFill);
                        tok.setColor(f.ground);
                        centerText(c, FX[what[p]], cx[p], cy[p], tok);
                        tok.setColor(f.ink);
                    }
                }
            }
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            switch (a) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_POINTER_DOWN: {
                    int i = e.getActionIndex(), p = e.getPointerId(i);
                    if (p >= 10) break;
                    float x = e.getX(i), y = e.getY(i);
                    sx[p] = cx[p] = x; sy[p] = cy[p] = y; moved[p] = false; downAt[p] = e.getEventTime();
                    takeOver();
                    type[p] = T_NONE;
                    int b = browserAt(x, y), it = itemAt(x, y), tk = tokenAt(x, y);
                    if (b >= 0) { type[p] = T_BROWSER; what[p] = b; bankSel = b; Native.event(mod(), Native.EV_CMD, C_PREFETCH, b, 0, 0, 0, 0, 0); }
                    else if (it >= 0 && inArea(x, y)) {
                        type[p] = T_ITEM; what[p] = it;
                        ox[p] = x - itemX(ip(it, "x").get()); oy[p] = y - itemY(ip(it, "y").get());
                    } else if (tk >= 0) { type[p] = T_TOKEN; what[p] = tk; }
                    else if (inArea(x, y)) { selected = -1; }
                    break;
                }
                case MotionEvent.ACTION_MOVE:
                    for (int i = 0; i < e.getPointerCount(); i++) {
                        int p = e.getPointerId(i);
                        if (p >= 10 || type[p] == T_NONE) continue;
                        cx[p] = e.getX(i); cy[p] = e.getY(i);
                        if (Math.abs(cx[p] - sx[p]) + Math.abs(cy[p] - sy[p]) > Theme.px(10)) moved[p] = true;
                        if (type[p] == T_ITEM && moved[p] && inArea(cx[p], cy[p])) {
                            ip(what[p], "x").set(toX(cx[p] - ox[p]));
                            ip(what[p], "y").set(toY(cy[p] - oy[p]));
                        }
                    }
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_POINTER_UP:
                case MotionEvent.ACTION_CANCEL: {
                    int i = e.getActionIndex(), p = e.getPointerId(i);
                    if (p >= 10) break;
                    float x = e.getX(i), y = e.getY(i);
                    if (a != MotionEvent.ACTION_CANCEL) release(p, x, y, e.getEventTime());
                    type[p] = T_NONE;
                    if (a == MotionEvent.ACTION_CANCEL) for (int q = 0; q < 10; q++) type[q] = T_NONE;
                    break;
                }
            }
            invalidate();
            return true;
        }

        void release(int p, float x, float y, long t) {
            switch (type[p]) {
                case T_BROWSER:
                    if (!moved[p]) { int k = addItem(what[p], 0.1f + rnd.nextFloat() * 0.8f, 0.45f + rnd.nextFloat() * 0.45f); if (k >= 0) selected = k; }
                    else if (inArea(x, y)) { int k = addItem(what[p], toX(x), toY(y)); if (k >= 0) selected = k; }
                    break;
                case T_ITEM: {
                    int k = what[p];
                    if (!moved[p]) {
                        if (k == lastTapItem && t - lastTapItemAt < 300) { ip(k, "f").set(-1); toast("effect off"); }
                        selected = k; lastTapItem = k; lastTapItemAt = t;
                    } else if (!inArea(x, y)) removeItem(k); // thrown out
                    break;
                }
                case T_TOKEN: {
                    int tk = what[p];
                    if (!moved[p]) {
                        if (tk == 6) { int k = addItem(LIVE, 0.5f, 0.6f); if (k >= 0) selected = k; }
                        else if (selected >= 0 && cellOf(selected) >= 0) toggleFx(selected, tk);
                        else toast("tap a sound first, or drag the effect onto one");
                    } else if (inArea(x, y)) {
                        if (tk == 6) { int k = addItem(LIVE, toX(x), toY(y)); if (k >= 0) selected = k; }
                        else { int k = itemAt(x, y); if (k >= 0) { toggleFx(k, tk); selected = k; } }
                    }
                    break;
                }
            }
        }
    }

    void toggleFx(int k, int fx) {
        int cur = Math.round(ip(k, "f").get());
        ip(k, "f").set(cur == fx ? -1 : fx);
        if (fx == 5 && cur == 5) Native.event(mod(), Native.EV_CMD, C_FREEZE_AGAIN, k, 0, 0, 0, 0, 0);
    }

    final float[] cellInfo = new float[192];
    int infoCount;
    @Override public void onTick() {
        if (++infoCount % 15 == 1) Native.readArray(mod(), 100, cellInfo);

    }

    /** the selected sound's loop and its two pointers (drag them; drag between them to move the loop) */
    class PtrEdit extends TView {
        final float[] peaks = new float[2048];
        int npeaks, shownCell = -2, refresh;
        final int[] grab = new int[10]; // 0 none, 1 start, 2 end, 3 window
        final float[] gx = new float[10], gs = new float[10], ge = new float[10];
        final Paint t = Theme.mono(f.ink, 12, true);
        PtrEdit(Context c) { super(c); }
        @Override public boolean tick() {
            int cell = selected >= 0 ? cellOf(selected) : -1;
            if (cell != shownCell || (++refresh % 30 == 0 && cell >= 0 && cell < LIVE)) {
                shownCell = cell;
                npeaks = cell >= 0 && cell < LIVE ? Native.readArray(mod(), cell, peaks) / 2 : 0;
            }
            return true;
        }
        float l() { return Theme.px(4); }
        float r() { return getWidth() - Theme.px(4); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), top = Theme.px(24);
            zone(c, 0, top, w, h, false);
            if (selected < 0 || cellOf(selected) < 0) { leftText(c, "tap a sound in the play area to set its loop", 0, Theme.px(10), pLabel); return; }
            int cell = cellOf(selected);
            float s = ip(selected, "s").get(), e = ip(selected, "e").get();
            leftText(c, cellName(cell) + String.format("  ·  loop %d%% – %d%%", Math.round(s * 100), Math.round(e * 100)), 0, Theme.px(10), t);
            if (cell == LIVE) { centerText(c, "the live tap plays as it comes in", w / 2, (top + h) / 2, pLabel); return; }
            float L = l(), R = r(), mid = (top + h) / 2, amp = (h - top) * 0.45f;
            float xs = L + s * (R - L), xe = L + e * (R - L);
            pFill.setColor(Theme.alpha(outer(cell), 0.25f));
            c.drawRect(xs, top, xe, h, pFill);
            pFill.setColor(f.ink);
            for (int i = 0; i < npeaks; i++) {
                float x = L + (R - L) * i / npeaks;
                c.drawRect(x, mid - peaks[2 * i + 1] * amp, x + Math.max(1, (R - L) / npeaks), mid - peaks[2 * i] * amp + 1, pFill);
            }
            // pointers: two red bars (the original's), as rectangles with a tab
            pFill.setColor(0xffd83030);
            c.drawRect(xs - Theme.px(2), top, xs + Theme.px(2), h, pFill);
            c.drawRect(xs, top, xs + Theme.px(14), top + Theme.px(14), pFill);
            c.drawRect(xe - Theme.px(2), top, xe + Theme.px(2), h, pFill);
            c.drawRect(xe - Theme.px(14), h - Theme.px(14), xe, h, pFill);
            float frac = st[selected];
            if (frac >= 0) { pFill.setColor(0xffffffff); float px = xs + frac * (xe - xs); c.drawRect(px - 1, top, px + 1, h, pFill); }
        }
        @Override public boolean onTouchEvent(MotionEvent ev) {
            if (selected < 0 || cellOf(selected) < 0 || cellOf(selected) == LIVE) return true;
            int a = ev.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            float L = l(), R = r();
            Param ps = ip(selected, "s"), pe = ip(selected, "e");
            switch (a) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_POINTER_DOWN: {
                    int i = ev.getActionIndex(), p = ev.getPointerId(i);
                    if (p >= 10) break;
                    float x = ev.getX(i), fx = (x - L) / (R - L);
                    float s = ps.get(), e = pe.get(), d = Theme.px(36) / (R - L);
                    gx[p] = fx; gs[p] = s; ge[p] = e;
                    if (Math.abs(fx - s) < d && Math.abs(fx - s) <= Math.abs(fx - e)) grab[p] = 1;
                    else if (Math.abs(fx - e) < d) grab[p] = 2;
                    else if (fx > s && fx < e) grab[p] = 3;
                    else { grab[p] = fx < s ? 1 : 2; if (grab[p] == 1) ps.set(fx); else pe.set(fx); }
                    break;
                }
                case MotionEvent.ACTION_MOVE:
                    for (int i = 0; i < ev.getPointerCount(); i++) {
                        int p = ev.getPointerId(i);
                        if (p >= 10 || grab[p] == 0) continue;
                        float fx = Math.max(0, Math.min(1, (ev.getX(i) - L) / (R - L)));
                        if (grab[p] == 1) ps.set(Math.min(fx, pe.get() - 0.01f));
                        else if (grab[p] == 2) pe.set(Math.max(fx, ps.get() + 0.01f));
                        else {
                            float d = fx - gx[p], len = ge[p] - gs[p];
                            float s = Math.max(0, Math.min(1 - len, gs[p] + d));
                            ps.set(s); pe.set(s + len);
                        }
                    }
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_POINTER_UP: {
                    int p = ev.getPointerId(ev.getActionIndex());
                    if (p < 10) grab[p] = 0;
                    break;
                }
                case MotionEvent.ACTION_CANCEL: for (int q = 0; q < 10; q++) grab[q] = 0; break;
            }
            invalidate();
            return true;
        }
    }

    class Brackets extends TView {
        int down = -1;
        boolean longDone;
        final Paint t = Theme.mono(f.ink, 14, true);
        final Runnable longPress = new Runnable() { public void run() { if (down >= 0) { bracket(down, true); longDone = true; toast("added to the mix"); } } };
        Brackets(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth() / 8f, h = getHeight();
            for (int i = 0; i < 8; i++) {
                float l = i * w + 2, r = (i + 1) * w - 2;
                if (i == down) { pFill.setColor(f.ink); c.drawRect(l, 0, r, h, pFill); t.setColor(f.ground); }
                else { skewLine(c, l, 0, r, h, 0, f.ink, 1.2f); t.setColor(f.ink); }
                centerText(c, "[" + (i + 1) + "]", (l + r) / 2, h / 2, t);
            }
            t.setColor(f.ink);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int i = Math.max(0, Math.min(7, (int) (e.getX() / (getWidth() / 8f))));
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: down = i; longDone = false; postDelayed(longPress, 550); break;
                case MotionEvent.ACTION_UP: removeCallbacks(longPress); if (down >= 0 && !longDone) bracket(down, false); down = -1; break;
                case MotionEvent.ACTION_CANCEL: removeCallbacks(longPress); down = -1; break;
            }
            invalidate();
            return true;
        }
    }

    // ================================================================= timeline
    void buildTimeline(Grid g) {
        g.add(new TimelineView(this), 0, 1, 24, 12);
        Btn play = Btn.toggle(this, P("tlplay"), "play the timeline");
        play.check = false;
        g.add(play, 0, 13, 6, 3);
        g.add(Btn.action(this, "snapshot", new Runnable() { public void run() { takeSnapshot(); } }), 6, 13, 4, 3);
        g.add(Btn.action(this, "to the start", new Runnable() { public void run() { Native.event(mod(), Native.EV_CMD, C_TL_SEEK, 0, 0, 0, 0, 0, 0); } }), 10, 13, 4, 3);
        Btn clr = Btn.action(this, "clear timeline", new Runnable() { public void run() { toast("hold to clear the timeline"); } });
        clr.sub = "hold";
        clr.onLong = new Runnable() { public void run() { reels.clear(); pushReels(); saveModel(); toast("timeline cleared"); } };
        g.add(clr, 14, 13, 4, 3);
        g.add(new Fader(this, P("minutes")), 18, 13, 6, 3);
    }

    class TimelineView extends TView {
        final Paint t = Theme.mono(f.ink, 12, true), sm = Theme.mono(f.dim, 11, false);
        // touch state (one finger edits the timeline; others ignored)
        int mode, idx;
        float dx, dy, start0, len0, morph0, downX, downY;
        long downAt, lastTap;
        int lastReel = -1;
        boolean moved;
        static final int M_NONE = 0, M_SNAP = 1, M_BODY = 2, M_RIGHT = 3, M_LEFT = 4, M_RULER = 5;
        TimelineView(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float snapH() { return getHeight() * 0.3f; }
        float laneTop() { return snapH() + Theme.px(30); }
        float laneBot() { return getHeight() - Theme.px(4); }
        float sw() { return getWidth() / 10f; }
        float tx(float f) { return f * getWidth(); }

        void drawSnapMini(Canvas c, Snap s, float l, float t, float r, float b) {
            for (SItem it : s.items) {
                float x = l + 4 + it.x * (r - l - 16), y = t + 4 + (1 - it.y) * (b - t - 14);
                pFill.setColor(outer(it.cell));
                c.drawRect(x, y, x + 10, y + 8, pFill);
            }
        }

        @Override protected void onDraw(Canvas c) {
            float W = getWidth(), sh = snapH(), sw = sw();
            for (int i = 0; i < 10; i++) {
                float l = i * sw + 3, r = (i + 1) * sw - 3;
                if (snaps[i] == null) { skewLine(c, l, 0, r, sh, 0, f.rule35, 1); centerText(c, (i + 1) + "", (l + r) / 2, sh / 2, sm); }
                else {
                    zone(c, l, 0, r, sh, false);
                    pFill.setColor(snapColour(i));
                    c.drawRect(l, 0, r, Theme.px(6), pFill);
                    drawSnapMini(c, snaps[i], l, Theme.px(8), r, sh);
                    leftText(c, (i + 1) + "", l + 4, sh - Theme.px(10), t);
                }
            }
            // ruler
            float lt = laneTop(), lb = laneBot(), minutes = P("minutes").get();
            pFill.setColor(f.rule35);
            c.drawRect(0, lt - Theme.px(4), W, lt - Theme.px(3), pFill);
            for (int m = 0; m <= (int) minutes; m++) {
                float x = tx(m / minutes);
                c.drawRect(x, lt - Theme.px(14), x + 1, lt - Theme.px(4), pFill);
                if (minutes <= 12 || m % 5 == 0) leftText(c, m + ":00", x + 3, lt - Theme.px(18), sm);
            }
            zone(c, 0, lt, W, lb, false);
            // reels
            float rh = (lb - lt) / 3f;
            for (int k = 0; k < reels.size(); k++) {
                Reel r = reels.get(k);
                float l = tx(r.start), rr = tx(Math.min(1, r.start + r.len)), top = lt + (k % 3) * rh + 3, b = top + rh - 6;
                pFill.setColor(snapColour(r.snap));
                c.drawRect(l, top, rr, b, pFill);
                if (r.morph > 0) { pFill.setColor(Theme.alpha(0xffffffff, 0.55f)); c.drawRect(l, top, l + (rr - l) * r.morph, b, pFill); }
                pFill.setColor(f.ink);
                c.drawRect(rr - Theme.px(6), top, rr, b, pFill);
                t.setColor(0xffffffff);
                leftText(c, (r.snap + 1) + (r.morph > 0 ? " glide" : " cut"), l + Theme.px(6), top + Theme.px(12), t);
                t.setColor(f.ink);
            }
            if (reels.isEmpty()) centerText(c, "drag a snapshot down here to make a reel", W / 2, (lt + lb) / 2, sm);
            // play position
            float pos = st[48];
            pFill.setColor(0xffd83030);
            float px = tx(pos);
            c.drawRect(px - 1, lt - Theme.px(14), px + 1, lb, pFill);
            // carried snapshot
            if (mode == M_SNAP && moved) {
                pFill.setColor(Theme.alpha(snapColour(idx), 0.7f));
                c.drawRect(downX + dx - sw / 2, downY + dy - rh / 2, downX + dx + sw / 2, downY + dy + rh / 2, pFill);
            }
        }

        int reelAt(float x, float y) {
            float lt = laneTop(), rh = (laneBot() - lt) / 3f;
            for (int k = reels.size() - 1; k >= 0; k--) {
                Reel r = reels.get(k);
                float l = tx(r.start), rr = tx(Math.min(1, r.start + r.len)), top = lt + (k % 3) * rh;
                if (x >= l - Theme.px(8) && x <= rr + Theme.px(8) && y >= top && y <= top + rh) return k;
            }
            return -1;
        }

        final Runnable longPress = new Runnable() { public void run() {
            if (mode == M_SNAP && !moved && snaps[idx] != null) {
                snaps[idx] = null;
                for (int k = reels.size() - 1; k >= 0; k--) if (reels.get(k).snap == idx) reels.remove(k);
                Native.event(mod(), Native.EV_CMD, C_SNAP_CLEAR, idx, 0, 0, 0, 0, 0);
                pushReels(); saveModel();
                toast("snapshot " + (idx + 1) + " deleted");
                mode = M_NONE;
                invalidate();
            }
        } };

        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionIndex() != 0 && e.getActionMasked() != MotionEvent.ACTION_MOVE) return true;
            float x = e.getX(), y = e.getY();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: {
                    getParent().requestDisallowInterceptTouchEvent(true);
                    downX = x; downY = y; dx = dy = 0; moved = false; downAt = e.getEventTime();
                    mode = M_NONE;
                    if (y < snapH()) {
                        idx = Math.min(9, (int) (x / sw()));
                        if (snaps[idx] != null) { mode = M_SNAP; postDelayed(longPress, 600); }
                    } else if (y >= laneTop() - Theme.px(24) && y < laneTop()) mode = M_RULER;
                    else {
                        idx = reelAt(x, y);
                        if (idx >= 0) {
                            Reel r = reels.get(idx);
                            float l = tx(r.start), rr = tx(Math.min(1, r.start + r.len));
                            mode = x > rr - Theme.px(22) ? M_RIGHT : (x < l + Theme.px(22) ? M_LEFT : M_BODY);
                            start0 = r.start; len0 = r.len; morph0 = r.morph;
                        }
                    }
                    if (mode == M_RULER) seek(x);
                    break;
                }
                case MotionEvent.ACTION_MOVE: {
                    dx = x - downX; dy = y - downY;
                    if (Math.abs(dx) + Math.abs(dy) > Theme.px(10)) { moved = true; removeCallbacks(longPress); }
                    if (!moved) break;
                    float fdx = dx / getWidth();
                    if (mode == M_RULER) seek(x);
                    else if (idx >= 0 && idx < reels.size() && (mode == M_BODY || mode == M_RIGHT || mode == M_LEFT)) {
                        Reel r = reels.get(idx);
                        if (mode == M_BODY) r.start = Math.max(0, Math.min(1 - 0.005f, start0 + fdx));
                        else if (mode == M_RIGHT) r.len = Math.max(0.005f, Math.min(1 - r.start, len0 + fdx));
                        else r.morph = Math.max(0, Math.min(0.9f, morph0 + fdx / Math.max(0.01f, r.len)));
                        pushReels();
                    }
                    break;
                }
                case MotionEvent.ACTION_UP: {
                    removeCallbacks(longPress);
                    if (mode == M_SNAP) {
                        if (!moved) { recall(idx); toast("snapshot " + (idx + 1) + " is in the play area"); }
                        else if (y >= laneTop()) {
                            Reel r = new Reel();
                            r.snap = idx; r.len = 1f / 12f; r.start = Math.max(0, Math.min(1 - r.len, x / getWidth() - r.len / 2));
                            reels.add(r);
                            pushReels(); saveModel();
                        }
                    } else if (mode == M_BODY && idx >= 0 && idx < reels.size()) {
                        if (moved && (y < laneTop() - Theme.px(40) || y > getHeight() + Theme.px(10))) { reels.remove(idx); pushReels(); toast("reel removed"); }
                        else if (!moved) {
                            if (idx == lastReel && e.getEventTime() - lastTap < 320) { Reel r = reels.get(idx); r.morph = r.morph > 0 ? 0 : 0.4f; pushReels(); }
                            lastReel = idx; lastTap = e.getEventTime();
                        }
                        saveModel();
                    } else if (mode == M_RIGHT || mode == M_LEFT) saveModel();
                    mode = M_NONE;
                    break;
                }
                case MotionEvent.ACTION_CANCEL: removeCallbacks(longPress); mode = M_NONE; break;
            }
            invalidate();
            return true;
        }

        void seek(float x) { Native.event(mod(), Native.EV_CMD, C_TL_SEEK, 0, 0, Math.max(0, Math.min(1, x / getWidth())), 0, 0, 0); }
    }

    static int snapColour(int i) { return PALETTE[(i * 3 + 1) % 8]; }

    // ================================================================= bank
    void buildBank(Grid g) {
        g.add(new BankGrid(this), 0, 1, 12, 15);
        g.add(new BankWave(this), 12, 1, 12, 3);
        String[] grabs = { "2", "4", "8" };
        for (int i = 0; i < 3; i++) {
            final float sec = Float.parseFloat(grabs[i]);
            Btn b = Btn.action(this, "grab " + grabs[i] + " s", new Runnable() { public void run() { grab(bankSel, sec); } });
            b.sub = "the tap's last seconds";
            g.add(b, 12 + i * 4, 4, 4, 2);
        }
        g.add(Btn.action(this, "load a file", new Runnable() { public void run() { loadInto(bankSel); } }), 12, 6, 4, 2);
        g.add(Btn.action(this, "skip again", new Runnable() { public void run() {
            Native.event(mod(), Native.EV_CMD, C_REGEN, bankSel, 1 + rnd.nextInt(100000), 0, 0, 0, 0);
            custom.remove(String.valueOf(bankSel)); saveModel();
        } }), 16, 6, 4, 2);
        g.add(Btn.action(this, "built-in", new Runnable() { public void run() {
            Native.event(mod(), Native.EV_CMD, C_RESTORE, bankSel, 0, 0, 0, 0, 0);
            custom.remove(String.valueOf(bankSel)); saveModel();
        } }), 20, 6, 4, 2);
        Btn fill = Btn.action(this, "fill 'skipped' row from files", new Runnable() { public void run() { fillFromFiles(); } });
        fill.sub = "Tafel/Sounds, Music, Download → row 8";
        g.add(fill, 12, 8, 12, 2);
        g.add(new Fader(this, P("skip")), 12, 10, 12, 1);
        g.add(new Seg(this, P("fzmode"), "freeze: matrix", "freeze: scan"), 12, 11, 12, 1);
        g.add(new Fader(this, P("fzslide")), 12, 12, 6, 1);
        g.add(new Fader(this, P("fzdenoise")), 18, 12, 6, 1);
        g.add(new Fader(this, P("fzevery")), 12, 13, 6, 1);
        g.add(new Fader(this, P("fzscan")), 18, 13, 6, 1);
        g.add(new Fader(this, P("speed")), 12, 14, 12, 1);
        g.add(new Fader(this, P("level")), 12, 15, 12, 1);
    }

    class BankGrid extends TView {
        final Paint t = Theme.mono(0xffffffff, 11, true);
        BankGrid(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth() / 8f, h = getHeight() / 8f;
            for (int i = 0; i < 64; i++) {
                float l = (i % 8) * w + 2, top = (i / 8) * h + 2, r = l + w - 4, b = top + h - 4;
                pFill.setColor(outer(i));
                c.drawRect(l, top, r, b, pFill);
                float q = Math.min(w, h) * 0.22f;
                pFill.setColor(inner(i));
                c.drawRect(r - q - 4, b - q - 4, r - 4, b - 4, pFill);
                t.setColor(i / 8 == 5 ? 0xff1d1c15 : 0xffffffff);
                leftText(c, (i % 8 + 1) + "", l + 5, top + Theme.px(9), t);
                String kind = cellInfo[i * 3] < 0.5f ? "…" : (cellInfo[i * 3 + 2] > 0.5f ? "yours" : "");
                if (kind.length() > 0) leftText(c, kind, l + 5, b - Theme.px(9), t);
                if (i == bankSel) skewLine(c, l - 2, top - 2, r + 2, b + 2, 0, f.ink, 3f);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN || e.getActionMasked() == MotionEvent.ACTION_MOVE) {
                int cx = (int) (e.getX() / (getWidth() / 8f)), cy = (int) (e.getY() / (getHeight() / 8f));
                if (cx >= 0 && cx < 8 && cy >= 0 && cy < 8) {
                    bankSel = cy * 8 + cx;
                    Native.event(mod(), Native.EV_CMD, C_PREFETCH, bankSel, 0, 0, 0, 0, 0);
                    invalidate();
                }
            }
            return true;
        }
    }

    class BankWave extends TView {
        final float[] peaks = new float[2048];
        int n, shown = -1, tickN;
        final Paint t = Theme.mono(f.ink, 12, true);
        BankWave(Context c) { super(c); }
        @Override public boolean tick() {
            if (shown != bankSel || ++tickN % 15 == 0) { shown = bankSel; n = Native.readArray(mod(), bankSel, peaks) / 2; }
            return true;
        }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), top = Theme.px(22), mid = (top + h) / 2, amp = (h - top) * 0.45f;
            zone(c, 0, top, w, h, false);
            float secs = cellInfo[bankSel * 3 + 1];
            leftText(c, cellName(bankSel) + String.format("  %.2f s", secs) + (cellInfo[bankSel * 3] < 0.5f ? "  (made when first used)" : ""), 0, Theme.px(10), t);
            pFill.setColor(outer(bankSel));
            for (int i = 0; i < n; i++) {
                float x = w * i / n;
                c.drawRect(x, mid - peaks[2 * i + 1] * amp, x + Math.max(1, w / n), mid - peaks[2 * i] * amp + 1, pFill);
            }
        }
    }

    void grab(int cell, float sec) {
        File dir = new File(TafelApp.root, "openprocess");
        dir.mkdirs();
        File f = new File(dir, String.format("cell%02d.wav", cell));
        boolean ok = Native.tapSave(f.getAbsolutePath(), sec) && Native.tapGrab(mod(), cell, sec);
        if (ok) {
            try { JSONObject o = new JSONObject(); o.put("path", f.getAbsolutePath()); custom.put(String.valueOf(cell), o); } catch (Exception ignored) {}
            saveModel();
            toast(cellName(cell) + " ← the tap's last " + (int) sec + " s");
        } else toast("couldn't grab the tap");
    }

    void loadInto(final int cell) {
        pickFile(new FilePick() { public void picked(final File f) {
            toast("loading " + f.getName() + "…");
            Player.decodeToSample(f.getAbsolutePath(), f.getName(), mod(), cell, new Player.Done() { public void done(final boolean ok, final String msg) {
                runOnUiThread(new Runnable() { public void run() {
                    if (ok) {
                        try { JSONObject o = new JSONObject(); o.put("path", f.getAbsolutePath()); custom.put(String.valueOf(cell), o); } catch (Exception ignored) {}
                        saveModel();
                        toast(cellName(cell) + " ← " + f.getName());
                    } else toast("couldn't load: " + msg);
                } });
            } });
        } });
    }

    void fillFromFiles() {
        ArrayList<File> files = audioFiles();
        if (files.isEmpty()) { toast("no audio files in Tafel/Sounds, Music or Download"); return; }
        java.util.Collections.shuffle(files, rnd);
        int n = Math.min(8, files.size());
        for (int i = 0; i < 8; i++) {
            final int cell = 56 + i;
            final File f = files.get(i % n);
            Player.decodeToSample(f.getAbsolutePath(), f.getName(), mod(), cell, null);
            try { JSONObject o = new JSONObject(); o.put("path", f.getAbsolutePath()); custom.put(String.valueOf(cell), o); } catch (Exception ignored) {}
        }
        saveModel();
        toast("skipping " + n + " files into row 8…");
    }

    // ================================================================= model: engine + file
    static void sendSnapItem(int mod, int snap, int i, SItem it) {
        float z = Math.round(it.s * 1000) * 1001f + Math.round(it.e * 1000);
        Native.event(mod, Native.EV_CMD, C_SNAP_ITEM, snap * 32 + i, (it.cell + 1) * 8 + (it.fx + 1), it.x, it.y, z, 0);
    }
    void pushSnap(int slot) {
        Native.event(mod(), Native.EV_CMD, C_SNAP_CLEAR, slot, 0, 0, 0, 0, 0);
        Snap s = snaps[slot];
        if (s == null) return;
        for (int i = 0; i < s.items.size() && i < ITEMS; i++) sendSnapItem(mod(), slot, i, s.items.get(i));
    }
    void pushReels() {
        Native.event(mod(), Native.EV_CMD, C_SEG_CLEAR, 0, 0, 0, 0, 0, 0);
        for (Reel r : reels) Native.event(mod(), Native.EV_CMD, C_SEG_ADD, r.snap, 0, r.start, r.len, r.morph, 0);
    }
    void pushAll() { for (int i = 0; i < snaps.length; i++) pushSnap(i); pushReels(); }

    static File modelFile() { File d = new File(TafelApp.root, "openprocess"); d.mkdirs(); return new File(d, "model.json"); }

    void saveModel() {
        try {
            JSONObject o = new JSONObject();
            JSONArray sa = new JSONArray();
            for (Snap s : snaps) {
                if (s == null) { sa.put(JSONObject.NULL); continue; }
                JSONArray its = new JSONArray();
                for (SItem it : s.items) its.put(new JSONArray(new double[] { it.cell, it.fx, it.x, it.y, it.s, it.e }));
                sa.put(its);
            }
            o.put("snaps", sa);
            JSONArray ra = new JSONArray();
            for (Reel r : reels) ra.put(new JSONArray(new double[] { r.snap, r.start, r.len, r.morph }));
            o.put("reels", ra);
            o.put("cells", custom);
            FileOutputStream f = new FileOutputStream(modelFile());
            f.write(o.toString().getBytes("UTF-8"));
            f.close();
        } catch (Exception ignored) {}
    }

    void loadModel() {
        try {
            if (!modelFile().exists()) return;
            JSONObject o = new JSONObject(Presets.read(new FileInputStream(modelFile())));
            JSONArray sa = o.optJSONArray("snaps");
            for (int i = 0; sa != null && i < Math.min(10, sa.length()); i++) {
                JSONArray its = sa.optJSONArray(i);
                if (its == null) { snaps[i] = null; continue; }
                Snap s = new Snap();
                for (int k = 0; k < its.length(); k++) {
                    JSONArray v = its.getJSONArray(k);
                    SItem it = new SItem();
                    it.cell = v.getInt(0); it.fx = v.getInt(1);
                    it.x = (float) v.getDouble(2); it.y = (float) v.getDouble(3); it.s = (float) v.getDouble(4); it.e = (float) v.getDouble(5);
                    s.items.add(it);
                }
                snaps[i] = s;
            }
            reels.clear();
            JSONArray ra = o.optJSONArray("reels");
            for (int i = 0; ra != null && i < ra.length(); i++) {
                JSONArray v = ra.getJSONArray(i);
                Reel r = new Reel();
                r.snap = v.getInt(0); r.start = (float) v.getDouble(1); r.len = (float) v.getDouble(2); r.morph = (float) v.getDouble(3);
                reels.add(r);
            }
            JSONObject cells = o.optJSONObject("cells");
            if (cells != null) {
                java.util.Iterator<String> it = cells.keys();
                while (it.hasNext()) {
                    String k = it.next();
                    String path = cells.getJSONObject(k).optString("path");
                    if (!new File(path).exists()) continue;
                    custom.put(k, cells.getJSONObject(k));
                    Player.decodeToSample(path, new File(path).getName(), mod(), Integer.parseInt(k), null);
                }
            }
        } catch (Exception ignored) {}
    }

    @Override public String[] help() {
        return new String[] {
            "everything loops, all the time — there are no notes, bars or tempo",
            "browser (left) — tap a loop to drop it in, or drag it to a place in the play area",
            "play area — left/right = pan, up = louder · drag sounds around with several fingers",
            "throw a sound out of the play area — it stops",
            "tap a sound — its two red loop pointers appear below: drag them, or drag between them",
            "effects (right) — drag one onto a sound, or tap a sound then the effect · double-tap the sound: off",
            "live tap — drag it in: the tap itself plays as a sound with pan, volume and effects",
            "[1] … [8] — a new mix from that bracket's pool · hold to add two more instead",
            "random lengths / places — shuffle every sound's loop or position",
            "snapshot — keep the scene · timeline: drag snapshots down into reels, double-tap a reel for glide",
            "bank — grab loops from the tap, load files, skip again, freeze settings",
        };
    }
}
