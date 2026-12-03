package com.femi.tafel;

import android.content.Context;
import android.graphics.Canvas;
import com.femi.tafel.ui.Btn;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.Seg;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;

/** Setup: audio buffer (latency vs. safety), boot into Tafel, Mac link instructions. */
public class SetupActivity extends BaseActivity {
    @Override public int mod() { return Native.MASTER; }
    @Override public int fieldIndex() { return Theme.F_SETUP; }
    @Override public String title() { return "Setup"; }
    @Override public boolean hasPresets() { return false; }

    static final int[] BUFS = { 480, 720, 960, 1440, 1920 };

    @Override public void build(Grid g) {
        int cur = TafelApp.prefs.getInt("buffer", 960), idx = 2;
        for (int i = 0; i < BUFS.length; i++) if (BUFS[i] == cur) idx = i;
        Seg buf = new Seg(this, "audio buffer · smaller = quicker (restart)",
                new String[] { "11 ms", "16 ms", "22 ms", "33 ms", "44 ms" }, new Seg.Pick() {
            public void pick(int i) { TafelApp.prefs.edit().putInt("buffer", BUFS[i]).apply(); toast("restart Tafel (Setup → Restart) to apply"); }
        });
        buf.index = idx;
        g.add(buf, 0, 0, 16, 3);
        final int[] NB = { 2, 3, 4, 5, 6 };
        int nbCur = TafelApp.prefs.getInt("buffers", 4), nbi = 2;
        for (int i = 0; i < NB.length; i++) if (NB[i] == nbCur) nbi = i;
        Seg nb = new Seg(this, "safety · more = fewer clicks (restart)",
                new String[] { "2", "3", "4", "5", "6" }, new Seg.Pick() {
            public void pick(int i) { TafelApp.prefs.edit().putInt("buffers", NB[i]).apply(); toast("restart tafel to apply"); }
        });
        nb.index = nbi;
        g.add(nb, 12, 3, 12, 2);
        // hold to restart (a stray tap mid-performance must not kill the sound)
        Btn restart = Btn.action(this, "restart tafel (hold)", new Runnable() { public void run() { toast("hold to restart tafel"); } });
        restart.onLong = new Runnable() { public void run() {
            Session.save();
            android.app.AlarmManager am = (android.app.AlarmManager) getSystemService(ALARM_SERVICE);
            android.content.Intent i = new android.content.Intent(SetupActivity.this, HomeActivity.class);
            am.set(android.app.AlarmManager.RTC, System.currentTimeMillis() + 800,
                   android.app.PendingIntent.getActivity(SetupActivity.this, 1, i, android.app.PendingIntent.FLAG_CANCEL_CURRENT));
            android.os.Process.killProcess(android.os.Process.myPid());
        } };
        g.add(restart, 16, 0, 8, 3);
        final Btn boot = new Btn(this, "open tafel when the tablet starts");
        boot.toggled = TafelApp.prefs.getBoolean("boot", true);
        boot.onTap = new Runnable() { public void run() { boot.toggled = !boot.toggled; TafelApp.prefs.edit().putBoolean("boot", boot.toggled).apply(); boot.invalidate(); } };
        g.add(boot, 0, 3, 12, 2);
        g.add(new Info(this), 0, 5, 24, 11);
    }

    @Override public String[] help() {
        return new String[] {
            "Audio buffer — if you hear crackles, pick a bigger buffer; for snappier playing, a smaller one",
            "Open at start — Tafel comes up by itself after the tablet boots (unlock once first)",
            "Mac link — see the steps on this page",
        };
    }

    class Info extends TView {
        final android.graphics.Paint h1 = Theme.text(f.ink, 20, true), t = Theme.text(f.ink, 15, false), m = Theme.mono(f.dim, 13, false);
        Info(Context c) { super(c); }
        @Override protected void onDraw(Canvas c) {
            pFill.setColor(f.rule25);
            c.drawRect(0, 0, getWidth(), 1, pFill);
            float x = Theme.px(16), y = Theme.px(32), lh = Theme.px(24);
            c.drawText("getting browser audio from the mac into the tap", x, y, h1); y += lh * 1.4f;
            String[] lines = {
                "1. On the Mac, send the browser (or anything) to a loopback device: umleitung, or BlackHole 2ch.",
                "2. Run   ~/tafel/link/tafel-link            (uses 'umleitung' by default; --list shows devices)",
                "     over USB it connects by itself through adb; on WiFi it finds the tablet by its beacon.",
                "3. On the tablet: TAP → Mac link. The chip in the top bar says MAC when audio is flowing.",
                "",
                "Tablet address for WiFi: " + Tap.ip() + "  port " + Tap.LINK_PORT,
                "YOUR OWN SOUNDS: open " + Upload.address() + " on the Mac (same WiFi) and drag files in, or: ~/tafel/link/tafel-push file.wav",
                "Files: put sounds in /sdcard/Tafel/Sounds.",
                "Recordings land in /sdcard/Tafel/Recordings (adb pull /sdcard/Tafel/Recordings).",
            };
            for (String s : lines) { c.drawText(s, x, y, s.startsWith("     ") || s.startsWith("Tablet") ? m : t); y += lh; }
        }
    }
}
