package com.femi.tafel.apps;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.view.MotionEvent;
import android.widget.EditText;
import android.widget.LinearLayout;
import com.femi.tafel.Native;
import com.femi.tafel.Param;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Immersive;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Neurosonde's radio and weather pages on the tablet (Neurosonde 1.2, after its RadioView / WeatherView): the KiwiSDR
 * receiver with its waterfall, tuning by touch, two VFOs, modes, passband, the signal chain, receivers, memories,
 * logbook, recording, space weather and the shortwave engine's match view; the weather (place, now, forecast,
 * alerts), its 45 sources mapped onto the controls, and NOAA Weather Radio with SAME decoding. Its own look:
 * black, white hairlines, ruler ticks, mono numbers.
 */
final class NeuroRadioPage {
    static JSONObject S = new JSONObject();      // the hub's "state", polled ~5x a second
    static int tickN;
    static int sub = 0, wxSub = 0;
    static boolean fine = false;
    static final String[] MODES = { "am", "sam", "lsb", "usb", "cw", "fm" };

    static void tick(NeuroActivity a) {
        if (++tickN % 6 != 0) return;
        if (a.pageNo() == NeuroActivity.PAGE_RADIO) S = NeuroRadioJ.obj("state", null);
    }

    /** 1.2: listening makes the radio what the network hears (1 shortwave, 2 weather radio; kept mixed with the input
        when the input was already in) */
    static void becomesInput(NeuroActivity a, int src) {
        Param p = a.P("rdin");
        int cur = Math.round(p.get());
        int to = cur == 0 ? src : (cur == 1 || cur == 2) ? src : (src == 1 ? 3 : 4);
        if (to != cur) p.set(to);
    }

    static String f1(double v) { return String.format(Locale.US, "%.1f", v); }

    // =============================================================================================== the radio page
    static void buildRadio(final NeuroActivity a, Grid g) {
        g.add(new Ikeda.Win(a, 0x52, "receiver", "kiwisdr network"), 14, 1, 10, 15);
        g.add(new Ikeda.Tabs(a, null, new String[] { "tune", "dsp", "rx", "log", "space", "match" }, new Ikeda.Tabs.Pick() { public void pick(int i) { sub = i; a.rebuild(); } }) { { index = sub; } }, 14, 2, 10, 1);
        switch (sub) {
            case 0: buildTune(a, g); break;
            case 1: buildDsp(a, g); break;
            case 2: buildReceivers(a, g); break;
            case 3: buildLog(a, g); break;
            case 4: buildSpace(a, g); break;
            default: buildMatch(a, g); break;
        }
    }

    static void buildTune(final NeuroActivity a, Grid g) {
        g.add(new Ikeda.Text(a, new Ikeda.Text.Src() { public String text() {
            double k = S.optDouble("kHz", 0);
            return String.format(Locale.US, "%,.3f kHz  %s  vfo %s", k, S.optString("modeName", ""), S.optInt("vfo") == 0 ? "a" : "b");
        } }, 18, true), 14, 3, 10, 1);
        g.add(new Ikeda.Text(a, new Ikeda.Text.Src() { public String text() {
            JSONObject rx = S.optJSONObject("rx");
            return S.optString("link", "off") + " · " + (rx != null ? rx.optString("name", "") : "") + "  " + S.optString("sunits", "");
        } }, 11, false), 14, 4, 10, 1);
        final Ikeda.Button listen = new Ikeda.Button(a, "listen", null) { @Override public boolean tick() { primary = S.optBoolean("user"); text = primary ? "listening" : "listen"; return true; } };
        listen.onTap = new Runnable() { public void run() {
            boolean on = !S.optBoolean("user");
            NeuroRadioJ.run("listen", "{\"on\": " + on + "}");
            if (on) becomesInput(a, 1);
            try { S.put("user", on); } catch (Exception ignored) {}
        } };
        g.add(listen, 14, 5, 3, 1);
        int[] steps = { -2, -1, 1, 2 };
        String[] lab = { "«", "‹", "›", "»" };
        for (int i = 0; i < 4; i++) {
            final int st = steps[i];
            g.add(new Ikeda.Button(a, lab[i], new Runnable() { public void run() {
                NeuroRadioJ.run("step", "{\"dir\": " + (st > 0 ? 1 : -1) + ", \"size\": " + (Math.abs(st) == 2 ? 2 : (fine ? 0 : 1)) + "}");
            } }), 17 + i, 5, 1, 1);
        }
        final Ikeda.Button fb = new Ikeda.Button(a, fine ? "fine" : "normal", null) { @Override public boolean tick() { text = fine ? "fine" : "normal"; primary = fine; return true; } };
        fb.onTap = new Runnable() { public void run() { fine = !fine; } };
        g.add(fb, 21, 5, 3, 1);
        g.add(new Ikeda.Tabs(a, null, MODES, new Ikeda.Tabs.Pick() { public void pick(int i) { NeuroRadioJ.run("mode", "{\"mode\": " + i + "}"); } }) {
            @Override public boolean tick() { index = S.optInt("mode", 0); return true; } }, 14, 6, 10, 1);
        g.add(new Ikeda.Tabs(a, null, new String[] { "vfo a", "vfo b" }, new Ikeda.Tabs.Pick() { public void pick(int i) { NeuroRadioJ.run("vfo", "{\"which\": " + i + "}"); } }) {
            @Override public boolean tick() { index = S.optInt("vfo", 0); return true; } }, 14, 7, 7, 1);
        g.add(new Ikeda.Button(a, "a = b", new Runnable() { public void run() { NeuroRadioJ.run("vfoeq", null); } }), 21, 7, 3, 1);
        g.add(new Ikeda.Tabs(a, a.P("rdin"), new String[] { "tap", "shortwave", "wx radio", "tap+sw", "tap+wx" }, null), 14, 8, 10, 1);
        g.add(a.S("rdlevel"), 14, 9, 10, 1);
        g.add(a.S("rddry"), 14, 10, 10, 1);
        g.add(new Ikeda.Button(a, "bands…", new Runnable() { public void run() { bands(a); } }), 14, 11, 3, 1);
        g.add(new Ikeda.Button(a, "zoom −", new Runnable() { public void run() { NeuroRadioJ.run("wf", "{\"zoom\": " + Math.max(0, S.optInt("zoom") - 1) + "}"); } }), 17, 11, 2, 1);
        g.add(new Ikeda.Button(a, "zoom +", new Runnable() { public void run() { NeuroRadioJ.run("wf", "{\"zoom\": " + (S.optInt("zoom") + 1) + "}"); } }), 19, 11, 2, 1);
        g.add(new Ikeda.Button(a, "type kHz", new Runnable() { public void run() { askKHz(a); } }), 21, 11, 3, 1);
        g.add(new Ikeda.Text(a, new Ikeda.Text.Src() { public String text() {
            return String.format(Locale.US, "passband %.0f .. %.0f Hz · vfo a %.1f  b %.1f · rows %d", S.optDouble("lo"), S.optDouble("hi"), S.optDouble("vfoA"), S.optDouble("vfoB"), S.optLong("rows"));
        } }, 11, false), 14, 12, 10, 1);
        g.add(new Ikeda.Text(a, new Ikeda.Text.Src() { public String text() {
            return "drag the waterfall to tune · tap to jump · drag the passband's edges · two fingers zoom";
        } }, 10, false), 14, 13, 10, 1);
        g.add(new Ikeda.Text(a, new Ikeda.Text.Src() { public String text() {
            return String.format(Locale.US, "radio into neurosonde %.0f%%  · %s", Math.min(100, a.stat(200) * 200), S.optString("status", ""));
        } }, 10, false), 14, 14, 10, 1);
        // (1.2, synced) what the link is doing, in words: a receiver that won't answer, is full or sends nothing is
        // left for the next working one by itself; bright when something is wrong
        g.add(new LinkBanner(a), 14, 15, 10, 1);
    }

