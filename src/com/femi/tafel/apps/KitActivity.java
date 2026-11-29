package com.femi.tafel.apps;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.TafelApp;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.io.File;
import java.io.FileOutputStream;
import java.util.Locale;

/**
 * kt1 kit (faltung's microhouse drum machine): eight pads on the left, the selected voice on the right
 * (pages voice / groove / fx), the 16-step x 8-lane grid underneath, pattern slots a1..a8 and run.
 */
public class KitActivity extends BaseActivity {
    static final int M = Native.KIT;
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

    int sel;               // selected voice
    int editT = -1, editS = -1; // step being edited (long-press)
    final float[] pat = new float[768];

    @Override public int mod() { return M; }
    @Override public String title() { return "kit"; }
    @Override public String[] pages() { return new String[] { "voice", "groove", "fx" }; }

    String v(String s) { return "v" + (sel + 1) + "_" + s; }

    @Override public void build(Grid g) {
        g.add(new Pads(this), 0, 0, 8, 8);
        addTabs(g, 8, 0, 8, 1);
        if (editT >= 0) buildStepEdit(g);
        else if (page == 0) buildVoice(g);
        else if (page == 1) buildGroove(g);
        else buildFx(g);
        g.add(new Steps(this), 0, 8, 24, 7);
        Seg pats = new Seg(this, P("pattern"), "a1", "a2", "a3", "a4", "a5", "a6", "a7", "a8");
        pats.title = null;
        g.add(pats, 0, 15, 12, 1);
        Btn run = Btn.toggle(this, P("run"), "run");
        g.add(run, 12, 15, 3, 1);
        g.add(Btn.action(this, "copy", new Runnable() { public void run() { Native.cmd(M, 7); toast("pattern copied"); } }), 15, 15, 3, 1);
        g.add(Btn.action(this, "paste", new Runnable() { public void run() { Native.cmd(M, 8); } }), 18, 15, 3, 1);
        Btn clr = Btn.action(this, "clear", new Runnable() { public void run() { toast("hold to clear the pattern"); } });
        clr.onLong = new Runnable() { public void run() { Native.cmd(M, 9); toast("pattern cleared"); } };
        g.add(clr, 21, 15, 3, 1);
    }

    void buildVoice(Grid g) {
        Seg model = new Seg(this, P(v("model")), MODELS[sel]);
        model.title = null;
        g.add(model, 16, 0, 8, 1);
        // 8 rows in the 7 grid rows above the steps: a sub-grid of 4 x 8
        Grid sub = new Grid(this, 4, 8);
        sub.gap = com.femi.tafel.ui.Theme.px(10);
        for (int s = 0; s < 8; s++) sub.add(new Fader(this, P(v(SLOTS[sel][s]))), 0, s, 2, 1).labelOverride = SLOTS[sel][s];
        String[] right = { "level", "pan", "vel", "len", "prob", "shift" };
        for (int i = 0; i < right.length; i++) sub.add(new Fader(this, P(v(right[i]))), 2, i, 2, 1);
        sub.add(Btn.toggle(this, P(v("mute")), "mute"), 2, 6, 2, 1);
        sub.add(Btn.action(this, "dice lane", new Runnable() { public void run() { Native.cmd(M, 12, sel); } }), 2, 7, 2, 1);
        g.add(sub, 8, 1, 16, 7);
    }

    void buildGroove(Grid g) {
        g.add(new Fader(this, P("swing")), 8, 1, 8, 1);
        g.add(new Fader(this, P("micro")), 8, 2, 8, 1);
        g.add(new Fader(this, P("master")), 8, 3, 8, 1);
        g.add(new Fader(this, P(v("len"))), 8, 4, 8, 1).labelOverride = IDS[sel] + " length";
        g.add(new Fader(this, P(v("prob"))), 8, 5, 8, 1).labelOverride = IDS[sel] + " probability";
        g.add(new Fader(this, P(v("shift"))), 8, 6, 8, 1).labelOverride = IDS[sel] + " shift";
        g.add(Btn.action(this, "‹ rotate", new Runnable() { public void run() { Native.cmd(M, 13, sel, -1, 0, 0); } }), 8, 7, 4, 1);
        g.add(Btn.action(this, "rotate ›", new Runnable() { public void run() { Native.cmd(M, 13, sel, 1, 0, 0); } }), 12, 7, 4, 1);
        TView lab = new TView(this) { @Override protected void onDraw(Canvas c) { leftText(c, "grooves (into this pattern)", 0, getHeight() / 2f, pLabel); } };
        g.add(lab, 16, 1, 8, 1);
        for (int k = 0; k < GROOVES.length; k++) {
            final int kk = k;
            g.add(Btn.action(this, GROOVES[k], new Runnable() { public void run() { Native.cmd(M, 20 + kk); toast("groove: " + GROOVES[kk]); } }), 16, 2 + k, 8, 1);
        }
        g.add(Btn.action(this, "dice " + IDS[sel], new Runnable() { public void run() { Native.cmd(M, 12, sel); } }), 16, 6, 4, 1);
        Btn cl = Btn.action(this, "clear " + IDS[sel], new Runnable() { public void run() { Native.cmd(M, 10, sel); } });
        g.add(cl, 20, 6, 4, 1);
        g.add(Btn.toggle(this, P(v("mute")), "mute " + IDS[sel]), 16, 7, 8, 1);
    }

