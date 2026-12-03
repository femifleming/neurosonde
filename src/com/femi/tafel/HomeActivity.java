package com.femi.tafel;

import android.content.Intent;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Meter;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import android.content.Context;

/**
 * Home (the tablet's launcher when Tafel is set as Home): a tile per app. Running apps glow and show
 * their level; long-press a running tile to stop it. Right column: master volume, the limiter, Tap, all-stop.
 */
public class HomeActivity extends BaseActivity {
    static final Object[][] APPS = {
        // id, name, what, activity class [, modules it also runs (int[]), its own module's name]
        // (a row with no activity is a module that belongs to another app's tile: patch bay / fx / system still list it)
        { Native.PARTIALS, "Partials", "draw a sound's harmonics", "com.femi.tafel.apps.PartialsActivity" },
        { Native.GRAINFIELD, "Grainfield", "grain clouds and drawn paths over a sound", "com.femi.tafel.apps.GrainActivity", new int[] { Native.SONDU } },
        { Native.TANTRI, "Tantri", "sitar · tabla · tanpura", "com.femi.tafel.apps.TantriActivity" },
        { Native.ONEIRO, "Oneirophone", "the ear plays the third tone", "com.femi.tafel.apps.OneiroActivity" },
        // no tile of its own: soundgrain is grainfield's second engine (the paths)
        { Native.SONDU, "Grainfield paths", "drawn paths (in grainfield)", null },
        { Native.OPENPROC, "openprocess", "loops you throw around", "com.femi.tafel.apps.OpenprocActivity" },
        { Native.CASSETTER, "Cassetter", "the tapes of kt1 · Cassetter", null },
        { Native.NEURO, "Neurosonde", "a map of timbres to roam", "com.femi.tafel.apps.NeuroActivity" },
        { Native.OBLIQ, "ObliqSound", "synth with a pin matrix", "com.femi.tafel.apps.ObliqActivity" },
        { Native.KIT, "kt1 · Cassetter", "drum machine onto 16 tapes", "com.femi.tafel.apps.KitCassetterActivity", new int[] { Native.CASSETTER }, "kt1" },
        { Native.SPREEK, "Spreekbuis", "a voice you play", "com.femi.tafel.apps.SpreekActivity" },
    };

    /** the engines a tile powers: its own module + any it plays together with (grainfield: clouds 2 + paths 5) */
    public static int[] engines(int id) {
        for (Object[] a : APPS) if ((Integer) a[0] == id) return modsOf(a);
        return new int[] { id };
    }

    /** the screen of an app (also an engine inside another app's tile: its tile), for Remote "open" */
    public static android.content.Intent appIntent(android.content.Context c, int id) {
        for (Object[] a : APPS) {
            boolean mine = (Integer) a[0] == id;
            if (!mine && a.length > 4 && a[4] instanceof int[]) for (int x : (int[]) a[4]) if (x == id) mine = true;
            if (mine && a[3] != null) return new android.content.Intent().setClassName(c, (String) a[3]);
        }
        return null;
    }

    /** lowercase name of a module id (an app's own module may have a shorter name than its tile: kt1) */
    public static String nameOf(int id) {
        if (id == Native.TAP) return "the tap";
        if (id == Native.MASTER) return "master";
        for (Object[] a : APPS) if ((Integer) a[0] == id) return ((String) (a.length > 5 ? a[5] : a[1])).toLowerCase(java.util.Locale.US);
        return "app " + id;
    }

    /** the modules a tile runs: its own + any it plays together with */
    static int[] modsOf(Object[] a) {
        int[] more = a.length > 4 && a[4] != null ? (int[]) a[4] : new int[0];
        int[] r = new int[more.length + 1];
        r[0] = (Integer) a[0];
        System.arraycopy(more, 0, r, 1, more.length);
        return r;
    }

    @Override public int mod() { return Native.MASTER; }
    @Override public int fieldIndex() { return Theme.F_HOME; }
    @Override public String title() { return "tafel"; }
    @Override public boolean hasPresets() { return false; }

    @Override protected void onCreate(android.os.Bundle b) {
        super.onCreate(b);
        Tap.startLinkServer();
        TestHooks.handle(this, getIntent());
    }

