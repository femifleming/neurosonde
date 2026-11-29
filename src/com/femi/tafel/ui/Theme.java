package com.femi.tafel.ui;

import android.content.Context;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;

/**
 * The faltung look (~/faltung-kit), for touch:
 *  - one flat colour field per screen (ground + accent from palette.json), no gradients, shadows or rounded cards
 *  - ink picked by brightness (> 0.42 -> #1d1c15 else #f6f6f0), dim = ink 62%, hairlines = ink 35/25/15%
 *  - everything lowercase; words in Inter, anything measured/clickable/coded in IBM Plex Mono
 *  - NO slants on the tablet: every bar, button, tab, check and fill is a plain rectangle (user's rule)
 *  - slider = label · thin rule · rectangular fill · 2 px white edge · value (edge turns ink on very pale grounds)
 *  - codes like record catalogue numbers (gf2, tn3 ...)
 */
public final class Theme {
    /** a colour field: ground + accent, everything else derived */
    public static final class Field {
        public final int ground, accent, ink, dim, rule35, rule25, rule15, edge, tint, tint2;
        public final String name;
        public Field(String name, int ground, int accent) {
            this.name = name;
            this.ground = ground;
            this.accent = accent;
            ink = brightness(ground) > 0.42f ? INK_LIGHT : INK_DARK;
            dim = alpha(ink, 0.62f);
            rule35 = alpha(ink, 0.35f);
            rule25 = alpha(ink, 0.25f);
            rule15 = alpha(ink, 0.15f);
            edge = brightness(ground) > 0.86f ? ink : 0xFFFFFFFF;
            tint = mix(ground, ink, 0.07f);   // a touch zone on the field
            tint2 = mix(ground, ink, 0.14f);  // the same, pressed
        }
        public boolean dark() { return ink == INK_DARK; }
    }

    public static final int INK_LIGHT = 0xFF1D1C15, INK_DARK = 0xFFF6F6F0;
    public static final int WHITE = 0xFFFFFFFF, WARN = 0xFFE06A2E, SLATE = 0xFF1A242C;

    // palette.json fields
    public static final Field MUSTARD = new Field("mustard", 0xFFC9B53B, 0xFFD8C64E);
    public static final Field OCHRE = new Field("ochre", 0xFFB88A26, 0xFFE3BF5F);
    public static final Field SAGE = new Field("sage", 0xFF9CC788, 0xFF5E8F6A);
    public static final Field SKY = new Field("sky", 0xFF8EC3E6, 0xFF6E80C8);
    public static final Field PERIWINKLE = new Field("periwinkle", 0xFF8D9BD6, 0xFFCFE6F0);
    public static final Field STEEL = new Field("steel", 0xFFA9BCCF, 0xFFEE8E6E);
    public static final Field APRICOT = new Field("apricot", 0xFFF6C590, 0xFF8EC3E6);
    public static final Field ICE = new Field("ice", 0xFFEEF6FA, 0xFF9FD3EC);
    public static final Field MOSS = new Field("moss", 0xFF76A582, 0xFFB9DCBF);
    public static final Field CORAL = new Field("coral", 0xFFEE8E6E, 0xFFF6C590);
    public static final Field PAPER = new Field("paper", 0xFFFBFBF8, 0xFF2F7FD1);
    public static final Field PAPER_WARM = new Field("paperWarm", 0xFFF4F2EC, 0xFF2F7FD1);
    public static final Field FROST = new Field("frost", 0xFFF4F9FB, 0xFF9FD3EC);
    public static final Field ACID = new Field("acid", 0xFF79E04A, 0xFFB7F39A);
    public static final Field INDIGO = new Field("indigo", 0xFF8593D4, 0xFFCFE6F0);
    public static final Field MIST = new Field("mist", 0xFFDFE9ED, 0xFF8FA9B5);
    public static final Field TEAL = new Field("teal", 0xFF2F4A52, 0xFF7FD3C8);
    public static final Field NIGHT = new Field("night", 0xFF1A242C, 0xFF5AAAD8);
    /** neurosonde keeps its own look: black and white */
    public static final Field IKEDA = new Field("ikeda", 0xFF000000, 0xFFFFFFFF);

