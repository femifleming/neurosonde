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
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import com.femi.tafel.ui.Wave;
import com.femi.tafel.ui.XYPad;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.Arrays;

/**
 * cv6 convosolution: two rooms (a and b) the Tap is put inside, a crossfade between them, where you
 * stand, freeze; each room's response shaped (start, attack, length, pitch, predelay, high-pass, width,
 * damping, reverse); three LFOs through an 3 x 11 matrix of pins. After ~/convosolution (ECR+).
 */
public class ConvoActivity extends BaseActivity {
    static final String[] ROOMS = { "bottle dungeon", "tennis court", "mausoleum", "lady chapel", "railway tunnel", "reactor hall",
        "warehouse", "york minster", "small room", "plate", "hall", "vast", "spring", "gated", "bloom", "metal", "yours" };
    static final String[] BUNDLED = { "bottledungeon", "falkland_palace", "hamilton_mausoleum", "lady_chapel", "middle_tunnel",
        "r1_omni", "terrys_warehouse", "york_minster" };
    static final String[] SHAPES = { "sine", "tri", "saw", "sqr", "rnd", "drift", "lorenz", "rössl", "boids" };
    static final String[] DESTS = { "start", "width", "pitch", "a↔b", "predelay", "hpf", "wet", "dry", "attack", "length", "input" };
    static final String[] DEST_KEYS = { "pos", "width", "pitch", "xfade", "predelay", "hpf", "wet", "dry", "attack", "release", "inlvl" };

    int edit; // 0 = a, 1 = b

    @Override public int mod() { return Native.CONVO; }
    @Override public String title() { return "convosolution"; }
    @Override public String[] pages() { return new String[] { "rooms", "shape", "motion", "library" }; }

    @Override protected void onCreate(android.os.Bundle b) {
        super.onCreate(b);
        ensureRoutes(this, mod());
        copyBundled();
        reloadUser(0);
        reloadUser(1);
    }

    /** A session saved before this app existed restores its routes as 0 (Tap -> app, app -> master).
     *  Opening the screen with both cut means nothing could be heard: give it its default routes back. */
    static void ensureRoutes(BaseActivity a, int m) {
        if (Native.getRoute(Native.TAP, m) < 0.001f && Native.getRoute(m, Native.MASTER) < 0.001f) {
            Native.route(Native.TAP, m, 1f);
            Native.route(m, Native.MASTER, 1f);
        }
    }

