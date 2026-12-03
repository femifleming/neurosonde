package com.femi.tafel;

import android.content.Intent;
import android.os.Handler;
import android.os.Looper;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.nio.ByteBuffer;
import java.nio.charset.Charset;
import java.util.Locale;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * Remote control over WiFi: the Mac conductor (link/tafel-conductor), Max, TouchOSC, a shell (`nc -u`).
 * UDP 47802. One command per line (several lines per packet are fine); the reply goes back to the sender.
 * A line may start with "#<id> ": the reply then starts with the same "#<id> " (the conductor resends
 * until it sees it; a repeated id from the same sender is answered but not run twice).
 * OSC works too: "/tafel/set ,sif neurosonde..." -> address after /tafel/ is the command, args follow.
 *
 *   ping                       -> pong <name> <model> <ip>
 *   status                     -> status k=v ... (cpu, out level, link, which app is on, Neurosonde state)
 *   params <mod>               -> p <i> <name> <min> <max> <def> <curve> <value> <label>|<unit> ... then "end <n>" (several packets)
 *   set <mod> <name> <value>   real units          setn <mod> <name> <0..1>   normalised (faders, OSC)
 *   get <mod> <name>
 *   cmd <mod> <c> [x y z w]    module command (Neurosonde: 1 forget, 4/5 keep/recall memory x, 10/11 keep/recall snapshot x)
 *   state <mod> <i,j,..>       module state values
 *   route <src> <dst> <gain>   power <mod> <0|1>   note <mod> <pitch> [vel]   noteoff <mod> <pitch>   alloff
 *   link                       take the Mac link as the input (Tap)
 *   open <mod> [page]          show that app (9 = Neurosonde, page 0..8)
 *   name <text>                rename this tablet (beacon + status)
 *   save                       keep the session now
 *   presets <mod>              its factory presets (and "* " user ones)      preset <mod> <name>   load one
 */
public final class Remote {
    public static final int PORT = 47802;
    static final Charset ASCII = Charset.forName("UTF-8");
    static volatile String lastPeer = "";
    static volatile long lastSeen;
    static boolean started;
    static Handler main;
    // repeated ids (the conductor resends when a reply is lost)
    static final String[] seenIds = new String[64];
    static final String[] seenReply = new String[64];
    static int seenPos;

    public static String name() {
        String s = TafelApp.prefs.getString("tabletName", "");
        if (s.length() > 0) return s;
        String serial = android.os.Build.SERIAL == null ? "" : android.os.Build.SERIAL;
        return "tafel-" + (serial.length() >= 3 ? serial.substring(serial.length() - 3) : "?");
    }

    /** WiFi power save delays every packet by up to a second: while someone is playing this tablet from afar,
     *  keep the radio fully awake (released two minutes after the last command) */
    static android.net.wifi.WifiManager.WifiLock lock;
    static final Runnable sleeper = new Runnable() { public void run() {
        if (System.currentTimeMillis() - lastSeen >= 115000) { try { if (lock != null && lock.isHeld()) lock.release(); } catch (Exception ignored) {} }
        else main.postDelayed(this, 10000);
    } };
    static void awake() {
        try {
            if (lock == null) {
                android.net.wifi.WifiManager wm = (android.net.wifi.WifiManager) TafelApp.app.getApplicationContext().getSystemService(android.content.Context.WIFI_SERVICE);
                lock = wm.createWifiLock(android.net.wifi.WifiManager.WIFI_MODE_FULL_HIGH_PERF, "tafel-remote");
                lock.setReferenceCounted(false);
            }
            if (!lock.isHeld()) { lock.acquire(); main.removeCallbacks(sleeper); main.postDelayed(sleeper, 120000); }
        } catch (Exception ignored) {}
    }

    public static boolean active() { return System.currentTimeMillis() - lastSeen < 5000; }

