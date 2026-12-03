package com.femi.tafel;

import android.app.Application;
import android.content.Intent;
import android.content.SharedPreferences;
import android.os.Environment;
import com.femi.tafel.ui.Theme;
import java.io.File;

/** Process-wide start: native engine up once, foreground service keeps it alive between screens. */
public class TafelApp extends Application {
    public static TafelApp app;
    public static File root, sounds, recordings, presets, irs;
    public static SharedPreferences prefs;

    /** the tablet is short of memory: free what can be freed (sample buffers waiting to be released) */
    @Override public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        Native.gc();
        System.gc();
    }

    /** the module of the screen in front (-1 home / setup), for Remote status */
    public static volatile int onScreen = -1;

    @Override public void onCreate() {
        super.onCreate();
        app = this;
        Theme.init(this);
        prefs = getSharedPreferences("tafel", MODE_PRIVATE);
        root = new File(Environment.getExternalStorageDirectory(), "Tafel");
        sounds = new File(root, "Sounds");
        recordings = new File(root, "Recordings");
        presets = new File(root, "Presets");
        irs = new File(root, "IRs");
        for (File f : new File[] { root, sounds, recordings, presets, irs }) f.mkdirs();
        int frames = prefs.getInt("buffer", 960);
        Native.setBuffers(prefs.getInt("buffers", 4));
        Native.start(frames);
        Session.restore();
        startService(new Intent(this, AudioService.class));
        SysMon.start(this);
        Upload.start();
        Tap.startLinkServer();   // Mac link + WiFi beacon + remote control: on whenever the app runs
        Remote.start();
    }
}
