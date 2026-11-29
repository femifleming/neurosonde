package com.femi.tafel.apps;

import android.app.AlertDialog;
import android.content.DialogInterface;
import android.os.Bundle;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Theme;

/**
 * Balloon Shop (bs2): the user's Balloon Shop multi-effect, played as balloons on glass, in the shop's own look
 * (ShopArt) throughout: the room (BalloonScene) and its other rooms (ShopPages: store, order, sky, chalkboard,
 * gumballs, library). The top bar sits on the shop's own dark colour field.
 */
public class BalloonActivity extends BaseActivity {
    static final int M = Native.GAME;
    static final int C_POP_DOWN = 1, C_POP_UP = 2, C_CATCH_DOWN = 3, C_CATCH_UP = 4, C_POP_CAUGHT = 5, C_RETUNE = 6, C_BURST = 7,
            C_STRIKE = 8, C_ZAP = 9, C_RAINBOW = 10, C_TWISTER = 11, C_POP_ALL = 12;
    static final String[] SHAPES = { "saw", "rev saw", "bell", "triangle", "pulse", "sine", "chalk" };
    static final String[] STORE = { "reverb", "delay", "disto", "waveguide", "resonator", "degrade", "harmonizer", "clipper", "phaser", "detuned", "ring mod" };
    static final String[] SCALES = { "major", "minor", "harmonic minor", "melodic minor", "dorian", "phrygian", "lydian", "mixolydian", "locrian",
        "major pentatonic", "minor pentatonic", "blues", "phrygian dominant", "whole tone", "diminished", "chromatic", "well-tuned piano",
        "raga bhairav", "raga yaman", "raga bhairavi", "raga todi", "raga marwa", "raga kafi", "raga malkauns", "raga bhupali", "maqam rast",
        "maqam bayati", "maqam saba", "slendro", "pelog", "harmonic series 8-16", "bohlen-pierce", "quarter-tone", "19-edo" };
    static final String[] SKY = { "clear", "cloudy", "rain", "storm", "snow", "heatwave", "fog", "windy", "hail storm", "aurora night" };

    /** the shop's own colours (its Mac palette): deep slate with blush ink */
    static final Theme.Field SHOP = new Theme.Field("balloon shop", 0xFF1C2638, 0xFFE79AB9);
    @Override public Theme.Field field() { return SHOP; }

    @Override public int mod() { return M; }
    @Override public String title() { return "balloon shop"; }

    boolean library;

    @Override protected void onCreate(Bundle b) {
        // test hook: --ez solo true powers every other app off, so the shop's own cost can be measured
        if (getIntent() != null && getIntent().getBooleanExtra("solo", false))
            for (int m = 1; m < 15; m++) if (m != M && Native.exists(m)) Native.power(m, false);
        super.onCreate(b);
    }

    @Override public void build(Grid g) {
        g.setBackgroundColor(SHOP.ground);
        android.view.View v;
        if (library) v = new ShopPages.Library(this, this, help());
        else switch (page) {
            case 1: v = new ShopPages.Store(this, this); break;
            case 2: v = new ShopPages.Order(this, this); break;
            case 3: v = new ShopPages.Sky(this, this); break;
            case 4: v = new ShopPages.Chalk(this, this); break;
            case 5: v = new ShopPages.Gumballs(this, this); break;
            default: v = new BalloonScene(this, this, st); break;
        }
        g.add(v, 0, 0, 24, 16);
    }

    float[] state() { return st; }

    private int statN;
    @Override public void onTick() {
        // the shop's own share of the audio time, for the device tests
        if (++statN % 60 == 0) {
            float[] ms = new float[Native.MS_COUNT];
            Native.getState(Native.MASTER, ms);
            android.util.Log.i("balloonstat", String.format(java.util.Locale.US, "modcpu=%.3f total=%.3f quality=%.2f modpeak=%.4f master=%.4f",
                ms[Native.MS_MOD_CPU + M], ms[Native.MS_CPU], ms[15], ms[Native.MS_MOD_PEAK + M], Math.max(ms[Native.MS_PEAK_L], ms[Native.MS_PEAK_R])));
        }
    }

    // ------------------------------------------------------------------------------------ actions the rooms use
    void goPage(int i) { library = false; page = i; rebuild(); }
    void showLibrary() { library = true; rebuild(); }
    @Override public void onBackPressed() { if (library || page != 0) goPage(0); else super.onBackPressed(); }