    public static synchronized void start() {
        if (started) return;
        started = true;
        main = new Handler(Looper.getMainLooper());
        new Thread(new Runnable() { public void run() {
            DatagramSocket ds = null;
            try {
                ds = new DatagramSocket(PORT);
                byte[] buf = new byte[8192];
                while (true) {
                    DatagramPacket p = new DatagramPacket(buf, buf.length);
                    ds.receive(p);
                    lastSeen = System.currentTimeMillis();
                    awake();
                    lastPeer = p.getAddress().getHostAddress();
                    boolean osc = p.getLength() > 0 && buf[0] == '/';
                    String text = osc ? fromOsc(buf, p.getLength()) : new String(buf, 0, p.getLength(), ASCII);
                    if (text == null) continue;
                    StringBuilder out = new StringBuilder();
                    for (String line : text.split("\n")) {
                        line = line.trim();
                        if (line.length() == 0) continue;
                        String r = runLine(p.getAddress(), line);
                        if (r != null) out.append(r).append('\n');
                    }
                    if (out.length() == 0) continue;
                    send(ds, p.getAddress(), p.getPort(), out.toString(), osc);
                }
            } catch (Exception e) {
                android.util.Log.w("tafel", "remote stopped: " + e);
                started = false;
            } finally { if (ds != null) ds.close(); }
        } }, "tafel-remote").start();
    }

    /** replies bigger than one safe datagram go out in pieces, cut at line ends */
    static void send(DatagramSocket ds, InetAddress to, int port, String s, boolean osc) throws java.io.IOException {
        int a = 0;
        while (a < s.length()) {
            int b = Math.min(s.length(), a + 1200);
            if (b < s.length()) { int nl = s.lastIndexOf('\n', b); if (nl > a) b = nl + 1; }
            byte[] d = osc ? toOsc("/tafel/reply", s.substring(a, b)) : s.substring(a, b).getBytes(ASCII);
            ds.send(new DatagramPacket(d, d.length, to, port));
            a = b;
        }
    }

    static String runLine(InetAddress from, String line) {
        String id = null;
        if (line.startsWith("#")) {
            int sp = line.indexOf(' ');
            if (sp < 0) return null;
            id = line.substring(0, sp);
            line = line.substring(sp + 1).trim();
            String key = from.getHostAddress() + id;
            synchronized (seenIds) {
                for (int i = 0; i < seenIds.length; i++) if (key.equals(seenIds[i])) return seenReply[i];
            }
            String r = id + " " + runOnMain(line);
            synchronized (seenIds) { seenIds[seenPos] = key; seenReply[seenPos] = r; seenPos = (seenPos + 1) % seenIds.length; }
            return r;
        }
        return runOnMain(line);
    }

    /** UI objects and Session live on the main thread: run there, wait for the answer */
    static String runOnMain(final String line) {
        final String[] r = { "busy" };
        final CountDownLatch done = new CountDownLatch(1);
        main.post(new Runnable() { public void run() {
            try { r[0] = exec(line); } catch (Exception e) { r[0] = "error " + e.getMessage(); }
            done.countDown();
        } });
        try { done.await(800, TimeUnit.MILLISECONDS); } catch (InterruptedException ignored) {}
        return r[0];
    }

    static int mod(String s) {
        s = s.toLowerCase(Locale.US);
        if (s.startsWith("neuro")) return Native.NEURO;
        if (s.equals("master")) return Native.MASTER;
        return Integer.parseInt(s);
    }