    void buildFx(Grid g) {
        Seg t = new Seg(this, P("dubtime"), "1/16", "1/8", "1/8.", "1/4", "1/4.", "1/2");
        g.add(t, 8, 1, 8, 2);
        g.add(new Fader(this, P("dubfb")), 8, 3, 8, 1);
        g.add(new Fader(this, P("dubtone")), 8, 4, 8, 1);
        g.add(new Fader(this, P("roomsize")), 8, 5, 8, 1);
        g.add(new Fader(this, P("fxret")), 8, 6, 8, 1);
        // the selected voice's sends (tap a pad to pick another voice)
        TView lab = new TView(this) { @Override protected void onDraw(Canvas c) { leftText(c, IDS[sel] + " sends · tap a pad for another voice", 0, getHeight() / 2f, pLabel); } };
        g.add(lab, 16, 1, 8, 1);
        Fader d = new Fader(this, P(v("dub")));
        d.labelOverride = IDS[sel] + " → dub";
        g.add(d, 16, 2, 8, 2);
        Fader r = new Fader(this, P(v("room")));
        r.labelOverride = IDS[sel] + " → room";
        g.add(r, 16, 4, 8, 2);
    }

    void buildStepEdit(Grid g) {
        g.add(new StepEdit(this), 8, 1, 16, 6);
        Btn done = Btn.action(this, "done", new Runnable() { public void run() { editT = -1; rebuild(); } });
        done.primary = true;
        g.add(done, 16, 7, 8, 1);
        TView lab = new TView(this) { @Override protected void onDraw(Canvas c) {
            leftText(c, IDS[editT] + " · step " + (editS + 1), 0, getHeight() / 2f, pValue);
        } };
        g.add(lab, 8, 7, 8, 1);
    }

    @Override public void onPresetLoaded() {
        String n = bar.preset;
        for (int k = 0; k < GROOVES.length; k++) if (GROOVES[k].equals(n)) Native.cmd(M, 20 + k);
        super.onPresetLoaded();
    }

    @Override public void onTick() { Native.readArray(M, 11, pat); }

    @Override protected void onPause() { saveBank(); super.onPause(); }

