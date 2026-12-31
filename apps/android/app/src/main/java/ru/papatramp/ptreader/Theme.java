package ru.papatramp.ptreader;

import android.app.Activity;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.view.View;
import android.view.Window;

/**
 * E-ink тема Кон-Тики 5.
 *
 * На e-ink все экраны светлые: белый фон, чёрный текст. Тёмная тема на
 * Кон-Тики даёт серую кашу, в которой почти ничего не видно.
 */
final class Theme {

    static final int BG = 0xFFFFFFFF;
    static final int PANEL = 0xFFF3F4F6;
    static final int PANEL_HI = 0xFFE4E7EB;
    static final int TEXT = 0xFF000000;
    static final int DIM = 0xFF5A6068;
    static final int ACCENT = 0xFF006E70;
    static final int ACCENT_DIM = 0xFF0A8A8C;

    static final int DARK_BG = 0xFF1E2024;
    static final int DARK_PANEL = 0xFF282B30;
    static final int DARK_PANEL_HI = 0xFF34383E;
    static final int DARK_TEXT = 0xFFE4E6EA;
    static final int DARK_DIM = 0xFF969BA3;
    static final int DARK_ACCENT = 0xFF00CED1;
    static final int DARK_ACCENT_DIM = 0xFF008C91;

    private Theme() {
    }

    static void applyLight(Activity activity) {
        apply(activity, BG, true);
    }

    static void applyDark(Activity activity) {
        apply(activity, DARK_BG, false);
    }

    private static void apply(Activity activity, int bar, boolean lightBars) {
        if (activity == null) {
            return;
        }
        activity.overridePendingTransition(0, 0);
        Window window = activity.getWindow();
        if (window == null) {
            BooxEink.prepare(activity);
            return;
        }
        window.setStatusBarColor(bar);
        window.setNavigationBarColor(bar);
        // Иначе системная тема окна белая: при промотке и перерисовке
        // e-ink на миг показывает белый кадр, даже если экран тёмный.
        window.setBackgroundDrawable(new ColorDrawable(bar));
        View decor = window.getDecorView();
        decor.setBackgroundColor(bar);
        int flags = decor.getSystemUiVisibility();
        if (lightBars) {
            flags |= View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
            flags |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
        } else {
            flags &= ~View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
            flags &= ~View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
        }
        decor.setSystemUiVisibility(flags);
        BooxEink.prepare(activity);
    }

    static GradientDrawable rounded(int color, int radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(radius);
        return d;
    }
}
