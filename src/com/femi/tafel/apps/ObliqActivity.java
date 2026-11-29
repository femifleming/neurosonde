package com.femi.tafel.apps;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Keys;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import com.femi.tafel.ui.XYPad;

/**
 * oq0 obliqsound: the poly synth with a pin matrix. Pages: play · source · polygon · odessa · lester ·
 * sampler · lfo · matrix · swarm · fx. Every page keeps a keyboard at the bottom so you hear what you change.
 */
public class ObliqActivity extends BaseActivity {
    static final int M = Native.OBLIQ;
    static int octave = 3, scale = 0, layout = Keys.PIANO;
    static boolean glide = false;

    static final String[] SRC = { "none", "lfo 1", "lfo 2", "mod env", "amp env", "velocity", "key", "pad x", "pressure", "random",
        "chaos", "nature", "follower", "output", "boid x", "boid y", "lorenz x", "lorenz y", "lorenz z", "pad y" };
    static final String[] DST = { "none", "pch", "cut", "res", "pw", "fld", "fm", "sub", "noi", "rsn", "dtn", "amp", "pan", "l1r", "l2r",
        "dly", "rev", "p.or", "p.te", "p.rl", "p.oa", "p.lv", "p.fd", "o.pa", "o.tl", "o.tn", "o.dn", "o.wp", "o.pk", "o.lv",
        "f.ps", "f.sz", "f.lv", "b.ct", "l.md", "l.mx", "l.gn" };
    static final String[] DST_LONG = { "none", "pitch", "cutoff", "resonance", "pulse width", "fold", "fm", "sub", "noise", "resonate", "detune",
        "amp", "pan", "lfo 1 rate", "lfo 2 rate", "delay", "reverb", "poly order", "poly teeth", "poly roll", "poly op amt", "poly level", "poly fold",
        "ode partials", "ode tilt", "ode tension", "ode density", "ode warp", "ode peaking", "ode level", "field pos", "field size", "field level",
        "b cutoff", "lester mode", "lester mix", "lester gain" };
    static final String[] SCENES = { "wind", "birds", "beach", "geyser", "forest", "water", "thunder", "night", "your sound" };
    static final String[] CHORDS = { "unison", "octaves", "fifths", "sus", "major", "minor", "maj7", "min7", "add9", "quartal", "cluster", "whole tone" };
    static final String[] DLY = { "1/32", "1/16 t", "1/16", "1/8 t", "1/8", "3/16", "1/4", "3/8", "1/2" };
    static final String[] SHAPES = { "sine", "tri", "saw", "square", "s&h", "smooth" };

    @Override public int mod() { return M; }
    @Override public String title() { return "obliqsound"; }
    @Override public String[] pages() { return new String[] { "play", "source", "polygon", "odessa", "lester", "sampler", "lfo", "matrix", "swarm", "fx" }; }

