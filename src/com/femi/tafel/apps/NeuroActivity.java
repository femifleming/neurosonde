package com.femi.tafel.apps;

import android.content.Intent;
import android.graphics.Canvas;
import android.os.Bundle;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Tap;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.Presets;
import com.femi.tafel.TafelApp;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * ns9 neurosonde, in its own look (black, white hairlines, ruler ticks, tiny mono type; after
 * ~/neural-instrument/Source/ui/Theme.h). The self-organising map ("constellation") on the left, always; the
 * right side has five pages: learn / synthesis / move / scenes / gain.
 */
public class NeuroActivity extends BaseActivity {
    static final int M = Native.NEURO;
    static final String[] ENGINES = { "harmonic", "modal", "fm", "pulsar", "swarm", "scanned", "bowed", "shortwave", "ear tones" };
    static final String[] ENG_TABS = { "harm", "modal", "fm", "puls", "swarm", "scan", "bow", "sw", "ear" };
    static final String[] ABOUT = {
        "ddsp harmonic + noise", "resonant modes, struck and stirred", "four operators from the harmonics",
        "pulsarets at the formants", "partials flocking up the envelope", "a ring of masses read as a wave", "a bowed string into a body", "the radio, tuned to match (radio page · match)",
        "oneirophone's difference tones: the ear hears the pitch" };
    static final String[] SCALES = { "off", "chromatic", "major", "minor", "dorian", "pentatonic", "minor pent", "whole tone", "hirajoshi", "phrygian", "lydian" };
    static final String[] PAGES = { "in", "learn", "synth", "move", "scenes", "notes", "gain", "radio", "wx" };
    static final int PAGE_IN = 0, PAGE_RADIO = 7, PAGE_WEATHER = 8;

    Surface map;
    boolean editRoute;
    final float[] ms = new float[Native.MS_COUNT];

    @Override public int mod() { return M; }
    @Override public String title() { return "neurosonde"; }

    @Override public void build(Grid g) {
        Ikeda.offsets = new Ikeda.Off() { public float off(Param p) { return p.mod == M && p.index < 100 ? st[100 + p.index] : 0; } };
        NeuroRadioJ.page(page == PAGE_RADIO ? 1 : page == PAGE_WEATHER ? 2 : 0);
        if (page == PAGE_RADIO || page == PAGE_WEATHER) {
            // the receiver's waterfall / the weather takes the map's place
            if (page == PAGE_RADIO) {
                g.add(new Ikeda.Win(this, 0x51, "waterfall", "0 – 30 MHz"), 0, 0, 14, 16);
                g.add(new NeuroRadioPage.RadioView(this), 0, 1, 14, 15);
            } else {
                g.add(new Ikeda.Win(this, 0x56, "the weather", null), 0, 0, 14, 16);
                g.add(new NeuroRadioPage.WeatherView(this), 0, 1, 14, 15);
            }
            g.add(new Ikeda.Tabs(this, null, PAGES, new Ikeda.Tabs.Pick() { public void pick(int i) { page = i; rebuild(); } }) { { index = page; } }, 14, 0, 10, 1);
            if (page == PAGE_RADIO) NeuroRadioPage.buildRadio(this, g); else NeuroRadioPage.buildWeather(this, g);
            return;
        }
        g.add(new Ikeda.Win(this, 1, "constellation", "self-organising map · 12 x 12"), 0, 0, 14, 16);
        map = new Surface(this, M, 0);
        map.painter = new MapPainter();
        map.hook = new Surface.TouchHook() {
            public boolean touch(int action, int pid, float x, float y, float p) {
                if (!editRoute) return false;
                if (action == Native.T_DOWN) Native.cmd(M, 2, x, y, 0, 0);
                return true;
            }
        };
        g.add(map, 0, 1, 14, 15);
        g.add(new Ikeda.Tabs(this, null, PAGES, new Ikeda.Tabs.Pick() { public void pick(int i) { page = i; rebuild(); } }) { { index = page; } }, 14, 0, 10, 1);
        switch (page) {
            case PAGE_IN: buildIn(g); break;
            case 1: buildLearn(g); break;
            case 2: buildSynthesis(g); break;
            case 3: buildMove(g); break;
            case 4: buildScenes(g); break;
            case 5: buildNotes(g); break;
            default: buildGain(g); break;
        }
    }

    Ikeda.Slider S(String n) { return new Ikeda.Slider(this, P(n)); }
    Ikeda.Toggle T(String n, String text) { return new Ikeda.Toggle(this, P(n), text); }

