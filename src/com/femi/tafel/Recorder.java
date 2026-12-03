package com.femi.tafel;

import android.content.Context;
import android.widget.Toast;
import java.io.File;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/** Records the master output (after the master limiter) to /sdcard/Tafel/Recordings/tafel-<date>.wav */
public final class Recorder {
    static volatile File current;

    public static boolean active() { return current != null; }

    public static void toggle(Context c) {
        if (current != null) {
            Native.recStop();
            Toast.makeText(c, "saved " + current.getName(), Toast.LENGTH_SHORT).show();
            current = null;
        } else {
            String name = "tafel-" + new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date()) + ".wav";
            File f = new File(TafelApp.recordings, name);
            if (Native.recStart(f.getAbsolutePath())) current = f;
            else Toast.makeText(c, "can't record to " + f, Toast.LENGTH_LONG).show();
        }
    }

    public static String timeText(float sec) {
        int s = (int) sec;
        return String.format(Locale.US, "%d:%02d", s / 60, s % 60);
    }

    private Recorder() {}
}
