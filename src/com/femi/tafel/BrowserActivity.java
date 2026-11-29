package com.femi.tafel;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.graphics.Canvas;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.webkit.JavascriptInterface;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.content.Context;
import com.femi.tafel.ui.Theme;
import com.femi.tafel.ui.TView;
import java.util.ArrayList;
import java.util.LinkedHashMap;

/**
 * A web browser that catches media. Android 4.4 can't record another app's sound, so instead of
 * recording the page we find the media it plays: <audio>/<video> sources, links to audio files and
 * media requests the page makes. Each one shows up in the tray at the bottom; tap it and the Tap plays
 * it (the page is paused so you don't hear it twice). Works for direct files and most radio/stream
 * players; DRM/segmented players (Spotify, YouTube) can't be caught - use the Mac link for those.
 */
public class BrowserActivity extends Activity {
    WebView web;
    EditText urlBar;
    Tray tray;
    final LinkedHashMap<String, String> found = new LinkedHashMap<String, String>(); // url -> label

    static final String[] MEDIA = { ".mp3", ".m4a", ".aac", ".ogg", ".oga", ".opus", ".wav", ".flac", ".mp4", ".webm", ".m3u", ".pls", "/stream", "icecast", "shoutcast", ".m3u8" };

    static boolean looksMedia(String u) {
        String l = u.toLowerCase();
        if (l.startsWith("data:") || l.startsWith("blob:")) return false;
        int q = l.indexOf('?');
        String path = q > 0 ? l.substring(0, q) : l;
        for (String m : MEDIA) if (path.endsWith(m) || (m.startsWith("/") && path.contains(m)) || (!m.startsWith(".") && !m.startsWith("/") && l.contains(m))) return true;
        return l.contains("mime=audio") || l.contains("audio/mpeg");
    }

