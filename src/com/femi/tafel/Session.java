package com.femi.tafel;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import org.json.JSONArray;
import org.json.JSONObject;

/** The whole state (every module's params, master, routing, which apps are running) saved every few seconds and on exit. */
public final class Session {
    static File file() { return new File(TafelApp.root, "session.json"); }

    public static synchronized void save() {
        try {
            JSONObject o = new JSONObject();
            JSONObject mods = new JSONObject();
            for (int m = 0; m < 16; m++) {
                if (m != Native.MASTER && (m == 0 || !Native.exists(m))) continue;
                JSONObject s = Presets.capture(m);
                s.put("on", m != Native.MASTER && Native.isOn(m));
                mods.put(String.valueOf(m), s);
            }
            o.put("mods", mods);
            JSONArray r = new JSONArray();
            for (int s = 0; s < 16; s++) for (int d = 0; d < 16; d++) r.put((double) Native.getRoute(s, d));
            o.put("routes", r);
            JSONArray ex = new JSONArray();
            for (int m = 1; m < 15; m++) if (Native.exists(m)) ex.put(m);
            o.put("existed", ex);
            File tmp = new File(TafelApp.root, "session.tmp");
            FileOutputStream f = new FileOutputStream(tmp);
            f.write(o.toString().getBytes("UTF-8"));
            f.close();
            tmp.renameTo(file());
        } catch (Exception ignored) {}
    }

    public static synchronized void restore() {
        try {
            if (!file().exists()) return;
            JSONObject o = new JSONObject(Presets.read(new FileInputStream(file())));
            JSONObject mods = o.getJSONObject("mods");
            for (int m = 0; m < 16; m++) {
                JSONObject s = mods.optJSONObject(String.valueOf(m));
                if (s == null || (m != Native.MASTER && !Native.exists(m))) continue;
                Presets.apply(m, s);
                // apps are NOT switched back on at start: after a reboot the tablet stays silent until you open one
            }
            // only restore routes between modules that existed when the session was saved:
            // an app added in a later build keeps its default routes (to the master) instead of a stale 0
            boolean[] existed = new boolean[16];
            existed[0] = true; existed[Native.MASTER] = true;
            JSONArray ex = o.optJSONArray("existed");
            if (ex != null) for (int i = 0; i < ex.length(); i++) existed[ex.getInt(i) & 15] = true;
            JSONArray r = o.optJSONArray("routes");
            if (r != null && r.length() == 256 && ex != null)
                for (int i = 0; i < 256; i++) {
                    int src = i / 16, dst = i % 16;
                    // (and only between modules that exist now: apps removed since keep no stale routes)
                    boolean nowS = src == 0 || src == Native.MASTER || Native.exists(src), nowD = dst == 0 || dst == Native.MASTER || Native.exists(dst);
                    if (existed[src] && existed[dst] && nowS && nowD) Native.route(src, dst, (float) r.getDouble(i));
                }
        } catch (Exception ignored) {}
    }

    private Session() {}
}