    static final class LinkBanner extends TView {
        final Paint t = Ikeda.mono(Ikeda.TEXT2, 10), bad = Ikeda.mono(0xFF000000, 11);
        LinkBanner(Context c) { super(c); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            String rep = S.optString("report", ""), mv = S.optString("moved", "");
            int failed = S.optInt("failed");
            String txt = (mv.length() > 0 ? mv + " · " : "") + rep + (failed > 0 ? " · " + failed + " receivers failed this session" : "");
            if (txt.length() == 0) return;
            boolean problem = S.optBoolean("problem");
            if (problem) { pFill.setColor(0xFFFFFFFF); c.drawRect(0, Theme.px(2), getWidth(), getHeight() - Theme.px(2), pFill); }
            leftText(c, fit(txt, problem ? bad : t, getWidth() - Theme.px(6)), Theme.px(3), getHeight() / 2f, problem ? bad : t);
        }
    }

    static void buildDsp(final NeuroActivity a, Grid g) {
        g.add(new Ikeda.Tabs(a, null, new String[] { "agc off", "fast", "slow", "manual" }, new Ikeda.Tabs.Pick() { public void pick(int i) { NeuroRadioJ.run("dsp", "{\"agc\": " + i + "}"); } }) {
            @Override public boolean tick() { index = S.optInt("agc", 1); return true; } }, 14, 3, 10, 1);
        g.add(new ValSlider(a, "manual gain", -10, 100, "dB", "gain", "dsp"), 14, 4, 10, 1);
        g.add(new Flag(a, "squelch", "sq", "dsp"), 14, 5, 3, 1);
        g.add(new ValSlider(a, "squelch level", 0, 1, "", "sqLevel", "dsp"), 17, 5, 7, 1);
        g.add(new Flag(a, "noise reduction", "nr", "dsp"), 14, 6, 3, 1);
        g.add(new ValSlider(a, "nr amount", 0, 1, "", "nrAmount", "dsp"), 17, 6, 7, 1);
        g.add(new Flag(a, "noise blanker", "nb", "dsp"), 14, 7, 3, 1);
        g.add(new ValSlider(a, "nb threshold", 2, 50, "", "nbThr", "dsp"), 17, 7, 7, 1);
        g.add(new Flag(a, "autonotch", "notch", "dsp"), 14, 8, 3, 1);
        g.add(new ValSlider(a, "cw pitch", 200, 2000, "Hz", "cw", "dsp"), 17, 8, 7, 1);
        g.add(new ValSlider(a, "volume", 0, 2, "", "volume", "dsp"), 14, 9, 10, 1);
        g.add(new Ikeda.Button(a, "narrow", new Runnable() { public void run() { scalePb(0.8); } }), 14, 10, 3, 1);
        g.add(new Ikeda.Button(a, "reset passband", new Runnable() { public void run() { NeuroRadioJ.run("pbreset", null); } }), 17, 10, 4, 1);
        g.add(new Ikeda.Button(a, "widen", new Runnable() { public void run() { scalePb(1.25); } }), 21, 10, 3, 1);
        g.add(new ValSlider(a, "waterfall floor", -160, -40, "dB", "minDb", "wf"), 14, 11, 10, 1);
        g.add(new ValSlider(a, "waterfall top", -110, 0, "dB", "maxDb", "wf"), 14, 12, 10, 1);
        g.add(new Ikeda.Tabs(a, null, new String[] { "speed 1", "2", "3", "4" }, new Ikeda.Tabs.Pick() { public void pick(int i) { NeuroRadioJ.run("wf", "{\"speed\": " + (i + 1) + "}"); } }), 14, 13, 5, 1);
        g.add(new Ikeda.Tabs(a, null, new String[] { "free", "follow", "centre" }, new Ikeda.Tabs.Pick() { public void pick(int i) { NeuroRadioJ.run("wf", "{\"follow\": " + i + "}"); } }) {
            @Override public boolean tick() { index = S.optInt("follow", 1); return true; } }, 19, 13, 5, 1);
        g.add(new Ikeda.Text(a, new Ikeda.Text.Src() { public String text() {
            return String.format(Locale.US, "%s · passband %.1f dBm · %s%s · buffer %.0f ms", S.optString("sunits"), S.optDouble("pbDbm", -127), S.optBoolean("sqOpen") ? "open" : "squelched",
                S.optBoolean("overload") ? " · adc overload" : "", S.optDouble("latency"));
        } }, 10, false), 14, 14, 10, 1);
    }

    static void scalePb(double f) {
        double lo = S.optDouble("lo", -4500), hi = S.optDouble("hi", 4500), c = (lo + hi) / 2, h = (hi - lo) / 2 * f;
        NeuroRadioJ.run("pb", String.format(Locale.US, "{\"lo\": %.1f, \"hi\": %.1f}", c - h, c + h));
    }

    // ---- receivers: the kiwisdr.com list (sorted, favourites, nearest) and the websdr.org directory
    static int rxSort = 2;
    static boolean rxHideFull = true, rxFav = false, rxCovers = false, showWeb = false;
    static void buildReceivers(final NeuroActivity a, Grid g) {
        g.add(new Ikeda.Tabs(a, null, new String[] { "kiwisdr", "websdr.org" }, new Ikeda.Tabs.Pick() { public void pick(int i) { showWeb = i == 1; a.rebuild(); } }) { { index = showWeb ? 1 : 0; } }, 14, 3, 10, 1);
        if (showWeb) {
            final ListBox l = new ListBox(a) {
                JSONArray rows = new JSONArray(); int n;
                @Override void refresh() { JSONObject o = NeuroRadioJ.obj("websdr", null); rows = o.optJSONArray("list"); status = o.optString("status"); if (rows == null) rows = new JSONArray(); }
                @Override int count() { return rows.length(); }
                @Override String line(int i) { JSONObject r = rows.optJSONObject(i); return (r.optBoolean("covers") ? "● " : "  ") + r.optString("desc"); }
                @Override String sub(int i) { JSONObject r = rows.optJSONObject(i); double km = r.optDouble("km", Double.NaN); return (Double.isNaN(km) ? "" : Math.round(km) + " km · ") + r.optString("bands") + " MHz · " + Math.max(0, r.optInt("users")) + " users"; }
                @Override void tap(int i) { NeuroRadioJ.run("websdropen", "{\"i\": " + rows.optJSONObject(i).optInt("i") + "}"); }
            };
            g.add(l, 14, 4, 10, 11);
            g.add(new Ikeda.Button(a, "refresh websdr.org", new Runnable() { public void run() { NeuroRadioJ.run("websdr", "{\"refresh\": true}"); l.refresh(); } }), 14, 15, 10, 1);
            return;
        }
        g.add(new Ikeda.Tabs(a, null, new String[] { "name", "place", "near", "users", "free", "snr" }, new Ikeda.Tabs.Pick() { public void pick(int i) { rxSort = i; } }) { { index = rxSort; } }, 14, 4, 10, 1);
        g.add(new Opt(a, "hide full") { boolean get() { return rxHideFull; } void set(boolean v) { rxHideFull = v; } }, 14, 5, 3, 1);
        g.add(new Opt(a, "favourites") { boolean get() { return rxFav; } void set(boolean v) { rxFav = v; } }, 17, 5, 4, 1);
        g.add(new Opt(a, "covers") { boolean get() { return rxCovers; } void set(boolean v) { rxCovers = v; } }, 21, 5, 3, 1);
        final ListBox l = new ListBox(a) {
            JSONArray rows = new JSONArray();
            @Override void refresh() {
                JSONObject o = NeuroRadioJ.obj("stations", String.format(Locale.US, "{\"sort\": %d, \"hideFull\": %b, \"fav\": %b, \"covers\": %b}", rxSort, rxHideFull, rxFav, rxCovers));
                rows = o.optJSONArray("list"); status = o.optString("status"); if (rows == null) rows = new JSONArray();
            }
            @Override int count() { return rows.length(); }
            @Override String line(int i) { JSONObject r = rows.optJSONObject(i); return (r.optBoolean("fav") ? "★ " : "  ") + (r.has("failed") ? "✕ " : "") + r.optString("name"); }
            @Override String sub(int i) {
                JSONObject r = rows.optJSONObject(i); double km = r.optDouble("km", Double.NaN);
                return (r.has("failed") ? "failed: " + r.optString("failed") + " · " : "") + String.format(Locale.US, "%s%d/%d users · snr %d · %s", Double.isNaN(km) ? "" : Math.round(km) + " km · ", r.optInt("users"), r.optInt("max"), r.optInt("snr"), r.optString("location"));
            }
            @Override void tap(int i) { NeuroRadioJ.run("station", "{\"i\": " + rows.optJSONObject(i).optInt("i") + "}"); becomesInput(a, 1); }
            @Override void hold(int i) { JSONObject r = rows.optJSONObject(i); NeuroRadioJ.run("fav", "{\"url\": " + NeuroRadioJ.q(r.optString("url")) + ", \"on\": " + !r.optBoolean("fav") + "}"); refresh(); }
        };
        g.add(l, 14, 6, 10, 9);
        g.add(new Ikeda.Button(a, "nearest free", new Runnable() { public void run() { NeuroRadioJ.run("nearest", null); becomesInput(a, 1); } }), 14, 15, 4, 1);
        g.add(new Ikeda.Button(a, "refresh", new Runnable() { public void run() { NeuroRadioJ.run("refresh", null); l.refresh(); } }), 18, 15, 3, 1);
        g.add(new Ikeda.Button(a, "url…", new Runnable() { public void run() {
            ask(a, "receiver address (host:port)", "", new Got() { public void got(String s) { NeuroRadioJ.run("connect", "{\"url\": " + NeuroRadioJ.q(s) + "}"); becomesInput(a, 1); } });
        } }), 21, 15, 3, 1);
    }

