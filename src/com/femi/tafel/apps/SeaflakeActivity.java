package com.femi.tafel.apps;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.widget.EditText;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.Presets;
import com.femi.tafel.TafelApp;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Keys;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.io.File;
import java.io.FileOutputStream;
import java.util.ArrayList;
import java.util.Arrays;

/**
 * Seaflake Grid (sf1): the Orca Seaflake grid on glass.
 *  grid page   — tap a cell for the cursor, drag to select, two fingers to pan, pinch to zoom; type with the
 *                square glyph keys below. Notes go to the Tafel apps by channel (0 partials .. 9 neurosonde).
 *  sound page  — the built-in drums and synth (so a patch plays on its own), with pads and keys
 *  farkmell    — 8 generative lanes (grid / table / chance / stumble) that play notes and can bang the grid
 */
public class SeaflakeActivity extends BaseActivity {
    static final int M = Native.SEAFLAKE;
    static final int CMD_SET = 1, CMD_CLEAR = 2, CMD_RESET = 4, CMD_STEP = 5, CMD_FILL = 6, CMD_PANIC = 8, CMD_AUDITION = 9, CMD_FIRE = 10;
    static final String[] CHANNELS = { "partials", "tantri", "oneiro", "obliq", "cassetter", "grainfield", "drums", "synth", "kt1 kit", "neuro" };

    // shared between pages
    static int curX = 1, curY = 1, selX0 = -1, selY0, selX1, selY1;
    static char[][] clip;
    static boolean lower = false;

    GridView gridView;

