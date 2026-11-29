package com.femi.tafel;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.URLDecoder;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Drop your own files onto the tablet from any computer on the same WiFi: open http://<tablet>:8080 and drag
 * files onto the page. They land in /sdcard/Tafel/<folder> and every app's sound picker sees them at once.
 * Folders: sounds (any audio: wav mp3 m4a ogg flac...), irs (impulse responses for convosolution),
 * grids (seaflake .orca files), spreekbuis. The page also lists, plays (into the Tap) and deletes files.
 * Plain HTTP on the local network only; uploads are streamed straight to the card (no size limit but free space).
 */
public final class Upload {
    public static final int PORT = 8080;
    static boolean started;

    static File folder(String name) {
        if ("irs".equals(name)) return TafelApp.irs;
        if ("grids".equals(name)) return new File(TafelApp.root, "Grids");
        if ("spreekbuis".equals(name)) return new File(TafelApp.root, "Spreekbuis");
        if ("recordings".equals(name)) return TafelApp.recordings;
        return TafelApp.sounds;
    }

    public static String address() { return "http://" + Tap.ip() + ":" + PORT; }

    public static synchronized void start() {
        if (started) return;
        started = true;
        new Thread(new Runnable() { public void run() {
            try {
                ServerSocket ss = new ServerSocket(PORT);
                while (true) {
                    final Socket s = ss.accept();
                    new Thread(new Runnable() { public void run() { android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND); serve(s); } }, "tafel-upload-conn").start();
                }
            } catch (Exception e) { started = false; }
        } }, "tafel-upload").start();
    }

    static String safe(String n) {
        n = n.replace('\\', '/');
        n = n.substring(n.lastIndexOf('/') + 1);
        n = n.replaceAll("[^A-Za-z0-9 ._()\\-+&,']", "_").trim();
        if (n.length() == 0 || n.startsWith(".")) n = "file" + System.currentTimeMillis() + n;
        return n;
    }

    static void serve(Socket s) {
        try {
            s.setSoTimeout(60000);
            InputStream in = s.getInputStream();
            // request line + headers
            StringBuilder hb = new StringBuilder();
            int c, last4 = 0;
            while ((c = in.read()) >= 0) {
                hb.append((char) c);
                last4 = (last4 << 8) | c;
                if (last4 == 0x0D0A0D0A || hb.length() > 16384) break;
            }
            String[] lines = hb.toString().split("\r\n");
            String[] rl = lines[0].split(" ");
            String method = rl[0], target = rl.length > 1 ? rl[1] : "/";
            long len = 0;
            for (String l : lines) if (l.toLowerCase(Locale.US).startsWith("content-length:")) len = Long.parseLong(l.substring(15).trim());
            String path = target, query = "";
            int q = target.indexOf('?');
            if (q >= 0) { path = target.substring(0, q); query = target.substring(q + 1); }
            HashMap<String, String> qp = new HashMap<String, String>();
            for (String kv : query.split("&")) {
                int e = kv.indexOf('=');
                if (e > 0) qp.put(kv.substring(0, e), URLDecoder.decode(kv.substring(e + 1), "UTF-8"));
            }
            OutputStream out = s.getOutputStream();
            if (path.equals("/") || path.equals("/index.html")) {
                byte[] page = Presets.read(TafelApp.app.getAssets().open("upload/index.html")).getBytes("UTF-8");
                reply(out, 200, "text/html; charset=utf-8", page);
            } else if (path.equals("/files")) {
                File d = folder(qp.get("dir"));
                d.mkdirs();
                File[] l = d.listFiles();
                if (l == null) l = new File[0];
                Arrays.sort(l);
                JSONArray a = new JSONArray();
                for (File f : l) if (f.isFile()) { JSONObject o = new JSONObject(); o.put("name", f.getName()); o.put("size", f.length()); a.put(o); }
                JSONObject r = new JSONObject();
                r.put("files", a);
                r.put("free", d.getUsableSpace());
                reply(out, 200, "application/json", r.toString().getBytes("UTF-8"));
            } else if (path.equals("/upload") && method.equals("POST")) {
                File d = folder(qp.get("dir"));
                d.mkdirs();
                String name = safe(qp.containsKey("name") ? qp.get("name") : "upload");
                File f = new File(d, name), tmp = new File(d, "." + name + ".part");
                FileOutputStream fo = new FileOutputStream(tmp);
                byte[] buf = new byte[65536];
                long got = 0;
                while (got < len) {
                    int n = in.read(buf, 0, (int) Math.min(buf.length, len - got));
                    if (n < 0) break;
                    fo.write(buf, 0, n);
                    got += n;
                }
                fo.close();
                if (got == len) { f.delete(); tmp.renameTo(f); reply(out, 200, "application/json", ("{\"ok\":true,\"name\":" + JSONObject.quote(name) + "}").getBytes("UTF-8")); }
                else { tmp.delete(); reply(out, 400, "application/json", "{\"ok\":false}".getBytes("UTF-8")); }
            } else if (path.equals("/delete") && method.equals("POST")) {
                File f = new File(folder(qp.get("dir")), safe(qp.get("name")));
                boolean ok = f.isFile() && f.delete();
                reply(out, 200, "application/json", ("{\"ok\":" + ok + "}").getBytes("UTF-8"));
            } else if (path.equals("/play") && method.equals("POST")) {
                File f = new File(folder(qp.get("dir")), safe(qp.get("name")));
                if (f.isFile()) Tap.play(f.getAbsolutePath(), f.getName(), true);
                reply(out, 200, "application/json", ("{\"ok\":" + f.isFile() + "}").getBytes("UTF-8"));
            } else if (path.equals("/stop") && method.equals("POST")) {
                Tap.stopPlayer();
                reply(out, 200, "application/json", "{\"ok\":true}".getBytes("UTF-8"));
            } else if (path.startsWith("/fonts/")) {
                byte[] b = readAll(TafelApp.app.getAssets().open("fonts/" + safe(path.substring(7))));
                reply(out, 200, "font/ttf", b);
            } else reply(out, 404, "text/plain", "not found".getBytes("UTF-8"));
        } catch (Exception ignored) {
        } finally {
            try { s.close(); } catch (Exception ignored) {}
        }
    }

    static byte[] readAll(InputStream in) throws java.io.IOException {
        java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream();
        byte[] b = new byte[16384];
        int n;
        while ((n = in.read(b)) > 0) o.write(b, 0, n);
        in.close();
        return o.toByteArray();
    }

    static void reply(OutputStream out, int code, String type, byte[] body) throws java.io.IOException {
        String h = "HTTP/1.1 " + code + (code == 200 ? " OK" : " ERR") + "\r\nContent-Type: " + type + "\r\nContent-Length: " + body.length
                + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
        out.write(h.getBytes("US-ASCII"));
        out.write(body);
        out.flush();
    }

    private Upload() {}
}
