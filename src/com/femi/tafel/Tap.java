package com.femi.tafel;

import android.media.audiofx.Visualizer;
import java.io.DataInputStream;
import java.io.InputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.net.NetworkInterface;
import java.net.Inet4Address;
import java.util.Enumeration;

/**
 * The Tap: everything that can feed audio into the apps. One active source at a time:
 *   LINK   - audio streamed from the Mac (tafel-link: any device, e.g. umleitung / BlackHole carrying the
 *            browser). TCP 47800, over USB (adb forward) or WiFi; the tablet announces itself by UDP 47801.
 *   PLAYER - a file, an internet radio stream, or media caught by the built-in browser (Player.java).
 *   LISTEN - reads the tablet's own output mix (Visualizer, session 0). Android 4.4 only gives an 8-bit
 *            snapshot ~20x/s, so this is a follower (loudness + onsets for modulation), not audio.
 */
public final class Tap {
    public static final int NONE = 0, LINK = 1, PLAYER = 2, LISTEN = 3;
    public static volatile int source = NONE;
    public static volatile String status = "no source";
    public static volatile Player player;

    // ------------------------------------------------------------------ LINK
    public static final int LINK_PORT = 47800, BEACON_PORT = 47801;
    public static volatile boolean linkConnected;
    public static volatile String linkPeer = "", linkName = "";
    public static volatile int linkRate;
    static volatile Socket linkSock;
    static boolean linkStarted;
    static volatile int linkTargetFrames = 3072;

    public static synchronized void startLinkServer() {
        if (linkStarted) return;
        linkStarted = true;
        new Thread(new Runnable() { public void run() {
            try {
                ServerSocket ss = new ServerSocket(LINK_PORT);
                while (true) {
                    Socket s = ss.accept();
                    if (linkSock != null) try { linkSock.close(); } catch (Exception ignored) {}
                    linkSock = s;
                    final Socket fs = s;
                    new Thread(new Runnable() { public void run() { linkSession(fs); } }, "tafel-link").start();
                }
            } catch (Exception e) { linkStarted = false; }
        } }, "tafel-link-server").start();
        // beacon: lets tafel-link / tafel-conductor on the Mac find the tablet over WiFi (always on: the conductor
        // keeps several tablets in view while it streams to them)
        new Thread(new Runnable() { public void run() {
            try {
                DatagramSocket ds = new DatagramSocket();
                ds.setBroadcast(true);
                while (true) {
                    byte[] msg = beaconText().getBytes("UTF-8");
                    try { ds.send(new DatagramPacket(msg, msg.length, InetAddress.getByName("255.255.255.255"), BEACON_PORT)); }
                    catch (Exception ignored) {}
                    synchronized (beaconWake) { beaconWake.wait(1500); }
                }
            } catch (Exception ignored) {}
        } }, "tafel-beacon").start();
    }

    static final Object beaconWake = new Object();
    /** "TAFEL <link port> <model> remote=<port> name=<name> link=0|1" (old tafel-link reads only the first word) */
    static String beaconText() {
        return "TAFEL " + LINK_PORT + " " + android.os.Build.MODEL.replace(' ', '_') + " remote=" + Remote.PORT
                + " name=" + Remote.name().replace(' ', '_') + " link=" + (linkConnected ? 1 : 0);
    }
    public static void refreshBeacon() { synchronized (beaconWake) { beaconWake.notifyAll(); } }

    /** WiFi links get a deeper jitter buffer (loose timing is fine; dropouts are not) and keep the radio awake */
    static android.net.wifi.WifiManager.WifiLock wifiLock;
    static int linkTarget(Socket s) {
        boolean usb = s.getInetAddress().isLoopbackAddress();
        try {
            if (!usb) {
                if (wifiLock == null) {
                    android.net.wifi.WifiManager wm = (android.net.wifi.WifiManager) TafelApp.app.getApplicationContext().getSystemService(android.content.Context.WIFI_SERVICE);
                    wifiLock = wm.createWifiLock(android.net.wifi.WifiManager.WIFI_MODE_FULL_HIGH_PERF, "tafel-link");
                    wifiLock.setReferenceCounted(false);
                }
                wifiLock.acquire();
            }
        } catch (Exception ignored) {}
        return usb ? 3072 : 44100; // 70 ms over USB, 1 s over WiFi (stalls of a few hundred ms happen with several tablets; loose timing is fine)
    }
    static void linkEnded() { try { if (wifiLock != null) wifiLock.release(); } catch (Exception ignored) {} }