    public static final int F_HOME = 16, F_SETUP = 17;
    /** field per module id (index = Native module id); 15 = master, 16 = home, 17 = setup/library */
    public static final Field[] FIELD = {
        SKY,        // 0 tap
        PAPER,      // 1 partials (oval: coloured lines on white)
        SAGE,       // 2 grainfield
        OCHRE,      // 3 tantri
        INDIGO,     // 4 oneirophone
        MOSS,       // 5 soundgrain
        FROST,      // 6 convosolution (room)
        PAPER_WARM, // 7 openprocess (oval)
        APRICOT,    // 8 cassetter
        IKEDA,      // 9 neurosonde (its own black-and-white look)
        STEEL,      // 10 obliqsound
        ACID,       // 11 seaflake grid
        CORAL,      // 12 balloon palace
        MUSTARD,    // 13 faltung kt1 (its own field)
        new Field("spreekbuis", 0xFF1B2A6B, 0xFFFF6A00), // 14 spreekbuis: its own sbui navy card + orange (~/spreek/Source/Editor.h)
        NIGHT,      // 15 master
        MIST,       // 16 home
        ICE,        // 17 setup / recordings
    };
    /** catalogue codes, like the sleeves */
    public static final String[] CODE = { "tp0", "pa1", "gf2", "tn3", "on4", "sg5", "cv6", "op7", "cs8", "ns9", "oq0", "sf1", "bs2", "kt1", "sp4", "ms0", "tf0", "st7" };

    /** accent per module (kept for code that wants a colour per app: the field's ground reads as the app colour) */
    public static final int[] ACCENT = new int[18];
    static { for (int i = 0; i < 18; i++) ACCENT[i] = FIELD[i].ground; }

    /** the field of the screen being built (widgets take it at construction) */
    public static Field cur = MUSTARD;

    public static float dp = 1.5f;
    public static Typeface sans = Typeface.DEFAULT, sansMed = Typeface.DEFAULT_BOLD, mono = Typeface.MONOSPACE, monoMed = Typeface.MONOSPACE;

    // legacy names used across screens (map onto the current field)
    public static int BG() { return cur.ground; }

    private static boolean fontsLoaded;
    public static void init(Context c) {
        dp = c.getResources().getDisplayMetrics().density;
        if (fontsLoaded) return;
        try {
            sans = Typeface.createFromAsset(c.getAssets(), "fonts/Inter-Regular.ttf");
            sansMed = Typeface.createFromAsset(c.getAssets(), "fonts/Inter-Medium.ttf");
            mono = Typeface.createFromAsset(c.getAssets(), "fonts/IBMPlexMono-Regular.ttf");
            monoMed = Typeface.createFromAsset(c.getAssets(), "fonts/IBMPlexMono-Medium.ttf");
            fontsLoaded = true;
        } catch (Exception ignored) {}
    }

    public static float px(float dps) { return dps * dp; }

    public static float brightness(int c) {
        float r = ((c >> 16) & 255) / 255f, g = ((c >> 8) & 255) / 255f, b = (c & 255) / 255f;
        return (float) Math.sqrt(r * r * 0.241f + g * g * 0.691f + b * b * 0.068f);
    }
    public static int inkFor(int ground) { return brightness(ground) > 0.42f ? INK_LIGHT : INK_DARK; }

    public static Paint fill(int color) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(color);
        p.setStyle(Paint.Style.FILL);
        return p;
    }

    public static Paint stroke(int color, float widthDp) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(color);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(px(widthDp));
        p.setStrokeJoin(Paint.Join.MITER);
        return p;
    }

    /** mono (measured / clickable / coded things) */
    public static Paint mono(int color, float sizeDp, boolean medium) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
        p.setColor(color);
        p.setTextSize(px(sizeDp));
        p.setTypeface(medium ? monoMed : mono);
        return p;
    }

    /** Inter (words, titles) */
    public static Paint text(int color, float sizeDp, boolean medium) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
        p.setColor(color);
        p.setTextSize(px(sizeDp));
        p.setTypeface(medium ? sansMed : sans);
        return p;
    }

    /** the house shape on the tablet: a plain RECTANGLE (the user wants nothing slanted, anywhere).
     *  The skew argument is kept for call sites and ignored. */
    public static Path skew(Path p, float l, float t, float r, float b, float skew) {
        p.reset();
        p.addRect(l, t, r, b, Path.Direction.CW);
        return p;
    }

    public static int alpha(int color, float a) {
        int al = Math.max(0, Math.min(255, (int) (a * ((color >>> 24) & 255))));
        return (color & 0x00FFFFFF) | (al << 24);
    }

    public static int mix(int c1, int c2, float t) {
        int r = (int) (((c1 >> 16) & 255) * (1 - t) + ((c2 >> 16) & 255) * t);
        int g = (int) (((c1 >> 8) & 255) * (1 - t) + ((c2 >> 8) & 255) * t);
        int b = (int) ((c1 & 255) * (1 - t) + (c2 & 255) * t);
        return 0xFF000000 | (r << 16) | (g << 8) | b;
    }

    /** a colour that reads on this field (an accent that sits within 0.12 brightness of the ground becomes ink) */
    public static int onField(Field f, int c) {
        return Math.abs(brightness(c) - brightness(f.ground)) < 0.12f ? f.ink : c;
    }

    private Theme() {}
}
