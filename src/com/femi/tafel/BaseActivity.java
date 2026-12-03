package com.femi.tafel;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.content.Intent;
import android.graphics.Canvas;
import android.os.Bundle;
import android.os.Handler;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.Toast;
import com.femi.tafel.ui.Grid;
import com.femi.tafel.ui.TView;
import com.femi.tafel.ui.Theme;
import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;

/**
 * Every Tafel screen: full-screen landscape, the TopBar, a 24x16 Grid for content, a 30 Hz tick that
 * refreshes widgets from the engine, presets, help overlay, and pages (tabs) when a screen has more
 * than fits. Subclasses implement mod(), title(), build(Grid), help(); optional pages()/buildPage().
 * Opening a screen powers its module on; it keeps playing after you leave (Home shows what's running).
 */
public abstract class BaseActivity extends Activity {
    protected TopBar bar;
    protected Grid grid;
    protected FrameLayout content;
    protected final Handler h = new Handler();
    protected float[] st = new float[1024];
    private final ArrayList<TView> widgets = new ArrayList<TView>();
    private boolean running;
    private int statCount;
    private final float[] mst = new float[Native.MS_COUNT];

    /** one line every 2 s for tests/device.sh: cpu, master peak, module peak, tap */
    void logStat() {
        Native.getState(Native.MASTER, mst);
        int m = mod();
        int on = 0;
        for (int k = 1; k < 15; k++) if (Native.exists(k) && Native.isOn(k)) on++;
        android.util.Log.i("tafelstat", String.format(java.util.Locale.US,
            "screen=%s mod=%d cpu=%.3f cpupeak=%.3f peak=%.4f modpeak=%.4f modcpu=%.3f tap=%.4f limit=%.1f underruns=%d xruns=%d quality=%.2f guard=%d guardseq=%d guardon=%d threads=%d on=%d",
            getClass().getSimpleName(), m, mst[Native.MS_CPU], mst[Native.MS_CPU_PEAK], Math.max(mst[Native.MS_PEAK_L], mst[Native.MS_PEAK_R]),
            (m > 0 && m < 15) ? mst[Native.MS_MOD_PEAK + m] : 0f, (m > 0 && m < 15) ? mst[Native.MS_MOD_CPU + m] : 0f, mst[Native.MS_TAP_PEAK],
            mst[Native.MS_LIMIT_GR], (int) mst[Native.MS_UNDERRUNS], (int) mst[Native.MS_XRUNS], mst[Native.MS_QUALITY], (int) mst[Native.MS_GUARD_WHAT],
            (int) mst[Native.MS_GUARD_SEQ], Native.getParam(Native.MASTER, Native.MP_GUARD) > 0.5f ? 1 : 0, (int) mst[Native.MS_THREADS], on));
        // every powered app's output peak + the routes between apps (debug for the effects rack)
        StringBuilder sb = new StringBuilder("mods");
        for (int i = 1; i < 15; i++) if (Native.exists(i) && Native.isOn(i)) sb.append(String.format(java.util.Locale.US, " %d:%.3f", i, mst[Native.MS_MOD_PEAK + i]));
        sb.append(" routes");
        for (int s = 0; s < 15; s++) for (int d = 1; d < 16; d++) {
            if (s == d || d == 13 || d == 14) continue;
            float g = Native.getRoute(s, d);
            boolean def = (d == Native.MASTER && s > 0 && g > 0.999f) || (s == 0 && Native.exists(d) && Native.takesInput(d) && d != Native.ONEIRO && g > 0.999f); // (oneirophone: the Tap is not routed in by default)
            if (g > 0.001f && !def) sb.append(String.format(java.util.Locale.US, " %d>%d:%.2f", s, d, g));
            if (d == Native.MASTER && s > 0 && Native.exists(s) && Native.isOn(s) && g <= 0.001f) sb.append(" ").append(s).append(">m:off");
        }
        sb.append(String.format(java.util.Locale.US, " q=%.2f wait=%.1fms cb=%.1fms prio=%d peakms", mst[15], mst[Native.MS_WAIT_PEAK], mst[Native.MS_CB_PEAK], (int) mst[Native.MS_PRIO]));
        for (int i = 1; i < 15; i++) if (Native.exists(i) && Native.isOn(i)) sb.append(String.format(java.util.Locale.US, " %d:%.1f", i, mst[Native.MS_MOD_PEAKMS + i]));
        android.util.Log.i("tafelstat", sb.toString());
    }
    protected View helpView;
    protected int page;

