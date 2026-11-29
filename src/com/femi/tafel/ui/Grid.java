package com.femi.tafel.ui;

import android.content.Context;
import android.view.View;
import android.view.ViewGroup;

/**
 * Lays children out on a cols x rows grid (default 24 x 16) with a gap. Each child is placed with
 * add(view, col, row, colSpan, rowSpan). Keeps every Tafel screen on the same rhythm.
 */
public class Grid extends ViewGroup {
    public static class Cell extends LayoutParams {
        public int c, r, cs, rs;
        public Cell(int c, int r, int cs, int rs) { super(MATCH_PARENT, MATCH_PARENT); this.c = c; this.r = r; this.cs = cs; this.rs = rs; }
    }

    public int cols = 24, rows = 16;
    public float gap;

    public Grid(Context ctx) { this(ctx, 24, 16); }
    public Grid(Context ctx, int cols, int rows) {
        super(ctx);
        this.cols = cols;
        this.rows = rows;
        gap = Theme.px(4);
        setClipChildren(false);
    }

    public <T extends View> T add(T v, int c, int r, int cs, int rs) {
        addView(v, new Cell(c, r, cs, rs));
        return v;
    }

    @Override protected void onMeasure(int w, int h) {
        int W = MeasureSpec.getSize(w), H = MeasureSpec.getSize(h);
        setMeasuredDimension(W, H);
        float cw = (W - gap) / (float) cols, ch = (H - gap) / (float) rows;
        for (int i = 0; i < getChildCount(); i++) {
            View v = getChildAt(i);
            Cell p = (Cell) v.getLayoutParams();
            int vw = (int) (p.cs * cw - gap), vh = (int) (p.rs * ch - gap);
            v.measure(MeasureSpec.makeMeasureSpec(Math.max(0, vw), MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(Math.max(0, vh), MeasureSpec.EXACTLY));
        }
    }

    @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
        int W = r - l, H = b - t;
        float cw = (W - gap) / (float) cols, ch = (H - gap) / (float) rows;
        for (int i = 0; i < getChildCount(); i++) {
            View v = getChildAt(i);
            Cell p = (Cell) v.getLayoutParams();
            int x = (int) (gap + p.c * cw), y = (int) (gap + p.r * ch);
            v.layout(x, y, x + v.getMeasuredWidth(), y + v.getMeasuredHeight());
        }
    }
}