    /** snow and the heatwave never come together; wind blows the fog away */
    void exclusive(String w) {
        if (w.equals("snow") && P("snow").on()) P("heat").set(0);
        if (w.equals("heat") && P("heat").on()) P("snow").set(0);
        if (w.equals("wind") && P("wind").on()) P("fog").set(0);
        if (w.equals("fog") && P("fog").on()) P("wind").set(0);
    }
    void toggleWeather(String w) { Param p = P(w); p.set(p.on() ? 0 : 1); exclusive(w); }

    void resetShop() {
        // back to normal: every control as it started (caught sounds stay)
        for (Param q : Param.all(M)) if (!q.name.equals("nextpitch")) q.reset();
        toast("reset");
    }

    String presetName() { return bar.preset == null ? "" : bar.preset.toLowerCase(); }
    void presetMenuDialog() { if (bar.onPreset != null) bar.onPreset.run(); }

    void pickScaleDialog() {
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("the scale (the pitch shifter, plucks and store pitches follow it)")
            .setItems(SCALES, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) { P("scale").set(w); } }).show();
    }
    void pickNextPitch() { pitchDialog(-1); }
    void retuneCaught(int i) { pitchDialog(i); }
    void pitchDialog(final int caught) {
        final String[] items = new String[25];
        for (int i = 0; i < 25; i++) items[i] = BalloonScene.semis(i - 12) + " semitones";
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle(caught < 0 ? "the next caught sound's pitch" : "retune this balloon")
            .setItems(items, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                if (caught < 0) P("nextpitch").set(w - 12);
                else Native.event(M, Native.EV_CMD, C_RETUNE, 0, 0, caught, w - 12, 0, 0);
            } }).show();
    }

    void chalkPreset(int kind) {
        if (kind == 4) { smooth("ck"); return; }
        if (kind == 5) { P("grshape").set(6); return; }
        for (int i = 0; i < 24; i++) {
            float t = i / 23f, v;
            switch (kind) {
                case 0: v = (float) Math.sin(Math.PI * t); break;
                case 1: v = t < 0.85f ? t / 0.85f : 0.5f * (1 + (float) Math.cos(Math.PI * (t - 0.85f) / 0.15f)); break;
                case 2: v = (t > 0.08f && t < 0.92f) ? 1 : 0; break;
                default: v = (float) Math.abs(Math.sin(2 * Math.PI * t));
            }
            P("ck" + i).set(v);
        }
        P("grshape").set(6);
    }
    void eqPreset(int kind) {
        if (kind == 5) { smooth("eq"); return; }
        for (int i = 0; i < 24; i++) {
            float t = i / 23f, v;
            switch (kind) {
                case 1: v = 0.5f + 0.12f * (float) Math.cos(2 * Math.PI * t); break;
                case 2: v = 0.5f + (t > 0.6f ? 0.18f * (t - 0.6f) / 0.4f : 0); break;
                case 3: v = 0.5f + 0.1f * (1 - t) - (t > 0.75f ? 0.1f * (t - 0.75f) / 0.25f : 0); break;
                case 4: v = 0.58f - 0.48f * Math.abs(t - 0.55f); break;
                default: v = 0.5f;
            }
            P("eq" + i).set(Math.max(0, Math.min(1, v)));
        }
    }
    void smooth(String pre) {
        float[] v = new float[24];
        for (int i = 0; i < 24; i++) v[i] = P(pre + i).get();
        for (int i = 0; i < 24; i++) P(pre + i).set((v[Math.max(0, i - 1)] + 2 * v[i] + v[Math.min(23, i + 1)]) / 4f);
    }

    @Override public String[] help() {
        return new String[] {
            "drag a balloon — it floats back up on its string",
            "hold a balloon — blows it up (turns it up)",
            "hold + 2nd finger anywhere — lets air out",
            "spread two fingers on one — sets it directly",
            "double-tap a balloon — back to how it started",
            "tap a switch or setting — flips / steps it",
            "fling a balloon hard — the seven-colour burst",
            "hold the pump (left) — plucks on the scale, then a pop",
            "hold catch (right) — catches a sound into a balloon",
            "a caught balloon — tap to retune, double-tap to pop, or drop the pin on it",
            "the helium tank — slide it: ← back through the effects, out →; tap the valve for helium",
            "the weather row — tap to change the sky, hold for its settings",
            "store / gumballs / easel / wand — the store, every control, the chalkboard, the order",
        };
    }
}