    /** faltung's bank text: "pattern lane step on vel micro prob ratchet slice rev curve" per used step */
    void saveBank() {
        float[] all = new float[768 * 8];
        int n = Native.readArray(M, 10, all);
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

    void select(int v) {
        if (v == sel) return;
        sel = v;
        rebuild();
    }

    @Override public String[] help() {
        return new String[] {
            "pads — tap to play and select a voice; a fuller touch plays louder",
            "steps — tap a step on/off, drag across to paint a lane",
            "hold a step — its velocity, probability, micro-timing and ratchet",
            "lane name — tap to select the voice, hold to mute it",
            "voice — the selected voice's model and its eight sliders, level, pan, velocity, length, probability, shift",
            "groove — swing, micro range, master, factory grooves, dice / clear / rotate a lane",
            "fx — dub delay + room, a send per voice",
            "a1..a8 — patterns; copy / paste / clear (hold); run follows the tafel tempo",
            "seaflake grid — notes 36..43 (c2..g2) play bd1..cl8",
        };
    }

    // ----------------------------------------------------------------------------------- pads
    class Pads extends TView {
        final Paint tn = Theme.mono(Theme.INK_LIGHT, 15, true), ts = Theme.mono(Theme.alpha(Theme.INK_LIGHT, 0.62f), 11, false);
        final int[] down = new int[16];
        Pads(Context c) { super(c); java.util.Arrays.fill(down, -1); }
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
                c.drawText(NAMES[i] + " · " + MODELS[i][Math.max(0, Math.min(3, Math.round(Param.of(M, "v" + (i + 1) + "_model").get())))], l + Theme.px(12), t + Theme.px(42), ts);
                boolean muted = Param.of(M, "v" + (i + 1) + "_mute").on();
                if (muted) c.drawText("muted", l + w - Theme.px(56), t + Theme.px(24), ts);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) {
                int i = e.getActionIndex();
                int pad = at(e.getX(i), e.getY(i));
                float vel = Math.max(0.3f, Math.min(1f, 0.45f + e.getSize(i) * 3f));
                Native.noteOn(M, 900 + e.getPointerId(i), 36 + pad, vel, 0);
                select(pad);
            }
            return true;
        }
    }

    // ----------------------------------------------------------------------------------- step grid
    class Steps extends TView {
        final Paint lab = Theme.mono(Theme.cur.ink, 13, true), small = Theme.mono(Theme.cur.dim, 10, false);
        int paintLane = -1, lastS = -1;
        boolean paintOn;
        float downX, downY;
        long downAt;
        boolean moved, longDone;
        int downT, downS;
        final Runnable longPress = new Runnable() { public void run() {
            if (moved) return;
            longDone = true;
            if (downS < 0) { // lane name held: mute
                Param m = Param.of(M, "v" + (downT + 1) + "_mute");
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
                boolean muted = Param.of(M, "v" + (t + 1) + "_mute").on();
                if (t == sel) { pFill.setColor(f.tint2); c.drawRect(0, y, L - gap, y + ch, pFill); }
                lab.setColor(muted ? f.dim : f.ink);
                leftText(c, IDS[t], Theme.px(6), y + ch / 2, lab);
                int len = Math.round(Param.of(M, "v" + (t + 1) + "_len").get());
                int play = Math.round(st[t]);
                for (int s = 0; s < 16; s++) {
                    float x = L + s * cw;
                    int o = (t * 16 + s) * 6;
                    boolean on = pat[o] > 0.5f;
                    boolean inLen = s < len;
                    // beat shading every 4
                    if ((s / 4) % 2 == 0) { pFill.setColor(f.rule15); c.drawRect(x, y + gap, x + cw - gap, y + ch - gap, pFill); }
                    if (on) {
                        float vel = pat[o + 1], prob = pat[o + 2];
                        int col = Theme.alpha(COL[t], inLen ? (0.45f + 0.55f * vel) : 0.3f);
                        pFill.setColor(col);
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
                            if (downS >= 0) { Native.cmd(M, 2, downT, downS, paintOn ? 1 : 0, 0.8f); setLocal(downT, downS, paintOn); }
                        }
                        if (paintLane >= 0 && s >= 0 && s != lastS) {
                            Native.cmd(M, 2, paintLane, s, paintOn ? 1 : 0, 0.8f);
                            setLocal(paintLane, s, paintOn);
                            lastS = s;
                            invalidate();
                        }
                    }
                    return true;
                case MotionEvent.ACTION_UP:
                    removeCallbacks(longPress);
                    if (!moved && !longDone) {
                        if (downS < 0) { select(downT); Native.noteOn(M, 950, 36 + downT, 0.8f, 0); }
                        else { Native.cmd(M, 1, downT, downS, 0, 0); setLocal(downT, downS, paintOn); if (editT >= 0) { editT = downT; editS = downS; rebuild(); } }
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

        void setLocal(int t, int s, boolean on) { int o = (t * 16 + s) * 6; pat[o] = on ? 1 : 0; if (on && pat[o + 1] < 0.05f) pat[o + 1] = 0.8f; if (on && pat[o + 2] < 0.01f) pat[o + 2] = 1; }
    }

    // ----------------------------------------------------------------------------------- one step's details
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
                case 2: return String.format(Locale.US, "%+.0f ms", pat[o + 3] * Param.of(M, "micro").get());
                case 3: return "×" + Math.round(pat[o + 4]);
                default: { int cv = Math.round(pat[o + 5]); return cv == 0 ? "even" : (cv > 0 ? "in " + cv : "out " + -cv); }
            }
        }
        @Override protected void onDraw(Canvas c) {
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
            float w = getWidth(), rh = getHeight() / rows.length, L = Theme.px(110), R = w - Theme.px(90);
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) { getParent().requestDisallowInterceptTouchEvent(true); dragRow = Math.max(0, Math.min(rows.length - 1, (int) (e.getY() / rh))); }
            if ((a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_MOVE) && dragRow >= 0) {
                float n = Math.max(0, Math.min(1, (e.getX() - L) / (R - L)));
                int o = (editT * 16 + editS) * 6;
                switch (dragRow) {
                    case 0: pat[o + 1] = Math.max(0.05f, n); Native.cmd(M, 6, editT, editS, pat[o + 1], 0); break;
                    case 1: pat[o + 2] = n; Native.cmd(M, 3, editT, editS, n, 0); break;
                    case 2: pat[o + 3] = n * 2 - 1; Native.cmd(M, 4, editT, editS, pat[o + 3], 0); break;
                    case 3: pat[o + 4] = 1 + Math.round(n * 3); Native.cmd(M, 5, editT, editS, pat[o + 4], 0); break;
                    default: pat[o + 5] = Math.round(n * 14) - 7; Native.cmd(M, 14, editT, editS, pat[o + 5], 0); break;
                }
                if (pat[o] < 0.5f) { pat[o] = 1; Native.cmd(M, 2, editT, editS, 1, 0); }
                invalidate();
            }
            if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) dragRow = -1;
            return true;
        }
    }
}
