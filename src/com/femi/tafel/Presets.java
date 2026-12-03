package com.femi.tafel;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Iterator;
import org.json.JSONObject;

/**
 * Presets = every parameter of a module by name, saved as JSON in /sdcard/Tafel/Presets/<module>/.
 * Factory presets ship in assets/presets/<module>/*.json (same format) and can't be overwritten.
 * Unknown names are ignored and missing ones keep their value, so presets survive engine updates.
 */
public final class Presets {
    public static File dir(int mod) {
        File d = new File(TafelApp.presets, String.valueOf(mod));
        d.mkdirs();
        return d;
    }

    public static JSONObject capture(int mod) {
        JSONObject o = new JSONObject();
        try {
            JSONObject p = new JSONObject();
            for (Param q : Param.all(mod)) p.put(q.name, (double) q.get());
            o.put("params", p);
        } catch (Exception ignored) {}
        return o;
    }

    public static void apply(int mod, JSONObject o) {
        JSONObject p = o.optJSONObject("params");
        if (p == null) return;
        Iterator<String> it = p.keys();
        while (it.hasNext()) {
            String k = it.next();
            Param q = Param.find(mod, k);
            if (q != null) q.set((float) p.optDouble(k, q.def));
        }
    }

    public static void init(int mod) { for (Param q : Param.all(mod)) q.reset(); }

    public static boolean save(int mod, String name) {
        try {
            JSONObject o = capture(mod);
            o.put("name", name);
            FileOutputStream f = new FileOutputStream(new File(dir(mod), safe(name) + ".json"));
            f.write(o.toString(1).getBytes("UTF-8"));
            f.close();
            return true;
        } catch (Exception e) { return false; }
    }

    /** save a preset object made elsewhere (a screen that keeps more than one module's params in one preset) */
    public static boolean save(int mod, String name, JSONObject o) {
        try {
            o.put("name", name);
            FileOutputStream f = new FileOutputStream(new File(dir(mod), safe(name) + ".json"));
            f.write(o.toString(1).getBytes("UTF-8"));
            f.close();
            return true;
        } catch (Exception e) { return false; }
    }

    /** a preset's JSON (null if it can't be read) */
    public static JSONObject readFactory(int mod, String name) {
        try { return new JSONObject(read(TafelApp.app.getAssets().open("presets/" + mod + "/" + name + ".json"))); }
        catch (Exception e) { return null; }
    }

    public static JSONObject readUser(int mod, String name) {
        try { return new JSONObject(read(new FileInputStream(new File(dir(mod), safe(name) + ".json")))); }
        catch (Exception e) { return null; }
    }

    public static boolean delete(int mod, String name) { return new File(dir(mod), safe(name) + ".json").delete(); }

    public static String[] factory(int mod) {
        try {
            String[] l = TafelApp.app.getAssets().list("presets/" + mod);
            ArrayList<String> out = new ArrayList<String>();
            for (String s : l) if (s.endsWith(".json")) out.add(s.substring(0, s.length() - 5));
            String[] a = out.toArray(new String[0]);
            Arrays.sort(a);
            return a;
        } catch (Exception e) { return new String[0]; }
    }

    public static String[] user(int mod) {
        String[] l = dir(mod).list();
        if (l == null) return new String[0];
        ArrayList<String> out = new ArrayList<String>();
        for (String s : l) if (s.endsWith(".json")) out.add(s.substring(0, s.length() - 5));
        String[] a = out.toArray(new String[0]);
        Arrays.sort(a);
        return a;
    }

    public static boolean loadFactory(int mod, String name) {
        try { apply(mod, new JSONObject(read(TafelApp.app.getAssets().open("presets/" + mod + "/" + name + ".json")))); return true; }
        catch (Exception e) { return false; }
    }

    public static boolean loadUser(int mod, String name) {
        try { apply(mod, new JSONObject(read(new FileInputStream(new File(dir(mod), safe(name) + ".json"))))); return true; }
        catch (Exception e) { return false; }
    }

    public static String read(InputStream in) throws java.io.IOException {
        byte[] b = new byte[8192];
        java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream();
        int n;
        while ((n = in.read(b)) > 0) o.write(b, 0, n);
        in.close();
        return o.toString("UTF-8");
    }

    static String safe(String s) { return s.replaceAll("[^A-Za-z0-9 _\\-]", "_").trim(); }

    private Presets() {}
}