    public abstract int mod();
    public abstract String title();
    /** Build the screen (for multi-page screens, the current page; see pages()). */
    public abstract void build(Grid g);
    /** Lines of help: "gesture — what it does". */
    public abstract String[] help();
    /** Page names (tabs drawn in the grid's first row by addTabs) or null for a single page. */
    public String[] pages() { return null; }
    /** Called every tick (~30 Hz) after the module state was read into st[]. */
    public void onTick() {}
    /** Factory presets as name/params pairs can also live in assets/presets/<mod>/. */
    public boolean hasPresets() { return mod() != Native.MASTER && mod() != Native.TAP; }
    /** which colour field (Theme.FIELD index) this screen sits on; defaults to its module's */
    public int fieldIndex() { return mod(); }
    /** the colour field of this screen; override to give an app its own (e.g. neurosonde, balloon shop) */
    public Theme.Field field() { return Theme.FIELD[fieldIndex()]; }

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN, WindowManager.LayoutParams.FLAG_FULLSCREEN);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        Theme.init(this);
        Theme.cur = field();
        int m = mod();
        if (m > 0 && m < 15 && Native.exists(m)) Native.power(m, true);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Theme.cur.ground);
        bar = new TopBar(this, m, title(), Theme.CODE[fieldIndex()]);
        if (!(this instanceof HomeActivity)) bar.onHome = new Runnable() { public void run() { goHome(); } };
        bar.onTap = new Runnable() { public void run() { if (!(BaseActivity.this instanceof TapActivity)) startActivity(new Intent(BaseActivity.this, TapActivity.class)); } };
        bar.onHelp = new Runnable() { public void run() { toggleHelp(); } };
        bar.onSys = new Runnable() { public void run() { if (!(BaseActivity.this instanceof SystemActivity)) startActivity(new Intent(BaseActivity.this, SystemActivity.class)); } };
        if (m > 0 && m < 15 && Native.exists(m)) bar.onFx = new Runnable() { public void run() { toggleFx(); } };
        if (hasPresets()) bar.onPreset = new Runnable() { public void run() { presetMenu(); } };
        bar.preset = TafelApp.prefs.getString("preset" + m, "");
        root.addView(bar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (int) Theme.px(58)));
        content = new FrameLayout(this);
        root.addView(content, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        setContentView(root);
        rebuild();
    }

    /** Rebuild the grid (after a page change or a structural change). */
    public void rebuild() {
        Theme.cur = field();
        content.removeAllViews();
        grid = new Grid(this);
        content.addView(grid);
        build(grid);
        widgets.clear();
        collect(grid);
        widgets.add(bar);
        if (helpView != null) { content.addView(helpView); }
    }

    void collect(ViewGroup g) {
        for (int i = 0; i < g.getChildCount(); i++) {
            View v = g.getChildAt(i);
            if (v instanceof TView) {
                TView t = (TView) v;
                widgets.add(t);
            }
            if (v instanceof ViewGroup) collect((ViewGroup) v);
        }
    }

    /** Tabs row for multi-page screens: put it at row 0 across the given columns. */
    protected void addTabs(Grid g, int c, int r, int cs, int rs) {
        final String[] p = pages();
        if (p == null) return;
        com.femi.tafel.ui.Seg s = new com.femi.tafel.ui.Seg(this, null, p, new com.femi.tafel.ui.Seg.Pick() {
            public void pick(int i) { page = i; rebuild(); }
        });
        s.index = page;
        g.add(s, c, r, cs, rs);
    }

    private final Runnable ticker = new Runnable() { public void run() {
        if (!running) return;
        int m = mod();
        if (m > 0 && m < 15) Native.getState(m, st);
        onTick();
        for (TView t : widgets) if (t.tick()) t.invalidate();
        if (++statCount % 30 == 0) logStat();
        h.postDelayed(this, 33);
    } };

    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) com.femi.tafel.ui.Immersive.apply(getWindow());
    }

    @Override protected void onResume() {
        super.onResume();
        com.femi.tafel.ui.Immersive.apply(getWindow());
        int m = mod();
        Theme.cur = field();
        if (m > 0 && m < 15 && Native.exists(m)) Native.power(m, true);
        Native.setFocus(m > 0 && m < 15 ? m : -1);
        TafelApp.onScreen = m;
        SysMon.start(getApplicationContext());
        SysMon.frames(true);
        running = true;
        h.post(ticker);
        h.postDelayed(autosave, 10000);
    }

    @Override protected void onPause() {
        running = false;
        SysMon.frames(false);
        h.removeCallbacks(ticker);
        h.removeCallbacks(autosave);
        Session.save();
        super.onPause();
    }

    private final Runnable autosave = new Runnable() { public void run() { Session.save(); Native.gc(); h.postDelayed(this, 10000); } };

    public void goHome() {
        Intent i = new Intent(this, HomeActivity.class);
        i.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        startActivity(i);
        if (!(this instanceof HomeActivity)) finish();
    }

    protected View fxView;
    /** whose effects rack "→ fx" opens (a screen with two engines picks the one in front) */
    protected int fxMod() { return mod(); }
    void toggleFx() {
        if (fxView != null) { content.removeView(fxView); widgets.remove(fxView); fxView = null; return; }
        fxView = new FxPanel(this, fxMod(), new Runnable() { public void run() { toggleFx(); } });
        content.addView(fxView);
        widgets.add((TView) fxView);
    }

    @Override public void onBackPressed() {
        if (fxView != null) { toggleFx(); return; }
        if (helpView != null) { toggleHelp(); return; }
        goHome();
    }

    // ---------------------------------------------------------------- presets
    // A screen that plays two modules as one app (kt1 · cassetter) keeps both in one preset: override these three.
    // Its presets live with mod()'s (Tafel/Presets/<mod>), so older one-module presets of mod() still load.
    /** the preset of the current sound (default: mod()'s params) */
    protected org.json.JSONObject presetCapture() { return Presets.capture(mod()); }
    /** load a preset (default: mod()'s params; unknown names ignored) */
    protected void presetApply(org.json.JSONObject o) { Presets.apply(mod(), o); }
    /** Init: every default */
    protected void presetInit() { Presets.init(mod()); }
    /** a second module whose factory presets the menu also lists (applied to that module only), or -1 */
    protected int presetPartner() { return -1; }

    void presetMenu() {
        final int m = mod(), pm = presetPartner();
        final String[] fac = Presets.factory(m), usr = Presets.user(m), pfac = pm > 0 ? Presets.factory(pm) : new String[0];
        final ArrayList<String> items = new ArrayList<String>();
        items.add("＋ Save current as…");
        items.add("↺ Init (all defaults)");
        for (String s : usr) items.add("★ " + s);
        for (String s : fac) items.add(s);
        for (String s : pfac) items.add(lcName(pm) + " · " + s);
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK)
            .setTitle(title() + " presets")
            .setItems(items.toArray(new String[0]), new DialogInterface.OnClickListener() {
                public void onClick(DialogInterface d, int which) {
                    if (which == 0) { savePreset(); return; }
                    if (which == 1) { presetInit(); setPresetName("init"); onPresetLoaded(); return; }
                    int k = which - 2;
                    org.json.JSONObject o;
                    String n;
                    if (k < usr.length) { n = usr[k]; o = Presets.readUser(m, n); }
                    else if (k < usr.length + fac.length) { n = fac[k - usr.length]; o = Presets.readFactory(m, n); }
                    else { n = pfac[k - usr.length - fac.length]; Presets.loadFactory(pm, n); setPresetName(n); onPresetLoaded(); return; }
                    if (o == null) { toast("couldn't read " + n); return; }
                    presetApply(o);
                    setPresetName(n);
                    onPresetLoaded();
                }
            })
            .setNegativeButton("Manage…", new DialogInterface.OnClickListener() {
                public void onClick(DialogInterface d, int w) { manageUser(); }
            })
            .show();
    }

    /** Called after a preset load so screens can refresh things that aren't plain params. */
    public void onPresetLoaded() { rebuild(); }

    static String lcName(int mod) { return HomeActivity.nameOf(mod); }

    void setPresetName(String n) {
        bar.preset = n;
        TafelApp.prefs.edit().putString("preset" + mod(), n).apply();
        bar.invalidate();
    }

    void savePreset() {
        final EditText e = new EditText(this);
        e.setSingleLine();
        e.setText(bar.preset.equals("init") ? "" : bar.preset);
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Preset name").setView(e)
            .setPositiveButton("Save", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                String n = e.getText().toString().trim();
                if (n.length() == 0) return;
                if (Presets.save(mod(), n, presetCapture())) { setPresetName(n); toast("saved " + n); }
            } })
            .setNegativeButton("Cancel", null).show();
    }

    void manageUser() {
        final String[] usr = Presets.user(mod());
        if (usr.length == 0) { toast("no saved presets yet"); return; }
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Delete a preset")
            .setItems(usr, new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                Presets.delete(mod(), usr[w]);
                toast("deleted " + usr[w]);
            } }).show();
    }

    // ---------------------------------------------------------------- help overlay
    void toggleHelp() {
        if (helpView != null) { content.removeView(helpView); helpView = null; return; }
        final String[] lines = help();
        helpView = new TView(this) {
            @Override protected void onDraw(Canvas c) {
                c.drawColor(Theme.alpha(f.ground, 0.97f));
                android.graphics.Paint code = Theme.mono(f.dim, 12, false), h1 = Theme.text(f.ink, 30, true), t = Theme.text(f.ink, 16, false), g = Theme.mono(f.ink, 14, true);
                float x = Theme.px(36), y = Theme.px(34);
                c.drawText(Theme.CODE[fieldIndex()], x, y, code);
                y += Theme.px(34);
                c.drawText(lc(title()) + " — how to play", x, y, h1);
                y += Theme.px(14);
                pFill.setColor(f.rule25);
                c.drawRect(x, y, getWidth() - x, y + 1, pFill);
                y += Theme.px(30);
                for (String s : lines) {
                    int k = s.indexOf(" — ");
                    if (k > 0) {
                        c.drawText(lc(s.substring(0, k)), x, y, g);
                        c.drawText(s.substring(k + 3), x + Theme.px(250), y, t);
                    } else c.drawText(s, x, y, t);
                    y += Theme.px(26);
                }
                c.drawText("tap anywhere to close", x, getHeight() - Theme.px(20), code);
            }
            @Override public boolean onTouchEvent(MotionEvent e) { if (e.getAction() == MotionEvent.ACTION_UP) toggleHelp(); return true; }
        };
        content.addView(helpView);
    }

    // ---------------------------------------------------------------- sample picker (for sampler-type screens)
    public interface Loaded { void loaded(boolean ok, String name); }

    /** Offer: grab the last N seconds of the Tap, or a file from Sounds / Recordings / Music / Download. */
    public void pickSample(final int slot, final Loaded cb) {
        final String[] opts = { "Grab last 4 s of the Tap", "Grab last 10 s of the Tap", "Grab last 30 s of the Tap", "From a file…" };
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Load sound").setItems(opts, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) {
                if (w < 3) {
                    float s = w == 0 ? 4 : (w == 1 ? 10 : 30);
                    boolean ok = Native.tapGrab(mod(), slot, s);
                    if (cb != null) cb.loaded(ok, "tap " + (int) s + " s");
                    if (Tap.source == Tap.NONE) toast("the Tap has no source yet - grabbed silence. Open TAP first.");
                } else pickFile(new FilePick() { public void picked(final File f) {
                    toast("loading " + f.getName() + "…");
                    Player.decodeToSample(f.getAbsolutePath(), f.getName(), mod(), slot, new Player.Done() { public void done(final boolean ok, final String msg) {
                        runOnUiThread(new Runnable() { public void run() {
                            if (!ok) toast("couldn't load: " + msg);
                            if (cb != null) cb.loaded(ok, f.getName());
                        } });
                    } });
                } });
            }
        }).show();
    }

    public interface FilePick { void picked(File f); }

    public static final String[] AUDIO_EXT = { ".wav", ".mp3", ".m4a", ".aac", ".ogg", ".flac", ".3gp", ".mp4", ".webm", ".opus" };

    public static boolean isAudio(String n) {
        n = n.toLowerCase();
        for (String e : AUDIO_EXT) if (n.endsWith(e)) return true;
        return false;
    }

    public static ArrayList<File> audioFiles() {
        ArrayList<File> out = new ArrayList<File>();
        File sd = android.os.Environment.getExternalStorageDirectory();
        File[] dirs = { TafelApp.sounds, TafelApp.recordings, new File(sd, "Music"), new File(sd, "Download"), new File(sd, "Podcasts") };
        for (File d : dirs) scan(d, out, 0);
        return out;
    }

    static void scan(File d, ArrayList<File> out, int depth) {
        File[] l = d.listFiles();
        if (l == null || depth > 3) return;
        Arrays.sort(l);
        for (File f : l) {
            if (f.isDirectory()) scan(f, out, depth + 1);
            else if (isAudio(f.getName())) out.add(f);
        }
    }

    public void pickFile(final FilePick cb) {
        final ArrayList<File> files = audioFiles();
        if (files.isEmpty()) { toast("no sounds yet: open " + Upload.address() + " on your computer and drop files in"); return; }
        String[] names = new String[files.size()];
        File sd = android.os.Environment.getExternalStorageDirectory();
        for (int i = 0; i < names.length; i++) names[i] = files.get(i).getAbsolutePath().replace(sd.getAbsolutePath() + "/", "");
        new com.femi.tafel.ui.Immersive.Builder(this, AlertDialog.THEME_HOLO_DARK).setTitle("Choose a sound").setItems(names, new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) { cb.picked(files.get(w)); }
        }).show();
    }

    public void toast(String s) { Toast.makeText(this, s, Toast.LENGTH_SHORT).show(); }

    /** Shortcut: Param of this screen's module. */
    public Param P(String name) { return Param.of(mod(), name); }
}