    void buildLearn(Grid g) {
        g.add(new Ikeda.Win(this, 5, "learning", null), 14, 1, 10, 15);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() {
            float f0 = st[7];
            return (f0 > 0 ? noteName(f0) + String.format(Locale.US, " · %.0f hz", f0) : "—") + String.format(Locale.US, "   voicing %.0f%%", st[12] * 100);
        } }, 16, true), 14, 2, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() {
            return String.format(Locale.US, "frames %d   input %.0f db   %s", (int) st[5], st[6], st[16] > 0.5f ? "learning" : "below the gate");
        } }, 11, false), 14, 3, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() {
            return String.format(Locale.US, "quantisation error %.3f   neighbourhood %.2f", st[4], st[17]);
        } }, 11, false), 14, 4, 10, 1);
        g.add(T("learn", "learn"), 14, 5, 5, 1);
        Ikeda.Button forget = new Ikeda.Button(this, "forget (hold)", new Runnable() { public void run() { toast("hold to forget everything learned"); } });
        forget.onLong = new Runnable() { public void run() { Native.cmd(M, 1); toast("the map starts over"); } };
        g.add(forget, 19, 5, 5, 1);
        g.add(S("rate"), 14, 6, 10, 1);
        g.add(S("gate"), 14, 7, 10, 1);
        g.add(S("follow"), 14, 8, 10, 1);
        g.add(S("wander"), 14, 9, 10, 1);
        g.add(S("glide"), 14, 10, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() { return "memories · tap recalls · hold keeps the map"; } }, 11, false), 14, 12, 10, 1);
        for (int i = 0; i < 4; i++) {
            final int k = i;
            Ikeda.Button b = new Ikeda.Button(this, "m" + (i + 1), new Runnable() { public void run() { Native.cmd(M, 5, k); toast("recalled memory " + (k + 1)); } });
            b.onLong = new Runnable() { public void run() { Native.cmd(M, 4, k); toast("kept the map as memory " + (k + 1)); } };
            g.add(b, 14 + (i * 10) / 4, 13, 2, 2);
        }
    }

    void buildSynthesis(Grid g) {
        g.add(new Ikeda.Win(this, 3, "layers", null), 14, 1, 10, 15);
        g.add(new Ikeda.Tabs(this, P("enga"), ENG_TABS, null), 14, 2, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() { int a = Math.max(0, Math.min(8, Math.round(P("enga").get()))); return "1  " + ENGINES[a] + " · " + ABOUT[a]; } }, 11, false), 14, 3, 10, 1);
        g.add(S("chara"), 14, 4, 10, 1);
        g.add(T("layerb", "layer 2"), 14, 5, 10, 1);
        g.add(new Ikeda.Tabs(this, P("engb"), ENG_TABS, null), 14, 6, 10, 1);
        g.add(S("charb"), 14, 7, 10, 1);
        g.add(S("morph"), 14, 8, 10, 1);
        g.add(S("density"), 14, 9, 5, 1);
        g.add(S("transpose"), 19, 9, 5, 1);
        g.add(S("bright"), 14, 10, 5, 1);
        final Param q = P("quantize");
        final Ikeda.Button qb = new Ikeda.Button(this, "scale · " + SCALES[Math.round(q.get())], null);
        qb.onTap = new Runnable() { public void run() { int v = (Math.round(q.get()) + 1) % SCALES.length; q.set(v); qb.text = "scale · " + SCALES[v]; qb.invalidate(); } };
        qb.onLong = new Runnable() { public void run() { q.set(0); qb.text = "scale · off"; qb.invalidate(); } };
        g.add(qb, 19, 10, 5, 1);
        // the ear tones (oneirophone's difference tones, on a layer set to "ear"): what pitch the ear should hear
        g.add(new Ikeda.Tabs(this, P("ettrack"), new String[] { "ear: network", "input's pitch", "+ harmonies" }, null), 14, 11, 10, 1);
        g.add(new Ikeda.Tabs(this, P("etint"), new String[] { "1:1", "8vb", "8va", "5th", "4th", "maj3", "min3" }, null), 14, 12, 10, 1);
        g.add(S("etglide"), 14, 13, 4, 1);
        g.add(S("etconf"), 18, 13, 4, 1);
        g.add(T("ethold", "hold"), 22, 13, 2, 1);
        // the neural convolution reverb: its impulse response written by the network (freeze holds it)
        g.add(S("nconv"), 14, 14, 5, 1);
        g.add(S("ncsize"), 19, 14, 5, 1);
        g.add(T("ncfreeze", "freeze ir"), 14, 15, 3, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() {
            float t = st[212], d = st[213];
            return "ear  input " + (t > 0 ? noteName(t) + String.format(Locale.US, " %.0f hz", t) : "—") + (d > 1 ? String.format(Locale.US, "   ear tone %.0f hz", d) : "");
        } }, 11, false), 17, 15, 7, 1);
    }

    // ---------------------------------------------------------------------------------------------- in
    // what the network hears: the internet (radio stations, a search, any url, media caught in the browser), the
    // mac (tafel-link), files; whether the tap reaches neurosonde; or the shortwave / weather radio instead
    static final String[] RDIN = { "the tap", "shortwave", "weather radio", "tap + sw", "tap + wx" };
    void buildIn(Grid g) {
        final BaseActivity me = this;
        g.add(new Ikeda.Win(this, 0x10, "in", "what the network hears"), 14, 1, 10, 15);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() { return TView.lc(Tap.status); } }, 15, true), 14, 2, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() {
            return String.format(Locale.US, "tap %.0f db · buffer %d ms · dropouts %d · %s", ms[Native.MS_TAP_PEAK] > 0 ? 20 * Math.log10(ms[Native.MS_TAP_PEAK]) : -99.0,
                (int) (ms[Native.MS_TAP_FILL] / 44.1f), (int) ms[Native.MS_UNDERRUNS], st[16] > 0.5f ? "learning" : "below the gate");
        } }, 11, false), 14, 3, 10, 1);
        g.add(new Ikeda.Button(this, "internet radio", new Runnable() { public void run() { tapToMe(); com.femi.tafel.Sources.radio(me); } }), 14, 4, 4, 1);
        g.add(new Ikeda.Button(this, "search", new Runnable() { public void run() { tapToMe(); com.femi.tafel.Sources.searchRadio(me); } }), 18, 4, 3, 1);
        g.add(new Ikeda.Button(this, "url…", new Runnable() { public void run() { tapToMe(); com.femi.tafel.Sources.askUrl(me); } }), 21, 4, 3, 1);
        g.add(new Ikeda.Button(this, "browser", new Runnable() { public void run() { tapToMe(); startActivity(new Intent(me, com.femi.tafel.BrowserActivity.class)); } }), 14, 5, 4, 1);
        g.add(new Ikeda.Button(this, "mac link", new Runnable() { public void run() { tapToMe(); Tap.useLink(); } }), 18, 5, 3, 1);
        g.add(new Ikeda.Button(this, "files", new Runnable() { public void run() {
            tapToMe(); pickFile(new FilePick() { public void picked(File f) { Tap.play(f.getAbsolutePath(), f.getName(), true); } });
        } }), 21, 5, 3, 1);
        final Ikeda.Button route = new Ikeda.Button(this, "", null) {
            @Override public boolean tick() { boolean on = Native.getRoute(Native.TAP, M) > 0.0001f; String t = on ? "tap → neurosonde: on" : "tap → neurosonde: off (tap to connect)"; if (!t.equals(text) || primary != on) { text = t; primary = on; return true; } return false; }
        };
        route.onTap = new Runnable() { public void run() { Native.route(Native.TAP, M, Native.getRoute(Native.TAP, M) > 0.0001f ? 0 : 1); } };
        g.add(route, 14, 6, 10, 1);
        g.add(new Ikeda.Tabs(this, P("rdin"), RDIN, null), 14, 7, 10, 1);
        g.add(new Ikeda.Slider(this, Param.of(Native.MASTER, "tapgain")), 14, 8, 10, 1);
        g.add(new Ikeda.Slider(this, Param.of(Native.MASTER, "tapmon")), 14, 9, 10, 1);
        g.add(S("gate"), 14, 10, 10, 1);
        g.add(new Ikeda.Button(this, "play / pause", new Runnable() { public void run() { com.femi.tafel.Player p = Tap.player; if (p != null) p.paused = !p.paused; } }), 14, 11, 4, 1);
        g.add(new Ikeda.Button(this, "stop", new Runnable() { public void run() { Tap.stopAll(); } }), 18, 11, 3, 1);
        g.add(new Ikeda.Button(this, "keep 30 s", new Runnable() { public void run() {
            String name = "neuro-in-" + new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new java.util.Date()) + ".wav";
            toast(Native.tapSave(new File(TafelApp.sounds, name).getAbsolutePath(), 30) ? "kept " + name : "nothing to keep");
        } }), 21, 11, 3, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() { return "the radio page tunes shortwave; wx plays noaa weather radio"; } }, 11, false), 14, 12, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() { return "feed it something long and varied, then let it dream"; } }, 11, false), 14, 13, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() {
            return String.format(Locale.US, "health · %d recoveries · %d bad input samples", Math.round(st[210]), Math.round(st[211]));
        } }, 11, false), 14, 15, 10, 1);
    }

    /** choosing a source here also routes the tap into neurosonde and wakes it */
    void tapToMe() {
        if (Native.getRoute(Native.TAP, M) < 0.0001f) Native.route(Native.TAP, M, 1);
        if (!Native.isOn(M)) Native.power(M, true);
        if (Math.round(P("rdin").get()) == 1 || Math.round(P("rdin").get()) == 2) P("rdin").set(0);
    }

    void buildMove(Grid g) {
        g.add(new Ikeda.Win(this, 2, "dream · autopilot", null), 14, 1, 10, 15);
        g.add(T("dream", "dream (walk the paths the input took)"), 14, 2, 10, 1);
        g.add(S("temp"), 14, 3, 10, 1);
        g.add(S("wander"), 14, 4, 10, 1);
        g.add(S("follow"), 14, 5, 10, 1);
        g.add(S("glide"), 14, 6, 10, 1);
        g.add(T("route", "fly route"), 14, 8, 5, 1);
        final Ikeda.Button edit = new Ikeda.Button(this, editRoute ? "adding points" : "add points", null);
        edit.primary = editRoute;
        edit.onTap = new Runnable() { public void run() {
            editRoute = !editRoute; edit.primary = editRoute; edit.text = editRoute ? "adding points" : "add points"; edit.invalidate();
            if (editRoute) toast("tap the map to add route points");
        } };
        g.add(edit, 19, 8, 5, 1);
        g.add(S("routespd"), 14, 9, 10, 1);
        g.add(new Ikeda.Button(this, "clear route", new Runnable() { public void run() { Native.cmd(M, 3); } }), 14, 10, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() { return "finger on the map: it plays from there"; } }, 11, false), 14, 12, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() { return "let go: it wanders, dreams, follows or flies"; } }, 11, false), 14, 13, 10, 1);
    }

    // ---------------------------------------------------------------------------------------------- scenes
    // the scenes run in the native module (they keep moving with this screen closed); this page only drives them
    void buildScenes(Grid g) {
        g.add(new Ikeda.Win(this, 7, "scenes", "snapshots · morph · timeline"), 14, 1, 10, 15);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() { return "snapshots · tap recalls (glides) · hold keeps"; } }, 11, false), 14, 2, 10, 1);
        for (int i = 0; i < 8; i++) {
            final int k = i;
            Ikeda.Button b = new Ikeda.Button(this, "□ " + (i + 1), null) {
                long downAt;
                @Override public boolean tick() { boolean has = st[40 + k] > 0.5f; primary = Math.round(st[50]) == k && has; text = (has ? "■ " : "□ ") + (k + 1) + (Math.round(st[51]) == k ? " ◂" : ""); return true; }
            };
            b.onTap = new Runnable() { public void run() { if (st[40 + k] > 0.5f) Native.cmd(M, 11, k); else toast("empty — hold to keep the sound here"); } };
            b.onLong = new Runnable() { public void run() { Native.cmd(M, 10, k); toast("kept as snapshot " + (k + 1)); } };
            g.add(b, 14 + (i % 4) * 2 + (i % 4 > 1 ? 1 : 0), 3 + (i / 4), 2, 1);
        }
        g.add(S("sglide"), 14, 5, 10, 1);
        g.add(new Ikeda.Tabs(this, P("scenea"), new String[] { "a 1", "a 2", "a 3", "a 4", "a 5", "a 6", "a 7", "a 8" }, null), 14, 6, 10, 1);
        g.add(new Ikeda.Tabs(this, P("sceneb"), new String[] { "b 1", "b 2", "b 3", "b 4", "b 5", "b 6", "b 7", "b 8" }, null), 14, 7, 10, 1);
        g.add(T("smorphon", "morph a ↔ b"), 14, 8, 5, 1);
        g.add(S("smorph"), 19, 8, 5, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() {
            StringBuilder b = new StringBuilder("timeline ");
            int n = 0;
            for (int i = 0; i < 8; i++) if (st[40 + i] > 0.5f) { b.append(i + 1).append(Math.round(st[51]) == i ? "◂ " : " "); n++; }
            return n < 2 ? "timeline · keep two or more snapshots" : b.toString();
        } }, 11, false), 14, 10, 10, 1);
        g.add(new Ikeda.Tabs(this, P("tlbeats"), new String[] { "2 beats", "4", "8", "16", "32" }, null), 14, 11, 10, 1);
        g.add(new Ikeda.Tabs(this, P("tlcut"), new String[] { "morph between", "hard cuts" }, null), 14, 12, 10, 1);
        g.add(T("timeline", "run the timeline (tafel tempo)"), 14, 13, 10, 1);
        g.add(new Ikeda.Button(this, "clear a snapshot…", new Runnable() { public void run() {
            final String[] items = { "1", "2", "3", "4", "5", "6", "7", "8" };
            new com.femi.tafel.ui.Immersive.Builder(NeuroActivity.this, android.app.AlertDialog.THEME_HOLO_DARK).setTitle("clear which snapshot?")
                .setItems(items, new android.content.DialogInterface.OnClickListener() { public void onClick(android.content.DialogInterface d, int w) { Native.cmd(M, 12, w); } }).show();
        } }), 14, 14, 10, 1);
    }

    // ---------------------------------------------------------------------------------------------- notes
    // Neurosonde 1.2: a story moves the sound. The notes are read through the user's lexicon (35 axes of meaning)
    // and push the controls; the hollow marks on every page show where.
    static final String[] AXES = { "light / dark", "warm / cold", "dense / sparse", "moving / still", "rough / smooth", "vast / close", "wet / dry", "dreaming / awake",
        "heavy / thin", "loud / quiet", "fast / slow", "chaos / order", "repeat / once", "machine / hand", "organic / inert", "voice / inhuman",
        "metal", "glass", "wood", "stone", "noise / clean", "air", "fire", "far / near", "memory / now", "tension / ease", "joy / sorrow", "sleep / wake",
        "glitch / whole", "pulse / free", "drone / short", "swirl", "rise / fall", "spirit / mundane", "right / left" };

    void buildNotes(Grid g) {
        g.add(new Ikeda.Win(this, 0x0d, "patch notes", "a story moves the sound"), 14, 1, 10, 15);
        final android.widget.EditText ed = new android.widget.EditText(this);
        ed.setTypeface(Theme.mono);
        ed.setTextSize(13);
        ed.setTextColor(Ikeda.TEXT);
        ed.setHintTextColor(Ikeda.MUTED);
        ed.setHint("write what the sound should be: a cold cathedral at night, rain on glass, slowly waking…");
        ed.setBackgroundColor(Ikeda.RAISED);
        ed.setGravity(android.view.Gravity.TOP);
        ed.setPadding((int) Theme.px(8), (int) Theme.px(6), (int) Theme.px(8), (int) Theme.px(6));
        String saved = TafelApp.prefs.getString("neuroNotes", null);
        if (saved == null) saved = readNotesFile();
        ed.setText(saved);
        final Runnable send = new Runnable() { public void run() { sendNotes(ed.getText().toString()); } };
        ed.addTextChangedListener(new android.text.TextWatcher() {
            public void beforeTextChanged(CharSequence a, int b, int c, int d) {}
            public void onTextChanged(CharSequence a, int b, int c, int d) {}
            public void afterTextChanged(android.text.Editable e) { h.removeCallbacks(send); h.postDelayed(send, 900); }
        });
        g.add(ed, 14, 2, 10, 5);
        g.add(new Ikeda.Tabs(this, P("read"), new String[] { "the whole text", "read along" }, null), 14, 7, 10, 1);
        g.add(S("words"), 14, 8, 10, 1);
        g.add(S("wps"), 14, 9, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() {
            String w = "";
            int a = Math.round(st[96]), b = Math.round(st[97]);
            String t = TafelApp.prefs.getString("neuroNotes", "");
            if (a >= 0 && b > a && b <= t.length()) w = "reading: " + t.substring(a, b);
            int e = Math.round(st[98]);
            return w + (e >= 0 ? (w.length() > 0 ? "   " : "") + "the words choose " + ENGINES[e] : "");
        } }, 12, true), 14, 10, 10, 1);
        g.add(new Ikeda.Text(this, new Ikeda.Text.Src() { public String text() {
            return String.format(Locale.US, "%d words · %.0f%% known · hollow marks: where they push", Math.round(st[95]), st[99] * 100);
        } }, 11, false), 14, 11, 10, 1);
        g.add(new AxesView(this), 14, 12, 10, 4);
    }

    String readNotesFile() {
        try { return Presets.read(new FileInputStream(new File(new File(TafelApp.root, "Neuro"), "notes.txt"))); } catch (Exception e) { return ""; }
    }

    /** to the module as UTF-8 bytes, four per event: begin, bytes, commit (the brain thread reads it) */
    void sendNotes(String text) {
        TafelApp.prefs.edit().putString("neuroNotes", text).apply();
        byte[] b;
        try { b = text.getBytes("UTF-8"); } catch (Exception e) { return; }
        int n = Math.min(b.length, 4000);
        Native.cmd(M, 20);
        for (int i = 0; i < n; i += 4) {
            float x = b[i] & 255, y = i + 1 < n ? b[i + 1] & 255 : 0, z = i + 2 < n ? b[i + 2] & 255 : 0, w = i + 3 < n ? b[i + 3] & 255 : 0;
            Native.event(M, Native.EV_CMD, 21, 0, 0, x, y, z, w);
        }
        Native.cmd(M, 22);
    }

    /** the strongest axes now: a bipolar ruler each, a tall tick at the value */
    class AxesView extends TView {
        final Paint lab = Ikeda.mono(Ikeda.TEXT2, 11);
        AxesView(android.content.Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            Integer[] idx = new Integer[35];
            for (int i = 0; i < 35; i++) idx[i] = i;
            java.util.Arrays.sort(idx, new java.util.Comparator<Integer>() { public int compare(Integer a, Integer b) { return Float.compare(Math.abs(st[60 + b]), Math.abs(st[60 + a])); } });
            int rows = 6;
            float rh = h / rows, x0 = w * 0.68f, half = w * 0.28f;
            for (int k = 0; k < rows; k++) {
                int a = idx[k];
                float v = Math.max(-1, Math.min(1, st[60 + a]));
                float cy = k * rh + rh * 0.55f;
                c.drawText(AXES[a], Theme.px(2), cy + Theme.px(4), lab);
                Ikeda.ruler(c, pFill, x0 - half, cy - Theme.px(4), x0 + half, cy + Theme.px(4), Theme.px(4), Theme.alpha(0xFFFFFFFF, 0.18f));
                float x = x0 + v * half;
                pFill.setColor(0xFFFFFFFF);
                c.drawRect(Math.min(x0, x), cy - Theme.px(2), Math.max(x0, x), cy + Theme.px(2), pFill);
                c.drawRect(x - 1, cy - Theme.px(7), x + 1, cy + Theme.px(7), pFill);
            }
        }
    }

    // ---------------------------------------------------------------------------------------------- gain
    void buildGain(Grid g) {
        g.add(new Ikeda.Win(this, 0x73, "output · limiter (master)", null), 14, 1, 10, 15);
        g.add(S("gain"), 14, 2, 10, 1);
        g.add(T("autogain", "auto gain"), 14, 3, 5, 1);
        g.add(T("match", "match engine levels"), 19, 3, 5, 1);
        g.add(S("mix"), 14, 4, 10, 1);
        g.add(S("width"), 14, 5, 10, 1);
        g.add(S("reverb"), 14, 6, 10, 1);
        g.add(S("size"), 14, 7, 10, 1);
        // the limiter moved to the master out (2026-12-03): these two set the master's, for every app
        g.add(new Ikeda.Slider(this, Param.of(Native.MASTER, "ceiling")), 14, 8, 10, 1);
        g.add(new Ikeda.Tabs(this, Param.of(Native.MASTER, "soft"), new String[] { "clean", "soft" }, null), 14, 9, 10, 1);
        g.add(new Meters(this), 14, 10, 10, 5);
    }

    /** level bars in the gain page's style: segmented grey columns, white near the top, a hold line */
    class Meters extends TView {
        final Paint lab = Ikeda.mono(Ikeda.TEXT2, 11), val = Ikeda.mono(Ikeda.TEXT, 11);
        Meters(android.content.Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            String[] names = { "layer 1", "layer 2", "output", "limiter" };
            float lim = ms[Native.MS_LIMIT_GR];
            float[] db = { st[10], st[11], st[8] > 0 ? (float) (20 * Math.log10(st[8])) : -60, -lim };
            String[] txt = { String.format(Locale.US, "%+.1f", st[10]), P("layerb").on() ? String.format(Locale.US, "%+.1f", st[11]) : "off",
                String.format(Locale.US, "%.1f", db[2]), String.format(Locale.US, "%.1f", lim) };
            float cw = w / 4f, top = Theme.px(6), bot = h - Theme.px(30);
            for (int i = 0; i < 4; i++) {
                float l = i * cw + cw * 0.3f, r = i * cw + cw * 0.7f;
                pFill.setColor(Ikeda.RAISED);
                c.drawRect(l, top, r, bot, pFill);
                float n = i < 2 ? Math.max(0, Math.min(1, (db[i] + 24) / 42f)) : (i == 2 ? Math.max(0, Math.min(1, (db[2] + 60) / 60f)) : Math.max(0, Math.min(1, lim / 12f)));
                if (i == 1 && !P("layerb").on()) n = 0;
                float y = bot - n * (bot - top);
                for (float s = bot; s > y; s -= Theme.px(4)) {
                    float frac = (bot - s) / (bot - top);
                    pFill.setColor(frac > 0.85f ? 0xFFFFFFFF : (frac > 0.6f ? 0xFFC8C8C8 : 0xFF7A7A7A));
                    c.drawRect(l, Math.max(y, s - Theme.px(3)), r, s, pFill);
                }
                if (n > 0) { pFill.setColor(0xFFFFFFFF); c.drawRect(l - Theme.px(3), y - 1, r + Theme.px(3), y + 1, pFill); }
                centerText(c, names[i], (l + r) / 2, h - Theme.px(20), lab);
                centerText(c, txt[i], (l + r) / 2, h - Theme.px(6), val);
            }
        }
    }

    float stat(int i) { return st[i]; }

    /** test hooks (tests/device.sh): --ei nspage 6 --es kiwi http://host:8073 --ef khz 9580 --ei rdin 1 --ef rddry 0.5 */
    @Override protected void onCreate(Bundle b) {
        if (getIntent() != null && getIntent().hasExtra("nspage")) page = getIntent().getIntExtra("nspage", 0);
        super.onCreate(b);
        radioTest(getIntent());
    }
    @Override protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        setIntent(i);
        if (i.hasExtra("nspage")) { page = i.getIntExtra("nspage", 0); rebuild(); }
        radioTest(i);
    }
    void radioTest(Intent i) {
        if (i == null) return;
        if (i.hasExtra("rdin")) P("rdin").set(i.getIntExtra("rdin", 0));
        if (i.hasExtra("rddry")) P("rddry").set(i.getFloatExtra("rddry", 0));
        if (i.hasExtra("enga")) P("enga").set(i.getIntExtra("enga", 0));
        if (i.hasExtra("kiwi")) NeuroRadioJ.run("connect", "{\"url\": " + NeuroRadioJ.q(i.getStringExtra("kiwi")) + "}");
        if (i.hasExtra("khz")) NeuroRadioJ.run("tune", "{\"kHz\": " + i.getFloatExtra("khz", 7100) + "}");
        if (i.hasExtra("nwr")) { NeuroRadioJ.run("nwrconnect", "{\"url\": " + NeuroRadioJ.q(i.getStringExtra("nwr")) + ", \"label\": \"test\"}"); }
    }
    int radioLog;
    int pageNo() { return page; }
    @Override protected void onPause() { NeuroRadioJ.page(0); super.onPause(); }

    @Override public void onTick() {
        Native.getState(Native.MASTER, ms);
        NeuroRadioPage.tick(this);
        // one line every 2 s while the radio is in use (tests/device.sh: logcat -s tafelradio)
        if (++radioLog % 60 == 0 && (P("rdin").get() > 0.5f || P("rddry").get() > 0.001f || page == PAGE_RADIO || Math.round(P("enga").get()) == 7)) {
            JSONObject s = NeuroRadioJ.obj("state", null);
            JSONObject rx = s.optJSONObject("rx");
            android.util.Log.i("tafelradio", String.format(Locale.US, "link=%s rx=%s kHz=%.2f mode=%s buffer=%.2f dbm=%.1f radiopeak=%.4f radioblocks=%.0f rdin=%.0f rddry=%.2f match=%b",
                s.optString("link"), rx == null ? "" : rx.optString("url"), s.optDouble("kHz"), s.optString("modeName"), s.optDouble("buffer"), s.optDouble("dbm"),
                st[200], st[201], P("rdin").get(), P("rddry").get(), s.optBoolean("match")));
        }
    }

    @Override public String[] help() {
        return new String[] {
            "the map — what it has learned: 12 x 12 kinds of sound; neighbours sound alike",
            "finger on the map — the sound comes from there (several fingers: from between them)",
            "shade — light where neighbours differ (the walls between kinds of sound)",
            "dots — how often the input lands there; hollow square — the input now; solid — the output",
            "learn — it learns from what the tap plays (quieter than the gate is ignored)",
            "move — let go and it wanders, dreams along learned paths, follows the input or flies a route",
            "in — what the network hears: internet radio, a search, any url, the browser, the mac link, files; tap → neurosonde",
            "synthesis — nine engines (ear = oneirophone's difference tones), two layers and a morph, each matched to the learned loudness",
            "ear tones — the network's pitch, or the input's own (at an interval, + harmonies), as tones the ear makes",
            "scenes — hold a snapshot to keep the sound, tap to recall; morph a ↔ b; a timeline of them",
            "gain — output, dry / wet, width, nebula; ceiling and clean / soft set the master limiter (every app passes it)",
            "radio — a kiwisdr receiver: drag the waterfall to tune, tap to jump, drag the passband edges, pinch to zoom; listen to it, feed it to the network or hear it dry",
            "radio · rx — receivers sorted by distance, users, free slots or snr; hold for a favourite; websdr.org opens in the browser",
            "radio · match — put the shortwave engine (sw) on a layer: its voices tune themselves so the radio sounds like the network",
            "wx — the weather at a place (or from the ip): now, forecast, alerts; 8 slots map any of 45 weather sources onto a control; noaa weather radio with same decoding",
            "feed it something long and varied: tap → radio, a file, or the mac link",
        };
    }

    static final String[] NN = { "c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b" };
    static String noteName(float hz) {
        int m = Math.round((float) (69 + 12 * Math.log(hz / 440.0) / Math.log(2)));
        return NN[((m % 12) + 12) % 12] + (m / 12 - 1);
    }

    /** the constellation: cells shaded by the u-matrix, dots for visits, the output (solid) and input (hollow) joined by a dashed line */
    class MapPainter implements Surface.Painter {
        final float[] um = new float[144], hits = new float[144], route = new float[32];
        final Paint fill = new Paint(), txt = Ikeda.mono(Ikeda.TEXT2, 11), line = new Paint(Paint.ANTI_ALIAS_FLAG), dash = new Paint(Paint.ANTI_ALIAS_FLAG);
        int frame, nRoute, trailN;
        final float[] trailX = new float[40], trailY = new float[40];
        { line.setStyle(Paint.Style.STROKE); dash.setStyle(Paint.Style.STROKE); dash.setColor(0x99FFFFFF); dash.setStrokeWidth(1); dash.setPathEffect(new DashPathEffect(new float[] { 4, 4 }, 0)); }

        float pos(float v, float size) { return (v * 11f + 0.5f) / 12f * size; }

        public void paint(Surface s, Canvas c, float w, float h) {
            if (frame++ % 6 == 0) {
                Native.readArray(M, 0, um);
                Native.readArray(M, 1, hits);
                nRoute = Native.readArray(M, 4, route) / 2;
            }
            c.drawColor(Ikeda.BG);
            float cw = w / 12f, ch = h / 12f;
            float umin = 1, umax = 0;
            for (float u : um) { umin = Math.min(umin, u); umax = Math.max(umax, u); }
            float urange = Math.max(1e-4f, umax - umin);
            for (int r = 0; r < 12; r++)
                for (int col = 0; col < 12; col++) {
                    int n = r * 12 + col;
                    int g = (int) (10 + 90 * Math.min(1, (um[n] - umin) / urange));
                    fill.setColor(0xFF000000 | (g << 16) | (g << 8) | g);
                    c.drawRect(col * cw + 1, r * ch + 1, (col + 1) * cw - 1, (r + 1) * ch - 1, fill);
                    float hv = hits[n];
                    float q = hv > 0.02f ? Theme.px(1.5f) + hv * Theme.px(4) : Theme.px(1);
                    fill.setColor(Theme.alpha(0xFFFFFFFF, hv > 0.02f ? 0.45f + 0.55f * hv : 0.25f));
                    float cx = (col + 0.5f) * cw, cy = (r + 0.5f) * ch;
                    c.drawRect(cx - q, cy - q, cx + q, cy + q, fill);
                }
            for (int i = 0; i < nRoute; i++) {
                float x = pos(route[2 * i], w), y = pos(route[2 * i + 1], h), q = Theme.px(6);
                line.setColor(0xFFFFFFFF); line.setStrokeWidth(1);
                c.drawRect(x - q, y - q, x + q, y + q, line);
                c.drawText(String.valueOf(i + 1), x + q + 3, y + 4, txt);
            }
            float ox = pos(st[0], w), oy = pos(st[1], h), ix = pos(st[2], w), iy = pos(st[3], h);
            c.drawLine(ix, iy, ox, oy, dash);
            // input: hollow square
            line.setColor(0xFFFFFFFF); line.setStrokeWidth(Theme.px(1.2f));
            float q = Theme.px(8);
            c.drawRect(ix - q, iy - q, ix + q, iy + q, line);
            c.drawText("input", ix + q + 4, iy - q, txt);
            // output: trail, then a solid square; it swells on strikes
            if (frame % 3 == 0) {
                System.arraycopy(trailX, 0, trailX, 1, 39); System.arraycopy(trailY, 0, trailY, 1, 39);
                trailX[0] = ox; trailY[0] = oy; trailN = Math.min(40, trailN + 1);
            }
            for (int i = 1; i < trailN; i++) {
                fill.setColor(Theme.alpha(0xFFFFFFFF, 0.45f * (1 - i / 40f)));
                c.drawRect(trailX[i] - 1.5f, trailY[i] - 1.5f, trailX[i] + 1.5f, trailY[i] + 1.5f, fill);
            }
            float sq = Theme.px(6 + 4 * Math.min(1, st[14]));
            fill.setColor(0xFFFFFFFF);
            c.drawRect(ox - sq, oy - sq, ox + sq, oy + sq, fill);
            line.setColor(0x99FFFFFF); line.setStrokeWidth(1);
            c.drawRect(ox - sq * 1.8f, oy - sq * 1.8f, ox + sq * 1.8f, oy + sq * 1.8f, line);
            c.drawText("output", ox + sq * 1.8f + 4, oy + 4, txt);
            // fingers: a measuring reticle (circle, ticks, crosshair) as in the original's probe
            for (int i = 0; i < 10; i++) if (s.fdown[i]) {
                float fx = s.fx[i] * w, fy = s.fy[i] * h, r = Theme.px(26);
                line.setColor(0xBFFFFFFF); line.setStrokeWidth(1);
                c.drawCircle(fx, fy, r, line);
                for (int k = 0; k < 36; k++) {
                    double a = k * Math.PI * 2 / 36;
                    float len = k % 9 == 0 ? Theme.px(7) : Theme.px(3);
                    c.drawLine(fx + (float) Math.cos(a) * r, fy + (float) Math.sin(a) * r, fx + (float) Math.cos(a) * (r + len), fy + (float) Math.sin(a) * (r + len), line);
                }
                c.drawLine(fx - r * 1.35f, fy, fx + r * 1.35f, fy, line);
                c.drawLine(fx, fy - r * 1.35f, fx, fy + r * 1.35f, line);
            }
            String info = ENGINES[Math.max(0, Math.min(8, Math.round(st[18])))] + String.format(Locale.US, "   %d frames heard", (int) st[5]) + (editRoute ? "   · tap to add route points" : "");
            c.drawText(info, Theme.px(8), h - Theme.px(8), txt);
        }
    }
}
