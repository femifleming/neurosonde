package com.femi.tafel;

import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.URL;
import java.net.URLDecoder;
import java.net.URLEncoder;
import java.security.KeyStore;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.util.Collection;
import java.util.List;
import java.util.Map;
import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;
import javax.net.ssl.TrustManagerFactory;

/**
 * Networking for KitKat: Android 4.4 ships TLS 1.2 disabled by default and an old root store (no ISRG
 * Root X1 etc.), so most https hosts fail. Net enables TLS 1.1/1.2 and trusts the system roots PLUS a
 * bundled current Mozilla root store (assets/cacert.pem). The native media stack can't use that, so
 * https media goes through a tiny local proxy: MediaExtractor reads http://127.0.0.1:47810/p?u=<url>.
 */
public final class Net {
    static SSLSocketFactory factory;

    public static synchronized SSLSocketFactory tls() {
        if (factory != null) return factory;
        try {
            KeyStore ks = KeyStore.getInstance(KeyStore.getDefaultType());
            ks.load(null, null);
            CertificateFactory cf = CertificateFactory.getInstance("X.509");
            String pem = Presets.read(TafelApp.app.getAssets().open("cacert.pem"));
            int i = 0, at = 0;
            while (true) {
                int a = pem.indexOf("-----BEGIN CERTIFICATE-----", at);
                if (a < 0) break;
                int b = pem.indexOf("-----END CERTIFICATE-----", a);
                if (b < 0) break;
                b += "-----END CERTIFICATE-----".length();
                at = b;
                try {
                    String body = pem.substring(a + 27, b - 25).replaceAll("\\s", "");
                    byte[] der = android.util.Base64.decode(body, android.util.Base64.DEFAULT);
                    ks.setCertificateEntry("b" + (i++), cf.generateCertificate(new java.io.ByteArrayInputStream(der)));
                } catch (Exception ignored) {}
            }
            android.util.Log.i("tafel", "tls: " + i + " bundled roots");
            // plus the system roots
            KeyStore sys = KeyStore.getInstance("AndroidCAStore");
            sys.load(null, null);
            java.util.Enumeration<String> al = sys.aliases();
            while (al.hasMoreElements()) { String a = al.nextElement(); ks.setCertificateEntry("s" + a, sys.getCertificate(a)); }
            TrustManagerFactory tmf = TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm());
            tmf.init(ks);
            SSLContext ctx = SSLContext.getInstance("TLS");
            ctx.init(null, tmf.getTrustManagers(), null);
            final SSLSocketFactory base = ctx.getSocketFactory();
            factory = new SSLSocketFactory() {
                Socket fix(Socket s) {
                    if (s instanceof SSLSocket) ((SSLSocket) s).setEnabledProtocols(((SSLSocket) s).getSupportedProtocols());
                    return s;
                }
                public String[] getDefaultCipherSuites() { return base.getDefaultCipherSuites(); }
                public String[] getSupportedCipherSuites() { return base.getSupportedCipherSuites(); }
                public Socket createSocket(Socket s, String h, int p, boolean a) throws java.io.IOException { return fix(base.createSocket(s, h, p, a)); }
                public Socket createSocket(String h, int p) throws java.io.IOException { return fix(base.createSocket(h, p)); }
                public Socket createSocket(String h, int p, InetAddress l, int lp) throws java.io.IOException { return fix(base.createSocket(h, p, l, lp)); }
                public Socket createSocket(InetAddress h, int p) throws java.io.IOException { return fix(base.createSocket(h, p)); }
                public Socket createSocket(InetAddress h, int p, InetAddress l, int lp) throws java.io.IOException { return fix(base.createSocket(h, p, l, lp)); }
            };
        } catch (Exception e) {
            android.util.Log.w("tafel", "tls setup failed", e);
            factory = HttpsURLConnection.getDefaultSSLSocketFactory();
        }
        return factory;
    }

    /** cookies for everything fetched through Net (an in-memory jar; the WebView's CookieManager can deadlock
     *  on KitKat when touched from the threads that serve intercepted requests) */
    static { java.net.CookieHandler.setDefault(new java.net.CookieManager(null, java.net.CookiePolicy.ACCEPT_ALL)); }

    public static HttpURLConnection open(String url) throws java.io.IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        if (c instanceof HttpsURLConnection) ((HttpsURLConnection) c).setSSLSocketFactory(tls());
        c.setConnectTimeout(10000);
        c.setReadTimeout(20000);
        c.setRequestProperty("User-Agent", "Mozilla/5.0 (Linux; Android 4.4) Tafel");
        c.setInstanceFollowRedirects(true);
        return c;
    }

    /** GET a URL to a string (follows http->https redirects by hand, which HttpURLConnection won't). */
    public static String get(String url) throws java.io.IOException {
        for (int hop = 0; hop < 5; hop++) {
            HttpURLConnection c = open(url);
            int code = c.getResponseCode();
            if (code >= 300 && code < 400 && c.getHeaderField("Location") != null) { url = new URL(new URL(url), c.getHeaderField("Location")).toString(); continue; }
            return Presets.read(c.getInputStream());
        }
        throw new java.io.IOException("too many redirects");
    }

    // ---------------------------------------------------------------- local media proxy
    static final int PORT = 47810;
    static boolean proxyUp;

    public static String viaProxy(String url) {
        if (!url.startsWith("https://")) return url;
        startProxy();
        try { return "http://127.0.0.1:" + PORT + "/p?u=" + URLEncoder.encode(url, "UTF-8"); }
        catch (Exception e) { return url; }
    }

    static synchronized void startProxy() {
        if (proxyUp) return;
        proxyUp = true;
        new Thread(new Runnable() { public void run() {
            try {
                ServerSocket ss = new ServerSocket(PORT, 8, InetAddress.getByName("127.0.0.1"));
                while (true) {
                    final Socket s = ss.accept();
                    new Thread(new Runnable() { public void run() { serve(s); } }, "tafel-proxy-conn").start();
                }
            } catch (Exception e) { proxyUp = false; }
        } }, "tafel-proxy").start();
    }

    static void serve(Socket s) {
        try {
            InputStream in = s.getInputStream();
            StringBuilder req = new StringBuilder();
            int c, last4 = 0;
            while ((c = in.read()) >= 0) {
                req.append((char) c);
                last4 = (last4 << 8) | c;
                if (last4 == 0x0D0A0D0A) break;
            }
            String[] lines = req.toString().split("\r\n");
            String path = lines[0].split(" ")[1];
            String range = null;
            for (String l : lines) if (l.toLowerCase().startsWith("range:")) range = l.substring(6).trim();
            String u = URLDecoder.decode(path.substring(path.indexOf("u=") + 2), "UTF-8");
            HttpURLConnection up = null;
            for (int hop = 0; hop < 5; hop++) {
                up = open(u);
                up.setInstanceFollowRedirects(false);
                if (range != null) up.setRequestProperty("Range", range);
                int code = up.getResponseCode();
                if (code >= 300 && code < 400 && up.getHeaderField("Location") != null) { u = new URL(new URL(u), up.getHeaderField("Location")).toString(); continue; }
                break;
            }
            int code = up.getResponseCode();
            OutputStream out = s.getOutputStream();
            StringBuilder h = new StringBuilder("HTTP/1.1 " + code + " OK\r\n");
            for (Map.Entry<String, List<String>> e : up.getHeaderFields().entrySet()) {
                String k = e.getKey();
                if (k == null) continue;
                String kl = k.toLowerCase();
                if (kl.equals("content-type") || kl.equals("content-length") || kl.equals("content-range") || kl.equals("accept-ranges") || kl.startsWith("icy-"))
                    h.append(k).append(": ").append(e.getValue().get(0)).append("\r\n");
            }
            h.append("Connection: close\r\n\r\n");
            out.write(h.toString().getBytes("US-ASCII"));
            InputStream body = code >= 400 ? up.getErrorStream() : up.getInputStream();
            byte[] buf = new byte[16384];
            int n;
            while (body != null && (n = body.read(buf)) > 0) out.write(buf, 0, n);
            out.flush();
        } catch (Exception ignored) {
        } finally {
            try { s.close(); } catch (Exception ignored) {}
        }
    }

    private Net() {}
}
