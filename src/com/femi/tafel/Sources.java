package com.femi.tafel;

import android.app.AlertDialog;
import android.content.DialogInterface;
import android.widget.EditText;
import java.util.ArrayList;

/** The internet sources of the Tap, shared by the Tap screen and Neurosonde's "in" page: curated radio, a
 *  radio-browser.info search, any URL (m3u / pls resolved). Everything plays into the Tap. */
public final class Sources {
    private Sources() {}

    /** resolves .m3u / .pls playlists off the UI thread, then plays into the Tap */
    public static void playUrl(final String u, final String title) {
        new Thread(new Runnable() { public void run() {
            String url = Radio.resolve(u);
            Tap.play(url, title, false);
        } }, "tafel-resolve").start();
    }

    public static void askUrl(final BaseActivity a) {
        final EditText e = new EditText(a);
        e.setSingleLine();
        e.setHint("http://… (mp3, aac, ogg, m3u/pls playlists)");
        new com.femi.tafel.ui.Immersive.Builder(a, AlertDialog.THEME_HOLO_DARK).setTitle("Play a URL into the Tap").setView(e)
            .setPositiveButton("Play", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                String u = e.getText().toString().trim();
                if (u.length() > 0) playUrl(u, u);
            } }).setNegativeButton("Cancel", null).show();
    }

    public static void radio(final BaseActivity a) {
        final ArrayList<String[]> st = Radio.curated();
        String[] names = new String[st.size() + 1];
        names[0] = "🔍 Search stations…";
        for (int i = 0; i < st.size(); i++) names[i + 1] = st.get(i)[0];
        new com.femi.tafel.ui.Immersive.Builder(a, AlertDialog.THEME_HOLO_DARK).setTitle("Radio").setItems(names, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) {
                if (w == 0) { searchRadio(a); return; }
                String[] s = st.get(w - 1);
                playUrl(s[1], s[0]);
            }
        }).show();
    }

    public static void searchRadio(final BaseActivity a) {
        final EditText e = new EditText(a);
        e.setSingleLine();
        e.setHint("name, genre or country");
        new com.femi.tafel.ui.Immersive.Builder(a, AlertDialog.THEME_HOLO_DARK).setTitle("Search radio-browser.info").setView(e)
            .setPositiveButton("Search", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                final String q = e.getText().toString().trim();
                a.toast("searching…");
                new Thread(new Runnable() { public void run() {
                    final ArrayList<String[]> res = Radio.search(q);
                    a.runOnUiThread(new Runnable() { public void run() {
                        if (a.isFinishing()) return;
                        if (res.isEmpty()) { a.toast("nothing found (no internet?)"); return; }
                        String[] n = new String[res.size()];
                        for (int i = 0; i < n.length; i++) n[i] = res.get(i)[0];
                        new com.femi.tafel.ui.Immersive.Builder(a, AlertDialog.THEME_HOLO_DARK).setTitle("Results").setItems(n, new DialogInterface.OnClickListener() {
                            public void onClick(DialogInterface dd, int k) { playUrl(res.get(k)[1], res.get(k)[0]); }
                        }).show();
                    } });
                } }, "tafel-search").start();
            } }).setNegativeButton("Cancel", null).show();
    }
}