    // ---- memories, logbook, recording
    static void buildLog(final NeuroActivity a, Grid g) {
        final ListBox mem = new ListBox(a) {
            JSONArray rows = new JSONArray();
            @Override void refresh() { rows = NeuroRadioJ.arr("memories", null); status = rows.length() + " memories · tap recalls · hold deletes"; }
            @Override int count() { return rows.length(); }
            @Override String line(int i) { return rows.optJSONObject(i).optString("name"); }
            @Override String sub(int i) { JSONObject r = rows.optJSONObject(i); return f1(r.optDouble("kHz")) + " kHz " + r.optString("mode"); }
            @Override void tap(int i) { NeuroRadioJ.run("memrecall", "{\"i\": " + i + "}"); }
            @Override void hold(int i) { NeuroRadioJ.run("memdel", "{\"i\": " + i + "}"); refresh(); }
        };
        g.add(mem, 14, 3, 10, 5);
        g.add(new Ikeda.Button(a, "keep this frequency", new Runnable() { public void run() {
            ask(a, "memory name (empty: the frequency)", "", new Got() { public void got(String s) { NeuroRadioJ.run("memadd", "{\"name\": " + NeuroRadioJ.q(s) + "}"); mem.refresh(); } });
        } }), 14, 8, 10, 1);
        final ListBox log = new ListBox(a) {
            JSONArray rows = new JSONArray();
            @Override void refresh() { rows = NeuroRadioJ.arr("log", null); status = rows.length() + " in the logbook · hold deletes"; }
            @Override int count() { return rows.length(); }
            @Override String line(int i) { JSONObject r = rows.optJSONObject(rows.length() - 1 - i); return r.optString("utc") + "  " + f1(r.optDouble("kHz")) + " " + r.optString("mode") + "  " + r.optString("call"); }
            @Override String sub(int i) { JSONObject r = rows.optJSONObject(rows.length() - 1 - i); return r.optString("comment") + " · " + r.optString("rx"); }
            @Override void hold(int i) { NeuroRadioJ.run("logdel", "{\"i\": " + (rows.length() - 1 - i) + "}"); refresh(); }
        };
        g.add(log, 14, 9, 10, 4);
        g.add(new Ikeda.Button(a, "log this", new Runnable() { public void run() {
            ask2(a, "logbook entry", "call / station", "comment", new Got2() { public void got(String c, String m) {
                NeuroRadioJ.run("logadd", "{\"call\": " + NeuroRadioJ.q(c) + ", \"comment\": " + NeuroRadioJ.q(m) + "}"); log.refresh(); } });
        } }), 14, 13, 4, 1);
        g.add(new Ikeda.Button(a, "export csv", new Runnable() { public void run() { a.toast("saved " + NeuroRadioJ.call("logcsv", "{}")); } }), 18, 13, 6, 1);
        final Ikeda.Button rec = new Ikeda.Button(a, "record the radio", null) {
            @Override public boolean tick() { primary = S.optBoolean("rec"); text = primary ? String.format(Locale.US, "recording %.0f s · stop", S.optDouble("recSec")) : "record the radio"; return true; } };
        rec.onTap = new Runnable() { public void run() { String r = NeuroRadioJ.call("rec", "{\"on\": " + !S.optBoolean("rec") + "}"); if (r.length() > 4) a.toast("recording to " + r); } };
        g.add(rec, 14, 14, 10, 1);
    }

    // ---- space weather (N0NBH + NOAA SWPC)
    static void buildSpace(final NeuroActivity a, Grid g) {
        g.add(new SpaceView(a), 14, 3, 10, 13);
    }

    static final class SpaceView extends TView {
        JSONObject d = new JSONObject();
        int n;
        final Paint t = Ikeda.mono(Ikeda.TEXT, 12), dim = Ikeda.mono(Ikeda.TEXT2, 11), big = Ikeda.monoMed(Ikeda.TEXT, 16);
        SpaceView(Context c) { super(c); }
        @Override public boolean tick() { if (n++ % 30 == 0) d = NeuroRadioJ.obj("solar", null); return n % 15 == 0; }
        @Override protected void onDraw(Canvas c) {
            float y = Theme.px(18), x = Theme.px(4), lh = Theme.px(17);
            c.drawText(String.format(Locale.US, "sfi %d  ssn %d  a %d  k %d  x-ray %s", d.optInt("sfi", -1), d.optInt("ssn", -1), d.optInt("a", -1), d.optInt("k", -1), d.optString("xray")), x, y, big); y += lh * 1.3f;
            c.drawText(String.format(Locale.US, "geomag %s · noise %s · muf %s · aurora %d", d.optString("geomag"), d.optString("noise"), d.optString("muf"), d.optInt("aurora", -1)), x, y, t); y += lh;
            if (!d.isNull("wind")) { c.drawText(String.format(Locale.US, "solar wind %.0f km/s · bz %.1f nT", d.optDouble("wind"), d.optDouble("bz")), x, y, t); y += lh; }
            y += lh * 0.4f;
            c.drawText("band          day     night", x, y, dim); y += lh;
            JSONArray b = d.optJSONArray("bands");
            for (int i = 0; b != null && i < b.length(); i++) { JSONObject o = b.optJSONObject(i); c.drawText(String.format(Locale.US, "%-13s %-7s %s", o.optString("band"), o.optString("day").toLowerCase(Locale.US), o.optString("night").toLowerCase(Locale.US)), x, y, t); y += lh; }
            JSONArray ph = d.optJSONArray("phen");
            for (int i = 0; ph != null && i < ph.length() && i < 4; i++) { JSONObject o = ph.optJSONObject(i); c.drawText(o.optString("name") + " " + o.optString("location") + ": " + o.optString("value"), x, y, dim); y += lh; }
            // the series: kp, solar wind speed, density, bt, bz (last 96 points each)
            JSONArray ser = d.optJSONArray("series");
            float pw = (getWidth() - Theme.px(8)) / 2f - Theme.px(4), ph2 = Theme.px(46);
            for (int i = 0; ser != null && i < ser.length(); i++) {
                JSONObject s = ser.optJSONObject(i); JSONArray v = s.optJSONArray("v");
                float px = x + (i % 2) * (pw + Theme.px(8)), py = y + Theme.px(8) + (i / 2) * (ph2 + Theme.px(18));
                if (py + ph2 > getHeight()) break;
                c.drawText(s.optString("name") + " " + s.optString("unit"), px, py, dim);
                if (v == null || v.length() < 2) continue;
                double lo = 1e9, hi = -1e9;
                for (int k = 0; k < v.length(); k++) { double q = v.optDouble(k); if (!Double.isNaN(q)) { lo = Math.min(lo, q); hi = Math.max(hi, q); } }
                if (hi <= lo) hi = lo + 1;
                pFill.setColor(0xFFFFFFFF);
                for (int k = 0; k < v.length(); k++) { double q = v.optDouble(k); if (Double.isNaN(q)) continue; float xx = px + k * pw / v.length(), yy = py + Theme.px(4) + (float) ((hi - q) / (hi - lo)) * (ph2 - Theme.px(8)); c.drawRect(xx, yy, xx + Math.max(1, pw / v.length() - 1), py + ph2, pFill); }
            }
            c.drawText(d.optString("updated") + " · " + d.optString("attribution"), x, getHeight() - Theme.px(6), dim);
        }
    }