    static String exec(String line) {
        String[] f = line.split("\\s+");
        String c = f[0].toLowerCase(Locale.US);
        if (c.equals("ping")) return "pong " + name().replace(' ', '_') + " " + android.os.Build.MODEL.replace(' ', '_') + " " + Tap.ip();
        if (c.equals("status")) return status();
        if (c.equals("params")) {
            int m = mod(f[1]);
            if (!Native.exists(m) && m != Native.MASTER) return "error no module " + m;
            StringBuilder b = new StringBuilder();
            Param[] ps = Param.all(m);
            for (Param p : ps) b.append(String.format(Locale.US, "p %d %s %g %g %g %d %g %s|%s\n", p.index, p.name, p.min, p.max, p.def, p.curve, p.get(), p.label, p.unit));
            return b.append("end ").append(ps.length).toString();
        }
        if (c.equals("set") || c.equals("setn")) {
            int m = mod(f[1]);
            Param p = Param.find(m, f[2]);
            if (p == null) return "error no param " + f[2];
            float v = Float.parseFloat(f[3]);
            if (c.equals("setn")) p.setNorm(Math.max(0f, Math.min(1f, v))); else p.set(v);
            dirty();
            return "ok " + f[2] + " " + p.get();
        }
        if (c.equals("get")) {
            Param p = Param.find(mod(f[1]), f[2]);
            return p == null ? "error no param " + f[2] : "val " + f[2] + " " + p.get();
        }
        if (c.equals("cmd")) {
            float[] v = new float[4];
            for (int k = 3; k < f.length && k < 7; k++) v[k - 3] = Float.parseFloat(f[k]);
            Native.cmd(mod(f[1]), Integer.parseInt(f[2]), v[0], v[1], v[2], v[3]);
            return "ok cmd";
        }
        if (c.equals("state")) {
            int m = mod(f[1]);
            float[] st = new float[1024];
            Native.getState(m, st);
            StringBuilder b = new StringBuilder("state " + m);
            for (String k : f[2].split(",")) { int i = Integer.parseInt(k.trim()); b.append(' ').append(i).append('=').append(st[i]); }
            return b.toString();
        }
        if (c.equals("route")) { Native.route(mod(f[1]), mod(f[2]), Float.parseFloat(f[3])); dirty(); return "ok route"; }
        if (c.equals("power")) { Native.power(mod(f[1]), f.length < 3 || !f[2].equals("0")); dirty(); return "ok power"; }
        if (c.equals("note")) {
            float pitch = Float.parseFloat(f[2]);
            Native.noteOn(mod(f[1]), 9200 + Math.round(pitch), pitch, f.length > 3 ? Float.parseFloat(f[3]) : 0.8f, 0.5f);
            return "ok note";
        }
        if (c.equals("noteoff")) { Native.noteOff(mod(f[1]), 9200 + Math.round(Float.parseFloat(f[2]))); return "ok noteoff"; }
        if (c.equals("alloff")) {
            for (int m = 1; m < 15; m++) if (Native.exists(m)) Native.event(m, Native.EV_ALL_OFF, 0, 0, 0, 0, 0, 0, 0);
            return "ok alloff";
        }
        if (c.equals("link")) { Tap.useLink(); if (!Native.isOn(Native.NEURO)) Native.power(Native.NEURO, true); return "ok link " + (Tap.linkConnected ? "on" : "waiting"); }
        if (c.equals("open")) {
            int m = mod(f[1]);
            Intent i = HomeActivity.appIntent(TafelApp.app, m);
            if (i == null) return "error no screen for " + m;
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_REORDER_TO_FRONT);
            if (f.length > 2) i.putExtra("nspage", Integer.parseInt(f[2]));
            TafelApp.app.startActivity(i);
            return "ok open " + m;
        }
        if (c.equals("name")) {
            String n = line.substring(line.indexOf(' ') + 1).trim();
            if (n.length() > 24) n = n.substring(0, 24);
            TafelApp.prefs.edit().putString("tabletName", n).apply();
            Tap.refreshBeacon();
            return "ok name " + name();
        }
        if (c.equals("save")) { Session.save(); return "ok save"; }
        if (c.equals("presets")) {
            int m = mod(f[1]);
            StringBuilder b = new StringBuilder("presets");
            for (String n : Presets.factory(m)) b.append("\n").append(n);
            for (String n : Presets.user(m)) b.append("\n* ").append(n);
            return b.toString();
        }
        if (c.equals("preset")) {
            // preset <mod> <name...>: a factory preset, or a user one ("* name")
            int m = mod(f[1]);
            String n = line.substring(line.indexOf(f[1]) + f[1].length()).trim();
            org.json.JSONObject o = n.startsWith("* ") ? Presets.readUser(m, n.substring(2)) : Presets.readFactory(m, n);
            if (o == null) return "error no preset " + n;
            Presets.apply(m, o);
            TafelApp.prefs.edit().putString("preset" + m, n).apply();
            return "ok preset " + n;
        }
        return "error unknown " + c;
    }

    static final Runnable saver = new Runnable() { public void run() { Session.save(); } };
    /** keep remote changes: one save 3 s after the last one */
    static void dirty() { main.removeCallbacks(saver); main.postDelayed(saver, 3000); }

    static final float[] ms = new float[64], ns = new float[1024];

    static String status() {
        Native.getState(Native.MASTER, ms);
        boolean neuro = Native.isOn(Native.NEURO);
        StringBuilder b = new StringBuilder(256);
        b.append(String.format(Locale.US, "status name=%s cpu=%.3f cpupeak=%.3f out=%.3f q=%.2f xruns=%d link=%d tap=%d neuro=%d screen=%s",
                name().replace(' ', '_'), ms[Native.MS_CPU], ms[Native.MS_CPU_PEAK], Math.max(ms[Native.MS_PEAK_L], ms[Native.MS_PEAK_R]),
                ms[Native.MS_QUALITY], Math.round(ms[Native.MS_XRUNS]), Tap.linkConnected ? 1 : 0, Tap.source, neuro ? 1 : 0, TafelApp.onScreen));
        if (neuro) {
            Native.getState(Native.NEURO, ns);
            // the same numbers the Neurosonde screens show: what it hears, what it plays, how much it has learned
            b.append(String.format(Locale.US, " inloud=%.1f nout=%.3f learned=%.0f woke=%d",
                    ns[NEURO_IN], ns[NEURO_OUT], ns[NEURO_LEARNED], ns[NEURO_WOKE] > 0.5f ? 1 : 0));
            Param a = Param.find(Native.NEURO, "enga"), e2 = Param.find(Native.NEURO, "engb"), mix = Param.find(Native.NEURO, "morph");
            if (a != null) b.append(" enga=").append(Math.round(a.get()));
            if (e2 != null) b.append(" engb=").append(Math.round(e2.get()));
            if (mix != null) b.append(String.format(Locale.US, " morph=%.2f", mix.get()));
        }
        return b.toString();
    }

    // Neurosonde state indices used in status (see Neuro.cpp setState calls)
    static final int NEURO_IN = 6, NEURO_OUT = 8, NEURO_LEARNED = 5, NEURO_WOKE = 16;

    // ------------------------------------------------------------------ OSC (just enough: s, i, f args)
    static int pad4(int n) { return (n + 4) & ~3; }

    static String readStr(byte[] b, int[] pos, int len) {
        int a = pos[0], e = a;
        while (e < len && b[e] != 0) e++;
        String s = new String(b, a, e - a, ASCII);
        pos[0] = a + pad4(e - a);
        return s;
    }

    static String fromOsc(byte[] b, int len) {
        try {
            int[] pos = { 0 };
            String addr = readStr(b, pos, len);
            if (addr.equals("#bundle")) return null;
            String cmd = addr.startsWith("/tafel/") ? addr.substring(7) : addr.substring(1);
            StringBuilder s = new StringBuilder(cmd.replace('/', ' '));
            if (pos[0] < len && b[pos[0]] == ',') {
                String tags = readStr(b, pos, len);
                ByteBuffer bb = ByteBuffer.wrap(b, 0, len);
                for (int k = 1; k < tags.length(); k++) {
                    char t = tags.charAt(k);
                    s.append(' ');
                    if (t == 'i') { s.append(bb.getInt(pos[0])); pos[0] += 4; }
                    else if (t == 'f') { s.append(bb.getFloat(pos[0])); pos[0] += 4; }
                    else if (t == 's') s.append(readStr(b, pos, len));
                    else if (t == 'T') s.append(1);
                    else if (t == 'F') s.append(0);
                }
            }
            return s.toString();
        } catch (Exception e) { return null; }
    }

    static byte[] toOsc(String addr, String arg) {
        byte[] a = addr.getBytes(ASCII), v = arg.getBytes(ASCII);
        ByteBuffer bb = ByteBuffer.allocate(pad4(a.length) + 4 + pad4(v.length));
        bb.put(a).position(pad4(a.length));
        bb.put((byte) ',').put((byte) 's').put((byte) 0).put((byte) 0);
        bb.put(v);
        return bb.array();
    }

    private Remote() {}
}
