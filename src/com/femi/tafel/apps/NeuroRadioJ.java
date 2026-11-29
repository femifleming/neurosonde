package com.femi.tafel.apps;

import org.json.JSONArray;
import org.json.JSONObject;

/** the radio + weather hub (jni/mods/NeuroRadio.*): call(op, json) -> json, waterfall rows, which page is open */
final class NeuroRadioJ {
    static native String call(String op, String argsJson);
    /** rows (1024 bytes each, dB = byte - 255) from row index `from`; view = { startKHz, spanKHz, rowsWritten } */
    static native int waterfall(long from, byte[] out, double[] view);
    static native void page(int which);

    static JSONObject obj(String op, String args) {
        try { return new JSONObject(call(op, args == null ? "{}" : args)); } catch (Throwable t) { return new JSONObject(); }
    }
    static JSONArray arr(String op, String args) {
        try { return new JSONArray(call(op, args == null ? "{}" : args)); } catch (Throwable t) { return new JSONArray(); }
    }
    static void run(String op, String args) { call(op, args == null ? "{}" : args); }
    static String q(String s) { return JSONObject.quote(s == null ? "" : s); }

    private NeuroRadioJ() {}
}
