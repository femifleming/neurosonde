package com.femi.tafel;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.graphics.Canvas;
import android.view.MotionEvent;
import android.widget.EditText;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Fader;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.io.File;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONObject;

/** The Tap: pick what feeds the apps (Mac link, browser, radio, files, listen) and patch who hears what. */
public class TapActivity extends BaseActivity {
    @Override public int mod() { return Native.TAP; }
    @Override public String title() { return "Tap"; }
    @Override public boolean hasPresets() { return false; }
    @Override public String[] pages() { return new String[] { "Sources", "Patch bay" }; }

    Param M(String n) { return Param.of(Native.MASTER, n); }

    /** test hook: am start -n com.femi.tafel/.TapActivity --es play <url-or-path> [--ez listen true] */
    @Override protected void onCreate(android.os.Bundle b) {
        super.onCreate(b);
        handleTestIntent(getIntent());
    }
    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); handleTestIntent(i); }
    void handleTestIntent(Intent i) {
        if (i == null) return;
        final String u = i.getStringExtra("play");
        if (u != null) playUrl(u, u.substring(u.lastIndexOf('/') + 1));
        if (i.getBooleanExtra("listen", false)) Tap.listen();
        if (i.getBooleanExtra("link", false)) Tap.useLink();
        final String fu = i.getStringExtra("fetch");
        if (fu != null) new Thread(new Runnable() { public void run() {
            try { android.util.Log.i("tafel", "fetch ok " + fu + " " + Net.get(fu).length() + " chars"); }
            catch (Exception e) { android.util.Log.w("tafel", "fetch FAILED " + fu, e); }
        } }).start();
    }

    @Override public void build(Grid g) {
        addTabs(g, 0, 0, 8, 1);
        if (page == 1) { buildPatch(g); return; }
        Btn link = Btn.action(this, "Mac link", new Runnable() { public void run() { Tap.useLink(); } });
        link.sub = "browser audio from the Mac";
        g.add(link, 0, 2, 6, 3);
        Btn web = Btn.action(this, "Browser", new Runnable() { public void run() { startActivity(new Intent(TapActivity.this, BrowserActivity.class)); } });
        web.sub = "catch media from any page";
        g.add(web, 6, 2, 6, 3);
        Btn radio = Btn.action(this, "Radio", new Runnable() { public void run() { radio(); } });
        radio.sub = "stations + search";
        g.add(radio, 12, 2, 6, 3);
        Btn file = Btn.action(this, "Files", new Runnable() { public void run() {
            pickFile(new FilePick() { public void picked(File f) { Tap.play(f.getAbsolutePath(), f.getName(), true); } });
        } });
        file.sub = "Sounds · Music · Download";
        g.add(file, 18, 2, 6, 3);
        Btn listen = Btn.action(this, "Listen", new Runnable() { public void run() { if (!Tap.listen()) toast(Tap.status); } });
        listen.sub = "follow the tablet's output";
        g.add(listen, 0, 5, 6, 3);
        Btn url = Btn.action(this, "URL…", new Runnable() { public void run() { askUrl(); } });
        url.sub = "a stream or file link";
        g.add(url, 6, 5, 6, 3);
        Btn stop = Btn.action(this, "Stop Tap", new Runnable() { public void run() { Tap.stopAll(); } });
        g.add(stop, 12, 5, 6, 3);
        Btn save = Btn.action(this, "Save last 30 s", new Runnable() { public void run() { saveTap(30); } });
        save.sub = "to Tafel/Sounds";
        save.onLong = new Runnable() { public void run() { saveTap(10); } };
        g.add(save, 18, 5, 6, 3);
        g.add(new Status(this), 0, 8, 24, 4);
        g.add(new Fader(this, M("tapgain")), 0, 12, 8, 2);
        g.add(new Fader(this, M("tapmon")), 8, 12, 8, 2);
        g.add(Btn.toggle(this, M("tapauto"), "Auto-mute dry"), 16, 12, 8, 2);
        Btn pp = Btn.action(this, "Play / pause", new Runnable() { public void run() { Player p = Tap.player; if (p != null) p.paused = !p.paused; } });
        g.add(pp, 0, 14, 8, 2);
        Btn loop = Btn.action(this, "Loop file", new Runnable() { public void run() { Player p = Tap.player; if (p != null) { p.loop = !p.loop; toast(p.loop ? "looping" : "plays once"); } } });
        g.add(loop, 8, 14, 8, 2);
        Btn back = Btn.action(this, "Restart", new Runnable() { public void run() { Player p = Tap.player; if (p != null) p.seek(0); } });
        g.add(back, 16, 14, 8, 2);
    }

    void saveTap(int sec) {
        String name = "tap-" + new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date()) + ".wav";
        File f = new File(TafelApp.sounds, name);
        toast(Native.tapSave(f.getAbsolutePath(), sec) ? "saved " + name : "save failed");
    }

    void askUrl() {
        final EditText e = new EditText(this);
        e.setSingleLine();
        e.setHint("http://… (mp3, aac, ogg, m3u/pls playlists)");
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Play a URL into the Tap").setView(e)
            .setPositiveButton("Play", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                String u = e.getText().toString().trim();
                if (u.length() > 0) playUrl(u, u);
            } }).setNegativeButton("Cancel", null).show();
    }

    /** resolves .m3u / .pls playlists, then plays */
    void playUrl(final String u, final String title) {
        new Thread(new Runnable() { public void run() {
            String url = Radio.resolve(u);
            Tap.play(url, title, false);
        } }).start();
    }

    void radio() {
        final ArrayList<String[]> st = Radio.curated();
        String[] names = new String[st.size() + 1];
        names[0] = "🔍 Search stations…";
        for (int i = 0; i < st.size(); i++) names[i + 1] = st.get(i)[0];
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Radio").setItems(names, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) {
                if (w == 0) { searchRadio(); return; }
                String[] s = st.get(w - 1);
                playUrl(s[1], s[0]);
            }
        }).show();
    }

    void searchRadio() {
        final EditText e = new EditText(this);
        e.setSingleLine();
        e.setHint("name, genre or country");
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Search radio-browser.info").setView(e)
            .setPositiveButton("Search", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                final String q = e.getText().toString().trim();
                toast("searching…");
                new Thread(new Runnable() { public void run() {
                    final ArrayList<String[]> res = Radio.search(q);
                    runOnUiThread(new Runnable() { public void run() {
                        if (res.isEmpty()) { toast("nothing found"); return; }
                        String[] n = new String[res.size()];
                        for (int i = 0; i < n.length; i++) n[i] = res.get(i)[0];
                        new com.femi.tafel.ui.Immersive.Builder(TapActivity.this, AlertDialog.THEME_HOLO_DARK).setTitle("Results").setItems(n, new DialogInterface.OnClickListener() {
                            public void onClick(DialogInterface dd, int k) { playUrl(res.get(k)[1], res.get(k)[0]); }
                        }).show();
                    } });
                } }).start();
            } }).setNegativeButton("Cancel", null).show();
    }

    @Override public String[] help() {
        return new String[] {
            "The Tap — the audio every effect app hears. One source at a time.",
            "Mac link — on the Mac run tafel-link: whatever plays on the chosen Mac device",
            "  (e.g. route the browser to umleitung) streams here over USB or WiFi",
            "Browser — browse the web here; media found on the page shows up, tap it to send it in",
            "Radio — curated stations or search thousands (radio-browser.info)",
            "Files — anything in Tafel/Sounds, Recordings, Music, Download",
            "Listen — the tablet's own output, as a follower (moves things in time, not audio)",
            "Save last 30 s — keeps what just played as a sound (long-press: 10 s)",
            "Auto-mute dry — when an effect app uses the Tap you only hear the effect",
            "Patch bay — tap a cell to connect a source to an app or to the master; drag up/down for level",
        };
    }

    class Status extends TView {
        final float[] ms = new float[Native.MS_COUNT];
        final android.graphics.Paint big = Theme.text(f.ink, 20, true), t = Theme.mono(f.dim, 12, false);
        Status(Context c) { super(c); }
        @Override public boolean tick() { Native.getState(Native.MASTER, ms); return true; }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            pFill.setColor(f.rule25);
            c.drawRect(0, 0, w, 1, pFill);
            c.drawText(fit(lc(Tap.status), big, w - Theme.px(30)), Theme.px(14), Theme.px(30), big);
            String l2 = "Mac link: " + (Tap.linkConnected ? "connected (" + Tap.linkPeer + ", " + Tap.linkRate + " Hz)" : "waiting · tablet IP " + Tap.ip() + " port " + Tap.LINK_PORT);
            c.drawText(l2, Theme.px(14), Theme.px(54), t);
            Player p = Tap.player;
            String l3 = String.format(Locale.US, "buffer %d ms · rate %.0f hz · dropouts %d", (int) (ms[Native.MS_TAP_FILL] / 44.1f), ms[Native.MS_TAP_RATE], (int) ms[Native.MS_UNDERRUNS]);
            c.drawText(l3, Theme.px(14), Theme.px(76), t);
            float lvl = Math.min(1, ms[Native.MS_TAP_PEAK]);
            if (lvl > 0.002f) skewFill(c, Theme.px(14), h - Theme.px(40), Theme.px(14) + (w - Theme.px(28)) * lvl, h - Theme.px(32), 0.55f, accent);
            if (p != null && p.durationUs > 0) {
                float fr = (float) p.positionUs / p.durationUs;
                pFill.setColor(f.rule35);
                c.drawRect(Theme.px(14), h - Theme.px(16), w - Theme.px(14), h - Theme.px(15), pFill);
                skewFill(c, Theme.px(14), h - Theme.px(22), Theme.px(14) + (w - Theme.px(28)) * fr, h - Theme.px(10), 0.55f, accent);
                pFill.setColor(f.edge);
                float x = Theme.px(14) + (w - Theme.px(28)) * fr;
                c.drawRect(x - Theme.px(1), h - Theme.px(26), x + Theme.px(1), h - Theme.px(6), pFill);
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            Player p = Tap.player;
            if (p != null && p.durationUs > 0 && e.getY() > getHeight() - Theme.px(40) && e.getActionMasked() == MotionEvent.ACTION_UP)
                p.seek(Math.max(0, Math.min(1, (e.getX() - Theme.px(14)) / (getWidth() - Theme.px(28)))));
            return true;
        }
    }

    // ---------------------------------------------------------------- patch bay
    void buildPatch(Grid g) { g.add(new Patch(this), 0, 1, 24, 15); }

    class Patch extends TView {
        final int[] srcs, dsts;
        final String[] srcN, dstN;
        final android.graphics.Paint t = Theme.mono(f.ink, 13, true), d = Theme.mono(f.dim, 11, false);
        int dragS = -1, dragD = -1;
        float dragY, dragG;
        boolean moved;

        Patch(Context c) {
            super(c);
            ArrayList<Integer> s = new ArrayList<Integer>(), ds = new ArrayList<Integer>();
            ArrayList<String> sn = new ArrayList<String>(), dn = new ArrayList<String>();
            s.add(Native.TAP); sn.add("Tap");
            for (Object[] a : HomeActivity.APPS) {
                int id = (Integer) a[0];
                if (!Native.exists(id)) continue;
                s.add(id); sn.add((String) a[1]);
                if (takesInput(id)) { ds.add(id); dn.add((String) a[1]); }
            }
            ds.add(Native.MASTER); dn.add("MASTER");
            srcs = new int[s.size()]; srcN = sn.toArray(new String[0]);
            for (int k = 0; k < srcN.length; k++) srcN[k] = lc(srcN[k]);
            dsts = new int[ds.size()]; dstN = dn.toArray(new String[0]);
            for (int k = 0; k < dstN.length; k++) dstN[k] = lc(dstN[k]);
            for (int i = 0; i < srcs.length; i++) srcs[i] = s.get(i);
            for (int i = 0; i < dsts.length; i++) dsts[i] = ds.get(i);
        }

        boolean takesInput(int id) {
            return id == Native.GRAINFIELD || id == Native.CONVO || id == Native.NEURO || id == Native.OPENPROC || id == Native.CASSETTER || id == Native.PARTIALS || id == Native.GAME;
        }

        float left() { return Theme.px(130); }
        float top() { return Theme.px(64); }
        float cw() { return (getWidth() - left() - Theme.px(8)) / dsts.length; }
        float ch() { return (getHeight() - top() - Theme.px(8)) / srcs.length; }

        @Override public boolean tick() { return true; }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            float cw = cw(), ch = ch(), L = left(), T = top();
            c.drawText("from ↓   to →", Theme.px(10), Theme.px(28), d);
            for (int j = 0; j < dsts.length; j++) {
                t.setColor(f.ink);
                // horizontal labels, alternating two rows so long names fit
                float ly = T - Theme.px(j % 2 == 0 ? 30 : 8);
                c.drawText(fit(dstN[j], t, cw * 1.9f), L + j * cw + Theme.px(4), ly, t);
            }
            for (int i = 0; i < srcs.length; i++) {
                t.setColor(f.ink);
                boolean on = srcs[i] == 0 ? Tap.source != Tap.NONE : Native.isOn(srcs[i]);
                c.drawText(fit(srcN[i], t, L - Theme.px(16)), Theme.px(10), T + i * ch + ch / 2 + Theme.px(5), t);
                skewFill(c, L - Theme.px(18), T + i * ch + ch / 2 - Theme.px(5), L - Theme.px(6), T + i * ch + ch / 2 + Theme.px(5), 0.6f, Theme.FIELD[srcs[i] & 15].ground);
                for (int j = 0; j < dsts.length; j++) {
                    float x = L + j * cw, y = T + i * ch;
                    float gval = srcs[i] == 0 && dsts[j] == Native.MASTER ? Native.getParam(Native.MASTER, Native.MP_TAP_MONITOR) : Native.getRoute(srcs[i], dsts[j]);
                    boolean self = srcs[i] == dsts[j];
                    if (self) continue;
                    skewLine(c, x + 3, y + 3, x + cw - 3, y + ch - 3, 0.3f, f.rule35, 1);
                    if (gval > 0.001f) {
                        int col = Theme.FIELD[srcs[i] & 15].ground;
                        float hh = (ch - 8) * Math.min(1, gval);
                        skewFill(c, x + 3, y + ch - 3 - hh, x + cw - 3, y + ch - 3, 0.3f * hh / (ch - 6), Theme.alpha(col, on ? 1f : 0.45f));
                        skewLine(c, x + 3, y + ch - 3 - hh, x + cw - 3, y + ch - 3, 0.3f * hh / (ch - 6), f.ink, 1);
                        centerText(c, Math.round(gval * 100) + "", x + cw / 2, y + ch / 2, t);
                    }
                }
            }
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            float x = e.getX(), y = e.getY();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: {
                    getParent().requestDisallowInterceptTouchEvent(true);
                    int j = (int) ((x - left()) / cw()), i = (int) ((y - top()) / ch());
                    if (x < left() || y < top() || i >= srcs.length || j >= dsts.length || srcs[i] == dsts[j]) { dragS = -1; return true; }
                    dragS = i; dragD = j; dragY = y; dragG = get(i, j); moved = false;
                    return true;
                }
                case MotionEvent.ACTION_MOVE:
                    if (dragS >= 0 && Math.abs(y - dragY) > Theme.px(8)) {
                        moved = true;
                        set(dragS, dragD, Math.max(0, Math.min(1, dragG + (dragY - y) / Theme.px(150))));
                        invalidate();
                    }
                    return true;
                case MotionEvent.ACTION_UP:
                    if (dragS >= 0 && !moved) set(dragS, dragD, get(dragS, dragD) > 0.001f ? 0 : 1);
                    dragS = -1;
                    invalidate();
                    return true;
            }
            return true;
        }

        float get(int i, int j) {
            if (srcs[i] == 0 && dsts[j] == Native.MASTER) return Native.getParam(Native.MASTER, Native.MP_TAP_MONITOR);
            return Native.getRoute(srcs[i], dsts[j]);
        }
        void set(int i, int j, float v) {
            if (srcs[i] == 0 && dsts[j] == Native.MASTER) Native.setParam(Native.MASTER, Native.MP_TAP_MONITOR, v);
            else Native.route(srcs[i], dsts[j], v);
        }
    }
}
