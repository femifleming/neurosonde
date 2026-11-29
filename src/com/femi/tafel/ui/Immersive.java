package com.femi.tafel.ui;

import android.app.AlertDialog;
import android.content.Context;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

/**
 * Immersive full screen on Android 4.4 (API 19): IMMERSIVE_STICKY | HIDE_NAVIGATION | FULLSCREEN, re-applied
 * whenever a window gets focus or the system bars come back. Dialogs are the usual leak: a dialog window has
 * its own flags, so the navigation bar returns while it's up. Immersive.Builder is a drop-in AlertDialog.Builder
 * whose show() makes the dialog's window immersive before it can take focus (shown unfocusable, flags set,
 * then focusable), so the bars never appear.
 */
public final class Immersive {
    public static final int FLAGS = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN;

    /** apply to a window and keep it applied (the bars come back after the IME, a swipe, a toast...) */
    public static void apply(Window w) {
        if (w == null) return;
        final View d = w.getDecorView();
        d.setSystemUiVisibility(FLAGS);
        d.setOnSystemUiVisibilityChangeListener(new View.OnSystemUiVisibilityChangeListener() {
            public void onSystemUiVisibilityChange(int vis) {
                if ((vis & View.SYSTEM_UI_FLAG_HIDE_NAVIGATION) == 0)
                    d.postDelayed(new Runnable() { public void run() { d.setSystemUiVisibility(FLAGS); } }, 1500);
            }
        });
    }

    /** AlertDialog.Builder whose dialogs stay immersive */
    public static class Builder extends AlertDialog.Builder {
        public Builder(Context c) { super(c); }
        public Builder(Context c, int theme) { super(c, theme); }

        @Override public AlertDialog show() {
            AlertDialog dlg = create();
            Window w = dlg.getWindow();
            if (w != null) w.setFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE, WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            dlg.show();
            if (w != null) {
                apply(w);
                w.clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            }
            return dlg;
        }
    }

    private Immersive() {}
}