    Keys keys;

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 24, 1);
        switch (page) {
            case 1: buildSource(g); break;
            case 2: buildPoly(g); break;
            case 3: buildOde(g); break;
            case 4: buildLester(g); break;
            case 5: buildSampler(g); break;
            case 6: buildLfo(g); break;
            case 7: buildMatrix(g); break;
            case 8: buildSwarm(g); break;
            case 9: buildFx(g); break;
            default: buildPlay(g); break;
        }
    }

    // ---------------------------------------------------------------- keyboard
    void addKeys(Grid g, int row, int rows) {
        keys = new Keys(this, M);
        keys.base = octave * 12 + 12;
        keys.octaves = 2;
        keys.scale = scale;
        keys.layout = layout;
        keys.glide = glide;
        g.add(new PartialsActivity.KeyBed(this), 0, row, 21, rows);
        g.add(keys, 0, row, 21, rows);
        g.add(Btn.action(this, "oct +", new Runnable() { public void run() { if (octave < 7) { octave++; keys.base = octave * 12 + 12; keys.invalidate(); } } }), 21, row, 3, rows / 2);
        g.add(Btn.action(this, "oct −", new Runnable() { public void run() { if (octave > 0) { octave--; keys.base = octave * 12 + 12; keys.invalidate(); } } }), 21, row + rows / 2, 3, rows - rows / 2);
    }

    void addKeyOptions(Grid g, int c, int r, int w) {
        final Btn gl = new Btn(this, "glide");
        gl.check = true;
        gl.toggled = glide;
        gl.onTap = new Runnable() { public void run() { glide = !glide; gl.toggled = glide; if (keys != null) keys.glide = glide; gl.invalidate(); } };
        g.add(gl, c, r, 4, 1);
        Seg lay = new Seg(this, null, new String[] { "piano", "rows" }, new Seg.Pick() { public void pick(int i) { layout = i == 0 ? Keys.PIANO : Keys.ISO; rebuild(); } });
        lay.index = layout == Keys.PIANO ? 0 : 1;
        g.add(lay, c + 4, r, 5, 1);
        final Btn sc = new Btn(this, "scale · " + PartialsActivity.SCALE_SHORT[scale]);
        sc.onTap = new Runnable() { public void run() {
            scale = (scale + 1) % PartialsActivity.SCALE_SHORT.length;
            sc.text = "scale · " + PartialsActivity.SCALE_SHORT[scale];
            if (keys != null) { keys.scale = scale; keys.invalidate(); }
            sc.invalidate();
        } };
        g.add(sc, c + 9, r, Math.max(4, w - 9), 1);
    }

    Fader F(String n) { return new Fader(this, P(n)); }
    Fader V(String n) { return new Fader(this, P(n), true); }

    // ---------------------------------------------------------------- play
    void buildPlay(Grid g) {
        XYPad xy = new XYPad(this, P("padx"), P("pady"));
        g.add(xy, 0, 1, 8, 8);
        g.add(F("LPFreq"), 8, 1, 8, 1);
        g.add(F("Res"), 16, 1, 8, 1);
        g.add(F("aMode"), 8, 2, 8, 1);
        g.add(F("mod"), 16, 2, 8, 1);
        g.add(F("ampVCO"), 8, 3, 8, 1);
        g.add(F("pLevel"), 16, 3, 8, 1);
        g.add(F("oLevel"), 8, 4, 8, 1);
        g.add(F("noise"), 16, 4, 8, 1);
        g.add(F("AmpSamp"), 8, 5, 8, 1);
        g.add(F("fVoice"), 16, 5, 8, 1);
        g.add(F("bDepth"), 8, 6, 8, 1);
        g.add(F("lDepth"), 16, 6, 8, 1);
        g.add(F("reverb"), 8, 7, 8, 1);
        g.add(F("volume"), 16, 7, 8, 1);
        Seg w = new Seg(this, P("waveform"), "tri", "pulse", "saw", "sine");
        w.title = null;
        g.add(w, 8, 8, 8, 1);
        g.add(F("VCAinit"), 16, 8, 8, 1);
        addKeyOptions(g, 0, 9, 24);
        addKeys(g, 10, 6);
    }

    // ---------------------------------------------------------------- source
    void buildSource(Grid g) {
        Seg w = new Seg(this, P("waveform"), "triangle", "pulse", "saw", "sine");
        g.add(w, 0, 1, 12, 2);
        Seg o = new Seg(this, P("octave"), "−2", "−1", "0", "+1", "+2");
        g.add(o, 12, 1, 12, 2);
        String[] l = { "VCO", "pw", "detune", "uni", "drift", "spread", "sub", "fm", "fmRatio", "fold", "ampVCO", "noise", "tone", "resonate",
            "velAmt", "glide", "pEnv", "vib", "VCAinit" };
        int i = 0;
        for (String n : l) { g.add(F(n), (i % 3) * 8, 3 + i / 3, 8, 1); i++; }
        g.add(Btn.toggle(this, P("sub2"), "sub two octaves down"), (i % 3) * 8, 3 + i / 3, 8, 1);
        addKeys(g, 11, 5);
    }

    // ---------------------------------------------------------------- polygon
    void buildPoly(Grid g) {
        g.add(new PolyView(this), 0, 1, 9, 9);
        String[] l = { "pLevel", "pTune", "pOrder", "pTeeth", "pRoll", "pRatio", "pAmt", "pFM", "pWidth", "pFold", "pPhase", "pSlew", "pSpin" };
        int i = 0;
        for (String n : l) { g.add(F(n), i % 2 == 0 ? 9 : 16, 1 + i / 2, i % 2 == 0 ? 7 : 8, 1); i++; }
        g.add(Btn.toggle(this, P("pCycle"), "cycle"), 16, 7, 8, 1);
        g.add(Btn.toggle(this, P("pRegular"), "regular"), 9, 8, 7, 1);
        g.add(Btn.toggle(this, P("pSnap"), "op ratio snap"), 16, 8, 8, 1);
        addKeys(g, 10, 6);
    }

    /** the polygon this voice traces, drawn as a trail of small squares (no lines) */
    class PolyView extends TView {
        PolyView(Context c) { super(c); }
        float t;
        @Override public boolean tick() { t += 0.004f; return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            float order = Math.max(2.05f, Math.min(32, P("pOrder").get()));
            float teeth = P("pTeeth").get(), roll = P("pRoll").get(), amt = P("pAmt").get(), skew = P("pPhase").get();
            float ratio = P("pRatio").get();
            if (P("pSnap").on()) ratio = ratio < 0.75f ? 0.5f : Math.round(ratio);
            double pin = Math.PI / order;
            double tmax = Math.max(0, Math.PI / 2 - pin - 0.07);
            double T = teeth * tmax;
            float cx = w / 2, cy = h / 2, R = Math.min(w, h) * 0.42f;
            int n = 96;
            float s = Theme.px(3f);
            pFill.setColor(f.ink);
            for (int i = 0; i < n; i++) {
                double ph = (double) i / n;
                double op = ph * ratio;
                double th = ph + amt * Math.sin(2 * Math.PI * op) * 0.3;
                double fr = th * order; fr -= Math.floor(fr);
                double den = Math.max(0.04, Math.min(1, Math.cos(2 * pin * fr - pin + T)));
                double P = Math.cos(pin + T) / den;
                double ang = 2 * Math.PI * (th + roll + t * 0.2);
                float x = (float) (P * Math.cos(ang)), y = (float) (P * Math.sin(ang + skew * Math.PI * 0.5));
                c.drawRect(cx + x * R - s, cy - y * R - s, cx + x * R + s, cy - y * R + s, pFill);
            }
            leftText(c, "order " + String.format("%.2f", order) + " · teeth " + String.format("%.2f", teeth), Theme.px(6), Theme.px(10), pLabel);
        }
    }

    // ---------------------------------------------------------------- odessa
    void buildOde(Grid g) {
        g.add(new OdeView(this), 0, 1, 9, 5);
        g.add(new Gates(this), 0, 6, 9, 1);
        g.add(new PartialsActivity.Stepper(this, P("oChord"), CHORDS, "hel chord"), 0, 7, 9, 2);
        Seg v = new Seg(this, P("oVoices"), "1 voice", "3 voices", "5 voices");
        v.title = null;
        g.add(v, 0, 9, 9, 1);
        String[] l = { "oLevel", "oPart", "oTilt", "oTension", "oDens", "oWarp", "oPeak", "oFund", "oWidth", "oSpread", "oTune", "oFine", "oBank", "oFactor" };
        int i = 0;
        for (String n : l) { g.add(F(n), i % 2 == 0 ? 9 : 16, 1 + i / 2, i % 2 == 0 ? 7 : 8, 1); i++; }
        Seg fw = new Seg(this, P("oFundWave"), "sine fundamental", "square fundamental");
        fw.title = null;
        g.add(fw, 9, 8, 15, 1);
        g.add(Btn.action(this, "use odessa alone", new Runnable() { public void run() {
            P("oLevel").set(0.9f); P("ampVCO").set(0); P("noise").set(0); P("pLevel").set(0);
        } }), 9, 9, 15, 1);
        addKeys(g, 10, 6);
    }

    /** the partial amplitudes the bank will play (computed here from the same formula) */
    class OdeView extends TView {
        OdeView(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            int count = Math.round(P("oPart").get());
            float tilt = P("oTilt").get(), ten = P("oTension").get(), dens = P("oDens").get(), warp = P("oWarp").get(), peak = P("oPeak").get();
            int bank = Math.round(P("oBank").get()), L = Math.abs(bank), Lg = Math.max(1, L), mask = Math.round(P("oGates").get());
            ten = ten > 0.04f ? (ten - 0.04f) / 0.96f : (ten < -0.04f ? (ten + 0.04f) / 0.96f : 0);
            double gam = 3 * Math.pow(1 - tilt, 1.585), qx = 0.15 * Math.pow(30, peak), P2 = dens > 0.001f ? 2 / dens : 0, a = 1 / (1 + 3 * warp), c512 = Math.pow(512, 1 - a);
            int n = 64;
            float bw = w / n;
            for (int q = 1; q <= Math.min(n, count); q++) {
                double r = q == 1 ? 1 : Math.max(0.05, Math.abs(1 + (q - 1) * (1 + ten * 0.06 * (q - 1))));
                double comb = 1;
                if (P2 > 0) { double ar = Math.PI * c512 * Math.pow(r, a) / P2; comb = Math.pow(Math.abs(Math.sin(ar) / ar), qx); }
                double amp = Math.pow(q, -gam) * comb;
                boolean inB = false;
                if (q >= 2) {
                    int gi = Math.min(7, (q - 2) / Lg);
                    if (((mask >> gi) & 1) == 0) amp = 0;
                    if (L > 0) inB = ((q - 2) / L) % 2 == 0;
                }
                float bh = (float) Math.min(1, Math.sqrt(amp)) * (h - Theme.px(20));
                pFill.setColor(inB ? accent : f.ink);
                c.drawRect((q - 1) * bw + 1, h - bh, q * bw - 1, h, pFill);
            }
            leftText(c, "partials · bank a ink · bank b colour", Theme.px(6), Theme.px(10), pLabel);
        }
    }

    /** the eight group gates of the odessa bank, as square toggles */
    class Gates extends TView {
        Gates(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = w / 8;
            int mask = Math.round(P("oGates").get());
            for (int i = 0; i < 8; i++) {
                boolean on = ((mask >> i) & 1) != 0;
                if (on) skewFill(c, i * cw + 3, 2, (i + 1) * cw - 3, h - 2, 0, f.ink);
                else skewLine(c, i * cw + 3, 2, (i + 1) * cw - 3, h - 2, 0, f.ink, 1.2f);
                pValue.setColor(on ? f.ground : f.ink);
                centerText(c, String.valueOf(i + 1), i * cw + cw / 2, h / 2, pValue);
            }
            pValue.setColor(f.ink);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_UP) {
                int i = Math.max(0, Math.min(7, (int) (e.getX() / getWidth() * 8)));
                int mask = Math.round(P("oGates").get());
                P("oGates").set(mask ^ (1 << i));
                invalidate();
            }
            return true;
        }
    }

    // ---------------------------------------------------------------- lester
    void buildLester(Grid g) {
        Seg l = new Seg(this, P("link"), "link off", "a controls b", "series", "4-pole", "stereo");
        g.add(l, 0, 1, 16, 2);
        g.add(F("lMix"), 16, 1, 8, 2);
        g.add(new Readout(this), 0, 3, 24, 1);
        String[] a = { "LPFreq", "Res", "aMode", "aGain", "mod" }, b = { "bCut", "bRes", "bMode", "bGain" };
        for (int i = 0; i < a.length; i++) g.add(F(a[i]), 0, 4 + i, 12, 1);
        for (int i = 0; i < b.length; i++) g.add(F(b[i]), 12, 4 + i, 12, 1);
        g.add(Btn.action(this, "randomize filters", new Runnable() { public void run() {
            java.util.Random r = new java.util.Random();
            for (String n : new String[] { "LPFreq", "Res", "aMode", "aGain", "bCut", "bRes", "bMode", "bGain" }) P(n).setNorm(r.nextFloat());
            P("link").set(1 + r.nextInt(5));
        } }), 12, 8, 12, 1);
        g.add(F("FAtt"), 0, 9, 6, 1);
        g.add(F("FDec"), 6, 9, 6, 1);
        g.add(F("FSus"), 12, 9, 6, 1);
        g.add(F("FRel"), 18, 9, 6, 1);
        addKeys(g, 10, 6);
    }

    static final String[] MODES = { "low pass", "band pass", "high pass", "notch", "comb" };

    class Readout extends TView {
        Readout(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        String mode(float m) { int i = Math.max(0, Math.min(4, (int) m)); float f = m - i; return i < 4 && f > 0.05f ? MODES[i] + " › " + MODES[i + 1] : MODES[i]; }
        @Override protected void onDraw(Canvas c) {
            String s = String.format("now  a %d hz · %s     b %d hz · %s", Math.round(st[26]), mode(st[28]), Math.round(st[27]), mode(st[29]));
            leftText(c, st[0] > 0 ? s : "play a note to see where the filters are", 0, getHeight() / 2f, pValue);
        }
    }

    // ---------------------------------------------------------------- sampler
    void buildSampler(Grid g) {
        g.add(new Scenes(this), 0, 1, 12, 6);
        Btn load = Btn.action(this, "load your sound", new Runnable() { public void run() {
            pickSample(0, new Loaded() { public void loaded(boolean ok, String name) {
                if (ok) { P("scene").set(9); toast("your sound: " + name); }
            } });
        } });
        load.primary = true;
        load.sub = "tap grab or a file → square 9";
        g.add(load, 12, 1, 12, 2);
        String[] l = { "AmpSamp", "fVoice", "fPitch", "fPos", "fSize", "fScatter", "fSpeed", "resonate" };
        int i = 0;
        for (String n : l) { g.add(F(n), 12 + (i % 2) * 6, 3 + i / 2, 6, 1); i++; }
        g.add(Btn.toggle(this, P("fKey"), "keytrack"), 0, 7, 6, 1);
        g.add(Btn.toggle(this, P("fRev"), "bed reverse"), 6, 7, 6, 1);
        g.add(new SampStatus(this), 12, 7, 12, 1);
        g.add(F("tone"), 0, 8, 12, 1);
        g.add(F("noise"), 12, 8, 12, 1);
        addKeyOptions(g, 0, 9, 24);
        addKeys(g, 10, 6);
    }

    class SampStatus extends TView {
        SampStatus(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) { leftText(c, st[30] > 0.5f ? "your sound is loaded" : "no sound loaded yet", 0, getHeight() / 2f, pLabel); }
    }

    /** the nine sampler squares: eight synthesised scenes and your sound */
    class Scenes extends TView {
        Scenes(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = w / 3, ch = h / 3;
            int sel = Math.round(P("scene").get()) - 1;
            for (int i = 0; i < 9; i++) {
                float x = (i % 3) * cw, y = (i / 3) * ch;
                boolean on = i == sel;
                if (on) skewFill(c, x + 3, y + 3, x + cw - 3, y + ch - 3, 0, f.ink);
                else zone(c, x + 3, y + 3, x + cw - 3, y + ch - 3, false);
                pValue.setColor(on ? f.ground : f.ink);
                pLabel.setColor(on ? Theme.alpha(f.ground, 0.7f) : f.dim);
                centerText(c, SCENES[i], x + cw / 2, y + ch / 2 + Theme.px(6), pValue);
                centerText(c, String.valueOf(i + 1), x + cw / 2, y + ch / 2 - Theme.px(14), pLabel);
            }
            pValue.setColor(f.ink);
            pLabel.setColor(f.dim);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_UP) {
                int cx = Math.max(0, Math.min(2, (int) (e.getX() / getWidth() * 3))), cy = Math.max(0, Math.min(2, (int) (e.getY() / getHeight() * 3)));
                int i = cy * 3 + cx;
                P("scene").set(i + 1);
                if (P("AmpSamp").get() < 0.01f) P("AmpSamp").set(0.03f);
                invalidate();
            }
            return true;
        }
    }

    // ---------------------------------------------------------------- lfo + env
    void buildLfo(Grid g) {
        g.add(new Lfos(this), 0, 1, 8, 4);
        g.add(F("l1Rate"), 8, 1, 10, 1);
        g.add(Btn.toggle(this, P("l1Sync"), "sync"), 18, 1, 6, 1);
        Seg s1 = new Seg(this, P("l1Shape"), SHAPES);
        s1.title = null;
        g.add(s1, 8, 2, 16, 1);
        g.add(F("l2Rate"), 8, 3, 10, 1);
        g.add(Btn.toggle(this, P("l2Sync"), "sync"), 18, 3, 6, 1);
        Seg s2 = new Seg(this, P("l2Shape"), SHAPES);
        s2.title = null;
        g.add(s2, 8, 4, 16, 1);
        g.add(F("meAtt"), 0, 5, 8, 1);
        g.add(F("meDec"), 8, 5, 8, 1);
        g.add(F("vib"), 16, 5, 8, 1);
        g.add(F("fAtt"), 0, 6, 8, 1);
        g.add(F("fRel"), 8, 6, 8, 1);
        g.add(F("fGain"), 16, 6, 8, 1);
        g.add(F("AAtt"), 0, 7, 6, 1);
        g.add(F("ADec"), 6, 7, 6, 1);
        g.add(F("ASus"), 12, 7, 6, 1);
        g.add(F("ARel"), 18, 7, 6, 1);
        g.add(F("velAmt"), 0, 8, 8, 1);
        g.add(F("glide"), 8, 8, 8, 1);
        g.add(F("pEnv"), 16, 8, 8, 1);
        addKeyOptions(g, 0, 9, 24);
        addKeys(g, 10, 6);
    }

    class Lfos extends TView {
        final float[] h1 = new float[96], h2 = new float[96];
        int pos;
        Lfos(Context c) { super(c); }
        @Override public boolean tick() { h1[pos] = st[1]; h2[pos] = st[2]; pos = (pos + 1) % 96; return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            float cw = w / 96, s = Theme.px(1.6f);
            for (int i = 0; i < 96; i++) {
                int k = (pos + i) % 96;
                float x = i * cw;
                pFill.setColor(f.ink);
                c.drawRect(x, h * 0.25f - h1[k] * h * 0.2f - s, x + cw, h * 0.25f - h1[k] * h * 0.2f + s, pFill);
                pFill.setColor(accent);
                c.drawRect(x, h * 0.75f - h2[k] * h * 0.2f - s, x + cw, h * 0.75f - h2[k] * h * 0.2f + s, pFill);
            }
            leftText(c, "lfo 1", Theme.px(4), Theme.px(10), pLabel);
            leftText(c, "lfo 2", Theme.px(4), h / 2 + Theme.px(10), pLabel);
        }
    }

    // ---------------------------------------------------------------- matrix: square pins
    void buildMatrix(Grid g) {
        g.add(new Matrix(this), 0, 1, 24, 12);
        addKeys(g, 13, 3);
    }

    /** 19 sources x 36 destinations. Tap a square to place a pin (up to 20); drag up/down on it for amount
     *  (up = +, down = −); double-tap a pin to pull it out. */
    class Matrix extends TView {
        int dragSlot = -1;
        float dragY, dragA;
        long lastTap;
        int lastCell = -1;
        final android.graphics.Paint tiny = Theme.mono(f.ink, 10, false), tinyD = Theme.mono(f.dim, 9, false);
        Matrix(Context c) { super(c); }
        float left() { return Theme.px(64); }
        float top() { return Theme.px(26); }
        float cw() { return (getWidth() - left()) / 36f; }
        float ch() { return (getHeight() - top() - Theme.px(16)) / 19f; }
        int slotFor(int s, int d) {
            for (int k = 1; k <= 20; k++) if (Math.round(P("k" + k + "s").get()) == s && Math.round(P("k" + k + "d").get()) == d && Math.abs(P("k" + k + "a").get()) > 0.0005f) return k;
            return -1;
        }
        int freeSlot() {
            for (int k = 1; k <= 20; k++) if (Math.round(P("k" + k + "s").get()) == 0 || Math.round(P("k" + k + "d").get()) == 0 || Math.abs(P("k" + k + "a").get()) <= 0.0005f) return k;
            return -1;
        }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), L = left(), T = top(), cw = cw(), ch = ch();
            for (int d = 1; d <= 36; d++) {
                float x = L + (d - 1) * cw;
                c.drawText(DST[d], x + 2, T - Theme.px(d % 2 == 0 ? 4 : 14), tinyD);
            }
            int used = 0;
            for (int s = 1; s <= 19; s++) {
                float y = T + (s - 1) * ch;
                leftText(c, SRC[s], 0, y + ch / 2, tiny);
                for (int d = 1; d <= 36; d++) {
                    float x = L + (d - 1) * cw;
                    int k = slotFor(s, d);
                    pFill.setColor((s + d) % 2 == 0 ? f.tint : f.tint2);
                    c.drawRect(x + 1, y + 1, x + cw - 1, y + ch - 1, pFill);
                    if (k > 0) {
                        used++;
                        float a = P("k" + k + "a").get();
                        float mid = y + ch / 2, hh = Math.abs(a) * (ch / 2 - 2);
                        pFill.setColor(a >= 0 ? f.ink : Theme.WARN);
                        c.drawRect(x + 3, a >= 0 ? mid - hh - 2 : mid, x + cw - 3, a >= 0 ? mid : mid + hh + 2, pFill);
                        pFill.setColor(f.edge);
                        c.drawRect(x + 3, mid - 1, x + cw - 3, mid + 1, pFill);
                    }
                }
            }
            String info = used + " of 20 pins · tap a square to patch · drag up or down for amount · double-tap to pull out";
            if (dragSlot > 0) {
                int s = Math.round(P("k" + dragSlot + "s").get()), d = Math.round(P("k" + dragSlot + "d").get());
                info = SRC[s] + " → " + DST_LONG[d] + "  " + String.format("%+.3f", P("k" + dragSlot + "a").get());
            }
            leftText(c, info, 0, h - Theme.px(7), tinyD);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float x = e.getX(), y = e.getY();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: {
                    getParent().requestDisallowInterceptTouchEvent(true);
                    int d = (int) ((x - left()) / cw()) + 1, s = (int) ((y - top()) / ch()) + 1;
                    if (x < left() || y < top() || d < 1 || d > 36 || s < 1 || s > 19) { dragSlot = -1; return true; }
                    int cell = s * 64 + d;
                    int k = slotFor(s, d);
                    long now = e.getEventTime();
                    if (k > 0 && cell == lastCell && now - lastTap < 300) {
                        P("k" + k + "a").set(0); P("k" + k + "s").set(0); P("k" + k + "d").set(0);
                        dragSlot = -1; lastTap = 0; invalidate(); return true;
                    }
                    lastTap = now; lastCell = cell;
                    if (k < 0) {
                        k = freeSlot();
                        if (k < 0) { toast("all 20 pins are in use — double-tap one to pull it out"); return true; }
                        P("k" + k + "s").set(s); P("k" + k + "d").set(d); P("k" + k + "a").set(0.25f);
                    }
                    dragSlot = k; dragY = y; dragA = P("k" + k + "a").get();
                    invalidate();
                    return true;
                }
                case MotionEvent.ACTION_MOVE:
                    if (dragSlot > 0) {
                        float a = Math.max(-1, Math.min(1, dragA + (dragY - y) / Theme.px(160)));
                        if (Math.abs(a) < 0.001f) a = a < 0 ? -0.001f : 0.001f;
                        P("k" + dragSlot + "a").set(a);
                        invalidate();
                    }
                    return true;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    dragSlot = -1;
                    invalidate();
                    return true;
            }
            return true;
        }
    }

    // ---------------------------------------------------------------- swarm
    void buildSwarm(Grid g) {
        g.add(new SwarmView(this), 0, 1, 10, 9);
        String[] b = { "bDepth", "bSpeed", "bCoh", "bSep", "bAli" }, l = { "lDepth", "lRate", "lSigma", "lRho", "lBeta" };
        for (int i = 0; i < 5; i++) { g.add(F(b[i]), 10, 1 + i, 7, 1); g.add(F(l[i]), 17, 1 + i, 7, 1); }
        String[] sc = { "scSource", "scPoly", "scOde", "scFilt", "scFx", "scMot", "scBoidV" };
        for (int i = 0; i < sc.length; i++) g.add(Btn.toggle(this, P(sc[i])), 10 + (i % 4) * 3 + (i >= 4 ? 0 : 0), 6 + i / 4, 3, 1);
        g.add(Btn.action(this, "randomize", new Runnable() { public void run() { randomize(); } }), 10, 8, 14, 2);
        addKeys(g, 10, 6);
    }

    /** the flock (eight squares) and the attractor (a trail of squares) that move the sound */
    class SwarmView extends TView {
        final float[] tx = new float[64], ty = new float[64];
        int tp;
        SwarmView(Context c) { super(c); }
        @Override public boolean tick() { tx[tp] = st[3]; ty[tp] = st[5]; tp = (tp + 1) % 64; return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float half = h / 2;
            zone(c, 0, 0, w, half - 3, false);
            zone(c, 0, half + 3, w, h, false);
            float s = Theme.px(5);
            for (int b = 0; b < 8; b++) {
                float x = (st[6 + b * 2] * 0.5f + 0.5f) * w, y = (0.5f - st[7 + b * 2] * 0.5f) * (half - 3);
                pFill.setColor(b == 0 ? accent : f.ink);
                c.drawRect(x - s, y - s, x + s, y + s, pFill);
            }
            for (int i = 0; i < 64; i++) {
                int k = (tp + i) % 64;
                float x = (tx[k] * 0.5f + 0.5f) * w, y = half + 3 + (0.5f - ty[k] * 0.5f) * (half - 3);
                pFill.setColor(Theme.alpha(f.ink, (i + 1) / 64f));
                float q = Theme.px(1 + 2.5f * i / 64f);
                c.drawRect(x - q, y - q, x + q, y + q, pFill);
            }
            leftText(c, "boids", Theme.px(4), Theme.px(10), pLabel);
            leftText(c, "lorenz", Theme.px(4), half + Theme.px(13), pLabel);
        }
    }

    void randomize() {
        java.util.Random r = new java.util.Random();
        for (String n : new String[] { "LPFreq", "Res", "aMode", "aGain", "bCut", "bRes", "bMode", "bGain", "mod", "FAtt", "FDec", "FSus", "FRel", "pw",
            "detune", "pOrder", "pTeeth", "pRoll", "pRatio", "pAmt", "oPart", "oTilt", "oTension", "oDens", "oWarp", "oPeak", "chorus", "space", "fPos", "fSize" })
            P(n).setNorm(r.nextFloat());
        for (String n : new String[] { "noise", "pLevel", "oLevel", "reverb", "drive" }) P(n).setNorm(r.nextFloat() * 0.6f);
        P("waveform").set(1 + r.nextInt(4));
        P("scene").set(1 + r.nextInt(8));
        P("AmpSamp").set(0.03f + r.nextFloat() * 0.09f);
        toast("randomized");
    }

    // ---------------------------------------------------------------- fx
    void buildFx(Grid g) {
        g.add(F("chorus"), 0, 1, 12, 1);
        g.add(F("dlyMix"), 12, 1, 12, 1);
        g.add(new PartialsActivity.Stepper(this, P("dlyTime"), DLY, "delay time (beats)"), 0, 2, 12, 2);
        g.add(F("dlyFb"), 12, 2, 12, 1);
        g.add(F("reverb"), 12, 3, 12, 1);
        g.add(F("space"), 0, 4, 12, 1);
        g.add(F("drive"), 12, 4, 12, 1);
        g.add(F("vStereo"), 0, 5, 12, 1);
        g.add(F("volume"), 12, 5, 12, 1);
        g.add(F("voices"), 0, 6, 12, 1);
        g.add(Btn.action(this, "randomize everything", new Runnable() { public void run() { randomize(); } }), 12, 6, 12, 1);
        addKeyOptions(g, 0, 7, 24);
        addKeys(g, 8, 8);
    }

    @Override public String[] help() {
        return new String[] {
            "keys — every page has them; slide with glide on, finger height = pressure (a matrix source)",
            "pad — x and y are matrix sources: patch them anywhere on the matrix page",
            "polygon — the shape this oscillator traces; order + teeth make stars and gears",
            "odessa — an additive bank: tilt, density comb, warp, gates; hel chord stacks voices",
            "lester — two morphing filters (lp › bp › hp › notch › comb) and five ways to link them",
            "sampler — eight synthesised scenes or your sound (square 9), as a bed and on the keys",
            "matrix — tap a square to patch a source to a destination; drag up/down; double-tap removes",
            "swarm — a flock and a lorenz attractor nudge 56 controls; depth sets how much",
            "vca init — notes keep droning after you let go (the last chord holds)",
            "presets ▾ — the original xl / poly / odessa / field / lester sounds",
        };
    }
}
