package com.femi.tafel.apps;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.os.Bundle;
import android.view.MotionEvent;
import android.widget.EditText;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.Player;
import com.femi.tafel.Presets;
import com.femi.tafel.TafelApp;
import com.femi.tafel.Tap;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Immersive;
import com.femi.tafel.ui.Keys;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import com.femi.tafel.ui.Wave;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.util.ArrayList;
import org.json.JSONObject;

/**
 * gf2 grainfield — one app, two engines on ONE sound: the EX-GF granulator + spectral freeze (module 2, "clouds":
 * every finger on the sound is a cloud of grains) and the stereo SoundGrain (module 5, "paths": you draw paths
 * over the sound and grains sound where their points walk). The play page is one shared surface with a tool
 * switch (fingers make clouds / fingers draw paths); the other pages hold both engines' settings.
 * The sound: live (the last seconds of the Tap, right edge = now) or held (a loaded file, a Tap grab, or the
 * live buffer frozen). Loading puts the same sound into both engines (decoded once, one copy each).
 * Presets save and load both engines together; the old factory presets of either still load.
 */
public class GrainActivity extends BaseActivity {
    static final int GF = Native.GRAINFIELD, SG = Native.SOUNDGRAIN;
    static final int BOTH = Native.share(GF, SG);
    // grainfield commands (Grainfield.cpp)
    static final int C_FZ_TOGGLE = 1, C_FZ_LIVE = 4, C_FZ_ALLOFF = 5, C_CLEAR = 6, C_FZ_AUTO = 7;
    // soundgrain commands (Soundgrain.cpp)
    static final int S_ERASE_AT = 1, S_CLEAR = 2, S_ERASE = 3, S_SURPRISE = 4, S_RESTART = 5;
    static final int T_CLOUDS = 0, T_PATHS = 1;
    static final int[] TRAJ_COL = { 0xFF1D1C15, 0xFFFFFFFF, 0xFFFFE15A, 0xFF2F7FD1, 0xFFE06A2E, 0xFFCFE6F0, 0xFF8F6BB8, 0xFFE9A0A8 };
    static final String[] SG_SCALES = { "off", "chromatic", "major", "minor", "dorian", "pentatonic", "minor pent", "whole tone", "hirajoshi", "phrygian", "lydian" };
    static final String[] SHAPES = { "free", "circle", "oscil", "line", "spiral", "move" };
    static final String[] YT = { "pitch", "density", "size", "pan", "level", "filter" };
    static final String[] PAGES = { "play", "grains", "micro", "cloud", "paths", "freeze", "keys", "fx" };
    static final int PG_PLAY = 0, PG_CLOUDS = 1, PG_MICRO = 2, PG_CLOUD = 3, PG_PATHS = 4, PG_FREEZE = 5, PG_KEYS = 6, PG_FX = 7;
    /** the clouds' microsound params (Roads): a preset that doesn't name them puts them back to their defaults */
    static final String[] MICRO = { "pattern", "poly", "order", "scan", "gliss", "glissdir", "link_dur", "link_amp", "link_pan", "granq",
        "q_lo", "q_hi", "qq", "evo_time", "evo_pitch", "evo_spread", "evo_dens", "evo_size", "evo_pan", "evo_loop", "xpan", "source",
        "synfreq", "sel_thr", "sel_mode" };
    static final String[] SHAPE_NAMES = { "gauss", "tukey", "tri", "expo", "rexpo", "power", "3-line", "sinc" };

    /** what fingers on the play surface do (kept while the app runs) */
    static int tool = T_CLOUDS;

    /** soundgrain's state (st[] holds grainfield's) */
    final float[] sst = new float[1024];
    final ArrayList<Field> fields = new ArrayList<Field>();
    float lastDrawSlot = -1, lastBuflen = -1;
    /** play page: the live length fader while live, what's held while held (a held sound keeps its own length) */
    Fader liveLen;
    Note heldNote;

    @Override public int mod() { return GF; }
    @Override public String title() { return "grainfield"; }
    @Override public String[] pages() { return PAGES; }

    Param S(String name) { return Param.of(SG, name); }
    Fader F(Param p, String label) { Fader f = new Fader(this, p); f.labelOverride = label; return f; }
    Fader F(String name, String label) { return F(P(name), label); }

    // ------------------------------------------------------------------ lifecycle: both engines
    void powerBoth() {
        if (Native.exists(SG)) Native.power(SG, true);
        if (Native.exists(GF)) Native.power(GF, true);
    }

    @Override protected void onCreate(Bundle b) {
        powerBoth();
        super.onCreate(b);
        // one preset menu for both engines
        bar.onPreset = new Runnable() { public void run() { presetMenu2(); } };
        // the paths follow the clouds' source: live = the last seconds of the Tap
        if (live()) S("source").set(1);
        else if (S("source").get() > 0.5f) S("source").set(0);
        syncWindow();
    }

    @Override protected void onResume() {
        powerBoth();
        super.onResume();
        Native.setFocus(BOTH); // both engines are on screen: the overload guard never stops either
    }

    @Override protected void onPause() {
        releaseFingers();
        super.onPause();
    }

    /** a page change / tool change / preset load rebuilds: lift every finger first, nothing keeps sounding stuck */
    @Override public void rebuild() {
        releaseFingers();
        fields.clear();
        liveLen = null;
        heldNote = null;
        super.rebuild();
    }

    void releaseFingers() { for (Field f : fields) f.releaseAll(); }

    /** "→ fx" opens the rack of the engine in front: the paths on the paths page or with the draw tool */
    @Override protected int fxMod() { return page == PG_PATHS || (page == PG_PLAY && tool == T_PATHS) ? SG : GF; }

    @Override public void onTick() {
        if (Native.exists(SG)) Native.getState(SG, sst);
        // the path last drawn becomes the selected one (not while choosing on the paths page)
        float slot = sst[80];
        if (slot != lastDrawSlot) {
            lastDrawSlot = slot;
            Param sel = S("sel");
            if (Math.round(sel.get()) != (int) slot && page != PG_PATHS) sel.set(slot);
        }
        // live: both read the same window of the Tap
        float bl = P("buflen").get();
        if (bl != lastBuflen) { lastBuflen = bl; syncWindow(); }
        if (live() && S("source").get() < 0.5f) S("source").set(1);
        if (liveLen != null) {
            int v = live() ? android.view.View.VISIBLE : android.view.View.INVISIBLE;
            if (liveLen.getVisibility() != v) {
                liveLen.setVisibility(v);
                heldNote.setVisibility(v == android.view.View.VISIBLE ? android.view.View.INVISIBLE : android.view.View.VISIBLE);
            }
            if (v != android.view.View.VISIBLE) heldNote.set(String.format(java.util.Locale.US, "held · %.1f s · back to live to listen again", st[0]));
        }
    }

