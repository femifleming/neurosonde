package com.femi.tafel;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Canvas;
import android.view.MotionEvent;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.io.File;
import java.util.Arrays;
import java.util.Comparator;

/** Recordings + saved sounds: tap to play into the Tap, long-press to rename/delete. */
public class RecordingsActivity extends BaseActivity {
    @Override public int mod() { return Native.MASTER; }
    @Override public int fieldIndex() { return Theme.F_SETUP; }
    @Override public String title() { return "recordings & sounds"; }
    @Override public boolean hasPresets() { return false; }

    @Override public void build(Grid g) {
        g.add(new ListView(this, TafelApp.recordings, "recordings"), 0, 0, 12, 16);
        g.add(new ListView(this, TafelApp.sounds, "sounds"), 12, 0, 12, 16);
    }

    @Override public String[] help() {
        return new String[] { "tap — play it into the Tap (you hear it, and effect apps can use it)", "long-press — delete" };
    }

    class ListView extends TView {
        final File dir;
        final String name;
        File[] files = new File[0];
        float scroll, downY, downScroll;
        boolean moved;
        long downAt;
        final android.graphics.Paint t = Theme.mono(f.ink, 14, true), d = Theme.mono(f.dim, 11, false), h1 = Theme.text(f.ink, 20, true);

        ListView(Context c, File dir, String name) { super(c); this.dir = dir; this.name = name; reload(); }

        void reload() {
            File[] l = dir.listFiles();
            files = l == null ? new File[0] : l;
            Arrays.sort(files, new Comparator<File>() { public int compare(File a, File b) { return Long.compare(b.lastModified(), a.lastModified()); } });
            invalidate();
        }

        float rowH() { return Theme.px(48); }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth();
            c.drawText(lc(name) + "  " + files.length, Theme.px(12), Theme.px(28), h1);
            c.save();
            c.clipRect(0, Theme.px(40), w, getHeight());
            for (int i = 0; i < files.length; i++) {
                float y = Theme.px(40) + i * rowH() - scroll;
                if (y > getHeight() || y + rowH() < Theme.px(40)) continue;
                c.drawText(fit(files[i].getName(), t, w - Theme.px(24)), Theme.px(12), y + Theme.px(22), t);
                c.drawText(String.format("%.1f mb", files[i].length() / 1048576f), Theme.px(12), y + Theme.px(40), d);
                pFill.setColor(f.rule15); c.drawRect(0, y + rowH() - 1, w, y + rowH(), pFill);
            }
            c.restore();
        }

        @Override public boolean onTouchEvent(MotionEvent e) {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: downY = e.getY(); downScroll = scroll; moved = false; downAt = e.getEventTime(); return true;
                case MotionEvent.ACTION_MOVE:
                    if (Math.abs(e.getY() - downY) > Theme.px(10)) moved = true;
                    scroll = Math.max(0, Math.min(Math.max(0, files.length * rowH() - getHeight() + Theme.px(40)), downScroll - (e.getY() - downY)));
                    invalidate();
                    return true;
                case MotionEvent.ACTION_UP:
                    if (!moved) {
                        int i = (int) ((e.getY() - Theme.px(40) + scroll) / rowH());
                        if (i >= 0 && i < files.length) {
                            final File f = files[i];
                            if (e.getEventTime() - downAt > 550) {
                                new com.femi.tafel.ui.Immersive.Builder(RecordingsActivity.this, AlertDialog.THEME_HOLO_DARK).setTitle("Delete " + f.getName() + "?")
                                    .setPositiveButton("Delete", new DialogInterface.OnClickListener() { public void onClick(DialogInterface dd, int w) { f.delete(); reload(); } })
                                    .setNegativeButton("Keep", null).show();
                            } else { Tap.play(f.getAbsolutePath(), f.getName(), false); toast("Tap ← " + f.getName()); }
                        }
                    }
                    return true;
            }
            return true;
        }
    }
}
