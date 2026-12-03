package com.femi.tafel.apps;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.widget.EditText;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.HomeActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.Player;
import com.femi.tafel.Presets;
import com.femi.tafel.TafelApp;
import com.femi.tafel.Tap;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import com.femi.tafel.ui.Wave;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.text.SimpleDateFormat;
import java.util.Arrays;
import java.util.Date;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * kt1 · cassetter: faltung's microhouse drum machine and the cassetter tape player as one instrument. Two engine
 * modules (kt1 = 13, cassetter = 8: presets and sessions of both keep working), one screen:
 *   kit pages (voice · groove · fx · lanes): the eight pads, the selected voice, the 16-step grid, patterns, run.
 *   tape pages (tapes · knobs · mixer · sets): 16 tapes of grains, the reel, 36-step knobs with lfos, sets.
 * Together: the kit is routed into cassetter, so a tape records the kit (or the tap, or both: top left); "rec 1 bar"
 * records exactly one bar from the next downbeat; any lane can play a tape on its steps (lanes page, or "→ tape" on
 * the voice page) as well as or instead of its drum. One preset holds both.
 */
public class KitCassetterActivity extends BaseActivity {
    static final int KIT = Native.KIT, CS = Native.CASSETTER;

    // ------------------------------------------------------------------ the kit
    static final String[] IDS = { "bd1", "sd2", "rm3", "hh4", "oh5", "cp6", "pc7", "cl8" };
    static final String[] NAMES = { "kick", "snare", "rim", "hat", "open hat", "clap", "perc", "click" };
    static final int[] COL = { 0xFF5E8F6A, 0xFF8DBB7A, 0xFF8EC3E6, 0xFF6E80C8, 0xFFEE8E6E, 0xFF97ADC4, 0xFFF6C590, 0xFFCFE6F0 };
    static final String[][] MODELS = {
        { "tok", "thud", "909", "sine" }, { "tuned", "fm", "brush", "808" }, { "rim", "wood", "tok", "metal" },
        { "808", "noise", "ring", "tick" }, { "808", "noise", "ring", "tick" }, { "clap", "snap", "room", "tight" },
        { "conga", "bongo", "bell", "glass" }, { "tick", "pop", "dust", "blip" } };
    static final String[][] SLOTS = {
        { "tune", "decay", "click", "sub", "tok", "sweep", "bend", "drive" }, { "tune", "decay", "snap", "body", "noise", "sweep", "tone", "drive" },
        { "tune", "decay", "click", "body", "noise", "sweep", "hard", "drive" }, { "tune", "decay", "click", "metal", "air", "chirp", "tone", "drive" },
        { "tune", "decay", "click", "metal", "air", "chirp", "tone", "drive" }, { "tune", "decay", "snap", "claps", "noise", "spread", "tone", "drive" },
        { "tune", "decay", "click", "body", "noise", "sweep", "hard", "drive" }, { "tune", "decay", "click", "res", "dust", "sweep", "tone", "drive" } };
    static final String[] GROOVES = { "a3 tok", "perlon shuffle", "bucharest", "empty" };