    // ------------------------------------------------------------------ the one sound
    boolean live() { return P("rec").get() > 0.5f; }

    void syncWindow() { S("livewin").set(Math.max(1f, Math.min(29f, P("buflen").get()))); }

    /** both engines on a held sound (after a load or a grab; the clouds' engine also stops listening by itself) */
    void heldOn() { P("rec").set(0); S("source").set(0); }

    /** source switch: live = both follow the Tap; held = the clouds keep their buffer and the paths get the same
     *  seconds of the Tap */
    void setLive(boolean on) {
        if (on) { P("rec").set(1); S("source").set(1); syncWindow(); return; }
        P("rec").set(0);
        if (Native.tapGrab(SG, 0, Math.max(1f, Math.min(30f, P("buflen").get())))) S("source").set(0);
    }

    void loadSound() {
        final String[] opts = { "Grab last 4 s of the Tap", "Grab last 10 s of the Tap", "Grab last 30 s of the Tap", "From a file…" };
        new Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Load a sound (clouds + paths)").setItems(opts, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) {
                if (w < 3) grab(w == 0 ? 4 : (w == 1 ? 10 : 30));
                else pickFile(new FilePick() { public void picked(final File f) {
                    toast("loading " + f.getName() + "…");
                    Player.decodeToSample(f.getAbsolutePath(), f.getName(), BOTH, 0, new Player.Done() { public void done(final boolean ok, final String msg) {
                        runOnUiThread(new Runnable() { public void run() {
                            if (!ok) { toast("couldn't load: " + msg); return; }
                            heldOn();
                            toast("grainfield ← " + f.getName());
                        } });
                    } });
                } });
            }
        }).show();
    }

    void grab(float s) {
        if (Native.tapGrab(BOTH, 0, s)) { heldOn(); toast("the last " + (int) s + " s of the tap are the sound"); }
        if (Tap.source == Tap.NONE) toast("the Tap has no source yet - grabbed silence. Open TAP first.");
    }

    // ------------------------------------------------------------------ pages
    @Override public void build(Grid g) {
        switch (page) {
            case PG_CLOUDS: addTabs(g, 0, 0, 24, 1); buildClouds(g); break;
            case PG_MICRO: addTabs(g, 0, 0, 24, 1); buildMicro(g); break;
            case PG_CLOUD: addTabs(g, 0, 0, 24, 1); buildCloud(g); break;
            case PG_PATHS: addTabs(g, 0, 0, 24, 1); buildPaths(g); break;
            case PG_FREEZE: addTabs(g, 0, 0, 24, 1); buildFreeze(g); break;
            case PG_KEYS: addTabs(g, 0, 0, 24, 1); buildKeys(g); break;
            case PG_FX: addTabs(g, 0, 0, 24, 1); buildFx(g); break;
            default: addTabs(g, 0, 0, 16, 1); buildPlay(g); break;
        }
    }

    Field field(int forTool, boolean big) {
        Field f = new Field(this, forTool, big);
        fields.add(f);
        return f;
    }

    void buildPlay(Grid g) {
        g.add(field(tool, true), 0, 1, 16, 12);
        Seg t = new Seg(this, "fingers make", new String[] { "clouds", "paths" }, new Seg.Pick() { public void pick(int i) {
            releaseFingers();
            tool = i;
            rebuild();
        } });
        t.index = tool;
        g.add(t, 16, 0, 8, 2);
        Seg src = new Seg(this, P("rec"), "held", "live");
        src.title = "the sound";
        src.onPick = new Seg.Pick() { public void pick(int i) { setLive(i == 1); } };
        g.add(src, 16, 2, 8, 2);
        Btn load = Btn.action(this, "load a sound", new Runnable() { public void run() { loadSound(); } });
        load.sub = "a file or a tap grab · clouds + paths";
        g.add(load, 16, 4, 8, 2);
        heldNote = new Note(this, "");
        g.add(heldNote, 16, 6, 8, 1);
        liveLen = F("buflen", "live seconds");
        g.add(liveLen, 16, 6, 8, 1);
        heldNote.setVisibility(live() ? android.view.View.INVISIBLE : android.view.View.VISIBLE);
        liveLen.setVisibility(live() ? android.view.View.VISIBLE : android.view.View.INVISIBLE);
        if (tool == T_CLOUDS) {
            g.add(new Seg(this, P("yaxis"), "pitch", "size", "density"), 16, 7, 8, 2);
            g.add(new Seg(this, P("yrange"), "1", "2", "3", "4"), 16, 9, 4, 2);
            final Btn scale = new Btn(this, "scale");
            scale.sub = Keys.SCALE_NAMES[Math.max(0, Math.min(9, Math.round(P("scale").get())))];
            scale.onTap = new Runnable() { public void run() {
                Param p = P("scale");
                int v = (Math.round(p.get()) + 1) % 10;
                p.set(v);
                scale.sub = Keys.SCALE_NAMES[v];
                scale.invalidate();
            } };
            g.add(scale, 20, 9, 4, 2);
            g.add(Btn.toggle(this, P("drone"), "drone"), 16, 11, 4, 2);
            Btn freeze = Btn.hold(this, "hold: freeze", new Runnable() { public void run() { Native.cmd(GF, C_FZ_AUTO); } },
                    new Runnable() { public void run() { Native.cmd(GF, C_FZ_AUTO); } });
            g.add(freeze, 20, 11, 4, 2);
        } else {
            Seg d = new Seg(this, S("draw"), SHAPES);
            d.title = "draw";
            g.add(d, 16, 7, 8, 2);
            g.add(Btn.toggle(this, S("play"), "paths play"), 16, 9, 4, 1);
            g.add(Btn.toggle(this, S("freeze"), "hold points"), 20, 9, 4, 1);
            g.add(F(S("speed"), "path timer"), 16, 10, 8, 1);
            g.add(Btn.action(this, "surprise", new Runnable() { public void run() { Native.cmd(SG, S_SURPRISE); } }), 16, 11, 4, 2);
            Btn clear = Btn.action(this, "clear paths", null);
            clear.sub = "hold";
            clear.onLong = new Runnable() { public void run() { Native.cmd(SG, S_CLEAR); toast("every path erased"); } };
            clear.onTap = new Runnable() { public void run() { toast("hold to erase every path"); } };
            g.add(clear, 20, 11, 4, 2);
        }
        g.add(F("grain", "clouds"), 0, 13, 8, 1);
        g.add(F(S("level"), "paths"), 8, 13, 8, 1);
        g.add(new Fader(this, P("dry")), 16, 13, 8, 1);
        g.add(F("rate", "cloud every"), 0, 14, 8, 1);
        g.add(F("size", "cloud grain"), 8, 14, 8, 1);
        g.add(F("posspread", "cloud spray"), 16, 14, 8, 1);
        g.add(F(S("density"), "path density"), 0, 15, 8, 1);
        g.add(F(S("size"), "path grain"), 8, 15, 8, 1);
        g.add(new Fader(this, P("rvbmix")), 16, 15, 8, 1);
    }

    // clouds: the granulator (grainfield's grains page)
    void buildClouds(Grid g) {
        String[] col1 = { "rate", "ratespread", "size", "sizespread", "pitch", "pitchspread", "pan", "panspread" };
        int r = 1;
        for (String s : col1) g.add(new Fader(this, P(s)), 0, r++, 12, 1);
        r = 1;
        String[] col2 = { "pos", "posspread", "opacity", "reverse", "attack", "release", "limit", "natural" };
        for (String s : col2) g.add(new Fader(this, P(s)), 12, r++, 12, 1);
        g.add(new Seg(this, P("quant"), "free", "oct", "4th", "5th", "maj", "min", "scale", "harm"), 0, 9, 12, 2);
        g.add(new Seg(this, P("shape"), SHAPE_NAMES), 12, 9, 12, 2);
        g.add(new Seg(this, P("sync"), "free", "1/4", "1/8", "1/16", "1/32"), 0, 11, 12, 2);
        g.add(new Seg(this, P("lfoshape"), "tri", "up", "down"), 12, 11, 12, 2);
        g.add(new Fader(this, P("lfodepth")), 0, 13, 12, 1);
        g.add(new Fader(this, P("lfospeed")), 12, 13, 12, 1);
        g.add(Btn.toggle(this, P("normalize"), "normalize"), 0, 14, 6, 2);
        g.add(Btn.toggle(this, P("drone"), "drone"), 6, 14, 6, 2);
        g.add(new Fader(this, P("dronepitch")), 12, 14, 12, 1);
        g.add(new Fader(this, P("ingain")), 12, 15, 12, 1);
    }

    // micro (Roads, Microsound): the grain itself — envelope, pattern, glissons, linkage, granQ, source, selection
    void buildMicro(Grid g) {
        Seg sh = new Seg(this, P("shape"), SHAPE_NAMES);
        sh.title = "envelope (fig. 3.2)";
        g.add(sh, 0, 1, 12, 2);
        g.add(F("poly", "polychrome"), 0, 3, 12, 1);
        Seg pt = new Seg(this, P("pattern"), "quasi-sync", "sync", "async");
        pt.title = "temporal pattern";
        g.add(pt, 0, 4, 12, 2);
        g.add(F("rate", "every"), 0, 6, 6, 1);
        g.add(F("ratespread", "jitter"), 6, 6, 6, 1);
        Seg gd = new Seg(this, P("glissdir"), "up", "down", "both", "diverge", "converge");
        gd.title = "glissons";
        g.add(gd, 0, 7, 12, 2);
        g.add(F("gliss", "glide depth"), 0, 9, 12, 1);
        g.add(F("link_dur", "grainlet: duration ~ pitch"), 0, 10, 12, 1);
        g.add(F("link_amp", "grainlet: level ~ pitch"), 0, 11, 12, 1);
        g.add(F("link_pan", "grainlet: pan ~ pitch"), 0, 12, 12, 1);
        g.add(new EnvView(this), 0, 13, 4, 3);
        g.add(field(T_CLOUDS, false), 4, 13, 8, 3);
        Seg src = new Seg(this, P("source"), "sound", "sine", "saw", "square", "cycle", "pulse");
        src.title = "grain waveform (pulse = trainlet)";
        g.add(src, 12, 1, 12, 2);
        g.add(F("synfreq", "synth pitch"), 12, 3, 12, 1);
        g.add(F("granq", "granQ: filtered grains"), 12, 4, 12, 1);
        g.add(F("qq", "constant Q"), 12, 5, 12, 1);
        g.add(F("q_lo", "centre from"), 12, 6, 6, 1);
        g.add(F("q_hi", "to"), 18, 6, 6, 1);
        Seg sm = new Seg(this, P("sel_mode"), "above", "below");
        sm.title = "selective: grains whose sound is";
        g.add(sm, 12, 7, 6, 2);
        g.add(F("sel_thr", "the level"), 18, 8, 6, 1);
        g.add(new TfPlot(this), 12, 9, 12, 7);
    }

    // cloud (Roads, Cloud Generator): where grains come from, the pitch band, space, the cloud's evolution
    void buildCloud(Grid g) {
        Seg so = new Seg(this, P("order"), "touch", "sequential", "statistical", "random");
        so.title = "selection order";
        g.add(so, 0, 1, 12, 2);
        g.add(F("scan", "scan speed (1 = as recorded)"), 0, 3, 12, 1);
        g.add(F("posspread", "spray"), 0, 4, 6, 1);
        g.add(new Fader(this, P("reverse")), 6, 4, 6, 1);
        g.add(F("pitch", "band centre"), 0, 5, 6, 1);
        g.add(F("pitchspread", "band ±"), 6, 5, 6, 1);
        Seg q = new Seg(this, P("quant"), "free", "oct", "4th", "5th", "maj", "min", "scale", "harm");
        q.title = "band: free = cumulus · a set = stratus";
        g.add(q, 0, 6, 12, 2);
        g.add(F("pan", "pan"), 0, 8, 6, 1);
        g.add(F("panspread", "dispersion"), 6, 8, 6, 1);
        g.add(F("xpan", "finger x → pan"), 0, 9, 6, 1);
        g.add(F("evo_pan", "pan sweep"), 6, 9, 6, 1);
        g.add(F("size", "grain"), 0, 10, 6, 1);
        g.add(F("rate", "every"), 6, 10, 6, 1);
        g.add(field(T_CLOUDS, false), 0, 11, 12, 5);
        Seg ev = new Seg(this, P("evo_loop"), "once", "loop", "ping-pong");
        ev.title = "each cloud evolves: initial (the faders) → final";
        g.add(ev, 12, 1, 12, 2);
        g.add(F("evo_time", "over"), 12, 3, 12, 1);
        g.add(F("evo_pitch", "final: pitch"), 12, 4, 6, 1);
        g.add(F("evo_spread", "final: band ×"), 18, 4, 6, 1);
        g.add(F("evo_dens", "final: density ×"), 12, 5, 6, 1);
        g.add(F("evo_size", "final: duration ×"), 18, 5, 6, 1);
        g.add(new TfPlot(this), 12, 6, 12, 10);
    }

    /** the grain envelope (or, polychrome, all of them faintly): vertical bars */
    class EnvView extends TView {
        EnvView(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            int shape = Math.max(0, Math.min(7, Math.round(P("shape").get())));
            float poly = P("poly").get();
            int bars = 48;
            float bw = (w - Theme.px(8)) / bars, mid = h * 0.62f, amp = h * 0.48f;
            if (poly > 0.01f) for (int sh = 0; sh < 8; sh++) if (sh != shape) drawEnv(c, sh, bars, bw, mid, amp, Theme.alpha(f.ink, 0.12f + 0.2f * poly));
            drawEnv(c, shape, bars, bw, mid, amp, f.ink);
            leftText(c, SHAPE_NAMES[shape] + (poly > 0.01f ? String.format(java.util.Locale.US, " · poly %d%%", Math.round(poly * 100)) : ""), Theme.px(4), Theme.px(10), pLabel);
        }
        void drawEnv(Canvas c, int sh, int bars, float bw, float mid, float amp, int col) {
            pFill.setColor(col);
            for (int i = 0; i < bars; i++) {
                float v = env(sh, (i + 0.5f) / bars);
                float x = Theme.px(4) + i * bw;
                if (v >= 0) c.drawRect(x, mid - v * amp, x + Math.max(1, bw - 1), mid, pFill);
                else c.drawRect(x, mid, x + Math.max(1, bw - 1), mid - v * amp, pFill);
            }
        }
    }

    /** the grain envelopes as Grainfield.cpp's window() */
    static float env(int sh, float p) {
        switch (sh) {
            case 1: return p < 0.25f ? 0.5f * (1f - (float) Math.cos(Math.PI * p * 4)) : p > 0.75f ? 0.5f * (1f - (float) Math.cos(Math.PI * (1 - p) * 4)) : 1f;
            case 2: return 1f - Math.abs(2f * p - 1f);
            case 3: return (float) Math.exp(-6 * p) * Math.min(1f, p * 100f);
            case 4: return (float) Math.exp(-6 * (1 - p)) * Math.min(1f, (1 - p) * 100f);
            case 5: return (float) Math.sqrt(Math.max(0, p < 0.5f ? 2 * p : 2 * (1 - p)));
            case 6: return p < 0.2f ? p / 0.2f : p > 0.8f ? (1 - p) / 0.2f : 1f;
            case 7: { double x = (p - 0.5) * 6; return Math.abs(x) < 1e-6 ? 1f : (float) (Math.sin(Math.PI * x) / (Math.PI * x)); }
            default: { float g = (p - 0.5f) / 0.15f; return (float) Math.exp(-0.5f * g * g); }
        }
    }

    /** Cloud Generator's display: the last 4 s of grains on time (x, now = right) x pitch (y, +-3 octaves), each a
     *  rectangle as long as the grain and as tall as its glide; the fill factor (density x duration) on top */
    class TfPlot extends TView {
        final float[] a = new float[256 * 5];
        int n;
        final Paint mono = Theme.mono(0xFF000000, 12, false);
        TfPlot(Context c) { super(c); mono.setColor(f.ink); }
        @Override public boolean tick() { n = Native.readArray(GF, 1, a) / 5; return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            float top = Theme.px(36), bot = h - Theme.px(4), span = 4f;
            pFill.setColor(f.rule15);
            for (int o = -3; o <= 3; o++) { float y = top + (bot - top) * (0.5f - o / 6f); c.drawRect(0, y, w, y + (o == 0 ? 2 : 1), pFill); }
            for (int s = 1; s < 4; s++) { float x = w * s / span; c.drawRect(x, top, x + 1, bot, pFill); }
            for (int i = n - 1; i >= 0; i--) {
                float age = a[i * 5], s0 = a[i * 5 + 1], s1 = a[i * 5 + 2], dur = a[i * 5 + 3], amp = a[i * 5 + 4];
                float x0 = w * (1f - age / span), x1 = x0 + Math.max(Theme.px(2), w * dur / span);
                if (x1 < 0 || x0 > w) continue;
                float y0 = top + (bot - top) * (0.5f - Math.max(s0, s1) / 72f), y1 = top + (bot - top) * (0.5f - Math.min(s0, s1) / 72f);
                if (y1 - y0 < Theme.px(3)) { float m = (y0 + y1) / 2; y0 = m - Theme.px(1.5f); y1 = m + Theme.px(1.5f); }
                y0 = Math.max(top, y0); y1 = Math.min(bot, y1);
                pFill.setColor(Theme.alpha(f.ink, Math.max(0.15f, Math.min(0.85f, 0.25f + 0.6f * amp))));
                c.drawRect(Math.max(0, x0), y0, Math.min(w, x1), y1, pFill);
            }
            float ff = st[95], meas = st[96];
            String kind = ff < 0.5f ? "sparse" : ff <= 1.2f ? "covered" : "packed";
            c.drawText(fit(String.format(java.util.Locale.US, "density %.1f/s · grain %.0f ms · fill factor %.2f %s · overlap %.1f · clouds %d",
                    st[97], P("size").get(), ff, kind, meas, (int) st[98]), mono, w - Theme.px(12)), Theme.px(6), Theme.px(15), mono);
            c.drawText(fit("time → now (4 s) · pitch ±3 octaves · a glisson is as tall as its glide", pLabel, w - Theme.px(12)), Theme.px(6), Theme.px(30), pLabel);
        }
    }

    // paths: soundgrain's grains + per-path pages side by side, a small surface to draw on
    void buildPaths(Grid g) {
        g.add(new Seg(this, S("ytarget"), YT), 0, 1, 12, 2);
        g.add(new Fader(this, S("ydepth")), 0, 3, 12, 1);
        g.add(new Fader(this, S("density")), 0, 4, 12, 1);
        g.add(new Fader(this, S("size")), 0, 5, 12, 1);
        g.add(new Fader(this, S("spray")), 0, 6, 12, 1);
        g.add(new Fader(this, S("pjitter")), 0, 7, 12, 1);
        final Param sc = S("scale");
        final Btn scale = new Btn(this, "scale · " + SG_SCALES[Math.max(0, Math.min(10, Math.round(sc.get())))]);
        scale.onTap = new Runnable() { public void run() {
            int v = (Math.round(sc.get()) + 1) % SG_SCALES.length;
            sc.set(v);
            scale.text = "scale · " + SG_SCALES[v];
            scale.invalidate();
        } };
        scale.onLong = new Runnable() { public void run() { sc.set(0); scale.text = "scale · off"; scale.invalidate(); } };
        g.add(scale, 0, 8, 12, 2);
        g.add(new Fader(this, S("reverse")), 0, 10, 12, 1);
        g.add(new Fader(this, S("speed")), 0, 11, 12, 1);
        g.add(new Fader(this, S("step")), 0, 12, 12, 1);
        g.add(new Fader(this, S("width")), 0, 13, 12, 1);
        g.add(new Fader(this, S("variation")), 0, 14, 12, 1);
        g.add(new Fader(this, S("pen")), 0, 15, 12, 1);

        final Param sel = S("sel");
        Seg s = new Seg(this, sel, "1", "2", "3", "4", "5", "6", "7", "8");
        s.onPick = new Seg.Pick() { public void pick(int i) { rebuild(); } };
        g.add(s, 12, 1, 12, 2);
        int t = Math.max(0, Math.min(7, Math.round(sel.get()))) + 1;
        g.add(new Swatch(this, t - 1), 12, 3, 12, 1);
        g.add(new Fader(this, S("t" + t + "pitch")), 12, 4, 12, 1);
        g.add(new Fader(this, S("t" + t + "speed")), 12, 5, 12, 1);
        g.add(new Fader(this, S("t" + t + "amp")), 12, 6, 12, 1);
        g.add(new Seg(this, S("t" + t + "dir"), "forward", "back", "ping-pong"), 12, 7, 12, 2);
        final int ti = t - 1;
        g.add(Btn.action(this, "erase path " + t, new Runnable() { public void run() { Native.cmd(SG, S_ERASE, ti); } }), 12, 9, 6, 1);
        g.add(Btn.action(this, "points to start", new Runnable() { public void run() { Native.cmd(SG, S_RESTART); } }), 18, 9, 6, 1);
        g.add(Btn.toggle(this, S("play"), "paths play"), 12, 10, 6, 1);
        g.add(Btn.toggle(this, S("freeze"), "hold points"), 18, 10, 6, 1);
        Seg d = new Seg(this, S("draw"), SHAPES);
        d.title = null;
        g.add(d, 12, 11, 12, 1);
        g.add(field(T_PATHS, false), 12, 12, 12, 4);
    }

    void buildFreeze(Grid g) {
        for (int i = 0; i < 4; i++) g.add(new Layer(this, i), i * 4, 1, 4, 8);
        Btn now = Btn.action(this, "freeze now", new Runnable() { public void run() { Native.cmd(GF, C_FZ_AUTO); } });
        now.primary = true;
        g.add(now, 16, 1, 8, 2);
        g.add(Btn.action(this, "unfreeze all", new Runnable() { public void run() { Native.cmd(GF, C_FZ_ALLOFF); } }), 16, 3, 8, 2);
        g.add(new Seg(this, P("fz_src"), "the tap", "the grains"), 16, 5, 8, 2);
        g.add(F("fz_gain", "gain"), 16, 7, 8, 1);
        g.add(new Fader(this, P("fz_shimmer")), 16, 8, 8, 1);
        g.add(new Seg(this, P("fz_move"), "fwd", "back", "alt", "walk", "skip"), 0, 9, 16, 2);
        g.add(F("fz_rate", "rate"), 0, 11, 8, 1);
        g.add(F("fz_depth", "depth"), 8, 11, 8, 1);
        g.add(F("fz_offset", "offset"), 16, 11, 8, 1);
        g.add(F("fz_ether", "ether"), 0, 12, 8, 1);
        g.add(F("fz_attack", "attack"), 8, 12, 8, 1);
        g.add(F("fz_release", "release"), 16, 12, 8, 1);
        g.add(field(T_CLOUDS, false), 0, 13, 24, 3);
    }

    void buildKeys(Grid g) {
        g.add(field(T_CLOUDS, false), 0, 1, 24, 6);
        g.add(new Fader(this, P("pos")), 0, 7, 8, 1);
        g.add(new Fader(this, P("posspread")), 8, 7, 8, 1);
        g.add(F("natural", "root"), 16, 7, 8, 1);
        g.add(new Fader(this, P("attack")), 0, 8, 8, 1);
        g.add(new Fader(this, P("release")), 8, 8, 8, 1);
        g.add(new Fader(this, P("size")), 16, 8, 8, 1);
        Keys k = new Keys(this, GF);
        k.base = 48;
        k.octaves = 2;
        k.glide = true;
        g.add(k, 0, 9, 24, 7);
    }

    void buildFx(Grid g) {
        g.add(F("dry", "dry"), 0, 1, 8, 1);
        g.add(F("grain", "clouds"), 8, 1, 8, 1);
        g.add(F(S("level"), "paths"), 16, 1, 8, 1);
        g.add(new Fader(this, P("ingain")), 0, 2, 8, 1);
        g.add(new Fader(this, P("infb")), 8, 2, 8, 1);
        g.add(new Fader(this, P("mainfb")), 16, 2, 8, 1);
        g.add(new Seg(this, P("dlymode"), "no delay", "stereo", "ping-pong"), 0, 3, 16, 2);
        g.add(Btn.action(this, "clear the buffer", new Runnable() { public void run() { Native.cmd(GF, C_CLEAR); } }), 16, 3, 8, 2);
        g.add(F("dlytime", "time"), 0, 5, 8, 1);
        g.add(F("dlyfb", "feedback"), 8, 5, 8, 1);
        g.add(F("dlylevel", "level"), 16, 5, 8, 1);
        g.add(new Fader(this, P("rvbmix")), 0, 6, 8, 1);
        g.add(F("rvbsize", "size"), 8, 6, 8, 1);
        g.add(F("rvbdamp", "damp"), 16, 6, 8, 1);
        g.add(new Note(this, "the paths (stereo): pan spread round the middle, x leaning it, a lowpass; delay + reverb are the clouds'"), 0, 7, 24, 1);
        g.add(F(S("spread"), "path pan spread"), 0, 8, 8, 1);
        g.add(F(S("xpan"), "path x → pan"), 8, 8, 8, 1);
        g.add(F(S("cutoff"), "path lowpass"), 16, 8, 8, 1);
        g.add(F(S("grains"), "path max grains"), 0, 9, 8, 1);
        g.add(field(T_CLOUDS, false), 0, 10, 24, 6);
    }

    @Override public String[] help() {
        return new String[] {
            "the sound — one sound under both: live (the last seconds of the tap, right edge = now) or held",
            "load a sound — a file or a tap grab goes into the clouds and the paths alike (held)",
            "fingers make: clouds — every finger is a cloud of grains; up/down = pitch on a scale (or size, density)",
            "fingers make: paths — draw a path; its point walks it and grains sound where it is (free, circle, line…)",
            "hold still on a path — erase it · move — drag a path somewhere else · up to 8 paths",
            "press harder — a louder cloud · ten fingers, ten clouds",
            "freeze — tap a layer to freeze what's playing; drag up/down for pitch, sideways for pan; long-press = live",
            "keys — play clouds from the keyboard at the position fader",
            "micro — the grain (Roads, microsound): envelope, sync / async, glissons, grainlets, granQ, waveform, selective",
            "cloud — selection order (scan = time-stretch), cumulus / stratus band, space, initial → final; the grains plotted",
            "paths page — the paths' grains (left) and each path's pitch, speed, level, direction (right)",
            "→ fx — the rack of the engine in front (the paths on the paths page or with the draw tool)",
            "presets — save both engines together; the old clouds and paths presets load into their own engine",
        };
    }

    // ------------------------------------------------------------------ presets: both engines at once
    static String safe(String s) { return s.replaceAll("[^A-Za-z0-9 _\\-]", "_").trim(); }

    /** the sound itself (live / held, its length) is not a sound setting: presets never change it */
    float[] keepSound() { return new float[] { P("rec").get(), P("buflen").get(), S("source").get(), S("livewin").get() }; }
    void restoreSound(float[] k) { P("rec").set(k[0]); P("buflen").set(k[1]); S("source").set(k[2]); S("livewin").set(k[3]); lastBuflen = k[1]; }

    void presetMenu2() {
        final String[] fac2 = Presets.factory(GF), fac5 = Presets.factory(SG), usr2 = Presets.user(GF), usr5 = Presets.user(SG);
        final ArrayList<String> items = new ArrayList<String>();
        items.add("＋ Save current as…");
        items.add("↺ Init (all defaults)");
        for (String s : usr2) items.add("★ " + s);
        for (String s : usr5) items.add("★ paths · " + s);
        for (String s : fac2) items.add(s);
        for (String s : fac5) items.add("paths · " + s);
        new Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK)
            .setTitle("grainfield presets (clouds + paths)")
            .setItems(items.toArray(new String[0]), new DialogInterface.OnClickListener() {
                public void onClick(DialogInterface d, int which) {
                    if (which == 0) { savePreset2(); return; }
                    float[] k = keepSound();
                    String name;
                    int i = which - 2;
                    if (which == 1) { Presets.init(GF); Presets.init(SG); name = "init"; }
                    else if (i < usr2.length) { loadCombined(usr2[i]); name = usr2[i]; }
                    else if ((i -= usr2.length) < usr5.length) { Presets.loadUser(SG, usr5[i]); name = "paths · " + usr5[i]; }
                    else if ((i -= usr5.length) < fac2.length) { applyGF(Presets.readFactory(GF, fac2[i])); name = fac2[i]; }
                    else { i -= fac2.length; Presets.loadFactory(SG, fac5[i]); name = "paths · " + fac5[i]; }
                    restoreSound(k);
                    setPresetName2(name);
                    onPresetLoaded();
                }
            })
            .setNegativeButton("Manage…", new DialogInterface.OnClickListener() {
                public void onClick(DialogInterface d, int w) { manage2(); }
            })
            .show();
    }

    /** a user preset saved here: the clouds' params under "params" (so it also loads as a plain grainfield preset), the paths' under "paths" */
    void loadCombined(String name) {
        try {
            JSONObject o = new JSONObject(Presets.read(new FileInputStream(new File(Presets.dir(GF), name + ".json"))));
            applyGF(o);
            JSONObject p = o.optJSONObject("paths");
            if (p != null) Presets.apply(SG, p);
        } catch (Exception e) { toast("couldn't read " + name); }
    }

    /** the clouds' part of a preset; microsound params it doesn't name go back to their defaults (older presets
     *  sound as they did) */
    void applyGF(JSONObject o) {
        if (o == null) return;
        JSONObject prm = o.optJSONObject("params");
        for (String m : MICRO) if (prm == null || !prm.has(m)) { Param q = Param.find(GF, m); if (q != null) q.reset(); }
        Presets.apply(GF, o);
    }

    void setPresetName2(String n) {
        bar.preset = n;
        TafelApp.prefs.edit().putString("preset" + GF, n).apply();
        bar.invalidate();
    }

    void savePreset2() {
        final EditText e = new EditText(this);
        e.setSingleLine();
        e.setText(bar.preset.equals("init") || bar.preset.startsWith("paths · ") ? "" : bar.preset);
        new Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Preset name (clouds + paths)").setView(e)
            .setPositiveButton("Save", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                String n = safe(e.getText().toString().trim());
                if (n.length() == 0) return;
                try {
                    JSONObject o = Presets.capture(GF);
                    o.put("name", n);
                    o.put("paths", Presets.capture(SG));
                    FileOutputStream f = new FileOutputStream(new File(Presets.dir(GF), n + ".json"));
                    f.write(o.toString(1).getBytes("UTF-8"));
                    f.close();
                    setPresetName2(n);
                    toast("saved " + n);
                } catch (Exception ex) { toast("couldn't save"); }
            } })
            .setNegativeButton("Cancel", null).show();
    }

    void manage2() {
        final String[] usr2 = Presets.user(GF), usr5 = Presets.user(SG);
        if (usr2.length + usr5.length == 0) { toast("no saved presets yet"); return; }
        String[] names = new String[usr2.length + usr5.length];
        for (int i = 0; i < usr2.length; i++) names[i] = usr2[i];
        for (int i = 0; i < usr5.length; i++) names[usr2.length + i] = "paths · " + usr5[i];
        new Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Delete a preset")
            .setItems(names, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                if (w < usr2.length) { Presets.delete(GF, usr2[w]); toast("deleted " + usr2[w]); }
                else { Presets.delete(SG, usr5[w - usr2.length]); toast("deleted paths · " + usr5[w - usr2.length]); }
            } }).show();
    }

    // ------------------------------------------------------------------ the shared surface
    /**
     * The sound (the clouds' buffer: oldest left, newest / "now" right) with both engines on it: the clouds' grains
     * and freeze head, the paths, their walking points and their grains. Fingers go to one engine: clouds (each
     * finger a cloud) or paths (draw; hold still on a path to erase it).
     */
    class Field extends Wave {
        final int forTool;
        final boolean big;
        final PathHook paths;
        final float[] pts = new float[2048];
        final Path pp = new Path();
        final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG), fill = new Paint(), small = Theme.mono(0xFF000000, 11, false);

        Field(Context c, int forTool, boolean big) {
            super(c, GF, 0, 0);
            this.forTool = forTool;
            this.big = big;
            live = true;
            line.setStyle(Paint.Style.STROKE);
            line.setStrokeJoin(Paint.Join.ROUND);
            small.setColor(f.dim);
            if (forTool == T_PATHS) { paths = new PathHook(this); hook = paths; }
            else paths = null;
            hint = forTool == T_PATHS ? "draw a path over the sound" : big ? "touch the sound · every finger is a cloud · right edge is now" : "touch to play clouds";
            painter = new Surface.Painter() { public void paint(Surface s, Canvas cv, float w, float h) { paintField(cv, w, h); } };
        }

        /** lift every finger (page / tool change, pause): the engine hears an up for each */
        void releaseAll() {
            for (int pid = 0; pid < 10; pid++) {
                if (!fdown[pid]) continue;
                fdown[pid] = false;
                if (hook != null) hook.touch(Native.T_UP, pid, fx[pid], fy[pid], 0);
                else Native.touch(mod, zone, Native.T_UP, pid, fx[pid], fy[pid], 0);
            }
            if (paths != null) paths.clear();
        }

        @Override protected void onDetachedFromWindow() { releaseAll(); super.onDetachedFromWindow(); }

        /** rectangular finger mark: hairline cross + a square tab with a white edge */
        @Override public void fingerMark(Canvas c, float x, float y) {
            float s = Theme.px(22);
            pFill.setColor(f.rule35);
            c.drawRect(x - s * 1.6f, y, x + s * 1.6f, y + 1, pFill);
            c.drawRect(x, y - s * 1.6f, x + 1, y + s * 1.6f, pFill);
            pFill.setColor(Theme.alpha(forTool == T_PATHS ? TRAJ_COL[Math.max(0, Math.min(7, Math.round(S("sel").get())))] : accent, 0.9f));
            c.drawRect(x - s * 0.5f, y - s * 0.35f, x + s * 0.5f, y + s * 0.35f, pFill);
            pFill.setColor(f.edge);
            c.drawRect(x - Theme.px(1), y - s * 0.55f, x + Theme.px(1), y + s * 0.55f, pFill);
        }

        void paintField(Canvas c, float w, float h) {
            Theme.Field fl = f;
            // clouds: scale lines (pitch mode), key position, grains along the bottom, the write head
            if (forTool == T_CLOUDS && P("yaxis").get() < 0.5f) {
                int oct = Math.max(1, Math.round(P("yrange").get()));
                fill.setColor(fl.rule15);
                for (int o = -oct; o <= oct; o++) {
                    float y = h * (0.5f - o / (2f * oct));
                    c.drawRect(0, y, w, y + (o == 0 ? 2 : 1), fill);
                }
            }
            float kp = st[94];
            fill.setColor(fl.rule35);
            c.drawRect(kp * w - 1, 0, kp * w + 1, h, fill);
            fill.setColor(fl.ink);
            float sq = Theme.px(6);
            for (int i = 0; i < 40; i++) {
                float x = st[10 + i];
                if (x < 0) continue;
                float y = h - Theme.px(10) - (i % 6) * sq * 1.4f;
                c.drawRect(x * w - sq / 2, y - sq / 2, x * w + sq / 2, y + sq / 2, fill);
            }
            if (st[1] > 0.5f) {
                fill.setColor(fl.edge);
                c.drawRect(w - Theme.px(3), 0, w, h, fill);
            }
            // paths: each path, its walking point, its grains
            int sel = Math.round(S("sel").get());
            for (int t = 0; t < 8; t++) {
                if (sst[t * 4] < 0.5f) continue;
                int n = Native.readArray(SG, 1 + t, pts) / 2;
                if (n < 2) continue;
                pp.reset();
                pp.moveTo(pts[0] * w, pts[1] * h);
                for (int i = 1; i < n; i++) pp.lineTo(pts[2 * i] * w, pts[2 * i + 1] * h);
                line.setColor(TRAJ_COL[t]);
                line.setStrokeWidth(Theme.px(t == sel ? 3f : 1.6f));
                c.drawPath(pp, line);
                float hx = sst[t * 4 + 1] * w, hy = sst[t * 4 + 2] * h, q = Theme.px(t == sel ? 9 : 7);
                fill.setColor(TRAJ_COL[t]);
                c.drawRect(hx - q, hy - q, hx + q, hy + q, fill);
                fill.setColor(fl.edge);
                c.drawRect(hx - q, hy - q, hx + q, hy - q + Theme.px(2), fill);
                c.drawText(String.valueOf(t + 1), pts[0] * w + Theme.px(6), pts[1] * h - Theme.px(6), small);
            }
            int ng = Math.max(0, Math.min(64, Math.round(sst[99])));
            for (int i = 0; i < ng; i++) {
                float gx = sst[100 + i * 3] * w, gy = sst[101 + i * 3] * h;
                int t = Math.round(sst[102 + i * 3]);
                fill.setColor(Theme.alpha(t >= 0 && t < 8 ? TRAJ_COL[t] : fl.ink, 0.55f));
                c.drawRect(gx - Theme.px(2.5f), gy - Theme.px(2.5f), gx + Theme.px(2.5f), gy + Theme.px(2.5f), fill);
            }
            // what is where
            String info = String.format(java.util.Locale.US, "%.1f s%s · clouds %d grains · paths %d · %d grains", st[0],
                    st[1] > 0.5f ? " · live" : " · held", (int) st[2], (int) sst[35], (int) sst[32]);
            c.drawText(info, Theme.px(6), Theme.px(14), small);
            if (big || forTool == T_PATHS) {
                String what = forTool == T_PATHS
                        ? "fingers draw: " + SHAPES[Math.max(0, Math.min(5, Math.round(S("draw").get())))] + " · ↑ " + YT[Math.max(0, Math.min(5, Math.round(S("ytarget").get())))]
                        : "fingers make clouds · ↑ " + new String[] { "pitch", "size", "density" }[Math.max(0, Math.min(2, Math.round(P("yaxis").get())))];
                c.drawText(what, Theme.px(6), h - Theme.px(8), small);
            }
        }
    }

    /** the paths tool: every touch goes to soundgrain; hold still 0.6 s on a path = erase it */
    class PathHook implements Surface.TouchHook {
        final Surface s;
        final float[] dx = new float[10], dy = new float[10];
        final boolean[] eaten = new boolean[10];
        final Runnable[] timers = new Runnable[10];
        PathHook(Surface s) { this.s = s; }

        void clear() { for (int i = 0; i < 10; i++) if (timers[i] != null) { s.removeCallbacks(timers[i]); timers[i] = null; } }

        public boolean touch(final int action, final int pid, final float x, final float y, float pr) {
            if (pid < 0 || pid >= 10) return true;
            if (action == Native.T_DOWN) {
                dx[pid] = x; dy[pid] = y; eaten[pid] = false;
                if (timers[pid] != null) s.removeCallbacks(timers[pid]);
                final Runnable r = new Runnable() { public void run() {
                    timers[pid] = null;
                    if (!s.fdown[pid]) return;
                    Native.touch(SG, 0, Native.T_CANCEL, pid, x, y, 0);
                    Native.cmd(SG, S_ERASE_AT, dx[pid], dy[pid], 0, 0);
                    eaten[pid] = true;
                } };
                timers[pid] = r;
                s.postDelayed(r, 600);
                Native.touch(SG, 0, action, pid, x, y, pr);
                return true;
            }
            if (eaten[pid]) return true;
            if (action == Native.T_MOVE) {
                float ddx = (x - dx[pid]) * s.getWidth(), ddy = (y - dy[pid]) * s.getHeight();
                if (ddx * ddx + ddy * ddy > Theme.px(12) * Theme.px(12) && timers[pid] != null) { s.removeCallbacks(timers[pid]); timers[pid] = null; }
            } else if (timers[pid] != null) { s.removeCallbacks(timers[pid]); timers[pid] = null; }
            Native.touch(SG, 0, action, pid, x, y, pr);
            return true;
        }
    }

    class Swatch extends TView {
        final int t;
        Swatch(Context c, int t) { super(c); this.t = t; }
        @Override protected void onDraw(Canvas c) {
            pFill.setColor(TRAJ_COL[t]);
            c.drawRect(0, getHeight() * 0.3f, Theme.px(40), getHeight() * 0.7f, pFill);
            int n = Math.round(sst[48 + t]);
            String sh = SHAPES[Math.max(0, Math.min(4, Math.round(sst[40 + t])))];
            String s = sst[t * 4] > 0.5f ? ("path " + (t + 1) + " · " + n + " points · " + sh) : "path " + (t + 1) + " · empty — draw one";
            leftText(c, s, Theme.px(52), getHeight() / 2f, pValue);
        }
        @Override public boolean tick() { return true; }
    }

    static class Note extends TView {
        String text;
        Note(Context c, String text) { super(c); this.text = text; }
        void set(String t) { if (!t.equals(text)) { text = t; invalidate(); } }
        @Override protected void onDraw(Canvas c) { leftText(c, fit(text, pLabel, getWidth()), 0, getHeight() / 2f, pLabel); }
    }

    /** one freeze layer: tap = freeze / let go, long-press = live, drag up/down = pitch, sideways = pan */
    class Layer extends TView {
        final int v;
        final Param pitch, pan;
        float downX, downY, startPitch, startPan;
        boolean moved, longDone;
        final Paint big = Theme.text(Theme.cur.ink, 34, true);
        final Runnable longPress = new Runnable() { public void run() {
            if (!moved) { longDone = true; Native.cmd(GF, C_FZ_LIVE, v); toast("layer " + (v + 1) + " live"); }
        } };

        Layer(Context c, int v) { super(c); this.v = v; pitch = P("fz_pitch" + (v + 1)); pan = P("fz_pan" + (v + 1)); }

        @Override public boolean tick() { return true; }

        @Override protected void onDetachedFromWindow() { removeCallbacks(longPress); super.onDetachedFromWindow(); }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            int state = Math.round(st[80 + v]);
            float env = st[84 + v], pos = st[88 + v];
            zone(c, 0, 0, w, h, state == 1 || state == 2);
            if (env > 0.001f) {
                pFill.setColor(Theme.alpha(accent, 0.35f + 0.65f * env));
                c.drawRect(0, h * (1 - env), w, h, pFill);
            }
            pFill.setColor(state == 0 ? f.rule25 : f.ink);
            c.drawRect(0, 0, w, Theme.px(3), pFill);
            centerText(c, String.valueOf(v + 1), w / 2, h * 0.34f, big);
            String s = state == 1 ? "frozen" : state == 2 ? "live" : state == 3 ? "letting go" : "tap to freeze";
            centerText(c, s, w / 2, h * 0.34f + Theme.px(34), pLabel);
            centerText(c, pitch.format(pitch.get()), w / 2, h - Theme.px(42), pValue);
            centerText(c, "pan " + pan.format(pan.get()), w / 2, h - Theme.px(22), pLabel);
            if (state == 1) {
                pFill.setColor(f.edge);
                float x = Theme.px(8) + (w - Theme.px(16)) * pos;
                c.drawRect(x - 1, h * 0.55f, x + 1, h * 0.62f, pFill);
            }
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    downX = e.getX(); downY = e.getY(); startPitch = pitch.get(); startPan = pan.get();
                    moved = false; longDone = false;
                    postDelayed(longPress, 600);
                    return true;
                case MotionEvent.ACTION_MOVE: {
                    float ddx = e.getX() - downX, ddy = e.getY() - downY;
                    if (!moved && Math.hypot(ddx, ddy) > Theme.px(12)) { moved = true; removeCallbacks(longPress); }
                    if (moved) {
                        pitch.set(Math.round(startPitch - ddy / Theme.px(10)));
                        pan.set(startPan + ddx / Theme.px(140));
                        invalidate();
                    }
                    return true;
                }
                case MotionEvent.ACTION_UP:
                    removeCallbacks(longPress);
                    if (!moved && !longDone) Native.cmd(GF, C_FZ_TOGGLE, v);
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    removeCallbacks(longPress);
                    return true;
            }
            return true;
        }
    }
}
