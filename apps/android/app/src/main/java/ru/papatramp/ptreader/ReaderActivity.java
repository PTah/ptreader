package ru.papatramp.ptreader;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.view.GestureDetector;
import android.view.MotionEvent;
import android.view.View;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;

/**
 * Экран чтения: текст вёрстан по размеру экрана, листание свайпом и кнопками.
 */
public class ReaderActivity extends Activity {

    static final String EXTRA_URI = "uri";
    static final String EXTRA_NAME = "name";

    private static final int C_BG = 0xFF1E2024;
    private static final int C_PANEL = 0xFF282B30;
    private static final int C_TEXT = 0xFFE4E6EA;
    private static final int C_DIM = 0xFF969BA3;
    private static final int C_ACCENT = 0xFF00CED1;

    private Prefs prefs;
    private String docId = "";
    private String text = "";
    private Pagination pages;
    private int page;
    private TextView body;
    private TextView footer;
    private TextView title;
    private TextView subtitle;
    private ScrollView scroll;
    private FrameLayout pageHost;
    private android.net.Uri uri;
    private String name = "";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = new Prefs(this);
        setContentView(buildLayout());
        String extra = getIntent().getStringExtra(EXTRA_URI);
        if (extra == null) {
            finish();
            return;
        }
        uri = android.net.Uri.parse(extra);
        String extraName = getIntent().getStringExtra(EXTRA_NAME);
        name = extraName == null ? "" : extraName;
        load();
    }

    private View buildLayout() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(C_BG);

        // шапка
        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.HORIZONTAL);
        bar.setBackgroundColor(C_PANEL);
        int pad = dp(10);
        bar.setPadding(pad, pad, pad, pad);
        bar.setGravity(android.view.Gravity.CENTER_VERTICAL);

        Button back = smallButton("Библиотека");
        back.setOnClickListener(v -> finish());
        bar.addView(back);

        LinearLayout titles = new LinearLayout(this);
        titles.setOrientation(LinearLayout.VERTICAL);
        titles.setPadding(dp(12), 0, dp(8), 0);
        title = new TextView(this);
        title.setTextColor(C_TEXT);
        title.setTextSize(15);
        title.setMaxLines(1);
        title.setEllipsize(android.text.TextUtils.TruncateAt.END);
        titles.addView(title);
        subtitle = new TextView(this);
        subtitle.setTextColor(C_DIM);
        subtitle.setTextSize(11);
        subtitle.setMaxLines(1);
        titles.addView(subtitle);
        bar.addView(titles, new LinearLayout.LayoutParams(0,
                LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        root.addView(bar, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));

        // текст
        scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        pageHost = new FrameLayout(this);
        int hp = dp(20);
        pageHost.setPadding(hp, dp(14), hp, dp(10));
        body = new TextView(this);
        body.setTextColor(C_TEXT);
        body.setTextSize(prefs.font());
        body.setLineSpacing(dp(6), 1f);
        pageHost.addView(body, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT));
        scroll.addView(pageHost);
        root.addView(scroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        // низ: стрелки и номер страницы
        LinearLayout bottom = new LinearLayout(this);
        bottom.setOrientation(LinearLayout.HORIZONTAL);
        bottom.setBackgroundColor(C_PANEL);
        bottom.setPadding(pad, dp(6), pad, dp(6));
        bottom.setGravity(android.view.Gravity.CENTER_VERTICAL);

        Button prev = smallButton("< Назад");
        prev.setOnClickListener(v -> turn(-1));
        bottom.addView(prev);

        footer = new TextView(this);
        footer.setTextColor(C_DIM);
        footer.setTextSize(11);
        footer.setGravity(android.view.Gravity.CENTER);
        bottom.addView(footer, new LinearLayout.LayoutParams(0,
                LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        Button next = smallButton("Далее >");
        next.setOnClickListener(v -> turn(+1));
        bottom.addView(next);

        root.addView(bottom, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));

        // Свайп по области текста листает страницы. Слушатель ставим только на
        // саму страницу: на корне он перехватывал бы нажатия по кнопкам шапки
        // и низа, и они переставали работать.
        final GestureDetector detector = new GestureDetector(this,
                new GestureDetector.SimpleOnGestureListener() {
                    @Override
                    public boolean onFling(MotionEvent e1, MotionEvent e2, float vx, float vy) {
                        if (e1 == null || e2 == null) {
                            return false;
                        }
                        float dx = e2.getX() - e1.getX();
                        float dy = e2.getY() - e1.getY();
                        if (Math.abs(dx) > Math.abs(dy) && Math.abs(dx) > dp(40)) {
                            turn(dx < 0 ? +1 : -1);
                            return true;
                        }
                        return false;
                    }
                });
        pageHost.setOnTouchListener((v, event) -> detector.onTouchEvent(event));
        pageHost.setOnClickListener(v -> turn(+1));

        return root;
    }

    private void load() {
        Fb2.Meta meta = new Fb2.Meta();
        try {
            text = Fb2.load(this, uri, meta);
        } catch (Exception e) {
            text = "";
        }
        title.setText(meta.title.isEmpty() ? name : meta.title);
        StringBuilder authors = new StringBuilder();
        for (String a : meta.authors) {
            if (authors.length() > 0) {
                authors.append(", ");
            }
            authors.append(a);
        }
        subtitle.setText(authors.length() > 0 ? authors.toString() : "Неизвестный автор");
        try {
            docId = DocId.fromBytes(DocTree.readAll(this, uri), name);
        } catch (Exception e) {
            docId = DocId.shortKey(uri.toString());
        }
        prefs.setLastBook(docId);

        // серверный прогресс важнее локального, если он новее
        page = prefs.lastPage(docId);
        relayout();
        pullProgress();
    }

    private void relayout() {
        // Сначала кладём весь текст, чтобы TextView получил реальные размеры:
        // пустой TextView имеет нулевую высоту, и пагинация считала по одной
        // строке на страницу.
        body.setText(text);
        body.post(() -> {
            int width = body.getWidth();
            // Высота самой TextView равна высоте всего текста — для пагинации
            // нужна высота видимой области, иначе вся книга влезает на одну
            // «страницу».
            int height = scroll.getHeight() - pageHost.getPaddingTop()
                    - pageHost.getPaddingBottom();
            if (width <= 0 || height <= 0) {
                android.graphics.Point size = new android.graphics.Point();
                getWindowManager().getDefaultDisplay().getSize(size);
                if (width <= 0) {
                    width = size.x - dp(40);
                }
                if (height <= 0) {
                    height = size.y - dp(190);
                }
            }
            Paint paint = body.getPaint();
            pages = Pagination.build(text, paint, width, height);
            int target = Math.min(Math.max(0, page), Math.max(0, pages.count() - 1));
            page = target;
            show();
        });
    }

    private void show() {
        if (pages == null || pages.count() == 0) {
            body.setText("Не удалось прочитать книгу");
            footer.setText("");
            return;
        }
        body.setText(pages.page(page));
        footer.setText((page + 1) + " / " + pages.count());
        prefs.setLastPage(docId, page);
    }

    private void turn(int delta) {
        if (pages == null) {
            return;
        }
        int next = page + delta;
        if (next < 0 || next >= pages.count()) {
            if (next < 0) {
                Toast.makeText(this, "Начало книги", Toast.LENGTH_SHORT).show();
            }
            return;
        }
        page = next;
        show();
        pushProgress();
    }

    private void pushProgress() {
        if (!prefs.syncConfigured()) {
            return;
        }
        final double percent = pages.count() > 1
                ? (double) page / (double) (pages.count() - 1) : 0.0;
        final int pageNo = page;
        new Thread(() -> {
            try {
                Sync.push(prefs, docId, percent, pageNo, "android");
            } catch (Exception ignored) {
                // синхронизация фоновая: сбой не мешает чтению
            }
        }).start();
    }

    /**
     * Забирает прогресс с сервера. Если там читали дальше, открываем ту же
     * страницу — так книга продолжается с ридера или с ПК.
     */
    private void pullProgress() {
        if (!prefs.syncConfigured()) {
            return;
        }
        new Thread(() -> {
            try {
                final Sync.Progress remote = Sync.pull(prefs, docId);
                if (remote == null || pages == null || pages.count() <= 1) {
                    return;
                }
                int target = (int) Math.round(remote.percentage * (pages.count() - 1));
                if (target <= page || target >= pages.count()) {
                    return;
                }
                runOnUiThread(() -> {
                    page = target;
                    show();
                });
            } catch (Exception ignored) {
                // без сети остаётся локальная позиция
            }
        }).start();
    }

    @Override
    protected void onPause() {
        super.onPause();
        if (pages != null) {
            prefs.setLastPage(docId, page);
            pushProgress();
        }
    }

    private Button smallButton(String label) {
        Button b = new Button(this);
        b.setText(label);
        b.setTextSize(12);
        b.setTextColor(C_TEXT);
        b.setAllCaps(false);
        GradientDrawable d = new GradientDrawable();
        d.setColor(0xFF34383E);
        d.setCornerRadius(dp(8));
        b.setBackground(d);
        b.setPadding(dp(12), dp(4), dp(12), dp(4));
        b.setMinHeight(0);
        b.setMinimumHeight(0);
        b.setMinimumWidth(0);
        return b;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