    // ---- the shortwave engine (match mode)
    static void buildMatch(final NeuroActivity a, Grid g) {
        g.add(new Ikeda.Text(a, new Ikeda.Text.Src() { public String text() { return "the shortwave engine: put it on a layer (synth page: sw)"; } }, 11, false), 14, 3, 10, 1);
        g.add(new Ikeda.Tabs(a, a.P("swvoices"), new String[] { "1 voice", "2", "3", "4" }, null), 14, 4, 10, 1);
        g.add(a.S("swtarget"), 14, 5, 10, 1);
        g.add(a.S("swfollow"), 14, 6, 10, 1);
        g.add(a.S("swjump"), 14, 7, 10, 1);
        // radios use: sidebands (as always), AM on broadcast carriers (content up to 4.5 kHz), or both
        g.add(new Ikeda.Tabs(a, a.P("swdemod"), new String[] { "lsb / usb", "am", "both" }, null), 14, 8, 10, 1);
        g.add(new MatchView(a), 14, 9, 10, 7);
    }

    static final class MatchView extends TView {
        JSONObject v = new JSONObject();
        int n;
        final Paint t = Ikeda.mono(Ikeda.TEXT, 11), dim = Ikeda.mono(Ikeda.TEXT2, 10);
        final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
        MatchView(Context c) { super(c); line.setStyle(Paint.Style.STROKE); line.setStrokeWidth(Theme.px(1.2f)); }
        @Override public boolean tick() { if (n++ % 6 == 0) v = NeuroRadioJ.obj("matchview", null); return n % 6 == 0; }
        void curve(Canvas c, JSONArray x, float top, float h, int color, boolean dashed) {
            if (x == null || x.length() < 2) return;
            line.setColor(color);
            line.setPathEffect(dashed ? new android.graphics.DashPathEffect(new float[] { 4, 4 }, 0) : null);
            android.graphics.Path p = new android.graphics.Path();
            float w = getWidth();
            for (int i = 0; i < x.length(); i++) {
                float db = (float) x.optDouble(i, -140), yy = top + h * Math.max(0, Math.min(1, (-db - 10) / 110f));
                if (i == 0) p.moveTo(0, yy); else p.lineTo(i * w / (x.length() - 1), yy);
            }
            c.drawPath(p, line);
        }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), ph = h * 0.5f;
            pFill.setColor(Ikeda.EDGE);
            c.drawRect(0, 0, w, 1, pFill); c.drawRect(0, ph, w, ph + 1, pFill);
            curve(c, v.optJSONArray("target"), Theme.px(4), ph - Theme.px(8), 0xFFFFFFFF, false);
            curve(c, v.optJSONArray("radio"), Theme.px(4), ph - Theme.px(8), 0xFF8C8C8C, true);
            c.drawText("target (white) · the radio's sum (dashed)", Theme.px(4), ph - Theme.px(4), dim);
            float y = ph + Theme.px(18);
            c.drawText(String.format(Locale.US, "fit %.0f%% · atlas %.0f%% of the range · %s", (1 - v.optDouble("fit", 1)) * 100, v.optDouble("coverage") * 100, v.optBoolean("active") ? "matching" : "waiting for a target"), Theme.px(4), y, t);
            JSONArray vs = v.optJSONArray("voices");
            for (int i = 0; vs != null && i < vs.length(); i++) {
                JSONObject o = vs.optJSONObject(i); y += Theme.px(16);
                c.drawText(String.format(Locale.US, "%d %s %.1f kHz  score %.2f  %s", i + 1, o.optBoolean("on") ? "■" : "□", o.optDouble("kHz"), o.optDouble("score"), o.optString("status")), Theme.px(4), y, dim);
            }
        }
    }

    // ---- bands and typed frequency
    static void bands(final NeuroActivity a) {
        final JSONArray p = NeuroRadioJ.arr("presets", null);
        String[] names = new String[p.length()];
        for (int i = 0; i < names.length; i++) { JSONObject o = p.optJSONObject(i); names[i] = o.optString("group").toLowerCase(Locale.US) + " · " + o.optString("name") + "  " + f1(o.optDouble("tune")) + " kHz"; }
        new Immersive.Builder(a, AlertDialog.THEME_HOLO_DARK).setTitle("bands and stations").setItems(names, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) { NeuroRadioJ.run("preset", "{\"i\": " + w + "}"); }
        }).show();
    }
    static void askKHz(final NeuroActivity a) {
        ask(a, "frequency in kHz", f1(S.optDouble("kHz", 7100)), new Got() { public void got(String s) {
            try { NeuroRadioJ.run("tune", "{\"kHz\": " + Double.parseDouble(s.trim()) + "}"); } catch (Exception e) { a.toast("not a number"); }
        } });
    }

    interface Got { void got(String s); }
    interface Got2 { void got(String a, String b); }
    static void ask(NeuroActivity a, String title, String initial, final Got g) {
        final EditText e = new EditText(a);
        e.setSingleLine(); e.setText(initial);
        new Immersive.Builder(a, AlertDialog.THEME_HOLO_DARK).setTitle(title).setView(e).setPositiveButton("ok", new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) { g.got(e.getText().toString()); } }).setNegativeButton("cancel", null).show();
    }
    static void ask2(NeuroActivity a, String title, String h1, String h2, final Got2 g) {
        LinearLayout l = new LinearLayout(a); l.setOrientation(LinearLayout.VERTICAL);
        final EditText e1 = new EditText(a), e2 = new EditText(a);
        e1.setSingleLine(); e1.setHint(h1); e2.setHint(h2);
        l.addView(e1); l.addView(e2);
        new Immersive.Builder(a, AlertDialog.THEME_HOLO_DARK).setTitle(title).setView(l).setPositiveButton("ok", new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) { g.got(e1.getText().toString(), e2.getText().toString()); } }).setNegativeButton("cancel", null).show();
    }

    // =============================================================================================== the waterfall (left)
    /** the receiver's waterfall, scale, band plan, station labels, the dial and the passband; touch to tune */
    static final class RadioView extends TView {
        static final int ROWS = 160;
        final Bitmap bmp = Bitmap.createBitmap(1024, ROWS, Bitmap.Config.ARGB_8888);
        final int[] px = new int[1024 * ROWS];
        final byte[] rowBuf = new byte[1024 * 64];
        final double[] view = new double[3];
        long next = 0;
        double vStart = 0, vSpan = 30000;
        JSONArray plan = new JSONArray(), dx = new JSONArray();
        double planFor = -1, planSpan = -1;
        int n;
        float[] shist = new float[240];
        final Paint t = Ikeda.mono(Ikeda.TEXT2, 10), tw = Ikeda.mono(Ikeda.TEXT, 11), big = Ikeda.monoMed(Ikeda.TEXT, 14);
        final Paint bp = new Paint(Paint.FILTER_BITMAP_FLAG);
        // touch
        float downX, downY, lastX; double downKHz; int dragEdge; boolean moved; float pinch0; int zoom0;

        RadioView(Context c) { super(c); }

        float wfTop() { return Theme.px(34); }
        float wfBottom() { return getHeight() * 0.74f; }

        @Override public boolean tick() {
            n++;
            int got = NeuroRadioJ.waterfall(next, rowBuf, view);
            if (view[2] > 0 && next == 0) next = Math.max(0, (long) view[2] - ROWS);
            if (got > 0) {
                vStart = view[0]; vSpan = view[1];
                double lo = S.optDouble("minDb", -130), hi = S.optDouble("maxDb", -30);
                // scroll the image up by `got` rows and append the new ones (grey: Neurosonde's black and white)
                int keep = Math.max(0, ROWS - got);
                System.arraycopy(px, (ROWS - keep) * 1024, px, 0, keep * 1024);
                for (int r = Math.max(0, got - ROWS); r < got; r++) {
                    int dst = (keep + r - Math.max(0, got - ROWS)) * 1024;
                    for (int k = 0; k < 1024; k++) {
                        double db = (rowBuf[r * 1024 + k] & 255) - 255;
                        int v = (int) Math.max(0, Math.min(255, (db - lo) / (hi - lo) * 255));
                        px[dst + k] = 0xFF000000 | (v << 16) | (v << 8) | v;
                    }
                }
                bmp.setPixels(px, 0, 1024, 0, 0, 1024, ROWS);
                next = (long) view[2];
            }
            if (n % 30 == 0 || Math.abs(planFor - vStart) > 1 || Math.abs(planSpan - vSpan) > 1) {
                planFor = vStart; planSpan = vSpan;
                plan = NeuroRadioJ.arr("bandplan", String.format(Locale.US, "{\"lo\": %.1f, \"hi\": %.1f}", vStart, vStart + vSpan));
            }
            if (n % 45 == 0) dx = NeuroRadioJ.arr("dx", null);
            if (n % 15 == 0) {
                JSONArray h = NeuroRadioJ.arr("shist", null);
                for (int i = 0; i < Math.min(240, h.length()); i++) shist[i] = (float) h.optDouble(i, -127);
            }
            return true;
        }

        float xOf(double kHz) { return (float) ((kHz - vStart) / vSpan * getWidth()); }
        double kHzAt(float x) { return vStart + x / getWidth() * vSpan; }

        @Override protected void onDraw(Canvas c) {
            c.clipRect(0, 0, getWidth(), getHeight()); // long lines never spill into the panel beside
            float w = getWidth(), h = getHeight(), top = wfTop(), bot = wfBottom();
            c.drawColor(Ikeda.BG);
            c.drawBitmap(bmp, new Rect(0, 0, 1024, ROWS), new android.graphics.RectF(0, top, w, bot), bp);
            // the scale: ticks + kHz
            double stepK = niceStep(vSpan / 8);
            pFill.setColor(Theme.alpha(0xFFFFFFFF, 0.5f));
            for (double k = Math.ceil(vStart / stepK) * stepK; k <= vStart + vSpan; k += stepK) {
                float x = xOf(k);
                c.drawRect(x, top - Theme.px(6), x + 1, top, pFill);
                c.drawText(stepK >= 1000 ? f1(k / 1000) + " MHz" : String.format(Locale.US, "%.0f", k), x + 2, top - Theme.px(8), t);
            }
            // band plan strip
            for (int i = 0; i < plan.length(); i++) {
                JSONObject s = plan.optJSONObject(i);
                float x0 = Math.max(0, xOf(s.optDouble("lo"))), x1 = Math.min(w, xOf(s.optDouble("hi")));
                if (x1 - x0 < 1) continue;
                pFill.setColor(Theme.alpha(0xFFFFFFFF, s.optInt("kind") == 0 ? 0.35f : 0.18f));
                c.drawRect(x0, top - Theme.px(3), x1, top - 1, pFill);
                if (x1 - x0 > t.measureText(s.optString("label")) + 4) c.drawText(s.optString("label"), x0 + 2, Theme.px(10), t);
            }
            // station labels (the receiver's dx list), staggered over the waterfall
            int lab = 0;
            for (int i = 0; i < dx.length() && lab < 40; i++) {
                JSONObject d = dx.optJSONObject(i);
                float x = xOf(d.optDouble("kHz"));
                if (x < 0 || x > w) continue;
                float y = top + Theme.px(12) + (lab % 6) * Theme.px(12);
                pFill.setColor(0xB0000000); float tw2 = t.measureText(d.optString("text"));
                c.drawRect(x, y - Theme.px(9), x + tw2 + 4, y + 2, pFill);
                c.drawText(d.optString("text"), x + 2, y, t);
                lab++;
            }
            // the dial and the passband
            double k = S.optDouble("kHz", 0);
            float xd = xOf(k), xl = xOf(k + S.optDouble("lo", 0) / 1000), xh = xOf(k + S.optDouble("hi", 0) / 1000);
            pFill.setColor(Theme.alpha(0xFFFFFFFF, 0.16f));
            c.drawRect(Math.min(xl, xh), top, Math.max(xl, xh), bot, pFill);
            pFill.setColor(0xFFFFFFFF);
            c.drawRect(xd - 1, top - Theme.px(12), xd + 1, bot, pFill);
            c.drawRect(xl - 1, top, xl, bot, pFill); c.drawRect(xh, top, xh + 1, bot, pFill);
            c.drawText(String.format(Locale.US, "%,.2f kHz %s", k, S.optString("modeName", "")), Math.min(w - Theme.px(120), xd + 4), top + Theme.px(22) + 6 * Theme.px(12), big);
            // s-meter: a bar and its history (Ikeda: ticks, white when strong)
            float my = bot + Theme.px(14);
            double dbm = S.optDouble("dbm", -127), peak = S.optDouble("peak", -127);
            float sx = (float) Math.max(0, Math.min(1, (dbm + 127) / 100)) * w, pkx = (float) Math.max(0, Math.min(1, (peak + 127) / 100)) * w;
            Ikeda.ruler(c, pFill, 0, my, w, my + Theme.px(8), Theme.px(4), Theme.alpha(0xFFFFFFFF, 0.25f));
            pFill.setColor(0xFFFFFFFF);
            c.drawRect(0, my + Theme.px(10), sx, my + Theme.px(16), pFill);
            c.drawRect(pkx - 1, my + Theme.px(8), pkx + 1, my + Theme.px(18), pFill);
            c.drawText(S.optString("sunits", "") + String.format(Locale.US, "  %.1f dBm", dbm), Theme.px(2), my + Theme.px(30), tw);
            float hy = my + Theme.px(38), hh = h - hy - Theme.px(4);
            pFill.setColor(Theme.alpha(0xFFFFFFFF, 0.7f));
            for (int i = 0; i < 240; i++) {
                float v = Math.max(0, Math.min(1, (shist[i] + 127) / 100f)), x = i * w / 240f;
                c.drawRect(x, hy + hh * (1 - v), x + Math.max(1, w / 240f - 1), hy + hh, pFill);
            }
            if (S.optString("link", "off").equals("off") || !S.optBoolean("on")) {
                float my2 = top + (bot - top) / 2;
                c.drawText(fit("the receiver sleeps until something listens:", tw, w - Theme.px(12)), Theme.px(6), my2 - Theme.px(9), tw);
                c.drawText(fit("tap “listen”, or choose shortwave as what neurosonde hears", tw, w - Theme.px(12)), Theme.px(6), my2 + Theme.px(9), tw);
            }
        }

        static double niceStep(double x) {
            double p = Math.pow(10, Math.floor(Math.log10(Math.max(1e-6, x)))), m = x / p;
            return (m < 1.5 ? 1 : m < 3.5 ? 2 : m < 7.5 ? 5 : 10) * p;
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            float x = e.getX(0), w = getWidth();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: {
                    getParent().requestDisallowInterceptTouchEvent(true);
                    downX = lastX = x; downY = e.getY(0); moved = false; downKHz = S.optDouble("kHz", 7100);
                    double k = downKHz;
                    float xl = xOf(k + S.optDouble("lo", 0) / 1000), xh = xOf(k + S.optDouble("hi", 0) / 1000), grab = Theme.px(16);
                    dragEdge = Math.abs(x - xl) < grab ? -1 : (Math.abs(x - xh) < grab ? 1 : 0);
                    return true;
                }
                case MotionEvent.ACTION_POINTER_DOWN:
                    if (e.getPointerCount() == 2) { pinch0 = Math.abs(e.getX(0) - e.getX(1)); zoom0 = S.optInt("zoom"); dragEdge = 2; }
                    return true;
                case MotionEvent.ACTION_MOVE: {
                    if (dragEdge == 2 && e.getPointerCount() >= 2) {
                        float d = Math.abs(e.getX(0) - e.getX(1));
                        int z = (int) Math.round(zoom0 + Math.log(d / Math.max(1, pinch0)) / Math.log(2));
                        if (z != S.optInt("zoom")) { NeuroRadioJ.run("wf", "{\"zoom\": " + Math.max(0, z) + "}"); try { S.put("zoom", z); } catch (Exception ignored) {} }
                        return true;
                    }
                    if (Math.abs(x - downX) > Theme.px(6)) moved = true;
                    if (!moved) return true;
                    if (dragEdge != 0) {
                        double hz = (kHzAt(x) - S.optDouble("kHz", 0)) * 1000;
                        double lo = S.optDouble("lo"), hi = S.optDouble("hi");
                        if (dragEdge < 0) lo = hz; else hi = hz;
                        NeuroRadioJ.run("pb", String.format(Locale.US, "{\"lo\": %.1f, \"hi\": %.1f}", Math.min(lo, hi - 50), Math.max(hi, lo + 50)));
                        try { S.put("lo", Math.min(lo, hi - 50)); S.put("hi", Math.max(hi, lo + 50)); } catch (Exception ignored) {}
                    } else {
                        // drag tunes: the waterfall moves under the finger (fine: a tenth as fast)
                        double dk = -(x - downX) / w * vSpan * (fine ? 0.1 : 1);
                        double k = Math.max(0, downKHz + dk);
                        NeuroRadioJ.run("tune", String.format(Locale.US, "{\"kHz\": %.3f}", k));
                        try { S.put("kHz", k); } catch (Exception ignored) {}
                    }
                    invalidate();
                    return true;
                }
                case MotionEvent.ACTION_UP:
                    if (!moved && dragEdge != 2) {
                        // tap: jump there (snapped to 1 kHz, 5 kHz in AM broadcast)
                        double k = kHzAt(x);
                        double snap = S.optInt("mode") <= 1 ? 5 : (fine ? 0.01 : 0.5);
                        k = Math.round(k / snap) * snap;
                        NeuroRadioJ.run("tune", String.format(Locale.US, "{\"kHz\": %.3f}", k));
                        try { S.put("kHz", k); } catch (Exception ignored) {}
                    }
                    dragEdge = 0;
                    return true;
            }
            return true;
        }
    }

    // =============================================================================================== the weather page
    static JSONObject W = new JSONObject();
    static int wxN;

    static void buildWeather(final NeuroActivity a, Grid g) {
        g.add(new Ikeda.Win(a, 0x57, "weather", "open-meteo · nws · noaa weather radio"), 14, 1, 10, 15);
        g.add(new Ikeda.Tabs(a, null, new String[] { "place", "map", "weather radio" }, new Ikeda.Tabs.Pick() { public void pick(int i) { wxSub = i; a.rebuild(); } }) { { index = wxSub; } }, 14, 2, 10, 1);
        if (wxSub == 0) {
            final ListBox res = new ListBox(a) {
                JSONArray rows = new JSONArray();
                @Override void refresh() { JSONObject o = NeuroRadioJ.obj("georesults", null); rows = o.optJSONArray("list"); status = o.optString("status"); if (rows == null) rows = new JSONArray(); }
                @Override int count() { return rows.length(); }
                @Override String line(int i) { return rows.optJSONObject(i).optString("name"); }
                @Override String sub(int i) { return rows.optJSONObject(i).optString("coords") + " · " + rows.optJSONObject(i).optString("tz"); }
                @Override void tap(int i) { NeuroRadioJ.run("place", "{\"i\": " + i + "}"); a.toast("weather for " + line(i)); }
                @Override boolean live() { return true; }
            };
            g.add(new Ikeda.Button(a, "search a place…", new Runnable() { public void run() {
                ask(a, "place (city, town)", "", new Got() { public void got(String s) { NeuroRadioJ.run("geocode", "{\"q\": " + NeuroRadioJ.q(s) + "}"); } });
            } }), 14, 3, 6, 1);
            g.add(new Ikeda.Button(a, "here (ip)", new Runnable() { public void run() { NeuroRadioJ.run("placeip", null); } }), 20, 3, 4, 1);
            g.add(res, 14, 4, 10, 6);
            final ListBox src = new ListBox(a) {
                JSONArray rows = new JSONArray();
                @Override void refresh() { JSONArray x = W.optJSONArray("sources"); rows = x == null ? new JSONArray() : x; status = "sources"; }
                @Override int count() { return rows.length(); }
                @Override String line(int i) { JSONObject o = rows.optJSONObject(i); return o.optString("name") + " · " + o.optString("state"); }
                @Override String sub(int i) { return rows.optJSONObject(i).optString("error"); }
                @Override boolean live() { return true; }
            };
            g.add(src, 14, 10, 10, 6);
            return;
        }
        if (wxSub == 1) {
            g.add(a.T("wxon", "map the weather onto neurosonde"), 14, 3, 10, 1);
            g.add(a.S("wxahead"), 14, 4, 10, 1);
            g.add(a.S("wxlapse"), 14, 5, 10, 1);
            for (int k = 0; k < 8; k++) {
                final int slot = k;
                g.add(new SlotButton(a, slot, true), 14, 6 + k, 3, 1);
                g.add(new SlotButton(a, slot, false), 17, 6 + k, 3, 1);
                Ikeda.Slider d = new Ikeda.Slider(a, a.P("wx" + (k + 1) + "amt"));
                d.label = "depth";
                g.add(d, 20, 6 + k, 4, 1);
            }
            return;
        }
        // NOAA Weather Radio
        final ListBox nw = new ListBox(a) {
            JSONArray rows = new JSONArray(); JSONObject o = new JSONObject();
            @Override void refresh() { o = NeuroRadioJ.obj("nwr", null); rows = o.optJSONArray("list"); status = o.optString("status"); if (rows == null) rows = new JSONArray(); }
            @Override int count() { return rows.length(); }
            @Override String line(int i) { JSONObject r = rows.optJSONObject(i); return r.optString("label"); }
            @Override String sub(int i) { JSONObject r = rows.optJSONObject(i); double km = r.optDouble("km", Double.NaN); return (Double.isNaN(km) ? "" : Math.round(km) + " km · ") + (r.isNull("mhz") ? "" : f1(r.optDouble("mhz")) + " MHz"); }
            @Override void tap(int i) { JSONObject r = rows.optJSONObject(i); NeuroRadioJ.run("nwrconnect", "{\"url\": " + NeuroRadioJ.q(r.optString("url")) + ", \"label\": " + NeuroRadioJ.q(r.optString("label")) + "}"); becomesInput(a, 2); }
        };
        g.add(nw, 14, 3, 10, 7);
        final Ikeda.Text state = new Ikeda.Text(a, new Ikeda.Text.Src() { public String text() {
            JSONObject o = NeuroRadioJ.obj("nwr", null);
            return o.optString("state") + " · " + o.optString("station") + (o.optBoolean("alarm") ? " · 1050 Hz ALARM" : "") + String.format(Locale.US, " · %.1f s buffered", o.optDouble("buffer"));
        } }, 11, true) { int k; @Override public boolean tick() { return k++ % 15 == 0; } };
        g.add(state, 14, 10, 10, 1);
        g.add(new Ikeda.Button(a, "stop", new Runnable() { public void run() { NeuroRadioJ.run("nwrstop", null); } }), 14, 11, 3, 1);
        g.add(new Ikeda.Text(a, new Ikeda.Text.Src() { public String text() { return "tapping a station makes it what neurosonde hears"; } }, 10, false), 17, 11, 7, 1);
        final ListBox same = new ListBox(a) {
            JSONArray rows = new JSONArray();
            @Override void refresh() { JSONArray x = NeuroRadioJ.obj("nwr", null).optJSONArray("same"); rows = x == null ? new JSONArray() : x; status = rows.length() + " same / eas messages decoded"; }
            @Override int count() { return rows.length(); }
            @Override String line(int i) { return rows.optJSONObject(rows.length() - 1 - i).optString("text"); }
            @Override String sub(int i) { return rows.optJSONObject(rows.length() - 1 - i).optString("station"); }
            @Override boolean live() { return true; }
        };
        g.add(same, 14, 12, 10, 4);
    }

    /** a weather map slot's source (45 sources) or target (a neurosonde control) */
    static final class SlotButton extends Ikeda.Button {
        final int slot; final boolean source;
        final NeuroActivity act;
        SlotButton(NeuroActivity a, int slot, boolean source) {
            super(a, "", null);
            this.act = a; this.slot = slot; this.source = source;
            onTap = new Runnable() { public void run() { pick(); } };
            onLong = new Runnable() { public void run() { NeuroRadioJ.run("wxslot", "{\"slot\": " + SlotButton.this.slot + ", \"" + (SlotButton.this.source ? "src" : "tgt") + "\": -1}"); } };
        }
        int k;
        @Override public boolean tick() {
            if (k++ % 15 != 0) return false;
            JSONObject o = NeuroRadioJ.obj("wxsources", null);
            JSONObject s = o.optJSONArray("slots").optJSONObject(slot);
            int idx = source ? s.optInt("src", -1) : s.optInt("tgt", -1);
            if (source) {
                JSONObject src = idx >= 0 ? o.optJSONArray("sources").optJSONObject(idx) : null;
                text = src == null ? (slot + 1) + " · source" : src.optString("name") + String.format(Locale.US, " %.0f%%", src.optDouble("v") * 100);
            } else {
                Param[] ps = Param.all(Native.NEURO);
                text = idx >= 0 && idx < ps.length ? "→ " + ps[idx].label : "→ control";
            }
            return true;
        }
        void pick() {
            if (source) {
                final JSONArray src = NeuroRadioJ.obj("wxsources", null).optJSONArray("sources");
                String[] names = new String[src.length()];
                for (int i = 0; i < names.length; i++) { JSONObject o = src.optJSONObject(i); names[i] = o.optString("group") + " · " + o.optString("name") + String.format(Locale.US, "  (%.0f%%)", o.optDouble("v") * 100); }
                new Immersive.Builder(act, AlertDialog.THEME_HOLO_DARK).setTitle("weather source " + (slot + 1)).setItems(names, new DialogInterface.OnClickListener() {
                    public void onClick(DialogInterface d, int w) { NeuroRadioJ.run("wxslot", "{\"slot\": " + slot + ", \"src\": " + w + "}"); }
                }).show();
            } else {
                final Param[] ps = Param.all(Native.NEURO);
                final java.util.ArrayList<Integer> idx = new java.util.ArrayList<Integer>();
                java.util.ArrayList<String> names = new java.util.ArrayList<String>();
                for (Param p : ps) {
                    if (p.curve == Param.INT || p.curve == Param.BOOL || p.name.startsWith("wx") || p.name.startsWith("rd") || p.name.equals("learn") || p.name.equals("gate")) continue;
                    idx.add(p.index); names.add(p.label);
                }
                new Immersive.Builder(act, AlertDialog.THEME_HOLO_DARK).setTitle("weather " + (slot + 1) + " moves").setItems(names.toArray(new String[0]), new DialogInterface.OnClickListener() {
                    public void onClick(DialogInterface d, int w) { NeuroRadioJ.run("wxslot", "{\"slot\": " + slot + ", \"tgt\": " + idx.get(w) + "}"); }
                }).show();
            }
        }
    }

    /** the weather (left): place, now, forecast, alerts */
    static final class WeatherView extends TView {
        final Paint big = Theme.text(Ikeda.TEXT, 30, true), t = Ikeda.mono(Ikeda.TEXT, 12), dim = Ikeda.mono(Ikeda.TEXT2, 11), name = Ikeda.monoMed(Ikeda.TEXT, 14);
        WeatherView(Context c) { super(c); }
        @Override public boolean tick() { if (wxN++ % 30 == 0) { W = NeuroRadioJ.obj("wxstate", null); return true; } return false; }
        @Override protected void onDraw(Canvas c) {
            c.clipRect(0, 0, getWidth(), getHeight()); // long lines never spill into the panel beside
            c.drawColor(Ikeda.BG);
            float x = Theme.px(10), y = Theme.px(26), lh = Theme.px(17);
            JSONObject pl = W.optJSONObject("place");
            String shown = W.optString("for", "");
            boolean stale = pl != null && shown.length() > 0 && !shown.equals(pl.optString("name"));
            c.drawText(pl == null ? "finding the place…" : pl.optString("name") + (W.optBoolean("fromIp") ? "  (from the ip)" : "") + (stale ? "  · updating…" : ""), x, y, name); y += lh;
            if (pl != null) { c.drawText(pl.optString("coords"), x, y, dim); y += lh; }
            JSONObject now = W.optJSONObject("now");
            if (now != null) {
                y += Theme.px(26);
                c.drawText(now.isNull("t") ? "—" : String.format(Locale.US, "%.1f°", now.optDouble("t")), x, y, big);
                c.drawText(now.optString("text").toLowerCase(Locale.US), x + Theme.px(130), y - Theme.px(8), t);
                y += lh;
                c.drawText(String.format(Locale.US, "feels %s · dew %s · rh %s%% · %s hPa", num(now, "feels"), num(now, "dew"), num(now, "rh"), num(now, "pressure")), x, y, t); y += lh;
                c.drawText(String.format(Locale.US, "wind %s m/s %s gust %s · beaufort %d %s", num(now, "wind"), now.optString("compass"), num(now, "gust"), now.optInt("beaufort", -1), now.optString("beaufortName").toLowerCase(Locale.US)), x, y, t); y += lh;
                c.drawText(String.format(Locale.US, "uv %s · aqi %s · %s · now from %s", num(now, "uv"), num(now, "aqi"), now.optString("stability"), now.optString("source")), x, y, dim); y += lh * 1.4f;
            }
            JSONArray al = W.optJSONArray("alerts");
            for (int i = 0; al != null && i < al.length() && i < 3; i++) {
                JSONObject o = al.optJSONObject(i);
                pFill.setColor(0xFFFFFFFF); c.drawRect(x, y - Theme.px(12), x + Theme.px(4), y + Theme.px(4), pFill);
                c.drawText(o.optString("event") + " · " + o.optString("severity").toLowerCase(Locale.US), x + Theme.px(10), y, name); y += lh;
                c.drawText(fit(o.optString("headline"), dim, getWidth() - x * 2), x + Theme.px(10), y, dim); y += lh * 1.2f;
            }
            JSONArray fc = W.optJSONArray("forecast");
            pFill.setColor(Ikeda.EDGE); c.drawRect(x, y, getWidth() - x, y + 1, pFill); y += lh;
            for (int i = 0; fc != null && i < fc.length() && y < getHeight() - lh * 2; i++) {
                JSONObject o = fc.optJSONObject(i);
                String tmp = o.isNull("t") ? "" : String.format(Locale.US, "%.0f°", o.optDouble("t")) + (o.has("lo") && !o.isNull("lo") ? String.format(Locale.US, "/%.0f°", o.optDouble("lo")) : "");
                String pop = o.isNull("pop") ? "" : String.format(Locale.US, " %.0f%%", o.optDouble("pop"));
                c.drawText(String.format(Locale.US, "%-16s %-9s %s", fit(o.optString("name").toLowerCase(Locale.US), t, Theme.px(150)), tmp + pop, o.optString("short").toLowerCase(Locale.US)), x, y, t);
                y += lh;
            }
            JSONArray at = W.optJSONArray("attributions");
            if (at != null && at.length() > 0) c.drawText(fit(at.optString(0), dim, getWidth() - x * 2), x, getHeight() - Theme.px(8), dim);
        }
        static String num(JSONObject o, String k) { return o.isNull(k) ? "—" : String.format(Locale.US, "%.0f", o.optDouble(k)); }
    }

    // =============================================================================================== small widgets
    /** a scrolling list of two-line rows; tap / hold callbacks; refreshes itself every 2 s (or every tick when live) */
    static abstract class ListBox extends TView {
        String status = "";
        float scroll; float downY, downScroll; long downAt; boolean moved;
        int k;
        final Paint t = Ikeda.mono(Ikeda.TEXT, 12), dim = Ikeda.mono(Ikeda.TEXT2, 10);
        ListBox(Context c) { super(c); refresh(); }
        abstract void refresh();
        abstract int count();
        abstract String line(int i);
        String sub(int i) { return ""; }
        void tap(int i) {}
        void hold(int i) {}
        boolean live() { return false; }
        float rh() { return Theme.px(32); }
        @Override public boolean tick() { if (k++ % (live() ? 30 : 60) == 0) { refresh(); return true; } return false; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            pFill.setColor(Ikeda.EDGE);
            c.drawRect(0, 0, w, 1, pFill); c.drawRect(0, h - 1, w, h, pFill);
            c.drawText(fit(status, dim, w - 8), 4, Theme.px(12), dim);
            c.save(); c.clipRect(0, Theme.px(16), w, h);
            int n = count();
            for (int i = 0; i < n; i++) {
                float y = Theme.px(16) + i * rh() - scroll;
                if (y + rh() < Theme.px(16) || y > h) continue;
                c.drawText(fit(line(i), t, w - 8), 4, y + Theme.px(14), t);
                c.drawText(fit(sub(i), dim, w - 8), 4, y + Theme.px(27), dim);
                pFill.setColor(Theme.alpha(0xFFFFFFFF, 0.08f)); c.drawRect(0, y + rh() - 1, w, y + rh(), pFill);
            }
            c.restore();
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: getParent().requestDisallowInterceptTouchEvent(true); downY = e.getY(); downScroll = scroll; moved = false; downAt = e.getEventTime(); return true;
                case MotionEvent.ACTION_MOVE:
                    if (Math.abs(e.getY() - downY) > Theme.px(8)) moved = true;
                    scroll = Math.max(0, Math.min(Math.max(0, count() * rh() - getHeight() + Theme.px(16)), downScroll - (e.getY() - downY)));
                    invalidate(); return true;
                case MotionEvent.ACTION_UP:
                    if (!moved) {
                        int i = (int) ((e.getY() - Theme.px(16) + scroll) / rh());
                        if (i >= 0 && i < count()) { if (e.getEventTime() - downAt > 550) hold(i); else tap(i); invalidate(); }
                    }
                    return true;
            }
            return true;
        }
    }

    /** a value in the hub (dsp / waterfall), shown as Neurosonde's ruler slider */
    static final class ValSlider extends TView {
        final String label, unit, key, op; final float min, max;
        float startN, startX; boolean drag;
        final Paint lab = Ikeda.mono(Ikeda.TEXT2, 12), val = Ikeda.mono(Ikeda.TEXT, 12);
        ValSlider(Context c, String label, float min, float max, String unit, String key, String op) { super(c); this.label = label; this.min = min; this.max = max; this.unit = unit; this.key = key; this.op = op; }
        float get() { return (float) S.optDouble(key, min); }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), n = (get() - min) / (max - min);
            c.drawText(label, Theme.px(2), h * 0.38f, lab);
            String s = String.format(Locale.US, max <= 2 ? "%.2f %s" : "%.0f %s", get(), unit);
            c.drawText(s, w - Theme.px(2) - val.measureText(s), h * 0.38f, val);
            Ikeda.ruler(c, pFill, Theme.px(2), h * 0.55f, w - Theme.px(2), h - Theme.px(5), Theme.px(4), Theme.alpha(0xFFFFFFFF, 0.22f));
            float x = Theme.px(2) + Math.max(0, Math.min(1, n)) * (w - Theme.px(4));
            pFill.setColor(0xFFFFFFFF);
            c.drawRect(x - Theme.px(1), h * 0.55f - Theme.px(4), x + Theme.px(1), h - Theme.px(3), pFill);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float x = e.getX() / Math.max(1, getWidth());
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: getParent().requestDisallowInterceptTouchEvent(true); startN = (get() - min) / (max - min); startX = x; drag = true; return true;
                case MotionEvent.ACTION_MOVE:
                    if (!drag) return true;
                    float v = min + Math.max(0, Math.min(1, startN + x - startX)) * (max - min);
                    try { S.put(key, v); } catch (Exception ignored) {}
                    if (op.equals("wf") && (key.equals("minDb") || key.equals("maxDb")))
                        NeuroRadioJ.run("wf", String.format(Locale.US, "{\"minDb\": %.1f, \"maxDb\": %.1f}", S.optDouble("minDb", -130), S.optDouble("maxDb", -30)));
                    else NeuroRadioJ.run(op, String.format(Locale.US, "{\"%s\": %.4f}", key, v));
                    invalidate(); return true;
                default: drag = false; return true;
            }
        }
    }

    /** a switch in the hub (dsp) */
    static final class Flag extends TView {
        final String text, key, op;
        final Paint t = Ikeda.mono(Ikeda.TEXT, 12);
        Flag(Context c, String text, String key, String op) { super(c); this.text = text; this.key = key; this.op = op; }
        @Override public boolean tick() { return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), in = Theme.px(3);
            boolean on = S.optBoolean(key);
            pFill.setColor(on ? 0xFFFFFFFF : Ikeda.BG); c.drawRect(in, in, w - in, h - in, pFill);
            if (!on) { pLine.setColor(Theme.alpha(0xFFFFFFFF, 0.55f)); c.drawRect(in, in, w - in, h - in, pLine); }
            t.setColor(on ? Ikeda.BG : Ikeda.TEXT);
            centerText(c, fit(text, t, w - Theme.px(8)), w / 2, h / 2, t);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (e.getActionMasked() == MotionEvent.ACTION_UP) {
                boolean v = !S.optBoolean(key);
                try { S.put(key, v); } catch (Exception ignored) {}
                NeuroRadioJ.run(op, "{\"" + key + "\": " + v + "}");
                invalidate();
            }
            return true;
        }
    }

    /** a screen-side option (filters) */
    static abstract class Opt extends TView {
        final String text;
        final Paint t = Ikeda.mono(Ikeda.TEXT, 12);
        Opt(Context c, String text) { super(c); this.text = text; }
        abstract boolean get();
        abstract void set(boolean v);
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), in = Theme.px(3);
            boolean on = get();
            pFill.setColor(on ? 0xFFFFFFFF : Ikeda.BG); c.drawRect(in, in, w - in, h - in, pFill);
            if (!on) { pLine.setColor(Theme.alpha(0xFFFFFFFF, 0.55f)); c.drawRect(in, in, w - in, h - in, pLine); }
            t.setColor(on ? Ikeda.BG : Ikeda.TEXT);
            centerText(c, fit(text, t, w - Theme.px(8)), w / 2, h / 2, t);
        }
        @Override public boolean onTouchEvent(MotionEvent e) { if (e.getActionMasked() == MotionEvent.ACTION_UP) { set(!get()); invalidate(); } return true; }
    }

    private NeuroRadioPage() {}
}