    @Override public int mod() { return M; }
    @Override public String title() { return "seaflake"; }
    @Override public String[] pages() { return new String[] { "grid", "sound", "farkmell" }; }

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 9, 1);
        Btn play = Btn.toggle(this, P("run"), "play");
        g.add(play, 9, 0, 3, 1);
        g.add(Btn.action(this, "patches", new Runnable() { public void run() { patchMenu(); } }), 12, 0, 4, 1);
        Btn panic = Btn.action(this, "all notes off", new Runnable() { public void run() { Native.cmd(M, CMD_PANIC); } });
        g.add(panic, 16, 0, 4, 1);
        Btn step = Btn.action(this, "step", new Runnable() { public void run() { Native.cmd(M, CMD_STEP); } });
        g.add(step, 20, 0, 2, 1);
        Btn rst = Btn.action(this, "rewind", new Runnable() { public void run() { Native.cmd(M, CMD_RESET); } });
        g.add(rst, 22, 0, 2, 1);
        if (page == 0) buildGrid(g);
        else if (page == 1) buildSound(g);
        else buildFark(g);
    }

    // ------------------------------------------------------------------------------------ grid page
    void buildGrid(Grid g) {
        gridView = new GridView(this);
        g.add(gridView, 0, 1, 24, 9);
        g.add(new GlyphKeys(this), 0, 10, 19, 6);
        g.add(Btn.action(this, "copy", new Runnable() { public void run() { copy(false); } }), 19, 10, 5, 1);
        g.add(Btn.action(this, "cut", new Runnable() { public void run() { copy(true); } }), 19, 11, 5, 1);
        g.add(Btn.action(this, "paste", new Runnable() { public void run() { paste(); } }), 19, 12, 5, 1);
        g.add(Btn.action(this, "select none", new Runnable() { public void run() { selX0 = -1; gridView.invalidate(); } }), 19, 13, 5, 1);
        Btn clear = Btn.action(this, "hold to clear", new Runnable() { public void run() { toast("hold to clear the whole grid"); } });
        clear.onLong = new Runnable() { public void run() { Native.cmd(M, CMD_CLEAR); toast("grid cleared"); } };
        g.add(clear, 19, 14, 5, 1);
        final Btn ca = new Btn(this, lower ? "abc · sharps" : "ABC · runs");
        ca.toggled = lower;
        ca.onTap = new Runnable() { public void run() { lower = !lower; ca.toggled = lower; ca.text = lower ? "abc · sharps" : "ABC · runs"; rebuild(); } };
        g.add(ca, 19, 15, 5, 1);
    }

    @Override public void onTick() {
        if (gridView != null && page == 0) gridView.poll();
    }

    void set(int x, int y, char c) { Native.event(M, Native.EV_CMD, CMD_SET, 0, 0, x, y, (float) c, 0); }

    void type(char c) {
        if (selX0 >= 0 && (selX1 != selX0 || selY1 != selY0) && c == '.') { fillSel('.'); return; }
        set(curX, curY, c);
        if (gridView != null) gridView.local(curX, curY, c);
        curX = Math.min(GridView.GW - 1, curX + 1);
        if (gridView != null) gridView.keepCursorVisible();
    }

    void erase() {
        if (selX0 >= 0 && (selX1 != selX0 || selY1 != selY0)) { fillSel('.'); return; }
        set(curX, curY, '.');
        if (gridView != null) gridView.local(curX, curY, '.');
        curX = Math.max(0, curX - 1);
    }

    void fillSel(char c) {
        int x0 = Math.min(selX0, selX1), x1 = Math.max(selX0, selX1), y0 = Math.min(selY0, selY1), y1 = Math.max(selY0, selY1);
        Native.event(M, Native.EV_CMD, CMD_FILL, 0, 0, x0, y0, (x1 - x0 + 1) * 1000 + (y1 - y0 + 1), (float) c);
        if (gridView != null) for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) gridView.local(x, y, c);
    }

    void copy(boolean cut) {
        if (gridView == null) return;
        int x0, x1, y0, y1;
        if (selX0 < 0) { x0 = x1 = curX; y0 = y1 = curY; }
        else { x0 = Math.min(selX0, selX1); x1 = Math.max(selX0, selX1); y0 = Math.min(selY0, selY1); y1 = Math.max(selY0, selY1); }
        clip = new char[y1 - y0 + 1][x1 - x0 + 1];
        for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) clip[y - y0][x - x0] = gridView.at(x, y);
        if (cut) { if (selX0 < 0) { selX0 = selX1 = curX; selY0 = selY1 = curY; } fillSel('.'); }
        toast((cut ? "cut " : "copied ") + clip[0].length + " x " + clip.length);
    }

    void paste() {
        if (clip == null) { toast("copy something first"); return; }
        for (int y = 0; y < clip.length; y++)
            for (int x = 0; x < clip[y].length; x++) {
                int gx = curX + x, gy = curY + y;
                if (gx >= GridView.GW || gy >= GridView.GH) continue;
                set(gx, gy, clip[y][x]);
                gridView.local(gx, gy, clip[y][x]);
            }
    }

    // ------------------------------------------------------------------------------------ patches
    static File gridDir() { File d = new File(TafelApp.root, "Grids"); d.mkdirs(); return d; }

    void patchMenu() {
        final ArrayList<String> items = new ArrayList<String>();
        final ArrayList<Runnable> acts = new ArrayList<Runnable>();
        items.add("＋ save this grid as…"); acts.add(new Runnable() { public void run() { saveGrid(); } });
        items.add("□ new empty grid"); acts.add(new Runnable() { public void run() { Native.cmd(M, CMD_CLEAR); } });
        items.add("↺ the first patch"); acts.add(new Runnable() { public void run() { Native.cmd(M, 11); } });
        String[] user = gridDir().list();
        if (user != null) {
            Arrays.sort(user);
            for (final String u : user) if (u.endsWith(".orca")) {
                items.add("★ " + u.substring(0, u.length() - 5));
                acts.add(new Runnable() { public void run() { loadFile(new File(gridDir(), u)); } });
            }
        }
        try {
            String[] ex = getAssets().list("seaflake");
            Arrays.sort(ex);
            for (final String e : ex) if (e.endsWith(".orca")) {
                items.add(e.substring(0, e.length() - 5).replace('_', ' '));
                acts.add(new Runnable() { public void run() {
                    try { loadText(Presets.read(getAssets().open("seaflake/" + e))); toast("loaded " + e); } catch (Exception x) { toast("can't load " + e); }
                } });
            }
        } catch (Exception ignored) {}
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("grids")
            .setItems(items.toArray(new String[0]), new DialogInterface.OnClickListener() {
                public void onClick(DialogInterface d, int w) { acts.get(w).run(); }
            }).show();
    }

    void loadFile(File f) {
        try { loadText(Presets.read(new java.io.FileInputStream(f))); toast("loaded " + f.getName()); }
        catch (Exception e) { toast("can't read " + f.getName()); }
    }

    /** a grid of text (rows of glyphs) onto the engine's grid, in one go */
    void loadText(String text) {
        String[] lines = text.replace("\r", "").split("\n");
        int h = Math.min(GridView.GH, lines.length), w = 0;
        for (int i = 0; i < h; i++) w = Math.max(w, lines[i].length());
        w = Math.min(GridView.GW, w);
        short[] buf = new short[2 + w * h + 16];
        buf[0] = (short) w; buf[1] = (short) h;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                char c = x < lines[y].length() ? lines[y].charAt(x) : '.';
                buf[2 + y * w + x] = (short) (c > 32 && c < 127 ? c : '.');
            }
        for (int k = 2 + w * h; k < buf.length; k++) buf[k] = '.';
        long hd = Native.sampleNew("grid", 44100);
        Native.sampleAppend(hd, buf, buf.length, 1);
        Native.sampleFinish(hd, M, 99);
        if (gridView != null) gridView.version = -1;
    }

    void saveGrid() {
        final EditText e = new EditText(this);
        e.setSingleLine();
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("grid name").setView(e)
            .setPositiveButton("save", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                String n = e.getText().toString().trim().replaceAll("[^A-Za-z0-9 _\\-]", "_");
                if (n.length() == 0) return;
                float[] g = new float[GridView.GW * GridView.GH];
                Native.readArray(M, 0, g);
                StringBuilder sb = new StringBuilder();
                int lastRow = 0;
                for (int y = 0; y < GridView.GH; y++) for (int x = 0; x < GridView.GW; x++) if ((char) g[y * GridView.GW + x] != '.') lastRow = y;
                for (int y = 0; y <= Math.max(lastRow, 8); y++) {
                    for (int x = 0; x < GridView.GW; x++) sb.append((char) g[y * GridView.GW + x]);
                    sb.append('\n');
                }
                try {
                    FileOutputStream o = new FileOutputStream(new File(gridDir(), n + ".orca"));
                    o.write(sb.toString().getBytes("UTF-8"));
                    o.close();
                    toast("saved Tafel/Grids/" + n + ".orca");
                } catch (Exception x) { toast("save failed"); }
            } }).setNegativeButton("cancel", null).show();
    }

    // ------------------------------------------------------------------------------------ sound page
    void buildSound(Grid g) {
        g.add(new Seg(this, P("wave"), "saw", "square", "fm", "pluck"), 0, 1, 8, 2).accent = Theme.WHITE;
        g.add(new Fader(this, P("synthvol")), 0, 3, 8, 1);
        g.add(new Fader(this, P("cutoff")), 0, 4, 8, 1);
        g.add(new Fader(this, P("reso")), 0, 5, 8, 1);
        g.add(new Fader(this, P("decay")), 0, 6, 8, 1);
        g.add(new Fader(this, P("envamt")), 0, 7, 8, 1);
        g.add(new Fader(this, P("glide")), 0, 8, 8, 1);
        g.add(new Fader(this, P("drumvol")), 8, 1, 8, 1);
        g.add(new Fader(this, P("drumtune")), 8, 2, 8, 1);
        g.add(new Fader(this, P("drumdecay")), 8, 3, 8, 1);
        g.add(new Fader(this, P("vol")), 8, 4, 8, 1);
        g.add(new Fader(this, P("width")), 8, 5, 8, 1);
        g.add(Btn.toggle(this, P("fallback"), "notes to a sleeping app play here"), 8, 6, 8, 1);
        g.add(new ChannelMap(this), 8, 7, 8, 3);
        g.add(new DrumPads(this), 16, 1, 8, 9);
        Keys k = new Keys(this, M);
        k.base = 48;
        k.octaves = 2;
        g.add(k, 0, 10, 24, 6);
    }

    /** the channel legend, lighting as notes go out */
    class ChannelMap extends TView {
        ChannelMap(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = w / 5, ch = h / 2;
            for (int i = 0; i < 10; i++) {
                float x = (i % 5) * cw, y = (i / 5) * ch;
                float fl = st[30 + i];
                pFill.setColor(fl > 0.05f ? Theme.alpha(f.ink, Math.min(1, fl)) : f.tint);
                c.drawRect(x + 2, y + 2, x + cw - 2, y + ch - 2, pFill);
                pValue.setColor(fl > 0.5f ? f.ground : f.ink);
                centerText(c, i + "", x + cw / 2, y + ch * 0.35f, pValue);
                pLabel.setColor(fl > 0.5f ? f.ground : f.dim);
                centerText(c, CHANNELS[i], x + cw / 2, y + ch * 0.72f, pLabel);
            }
            pValue.setColor(f.ink); pLabel.setColor(f.dim);
        }
    }

    /** 12 square drum pads (the - operator's numbers 0-b) */
    class DrumPads extends TView {
        final String[] names = { "kick", "rim", "snare", "clap", "hat", "tom lo", "open hat", "tom mid", "cowbell", "tom hi", "shaker", "zap" };
        int lit = -1;
        DrumPads(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = w / 3, ch = h / 4;
            for (int i = 0; i < 12; i++) {
                float x = (i % 3) * cw, y = (i / 3) * ch;
                pFill.setColor(i == lit ? f.ink : f.tint2);
                c.drawRect(x + 3, y + 3, x + cw - 3, y + ch - 3, pFill);
                pValue.setColor(i == lit ? f.ground : f.ink);
                centerText(c, names[i], x + cw / 2, y + ch / 2 - Theme.px(6), pValue);
                pLabel.setColor(i == lit ? f.ground : f.dim);
                centerText(c, "-" + Integer.toString(i, 36), x + cw / 2, y + ch / 2 + Theme.px(12), pLabel);
            }
            pValue.setColor(f.ink); pLabel.setColor(f.dim);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) {
                int i = e.getActionIndex();
                int col = (int) (e.getX(i) / (getWidth() / 3f)), row = (int) (e.getY(i) / (getHeight() / 4f));
                int k = Math.max(0, Math.min(11, row * 3 + col));
                lit = k;
                Native.event(M, Native.EV_CMD, CMD_AUDITION, 0, 0, 6, 36 + k, 0.4f + 0.6f * Math.min(1, e.getSize(i) * 3), 0);
                invalidate();
            }
            if (a == MotionEvent.ACTION_UP) { lit = -1; invalidate(); }
            return true;
        }
    }

    // ------------------------------------------------------------------------------------ farkmell page
    void buildFark(Grid g) {
        final String[] heads = { "", "mode", "every", "warp", "channel", "note", "vel", "chance", "" };
        final int[] cols = { 0, 1, 5, 9, 11, 14, 17, 19, 22 };
        final int[] spans = { 1, 4, 4, 2, 3, 3, 2, 3, 2 };
        for (int k = 0; k < heads.length; k++) {
            final String h = heads[k];
            if (h.length() == 0) continue;
            g.add(new TView(this) { @Override protected void onDraw(Canvas c) { leftText(c, h, Theme.px(2), getHeight() * 0.6f, pLabel); } }, cols[k], 1, spans[k], 1);
        }
        for (int l = 0; l < 8; l++) {
            String p = "l" + (l + 1) + "_";
            int r = 2 + l;
            g.add(new LaneFire(this, l), 0, r, 1, 1);
            Seg m = new Seg(this, P(p + "mode"), "off", "grid", "table");
            m.title = null;
            m.accent = Theme.WHITE;
            g.add(m, 1, r, 4, 1);
            String[] fs = { "a", "warp", "ch", "note", "vel", "prob" };
            for (int k = 0; k < fs.length; k++) {
                Fader fd = new Fader(this, P(p + fs[k]));
                fd.labelOverride = "";
                g.add(fd, cols[k + 2], r, spans[k + 2], 1);
            }
            g.add(Btn.toggle(this, P(p + "grid"), "bang"), 22, r, 2, 1);
        }
        g.add(new TableView(this), 0, 10, 16, 3);
        g.add(Btn.toggle(this, P("fk_on"), "farkmell on"), 16, 10, 8, 1);
        g.add(new Fader(this, P("fk_div")), 16, 11, 8, 1);
        g.add(new Fader(this, P("fk_stumble")), 16, 12, 8, 1);
        g.add(new ChannelMap(this), 0, 13, 16, 3);
        TView note = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                String[] t = { "grid: fires every A x warp steps", "table: the 16 steps name a lane", "chance: skips at random",
                               "stumble: each hit a little late", "bang: lane n bangs row n-1" };
                for (int i = 0; i < t.length; i++) c.drawText(t[i], 0, Theme.px(16) + i * Theme.px(18), pLabel);
            }
        };
        g.add(note, 16, 13, 8, 3);
    }

    /** a lane's square: flashes when it fires, tap to fire it by hand */
    class LaneFire extends TView {
        final int lane;
        LaneFire(Context c, int l) { super(c); lane = l; }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), fl = st[10 + lane];
            pFill.setColor(fl > 0.05f ? Theme.alpha(f.ink, 0.3f + 0.7f * fl) : f.tint2);
            c.drawRect(2, 2, w - 2, h - 2, pFill);
            pValue.setColor(fl > 0.5f ? f.ground : f.ink);
            centerText(c, String.valueOf(lane + 1), w / 2, h / 2, pValue);
            pValue.setColor(f.ink);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) Native.cmd(M, CMD_FIRE, lane);
            return true;
        }
    }

    /** the 16-step repeat table: tap a step to cycle which lane it fires, drag up/down to set it */
    class TableView extends TView {
        float downY; int downStep = -1; float downVal;
        TableView(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = w / 16;
            int step = (int) (st[20] % 16);
            c.drawText("table · each step names the lane it fires (0 = rest)", 0, Theme.px(12), pLabel);
            float top = Theme.px(18);
            for (int s = 0; s < 16; s++) {
                int v = Math.round(Native.getParam(M, Param.of(M, "t" + (s + 1)).index));
                float x = s * cw;
                boolean now = s == step && Native.getParam(M, Param.of(M, "fk_on").index) > 0.5f;
                pFill.setColor(now ? f.ink : (v > 0 ? f.tint2 : f.tint));
                c.drawRect(x + 2, top, x + cw - 2, h - 2, pFill);
                if (v > 0) {
                    float bh = (h - top - 4) * v / 8f;
                    pFill.setColor(now ? f.edge : accent);
                    c.drawRect(x + 2, h - 2 - bh, x + cw - 2, h - 2, pFill);
                }
                pValue.setColor(now ? f.ground : f.ink);
                centerText(c, v == 0 ? "·" : String.valueOf(v), x + cw / 2, top + Theme.px(14), pValue);
            }
            pValue.setColor(f.ink);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float cw = getWidth() / 16f;
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    downStep = Math.max(0, Math.min(15, (int) (e.getX() / cw)));
                    downY = e.getY();
                    downVal = Param.of(M, "t" + (downStep + 1)).get();
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (downStep >= 0 && Math.abs(e.getY() - downY) > Theme.px(10)) {
                        Param.of(M, "t" + (downStep + 1)).set(Math.max(0, Math.min(8, Math.round(downVal + (downY - e.getY()) / Theme.px(14)))));
                        downY = -1e9f;
                    }
                    if (downY < -1e8f) {
                        float v = (getHeight() - e.getY()) / (getHeight() - Theme.px(18)) * 8f;
                        Param.of(M, "t" + (downStep + 1)).set(Math.max(0, Math.min(8, Math.round(v))));
                    }
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                    if (downStep >= 0 && downY > -1e8f) {
                        Param p = Param.of(M, "t" + (downStep + 1));
                        p.set((Math.round(p.get()) + 1) % 9);
                    }
                    downStep = -1;
                    invalidate();
                    return true;
            }
            return true;
        }
    }

    // ------------------------------------------------------------------------------------ help
    @Override public String[] help() {
        if (page == 2) return new String[] {
            "farkmell — 8 lanes of generative hits, running beside the grid",
            "mode — off · grid (fires every 'every' x 'warp' steps) · table (fires when the table names it)",
            "channel / note — where the hit goes: 6 = built-in drums, 7 = synth, 0-5 / 8-9 = the apps",
            "chance — the odds a hit plays · stumble — every hit a little late, at random",
            "bang — the lane also bangs the grid at the left edge of its row (lane 1 = row 0)",
            "table — tap a step to cycle its lane, drag up/down to set it",
            "the lane squares — flash when they fire; tap one to fire it now",
        };
        if (page == 1) return new String[] {
            "the built-in sound — so a grid plays even with no other app open",
            "pads — the drums (the grid's - operator: -0 kick … -b zap; channel 6 notes C..B)",
            "keys — play the synth (channel 7) · wave, cutoff, decay shape it",
            "off apps → synth — a note sent to an app that is switched off plays here instead",
            "the channel squares light up as notes go out",
        };
        return new String[] {
            "tap a cell — the cursor · drag — select · two fingers — pan · pinch — zoom",
            "glyph keys — type at the cursor (it moves right) · ⌫ erases · arrows move",
            "ABC / abc — uppercase operators run every frame; lowercase wait for a bang (*)",
            "notes — : channel octave note velocity length   e.g.  :74C  plays C4 on the synth",
            "channels — 0 partials 1 tantri 2 oneiro 3 obliq 4 cassetter 5 grainfield 6 drums 7 synth",
            "! — set an app's parameter  (!<channel><param 0-z><value 0-z>)",
            "$bpm:120 anywhere sets the tempo · - followed by 0-b hits a drum",
            "D clock-divides into bangs, R random, T track, U euclid, ~ burst, ^ chance, @ shaped run",
            "patches — examples to start from, and your own grids (Tafel/Grids)",
        };
    }

    // ------------------------------------------------------------------------------------ the grid view
    static final String[] OPS = { "add", "subtract", "clock", "delay", "east", "if", "generator", "halt", "increment", "jumper",
        "konkat", "less", "multiply", "north", "read", "push", "query", "random", "south", "track", "uclid", "variable",
        "west", "write", "jymper", "lerp" };

    static String opName(char g) {
        if (g >= 'a' && g <= 'z') return OPS[g - 'a'];
        if (g >= 'A' && g <= 'Z') return OPS[g - 'A'];
        switch (g) {
            case '*': return "bang"; case '#': return "comment"; case '$': return "command"; case ':': return "note";
            case '%': return "mono note"; case '!': return "app param"; case '?': return "bend"; case '(': return "just note";
            case ')': return "scale note"; case '+': return "scale define"; case '@': return "shaped run"; case '^': return "chance";
            case '&': return "phase"; case '~': return "burst"; case '|': return "mute"; case '-': return "drum"; case '`': return "loadbang";
            case '.': return "empty";
        }
        return "";
    }

    class GridView extends TView {
        static final int GW = 64, GH = 32;
        final float[] cells = new float[GW * GH], flags = new float[GW * GH];
        int version = -1;
        float cell = Theme.px(16), ox = 0, oy = 0;
        final Paint glyph = Theme.mono(0xFF000000, 13, true), glyphDim = Theme.mono(0xFF000000, 13, false), status;
        // gesture state
        int mode = 0; // 0 none 1 select 2 pan
        float lastMx, lastMy, lastDist, downX, downY;
        long downT;

        GridView(Context c) {
            super(c);
            status = Theme.mono(f.ink, 12, false);
            Native.readArray(M, 0, cells);
        }

        char at(int x, int y) { return (x >= 0 && x < GW && y >= 0 && y < GH) ? (char) cells[y * GW + x] : '.'; }
        void local(int x, int y, char c) { if (x >= 0 && x < GW && y >= 0 && y < GH) cells[y * GW + x] = c; invalidate(); }

        void poll() {
            int v = (int) st[3];
            if (v != version) {
                version = v;
                Native.readArray(M, 0, cells);
                Native.readArray(M, 1, flags);
                invalidate();
            }
        }

        float gridH() { return getHeight() - Theme.px(24); }

        void keepCursorVisible() {
            float x = curX * cell - ox, y = curY * cell - oy;
            if (x < 0) ox += x;
            if (x + cell > getWidth()) ox += x + cell - getWidth();
            if (y < 0) oy += y;
            if (y + cell > gridH()) oy += y + cell - gridH();
            clampPan();
            invalidate();
        }

        void clampPan() {
            ox = Math.max(0, Math.min(Math.max(0, GW * cell - getWidth()), ox));
            oy = Math.max(0, Math.min(Math.max(0, GH * cell - gridH()), oy));
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), gh = gridH();
            zone(c, 0, 0, w, gh, false);
            c.save();
            c.clipRect(0, 0, w, gh);
            glyph.setTextSize(cell * 0.78f);
            glyphDim.setTextSize(cell * 0.78f);
            int x0 = (int) (ox / cell), y0 = (int) (oy / cell);
            int x1 = Math.min(GW - 1, (int) ((ox + w) / cell)), y1 = Math.min(GH - 1, (int) ((oy + gh) / cell));
            int sx0 = Math.min(selX0, selX1), sx1 = Math.max(selX0, selX1), sy0 = Math.min(selY0, selY1), sy1 = Math.max(selY0, selY1);
            float base = (cell - (glyph.ascent() + glyph.descent())) / 2;
            float cw = glyph.measureText("0");
            for (int y = y0; y <= y1; y++) {
                for (int x = x0; x <= x1; x++) {
                    char ch = (char) cells[y * GW + x];
                    int fl = (int) flags[y * GW + x];
                    float px = x * cell - ox, py = y * cell - oy;
                    boolean sel = selX0 >= 0 && x >= sx0 && x <= sx1 && y >= sy0 && y <= sy1;
                    if (sel) { pFill.setColor(Theme.alpha(f.ink, 0.22f)); c.drawRect(px, py, px + cell, py + cell, pFill); }
                    if (ch == '*') { pFill.setColor(f.edge); c.drawRect(px + 1, py + 1, px + cell - 1, py + cell - 1, pFill); }
                    else if ((fl & 2) != 0) { pFill.setColor(Theme.alpha(f.edge, 0.85f)); c.drawRect(px + 1, py + 1, px + cell - 1, py + cell - 1, pFill); }
                    else if ((fl & 1) != 0 && ch != '.') { pFill.setColor(Theme.mix(f.ground, 0xFFFFFFFF, 0.5f)); c.drawRect(px + 1, py + 1, px + cell - 1, py + cell - 1, pFill); }
                    if (ch == '.') {
                        if ((x % 8 == 0) && (y % 8 == 0)) { glyphDim.setColor(f.rule35); c.drawText("+", px + (cell - cw) / 2, py + base, glyphDim); }
                        else { pFill.setColor(f.rule15); c.drawRect(px + cell / 2 - 1, py + cell / 2 - 1, px + cell / 2 + 1, py + cell / 2 + 1, pFill); }
                        continue;
                    }
                    boolean op = (ch >= 'A' && ch <= 'Z') || "*#$:%!?()+@^&~|-`".indexOf(ch) >= 0;
                    boolean lowerOp = ch >= 'a' && ch <= 'z' && (fl & 1) == 0;
                    Paint p = op || lowerOp ? glyph : glyphDim;
                    p.setColor(ch == '*' ? f.ink : (op ? f.ink : (lowerOp ? f.ink : f.dim)));
                    c.drawText(String.valueOf(ch), px + (cell - cw) / 2, py + base, p);
                }
            }
            // cursor
            float cx = curX * cell - ox, cy = curY * cell - oy;
            pLine.setColor(f.ink);
            pLine.setStrokeWidth(Theme.px(2));
            c.drawRect(cx + 1, cy + 1, cx + cell - 1, cy + cell - 1, pLine);
            pLine.setStrokeWidth(Theme.px(1));
            c.restore();
            // status line
            pFill.setColor(f.rule25);
            c.drawRect(0, gh, w, gh + 1, pFill);
            char g = at(curX, curY);
            String s = String.format("%02d,%02d  %s  %s", curX, curY, g == '.' ? "·" : String.valueOf(g), opName(g));
            if (selX0 >= 0) s += String.format("   sel %dx%d", Math.abs(selX1 - selX0) + 1, Math.abs(selY1 - selY0) + 1);
            leftText(c, s, Theme.px(2), gh + Theme.px(13), status);
            rightText(c, "frame " + (int) st[0] + "   " + Math.round(Native.getParam(Native.MASTER, Native.MP_BPM)) + " bpm   notes " + (int) st[21], w - Theme.px(2), gh + Theme.px(13), status);
        }

        int cellX(float x) { return Math.max(0, Math.min(GW - 1, (int) ((x + ox) / cell))); }
        int cellY(float y) { return Math.max(0, Math.min(GH - 1, (int) ((y + oy) / cell))); }

        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            switch (a) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    mode = 1;
                    downX = e.getX(); downY = e.getY(); downT = e.getEventTime();
                    if (e.getY() < gridH()) {
                        curX = cellX(e.getX()); curY = cellY(e.getY());
                        selX0 = selX1 = curX; selY0 = selY1 = curY;
                    }
                    invalidate();
                    return true;
                case MotionEvent.ACTION_POINTER_DOWN:
                    if (e.getPointerCount() == 2) {
                        mode = 2;
                        selX0 = -1;
                        lastMx = (e.getX(0) + e.getX(1)) / 2; lastMy = (e.getY(0) + e.getY(1)) / 2;
                        lastDist = dist(e);
                    }
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (mode == 1) {
                        selX1 = cellX(e.getX()); selY1 = cellY(Math.min(e.getY(), gridH() - 1));
                        // dragging near the edges scrolls
                        if (e.getX() > getWidth() - cell) ox += cell * 0.3f;
                        if (e.getX() < cell) ox -= cell * 0.3f;
                        if (e.getY() > gridH() - cell) oy += cell * 0.3f;
                        if (e.getY() < cell) oy -= cell * 0.3f;
                        clampPan();
                    } else if (mode == 2 && e.getPointerCount() >= 2) {
                        float mx = (e.getX(0) + e.getX(1)) / 2, my = (e.getY(0) + e.getY(1)) / 2, d = dist(e);
                        float z = d / Math.max(1, lastDist);
                        float nc = Math.max(Theme.px(10), Math.min(Theme.px(40), cell * z));
                        // zoom around the fingers' midpoint
                        ox = (ox + mx) * nc / cell - mx;
                        oy = (oy + my) * nc / cell - my;
                        cell = nc;
                        ox -= mx - lastMx; oy -= my - lastMy;
                        lastMx = mx; lastMy = my; lastDist = d;
                        clampPan();
                    }
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    if (mode == 1 && selX0 == selX1 && selY0 == selY1) selX0 = -1; // a tap: just the cursor
                    mode = 0;
                    invalidate();
                    return true;
            }
            return true;
        }

        float dist(MotionEvent e) { float dx = e.getX(0) - e.getX(1), dy = e.getY(0) - e.getY(1); return (float) Math.sqrt(dx * dx + dy * dy); }
    }

    // ------------------------------------------------------------------------------------ glyph keyboard
    class GlyphKeys extends TView {
        final String[][] rows;
        int down = -1, downRow = -1;
        final Paint big = Theme.mono(f.ink, 20, true), small = Theme.mono(f.dim, 10, false);

        GlyphKeys(Context c) {
            super(c);
            String L1 = lower ? "abcdefghijklm" : "ABCDEFGHIJKLM", L2 = lower ? "nopqrstuvwxyz" : "NOPQRSTUVWXYZ";
            rows = new String[][] {
                split("1234567890.*"),
                split(L1),
                split(L2),
                split(":%!?()+@^&~|"),
                new String[] { "#", "$", "-", "`", "=", ";", "←", "↑", "↓", "→", "⌫", "⌫⌫" },
            };
        }
        String[] split(String s) { String[] r = new String[s.length()]; for (int i = 0; i < r.length; i++) r[i] = String.valueOf(s.charAt(i)); return r; }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), rh = h / rows.length;
            for (int r = 0; r < rows.length; r++) {
                float kw = w / rows[r].length;
                for (int k = 0; k < rows[r].length; k++) {
                    float x = k * kw, y = r * rh;
                    boolean on = r == downRow && k == down;
                    pFill.setColor(on ? f.ink : f.tint2);
                    c.drawRect(x + 2, y + 2, x + kw - 2, y + rh - 2, pFill);
                    String s = rows[r][k];
                    big.setColor(on ? f.ground : f.ink);
                    centerText(c, s, x + kw / 2, y + rh / 2 - (s.length() == 1 && Character.isLetter(s.charAt(0)) ? Theme.px(4) : 0), big);
                    if (s.length() == 1) {
                        String n = opName(s.charAt(0));
                        if (n.length() > 0 && Character.isLetter(s.charAt(0)) || "*:%!?()+@^&~|#$-`".indexOf(s) >= 0) {
                            small.setColor(on ? f.ground : f.dim);
                            centerText(c, fit(n, small, kw - 4), x + kw / 2, y + rh - Theme.px(8), small);
                        }
                    }
                }
            }
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) {
                int i = e.getActionIndex();
                float rh = getHeight() / (float) rows.length;
                int r = Math.max(0, Math.min(rows.length - 1, (int) (e.getY(i) / rh)));
                int k = Math.max(0, Math.min(rows[r].length - 1, (int) (e.getX(i) / (getWidth() / (float) rows[r].length))));
                downRow = r; down = k;
                press(rows[r][k]);
                invalidate();
            }
            if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) { down = -1; downRow = -1; invalidate(); }
            return true;
        }

        void press(String s) {
            if (s.equals("←")) curX = Math.max(0, curX - 1);
            else if (s.equals("→")) curX = Math.min(GridView.GW - 1, curX + 1);
            else if (s.equals("↑")) curY = Math.max(0, curY - 1);
            else if (s.equals("↓")) curY = Math.min(GridView.GH - 1, curY + 1);
            else if (s.equals("⌫")) erase();
            else if (s.equals("⌫⌫")) { // clear the whole row from the cursor
                for (int x = curX; x < GridView.GW; x++) { set(x, curY, '.'); if (gridView != null) gridView.local(x, curY, '.'); }
            }
            else type(s.charAt(0));
            if (gridView != null) { gridView.keepCursorVisible(); gridView.invalidate(); }
        }
    }
}