    @SuppressLint({ "SetJavaScriptEnabled", "AddJavascriptInterface" })
    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN, WindowManager.LayoutParams.FLAG_FULLSCREEN);
        Theme.init(this);
        Theme.cur = Theme.FIELD[0];
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Theme.cur.ground);

        LinearLayout top = new LinearLayout(this);
        top.setOrientation(LinearLayout.HORIZONTAL);
        top.addView(button("‹ tap", new View.OnClickListener() { public void onClick(View v) { finish(); } }));
        top.addView(button("‹", new View.OnClickListener() { public void onClick(View v) { goBack(); } }));
        top.addView(button("›", new View.OnClickListener() { public void onClick(View v) { goForward(); } }));
        top.addView(button("start", new View.OnClickListener() { public void onClick(View v) { go(START); } }));
        urlBar = new EditText(this);
        urlBar.setSingleLine();
        urlBar.setTextColor(Theme.cur.ink);
        urlBar.setTypeface(Theme.mono);
        urlBar.setHintTextColor(Theme.cur.dim);
        urlBar.setHint("search or address");
        urlBar.setImeOptions(EditorInfo.IME_ACTION_GO);
        urlBar.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            public boolean onEditorAction(TextView v, int id, KeyEvent e) { go(urlBar.getText().toString()); return true; }
        });
        top.addView(urlBar, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1));
        top.addView(button("go", new View.OnClickListener() { public void onClick(View v) { go(urlBar.getText().toString()); } }));
        top.addView(button("links", new View.OnClickListener() { public void onClick(View v) { showLinks(); } }));
        top.addView(button("scan", new View.OnClickListener() { public void onClick(View v) { scan(); } }));
        root.addView(top, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (int) Theme.px(48)));

        web = new WebView(this);
        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setMediaPlaybackRequiresUserGesture(false);
        s.setUserAgentString(s.getUserAgentString() + " Tafel");
        uaString = s.getUserAgentString();
        web.addJavascriptInterface(new Bridge(), "tafel");
        web.setWebChromeClient(new WebChromeClient() {
            @Override public void onProgressChanged(WebView v, int p) { dbg("progress " + p); }
            @Override public boolean onConsoleMessage(android.webkit.ConsoleMessage m) { dbg("console " + m.message() + " @" + m.lineNumber()); return true; }
        });
        web.setWebViewClient(new WebViewClient() {
            @Override public void onPageStarted(WebView v, String url, android.graphics.Bitmap fav) { dbg("page started " + url); }
            @Override public void onPageFinished(WebView v, String url) { dbg("page finished " + url); urlBar.setText(url); scan(); }
            @Override public void onReceivedError(WebView v, int code, String desc, String url) { dbg("page error " + code + " " + desc + " " + url); }
            @Override public WebResourceResponse shouldInterceptRequest(WebView v, String url) {
                dbg("intercept " + url + " on " + Thread.currentThread().getName());
                if (noIntercept) return null;
                if (looksMedia(url)) { add(url, null); if (!url.startsWith("https://")) return null; }
                // KitKat's WebView can't do modern TLS / roots: fetch https ourselves (TLS 1.2 + current roots)
                if (url.startsWith("https://")) return fetch(url);
                return null;
            }
            @Override public void onReceivedSslError(WebView v, android.webkit.SslErrorHandler h, android.net.http.SslError e) {
                // only reached for requests we did not intercept; never proceed on a bad certificate
                h.cancel();
            }
            @Override public boolean shouldOverrideUrlLoading(WebView v, String url) {
                if (url.startsWith("tafel:radio")) { radioList(); return true; }
                if (looksMedia(url) && !url.toLowerCase().contains(".htm")) { add(url, null); play(url, label(url)); return true; }
                if (url.startsWith("https://")) { loadPage(url, true); return true; }
                return false;
            }
        });
        android.widget.FrameLayout frame = new android.widget.FrameLayout(this);
        frame.addView(web);
        results = new Results(this);
        results.setVisibility(View.GONE);
        frame.addView(results);
        root.addView(frame, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        tray = new Tray(this);
        root.addView(tray, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (int) Theme.px(96)));
        setContentView(root);
        getWindow().setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN | android.view.WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        root.setFocusableInTouchMode(true);
        root.requestFocus();
        urlBar.clearFocus();
        String start = START;
        if (getIntent() != null && getIntent().getStringExtra("url") != null) start = getIntent().getStringExtra("url");
        if (getIntent() != null && getIntent().getData() != null) start = getIntent().getData().toString();
        String probe = getIntent() == null ? null : getIntent().getStringExtra("probe");
        if (probe != null) { probe(probe); return; }
        go(start);
        String q = getIntent() == null ? null : getIntent().getStringExtra("search");
        if (q != null) search(q);
    }

    /** debug trace to Tafel/browser-debug.txt (logcat is shared and gets cleared) */
    static synchronized void dbg(String m) {
        android.util.Log.i("tafelweb", m);
        try {
            java.io.FileWriter w = new java.io.FileWriter(new java.io.File(TafelApp.root, "browser-debug.txt"), true);
            w.write(new java.text.SimpleDateFormat("HH:mm:ss.SSS", java.util.Locale.US).format(new java.util.Date()) + " " + m + "\n");
            w.close();
        } catch (Exception ignored) {}
    }

    volatile boolean noIntercept;
    static final String HELLO = "<html><head><title>t</title></head><body style='background:#fc0'><h1>hello tafel</h1><p>a paragraph <a href='https://example.com/'>link</a></p></body></html>";
    void probe(String p) {
        dbg("probe " + p);
        if (p.equals("1")) web.loadData(HELLO, "text/html", "UTF-8");
        else if (p.equals("3")) { noIntercept = true; web.loadDataWithBaseURL("https://example.com/", HELLO, "text/html", "UTF-8", null); }
        else if (p.equals("4")) web.loadDataWithBaseURL("https://example.com/", HELLO, "text/html", "UTF-8", null);
        else if (p.equals("5")) web.loadDataWithBaseURL("http://example.com/", HELLO, "text/html", "UTF-8", null);
        else if (p.equals("6")) { noIntercept = true; web.loadUrl("https://example.com/"); }
        else if (p.equals("7")) go("https://example.com/");
        else if (p.equals("8")) go("https://somafm.com/");
        else if (p.equals("9")) { noIntercept = true; web.loadUrl("https://somafm.com/"); }
    }

    TextView button(String t, View.OnClickListener l) {
        TextView v = new TextView(this);
        v.setText(t);
        v.setTextColor(Theme.cur.ink);
        v.setTypeface(Theme.monoMed);
        v.setTextSize(16);
        v.setGravity(android.view.Gravity.CENTER);
        v.setPadding((int) Theme.px(14), 0, (int) Theme.px(14), 0);
        v.setOnClickListener(l);
        return v;
    }

    /** GET through Net (modern TLS), with the page's cookies; returns null to let the WebView try itself */
    WebResourceResponse fetch(String url) {
        long t0 = System.currentTimeMillis();
        dbg("fetch start " + url);
        try {
            java.net.HttpURLConnection c = Net.open(url);
            String ua = web == null ? null : uaString;
            if (ua != null) c.setRequestProperty("User-Agent", ua);
            int code = c.getResponseCode();
            String ct = c.getContentType();
            String mime = "application/octet-stream", enc = "UTF-8";
            if (ct != null) {
                String[] parts = ct.split(";");
                mime = parts[0].trim();
                for (String p : parts) { p = p.trim(); if (p.toLowerCase().startsWith("charset=")) enc = p.substring(8).replace("\"", ""); }
            }
            java.io.InputStream in = code >= 400 ? c.getErrorStream() : c.getInputStream();
            if (in == null) in = new java.io.ByteArrayInputStream(new byte[0]);
            dbg("fetch " + code + " " + mime + " " + (System.currentTimeMillis() - t0) + " ms " + url);
            return new WebResourceResponse(mime, enc, in);
        } catch (Exception e) {
            dbg("fetch failed " + url + ": " + e);
            return null;
        }
    }

    volatile String uaString;

    static final String START = "file:///android_asset/start/index.html";

    // ---------------------------------------------------------------- native audio search
    /** one playable thing: title, detail, and either a stream url or an archive.org identifier to resolve */
    static class Hit { String kind, title, sub, url, ia; }
    Results results;

    void search(final String q) {
        runOnUiThread(new Runnable() { public void run() { results.show(q, null, true); } });
        new Thread(new Runnable() { public void run() {
            final ArrayList<Hit> hits = new ArrayList<Hit>();
            // the internet archive: items with audio, most downloaded first
            try {
                String u = "https://archive.org/advancedsearch.php?q=" + android.net.Uri.encode("(" + q + ") AND mediatype:audio")
                    + "&fl%5B%5D=identifier&fl%5B%5D=title&fl%5B%5D=creator&fl%5B%5D=year&rows=40&output=json&sort%5B%5D=downloads+desc";
                org.json.JSONArray docs = new org.json.JSONObject(Net.get(u)).getJSONObject("response").getJSONArray("docs");
                for (int i = 0; i < docs.length(); i++) {
                    org.json.JSONObject d = docs.getJSONObject(i);
                    Hit h = new Hit();
                    h.kind = "archive";
                    h.ia = d.optString("identifier");
                    h.title = str(d.opt("title"));
                    String cr = str(d.opt("creator")), yr = str(d.opt("year"));
                    h.sub = (cr + (yr.length() > 0 ? " · " + yr : "")).trim();
                    hits.add(h);
                }
            } catch (Exception e) { dbg("archive search failed: " + e); }
            // radio-browser: live stations
            try {
                for (String[] r : Radio.search(q)) {
                    Hit h = new Hit();
                    h.kind = "radio";
                    h.title = r[0];
                    int k = h.title.indexOf("  ·  ");
                    if (k > 0) { h.sub = h.title.substring(k + 5); h.title = h.title.substring(0, k); } else h.sub = "";
                    h.url = r[1];
                    hits.add(h);
                }
            } catch (Exception e) { dbg("radio search failed: " + e); }
            dbg("search '" + q + "': " + hits.size() + " hits");
            runOnUiThread(new Runnable() { public void run() { results.show(q, hits, false); } });
        } }).start();
    }

    static String str(Object o) {
        if (o == null) return "";
        if (o instanceof org.json.JSONArray) { org.json.JSONArray a = (org.json.JSONArray) o; return a.length() > 0 ? a.optString(0) : ""; }
        return String.valueOf(o);
    }

    /** an archive.org item: its audio files (mp3 first, else ogg), each into the tray; the first plays */
    void playArchive(final Hit h) {
        android.widget.Toast.makeText(this, "opening " + h.title + "…", android.widget.Toast.LENGTH_SHORT).show();
        new Thread(new Runnable() { public void run() {
            try {
                org.json.JSONObject m = new org.json.JSONObject(Net.get("https://archive.org/metadata/" + h.ia));
                org.json.JSONArray files = m.getJSONArray("files");
                final ArrayList<String[]> tracks = new ArrayList<String[]>();
                for (String want : new String[] { "VBR MP3", "MP3", "Ogg Vorbis" }) {
                    for (int i = 0; i < files.length(); i++) {
                        org.json.JSONObject f = files.getJSONObject(i);
                        String fmt = f.optString("format"), name = f.optString("name");
                        if (fmt.contains(want) && !name.endsWith(".zip")) {
                            String t = f.optString("title", "");
                            tracks.add(new String[] { "https://archive.org/download/" + h.ia + "/" + android.net.Uri.encode(name, "/"), t.length() > 0 ? t : name });
                        }
                    }
                    if (!tracks.isEmpty()) break;
                }
                dbg("archive " + h.ia + ": " + tracks.size() + " tracks");
                runOnUiThread(new Runnable() { public void run() {
                    if (tracks.isEmpty()) { android.widget.Toast.makeText(BrowserActivity.this, "no playable audio in " + h.title, android.widget.Toast.LENGTH_SHORT).show(); return; }
                    for (int i = tracks.size() - 1; i >= 0; i--) add(tracks.get(i)[0], tracks.get(i)[1]);
                    play(tracks.get(0)[0], tracks.get(0)[1]);
                } });
            } catch (Exception e) {
                dbg("archive item failed " + h.ia + ": " + e);
                runOnUiThread(new Runnable() { public void run() { android.widget.Toast.makeText(BrowserActivity.this, "couldn't open " + h.title, android.widget.Toast.LENGTH_SHORT).show(); } });
            }
        } }).start();
    }

    void radioList() {
        ArrayList<Hit> hits = new ArrayList<Hit>();
        for (String[] r : Radio.curated()) { Hit h = new Hit(); h.kind = "radio"; h.title = r[0]; h.sub = r[1].replaceFirst("https?://", ""); h.url = r[1]; hits.add(h); }
        results.show("stations", hits, false);
    }

    /** the results, drawn natively over the page (faltung, sky field): tap a row to send it into the tap */
    class Results extends TView {
        String query = "";
        ArrayList<Hit> hits = new ArrayList<Hit>();
        boolean busy;
        float scroll, downY, downScroll;
        boolean moved;
        final android.graphics.Paint h1 = Theme.text(f.ink, 22, true), t = Theme.mono(f.ink, 15, true), d = Theme.mono(f.dim, 12, false), k = Theme.mono(f.ink, 12, true);
        Results(Context c) { super(c); }
        void show(String q, ArrayList<Hit> list, boolean busy) {
            query = q; this.busy = busy; hits = list == null ? new ArrayList<Hit>() : list; scroll = 0;
            setVisibility(View.VISIBLE);
            invalidate();
        }
        float rowH() { return Theme.px(58); }
        float top() { return Theme.px(62); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            c.drawColor(f.ground);
            c.drawText(lc(query), Theme.px(24), Theme.px(38), h1);
            String n = busy ? "searching…" : hits.size() + " found";
            c.drawText(n, Theme.px(24) + h1.measureText(lc(query)) + Theme.px(16), Theme.px(36), d);
            float cw = Theme.px(110);
            skewLine(c, w - cw - Theme.px(16), Theme.px(12), w - Theme.px(16), Theme.px(48), 0, f.ink, 1.5f);
            centerText(c, "close", w - cw / 2 - Theme.px(16), Theme.px(30), t);
            pFill.setColor(f.rule25);
            c.drawRect(Theme.px(16), top() - 1, w - Theme.px(16), top(), pFill);
            c.save();
            c.clipRect(0, top(), w, h);
            for (int i = 0; i < hits.size(); i++) {
                float y = top() + i * rowH() - scroll;
                if (y > h || y + rowH() < top()) continue;
                Hit x = hits.get(i);
                float kw = Theme.px(80);
                boolean strong = x.kind.equals("radio") || x.kind.equals("media");
                pFill.setColor(strong ? f.ink : Theme.alpha(f.ink, 0.12f));
                c.drawRect(Theme.px(24), y + Theme.px(14), Theme.px(24) + kw, y + rowH() - Theme.px(14), pFill);
                k.setColor(strong ? f.ground : f.ink);
                centerText(c, x.kind, Theme.px(24) + kw / 2, y + rowH() / 2, k);
                c.drawText(fit(lc(x.title), t, w - kw - Theme.px(80)), Theme.px(40) + kw, y + Theme.px(26), t);
                c.drawText(fit(lc(x.sub == null ? "" : x.sub), d, w - kw - Theme.px(80)), Theme.px(40) + kw, y + Theme.px(46), d);
                pFill.setColor(f.rule15);
                c.drawRect(Theme.px(16), y + rowH() - 1, w - Theme.px(16), y + rowH(), pFill);
            }
            c.restore();
            if (!busy && hits.isEmpty()) centerText(c, "nothing found · try fewer or other words", w / 2, h / 2, d);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            float y = e.getY();
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: downY = y; downScroll = scroll; moved = false; return true;
                case MotionEvent.ACTION_MOVE:
                    if (Math.abs(y - downY) > Theme.px(10)) moved = true;
                    scroll = Math.max(0, Math.min(Math.max(0, hits.size() * rowH() - getHeight() + top()), downScroll - (y - downY)));
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                    if (moved) return true;
                    if (y < top()) { if (e.getX() > getWidth() - Theme.px(140)) setVisibility(View.GONE); return true; }
                    int i = (int) ((y - top() + scroll) / rowH());
                    if (i >= 0 && i < hits.size()) {
                        Hit x = hits.get(i);
                        if (x.ia != null) playArchive(x);
                        else if ("page".equals(x.kind)) { setVisibility(View.GONE); go(x.url); }
                        else { add(x.url, x.title); play(x.url, x.title); }
                    }
                    return true;
            }
            return true;
        }
    }

    // ---------------------------------------------------------------- links found in the page's html
    final ArrayList<Hit> pageLinks = new ArrayList<Hit>();
    static final java.util.regex.Pattern ANCHOR = java.util.regex.Pattern.compile("<a\\b[^>]*?href\\s*=\\s*[\"']([^\"'#]+)[\"'][^>]*>(.*?)</a>", java.util.regex.Pattern.CASE_INSENSITIVE | java.util.regex.Pattern.DOTALL);
    static final java.util.regex.Pattern SRC = java.util.regex.Pattern.compile("(?:src|data-src|data-url|data-stream|content)\\s*=\\s*[\"']([^\"']+)[\"']", java.util.regex.Pattern.CASE_INSENSITIVE);
    static final java.util.regex.Pattern TAGS = java.util.regex.Pattern.compile("<[^>]+>");

    /** media + links straight from the html (no JavaScript needed); media go to the tray */
    void harvest(String base, String html) {
        final ArrayList<Hit> links = new ArrayList<Hit>();
        java.util.HashSet<String> seen = new java.util.HashSet<String>();
        try {
            java.net.URL b = new java.net.URL(base);
            java.util.regex.Matcher m = ANCHOR.matcher(html);
            while (m.find() && links.size() < 400) {
                String u = resolve(b, m.group(1));
                if (u == null || !seen.add(u)) continue;
                String text = android.text.Html.fromHtml(TAGS.matcher(m.group(2)).replaceAll(" ")).toString().replaceAll("\\s+", " ").trim();
                Hit h = new Hit();
                h.url = u;
                h.kind = looksMedia(u) ? "media" : "page";
                h.title = text.length() > 0 ? text : label(u);
                h.sub = u.replaceFirst("https?://", "");
                links.add(h);
                if (h.kind.equals("media")) add(u, h.title);
            }
            m = SRC.matcher(html);
            while (m.find()) {
                String u = resolve(b, m.group(1));
                if (u != null && looksMedia(u) && seen.add(u)) {
                    Hit h = new Hit(); h.url = u; h.kind = "media"; h.title = label(u); h.sub = u.replaceFirst("https?://", "");
                    links.add(0, h);
                    add(u, null);
                }
            }
        } catch (Exception e) { dbg("harvest failed: " + e); }
        dbg("harvest " + links.size() + " links");
        runOnUiThread(new Runnable() { public void run() { pageLinks.clear(); pageLinks.addAll(links); } });
    }

    static String resolve(java.net.URL base, String href) {
        href = href.trim().replace("&amp;", "&");
        if (href.startsWith("javascript:") || href.startsWith("mailto:") || href.startsWith("data:")) return null;
        try { String u = new java.net.URL(base, href).toString(); return u.startsWith("http") ? u : null; } catch (Exception e) { return null; }
    }

    void showLinks() {
        if (pageLinks.isEmpty()) { android.widget.Toast.makeText(this, "no links found on this page", android.widget.Toast.LENGTH_SHORT).show(); return; }
        results.show("links on this page", new ArrayList<Hit>(pageLinks), false);
    }

    // ---------------------------------------------------------------- forward
    final java.util.ArrayList<String> forward = new java.util.ArrayList<String>();
    void goForward() {
        if (!forward.isEmpty()) { String u = forward.remove(forward.size() - 1); if (current != null) history.add(current); loadPage(u, false); return; }
        if (web.canGoForward()) web.goForward();
    }

    void go(String u) {
        u = u.trim();
        if (u.length() == 0) return;
        if (!u.contains("://")) {
            if (u.contains(".") && !u.contains(" ")) u = "https://" + u;
            else u = "https://html.duckduckgo.com/html/?q=" + android.net.Uri.encode(u);
        }
        if (u.startsWith("https://")) loadPage(u, true);
        else web.loadUrl(u);
    }

    /** our own history (pages we fetched ourselves don't enter the WebView's history properly) */
    final java.util.ArrayList<String> history = new java.util.ArrayList<String>();
    String current;

    /** fetch an https page with modern TLS on a thread, then show it with its real base URL */
    void loadPage(final String url, final boolean push) {
        urlBar.setText(url);
        new Thread(new Runnable() { public void run() {
            String finalUrl = url, html = null, mime = "text/html", enc = "UTF-8";
            dbg("loadPage start " + url);
            try {
                for (int hop = 0; hop < 6; hop++) {
                    java.net.HttpURLConnection c = Net.open(finalUrl);
                    c.setInstanceFollowRedirects(false);
                    if (uaString != null) c.setRequestProperty("User-Agent", uaString);
                    int code = c.getResponseCode();
                    dbg("loadPage " + code + " " + finalUrl);
                    if (code >= 300 && code < 400 && c.getHeaderField("Location") != null) { finalUrl = new java.net.URL(new java.net.URL(finalUrl), c.getHeaderField("Location")).toString(); continue; }
                    String ct = c.getContentType();
                    if (ct != null) {
                        String[] parts = ct.split(";");
                        mime = parts[0].trim();
                        for (String p : parts) { p = p.trim(); if (p.toLowerCase().startsWith("charset=")) enc = p.substring(8).replace("\"", ""); }
                    }
                    if (!mime.contains("html") && !mime.contains("text")) {
                        // not a page: maybe media
                        final String mu = finalUrl;
                        runOnUiThread(new Runnable() { public void run() { add(mu, null); play(mu, label(mu)); } });
                        return;
                    }
                    java.io.InputStream in = code >= 400 ? c.getErrorStream() : c.getInputStream();
                    java.io.ByteArrayOutputStream bo = new java.io.ByteArrayOutputStream();
                    byte[] b = new byte[16384];
                    int n;
                    while (in != null && (n = in.read(b)) > 0) bo.write(b, 0, n);
                    html = bo.toString(enc);
                    break;
                }
            } catch (Throwable e) {
                dbg("page fetch failed " + url + ": " + e);
                html = "<html><body style='font-family:monospace;padding:2em'>could not open " + url + "<br>" + e + "</body></html>";
            }
            dbg("loadPage got " + (html == null ? -1 : html.length()) + " chars " + mime);
            if (html != null) harvest(finalUrl, html);
            final String fu = finalUrl, fh = html, fm = mime, fe = enc;
            runOnUiThread(new Runnable() { public void run() {
                if (push && current != null) history.add(current);
                current = fu;
                urlBar.setText(fu);
                web.loadDataWithBaseURL(fu, fh == null ? "" : fh, fm, fe, null);
            } });
        } }).start();
    }

    boolean goBack() {
        if (results.getVisibility() == View.VISIBLE) { results.setVisibility(View.GONE); return true; }
        if (!history.isEmpty()) { if (current != null) forward.add(current); loadPage(history.remove(history.size() - 1), false); return true; }
        if (web.canGoBack()) { web.goBack(); return true; }
        return false;
    }

    static final String SCAN_JS = "javascript:(function(){try{var out=[];"
        + "var m=document.querySelectorAll('audio,video,source,a[href]');"
        + "for(var i=0;i<m.length;i++){var e=m[i];var u=e.currentSrc||e.src||e.href;if(!u)continue;"
        + "var t=(e.title||e.innerText||e.getAttribute('aria-label')||'').trim().substring(0,60);"
        + "if(e.tagName=='A'){tafel.link(u,t);}else{tafel.media(u,t);}}"
        + "}catch(x){}})()";

    void scan() { web.loadUrl(SCAN_JS); }

    class Bridge {
        @JavascriptInterface public void media(String u, String t) { add(u, t); }
        @JavascriptInterface public void link(String u, String t) { if (looksMedia(u)) add(u, t); }
        @JavascriptInterface public void search(String q) { BrowserActivity.this.search(q); }
    }

    static String label(String u) {
        String l = u;
        int q = l.indexOf('?');
        if (q > 0) l = l.substring(0, q);
        int s = l.lastIndexOf('/');
        String name = s >= 0 && s < l.length() - 1 ? l.substring(s + 1) : l;
        try { name = java.net.URLDecoder.decode(name, "UTF-8"); } catch (Exception ignored) {}
        return name.length() == 0 ? u : name;
    }

    void add(final String u, final String t) {
        if (u == null || u.startsWith("blob:") || u.startsWith("data:")) return;
        runOnUiThread(new Runnable() { public void run() {
            if (found.containsKey(u)) return;
            found.put(u, t != null && t.length() > 0 ? t : label(u));
            tray.invalidate();
        } });
    }

    void play(final String u, final String title) {
        // pause the page's own players so the sound isn't doubled
        web.loadUrl("javascript:(function(){var m=document.querySelectorAll('audio,video');for(var i=0;i<m.length;i++){try{m[i].pause();}catch(x){}}})()");
        new Thread(new Runnable() { public void run() {
            final String r = Radio.resolve(u);
            Tap.play(r, title, !r.toLowerCase().contains("stream"));
        } }).start();
        android.widget.Toast.makeText(this, "Tap ← " + title, android.widget.Toast.LENGTH_SHORT).show();
        dbg("play " + u);
        web.postDelayed(new Runnable() { public void run() {
            float[] ms = new float[Native.MS_COUNT];
            Native.getState(Native.MASTER, ms);
            dbg("tap after 5 s: " + Tap.status + " · tap peak " + ms[Native.MS_TAP_PEAK]);
        } }, 5000);
    }

    @Override public void onBackPressed() { if (!goBack()) finish(); }
    @Override protected void onPause() { super.onPause(); web.onPause(); String cu = current != null ? current : web.getUrl(); if (cu != null && cu.startsWith("http")) TafelApp.prefs.edit().putString("browserHome", cu).apply(); }
    @Override protected void onResume() { super.onResume(); web.onResume(); }
    @Override protected void onDestroy() { web.destroy(); super.onDestroy(); }

    /** horizontal tray of caught media; tap to play into the Tap, drag to scroll */
    class Tray extends TView {
        final android.graphics.Paint t = Theme.mono(f.ink, 13, true), d = Theme.mono(f.dim, 11, false);
        float scroll, downX, downScroll;
        boolean moved;
        Tray(Context c) { super(c); }
        float itemW() { return Theme.px(220); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            c.drawColor(f.ground);
            pFill.setColor(f.rule25);
            c.drawRect(0, 0, w, 1, pFill);
            if (found.isEmpty()) {
                centerText(c, "media found on the page shows up here · tap one to send it into the tap", w / 2, h / 2, d);
                return;
            }
            ArrayList<String> keys = new ArrayList<String>(found.keySet());
            float x = Theme.px(6) - scroll;
            for (int i = keys.size() - 1; i >= 0; i--) {
                String u = keys.get(i);
                skewLine(c, x, Theme.px(10), x + itemW() - Theme.px(8), h - Theme.px(10), 0.2f, f.ink, 1.2f);
                c.drawText(fit(lc(found.get(u)), t, itemW() - Theme.px(24)), x + Theme.px(12), Theme.px(38), t);
                c.drawText(fit(u.replaceFirst("https?://", ""), d, itemW() - Theme.px(24)), x + Theme.px(12), Theme.px(60), d);
                x += itemW();
            }
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: downX = e.getX(); downScroll = scroll; moved = false; return true;
                case MotionEvent.ACTION_MOVE:
                    if (Math.abs(e.getX() - downX) > Theme.px(10)) moved = true;
                    scroll = Math.max(0, Math.min(Math.max(0, found.size() * itemW() - getWidth()), downScroll - (e.getX() - downX)));
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                    if (!moved) {
                        int idx = (int) ((e.getX() + scroll - Theme.px(6)) / itemW());
                        ArrayList<String> keys = new ArrayList<String>(found.keySet());
                        int k = keys.size() - 1 - idx;
                        if (k >= 0 && k < keys.size()) play(keys.get(k), found.get(keys.get(k)));
                    }
                    return true;
            }
            return true;
        }
    }
}