    String px(int slot) { return slot == 0 ? "a_" : "b_"; }

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 12, 1);
        Seg slot = new Seg(this, null, new String[] { "edit a", "edit b" }, new Seg.Pick() { public void pick(int i) { edit = i; rebuild(); } });
        slot.index = edit;
        if (page == 0 || page == 3) g.add(slot, 13, 0, 6, 1);
        Btn frz = Btn.toggle(this, P("freeze"), "freeze");
        g.add(frz, 19, 0, 5, 1);
        switch (page) {
            case 0: buildRooms(g); break;
            case 1: buildShape(g); break;
            case 2: buildMotion(g); break;
            default: buildLibrary(g); break;
        }
    }

    // ---------------------------------------------------------------- rooms
    void buildRooms(Grid g) {
        g.add(new RoomTiles(this), 0, 1, 14, 11);
        Wave w = responseWave(edit);
        g.add(w, 0, 12, 14, 4);
        XYPad xy = new XYPad(this, P("xfade"), P("dist"));
        g.add(xy, 14, 1, 10, 9);
        g.add(new Fader(this, P("wet")), 14, 10, 5, 1);
        g.add(new Fader(this, P("dry")), 19, 10, 5, 1);
        g.add(new Fader(this, P("tilt")), 14, 11, 5, 1);
        g.add(new Fader(this, P("inlvl")), 19, 11, 5, 1);
        g.add(new Seg(this, P("quality"), "1.5 s", "3 s", "6 s"), 14, 12, 10, 2);
        g.add(new Levels(this), 14, 14, 10, 2);
    }

    Wave responseWave(final int slot) {
        final Wave w = new Wave(this, mod(), 10 + slot, slot);
        w.hint = "building the response…";
        final Param pos = P(px(slot) + "pos");
        final float[] start = new float[2];
        w.hook = new Surface.TouchHook() { public boolean touch(int action, int pid, float x, float y, float p) {
            // drag sideways along the response to move where it starts
            if (pid != 0) return true;
            if (action == Native.T_DOWN) { start[0] = x; start[1] = pos.get(); }
            else if (action == Native.T_MOVE) pos.set(Math.max(0, Math.min(1, start[1] + (x - start[0]) * 0.6f)));
            return true;
        } };
        w.painter = new Surface.Painter() { public void paint(Surface s, Canvas c, float W, float H) {
            Paint t = Theme.mono(w.f.ink, 12, true);
            String room = ROOMS[Math.max(0, Math.min(ROOMS.length - 1, Math.round(P(px(slot) + "room").get())))];
            String label = (slot == 0 ? "a · " : "b · ") + room + String.format("  %.2f s", st[5 + slot]);
            Paint bg = Theme.fill(w.f.ground);
            c.drawRect(0, 0, t.measureText(label) + Theme.px(16), Theme.px(24), bg);
            c.drawText(label, Theme.px(8), Theme.px(16), t);
            if (st[7 + slot] > 0.5f) { c.drawRect(W - Theme.px(96), 0, W, Theme.px(24), bg); c.drawText("rebuilding", W - Theme.px(90), Theme.px(16), t); }
        } };
        return w;
    }

    class RoomTiles extends TView {
        final Paint name = Theme.mono(f.ink, 13, true), small = Theme.mono(f.dim, 11, false);
        final int cols = 6, rows = 3;
        int down = -1;
        RoomTiles(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        int at(float x, float y) {
            int cx = (int) (x / (getWidth() / (float) cols)), cy = (int) (y / (getHeight() / (float) rows));
            int i = cy * cols + cx;
            return cx >= 0 && cx < cols && cy >= 0 && cy < rows && i < ROOMS.length + 1 ? i : -1;
        }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth() / (float) cols, h = getHeight() / (float) rows, gap = Theme.px(4);
            int ra = Math.round(P("a_room").get()), rb = Math.round(P("b_room").get());
            for (int i = 0; i <= ROOMS.length; i++) {
                float l = (i % cols) * w + gap / 2, t = (i / cols) * h + gap / 2, r = l + w - gap, b = t + h - gap;
                boolean mine = i == (edit == 0 ? ra : rb);
                if (i == ROOMS.length) {
                    skewLine(c, l, t, r, b, 0, f.ink, 1.2f);
                    centerText(c, "load a file…", (l + r) / 2, (t + b) / 2, name);
                    continue;
                }
                if (mine) { pFill.setColor(f.ink); c.drawRect(l, t, r, b, pFill); }
                else zone(c, l, t, r, b, i == down);
                name.setColor(mine ? f.ground : f.ink);
                String n = ROOMS[i];
                String[] words = n.split(" ");
                if (words.length > 1 && name.measureText(n) > r - l - Theme.px(12)) {
                    leftText(c, words[0], l + Theme.px(8), t + Theme.px(22), name);
                    leftText(c, n.substring(words[0].length() + 1), l + Theme.px(8), t + Theme.px(40), name);
                } else leftText(c, fit(n, name, r - l - Theme.px(12)), l + Theme.px(8), t + Theme.px(22), name);
                small.setColor(mine ? Theme.alpha(f.ground, 0.8f) : f.dim);
                leftText(c, i < 8 ? "recorded" : (i < 16 ? "made" : "yours"), l + Theme.px(8), b - Theme.px(12), small);
                // which slot sits here: small squares a / b
                float sq = Theme.px(18);
                if (i == ra) { pFill.setColor(mine ? f.ground : f.ink); c.drawRect(r - 2 * sq - Theme.px(10), b - sq - Theme.px(6), r - sq - Theme.px(10), b - Theme.px(6), pFill);
                    small.setColor(mine ? f.ink : f.ground); centerText(c, "a", r - 1.5f * sq - Theme.px(10), b - sq / 2 - Theme.px(6), small); }
                if (i == rb) { pFill.setColor(mine ? f.ground : f.ink); c.drawRect(r - sq - Theme.px(6), b - sq - Theme.px(6), r - Theme.px(6), b - Theme.px(6), pFill);
                    small.setColor(mine ? f.ink : f.ground); centerText(c, "b", r - sq / 2 - Theme.px(6), b - sq / 2 - Theme.px(6), small); }
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int i = at(e.getX(), e.getY());
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: down = i; invalidate(); return true;
                case MotionEvent.ACTION_UP:
                    if (i >= 0 && i == down) {
                        if (i == ROOMS.length) loadFile(edit);
                        else if (i == 16) { if (!TafelApp.prefs.contains("convoUser" + edit)) loadFile(edit); else { P(px(edit) + "room").set(16); reloadUser(edit); } }
                        else P(px(edit) + "room").set(i);
                    }
                    down = -1; invalidate(); return true;
                case MotionEvent.ACTION_CANCEL: down = -1; invalidate(); return true;
            }
            return true;
        }
    }

    class Levels extends TView {
        Levels(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            String[] lab = { "in", "wet", "freeze" };
            float[] v = { st[13], st[14], st[12] };
            for (int i = 0; i < 3; i++) {
                float y = h * (i + 0.5f) / 3f;
                leftText(c, lab[i], 0, y, pLabel);
                float l = Theme.px(64), r = w;
                pFill.setColor(f.rule35);
                c.drawRect(l, y - 0.5f, r, y + 0.5f, pFill);
                float n = Math.min(1f, v[i]);
                if (n > 0.002f) { pFill.setColor(accent); c.drawRect(l, y - Theme.px(4), l + (r - l) * n, y + Theme.px(4), pFill); }
            }
        }
    }

    // ---------------------------------------------------------------- shape
    void buildShape(Grid g) {
        for (int s = 0; s < 2; s++) {
            int c0 = s * 12;
            g.add(responseWave(s), c0, 1, 11, 4);
            String p = px(s);
            String[] keys = { "pos", "attack", "release", "pitch", "predelay", "hpf", "width", "damp" };
            for (int k = 0; k < keys.length; k++) g.add(new Fader(this, P(p + keys[k])), c0, 5 + k, 11, 1);
            g.add(Btn.toggle(this, P(p + "reverse"), "reverse"), c0, 13, 5, 2);
            final int slot = s;
            Btn reset = Btn.action(this, "reset shape", new Runnable() { public void run() {
                String q = px(slot);
                for (String k : new String[] { "pos", "attack", "release", "pitch", "predelay", "hpf", "width", "damp", "reverse" }) P(q + k).reset();
            } });
            g.add(reset, c0 + 6, 13, 5, 2);
        }
    }

    // ---------------------------------------------------------------- motion
    void buildMotion(Grid g) {
        for (int l = 0; l < 3; l++) {
            Seg sh = new Seg(this, P("l" + (l + 1) + "shape"), SHAPES);
            g.add(sh, 0, 1 + l * 2, 15, 2);
            Fader rate = new Fader(this, P("l" + (l + 1) + "rate"));
            rate.labelOverride = "rate";
            g.add(rate, 15, 1 + l * 2, 5, 2);
            g.add(new LfoScope(this, l), 20, 1 + l * 2, 4, 2);
        }
        g.add(new Matrix(this), 0, 7, 24, 9);
    }

    class LfoScope extends TView {
        final int l;
        final float[] hist = new float[48];
        int pos;
        LfoScope(Context c, int l) { super(c); this.l = l; }
        @Override public boolean tick() { hist[pos] = st[l]; pos = (pos + 1) % hist.length; return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            float bw = w / hist.length;
            for (int i = 0; i < hist.length; i++) {
                float v = hist[(pos + i) % hist.length];
                float y0 = h / 2, y1 = h / 2 - v * h * 0.42f;
                pFill.setColor(i == hist.length - 1 ? f.ink : accent);
                c.drawRect(i * bw, Math.min(y0, y1), (i + 1) * bw - 1, Math.max(y0, y1) + 1, pFill);
            }
            leftText(c, "lfo " + (l + 1), Theme.px(4), Theme.px(10), pLabel);
        }
    }

    /** the modulation matrix: 3 lfos x 11 destinations, square pins; drag up/down = -100..+100 %, double-tap = 0 */
    class Matrix extends TView {
        final Paint lab = Theme.mono(f.ink, 12, true), val = Theme.mono(f.ink, 11, false);
        int dl = -1, dd = -1;
        float startY, startV;
        long lastTap;
        Matrix(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float left() { return Theme.px(64); }
        float top() { return Theme.px(26); }
        float cw() { return (getWidth() - left()) / DESTS.length; }
        float ch() { return (getHeight() - top()) / 3f; }
        Param pin(int l, int d) { return P("l" + (l + 1) + "_" + DEST_KEYS[d]); }
        @Override protected void onDraw(Canvas c) {
            float cw = cw(), ch = ch();
            for (int d = 0; d < DESTS.length; d++) centerText(c, DESTS[d], left() + d * cw + cw / 2, Theme.px(12), lab);
            for (int l = 0; l < 3; l++) {
                leftText(c, "lfo " + (l + 1), 0, top() + l * ch + ch / 2, lab);
                for (int d = 0; d < DESTS.length; d++) {
                    float x0 = left() + d * cw + 3, y0 = top() + l * ch + 3, x1 = x0 + cw - 6, y1 = y0 + ch - 6;
                    float v = pin(l, d).get();
                    zone(c, x0, y0, x1, y1, dl == l && dd == d);
                    float mid = (y0 + y1) / 2;
                    pFill.setColor(f.rule35);
                    c.drawRect(x0, mid, x1, mid + 1, pFill);
                    if (Math.abs(v) > 0.004f) {
                        pFill.setColor(accent);
                        float yv = mid - v * (y1 - y0) / 2;
                        c.drawRect(x0 + Theme.px(4), Math.min(mid, yv), x1 - Theme.px(4), Math.max(mid, yv), pFill);
                        pFill.setColor(f.edge);
                        c.drawRect(x0 + Theme.px(2), yv - Theme.px(1), x1 - Theme.px(2), yv + Theme.px(1), pFill);
                        centerText(c, Math.round(v * 100) + "", (x0 + x1) / 2, y1 - Theme.px(10), val);
                    }
                }
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float x = e.getX(), y = e.getY();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: {
                    getParent().requestDisallowInterceptTouchEvent(true);
                    int d = (int) ((x - left()) / cw()), l = (int) ((y - top()) / ch());
                    if (x < left() || y < top() || d >= DESTS.length || l >= 3) { dl = -1; return true; }
                    if (e.getEventTime() - lastTap < 280 && dl == l && dd == d) { pin(l, d).set(0); lastTap = 0; invalidate(); return true; }
                    lastTap = e.getEventTime();
                    dl = l; dd = d; startY = y; startV = pin(l, d).get();
                    invalidate();
                    return true;
                }
                case MotionEvent.ACTION_MOVE:
                    if (dl >= 0) { pin(dl, dd).set(Math.max(-1, Math.min(1, startV + (startY - y) / (ch() * 0.9f)))); invalidate(); }
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    invalidate();
                    return true;
            }
            return true;
        }
    }

    // ---------------------------------------------------------------- library
    void buildLibrary(Grid g) {
        final String[] grabs = { "2", "5", "10" };
        for (int i = 0; i < 3; i++) {
            final float sec = Float.parseFloat(grabs[i]);
            Btn b = Btn.action(this, "grab last " + grabs[i] + " s of the tap", new Runnable() { public void run() {
                if (Native.tapGrab(mod(), edit, sec)) toast("room " + (edit == 0 ? "a" : "b") + " ← the tap's last " + (int) sec + " s");
                TafelApp.prefs.edit().remove("convoUser" + edit).apply();
            } });
            b.sub = "becomes room " + (edit == 0 ? "a" : "b");
            g.add(b, i * 8, 1, 8, 3);
        }
        Btn file = Btn.action(this, "load a response file", new Runnable() { public void run() { loadFile(edit); } });
        file.sub = "Tafel/IRs, Sounds, Music, Download";
        g.add(file, 0, 4, 12, 3);
        Btn swap = Btn.action(this, "swap a and b", new Runnable() { public void run() {
            for (String k : new String[] { "room", "pos", "attack", "release", "pitch", "predelay", "hpf", "width", "damp", "reverse" }) {
                Param a = P("a_" + k), b = P("b_" + k);
                float t = a.get(); a.set(b.get()); b.set(t);
            }
        } });
        g.add(swap, 12, 4, 12, 3);
        g.add(new Credits(this), 0, 7, 24, 9);
    }

    class Credits extends TView {
        final Paint h1 = Theme.text(f.ink, 18, true), t = Theme.mono(f.dim, 12, false);
        Credits(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) {
            pFill.setColor(f.rule25);
            c.drawRect(0, 0, getWidth(), 1, pFill);
            float y = Theme.px(28);
            c.drawText("the recorded rooms", 0, y, h1);
            y += Theme.px(24);
            String[] lines = {
                "from the openair library (www.openairlib.net), audiolab, university of york — cc by 4.0",
                "bottle dungeon + tennis court (falkland palace), hamilton mausoleum, lady chapel (st albans),",
                "innocent railway tunnel, r1 nuclear reactor hall, terry's factory warehouse, york minster.",
                "changed: decoded to stereo, trimmed to 3 s with a fade, 44.1 khz 16-bit.",
                "full list: Tafel/IRs/convosolution/CREDITS.txt",
                "",
                "your own responses: put wav / mp3 / flac files in Tafel/IRs, or grab one from the tap above (clap, a balloon pop…)",
            };
            for (String s : lines) { c.drawText(s, 0, y, t); y += Theme.px(20); }
        }
    }

    void loadFile(final int slot) {
        final ArrayList<File> files = new ArrayList<File>();
        collect(TafelApp.irs, files, 0);
        for (File f : audioFiles()) if (!files.contains(f)) files.add(f);
        if (files.isEmpty()) { toast("no audio files in Tafel/IRs, Sounds, Music or Download"); return; }
        String[] names = new String[files.size()];
        String sd = android.os.Environment.getExternalStorageDirectory().getAbsolutePath() + "/";
        for (int i = 0; i < names.length; i++) names[i] = files.get(i).getAbsolutePath().replace(sd, "");
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("response for room " + (slot == 0 ? "a" : "b"))
            .setItems(names, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                final File f = files.get(w);
                toast("loading " + f.getName() + "…");
                TafelApp.prefs.edit().putString("convoUser" + slot, f.getAbsolutePath()).apply();
                Player.decodeToSample(f.getAbsolutePath(), f.getName(), mod(), slot, new Player.Done() { public void done(final boolean ok, final String msg) {
                    runOnUiThread(new Runnable() { public void run() { toast(ok ? "room " + (slot == 0 ? "a" : "b") + " ← " + f.getName() : "couldn't load: " + msg); } });
                } });
            } }).show();
    }

    static void collect(File d, ArrayList<File> out, int depth) {
        File[] l = d.listFiles();
        if (l == null || depth > 2) return;
        Arrays.sort(l);
        for (File f : l) {
            if (f.isDirectory()) { if (!f.getName().equals("convosolution")) collect(f, out, depth + 1); }
            else if (isAudio(f.getName())) out.add(f);
        }
    }

    /** a room loaded from a file comes back when the screen opens */
    void reloadUser(int slot) {
        if (Math.round(P(px(slot) + "room").get()) != 16) return;
        String path = TafelApp.prefs.getString("convoUser" + slot, null);
        if (path == null || !new File(path).exists()) return;
        Player.decodeToSample(path, new File(path).getName(), mod(), slot, null);
    }

    /** the eight recorded rooms are read by the engine from Tafel/IRs/convosolution (so it works without this screen) */
    void copyBundled() {
        new Thread(new Runnable() { public void run() {
            File dir = new File(TafelApp.irs, "convosolution");
            dir.mkdirs();
            try {
                for (String n : BUNDLED) copyAsset("irs/" + n + ".wav", new File(dir, n + ".wav"));
                copyAsset("irs/CREDITS.txt", new File(dir, "CREDITS.txt"));
            } catch (Exception ignored) {}
        } }).start();
    }

    void copyAsset(String asset, File dst) throws java.io.IOException {
        if (dst.exists() && dst.length() > 0) return;
        InputStream in = getAssets().open(asset);
        File tmp = new File(dst.getPath() + ".tmp");
        FileOutputStream out = new FileOutputStream(tmp);
        byte[] b = new byte[65536];
        int n;
        while ((n = in.read(b)) > 0) out.write(b, 0, n);
        out.close();
        in.close();
        tmp.renameTo(dst);
    }

    @Override public String[] help() {
        return new String[] {
            "the tap goes into two rooms, a and b; you hear them crossfaded",
            "rooms — tap a tile to put room a (or b, see edit a | b) there; 8 recorded spaces, 8 made ones, yours",
            "xy pad — left/right crossfades a ↔ b · up = further away (more room, less dry)",
            "freeze — holds what came in as a looping texture inside the rooms",
            "drag along a response — moves where it starts (start)",
            "shape — start, attack, length (gate), pitch ±2 oct, predelay, high-pass, width, damping, reverse",
            "motion — three lfos (sine … lorenz, rossler, boids); drag a pin up/down to send one to a control",
            "length (1.5 / 3 / 6 s) — longer rooms cost more of the tablet",
            "library — grab the tap's last seconds as a room (clap!), load your own response files",
            "faders — drag anywhere · double-tap resets · 2nd finger for fine",
        };
    }
}