    // ------------------------------------------------------------------ cassetter
    static final int TAPES = 16, SLOTS_C = 19, FIRST_NOTE = 36;
    // commands (Cassetter.cpp)
    static final int C_TRIGGER = 1, C_STOP = 2, C_STEP = 3, C_LFO = 4, C_MODE = 5, C_CLEAR = 6, C_STOPALL = 7, C_SELECT = 8,
            C_RESETKNOBS = 10, C_REC_FREEZE = 11, C_REC_RESUME = 12, C_REC_BARS = 13;
    // knob ids 1..18 (Cassetter.cpp knobs::Id), in the app's display order
    static final String[] KNOB = { "", "volume", "grain size", "playback rate", "detune", "overlap", "loop start", "loop end",
            "bit crusher", "delay time", "feedback", "highpass", "lowpass", "decay", "pan", "smear", "reverb", "delay type", "delay filter" };
    static final String[] SHORT = { "", "volume", "grain", "rate", "detune", "overlap", "start", "end",
            "bits", "delay", "feedback", "highpass", "lowpass", "decay", "pan", "smear", "reverb", "dly type", "dly filter" };
    static final int[] DEF = { 0, 35, 13, 11, 18, 17, 0, 0, 35, 0, 0, 0, 35, 35, 17, 0, 0, 0, 0 };
    static final int[] CHOICES = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 3 };
    static final int[] ORDER = { 1, 14, 13, 2, 3, 4, 5, 6, 7, 8, 15, 9, 10, 17, 18, 11, 12, 16 };
    static final String STEPS = "0123456789abcdefghijklmnopqrstuvwxyz";
    static final String[] MODE_CH = { "o", "l", "r", "q" };
    static final String[] WAVES = { "tri", "rmp", "slw", "rnd" };

    // ------------------------------------------------------------------ pages
    static final String[] PAGES = { "voice", "groove", "fx", "lanes", "tapes", "knobs", "mixer", "sets" };
    static final int PG_VOICE = 0, PG_GROOVE = 1, PG_FX = 2, PG_LANES = 3, PG_TAPES = 4, PG_KNOBS = 5, PG_MIXER = 6, PG_SETS = 7;
    /** what cassetter records: 0 the kit, 1 the tap, 2 both (routes kt1 -> cassetter and tap -> cassetter) */
    static final String[] REC_SRC = { "rec kit", "rec tap", "kit + tap" };

    int sel;                       // selected kit voice
    int editT = -1, editS = -1;    // kit step being edited (long-press)
    final float[] pat = new float[768];
    final float[] cst = new float[1024];                        // cassetter's state
    final float[] table = new float[TAPES * SLOTS_C * 5 + TAPES]; // cassetter readArray 1: steps, live, lfo, modes
    int selected, knob = 2;        // selected tape, knob (knobs page)
    static String[] paths = new String[TAPES], names = new String[TAPES];
    static boolean restored;
    long recStart;
    volatile boolean recBusy;      // a recording is being frozen / exported

    @Override public int mod() { return KIT; }
    @Override public String title() { return "kt1 · cassetter"; }
    @Override public String[] pages() { return PAGES; }
    @Override protected int presetPartner() { return CS; }

    String v(String s) { return "v" + (sel + 1) + "_" + s; }
    Param CP(String name) { return Param.of(CS, name); }
    static String hex(int t) { return Integer.toHexString(t); }

    float step(int t, int k) { return table[t * SLOTS_C + k]; }
    float live(int t, int k) { return table[TAPES * SLOTS_C + t * SLOTS_C + k]; }
    int lfo(int t, int k, int f) { return Math.round(table[TAPES * SLOTS_C * 2 + (t * SLOTS_C + k) * 3 + f]); }
    int mode(int t) { return Math.round(table[TAPES * SLOTS_C * 5 + t]); }
    int laneTape(int lane) { return Math.round(Param.of(KIT, "v" + (lane + 1) + "_tape").get()) - 1; }

    // ------------------------------------------------------------------ life cycle
    @Override protected void onCreate(android.os.Bundle b) {
        if (Native.exists(CS)) Native.power(CS, true);
        super.onCreate(b);
        Native.readArray(CS, 1, table);
        Native.getState(CS, cst);
        applyRecSource();
        if (!restored) { restored = true; restore(new File(dir(), "state.json"), true); }
    }

    @Override protected void onResume() {
        super.onResume();
        if (Native.exists(CS)) Native.power(CS, true);
        Native.setFocus2(KIT, CS);
    }

    @Override protected void onPause() {
        saveBank();
        save(new File(dir(), "state.json"));
        super.onPause();
    }

    int recSource() { return Math.max(0, Math.min(2, TafelApp.prefs.getInt("kcRecSrc", 0))); }

    /** cassetter's input = the kit, the tap or both (the screen owns these two routes) */
    void applyRecSource() {
        int s = recSource();
        Native.route(KIT, CS, s != 1 ? 1f : 0f);
        Native.route(Native.TAP, CS, s != 0 ? 1f : 0f);
    }

    @Override public void onTick() {
        Native.readArray(KIT, 11, pat);
        Native.getState(CS, cst);
        Native.readArray(CS, 1, table);
        if (recBtn != null) {
            String s = "from " + (inputSources().length() > 0 ? inputSources() : "nothing yet");
            if (!s.equals(recBtn.sub)) { recBtn.sub = s; recBtn.invalidate(); }
        }
        for (int i = 0; i < barBtn.length; i++) {
            Btn bb = barBtn[i];
            if (bb == null) continue;
            String s = !recBusy || armedBars != i + 1 ? "from the next 1" : cst[105] > 1.5f ? "recording " + Math.round(cst[106] * 100) + "%" : cst[105] > 0.5f ? "waiting for 1…" : "saving…";
            if (!s.equals(bb.sub)) { bb.sub = s; bb.invalidate(); }
        }
    }

    // ------------------------------------------------------------------ build
    Wave reel;
    Seg modeSeg;
    LfoPanel lfoPanel;
    Btn recBtn;
    final Btn[] barBtn = new Btn[2];
    int armedBars;

    @Override public void build(Grid g) {
        reel = null; modeSeg = null; lfoPanel = null; recBtn = null; barBtn[0] = barBtn[1] = null;
        Seg src = new Seg(this, null, REC_SRC, new Seg.Pick() {
            public void pick(int i) { TafelApp.prefs.edit().putInt("kcRecSrc", i).apply(); applyRecSource(); }
        });
        src.index = recSource();
        g.add(src, 0, 0, 8, 1);
        addTabs(g, 8, 0, 16, 1);
        if (page >= PG_TAPES) {
            if (page == PG_KNOBS) buildKnobs(g);
            else if (page == PG_MIXER) buildMixer(g);
            else if (page == PG_SETS) buildSets(g);
            else buildTapes(g);
            return;
        }
        g.add(new Pads(this), 0, 1, 8, 7);
        if (editT >= 0) buildStepEdit(g);
        else if (page == PG_VOICE) buildVoice(g);
        else if (page == PG_GROOVE) buildGroove(g);
        else if (page == PG_FX) buildFx(g);
        else buildLanes(g);
        g.add(new Steps(this), 0, 8, 24, 7);
        Seg pats = new Seg(this, P("pattern"), "a1", "a2", "a3", "a4", "a5", "a6", "a7", "a8");
        pats.title = null;
        g.add(pats, 0, 15, 12, 1);
        g.add(Btn.toggle(this, P("run"), "run"), 12, 15, 3, 1);
        g.add(Btn.action(this, "copy", new Runnable() { public void run() { Native.cmd(KIT, 7); toast("pattern copied"); } }), 15, 15, 3, 1);
        g.add(Btn.action(this, "paste", new Runnable() { public void run() { Native.cmd(KIT, 8); } }), 18, 15, 3, 1);
        Btn clr = Btn.action(this, "clear", new Runnable() { public void run() { toast("hold to clear the pattern"); } });
        clr.onLong = new Runnable() { public void run() { Native.cmd(KIT, 9); toast("pattern cleared"); } };
        g.add(clr, 21, 15, 3, 1);
    }

    // ================================================================== kit pages
    void buildVoice(Grid g) {
        Seg model = new Seg(this, P(v("model")), MODELS[sel]);
        model.title = null;
        g.add(model, 8, 1, 16, 1);
        // the voice's 8 sliders (left 2 columns), its lane (right column), mute / dice, and the lane's tape
        Grid sub = new Grid(this, 6, 6);
        sub.gap = Theme.px(8);
        for (int s = 0; s < 8; s++) sub.add(new Fader(this, P(v(SLOTS[sel][s]))), (s % 2) * 2, s / 2, 2, 1).labelOverride = SLOTS[sel][s];
        String[] right = { "level", "pan", "vel", "len", "prob", "shift" };
        for (int i = 0; i < right.length; i++) sub.add(new Fader(this, P(v(right[i]))), 4, i, 2, 1);
        sub.add(Btn.toggle(this, P(v("mute")), "mute"), 0, 4, 2, 1);
        sub.add(Btn.action(this, "dice lane", new Runnable() { public void run() { Native.cmd(KIT, 12, sel); } }), 2, 4, 2, 1);
        sub.add(new LaneTape(this, -1), 0, 5, 4, 1); // (drum on / off for a tape lane: the lanes page)
        g.add(sub, 8, 2, 16, 6);
    }

    void buildGroove(Grid g) {
        g.add(new Fader(this, P("swing")), 8, 1, 8, 1);
        g.add(new Fader(this, P("micro")), 8, 2, 8, 1);
        g.add(new Fader(this, P("master")), 8, 3, 8, 1);
        g.add(new Fader(this, P(v("len"))), 8, 4, 8, 1).labelOverride = IDS[sel] + " length";
        g.add(new Fader(this, P(v("prob"))), 8, 5, 8, 1).labelOverride = IDS[sel] + " probability";
        g.add(new Fader(this, P(v("shift"))), 8, 6, 8, 1).labelOverride = IDS[sel] + " shift";
        g.add(Btn.action(this, "‹ rotate", new Runnable() { public void run() { Native.cmd(KIT, 13, sel, -1, 0, 0); } }), 8, 7, 4, 1);
        g.add(Btn.action(this, "rotate ›", new Runnable() { public void run() { Native.cmd(KIT, 13, sel, 1, 0, 0); } }), 12, 7, 4, 1);
        TView lab = new TView(this) { @Override protected void onDraw(Canvas c) { leftText(c, "grooves (into this pattern)", 0, getHeight() / 2f, pLabel); } };
        g.add(lab, 16, 1, 8, 1);
        for (int k = 0; k < GROOVES.length; k++) {
            final int kk = k;
            g.add(Btn.action(this, GROOVES[k], new Runnable() { public void run() { Native.cmd(KIT, 20 + kk); toast("groove: " + GROOVES[kk]); } }), 16, 2 + k, 8, 1);
        }
        g.add(Btn.action(this, "dice " + IDS[sel], new Runnable() { public void run() { Native.cmd(KIT, 12, sel); } }), 16, 6, 4, 1);
        g.add(Btn.action(this, "clear " + IDS[sel], new Runnable() { public void run() { Native.cmd(KIT, 10, sel); } }), 20, 6, 4, 1);
        g.add(Btn.toggle(this, P(v("mute")), "mute " + IDS[sel]), 16, 7, 8, 1);
    }

    void buildFx(Grid g) {
        g.add(new Seg(this, P("dubtime"), "1/16", "1/8", "1/8.", "1/4", "1/4.", "1/2"), 8, 1, 8, 2);
        g.add(new Fader(this, P("dubfb")), 8, 3, 8, 1);
        g.add(new Fader(this, P("dubtone")), 8, 4, 8, 1);
        g.add(new Fader(this, P("roomsize")), 8, 5, 8, 1);
        g.add(new Fader(this, P("fxret")), 8, 6, 8, 1);
        TView lab = new TView(this) { @Override protected void onDraw(Canvas c) { leftText(c, IDS[sel] + " sends · tap a pad for another voice", 0, getHeight() / 2f, pLabel); } };
        g.add(lab, 16, 1, 8, 1);
        Fader d = new Fader(this, P(v("dub")));
        d.labelOverride = IDS[sel] + " → dub";
        g.add(d, 16, 2, 8, 2);
        Fader r = new Fader(this, P(v("room")));
        r.labelOverride = IDS[sel] + " → room";
        g.add(r, 16, 4, 8, 2);
    }

    /** every lane's tape at once: a lane plays its tape on its steps (as well as its drum, unless drum is off) */
    void buildLanes(Grid g) {
        g.add(new LaneMap(this), 8, 1, 16, 6);
        Fader gate = new Fader(this, P("tapegate"));
        gate.labelOverride = "tape held for";
        g.add(gate, 8, 7, 8, 1);
        g.add(Btn.action(this, "stop tapes", new Runnable() { public void run() { Native.cmd(CS, C_STOPALL); } }), 16, 7, 4, 1);
        g.add(Btn.action(this, "tapes ›", new Runnable() { public void run() { page = PG_TAPES; rebuild(); } }), 20, 7, 4, 1);
    }

    void buildStepEdit(Grid g) {
        g.add(new StepEdit(this), 8, 1, 16, 6);
        Btn done = Btn.action(this, "done", new Runnable() { public void run() { editT = -1; rebuild(); } });
        done.primary = true;
        g.add(done, 16, 7, 8, 1);
        TView lab = new TView(this) { @Override protected void onDraw(Canvas c) {
            if (editT >= 0) leftText(c, IDS[editT] + " · step " + (editS + 1), 0, getHeight() / 2f, pValue);
        } };
        g.add(lab, 8, 7, 8, 1);
    }

    void selectVoice(int v) {
        if (v == sel) return;
        sel = v;
        rebuild();
    }

    /** faltung's bank text: "pattern lane step on vel micro prob ratchet slice rev curve" per used step */
    void saveBank() {
        float[] all = new float[768 * 8];
        int n = Native.readArray(KIT, 10, all);
        if (n < all.length) return;
        StringBuilder b = new StringBuilder();
        for (int pi = 0; pi < 8; pi++)
            for (int t = 0; t < 8; t++)
                for (int s = 0; s < 16; s++) {
                    int o = ((pi * 8 + t) * 16 + s) * 6;
                    boolean on = all[o] > 0.5f;
                    if (!on && all[o + 3] == 0 && all[o + 5] == 0) continue;
                    b.append(String.format(Locale.US, "%d %d %d %d %.3f %.3f %.3f %d 0 0 %d\n", pi, t, s, on ? 1 : 0, all[o + 1], all[o + 3], all[o + 2], Math.round(all[o + 4]), Math.round(all[o + 5])));
                }
        try {
            FileOutputStream f = new FileOutputStream(new File(TafelApp.root, "kt1-bank.txt"));
            f.write(b.toString().getBytes("UTF-8"));
            f.close();
        } catch (Exception ignored) {}
    }

    // ------------------------------------------------------------------ the kit's pads
    class Pads extends TView {
        final Paint tn = Theme.mono(Theme.INK_LIGHT, 15, true), ts = Theme.mono(Theme.alpha(Theme.INK_LIGHT, 0.62f), 11, false);
        Pads(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        int at(float x, float y) {
            int c = Math.max(0, Math.min(1, (int) (x / getWidth() * 2))), r = Math.max(0, Math.min(3, (int) (y / getHeight() * 4)));
            return r * 2 + c;
        }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth() / 2f, h = getHeight() / 4f, gap = Theme.px(4);
            for (int i = 0; i < 8; i++) {
                float l = (i % 2) * w, t = (i / 2) * h;
                float fl = Math.min(1, st[10 + i] * 1.4f);
                pFill.setColor(Theme.mix(COL[i], 0xFFFFFFFF, fl * 0.55f));
                c.drawRect(l + gap / 2, t + gap / 2, l + w - gap / 2, t + h - gap / 2, pFill);
                if (i == sel) {
                    pLine.setColor(0xFFFFFFFF);
                    pLine.setStrokeWidth(Theme.px(3));
                    c.drawRect(l + gap / 2 + Theme.px(1.5f), t + gap / 2 + Theme.px(1.5f), l + w - gap / 2 - Theme.px(1.5f), t + h - gap / 2 - Theme.px(1.5f), pLine);
                    pLine.setStrokeWidth(Theme.px(1));
                }
                c.drawText(IDS[i], l + Theme.px(12), t + Theme.px(24), tn);
                int tp = laneTape(i);
                boolean drum = tp < 0 || Param.of(KIT, "v" + (i + 1) + "_drum").on();
                String what = (drum ? NAMES[i] + " · " + MODELS[i][Math.max(0, Math.min(3, Math.round(Param.of(KIT, "v" + (i + 1) + "_model").get())))] : "")
                        + (tp >= 0 ? (drum ? " · " : "") + "tape " + hex(tp) : "");
                c.drawText(fit(what, ts, w - Theme.px(20)), l + Theme.px(12), t + Theme.px(42), ts);
                if (Param.of(KIT, "v" + (i + 1) + "_mute").on()) c.drawText("muted", l + w - Theme.px(56), t + Theme.px(24), ts);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) {
                int i = e.getActionIndex();
                int pad = at(e.getX(i), e.getY(i));
                float vel = Math.max(0.3f, Math.min(1f, 0.45f + e.getSize(i) * 3f));
                Native.noteOn(KIT, 900 + e.getPointerId(i), 36 + pad, vel, 0);
                selectVoice(pad);
            }
            return true;
        }
    }

    // ------------------------------------------------------------------ the kit's step grid
    class Steps extends TView {
        final Paint lab = Theme.mono(Theme.cur.ink, 13, true), small = Theme.mono(Theme.cur.dim, 10, false);
        int paintLane = -1, lastS = -1;
        boolean paintOn;
        float downX, downY;
        boolean moved, longDone;
        int downT, downS;
        final Runnable longPress = new Runnable() { public void run() {
            if (moved) return;
            longDone = true;
            if (downS < 0) { // lane name held: mute
                Param m = Param.of(KIT, "v" + (downT + 1) + "_mute");
                m.set(m.on() ? 0 : 1);
                invalidate();
                return;
            }
            editT = downT; editS = downS;
            rebuild();
        } };
        Steps(Context c) { super(c); }
        float labW() { return Theme.px(56); }
        float cw() { return (getWidth() - labW()) / 16f; }
        float ch() { return getHeight() / 8f; }
        @Override public boolean tick() { return true; }

        @Override protected void onDraw(Canvas c) {
            float cw = cw(), ch = ch(), L = labW(), gap = Theme.px(2.5f);
            for (int t = 0; t < 8; t++) {
                float y = t * ch;
                boolean muted = Param.of(KIT, "v" + (t + 1) + "_mute").on();
                if (t == sel) { pFill.setColor(f.tint2); c.drawRect(0, y, L - gap, y + ch, pFill); }
                lab.setColor(muted ? f.dim : f.ink);
                int tp = laneTape(t);
                if (tp >= 0) { // the lane plays a tape too: its name moves up, the tape underneath
                    leftText(c, IDS[t], Theme.px(6), y + ch * 0.36f, lab);
                    leftText(c, "→ " + hex(tp), Theme.px(6), y + ch * 0.76f, small);
                } else leftText(c, IDS[t], Theme.px(6), y + ch / 2, lab);
                int len = Math.round(Param.of(KIT, "v" + (t + 1) + "_len").get());
                int play = Math.round(st[t]);
                for (int s = 0; s < 16; s++) {
                    float x = L + s * cw;
                    int o = (t * 16 + s) * 6;
                    boolean on = pat[o] > 0.5f;
                    boolean inLen = s < len;
                    if ((s / 4) % 2 == 0) { pFill.setColor(f.rule15); c.drawRect(x, y + gap, x + cw - gap, y + ch - gap, pFill); }
                    if (on) {
                        float vel = pat[o + 1], prob = pat[o + 2];
                        pFill.setColor(Theme.alpha(COL[t], inLen ? (0.45f + 0.55f * vel) : 0.3f));
                        c.drawRect(x, y + gap, x + cw - gap, y + ch - gap, pFill);
                        if (prob < 0.99f) { pFill.setColor(f.ink); c.drawRect(x + Theme.px(3), y + gap + Theme.px(3), x + Theme.px(3) + (cw - gap - Theme.px(6)) * prob, y + gap + Theme.px(5), pFill); }
                        int rat = Math.round(pat[o + 4]);
                        if (rat > 1) c.drawText("×" + rat, x + Theme.px(4), y + ch - gap - Theme.px(4), small);
                        float mic = pat[o + 3];
                        if (Math.abs(mic) > 0.01f) { pFill.setColor(f.edge); float mx = x + (cw - gap) * (0.5f + mic * 0.5f); c.drawRect(mx - 1, y + ch - gap - Theme.px(6), mx + 1, y + ch - gap, pFill); }
                    } else {
                        pLine.setColor(inLen ? f.rule35 : f.rule15);
                        c.drawRect(x + 0.5f, y + gap + 0.5f, x + cw - gap - 0.5f, y + ch - gap - 0.5f, pLine);
                    }
                    if (s == play) { pFill.setColor(f.edge); c.drawRect(x, y + ch - gap - Theme.px(3), x + cw - gap, y + ch - gap, pFill); }
                    if (t == editT && s == editS) { pLine.setColor(0xFFFFFFFF); pLine.setStrokeWidth(Theme.px(2.5f)); c.drawRect(x + 1, y + gap + 1, x + cw - gap - 1, y + ch - gap - 1, pLine); pLine.setStrokeWidth(Theme.px(1)); }
                }
            }
            pLine.setColor(f.rule35);
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            float x = e.getX(), y = e.getY();
            int t = Math.max(0, Math.min(7, (int) (y / ch())));
            int s = x < labW() ? -1 : Math.max(0, Math.min(15, (int) ((x - labW()) / cw())));
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    getParent().requestDisallowInterceptTouchEvent(true);
                    downX = x; downY = y; moved = false; longDone = false; downT = t; downS = s;
                    postDelayed(longPress, 500);
                    if (s >= 0) {
                        paintLane = t; lastS = s;
                        paintOn = pat[(t * 16 + s) * 6] < 0.5f;
                    }
                    return true;
                case MotionEvent.ACTION_MOVE:
                    if (Math.abs(x - downX) > Theme.px(10) || Math.abs(y - downY) > Theme.px(10)) {
                        if (!moved) {
                            moved = true;
                            removeCallbacks(longPress);
                            if (downS >= 0) { Native.cmd(KIT, 2, downT, downS, paintOn ? 1 : 0, 0.8f); setLocal(downT, downS, paintOn); }
                        }
                        if (paintLane >= 0 && s >= 0 && s != lastS) {
                            Native.cmd(KIT, 2, paintLane, s, paintOn ? 1 : 0, 0.8f);
                            setLocal(paintLane, s, paintOn);
                            lastS = s;
                            invalidate();
                        }
                    }
                    return true;
                case MotionEvent.ACTION_UP:
                    removeCallbacks(longPress);
                    if (!moved && !longDone) {
                        if (downS < 0) { selectVoice(downT); Native.noteOn(KIT, 950, 36 + downT, 0.8f, 0); }
                        else { Native.cmd(KIT, 1, downT, downS, 0, 0); setLocal(downT, downS, paintOn); if (editT >= 0) { editT = downT; editS = downS; rebuild(); } }
                    }
                    paintLane = -1;
                    invalidate();
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    removeCallbacks(longPress);
                    paintLane = -1;
                    return true;
            }
            return true;
        }

        @Override protected void onDetachedFromWindow() { removeCallbacks(longPress); super.onDetachedFromWindow(); }

        void setLocal(int t, int s, boolean on) { int o = (t * 16 + s) * 6; pat[o] = on ? 1 : 0; if (on && pat[o + 1] < 0.05f) pat[o + 1] = 0.8f; if (on && pat[o + 2] < 0.01f) pat[o + 2] = 1; }
    }

    // ------------------------------------------------------------------ one step's details
    class StepEdit extends TView {
        final String[] rows = { "velocity", "probability", "micro", "ratchet", "curve" };
        int dragRow = -1;
        StepEdit(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float val(int r) {
            int o = (editT * 16 + editS) * 6;
            switch (r) {
                case 0: return pat[o + 1];
                case 1: return pat[o + 2];
                case 2: return (pat[o + 3] + 1) / 2f;
                case 3: return (pat[o + 4] - 1) / 3f;
                default: return (pat[o + 5] + 7) / 14f;
            }
        }
        String text(int r) {
            int o = (editT * 16 + editS) * 6;
            switch (r) {
                case 0: return Math.round(pat[o + 1] * 100) + "%";
                case 1: return Math.round(pat[o + 2] * 100) + "%";
                case 2: return String.format(Locale.US, "%+.0f ms", pat[o + 3] * Param.of(KIT, "micro").get());
                case 3: return "×" + Math.round(pat[o + 4]);
                default: { int cv = Math.round(pat[o + 5]); return cv == 0 ? "even" : (cv > 0 ? "in " + cv : "out " + -cv); }
            }
        }
        @Override protected void onDraw(Canvas c) {
            if (editT < 0 || editS < 0) return;
            float w = getWidth(), rh = getHeight() / rows.length;
            float L = Theme.px(110), R = w - Theme.px(90);
            for (int r = 0; r < rows.length; r++) {
                float cy = r * rh + rh / 2, barH = Math.min(rh * 0.4f, Theme.px(16));
                leftText(c, rows[r], 0, cy, pLabel);
                pFill.setColor(f.rule35);
                c.drawRect(L, cy - 0.5f, R, cy + 0.5f, pFill);
                float n = Math.max(0, Math.min(1, val(r)));
                boolean bip = r == 2 || r == 4;
                float x = L + n * (R - L), x0 = bip ? (L + R) / 2 : L;
                pFill.setColor(accent);
                c.drawRect(Math.min(x, x0), cy - barH / 2, Math.max(x, x0), cy + barH / 2, pFill);
                pFill.setColor(f.edge);
                c.drawRect(x - Theme.px(1), cy - barH / 2 - Theme.px(3), x + Theme.px(1), cy + barH / 2 + Theme.px(3), pFill);
                rightText(c, text(r), w, cy, pValue);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (editT < 0 || editS < 0) return true;
            float w = getWidth(), rh = getHeight() / rows.length, L = Theme.px(110), R = w - Theme.px(90);
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) { getParent().requestDisallowInterceptTouchEvent(true); dragRow = Math.max(0, Math.min(rows.length - 1, (int) (e.getY() / rh))); }
            if ((a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) && dragRow >= 0) {
                float n = Math.max(0, Math.min(1, (e.getX() - L) / (R - L)));
                int o = (editT * 16 + editS) * 6;
                switch (dragRow) {
                    case 0: pat[o + 1] = Math.max(0.05f, n); Native.cmd(KIT, 6, editT, editS, pat[o + 1], 0); break;
                    case 1: pat[o + 2] = n; Native.cmd(KIT, 3, editT, editS, n, 0); break;
                    case 2: pat[o + 3] = n * 2 - 1; Native.cmd(KIT, 4, editT, editS, pat[o + 3], 0); break;
                    case 3: pat[o + 4] = 1 + Math.round(n * 3); Native.cmd(KIT, 5, editT, editS, pat[o + 4], 0); break;
                    default: pat[o + 5] = Math.round(n * 14) - 7; Native.cmd(KIT, 14, editT, editS, pat[o + 5], 0); break;
                }
                if (pat[o] < 0.5f) { pat[o] = 1; Native.cmd(KIT, 2, editT, editS, 1, 0); }
                invalidate();
            }
            if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) dragRow = -1;
            return true;
        }
    }

    // ------------------------------------------------------------------ a lane's tape: none or 0..f, 17 square cells
    /** a view that draws rows of tape cells: "–" (no tape) then 0..f; the lane's tape filled, tapes with a sound in ink */
    abstract class CellsView extends TView {
        CellsView(Context c) { super(c); }
        void drawCells(Canvas c, float x0, float y0, float w, float h, int lane, String label) {
            float l = Math.min(w * 0.3f, Theme.px(84));
            int cur = laneTape(lane) + 1;
            pLabel.setColor(f.dim);
            leftText(c, fit(label, pLabel, l - Theme.px(6)), x0, y0 + h / 2, pLabel);
            float cw = (w - l) / 17f, ch = Math.min(h - Theme.px(6), Theme.px(30));
            for (int k = 0; k < 17; k++) {
                float cl = x0 + l + k * cw + 1, cr = cl + cw - 2, ct = y0 + (h - ch) / 2, cb = ct + ch;
                boolean has = k > 0 && cst[32 + k - 1] > 0.5f, playing = k > 0 && cst[k - 1] > 0.75f;
                pFill.setColor(k == cur ? accent : (playing ? f.tint2 : f.tint));
                c.drawRect(cl, ct, cr, cb, pFill);
                pValue.setColor(k == cur ? Theme.inkFor(accent) : (k == 0 || has ? f.ink : f.dim));
                centerText(c, k == 0 ? "–" : hex(k - 1), (cl + cr) / 2, (ct + cb) / 2, pValue);
            }
            pValue.setColor(f.ink);
        }
    }

    /** one lane's tape (lane -1 = the selected voice) */
    class LaneTape extends CellsView {
        final int lane;
        LaneTape(Context c, int lane) { super(c); this.lane = lane; }
        int ln() { return lane >= 0 ? lane : sel; }
        Param p() { return Param.of(KIT, "v" + (ln() + 1) + "_tape"); }
        @Override public boolean tick() { return true; }
        float labW() { return Math.min(getWidth() * 0.3f, Theme.px(84)); }
        @Override protected void onDraw(Canvas c) { drawCells(c, 0, 0, getWidth(), getHeight(), ln(), IDS[ln()] + " → tape"); }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                float l = labW(), cw = (getWidth() - l) / 17f;
                if (e.getX() >= l) { int k = Math.max(0, Math.min(16, (int) ((e.getX() - l) / cw))); p().set(k); invalidate(); }
            }
            return true;
        }
    }

    /** the lanes page: one row per lane — its tape (– = none) and whether it still plays its drum */
    class LaneMap extends CellsView {
        LaneMap(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float rowH() { return getHeight() / 9f; }
        float drumW() { return Theme.px(76); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), rh = rowH(), dw = drumW();
            leftText(c, fit("a lane's steps play its tape · a tape's mode (o l r q) is set on the tapes page", pLabel, w), 0, rh / 2, pLabel);
            for (int t = 0; t < 8; t++) {
                float y = (t + 1) * rh;
                if (t == sel) { pFill.setColor(f.tint); c.drawRect(0, y, w, y + rh, pFill); }
                drawCells(c, 0, y, w - dw - Theme.px(8), rh, t, IDS[t] + (laneTape(t) >= 0 ? " · " + MODE_CH[mode(laneTape(t))] : ""));
                boolean drum = Param.of(KIT, "v" + (t + 1) + "_drum").on();
                float l = w - dw, ct = y + Theme.px(4), cb = y + rh - Theme.px(4);
                pFill.setColor(drum ? accent : f.tint);
                c.drawRect(l, ct, w, cb, pFill);
                pValue.setColor(drum ? Theme.inkFor(accent) : f.dim);
                centerText(c, drum ? "drum" : "no drum", l + dw / 2, (ct + cb) / 2, pValue);
                pValue.setColor(f.ink);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            if (a != MotionEvent.ACTION_DOWN && a != MotionEvent.ACTION_MOVE) return true;
            int t = (int) (e.getY() / rowH()) - 1;
            if (t < 0 || t > 7) return true;
            float w = getWidth(), dw = drumW(), cellsW = w - dw - Theme.px(8);
            float l = Math.min(cellsW * 0.3f, Theme.px(84));
            if (e.getX() >= w - dw) {
                if (a == MotionEvent.ACTION_DOWN) { Param d = Param.of(KIT, "v" + (t + 1) + "_drum"); d.set(d.on() ? 0 : 1); }
            } else if (e.getX() >= l && e.getX() < cellsW) {
                int k = Math.max(0, Math.min(16, (int) ((e.getX() - l) / ((cellsW - l) / 17f))));
                Param.of(KIT, "v" + (t + 1) + "_tape").set(k);
            } else if (a == MotionEvent.ACTION_DOWN && t != sel) { sel = t; } // the lane's name selects the voice
            invalidate();
            return true;
        }
    }

    // ================================================================== tape pages
    void selectTape(int t) {
        selected = t;
        Native.cmd(CS, C_SELECT, t);
        if (reel != null) reel.npeaks = 0; // reload
        if (modeSeg != null) { modeSeg.index = mode(t); modeSeg.title = "mode of tape " + hex(t); modeSeg.invalidate(); }
    }

    void buildTapes(Grid g) {
        g.add(new TapePads(this), 0, 1, 12, 15);
        reel = new Wave(this, CS, 1, 0);
        reel.hint = "an empty tape · hold rec to record onto it";
        reel.painter = new Surface.Painter() { public void paint(Surface s, Canvas c, float w, float h) { paintReel(c, w, h); } };
        g.add(reel, 12, 1, 12, 6);
        modeSeg = new Seg(this, "mode of tape " + hex(selected), new String[] { "o once", "l loop", "r reverse", "q rev loop" }, new Seg.Pick() {
            public void pick(int i) { Native.event(CS, Native.EV_CMD, C_MODE, 0, 0, selected, i, 0, 0); }
        });
        modeSeg.index = mode(selected);
        g.add(modeSeg, 12, 7, 12, 2);
        Btn rec = Btn.hold(this, "hold: rec", new Runnable() { public void run() {
            recStart = SystemClock.uptimeMillis();
            if (recSource() != 0 && Tap.source == Tap.NONE) toast("the tap has no source yet — open tap first, or record the kit");
        } }, new Runnable() { public void run() {
            float secs = Math.max(0.25f, Math.min(30f, (SystemClock.uptimeMillis() - recStart) / 1000f + 0.05f));
            recordInput(selected, secs, 0);
        } });
        rec.sub = "from the kit";
        recBtn = rec;
        g.add(rec, 12, 9, 4, 2);
        Btn grab = Btn.action(this, "load ▾", new Runnable() { public void run() { loadMenu(selected); } });
        grab.sub = "grab · file";
        g.add(grab, 16, 9, 4, 2);
        Btn style = Btn.action(this, "style ▾", new Runnable() { public void run() { styleMenu(selected); } });
        style.sub = "knob recipes";
        g.add(style, 20, 9, 4, 2);
        for (int i = 0; i < 2; i++) {
            final int bars = i + 1;
            Btn b = Btn.action(this, bars == 1 ? "rec 1 bar" : "rec 2 bars", new Runnable() { public void run() { recordInput(selected, 0, bars); } });
            b.sub = "from the next 1";
            barBtn[i] = b;
            g.add(b, 12 + i * 3, 11, 3, 1);
        }
        g.add(Btn.action(this, "stop all", new Runnable() { public void run() { Native.cmd(CS, C_STOPALL); } }), 18, 11, 3, 1);
        Btn clear = Btn.action(this, "clear", null);
        clear.onTap = new Runnable() { public void run() { toast("long-press clear to empty tape " + hex(selected)); } };
        clear.onLong = new Runnable() { public void run() { clearTape(selected); } };
        g.add(clear, 21, 11, 3, 1);
        int[] quick = { 2, 3, 4, 6, 7, 15 };
        for (int i = 0; i < quick.length; i++) g.add(new StepBar(this, quick[i]), 12 + (i % 2) * 6, 12 + i / 2, 6, 1);
        g.add(new StepBar(this, 16), 12, 15, 6, 1);
        Fader room = new Fader(this, CP("rvbdecay"));
        room.labelOverride = "room";
        g.add(room, 18, 15, 6, 1);
    }

    void paintReel(Canvas c, float w, float h) {
        Theme.Field f = Theme.cur;
        Paint p = Theme.fill(f.ink);
        float a = cst[99], b = cst[100];
        if (cst[32 + selected] > 0.5f && b > a) {
            p.setColor(Theme.alpha(f.accent, 0.35f));
            c.drawRect(0, 0, a * w, h, p);
            c.drawRect(b * w, 0, w, h, p);
        }
        if (cst[selected] > 0) {
            p.setColor(f.edge);
            float x = cst[48 + selected] * w;
            c.drawRect(x - Theme.px(1.5f), 0, x + Theme.px(1.5f), h, p);
        }
        if (cst[98] >= 0) {
            p.setColor(f.ink);
            float x = cst[98] * w;
            c.drawRect(x - Theme.px(3), 0, x + Theme.px(3), h, p);
        }
        Paint t = Theme.mono(f.dim, 12, false);
        String n = names[selected] != null ? names[selected] : "";
        c.drawText("tape " + hex(selected) + (cst[32 + selected] > 0.5f ? String.format(Locale.US, " · %.2f s · %s", cst[64 + selected], n) : "") + " · drag to scrub", Theme.px(6), Theme.px(14), t);
    }

    /** which kit lanes play tape t ("" if none) */
    String lanesOf(int t) {
        StringBuilder sb = new StringBuilder();
        for (int l = 0; l < 8; l++) if (laneTape(l) == t) { if (sb.length() > 0) sb.append(' '); sb.append(IDS[l]); }
        return sb.toString();
    }

    /** the 4x4 tape pads: tap plays the tape in its mode (loops hold), each finger its own tape */
    class TapePads extends TView {
        final int[] padOf = new int[10];
        final float[] thumb = new float[256];
        final Paint big = Theme.text(Theme.cur.ink, 26, true), mid = Theme.mono(Theme.cur.ink, 14, true), tiny = Theme.mono(Theme.cur.dim, 11, false);
        TapePads(Context c) { super(c); Arrays.fill(padOf, -1); }
        @Override public boolean tick() { return true; }

        int padAt(float x, float y) {
            int col = (int) (x / (getWidth() / 4f)), row = (int) (y / (getHeight() / 4f));
            if (col < 0 || col > 3 || row < 0 || row > 3) return -1;
            return row * 4 + col;
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth() / 4f, h = getHeight() / 4f, gap = Theme.px(3);
            for (int t = 0; t < TAPES; t++) {
                float l = (t % 4) * w + gap, tp = (t / 4) * h + gap, r = l + w - 2 * gap, b = tp + h - 2 * gap;
                boolean has = cst[32 + t] > 0.5f, playing = cst[t] > 0;
                float lvl = Math.min(1, cst[81 + t] * 1.5f);
                zone(c, l, tp, r, b, false);
                if (playing) {
                    pFill.setColor(Theme.alpha(accent, 0.45f + 0.55f * lvl));
                    c.drawRect(l, b - (b - tp) * Math.max(0.15f, lvl), r, b, pFill);
                }
                if (has) {
                    int n = Native.readArray(CS, 100 + t, thumb) / 2;
                    pFill.setColor(Theme.alpha(f.ink, 0.45f));
                    float mid2 = tp + (b - tp) * 0.62f, amp = (b - tp) * 0.18f;
                    for (int i = 0; i < n; i++) {
                        float x = l + (r - l) * i / n;
                        c.drawRect(x, mid2 - thumb[2 * i + 1] * amp, x + Math.max(1, (r - l) / n - 1), mid2 - thumb[2 * i] * amp + 1, pFill);
                    }
                }
                if (t == selected) {
                    pLine.setColor(f.ink);
                    pLine.setStrokeWidth(Theme.px(2.5f));
                    c.drawRect(l + Theme.px(1), tp + Theme.px(1), r - Theme.px(1), b - Theme.px(1), pLine);
                    pLine.setStrokeWidth(Theme.px(1));
                    pLine.setColor(f.rule35);
                }
                big.setColor(has ? f.ink : f.dim);
                c.drawText(hex(t), l + Theme.px(10), tp + Theme.px(30), big);
                int sc = Math.round(cst[16 + t]);
                String state = sc >= 0 && sc < 4 ? MODE_CH[sc] : ".";
                mid.setColor(f.ink);
                c.drawText(MODE_CH[Math.max(0, Math.min(3, mode(t)))] + "  " + state, r - Theme.px(46), tp + Theme.px(24), mid);
                String lanes = lanesOf(t);
                if (lanes.length() > 0) c.drawText(fit("← " + lanes, tiny, r - l - Theme.px(46)), l + Theme.px(32), tp + Theme.px(24), tiny);
                if (!has) centerText(c, "empty", (l + r) / 2, b - Theme.px(18), pLabel);
                else c.drawText(fit(names[t] != null ? lc(names[t]) : "", pLabel, r - l - Theme.px(16)), l + Theme.px(10), b - Theme.px(10), pLabel);
            }
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            switch (a) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_POINTER_DOWN: {
                    int i = e.getActionIndex(), pid = e.getPointerId(i);
                    if (pid >= 10) break;
                    int t = padAt(e.getX(i), e.getY(i));
                    if (t < 0) break;
                    selectTape(t);
                    if (cst[32 + t] < 0.5f) { loadMenu(t); break; }
                    padOf[pid] = t;
                    Native.noteOn(CS, 600 + pid, FIRST_NOTE + t, 1f, 0.5f);
                    break;
                }
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_POINTER_UP: {
                    int i = e.getActionIndex(), pid = e.getPointerId(i);
                    if (pid < 10 && padOf[pid] >= 0) { Native.noteOff(CS, 600 + pid); padOf[pid] = -1; }
                    break;
                }
                case MotionEvent.ACTION_CANCEL:
                    releaseAll();
                    break;
            }
            invalidate();
            return true;
        }
        void releaseAll() { for (int pid = 0; pid < 10; pid++) if (padOf[pid] >= 0) { Native.noteOff(CS, 600 + pid); padOf[pid] = -1; } }
        // switching page with a finger still on a loop tape: let it go (otherwise it would loop forever)
        @Override protected void onDetachedFromWindow() { releaseAll(); super.onDetachedFromWindow(); }
    }

    // ------------------------------------------------------------------ a knob as 36 square steps (0-z)
    class StepBar extends TView {
        int k;
        boolean selectsKnob;
        long lastTap;
        StepBar(Context c, int k) { super(c); this.k = k; }
        int t() { return selected; }
        int max() { return CHOICES[k] > 0 ? CHOICES[k] - 1 : 35; }
        @Override public boolean tick() { return true; }

        String valueText(int s) {
            if (k == 17) return s == 0 ? "pitch" : "fade";
            if (k == 18) return s == 0 ? "off" : s == 1 ? "lowpass" : "highpass";
            if (k == 13 && s >= 35) return "never";
            if (k == 14) return s == 17 ? "c" : (s < 17 ? "l" + (17 - s) : "r" + (s - 17));
            return String.valueOf(STEPS.charAt(Math.max(0, Math.min(35, s))));
        }

        float labelW() { return Math.min(getWidth() * 0.36f, Theme.px(118)); }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            int s = Math.round(step(t(), k));
            float lv = live(t(), k);
            int lfoDepth = lfo(t(), k, 2);
            boolean isSel = selectsKnob && k == knob;
            if (isSel) zone(c, 0, 0, w, h, true);
            float labelW = labelW(), valueW = Theme.px(56);
            float l = labelW, r = w - valueW;
            int n = max() + 1;
            float cw = (r - l) / n, cy = h / 2, ch = Math.min(h * 0.5f, Theme.px(16));
            for (int i = 0; i < n; i++) {
                pFill.setColor(i <= s ? accent : f.rule15);
                c.drawRect(l + i * cw + 1, cy - ch / 2, l + (i + 1) * cw - 1, cy + ch / 2, pFill);
            }
            if (lfoDepth != 0 && CHOICES[k] == 0) {
                pFill.setColor(f.edge);
                float x = l + (lv + 0.5f) * cw;
                c.drawRect(x - Theme.px(1), cy - ch / 2 - Theme.px(4), x + Theme.px(1), cy + ch / 2 + Theme.px(4), pFill);
            }
            pLabel.setColor(isSel ? f.ink : f.dim);
            String name = w < Theme.px(330) ? SHORT[k] : KNOB[k];
            leftText(c, fit(name + (lfoDepth != 0 ? " ~" : ""), pLabel, labelW - Theme.px(6)), 0, cy, pLabel);
            pLabel.setColor(f.dim);
            rightText(c, valueText(s), w, cy, pValue);
        }

        void setFrom(float x) {
            int n = max() + 1;
            float l = labelW(), r = getWidth() - Theme.px(56);
            int s = Math.max(0, Math.min(n - 1, (int) Math.floor((x - l) / ((r - l) / n))));
            Native.event(CS, Native.EV_CMD, C_STEP, 0, 0, t(), k, s, 0);
            table[t() * SLOTS_C + k] = s;
            invalidate();
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: {
                    getParent().requestDisallowInterceptTouchEvent(true);
                    if (selectsKnob) { knob = k; if (lfoPanel != null) lfoPanel.invalidate(); }
                    long now = e.getEventTime();
                    if (now - lastTap < 280) {
                        Native.event(CS, Native.EV_CMD, C_STEP, 0, 0, t(), k, DEF[k], 0);
                        lastTap = 0;
                        return true;
                    }
                    lastTap = now;
                    if (CHOICES[k] > 0) {
                        int s = (Math.round(step(t(), k)) + 1) % CHOICES[k];
                        Native.event(CS, Native.EV_CMD, C_STEP, 0, 0, t(), k, s, 0);
                        table[t() * SLOTS_C + k] = s;
                        return true;
                    }
                    if (e.getX() >= labelW()) setFrom(e.getX());
                    return true;
                }
                case MotionEvent.ACTION_MOVE:
                    if (CHOICES[k] == 0 && e.getX() >= labelW() * 0.5f) setFrom(e.getX());
                    return true;
            }
            return true;
        }
    }

    // ------------------------------------------------------------------ knobs page
    void buildKnobs(Grid g) {
        g.add(new TapeStrip(this), 0, 1, 24, 1);
        for (int i = 0; i < ORDER.length; i++) {
            StepBar s = new StepBar(this, ORDER[i]);
            s.selectsKnob = true;
            g.add(s, (i / 9) * 12, 2 + i % 9, 12, 1);
        }
        lfoPanel = new LfoPanel(this);
        g.add(lfoPanel, 0, 11, 24, 5);
    }

    /** tape selector: 16 squares */
    class TapeStrip extends TView {
        TapeStrip(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth() / 16f, h = getHeight();
            for (int t = 0; t < TAPES; t++) {
                boolean has = cst[32 + t] > 0.5f;
                pFill.setColor(t == selected ? f.ink : (cst[t] > 0 ? accent : has ? f.tint2 : f.tint));
                c.drawRect(t * w + 2, 2, (t + 1) * w - 2, h - 2, pFill);
                pValue.setColor(t == selected ? f.ground : f.ink);
                centerText(c, hex(t), t * w + w / 2, h / 2, pValue);
            }
            pValue.setColor(f.ink);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                int t = Math.max(0, Math.min(15, (int) (e.getX() / (getWidth() / 16f))));
                if (t != selected) { selectTape(t); invalidate(); }
            }
            return true;
        }
    }

    /** the LFO of the selected knob: wave · rate · depth (all steps, as in the app) */
    class LfoPanel extends TView {
        final Paint h1 = Theme.mono(Theme.cur.ink, 14, true);
        LfoPanel(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float rowH() { return (getHeight() - Theme.px(30)) / 3f; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth();
            pFill.setColor(f.rule25);
            c.drawRect(0, 0, w, 1, pFill);
            c.drawText("lfo · tape " + hex(selected) + " · " + lc(KNOB[knob]) + (CHOICES[knob] > 0 ? " (switch: no lfo)" : ""), 0, Theme.px(20), h1);
            float top = Theme.px(30), rh = rowH(), lw = Theme.px(80);
            int wave = lfo(selected, knob, 0), rate = lfo(selected, knob, 1), depth = lfo(selected, knob, 2);
            leftText(c, "wave", 0, top + rh / 2, pLabel);
            float ww = (w - lw) / 4f;
            for (int i = 0; i < 4; i++) {
                if (i == wave) { pFill.setColor(accent); c.drawRect(lw + i * ww + 2, top + 4, lw + (i + 1) * ww - 2, top + rh - 4, pFill); }
                pValue.setColor(i == wave ? Theme.inkFor(accent) : f.ink);
                centerText(c, WAVES[i], lw + i * ww + ww / 2, top + rh / 2, pValue);
            }
            pValue.setColor(f.ink);
            float y = top + rh;
            leftText(c, "rate", 0, y + rh / 2, pLabel);
            cells(c, lw, y, w - Theme.px(90), rh, rate, 36, false);
            double hz = 0.02 * Math.pow(2.0, rate / 3.5);
            rightText(c, String.format(Locale.US, hz < 1 ? "%.2fhz" : "%.1fhz", hz), w, y + rh / 2, pValue);
            y += rh;
            leftText(c, "depth", 0, y + rh / 2, pLabel);
            cells(c, lw, y, w - Theme.px(90), rh, depth + 35, 71, true);
            rightText(c, depth == 0 ? "off" : (depth > 0 ? "+" : "-") + STEPS.charAt(Math.min(35, Math.abs(depth))), w, y + rh / 2, pValue);
        }
        void cells(Canvas c, float l, float t, float r, float h, int v, int n, boolean bipolar) {
            float cw = (r - l) / n, ch = Math.min(h * 0.5f, Theme.px(16)), cy = t + h / 2;
            int z = bipolar ? n / 2 : 0;
            for (int i = 0; i < n; i++) {
                boolean on = bipolar ? (v >= z ? (i >= z && i <= v) : (i >= v && i <= z)) : i <= v;
                pFill.setColor(on ? accent : f.rule15);
                c.drawRect(l + i * cw + 0.5f, cy - ch / 2, l + (i + 1) * cw - 0.5f, cy + ch / 2, pFill);
            }
            if (bipolar) { pFill.setColor(f.ink); c.drawRect(l + z * cw + cw / 2 - 1, cy - ch, l + z * cw + cw / 2 + 1, cy + ch, pFill); }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a != MotionEvent.ACTION_DOWN && a != MotionEvent.ACTION_MOVE) return true;
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            if (CHOICES[knob] > 0) return true;
            float top = Theme.px(30), rh = rowH(), lw = Theme.px(80), w = getWidth();
            int row = (int) ((e.getY() - top) / rh);
            float x = e.getX();
            if (row == 0 && a == MotionEvent.ACTION_DOWN) {
                int i = Math.max(0, Math.min(3, (int) ((x - lw) / ((w - lw) / 4f))));
                Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, selected, knob, 0, i);
            } else if (row == 1) {
                int v = Math.max(0, Math.min(35, (int) ((x - lw) / ((w - Theme.px(90) - lw) / 36f))));
                Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, selected, knob, 1, v);
            } else if (row == 2) {
                int v = Math.max(0, Math.min(70, (int) ((x - lw) / ((w - Theme.px(90) - lw) / 71f)))) - 35;
                Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, selected, knob, 2, v);
            }
            invalidate();
            return true;
        }
    }

    // ------------------------------------------------------------------ mixer page
    void buildMixer(Grid g) {
        g.add(new VolumeRow(this), 0, 1, 24, 9);
        g.add(new MixerRow(this, 14, "pan"), 0, 10, 24, 1);
        g.add(new MixerRow(this, 16, "reverb"), 0, 11, 24, 1);
        g.add(new MixerRow(this, 15, "smear"), 0, 12, 24, 1);
        g.add(new MixerRow(this, 13, "decay"), 0, 13, 24, 1);
        Fader vol = new Fader(this, CP("volume"));
        vol.labelOverride = "tapes volume";
        g.add(vol, 0, 14, 8, 2);
        Fader room = new Fader(this, CP("rvbdecay"));
        room.labelOverride = "room";
        g.add(room, 8, 14, 8, 2);
        Fader kit = new Fader(this, P("master"));
        kit.labelOverride = "kit volume";
        g.add(kit, 16, 14, 8, 2);
    }

    /** the 16 tape volumes as columns of 36 square steps; drag up/down, sweep across to set many; tap the foot to play */
    class VolumeRow extends TView {
        VolumeRow(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        float l() { return Theme.px(70); }
        float foot() { return Theme.px(30); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = (w - l()) / 16f, top = Theme.px(20), bot = h - foot();
            leftText(c, "volume", 0, h / 2, pLabel);
            float ch = (bot - top) / 36f;
            for (int t = 0; t < TAPES; t++) {
                int s = Math.round(step(t, 1));
                float x0 = l() + t * cw + cw * 0.2f, x1 = l() + (t + 1) * cw - cw * 0.2f;
                boolean playing = cst[t] > 0;
                for (int i = 0; i < 36; i++) {
                    float y = bot - (i + 1) * ch;
                    pFill.setColor(i <= s ? (playing ? f.ink : Theme.alpha(f.ink, 0.7f)) : f.rule15);
                    c.drawRect(x0, y + 0.5f, x1, y + ch - 0.5f, pFill);
                }
                float lv = live(t, 1);
                if (lfo(t, 1, 2) != 0) { pFill.setColor(f.edge); float y = bot - (lv + 0.5f) * ch; c.drawRect(x0 - 3, y - 1, x1 + 3, y + 1, pFill); }
                centerText(c, String.valueOf(STEPS.charAt(Math.max(0, Math.min(35, s)))), (x0 + x1) / 2, Theme.px(9), pLabel);
                if (playing) { pFill.setColor(accent); c.drawRect(x0, bot + Theme.px(4), x1, h - 2, pFill); }
                pValue.setColor(cst[32 + t] > 0.5f ? f.ink : f.dim);
                centerText(c, hex(t), (x0 + x1) / 2, bot + foot() / 2 + 2, pValue);
            }
            pValue.setColor(f.ink);
        }
        int lastFootTape = -1;
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            float cw = (getWidth() - l()) / 16f, top = Theme.px(20), bot = getHeight() - foot();
            if ((a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) && lastFootTape >= 0) { Native.noteOff(CS, 700); lastFootTape = -1; return true; }
            if (lastFootTape >= 0) return true;
            int t = (int) ((e.getX() - l()) / cw);
            if (t < 0 || t > 15) return true;
            if (a == MotionEvent.ACTION_DOWN && e.getY() > bot) { // the foot plays the tape (in its mode, like a pad)
                selectTape(t);
                Native.noteOn(CS, 700, FIRST_NOTE + t, 1f, 0.5f);
                lastFootTape = t;
                return true;
            }
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                int s = Math.max(0, Math.min(35, (int) ((bot - e.getY()) / ((bot - top) / 36f))));
                Native.event(CS, Native.EV_CMD, C_STEP, 0, 0, t, 1, s, 0);
                table[t * SLOTS_C + 1] = s;
                invalidate();
            }
            return true;
        }
        @Override protected void onDetachedFromWindow() { if (lastFootTape >= 0) { Native.noteOff(CS, 700); lastFootTape = -1; } super.onDetachedFromWindow(); }
    }

    /** one knob for all 16 tapes side by side (drag across to sweep it over the tapes) */
    class MixerRow extends TView {
        final int k;
        final String label;
        MixerRow(Context c, int k, String label) { super(c); this.k = k; this.label = label; }
        @Override public boolean tick() { return true; }
        float l() { return Theme.px(70); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = (w - l()) / 16f;
            leftText(c, label, 0, h / 2, pLabel);
            for (int t = 0; t < TAPES; t++) {
                float s = step(t, k) / 35f;
                float x0 = l() + t * cw + 2, x1 = x0 + cw - 4;
                pFill.setColor(f.rule15);
                c.drawRect(x0, h * 0.25f, x1, h * 0.75f, pFill);
                pFill.setColor(accent);
                if (k == 14) { float mid = (x0 + x1) / 2, x = x0 + (x1 - x0) * s; c.drawRect(Math.min(mid, x), h * 0.25f, Math.max(mid, x) + 1, h * 0.75f, pFill); }
                else c.drawRect(x0, h * 0.25f, x0 + (x1 - x0) * s, h * 0.75f, pFill);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) getParent().requestDisallowInterceptTouchEvent(true);
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) {
                float cw = (getWidth() - l()) / 16f;
                int t = (int) ((e.getX() - l()) / cw);
                if (t < 0 || t > 15) return true;
                float fr = (e.getX() - l() - t * cw) / cw;
                int s = Math.max(0, Math.min(35, Math.round(fr * 35)));
                Native.event(CS, Native.EV_CMD, C_STEP, 0, 0, t, k, s, 0);
                table[t * SLOTS_C + k] = s;
                invalidate();
            }
            return true;
        }
    }

    // ------------------------------------------------------------------ sets page
    void buildSets(Grid g) {
        g.add(Btn.action(this, "save set as…", new Runnable() { public void run() { saveSetDialog(); } }), 0, 1, 8, 2);
        g.add(Btn.action(this, "load set…", new Runnable() { public void run() { loadSetDialog(); } }), 8, 1, 8, 2);
        Btn empty = Btn.action(this, "new empty set", null);
        empty.onTap = new Runnable() { public void run() { toast("long-press to clear all 16 tapes"); } };
        empty.onLong = new Runnable() { public void run() { for (int t = 0; t < TAPES; t++) { clearTape(t); Native.cmd(CS, C_RESETKNOBS, t); } } };
        g.add(empty, 16, 1, 8, 2);
        g.add(new SetInfo(this), 0, 3, 24, 13);
    }

    class SetInfo extends TView {
        final Paint row = Theme.mono(Theme.cur.ink, 13, false);
        SetInfo(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float y = Theme.px(22), lh = (getHeight() - Theme.px(30)) / 17f;
            c.drawText("tape · mode · knobs (0-z, the app's order) · sound · played by", 0, y, pLabel);
            for (int t = 0; t < TAPES; t++) {
                StringBuilder s = new StringBuilder();
                for (int k : ORDER) s.append(STEPS.charAt(Math.max(0, Math.min(35, Math.round(step(t, k))))));
                String n = cst[32 + t] > 0.5f ? (names[t] != null ? lc(names[t]) : "sound") : "empty";
                String ln = lanesOf(t);
                c.drawText(hex(t) + "  " + MODE_CH[Math.max(0, Math.min(3, mode(t)))] + "  " + s + "  " + n + (ln.length() > 0 ? "  ← " + ln : ""), 0, y + (t + 1) * lh, row);
            }
        }
    }

    // ------------------------------------------------------------------ loading / recording / persistence
    static File dir() { File d = new File(TafelApp.root, "Cassetter"); d.mkdirs(); return d; }

    void loadMenu(final int t) {
        selectTape(t);
        final String[] opts = { "record 1 bar (from the next 1)", "grab the last 4 s of the tap", "grab the last 10 s of the tap", "from a file…" };
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("tape " + hex(t)).setItems(opts, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) {
                if (w == 0) recordInput(t, 0, 1);
                else if (w < 3) grabTap(t, w == 1 ? 4 : 10);
                else pickFile(new FilePick() { public void picked(File f) { loadFile(t, f.getAbsolutePath(), f.getName()); } });
            }
        }).show();
    }

    /** what feeds cassetter's input: names of the apps routed into it (and the tap), "" when nothing does */
    String inputSources() {
        StringBuilder sb = new StringBuilder();
        if (Native.getRoute(Native.TAP, CS) > 0.001f && Tap.source != Tap.NONE) sb.append("the tap");
        for (int s = 1; s < 15; s++) {
            if (s == CS || !Native.exists(s) || !Native.isOn(s) || Native.getRoute(s, CS) <= 0.001f) continue;
            if (sb.length() > 0) sb.append(" + ");
            sb.append(HomeActivity.nameOf(s));
        }
        return sb.toString();
    }

    File newTapeFile(int t) {
        return new File(dir(), "tape-" + hex(t) + "-" + new SimpleDateFormat("MMdd-HHmmss", Locale.US).format(new Date()) + ".wav");
    }

    /** the tap's own 30 s history (whatever the rec source): the tap may have played before cassetter heard it */
    void grabTap(int t, float secs) {
        File f = newTapeFile(t);
        if (Tap.source == Tap.NONE) toast("the tap has no source yet - grabbed silence. Open TAP first.");
        if (!Native.tapSave(f.getAbsolutePath(), secs)) { toast("couldn't write " + f); return; }
        loadFile(t, f.getAbsolutePath(), String.format(Locale.US, "tap %.1f s", secs));
    }

    /**
     * Record cassetter's input (the kit / the tap / both, as chosen top left) onto tape t: secs > 0 = the last secs
     * (hold: rec); bars > 0 = exactly that many bars from the next downbeat. The module freezes its input history,
     * the screen reads it out in chunks into a WAV, lets the history run again and loads the WAV onto the tape.
     */
    void recordInput(final int t, final float secs, final int bars) {
        if (recBusy) { toast("already recording"); return; }
        if (inputSources().length() == 0) toast(recSource() == 1 ? "the tap has no source yet: open tap first" : "nothing is playing into cassetter yet");
        recBusy = true;
        armedBars = bars;
        final File f = newTapeFile(t);
        final String label = inputSources().length() > 0 ? inputSources() : "input";
        final float bpm = Math.max(30, Native.getParam(Native.MASTER, Native.MP_BPM));
        final long waitMs = bars > 0 ? (long) ((bars + 1) * 4 * 60000f / bpm) + 2000 : 1000;
        if (bars > 0) Native.cmd(CS, C_REC_BARS, bars);
        else Native.cmd(CS, C_REC_FREEZE, secs);
        new Thread(new Runnable() { public void run() {
            boolean ok = false;
            String err = "";
            float got = secs;
            try {
                long t0 = SystemClock.uptimeMillis();
                float[] stt = new float[110];
                while (SystemClock.uptimeMillis() - t0 < waitMs) {
                    Native.getState(CS, stt);
                    if (stt[101] > 0.5f) break;
                    Thread.sleep(10);
                }
                Native.getState(CS, stt);
                int frames = Math.round(stt[103]);
                if (stt[101] < 0.5f) throw new Exception(bars > 0 ? "the bar never came (is the clock running?)" : "nothing recorded yet");
                if (frames < 64) throw new Exception("nothing recorded yet");
                got = frames / 44100f;
                java.io.RandomAccessFile out = new java.io.RandomAccessFile(f, "rw");
                out.setLength(0);
                writeWavHeader(out, 0);
                float[] chunk = new float[8192 * 2];
                byte[] bytes = new byte[8192 * 4];
                int total = 0;
                float peak = 0;
                for (int c = 0; ; c++) {
                    int n = Native.readArray(CS, 1000 + c, chunk) / 2;
                    if (n <= 0) break;
                    for (int i = 0; i < n * 2; i++) {
                        float v = Math.max(-1f, Math.min(1f, chunk[i]));
                        peak = Math.max(peak, Math.abs(v));
                        int q = Math.round(v * 32767f);
                        bytes[2 * i] = (byte) q;
                        bytes[2 * i + 1] = (byte) (q >> 8);
                    }
                    out.write(bytes, 0, n * 4);
                    total += n;
                }
                writeWavHeader(out, total);
                out.close();
                ok = total > 0;
                if (peak < 1e-4f) err = "(silent: is anything playing into cassetter?)";
            } catch (Exception e) {
                err = String.valueOf(e.getMessage());
            } finally {
                Native.cmd(CS, C_REC_RESUME);
                recBusy = false;
            }
            final boolean fok = ok;
            final String ferr = err, name = bars > 0 ? String.format(Locale.US, "%s %d bar%s", label, bars, bars > 1 ? "s" : "") : String.format(Locale.US, "%s %.1f s", label, got);
            runOnUiThread(new Runnable() { public void run() {
                if (!fok) { toast("couldn't record: " + ferr); f.delete(); return; }
                if (ferr.length() > 0) toast(ferr);
                loadFile(t, f.getAbsolutePath(), name);
            } });
        } }, "cassetter-rec").start();
    }

    static void writeWavHeader(java.io.RandomAccessFile f, int frames) throws java.io.IOException {
        int data = frames * 4;
        java.nio.ByteBuffer b = java.nio.ByteBuffer.allocate(44).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        b.put("RIFF".getBytes("US-ASCII")).putInt(36 + data).put("WAVE".getBytes("US-ASCII"));
        b.put("fmt ".getBytes("US-ASCII")).putInt(16).putShort((short) 1).putShort((short) 2).putInt(44100).putInt(44100 * 4).putShort((short) 4).putShort((short) 16);
        b.put("data".getBytes("US-ASCII")).putInt(data);
        f.seek(0);
        f.write(b.array());
        f.seek(f.length() < 44 ? 44 : f.length());
    }

    void loadFile(final int t, final String path, final String name) {
        Player.decodeToSample(path, name, CS, t, new Player.Done() { public void done(final boolean ok, final String msg) {
            // (the screen may be gone by now: the tape still gets its sound, the state is saved for next time)
            runOnUiThread(new Runnable() { public void run() {
                if (ok) { paths[t] = path; names[t] = name; if (!isFinishing()) selectTape(t); save(new File(dir(), "state.json")); }
                else toast("couldn't load: " + msg);
            } });
        } });
    }

    void clearTape(int t) {
        Native.cmd(CS, C_CLEAR, t);
        paths[t] = null;
        names[t] = null;
    }

    /** factory styles: knob recipes (step per knob id, 0-z) applied to one tape, its sound stays */
    static final String[] STYLE_NAMES = { "as recorded", "tape loop", "pitched grains", "slow smear", "bitcrush stutter",
            "reverse wash", "tape echo", "octave up shimmer", "low thud", "wobbly lfo" };
    static final int[][][] STYLES = {
        {},
        { { 2, 35 }, { 3, 11 }, { 5, 6 } },
        { { 2, 3 }, { 5, 3 }, { 4, 25 }, { 16, 10 } },
        { { 2, 20 }, { 3, 2 }, { 15, 28 }, { 16, 20 }, { 12, 22 } },
        { { 8, 9 }, { 2, 1 }, { 5, 1 }, { 3, 20 } },
        { { 2, 24 }, { 3, 6 }, { 15, 16 }, { 16, 26 } },
        { { 9, 12 }, { 10, 22 }, { 18, 1 }, { 17, 0 } },
        { { 4, 27 }, { 2, 6 }, { 15, 10 }, { 16, 18 } },
        { { 4, 9 }, { 12, 6 }, { 13, 10 } },
        { { 3, 11 } },
    };

    void styleMenu(final int t) {
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("style for tape " + hex(t)).setItems(STYLE_NAMES, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) {
                Native.cmd(CS, C_RESETKNOBS, t);
                for (int[] kv : STYLES[w]) Native.event(CS, Native.EV_CMD, C_STEP, 0, 0, t, kv[0], kv[1], 0);
                if (w == 9) { // wobbly: an lfo on detune and grain size
                    Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, t, 4, 0, 2);
                    Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, t, 4, 1, 12);
                    Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, t, 4, 2, 6);
                    Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, t, 2, 0, 0);
                    Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, t, 2, 1, 8);
                    Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, t, 2, 2, 10);
                }
                if (w == 1 || w == 5) Native.event(CS, Native.EV_CMD, C_MODE, 0, 0, t, w == 1 ? 1 : 3, 0, 0);
                toast("tape " + hex(t) + ": " + STYLE_NAMES[w]);
            }
        }).show();
    }

    /** the 16 tapes: sound file, name, mode, knob steps, lfos */
    JSONArray tapesJson() throws Exception {
        Native.readArray(CS, 1, table);
        JSONArray ts = new JSONArray();
        for (int t = 0; t < TAPES; t++) {
            JSONObject j = new JSONObject();
            j.put("path", paths[t] == null ? "" : paths[t]);
            j.put("name", names[t] == null ? "" : names[t]);
            j.put("mode", mode(t));
            JSONArray s = new JSONArray(), l = new JSONArray();
            for (int k = 1; k < SLOTS_C; k++) {
                s.put(Math.round(step(t, k)));
                l.put(lfo(t, k, 0)); l.put(lfo(t, k, 1)); l.put(lfo(t, k, 2));
            }
            j.put("steps", s);
            j.put("lfo", l);
            ts.put(j);
        }
        return ts;
    }

    /** cassetter's set file (Tafel/Cassetter/state.json and sets/*.json, the format the cassetter screen used) */
    JSONObject toJson() throws Exception {
        JSONObject o = new JSONObject();
        o.put("tapes", tapesJson());
        o.put("volume", (double) CP("volume").get());
        o.put("rvbdecay", (double) CP("rvbdecay").get());
        return o;
    }

    void save(File f) {
        try {
            FileOutputStream out = new FileOutputStream(f);
            out.write(toJson().toString(1).getBytes("UTF-8"));
            out.close();
        } catch (Exception ignored) {}
    }

    void restore(File f, boolean onlyIfEmpty) {
        try {
            if (!f.exists()) return;
            if (onlyIfEmpty) { for (int t = 0; t < TAPES; t++) if (cst[32 + t] > 0.5f) return; }
            JSONObject o = new JSONObject(Presets.read(new FileInputStream(f)));
            restoreTapes(o.getJSONArray("tapes"));
            CP("volume").set((float) o.optDouble("volume", 0));
            CP("rvbdecay").set((float) o.optDouble("rvbdecay", 17));
        } catch (Exception e) { toast("couldn't read " + f.getName()); }
    }

    /** knobs, lfos, modes and sounds of the 16 tapes (a tape that already holds that file keeps it, no reload) */
    void restoreTapes(JSONArray ts) throws Exception {
        for (int t = 0; t < Math.min(TAPES, ts.length()); t++) {
            JSONObject j = ts.getJSONObject(t);
            JSONArray s = j.getJSONArray("steps"), l = j.getJSONArray("lfo");
            for (int k = 1; k < SLOTS_C && k - 1 < s.length(); k++) {
                Native.event(CS, Native.EV_CMD, C_STEP, 0, 0, t, k, s.getInt(k - 1), 0);
                for (int q = 0; q < 3 && (k - 1) * 3 + q < l.length(); q++) Native.event(CS, Native.EV_CMD, C_LFO, 0, 0, t, k, q, l.getInt((k - 1) * 3 + q));
            }
            Native.event(CS, Native.EV_CMD, C_MODE, 0, 0, t, j.optInt("mode", 0), 0, 0);
            String path = j.optString("path", "");
            if (path.length() > 0 && path.equals(paths[t]) && cst[32 + t] > 0.5f) continue; // already on the tape
            Native.cmd(CS, C_CLEAR, t);
            paths[t] = null; names[t] = null;
            if (path.length() > 0 && new File(path).exists()) {
                final int tt = t;
                final String p = path, n = j.optString("name", new File(path).getName());
                Player.decodeToSample(p, n, CS, tt, new Player.Done() { public void done(boolean ok, String msg) { if (ok) { paths[tt] = p; names[tt] = n; } } });
            }
        }
    }

    File setsDir() { File d = new File(dir(), "sets"); d.mkdirs(); return d; }

    void saveSetDialog() {
        final EditText e = new EditText(this);
        e.setSingleLine();
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("set name").setView(e)
            .setPositiveButton("save", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                String n = e.getText().toString().trim().replaceAll("[^A-Za-z0-9 _\\-]", "_");
                if (n.length() == 0) return;
                save(new File(setsDir(), n + ".json"));
                toast("saved set " + n);
            } }).setNegativeButton("cancel", null).show();
    }

    void loadSetDialog() {
        final String[] l = setsDir().list();
        if (l == null || l.length == 0) { toast("no sets saved yet"); return; }
        Arrays.sort(l);
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_LIGHT).setTitle("load a set").setItems(l, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) { restore(new File(setsDir(), l[w]), false); toast("loaded " + l[w]); }
        }).show();
    }

    // ------------------------------------------------------------------ presets: one preset holds both
    // {"params": {kit}, "cassetter": {"params": {...}, "tapes": [...]}} in Tafel/Presets/13: kt1's factory and older
    // kit-only presets (no "cassetter") load too and leave the tapes alone.
    @Override protected JSONObject presetCapture() {
        JSONObject o = Presets.capture(KIT);
        try {
            JSONObject c = Presets.capture(CS);
            c.put("tapes", tapesJson());
            o.put("cassetter", c);
        } catch (Exception ignored) {}
        return o;
    }

    @Override protected void presetApply(JSONObject o) {
        Presets.apply(KIT, o);
        JSONObject c = o.optJSONObject("cassetter");
        if (c == null) return;
        Presets.apply(CS, c);
        JSONArray ts = c.optJSONArray("tapes");
        if (ts != null) try { restoreTapes(ts); } catch (Exception e) { toast("couldn't load the tapes of this preset"); }
    }

    @Override protected void presetInit() {
        Presets.init(KIT);
        Presets.init(CS);
        for (int t = 0; t < TAPES; t++) { Native.cmd(CS, C_RESETKNOBS, t); Native.event(CS, Native.EV_CMD, C_MODE, 0, 0, t, 0, 0, 0); }
    }

    @Override public void onPresetLoaded() {
        String n = bar.preset;
        for (int k = 0; k < GROOVES.length; k++) if (GROOVES[k].equals(n)) Native.cmd(KIT, 20 + k);
        editT = -1;
        super.onPresetLoaded();
    }

    @Override public String[] help() {
        return new String[] {
            "top left — what a tape records: the kit, the tap, or both",
            "pads (kit pages) — tap to play and select a voice; a fuller touch plays louder",
            "steps — tap on/off, drag to paint a lane, hold a step for velocity · probability · micro · ratchet",
            "lane name — tap to select the voice, hold to mute it; → 3 under it: the lane plays tape 3",
            "voice · groove · fx — the selected voice, swing / grooves / dice, dub + room",
            "lanes — give any lane a tape (– none); drum / no drum: the lane plays its drum too or only the tape",
            "tapes — 16 pads: tap plays (o once · l loop while held · r reverse · q rev loop), the reel scrubs",
            "hold: rec — records while you hold · rec 1 bar / 2 bars — exactly from the next downbeat",
            "knobs · mixer · sets — 36 steps per knob with an lfo, one knob over all tapes, save / load all 16 tapes",
            "presets — one preset holds the kit and the tapes (sounds, knobs, modes)",
        };
    }
}
