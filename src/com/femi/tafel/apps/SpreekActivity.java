package com.femi.tafel.apps;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.Environment;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.TextView;
import com.femi.tafel.BaseActivity;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.TafelApp;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Keys;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.SendTo;
import com.femi.tafel.ui.Surface;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * sp4 spreekbuis — Dutch as an instrument, with a speech computer inside (the user's Spreekbuis). Its own colours
 * (navy card, orange), faltung layout, nothing slanted. The speech computer works with no recordings at all: the
 * lesson's words are spoken by the same Klatt voice. A rendered voice bank can be pushed with tests/push-spreek.sh.
 */
public class SpreekActivity extends BaseActivity {
    static final int M = Native.SPREEK;
    static final int C_TRIGGER = 1, C_KEYB = 2, C_LISTS = 3, C_G_GATE = 4, C_WORD = 5, C_STOP = 6, C_VOWEL_AT = 7;
    static final String[] SOURCES = { "dict", "alpha", "keyb", "markov", "lettr", "list", "les" };
    static final String[] TRIG = { "auto", "trig", "gate", "ph.trg", "ph.gate" };
    static final String[] RATE = { "free", "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bar", "4 bar" };
    static final String[] ENGINES = { "classic", "vocoder", "vosinger" };
    static final String[] CHORDS = { "unison", "octave", "fifth", "major", "minor", "sus4", "maj7", "min7", "dim", "cluster" };
    static final String[] MICRO = { "equal", "just", "pythag", "meantn", "24-tet" };
    static final String[] CARRIER = { "saw", "pulse", "noise" };
    static final String[] KEYS = { "woorden", "klinker", "g", "woorden + klinker", "alles", "spraak" };
    static final String[] VSRC = { "zaag", "ruis", "tap", "zaag + tap", "loop", "wolk", "loop + wolk", "spraak", "alles" };
    static final String[] GLIDES = { "uit", "ɛi (ij/ei)", "œy (ui)", "ʌu (ou/au)" };
    static final String[] SETS = { "woorden", "zinnen", "gesprek", "alles" };
    static final String[] DLY = { "1/16", "1/8", "1/8d", "1/4", "1/4d", "1/2" };
    static final String[] SHAPES = { "sin", "tri", "saw", "sqr", "s&h" };
    static final String[] CVSRC = { "knob", "lfo1", "lfo2", "lfo3", "lfo4", "vel", "listen", "rand", "woord", "bank", "spraak", "klink x", "klink y" };
    static final String[] DEST = { "---", "pitch", "formnt", "inton", "bright", "speed", "emotn", "start", "fine", "crush", "delay", "reverb", "width",
            "klink x", "klink y", "wolk d", "wolk p", "wolk t", "loop t", "g nl-be", "fluist" };
    // the vowel chart (x front..back, y close..open) as in Dsp.h
    static final String[] VIPA = { "i", "y", "u", "ɪ", "ʏ", "e", "ø", "o", "ə", "ɔ", "ɛ", "a", "ɑ" };
    static final float[] VX = { 0.00f, 0.30f, 1.00f, 0.15f, 0.40f, 0.05f, 0.35f, 0.95f, 0.50f, 0.90f, 0.15f, 0.35f, 0.80f };
    static final float[] VY = { 0.00f, 0.00f, 0.00f, 0.25f, 0.25f, 0.38f, 0.38f, 0.38f, 0.52f, 0.62f, 0.66f, 1.00f, 1.00f };

    @Override public int mod() { return M; }
    @Override public String title() { return "spreekbuis"; }
    @Override public String[] pages() { return new String[] { "spraak", "stem", "klinker", "g", "loop/wolk", "fx", "mod" }; }

    static File root() { return new File(Environment.getExternalStorageDirectory(), "Tafel/Spreekbuis"); }

    @Override protected void onCreate(android.os.Bundle b) {
        super.onCreate(b);
        getWindow().setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_STATE_HIDDEN | android.view.WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        copyData();
    }

    /** the dictionaries + course items from the APK to /sdcard/Tafel/Spreekbuis/data (once per app version) */
    void copyData() {
        new Thread(new Runnable() { public void run() {
            try {
                File d = new File(root(), "data");
                d.mkdirs();
                int ver = getPackageManager().getPackageInfo(getPackageName(), 0).versionCode;
                File mark = new File(d, "version");
                String have = mark.exists() ? new String(readAll(new java.io.FileInputStream(mark)), "UTF-8").trim() : "";
                if (have.equals(String.valueOf(ver)) && new File(d, "items.tsv").exists()) return;
                String[] names = getAssets().list("spreek");
                // items.tsv last: the engine starts reading when it appears
                for (String n : names) if (!n.equals("items.tsv")) copy("spreek/" + n, new File(d, n));
                copy("spreek/items.tsv", new File(d, "items.tsv"));
                FileOutputStream o = new FileOutputStream(mark);
                o.write(String.valueOf(ver).getBytes("UTF-8"));
                o.close();
            } catch (Exception e) {
                android.util.Log.w("tafel", "spreekbuis data copy failed: " + e);
            }
        } }, "spreek-data").start();
    }

    void copy(String asset, File to) throws java.io.IOException {
        InputStream in = getAssets().open(asset);
        File tmp = new File(to.getPath() + ".tmp");
        OutputStream out = new FileOutputStream(tmp);
        byte[] buf = new byte[65536];
        int n;
        while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        in.close();
        out.close();
        tmp.renameTo(to);
    }

    static byte[] readAll(InputStream in) throws java.io.IOException {
        java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream();
        byte[] b = new byte[8192];
        int n;
        while ((n = in.read(b)) > 0) o.write(b, 0, n);
        in.close();
        return o.toByteArray();
    }

    // ---------------------------------------------------------------- strings from the engine
    final float[] tmp = new float[256];
    String text(int which) {
        int n = Native.readArray(M, which, tmp);
        StringBuilder s = new StringBuilder();
        for (int i = 0; i < n; i++) s.appendCodePoint((int) tmp[i]);
        return s.toString();
    }

    /** a choice that opens a list (for long option sets: chords, sources, destinations) */
    class Pick extends Btn {
        final Param p;
        final String[] names;
        Pick(Context c, final Param p, final String[] names) {
            super(c, "");
            this.p = p;
            this.names = names;
            onTap = new Runnable() { public void run() {
                new AlertDialog.Builder(SpreekActivity.this, AlertDialog.THEME_HOLO_DARK).setTitle(lc(p.label))
                    .setItems(names, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) { p.set(p.min + w); invalidate(); } }).show();
            } };
        }
        @Override public boolean tick() {
            int i = Math.round(p.get() - p.min);
            String t = lc(p.label) + "  " + (i >= 0 && i < names.length ? names[i] : "?") + " ▾";
            if (!t.equals(text)) { text = t; return true; }
            return false;
        }
    }

    static String lc(String s) { return s.toLowerCase(java.util.Locale.US); }

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 17, 1);
        g.add(Btn.toggle(this, P("spraak_on"), "spraak"), 17, 0, 3, 1);
        Btn say = Btn.action(this, "!", new Runnable() { public void run() { Native.cmd(M, C_TRIGGER); } });
        say.primary = true;
        g.add(say, 20, 0, 2, 1);
        g.add(Btn.action(this, "stil", new Runnable() { public void run() { Native.cmd(M, C_STOP); } }), 22, 0, 2, 1);
        switch (page) {
            case 0: buildSpraak(g); break;
            case 1: buildStem(g); break;
            case 2: buildKlinker(g); break;
            case 3: buildG(g); break;
            case 4: buildLoop(g); break;
            case 5: buildFx(g); break;
            default: buildMod(g); break;
        }
    }

    // ---------------------------------------------------------------- spraak: the speech computer, played
    EditText input;

    void buildSpraak(Grid g) {
        g.add(new Card(this), 0, 1, 16, 6);
        g.add(new Mouth(this), 16, 1, 8, 6);
        input = new EditText(this);
        input.setSingleLine();
        input.setTextColor(Theme.cur.ink);
        input.setHintTextColor(Theme.cur.dim);
        input.setTypeface(Theme.mono);
        input.setHint("typ iets en druk op zeg");
        input.setText(TafelApp.prefs.getString("spreekText", ""));
        input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        input.setImeOptions(EditorInfo.IME_ACTION_SEND);
        input.setBackgroundColor(Theme.cur.tint);
        input.setTextSize(16);
        input.setPadding((int) Theme.px(8), 0, (int) Theme.px(8), 0);
        input.setGravity(android.view.Gravity.CENTER_VERTICAL);
        input.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            public boolean onEditorAction(TextView v, int id, KeyEvent e) { sendText(true); return true; }
        });
        g.add(input, 0, 7, 14, 1);
        Btn zeg = Btn.action(this, "zeg", new Runnable() { public void run() { sendText(true); } });
        zeg.primary = true;
        g.add(zeg, 14, 7, 3, 1);
        g.add(Btn.action(this, "als bron", new Runnable() { public void run() { sendText(false); Param.of(M, "source").set(2); } }), 17, 7, 4, 1);
        g.add(Btn.action(this, "lijsten", new Runnable() { public void run() { editList(); } }), 21, 7, 3, 1);
        Seg src = new Seg(this, P("source"), SOURCES);
        src.title = null;
        g.add(src, 0, 8, 14, 1);
        Seg lang = new Seg(this, P("lang"), "en", "nl");
        lang.title = null;
        g.add(lang, 14, 8, 4, 1);
        Seg voice = new Seg(this, P("voice"), "man", "vrouw");
        voice.title = null;
        g.add(voice, 18, 8, 6, 1);
        Seg trig = new Seg(this, P("trig"), TRIG);
        trig.title = null;
        g.add(trig, 0, 9, 10, 1);
        Seg rate = new Seg(this, P("rate"), RATE);
        rate.title = null;
        g.add(rate, 10, 9, 14, 1);
        g.add(new Fader(this, P("pitch")), 0, 10, 8, 1);
        g.add(new Fader(this, P("speed")), 8, 10, 8, 1);
        g.add(new Fader(this, P("inton")), 16, 10, 8, 1);
        g.add(new Pick(this, P("keys"), KEYS), 0, 11, 6, 1);
        g.add(new Fader(this, P("list")), 6, 11, 6, 1);
        Seg order = new Seg(this, P("order"), "seq", "rand");
        order.title = null;
        g.add(order, 12, 11, 4, 1);
        g.add(new Fader(this, P("level")), 16, 11, 8, 1);
        Keys k = new Keys(this, M);
        k.base = 48;
        k.octaves = 2;
        g.add(k, 0, 12, 24, 3);
        // feed the voice into another app (neurosonde, grainfield, openprocess, cassetter ...)
        g.add(new SendTo(this, M), 0, 15, 24, 1);
    }

    void sendText(boolean speakNow) {
        String t = input == null ? "" : input.getText().toString().trim();
        TafelApp.prefs.edit().putString("spreekText", t).apply();
        try {
            File f = new File(root(), "keyb.txt");
            root().mkdirs();
            FileOutputStream o = new FileOutputStream(f);
            o.write(t.getBytes("UTF-8"));
            o.close();
        } catch (Exception e) { toast("can't write keyb.txt"); return; }
        Native.cmd(M, C_KEYB, speakNow ? 1 : 0);
        if (input != null) {
            android.view.inputmethod.InputMethodManager im = (android.view.inputmethod.InputMethodManager) getSystemService(INPUT_METHOD_SERVICE);
            im.hideSoftInputFromWindow(input.getWindowToken(), 0);
        }
    }

    /** edit the current list (one line per thing to say) */
    void editList() {
        final int n = Math.round(Param.of(M, "list").get());
        final File f = new File(root(), String.format(java.util.Locale.US, "lists/list%02d.txt", n));
        String cur = "";
        try { cur = new String(readAll(new java.io.FileInputStream(f)), "UTF-8"); } catch (Exception ignored) {}
        final EditText e = new EditText(this);
        e.setText(cur);
        e.setMinLines(6);
        e.setGravity(android.view.Gravity.TOP);
        new AlertDialog.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("lijst " + n + " · een regel per zin").setView(e)
            .setPositiveButton("bewaar", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                try {
                    f.getParentFile().mkdirs();
                    FileOutputStream o = new FileOutputStream(f);
                    o.write(e.getText().toString().getBytes("UTF-8"));
                    o.close();
                    Native.cmd(M, C_LISTS);
                    Param.of(M, "source").set(5);
                } catch (Exception ex) { toast("can't save the list"); }
            } }).setNegativeButton("annuleer", null).show();
    }

    /** the navy card: what is being said, the word now in orange */
    class Card extends TView {
        final Paint big = Theme.text(f.ink, 30, true), mid = Theme.text(f.ink, 17, false), sm = Theme.mono(f.dim, 12, false);
        Card(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            pFill.setColor(Theme.mix(f.ground, 0xFF000000, 0.25f));
            c.drawRect(0, 0, w, h, pFill);
            String t = text(1), word = text(2);
            boolean speaking = st[7] > 0.5f;
            c.drawText(speaking ? "spraak zegt" : "spraak", Theme.px(14), Theme.px(22), sm);
            // the utterance, wrapped, the current word in orange
            String[] ws = t.split(" ");
            float x = Theme.px(14), y = Theme.px(64), lh = Theme.px(40);
            int wi = (int) st[9];
            int idx = 0;
            for (String s : ws) {
                if (s.length() == 0) continue;
                float sw = big.measureText(s + " ");
                if (x + sw > w - Theme.px(14) && x > Theme.px(14)) { x = Theme.px(14); y += lh; }
                if (y > h - Theme.px(30)) break;
                big.setColor(speaking && idx == wi ? accent : f.ink);
                c.drawText(s, x, y, big);
                x += sw;
                idx++;
            }
            big.setColor(f.ink);
            String ph = text(3);
            String state = bankState();
            c.drawText((ph.length() > 0 ? "/" + ph + "/   " : "") + state, Theme.px(14), h - Theme.px(12), sm);
        }
    }

    String bankState() {
        int s = (int) st[16];
        switch (s) {
            case 0: return "woordenbank: data wordt klaargezet…";
            case 1: return "woordenbank: woordenboeken laden…";
            case 2: return String.format(java.util.Locale.US, "woordenbank: les %d wordt ingesproken %d%%", (int) Param.of(M, "loop_unit").get(), Math.round(st[45] * 100));
            default: return String.format(java.util.Locale.US, "woordenbank: les %d · %d items · %s", (int) st[46], (int) st[15], st[50] > 0.5f ? "opgenomen stem" : "ingebouwde stem");
        }
    }

    /** a rectangular mouth: open from the phoneme's F1, wide from its F2 */
    class Mouth extends TView {
        float o, wd;
        Mouth(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            zone(c, 0, 0, w, h, false);
            o += (st[47] - o) * 0.5f;
            wd += (st[48] - wd) * 0.5f;
            float mw = w * (0.35f + 0.4f * wd), mh = Math.max(Theme.px(4), h * 0.55f * o);
            float cx = w / 2, cy = h * 0.55f;
            pFill.setColor(f.ink);
            c.drawRect(cx - mw / 2 - Theme.px(6), cy - mh / 2 - Theme.px(6), cx + mw / 2 + Theme.px(6), cy + mh / 2 + Theme.px(6), pFill);
            pFill.setColor(Theme.mix(f.ground, 0xFF000000, 0.6f));
            c.drawRect(cx - mw / 2, cy - mh / 2, cx + mw / 2, cy + mh / 2, pFill);
            if (o > 0.25f) { pFill.setColor(accent); c.drawRect(cx - mw * 0.3f, cy + mh * 0.15f, cx + mw * 0.3f, cy + mh / 2, pFill); }
            Paint t = Theme.mono(f.dim, 12, false);
            c.drawText("mond", Theme.px(8), Theme.px(18), t);
        }
    }

    // ---------------------------------------------------------------- stem: engine, chords, tuning
    void buildStem(Grid g) {
        Seg eng = new Seg(this, P("engine"), ENGINES);
        g.add(eng, 0, 1, 12, 2);
        g.add(new Pick(this, P("chord"), CHORDS), 12, 1, 6, 1);
        g.add(new Fader(this, P("poly")), 18, 1, 6, 1);
        Seg mic = new Seg(this, P("micro"), MICRO);
        g.add(mic, 12, 2, 12, 2);
        g.add(new Fader(this, P("formant")), 0, 4, 12, 1);
        g.add(new Fader(this, P("bright")), 12, 4, 12, 1);
        g.add(new Fader(this, P("emotion")), 0, 5, 12, 1);
        g.add(new Fader(this, P("start")), 12, 5, 12, 1);
        g.add(new Fader(this, P("fine")), 0, 6, 12, 1);
        g.add(new Fader(this, P("glide")), 12, 6, 12, 1);
        g.add(new Fader(this, P("root")), 0, 7, 12, 1);
        g.add(Btn.toggle(this, P("retrig"), "retrigger"), 12, 7, 6, 1);
        g.add(new Fader(this, P("bands")), 0, 8, 12, 1);
        Seg car = new Seg(this, P("carrier"), CARRIER);
        car.title = "vocoder carrier (a tap in the patch bay replaces it)";
        g.add(car, 12, 8, 12, 2);
        Seg vm = new Seg(this, P("vocmod"), "spraak", "loop", "wolk", "loop + wolk");
        vm.title = "the vocoder listens to";
        g.add(vm, 0, 10, 12, 2);
        TView note = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                Paint t = Theme.text(f.ink, 13, false);
                String[] l = {
                    "classic: the voice itself, up to 4 voices",
                    "vocoder: speech shapes saw / pulse / noise or the tap",
                    "vosinger: speech sings the held keys or the chord",
                    "tunings: equal, just, pythagorean, meantone, 24-tet",
                };
                float y = Theme.px(14);
                for (String s : l) { c.drawText(fit(s, t, getWidth()), 0, y, t); y += Theme.px(20); }
            }
        };
        g.add(note, 12, 10, 12, 4);
        Keys k = new Keys(this, M);
        k.base = 48;
        k.octaves = 2;
        g.add(k, 0, 14, 24, 2);
    }

    // ---------------------------------------------------------------- klinker: the vowel chart
    void buildKlinker(Grid g) {
        Surface chart = new Surface(this, M, 0);
        chart.painter = new Surface.Painter() { public void paint(Surface v, Canvas c, float w, float h) { paintChart(v, c, w, h); } };
        g.add(chart, 0, 1, 14, 11);
        g.add(Btn.toggle(this, P("vowel_on"), "aan"), 14, 1, 4, 1);
        g.add(new Fader(this, P("vowel_level")), 18, 1, 6, 1);
        g.add(new Pick(this, P("vowel_src"), VSRC), 14, 2, 10, 1);
        Seg gl = new Seg(this, P("vowel_glide"), GLIDES);
        gl.title = "glide (tweeklanken)";
        g.add(gl, 14, 3, 10, 2);
        g.add(new Fader(this, P("vowel_rate")), 14, 5, 10, 1);
        g.add(new Fader(this, P("vowel_noise")), 14, 6, 10, 1);
        g.add(new Fader(this, P("vowel_q")), 14, 7, 10, 1);
        g.add(new Fader(this, P("vowel_shift")), 14, 8, 10, 1);
        g.add(new Fader(this, P("vowel_attack")), 14, 9, 10, 1);
        g.add(new Fader(this, P("vowel_release")), 14, 10, 10, 1);
        g.add(new Pick(this, P("keys"), KEYS), 14, 11, 10, 1);
        Keys k = new Keys(this, M);
        k.base = 36;
        k.octaves = 3;
        g.add(k, 0, 12, 24, 4);
    }

    void paintChart(Surface v, Canvas c, float w, float h) {
        Paint t = Theme.text(v.f.ink, 26, true), sm = Theme.mono(v.f.dim, 11, false);
        Paint fl = new Paint();
        fl.setColor(v.f.rule15);
        for (int i = 1; i < 4; i++) { c.drawRect(w * i / 4, 0, w * i / 4 + 1, h, fl); c.drawRect(0, h * i / 4, w, h * i / 4 + 1, fl); }
        float pad = Theme.px(24);
        for (int i = 0; i < VIPA.length; i++) {
            float x = pad + VX[i] * (w - 2 * pad), y = pad + VY[i] * (h - 2 * pad);
            float tw = t.measureText(VIPA[i]);
            c.drawText(VIPA[i], x - tw / 2, y + Theme.px(10), t);
        }
        c.drawText("voor", Theme.px(6), h - Theme.px(6), sm);
        c.drawText("achter", w - Theme.px(6) - sm.measureText("achter"), h - Theme.px(6), sm);
        c.drawText("gesloten", Theme.px(6), Theme.px(14), sm);
        // where the chart is now (the glide moves it too)
        float px = st[10], py = st[11], env = st[43];
        float x = pad + px * (w - 2 * pad), y = pad + py * (h - 2 * pad);
        float s = Theme.px(12 + 16 * Math.min(1f, env));
        fl.setColor(v.accent);
        c.drawRect(x - s, y - s, x + s, y + s, fl);
        fl.setColor(v.f.edge);
        c.drawRect(x - Theme.px(1), y - s - Theme.px(6), x + Theme.px(1), y + s + Theme.px(6), fl);
        String fs = String.format(java.util.Locale.US, "f1 %.0f · f2 %.0f · f3 %.0f hz", st[12], st[13], st[14]);
        c.drawText(fs, (w - sm.measureText(fs)) / 2, h - Theme.px(6), sm);
    }

    // ---------------------------------------------------------------- g
    void buildG(Grid g) {
        Surface pad = new Surface(this, M, 1);
        pad.painter = new Surface.Painter() { public void paint(Surface v, Canvas c, float w, float h) {
            Paint big = Theme.text(v.f.ink, 34, true), sm = Theme.mono(v.f.dim, 12, false);
            c.drawText("x  hard (holland)", Theme.px(12), h / 2, big);
            c.drawText("ɣ  zacht (vlaanderen)", w - Theme.px(12) - big.measureText("ɣ  zacht (vlaanderen)"), h / 2 + Theme.px(46), big);
            c.drawText("hoger ↑", Theme.px(12), Theme.px(20), sm);
            float soft = Param.of(M, "g_soft").get();
            Paint fl = new Paint();
            fl.setColor(v.accent);
            c.drawRect(soft * w - Theme.px(2), 0, soft * w + Theme.px(2), h, fl);
            float lvl = Math.min(1f, st[4] * 3);
            fl.setColor(Theme.alpha(v.accent, 0.6f));
            c.drawRect(0, h - Theme.px(10), w * lvl, h, fl);
        } };
        g.add(pad, 0, 1, 16, 11);
        g.add(Btn.toggle(this, P("g_on"), "g aan (keys)"), 16, 1, 8, 1);
        g.add(new Fader(this, P("g_level")), 16, 2, 8, 1);
        g.add(new Fader(this, P("g_soft")), 16, 3, 8, 1);
        g.add(new Fader(this, P("g_rasp")), 16, 4, 8, 1);
        g.add(new Fader(this, P("g_voice")), 16, 5, 8, 1);
        g.add(new Fader(this, P("g_harm")), 16, 6, 8, 1);
        g.add(new Fader(this, P("g_release")), 16, 7, 8, 1);
        String[] words = { "goed", "gaan", "Groningen", "lachen", "acht", "graag" };
        for (int i = 0; i < 6; i++) {
            final String w = words[i];
            g.add(Btn.action(this, w, new Runnable() { public void run() { sayText(w); } }), 16 + (i % 2) * 4, 8 + (i / 2), 4, 1);
        }
        Keys k = new Keys(this, M);
        k.base = 36;
        k.octaves = 3;
        g.add(k, 0, 12, 24, 4);
    }

    /** say a word now through the speech computer (writes keyb.txt like the text field) */
    void sayText(String t) {
        try {
            root().mkdirs();
            FileOutputStream o = new FileOutputStream(new File(root(), "keyb.txt"));
            o.write(t.getBytes("UTF-8"));
            o.close();
            Native.cmd(M, C_KEYB, 1);
        } catch (Exception e) { toast("can't write keyb.txt"); }
    }

    // ---------------------------------------------------------------- loop + wolk
    void buildLoop(Grid g) {
        g.add(new Karaoke(this), 0, 1, 14, 6);
        g.add(Btn.toggle(this, P("loop_on"), "loop"), 14, 1, 4, 1);
        g.add(new Fader(this, P("loop_level")), 18, 1, 6, 1);
        g.add(new Fader(this, P("loop_unit")), 14, 2, 10, 1);
        Seg set = new Seg(this, P("loop_set"), SETS);
        set.title = null;
        g.add(set, 14, 3, 10, 1);
        Seg bars = new Seg(this, P("loop_bars"), "1", "2", "4");
        bars.title = "call bars";
        g.add(bars, 14, 4, 5, 2);
        Seg gap = new Seg(this, P("loop_gap"), "0", "1", "2", "4");
        gap.title = "answer bars";
        g.add(gap, 19, 4, 5, 2);
        Seg ord = new Seg(this, P("loop_order"), "op volgorde", "willekeurig");
        ord.title = null;
        g.add(ord, 14, 6, 10, 1);
        g.add(Btn.toggle(this, P("loop_whisper"), "fluister engels"), 0, 7, 7, 1);
        g.add(Btn.toggle(this, P("loop_echo"), "spraak antwoordt"), 7, 7, 7, 1);
        g.add(new Fader(this, P("loop_pitch")), 14, 7, 10, 1);
        Seg lt = new Seg(this, P("loop_trig"), "uit", "trigger", "trigger + toon");
        lt.title = "loop words trigger spraak";
        g.add(lt, 0, 8, 14, 2);
        g.add(new Fader(this, P("whisper_level")), 14, 8, 10, 1);
        // wolk
        g.add(Btn.toggle(this, P("cloud_on"), "wolk"), 0, 10, 4, 1);
        g.add(new Fader(this, P("cloud_level")), 4, 10, 10, 1);
        g.add(new Fader(this, P("cloud_density")), 14, 10, 10, 1);
        g.add(new Fader(this, P("cloud_size")), 0, 11, 8, 1);
        g.add(new Fader(this, P("cloud_scatter")), 8, 11, 8, 1);
        g.add(new Fader(this, P("cloud_pos")), 16, 11, 8, 1);
        g.add(new Fader(this, P("cloud_pitch")), 0, 12, 8, 1);
        g.add(new Fader(this, P("cloud_spread")), 8, 12, 8, 1);
        g.add(new Fader(this, P("cloud_reverse")), 16, 12, 8, 1);
        g.add(new Fader(this, P("cloud_whisper")), 0, 13, 8, 1);
        g.add(new Pick(this, P("keys"), KEYS), 8, 13, 8, 1);
        Keys k = new Keys(this, M);
        k.base = 36;
        k.octaves = 3;
        g.add(k, 0, 14, 24, 2);
    }

    /** the lesson item now playing, word by word, the English below */
    class Karaoke extends TView {
        final Paint big = Theme.text(f.ink, 32, true), en = Theme.text(f.dim, 18, false), sm = Theme.mono(f.dim, 12, false);
        Karaoke(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            pFill.setColor(Theme.mix(f.ground, 0xFF000000, 0.25f));
            c.drawRect(0, 0, w, h, pFill);
            int cur = (int) st[17];
            float x = Theme.px(14), y = Theme.px(64);
            for (int i = 0; i < 40; i++) {
                String s = text(100 + i);
                if (s.length() == 0) break;
                float sw = big.measureText(s + " ");
                if (x + sw > w - Theme.px(14) && x > Theme.px(14)) { x = Theme.px(14); y += Theme.px(40); }
                big.setColor(i == cur ? accent : f.ink);
                c.drawText(s, x, y, big);
                x += sw;
            }
            big.setColor(f.ink);
            c.drawText(fit(text(5), en, w - Theme.px(28)), Theme.px(14), y + Theme.px(34), en);
            c.drawText(bankState(), Theme.px(14), h - Theme.px(12), sm);
            c.drawText("loop · wolk", Theme.px(14), Theme.px(22), sm);
        }
    }

    // ---------------------------------------------------------------- fx
    void buildFx(Grid g) {
        Seg src = new Seg(this, P("fx_src"), "spraak", "alles");
        src.title = "the effects take";
        g.add(src, 0, 1, 12, 2);
        g.add(new Fader(this, P("bits")), 0, 3, 12, 1);
        g.add(new Fader(this, P("down")), 12, 3, 12, 1);
        g.add(new Fader(this, P("width")), 0, 4, 12, 1);
        Seg dt = new Seg(this, P("dlytime"), DLY);
        dt.title = "echo time";
        g.add(dt, 0, 5, 12, 2);
        g.add(new Fader(this, P("dlymix")), 12, 5, 12, 1);
        g.add(new Fader(this, P("dlyfb")), 12, 6, 12, 1);
        g.add(new Fader(this, P("revmix")), 0, 7, 12, 1);
        g.add(new Fader(this, P("revsize")), 12, 7, 12, 1);
        g.add(new Fader(this, P("space")), 0, 9, 12, 1);
        g.add(new Fader(this, P("master")), 12, 9, 12, 1);
        Btn low = Btn.toggle(this, P("lowpower"), "low power");
        low.sub = "voice, klinker, vocoder, room at half rate";
        g.add(low, 0, 10, 12, 1);
        TView lowNote = new TView(this) {
            final Paint t = Theme.mono(f.dim, 12, false);
            int shown = -1;
            @Override protected void onDraw(Canvas c) {
                leftText(c, fit(Param.of(M, "lowpower").on() ? "about a third of the old cpu, the same voice" : "everything at 44.1 khz: about 1.5x the cpu of low power", t, getWidth()), 0, getHeight() / 2, t);
            }
            @Override public boolean tick() { int v = Param.of(M, "lowpower").on() ? 1 : 0; if (v != shown) { shown = v; return true; } return false; }
        };
        g.add(lowNote, 12, 10, 12, 1);
        // feed spreekbuis into another app; shows what it is sent to now
        g.add(new SendTo(this, M), 0, 11, 24, 2);
        g.add(new Levels(this), 0, 13, 24, 3);
    }

    class Levels extends TView {
        final String[] names = { "loop", "wolk", "fluister", "klinker", "g", "spraak", "uit" };
        Levels(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), cw = w / names.length;
            for (int i = 0; i < names.length; i++) {
                float v = Math.min(1f, st[i]);
                pFill.setColor(f.rule25);
                c.drawRect(i * cw + 6, h - Theme.px(22), (i + 1) * cw - 6, h - Theme.px(21), pFill);
                pFill.setColor(accent);
                c.drawRect(i * cw + 6, (h - Theme.px(22)) * (1 - v), (i + 1) * cw - 6, h - Theme.px(22), pFill);
                centerText(c, names[i], i * cw + cw / 2, h - Theme.px(10), pLabel);
            }
        }
    }

    // ---------------------------------------------------------------- mod
    void buildMod(Grid g) {
        for (int k = 0; k < 4; k++) {
            g.add(new Fader(this, P("lfo" + (k + 1) + "rate")), 0, 1 + k, 8, 1);
            Seg s = new Seg(this, P("lfo" + (k + 1) + "shape"), SHAPES);
            s.title = null;
            g.add(s, 8, 1 + k, 8, 1);
            g.add(new LfoView(this, k), 16, 1 + k, 8, 1);
        }
        for (int k = 0; k < 4; k++) {
            g.add(new Pick(this, P("cv" + (k + 1) + "src"), CVSRC), 0, 6 + k, 6, 1);
            g.add(new Pick(this, P("cv" + (k + 1) + "dst"), DEST), 6, 6 + k, 6, 1);
            g.add(new Fader(this, P("cv" + (k + 1) + "amt")), 12, 6 + k, 6, 1);
            g.add(new Fader(this, P("cv" + (k + 1))), 18, 6 + k, 6, 1);
        }
        for (int k = 0; k < 3; k++) {
            g.add(new Fader(this, P("m" + (k + 1))), k * 8, 11, 8, 1);
            g.add(new Pick(this, P("m" + (k + 1) + "dst"), DEST), k * 8, 12, 8, 1);
        }
        TView note = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                Paint t = Theme.text(f.ink, 13, false);
                c.drawText("slots: a source (lfo, velocity, listen, random, word onsets, bank / spraak loudness, the vowel chart) moves a destination", 0, Theme.px(16), t);
                c.drawText("macros m1–m3 push their destination by their value; 'listen' = the tap's listen-mode loudness", 0, Theme.px(36), t);
            }
        };
        g.add(note, 0, 13, 24, 3);
    }

    class LfoView extends TView {
        final int k;
        LfoView(Context c, int k) { super(c); this.k = k; }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), v = st[18 + k];
            pFill.setColor(f.rule35);
            c.drawRect(0, h / 2, w, h / 2 + 1, pFill);
            pFill.setColor(accent);
            float x = (v * 0.5f + 0.5f) * w;
            c.drawRect(Math.min(w / 2, x), h * 0.25f, Math.max(w / 2, x), h * 0.75f, pFill);
        }
    }

    @Override public String[] help() {
        switch (page) {
            case 2: return new String[] {
                "drag on the chart — the vowel: front (left) to back (right), close (top) to open (bottom)",
                "keys — play the vowel at that pitch (keys play: klinker or alles)",
                "source — zaag / ruis, the tap (anything playing into tafel), or the loop, wolk, spraak heard through the chart",
                "glide — ɛi, œy, ʌu: the dutch diphthongs move the chart by themselves",
            };
            case 3: return new String[] {
                "touch the pad — the dutch g: left hard /x/ (holland), right soft /ɣ/ (flanders), higher up = higher",
                "rasp — the uvular scrape · voicing — how much voice in the soft g",
                "word buttons — the speech computer says a word with a g in it",
            };
            case 4: return new String[] {
                "loop — the lesson as call and response on the tempo: the dutch, then the english whispered",
                "les — which lesson (1–36); its words are spoken by the built-in voice the first time",
                "spraak antwoordt — the speech computer repeats each item in the answer bars",
                "wolk — a granular cloud of the lesson's words; hold keys (keys play: woorden) to choose them",
            };
            case 5: return new String[] {
                "fx — bitcrush, width, ping-pong echo, reverb; 'the effects take' the speech or everything",
                "send to — tap an app (neurosonde, grainfield, openprocess, cassetter …) to feed spreekbuis into it; it starts if it was off",
                "direct — spreekbuis straight to the master too; off = only heard through the apps it is sent to",
                "low power (on by default) — the voice, klinker, vocoder and room run at half rate: about a third of the cpu, the same voice",
            };
            case 6: return new String[] {
                "four lfos, four slots (source → destination × amount), three macros",
                "tap a source / destination to choose it from the list",
            };
            default: return new String[] {
                "! (top) — say the next thing now · stil — stop talking",
                "type in the field + zeg — the speech computer says it (dutch or english, see language)",
                "als bron — keep saying what you typed (source keyb) on every trigger",
                "lijsten — edit a list (one line per sentence); source list says them in order or at random",
                "source — dict (random words), alpha, keyb, markov (made-up sentences), lettr (sound poetry), list, les",
                "trigger auto + rate — it talks by itself on the tempo; trig / gate — the keys start it",
                "ph.trg / ph.gate — every key press steps to the next phoneme",
                "keys — the pitch it speaks at (several keys = chords on the classic engine)",
                "send to (bottom) — feed the voice into another app; direct = also straight to the master (fx page: low power)",
            };
        }
    }
}
