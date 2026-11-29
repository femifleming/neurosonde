package com.femi.tafel.apps;

import android.content.Intent;
import com.femi.tafel.Net;
import com.femi.tafel.TafelApp;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * HTTP(S) for Neurosonde's native radio + weather code (jni/mods/NsNet.cpp calls these from its own threads).
 * Android 4.4's native side has no TLS; this uses Tafel's Net (TLS 1.2 + bundled roots). Streams: open, then
 * read chunks until 0 (end) or -1 (error), then close. Redirects are followed by hand (http <-> https).
 */
public final class NeuroNet {
    static final class Conn { HttpURLConnection c; InputStream in; int status; String headers = "", error = ""; volatile boolean cancelled; }
    static final Map<Integer, Conn> conns = new HashMap<Integer, Conn>();
    static int next = 1;

    static synchronized int put(Conn c) { int h = next++; conns.put(h, c); return h; }
    static synchronized Conn get(int h) { return conns.get(h); }
    static synchronized Conn take(int h) { return conns.remove(h); }

    public static int open(String url, String extraHeaders, int timeoutMs, int redirects) {
        Conn k = new Conn();
        int h = put(k);
        try {
            String u = url;
            for (int hop = 0; hop <= Math.max(0, redirects); hop++) {
                HttpURLConnection c = Net.open(u);
                c.setInstanceFollowRedirects(false);
                c.setConnectTimeout(Math.max(1000, timeoutMs));
                c.setReadTimeout(Math.max(15000, timeoutMs));
                if (extraHeaders != null)
                    for (String line : extraHeaders.split("\r\n")) {
                        int i = line.indexOf(':');
                        if (i > 0) c.setRequestProperty(line.substring(0, i).trim(), line.substring(i + 1).trim());
                    }
                int st = c.getResponseCode();
                String loc = c.getHeaderField("Location");
                if (st >= 300 && st < 400 && loc != null && hop < redirects) { u = new URL(new URL(u), loc).toString(); c.disconnect(); continue; }
                k.c = c;
                k.status = st;
                StringBuilder sb = new StringBuilder();
                for (Map.Entry<String, List<String>> e : c.getHeaderFields().entrySet())
                    if (e.getKey() != null && e.getValue() != null && !e.getValue().isEmpty()) sb.append(e.getKey()).append(": ").append(e.getValue().get(0)).append('\n');
                k.headers = sb.toString();
                k.in = st >= 400 ? c.getErrorStream() : c.getInputStream();
                return h;
            }
            k.error = "too many redirects";
        } catch (Throwable t) {
            k.error = String.valueOf(t.getMessage());
        }
        return h;
    }

    public static int status(int h) { Conn k = get(h); return k == null ? 0 : k.status; }
    public static String headers(int h) { Conn k = get(h); return k == null ? "" : k.headers; }
    public static String error(int h) { Conn k = get(h); return k == null ? "" : k.error; }

    public static int read(int h, byte[] buf) {
        Conn k = get(h);
        if (k == null || k.in == null || k.cancelled) return -1;
        try {
            int n = k.in.read(buf, 0, buf.length);
            return n < 0 ? 0 : n;
        } catch (Throwable t) {
            k.error = String.valueOf(t.getMessage());
            return -1;
        }
    }

    public static void close(int h) {
        Conn k = take(h);
        if (k == null) return;
        try { if (k.in != null) k.in.close(); } catch (Throwable ignored) {}
        try { if (k.c != null) k.c.disconnect(); } catch (Throwable ignored) {}
    }

    public static void cancel(int h) {
        Conn k = get(h);
        if (k == null) return;
        k.cancelled = true;
        try { if (k.c != null) k.c.disconnect(); } catch (Throwable ignored) {}
    }

    /** websdr.org entries etc.: open in Tafel's browser */
    public static boolean openInBrowser(String url) {
        try {
            Intent i = new Intent(TafelApp.app, com.femi.tafel.BrowserActivity.class);
            i.putExtra("url", url);
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            TafelApp.app.startActivity(i);
            return true;
        } catch (Throwable t) { return false; }
    }

    private NeuroNet() {}
}