    /** protocol: "TAFL" u32 rate u16 channels u16 nameLen name[nameLen], then s16le interleaved PCM */
    static void linkSession(Socket s) {
        try {
            s.setTcpNoDelay(true);
            s.setReceiveBufferSize(65536);
            InputStream in = s.getInputStream();
            DataInputStream d = new DataInputStream(in);
            byte[] magic = new byte[4];
            d.readFully(magic);
            if (magic[0] != 'T' || magic[1] != 'A' || magic[2] != 'F' || magic[3] != 'L') { s.close(); return; }
            byte[] h = new byte[8];
            d.readFully(h);
            int rate = (h[0] & 255) | (h[1] & 255) << 8 | (h[2] & 255) << 16 | (h[3] & 255) << 24;
            int ch = (h[4] & 255) | (h[5] & 255) << 8;
            int nl = (h[6] & 255) | (h[7] & 255) << 8;
            byte[] nb = new byte[nl];
            d.readFully(nb);
            linkName = new String(nb, "UTF-8");
            linkRate = rate;
            linkPeer = s.getInetAddress().getHostAddress();
            linkConnected = true;
            linkTargetFrames = linkTarget(s);
            refreshBeacon();
            // a Mac connecting takes over the Tap
            stopPlayer();
            stopListen();
            source = LINK;
            Native.tapFlush();
            Native.tapTarget(linkTargetFrames);
            Native.tapLive(true);
            status = "Mac link: " + linkName + (linkTargetFrames > 3072 ? " (wifi)" : "");
            byte[] buf = new byte[ch * 2 * 512];
            short[] pcm = new short[ch * 512];
            while (true) {
                d.readFully(buf);
                if (source != LINK) continue; // another source took over; keep draining
                for (int i = 0; i < pcm.length; i++) pcm[i] = (short) ((buf[2 * i] & 255) | (buf[2 * i + 1] << 8));
                Native.tapPush(pcm, 512, ch, rate);
            }
        } catch (Exception e) {
            // disconnected
        } finally {
            try { s.close(); } catch (Exception ignored) {}
            if (linkSock == s) {
                linkConnected = false;
                linkEnded();
                refreshBeacon();
                if (source == LINK) { source = NONE; status = "Mac link closed"; Native.tapLive(false); }
            }
        }
    }

    public static void useLink() {
        stopPlayer();
        stopListen();
        source = LINK;
        Native.tapFlush();
        Native.tapTarget(linkTargetFrames);
        Native.tapLive(true);
        status = linkConnected ? "Mac link: " + linkName : "waiting for the Mac (run tafel-link)";
    }

    public static String ip() {
        try {
            Enumeration<NetworkInterface> ifs = NetworkInterface.getNetworkInterfaces();
            while (ifs.hasMoreElements()) {
                NetworkInterface n = ifs.nextElement();
                Enumeration<InetAddress> as = n.getInetAddresses();
                while (as.hasMoreElements()) {
                    InetAddress a = as.nextElement();
                    if (a instanceof Inet4Address && !a.isLoopbackAddress()) return a.getHostAddress();
                }
            }
        } catch (Exception ignored) {}
        return "?";
    }

    // ------------------------------------------------------------------ PLAYER
    public static synchronized Player play(String uri, String title, boolean loop) {
        stopPlayer();
        stopListen();
        source = PLAYER;
        Native.tapFlush();
        Player p = new Player(uri, title);
        p.loop = loop;
        player = p;
        status = "loading " + title;
        p.listener = new Player.Listener() { public void state(Player q) {
            if (q != player) return;
            if (q.failed) status = "could not play: " + q.error;
            else if (q.ended) status = "ended: " + q.title;
            else status = (q.live() ? "stream: " : "file: ") + q.title;
        } };
        p.start();
        return p;
    }

    public static synchronized void stopPlayer() {
        if (player != null) { player.stop(); player = null; }
        if (source == PLAYER) { source = NONE; status = "no source"; }
    }

    // ------------------------------------------------------------------ LISTEN
    static Visualizer vis;
    static volatile float followSlow, followFast;

    public static synchronized boolean listen() {
        stopPlayer();
        stopListen();
        try {
            vis = new Visualizer(0);
            vis.setEnabled(false);
            vis.setCaptureSize(Visualizer.getCaptureSizeRange()[1]);
            final float[] env = new float[2];
            vis.setDataCaptureListener(new Visualizer.OnDataCaptureListener() {
                public void onWaveFormDataCapture(Visualizer v, byte[] w, int rate) {
                    double sum = 0;
                    for (byte b : w) { int s = (b & 255) - 128; sum += s * s; }
                    float rms = (float) Math.sqrt(sum / w.length) / 128f;
                    float lvl = Math.min(1f, rms * 3f);
                    env[0] += (lvl - env[0]) * 0.5f;  // fast
                    env[1] += (lvl - env[1]) * 0.08f; // slow
                    float onset = env[0] > env[1] * 1.6f + 0.02f ? 1f : 0f;
                    followFast = env[0];
                    followSlow = env[1];
                    Native.setFollow(env[0], onset);
                }
                public void onFftDataCapture(Visualizer v, byte[] f, int rate) {}
            }, Visualizer.getMaxCaptureRate(), true, false);
            vis.setEnabled(true);
            source = LISTEN;
            status = "listening to the tablet's output (follow only)";
            return true;
        } catch (Throwable t) {
            vis = null;
            status = "listen unavailable: " + t.getMessage();
            return false;
        }
    }

    public static synchronized void stopListen() {
        if (vis != null) { try { vis.setEnabled(false); vis.release(); } catch (Throwable ignored) {} vis = null; }
        if (source == LISTEN) { source = NONE; status = "no source"; Native.setFollow(0, 0); }
    }

    public static void stopAll() { stopPlayer(); stopListen(); if (source == LINK) { source = NONE; status = "no source"; } Native.tapFlush(); }

    public static String shortStatus() {
        switch (source) {
            case LINK: return linkConnected ? "MAC" : "MAC…";
            case PLAYER: { Player p = player; return p == null ? "—" : (p.live() ? "RADIO" : "FILE"); }
            case LISTEN: return "LISTEN";
            default: return "NO TAP";
        }
    }

    private Tap() {}
}
