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
                if (m != Native.MASTER && s.optBoolean("on")) Native.power(m, true);
            }
            JSONArray r = o.optJSONArray("routes");
            if (r != null && r.length() == 256)
                for (int i = 0; i < 256; i++) {
                    // only restore routes between nodes that existed when the session was saved; a module
                    // added since keeps the engine's default routing (else it would come back muted)
                    int s = i / 16, d = i % 16;
                    boolean sKnown = s == 0 || s == Native.MASTER || mods.has(String.valueOf(s));
                    boolean dKnown = d == 0 || d == Native.MASTER || mods.has(String.valueOf(d));
                    if (sKnown && dKnown) Native.route(s, d, (float) r.getDouble(i));
                }
        } catch (Exception ignored) {}
    }

    private Session() {}
}
