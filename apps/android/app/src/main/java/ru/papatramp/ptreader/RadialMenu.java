package ru.papatramp.ptreader;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.drawable.GradientDrawable;
import android.view.MotionEvent;
import android.widget.Button;
import android.widget.FrameLayout;

/**
 * Круговое меню чтения: пункты по окружности, закрытие в центре.
 * Включённый пункт залитый, выключенный — светлый.
 */
final class RadialMenu extends FrameLayout {

    interface Host {
        boolean isOn(int item);

        void onItem(int item);

        void onDismiss();
    }

    static final int SYSTEM = 0;
    static final int PAGES = 1;
    static final int NAV = 2;
    static final int LIB = 3;
    static final int TITLE = 4;
    static final int AUTHOR = 5;
    static final int EXIT = 6;
    static final int DONE = 7;
    static final int COUNT = 8;

    private static final String[] LABELS = {
            "Системные\nкнопки",
            "Страницы",
            "Кнопки\nлистания",
            "Кнопка\nБиблиотека",
            "Название",
            "Автор",
            "Выйти",
            "Прочитанная",
    };

    private final Host host;
    private final Button[] items = new Button[COUNT];
    private final Button close;
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final int btnW;
    private final int btnH;
    private final int closeSize;
    private float ringX;
    private float ringY;
    private float ringR;

    RadialMenu(Context context, Host host) {
        super(context);
        this.host = host;
        setWillNotDraw(false);
        setClickable(true);
        setBackgroundColor(0x00000000);
        btnW = dp(118);
        btnH = dp(62);
        closeSize = dp(72);
        fill.setColor(Theme.BG);
        fill.setStyle(Paint.Style.FILL);
        stroke.setColor(Theme.TEXT);
        stroke.setStyle(Paint.Style.STROKE);
        stroke.setStrokeWidth(dp(2));

        for (int i = 0; i < COUNT; i++) {
            final int item = i;
            Button button = makeButton();
            button.setOnClickListener(v -> host.onItem(item));
            items[i] = button;
            addView(button, new LayoutParams(btnW, btnH));
        }
        close = makeButton();
        close.setText("Закрыть");
        close.setOnClickListener(v -> host.onDismiss());
        addView(close, new LayoutParams(closeSize, closeSize));
        refresh();
    }

    void refresh() {
        for (int i = 0; i < COUNT; i++) {
            boolean action = i == EXIT || i == DONE;
            style(items[i], LABELS[i], action || host.isOn(i), action);
        }
        style(close, "Закрыть", false, false);
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        int width = MeasureSpec.getSize(widthMeasureSpec);
        int height = MeasureSpec.getSize(heightMeasureSpec);
        int wSpec = MeasureSpec.makeMeasureSpec(btnW, MeasureSpec.EXACTLY);
        int hSpec = MeasureSpec.makeMeasureSpec(btnH, MeasureSpec.EXACTLY);
        for (Button item : items) {
            item.measure(wSpec, hSpec);
        }
        int cSpec = MeasureSpec.makeMeasureSpec(closeSize, MeasureSpec.EXACTLY);
        close.measure(cSpec, cSpec);
        setMeasuredDimension(width, height);
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        int width = right - left;
        int height = bottom - top;
        int cx = width / 2;
        int cy = height / 2;
        int radius = Math.min(width, height) / 2 - Math.max(btnW, btnH) / 2 - dp(10);
        radius = Math.max(radius, dp(120));
        ringX = cx;
        ringY = cy;
        ringR = radius;
        for (int i = 0; i < COUNT; i++) {
            double angle = -Math.PI / 2 + i * (Math.PI * 2 / COUNT);
            int bx = Math.round(cx + (float) (radius * Math.cos(angle))) - btnW / 2;
            int by = Math.round(cy + (float) (radius * Math.sin(angle))) - btnH / 2;
            items[i].layout(bx, by, bx + btnW, by + btnH);
        }
        int cl = cx - closeSize / 2;
        int ct = cy - closeSize / 2;
        close.layout(cl, ct, cl + closeSize, ct + closeSize);
    }

    @Override
    protected void dispatchDraw(Canvas canvas) {
        canvas.drawCircle(ringX, ringY, ringR + dp(8), fill);
        canvas.drawCircle(ringX, ringY, ringR + dp(8), stroke);
        super.dispatchDraw(canvas);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_UP) {
            float dx = event.getX() - ringX;
            float dy = event.getY() - ringY;
            float reach = ringR + Math.max(btnW, btnH) / 2f + dp(12);
            if (dx * dx + dy * dy > reach * reach) {
                host.onDismiss();
                return true;
            }
        }
        return super.onTouchEvent(event);
    }

    private void style(Button button, String label, boolean on, boolean action) {
        button.setText(label);
        GradientDrawable bg = new GradientDrawable();
        bg.setCornerRadius(dp(10));
        bg.setStroke(dp(2), Theme.TEXT);
        if (action) {
            bg.setColor(Theme.ACCENT);
            button.setTextColor(Theme.BG);
        } else if (on) {
            bg.setColor(Theme.TEXT);
            button.setTextColor(Theme.BG);
        } else {
            bg.setColor(Theme.PANEL);
            button.setTextColor(Theme.TEXT);
        }
        button.setBackground(bg);
    }

    private Button makeButton() {
        Button button = new Button(getContext());
        button.setAllCaps(false);
        button.setTextSize(12);
        button.setPadding(dp(4), dp(2), dp(4), dp(2));
        button.setMinHeight(0);
        button.setMinimumHeight(0);
        button.setMinimumWidth(0);
        button.setMaxLines(2);
        return button;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