    /** test hooks for tests/stress.sh (see TestHooks) */
    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); TestHooks.handle(this, i); }

    @Override public void build(Grid g) {
        int k = 0;
        for (Object[] a : APPS) {
            if (a[3] == null) continue; // part of another app's tile
            g.add(new Tile(this, a, k), (k % 5) * 3, 1 + (k / 5) * 5, 3, 5);
            k++;
        }
        TView head = new TView(this) {
            @Override protected void onDraw(Canvas c) { leftText(c, "tap a strip to play · long-press a lit one to stop it", 0, getHeight() / 2f, pLabel); }
        };
        g.add(head, 0, 0, 16, 1);
        g.add(new Card(this), 17, 0, 7, 4);
        g.add(new TapTile(this), 17, 4, 7, 2);
        Fader vol = new Fader(this, Param.of(Native.MASTER, "volume"));
        vol.labelOverride = "master";
        g.add(vol, 17, 6, 7, 1);
        g.add(new LimiterTile(this), 17, 7, 7, 4);
        g.add(Btn.action(this, "recordings", new Runnable() { public void run() { openRecordings(); } }), 17, 11, 7, 1);
        Btn stop = Btn.action(this, "stop all", new Runnable() { public void run() {
            for (Object[] a : APPS) { int id = (Integer) a[0]; if (Native.exists(id)) Native.power(id, false); }
            Tap.stopAll();
        } });
        g.add(stop, 17, 12, 7, 1);
        g.add(Btn.action(this, "setup", new Runnable() { public void run() { startActivity(new Intent(HomeActivity.this, SetupActivity.class)); } }), 17, 13, 7, 1);
        Btn master = Btn.action(this, "master · limiter", new Runnable() { public void run() { startActivity(new Intent(HomeActivity.this, MasterActivity.class)); } });
        master.primary = true;
        g.add(master, 17, 14, 7, 2);
    }

    void openRecordings() { startActivity(new Intent(this, RecordingsActivity.class)); }

    @Override public String[] help() {
        return new String[] {
            "tap a strip — open the app (it starts playing and keeps playing when you leave)",
            "long-press a lit strip — stop that app",
            "tap chip — choose what feeds the apps: mac link, browser, radio, files",
            "master · limiter — glues and limits everything you hear (neurosonde's limiter, at the ceiling)",
            "● rec — record the master output to Tafel/Recordings",
            "bpm — tap it in time to set the tempo, drag sideways to fine-tune",
            "stop all — power off every app and the tap",
        };
    }

    @Override public void onBackPressed() { /* home stays */ }

    /** the kt1-style card: code, name, maker */
    class Card extends TView {
        final android.graphics.Paint big = Theme.text(f.ink, 30, true), mid = Theme.text(f.ink, 22, false);
        Card(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) {
            pFill.setColor(Theme.mix(f.ground, 0xFFFFFFFF, 0.12f));
            c.drawRect(0, 0, getWidth(), getHeight(), pFill);
            c.drawText("tf0", Theme.px(16), Theme.px(38), big);
            c.drawText("tafel", Theme.px(16), Theme.px(64), mid);
            c.drawText("add your sounds: " + Upload.address(), Theme.px(16), getHeight() - Theme.px(30), pLabel);
            c.drawText("kindle fire hd 7 · 44.1 khz", Theme.px(16), getHeight() - Theme.px(12), pLabel);
        }
    }

    /** an app: a folded strip in the app's own colour field, its code + name on it (snd sleeves) */
    class Tile extends TView {
        final int id, idx;
        final int[] mods; // every module this tile runs (kt1 · cassetter: two)
        final String name, what, cls;
        final Theme.Field af;
        boolean down, longDone;
        float lvl;
        final android.graphics.Paint tn, tc, tw;
        final Runnable longPress = new Runnable() { public void run() {
            if (down && anyOn()) {
                for (int m : mods) if (Native.exists(m)) Native.power(m, false);
                longDone = true; toast(name + " stopped"); invalidate();
            }
        } };
        boolean anyOn() { for (int m : mods) if (Native.exists(m) && Native.isOn(m)) return true; return false; }

        Tile(Context c, Object[] a, int idx) {
            super(c);
            this.idx = idx;
            id = (Integer) a[0]; name = lc((String) a[1]); what = lc((String) a[2]); cls = (String) a[3];
            mods = modsOf(a);
            af = Theme.FIELD[id];
            tn = Theme.text(af.ink, 17, true);
            tc = Theme.mono(af.dim, 12, false);
            tw = Theme.mono(f.ink, 11, false);
        }

        @Override public boolean tick() { return true; }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            boolean exists = Native.exists(id), on = exists && anyOn();
            float top = Theme.px(6), bot = h - Theme.px(30), sk = 0.22f;
            // the fold: a darker under-strip offset down-left, then the face
            float o = Theme.px(10);
            skewFill(c, 0, top + o, w - o, bot + o * 0.6f, sk, Theme.mix(af.ground, 0xFF000000, 0.18f));
            skewFill(c, o, top, w, bot, sk, down ? Theme.mix(af.ground, 0xFFFFFFFF, 0.2f) : af.ground);
            if (on) skewLine(c, o, top, w, bot, sk, 0xFFFFFFFF, 2.5f);
            float fx = o + (bot - top) * sk * 0.75f + Theme.px(4);
            c.drawText(Theme.CODE[id], fx, top + Theme.px(22), tc);
            tn.setColor(exists ? af.ink : af.dim);
            float room = w - fx - Theme.px(6);
            tn.setTextSize(Theme.px(17));
            while (tn.measureText(name) > room && tn.getTextSize() > Theme.px(11)) tn.setTextSize(tn.getTextSize() - Theme.px(0.5f));
            c.drawText(fit(name, tn, room), fx, top + Theme.px(48), tn);
            if (on) {
                float[] ms = HomeActivity.this.bar.ms;
                float pk = 0;
                for (int m : mods) pk = Math.max(pk, ms[Native.MS_MOD_PEAK + m]);
                lvl = Math.max(pk, lvl * 0.8f);
                float bw = (w - fx - Theme.px(30)) * Math.min(1, lvl);
                if (bw > 1) skewFill(c, fx, bot - Theme.px(20), fx + bw, bot - Theme.px(12), 0.55f, af.ink);
            }
            c.drawText(fit(what, tw, w - Theme.px(4)), Theme.px(2), h - Theme.px(10), tw);
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: down = true; longDone = false; postDelayed(longPress, 600); invalidate(); return true;
                case MotionEvent.ACTION_UP:
                    removeCallbacks(longPress);
                    if (down && !longDone) open();
                    down = false; invalidate(); return true;
                case MotionEvent.ACTION_CANCEL: removeCallbacks(longPress); down = false; invalidate(); return true;
            }
            return true;
        }

        void open() {
            try { startActivity(new Intent(HomeActivity.this, Class.forName(cls))); }
            catch (Throwable ex) { toast(name + " isn't in this build yet"); }
        }
    }

    class TapTile extends TView {
        final android.graphics.Paint tn = Theme.mono(f.ink, 14, true);
        TapTile(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            pFill.setColor(f.rule25);
            c.drawRect(0, 0, w, 1, pFill);
            c.drawText("tp0 · tap · " + lc(Tap.shortStatus()), 0, Theme.px(24), tn);
            c.drawText(fit(lc(Tap.status), pLabel, w), 0, Theme.px(44), pLabel);
            float lvl = Math.min(1, HomeActivity.this.bar.ms[Native.MS_TAP_PEAK]);
            pFill.setColor(f.rule35);
            c.drawRect(0, h - Theme.px(9), w, h - Theme.px(8), pFill);
            if (lvl > 0.002f) skewFill(c, 0, h - Theme.px(14), w * lvl, h - Theme.px(4), 0.55f, accent);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_UP) startActivity(new Intent(HomeActivity.this, TapActivity.class));
            return true;
        }
    }

    /** where Quell was: the master limiter (neurosonde's), its ceiling and a gain-reduction trace */
    class LimiterTile extends TView {
        final android.graphics.Paint tn = Theme.mono(f.ink, 14, true);
        final float[] hist = new float[48];
        int hp;
        LimiterTile(Context c) { super(c); }
        @Override public boolean tick() { hist[hp++ % hist.length] = HomeActivity.this.bar.ms[Native.MS_LIMIT_GR]; return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float[] ms = HomeActivity.this.bar.ms;
            pFill.setColor(f.rule25);
            c.drawRect(0, 0, w, 1, pFill);
            boolean on = Native.getParam(Native.MASTER, Native.MP_LIMIT_ON) > 0.5f, soft = Native.getParam(Native.MASTER, Native.MP_SOFT) > 0.5f;
            c.drawText("ms0 · limiter " + (on ? (soft ? "soft" : "clean") : "off"), 0, Theme.px(24), tn);
            c.drawText(String.format(java.util.Locale.US, "ceiling %.1f db · limit %.1f · glue %.1f", Native.getParam(Native.MASTER, Native.MP_CEILING), ms[Native.MS_LIMIT_GR], ms[Native.MS_GLUE_GR]), 0, Theme.px(44), pLabel);
            int n = hist.length;
            float bw = w / n, base = Theme.px(56), bot = h - Theme.px(4);
            for (int i = 0; i < n; i++) {
                float v = hist[(hp + i) % n];
                float r = Math.min(1, v / 12f);
                pFill.setColor(f.rule25);
                c.drawRect(i * bw + 1, base, (i + 1) * bw - 1, base + 1, pFill);
                if (r > 0.005f) { pFill.setColor(f.ink); c.drawRect(i * bw + 1, base, (i + 1) * bw - 1, base + (bot - base) * r, pFill); }
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_UP) startActivity(new Intent(HomeActivity.this, MasterActivity.class));
            return true;
        }
    }
}
