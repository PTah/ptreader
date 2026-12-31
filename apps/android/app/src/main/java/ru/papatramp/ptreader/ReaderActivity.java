package ru.papatramp.ptreader;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Build;
import android.text.Layout;
import android.text.TextPaint;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.View;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Экран чтения: текст вёрстан по размеру экрана, листание свайпом и кнопками.
 */
public class ReaderActivity extends Activity {

    static final String EXTRA_URI = "uri";
    static final String EXTRA_NAME = "name";

    private static final int C_BG = Theme.BG;
    private static final int C_PANEL = Theme.PANEL;
    private static final int C_TEXT = Theme.TEXT;
    private static final int C_DIM = Theme.DIM;
    private static final int LONG_PRESS_PAGES = 10;
    private static final float PINCH_STEP = 1.08f;
    private static final int REQ_READ_STORAGE = 41;

    private Prefs prefs;
    private String docId = "";
    private String text = "";
    private Pagination pages;
    private int page;
    private boolean finished;
    private TextView body;
    private TextView footer;
    private TextView title;
    private TextView subtitle;
    private TextView lightHint;
    private ScrollView scroll;
    private FrameLayout pageHost;
    private LinearLayout headerBar;
    private LinearLayout titles;
    private LinearLayout bottomBar;
    private Button headerBack;
    private Button prevButton;
    private Button nextButton;
    private RadialMenu menu;
    private android.net.Uri uri;
    private String name = "";
    private float downX;
    private float downY;
    private boolean pinchActive;
    private boolean gestureHandled;
    private boolean lightGesture;
    private float lightAnchorY;
    private float pinchScale = 1f;
    private boolean pinchRelayout;
    private int lockedAnchor = -1;
    private int restoreOffset = -1;
    private double pendingPercent = -1;
    private boolean placeReady;
    private boolean userMoved;
    private ScaleGestureDetector scaleDetector;
    private int layoutGen;
    private int appliedFont = -1;
    private int appliedFace = -1;
    private int holdDirection;
    private boolean holdRepeating;
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final Runnable holdStart = new Runnable() {
        @Override
        public void run() {
            holdRepeating = true;
            jump(holdDirection * LONG_PRESS_PAGES);
            ui.postDelayed(holdRepeat, 380);
        }
    };
    private final Runnable holdRepeat = new Runnable() {
        @Override
        public void run() {
            if (!holdRepeating) {
                return;
            }
            jump(holdDirection * LONG_PRESS_PAGES);
            ui.postDelayed(this, 380);
        }
    };
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final Runnable restoreFooter = new Runnable() {
        @Override
        public void run() {
            if (lightHint != null) {
                lightHint.setVisibility(View.GONE);
            }
            showFooter();
        }
    };
    private final Runnable pushLater = new Runnable() {
        @Override
        public void run() {
            pushProgress();
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = new Prefs(this);
        Theme.applyLight(this);
        setContentView(buildLayout());
        applyChrome(false);
        if (!openFromIntent(getIntent())) {
            return;
        }
        load();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        savePlace();
        if (!openFromIntent(intent)) {
            return;
        }
        page = 0;
        pages = null;
        text = "";
        restoreOffset = -1;
        load();
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode != REQ_READ_STORAGE) {
            return;
        }
        if (grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED
                && openFromIntent(getIntent())) {
            load();
            return;
        }
        Toast.makeText(this, "Нет доступа к файлу книги", Toast.LENGTH_LONG).show();
        finish();
    }

    /** Своя библиотека передаёт extra uri; Кон-Тики и файлы — ACTION_VIEW. */
    private boolean openFromIntent(Intent intent) {
        if (intent == null) {
            finish();
            return false;
        }
        String extra = intent.getStringExtra(EXTRA_URI);
        if (extra != null) {
            uri = android.net.Uri.parse(extra);
            String extraName = intent.getStringExtra(EXTRA_NAME);
            name = extraName == null ? "" : extraName;
            return true;
        }
        try {
            IncomingBook incoming = IncomingBook.fromIntent(this, intent);
            if (incoming == null) {
                finish();
                return false;
            }
            uri = incoming.uri;
            name = incoming.name;
            return true;
        } catch (Exception e) {
            if (needsStoragePermission(intent)) {
                requestPermissions(new String[]{Manifest.permission.READ_EXTERNAL_STORAGE},
                        REQ_READ_STORAGE);
                return false;
            }
            Toast.makeText(this, "Не удалось открыть книгу", Toast.LENGTH_LONG).show();
            finish();
            return false;
        }
    }

    private boolean needsStoragePermission(Intent intent) {
        if (Build.VERSION.SDK_INT < 23 || Build.VERSION.SDK_INT > 32) {
            return false;
        }
        if (checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED) {
            return false;
        }
        android.net.Uri data = intent == null ? null : intent.getData();
        return data != null && "file".equals(data.getScheme());
    }

    private void savePlace() {
        if (pages == null || prefs == null) {
            return;
        }
        prefs.setLastPage(docId, page);
        if (uri != null) {
            prefs.setLastPageUri(uri.toString(), page);
            prefs.setLastBookUri(uri.toString());
        }
        int known = prefs.progressPct(docId, uri == null ? "" : uri.toString());
        if (page > 0 || known <= 0 || userMoved) {
            prefs.setProgressPct(docId, uri == null ? "" : uri.toString(), Prefs.percentOf(currentPercent()));
        }
    }

    private double currentPercent() {
        if (pages == null || pages.count() <= 1 || page >= pages.count() - 1) {
            return pages != null && pages.count() > 0 && page >= pages.count() - 1 ? 1.0 : 0.0;
        }
        return (double) page / (double) (pages.count() - 1);
    }

    private View buildLayout() {
        FrameLayout shell = new FrameLayout(this);
        shell.setBackgroundColor(C_BG);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(C_BG);

        headerBar = new LinearLayout(this);
        headerBar.setOrientation(LinearLayout.HORIZONTAL);
        headerBar.setBackgroundColor(C_PANEL);
        int pad = dp(10);
        headerBar.setPadding(pad, pad, pad, pad);
        headerBar.setGravity(android.view.Gravity.CENTER_VERTICAL);

        headerBack = smallButton("Библиотека");
        headerBack.setOnClickListener(v -> finish());
        headerBar.addView(headerBack);

        titles = new LinearLayout(this);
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
        headerBar.addView(titles, new LinearLayout.LayoutParams(0,
                LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        root.addView(headerBar, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));

        scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        BooxEink.prepareScroll(scroll, C_BG);
        pageHost = new FrameLayout(this);
        pageHost.setBackgroundColor(C_BG);
        int hp = dp(20);
        pageHost.setPadding(hp, dp(14), hp, dp(10));
        body = new TextView(this);
        body.setTextColor(C_TEXT);
        applyReadingFont();
        body.setLineSpacing(dp(6), 1f);
        body.setIncludeFontPadding(false);
        if (Build.VERSION.SDK_INT >= 23) {
            body.setBreakStrategy(Layout.BREAK_STRATEGY_SIMPLE);
            body.setHyphenationFrequency(Layout.HYPHENATION_FREQUENCY_NONE);
        }
        body.setText("Загрузка…");
        pageHost.addView(body, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.WRAP_CONTENT));
        scroll.addView(pageHost);
        root.addView(scroll, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));

        bottomBar = new LinearLayout(this);
        bottomBar.setOrientation(LinearLayout.HORIZONTAL);
        bottomBar.setBackgroundColor(C_PANEL);
        bottomBar.setPadding(pad, dp(6), pad, dp(6));
        bottomBar.setGravity(android.view.Gravity.CENTER_VERTICAL);

        prevButton = smallButton("< Назад");
        styleNavButton(prevButton);
        bindHold(prevButton, -1);
        bottomBar.addView(prevButton);

        footer = new TextView(this);
        footer.setTextColor(C_DIM);
        footer.setTextSize(14);
        footer.setGravity(android.view.Gravity.CENTER);
        bottomBar.addView(footer, new LinearLayout.LayoutParams(0,
                LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        nextButton = smallButton("Далее >");
        styleNavButton(nextButton);
        bindHold(nextButton, +1);
        bottomBar.addView(nextButton);

        root.addView(bottomBar, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));

        shell.addView(root, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));

        lightHint = new TextView(this);
        lightHint.setTextColor(C_TEXT);
        lightHint.setTextSize(16);
        lightHint.setGravity(android.view.Gravity.CENTER);
        lightHint.setBackgroundColor(C_PANEL);
        lightHint.setPadding(dp(16), dp(10), dp(16), dp(10));
        lightHint.setVisibility(View.GONE);
        FrameLayout.LayoutParams hintLp = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                android.view.Gravity.CENTER_HORIZONTAL | android.view.Gravity.BOTTOM);
        hintLp.bottomMargin = dp(28);
        shell.addView(lightHint, hintLp);

        menu = new RadialMenu(this, new RadialMenu.Host() {
            @Override
            public boolean isOn(int item) {
                return chromeOn(item);
            }

            @Override
            public void onItem(int item) {
                onMenuItem(item);
            }

            @Override
            public void onDismiss() {
                hideMenu();
            }
        });
        menu.setVisibility(View.GONE);
        shell.addView(menu, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));

        scaleDetector = new ScaleGestureDetector(this,
                new ScaleGestureDetector.SimpleOnScaleGestureListener() {
                    @Override
                    public boolean onScaleBegin(ScaleGestureDetector detector) {
                        pinchActive = true;
                        pinchScale = 1f;
                        return true;
                    }

                    @Override
                    public boolean onScale(ScaleGestureDetector detector) {
                        pinchScale *= detector.getScaleFactor();
                        while (pinchScale >= PINCH_STEP) {
                            stepFont(+1);
                            pinchScale /= PINCH_STEP;
                        }
                        while (pinchScale <= 1f / PINCH_STEP) {
                            stepFont(-1);
                            pinchScale *= PINCH_STEP;
                        }
                        return true;
                    }

                    @Override
                    public void onScaleEnd(ScaleGestureDetector detector) {
                        finishPinch();
                    }
                });
        return shell;
    }

    /**
     * Жесты чтения ловим на всём окне: край экрана иначе часто не доходит
     * до страницы, а вертикальный свайп перехватывает ScrollView.
     */
    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (menu != null && menu.getVisibility() == View.VISIBLE) {
            return super.dispatchTouchEvent(event);
        }
        if (scroll != null && pages != null && inPageArea(event)) {
            handlePageTouch(event);
            return true;
        }
        return super.dispatchTouchEvent(event);
    }

    private boolean inPageArea(MotionEvent event) {
        int[] loc = new int[2];
        scroll.getLocationOnScreen(loc);
        float y = event.getRawY();
        return y >= loc[1] && y <= loc[1] + scroll.getHeight();
    }

    private boolean handlePageTouch(MotionEvent event) {
        scaleDetector.onTouchEvent(event);
        int action = event.getActionMasked();
        if (event.getPointerCount() > 1 || pinchActive) {
            if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
                pinchActive = false;
                finishPinch();
            }
            return true;
        }
        if (action == MotionEvent.ACTION_DOWN) {
            downX = event.getRawX();
            downY = event.getRawY();
            lightAnchorY = downY;
            gestureHandled = false;
            lightGesture = false;
            return true;
        }
        if (action == MotionEvent.ACTION_MOVE) {
            float dx = event.getRawX() - downX;
            float dy = event.getRawY() - downY;
            if (!lightGesture && Math.abs(dy) >= 24 && Math.abs(dy) >= Math.abs(dx)
                    && inSideBand(downX)) {
                lightGesture = true;
                gestureHandled = true;
            }
            if (lightGesture) {
                applyLightDrag(event.getRawY());
            }
            return true;
        }
        if (action != MotionEvent.ACTION_UP) {
            return true;
        }
        if (lightGesture) {
            applyLightDrag(event.getRawY());
            return true;
        }
        float dx = event.getRawX() - downX;
        float dy = event.getRawY() - downY;
        if (Math.abs(dx) > Math.abs(dy) && Math.abs(dx) > dp(40)) {
            turn(dx < 0 ? +1 : -1);
            return true;
        }
        if (Math.abs(dx) < dp(16) && Math.abs(dy) < dp(16)) {
            float x = downX - screenLeft();
            float width = screenWidth();
            if (x < width / 3f) {
                turn(-1);
            } else if (x > width * 2f / 3f) {
                turn(+1);
            } else {
                showMenu();
            }
        }
        return true;
    }

    private void changeFont(int delta) {
        stepFont(delta);
        finishPinch();
    }

    /** Шаг шрифта без пересборки страниц: во время щипка текст меняется сразу. */
    private void stepFont(int delta) {
        int before = prefs.font();
        prefs.setFont(before + delta);
        int now = prefs.font();
        if (now == before || body == null) {
            return;
        }
        if (lockedAnchor < 0) {
            lockedAnchor = currentReadingOffset();
        }
        body.setTextSize(now);
        appliedFont = now;
        showLightHint("Шрифт " + now);
        pinchRelayout = true;
        relayout();
    }

    private void applyReadingFont() {
        if (body == null) {
            return;
        }
        body.setTypeface(Fonts.typeface(prefs.fontFace()));
        body.setTextSize(prefs.font());
        appliedFont = prefs.font();
        appliedFace = prefs.fontFace();
    }

    private void finishPinch() {
        if (!pinchRelayout && lockedAnchor < 0) {
            return;
        }
        pinchRelayout = false;
        relayout();
    }

    private void load() {
        final android.net.Uri bookUri = uri;
        final String bookName = name;
        worker.execute(() -> {
            Fb2.Meta meta = new Fb2.Meta();
            String loaded = "";
            String id;
            try {
                loaded = Books.load(ReaderActivity.this, bookUri, bookName, meta);
            } catch (Exception e) {
                loaded = "";
            }
            try {
                id = DocId.fromBytes(DocTree.readAll(ReaderActivity.this, bookUri), bookName);
            } catch (Exception e) {
                id = DocId.shortKey(bookUri.toString());
            }
            final String bodyText = loaded;
            final String loadedId = id;
            final Fb2.Meta loadedMeta = meta;
            ui.post(() -> {
                if (isFinishing()) {
                    return;
                }
                text = bodyText;
                if (text == null || text.isEmpty()) {
                    Toast.makeText(ReaderActivity.this, "Не удалось прочитать книгу",
                            Toast.LENGTH_LONG).show();
                }
                docId = loadedId;
                title.setText(loadedMeta.title.isEmpty() ? bookName : loadedMeta.title);
                StringBuilder authors = new StringBuilder();
                for (String a : loadedMeta.authors) {
                    if (authors.length() > 0) {
                        authors.append(", ");
                    }
                    authors.append(a);
                }
                subtitle.setText(authors.length() > 0 ? authors.toString() : "Неизвестный автор");
                prefs.rememberLastBook(docId, bookUri.toString());
                finished = prefs.finished(docId);
                page = prefs.lastPage(docId);
                if (page <= 0) {
                    page = prefs.lastPageUri(bookUri.toString());
                }
                restoreOffset = prefs.lastOffset(docId);
                if (restoreOffset < 0) {
                    restoreOffset = prefs.lastOffsetUri(bookUri.toString());
                }
                pendingPercent = -1;
                placeReady = false;
                int storedPct = prefs.progressPct(docId, bookUri.toString());
                if (storedPct <= 0) {
                    storedPct = prefs.progressPct(prefs.lastBook(), bookUri.toString());
                }
                if (page <= 0 && storedPct > 0) {
                    pendingPercent = storedPct / 100.0;
                }
                relayout();
                pullProgress();
            });
        });
    }

    private void relayout() {
        final int gen = ++layoutGen;
        final int anchor = currentReadingOffset();
        final int savedPage = page;
        if (scroll == null) {
            return;
        }
        // Сначала дождаться новой высоты после скрытия шапки или кнопок.
        scroll.post(() -> paginate(gen, anchor, savedPage, 0));
    }

    private int currentReadingOffset() {
        if (lockedAnchor >= 0) {
            return lockedAnchor;
        }
        if (pages != null && pages.count() > 0) {
            int index = Math.max(0, Math.min(page, pages.count() - 1));
            return pages.startOffset(index);
        }
        return restoreOffset;
    }

    private void paginate(int gen, int anchor, int savedPage, int attempt) {
        if (gen != layoutGen || isFinishing() || body == null || scroll == null) {
            return;
        }
        int width = body.getWidth() - body.getPaddingLeft() - body.getPaddingRight();
        int height = scroll.getHeight() - pageHost.getPaddingTop()
                - pageHost.getPaddingBottom();
        if ((width <= 0 || height < dp(48)) && attempt < 6) {
            scroll.post(() -> paginate(gen, anchor, savedPage, attempt + 1));
            return;
        }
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
        final int pageWidth = width;
        final int pageHeight = height;
        final String snapshot = text;
        final TextPaint paint = new TextPaint(body.getPaint());
        final float spacingAdd = dp(6);
        worker.execute(() -> {
            final Pagination built = Pagination.build(
                    snapshot, paint, pageWidth, pageHeight, spacingAdd, 1f);
            ui.post(() -> {
                if (gen != layoutGen || isFinishing()) {
                    return;
                }
                pages = built;
                if (anchor >= 0) {
                    page = built.pageForOffset(anchor);
                } else {
                    page = savedPage;
                }
                page = Math.min(Math.max(0, page), Math.max(0, pages.count() - 1));
                applyPendingPercent();
                placeReady = true;
                restoreOffset = -1;
                if (!pinchActive) {
                    lockedAnchor = -1;
                }
                show();
                if (scroll != null) {
                    scroll.scrollTo(0, 0);
                }
                BooxEink.quietRefresh(pageHost);
            });
        });
    }

    private void show() {
        if (pages == null || pages.count() == 0) {
            body.setText("Не удалось прочитать книгу");
            footer.setText("");
            return;
        }
        body.setText(pages.page(page));
        if (scroll != null) {
            scroll.scrollTo(0, 0);
        }
        showFooter();
        prefs.setLastPage(docId, page);
        int offset = pages.startOffset(page);
        prefs.setLastOffset(docId, offset);
        if (uri != null) {
            prefs.setLastPageUri(uri.toString(), page);
            prefs.setLastOffsetUri(uri.toString(), offset);
        }
        if (page >= pages.count() - 1) {
            finished = true;
            prefs.setFinished(docId, true);
            pushProgress();
        }
    }

    private void markFinished() {
        if (pages == null || pages.count() == 0) {
            return;
        }
        page = pages.count() - 1;
        finished = true;
        prefs.setFinished(docId, true);
        show();
        Toast.makeText(this, "Книга отмечена прочитанной", Toast.LENGTH_SHORT).show();
    }

    private void bindHold(final Button button, final int direction) {
        button.setOnTouchListener((v, event) -> {
            switch (event.getActionMasked()) {
            case android.view.MotionEvent.ACTION_DOWN:
                stopHold();
                holdDirection = direction;
                holdRepeating = false;
                button.setPressed(true);
                ui.postDelayed(holdStart, 420);
                return true;
            case android.view.MotionEvent.ACTION_UP:
            case android.view.MotionEvent.ACTION_CANCEL:
                boolean repeated = holdRepeating;
                stopHold();
                button.setPressed(false);
                if (!repeated && event.getActionMasked() == android.view.MotionEvent.ACTION_UP) {
                    turn(direction);
                }
                return true;
            default:
                return true;
            }
        });
    }

    private void stopHold() {
        holdRepeating = false;
        ui.removeCallbacks(holdStart);
        ui.removeCallbacks(holdRepeat);
    }

    private void showFooter() {
        if (pages == null || pages.count() == 0 || footer == null) {
            return;
        }
        if (!prefs.chromePages()) {
            footer.setText("");
            return;
        }
        footer.setText((page + 1) + " / " + pages.count());
    }

    private void turn(int delta) {
        jump(delta);
    }

    private void jump(int delta) {
        if (pages == null || pages.count() == 0) {
            return;
        }
        int next = page + delta;
        if (next < 0) {
            next = 0;
            if (page == 0) {
                Toast.makeText(this, "Начало книги", Toast.LENGTH_SHORT).show();
                return;
            }
        } else if (next >= pages.count()) {
            next = pages.count() - 1;
            if (page == next) {
                return;
            }
        }
        if (next == page) {
            return;
        }
        userMoved = true;
        page = next;
        show();
        BooxEink.afterPageTurn(pageHost);
        ui.removeCallbacks(pushLater);
        ui.postDelayed(pushLater, 1200);
    }

    private boolean inSideBand(float startX) {
        int width = screenWidth();
        int band = width * 18 / 100;
        float x = startX - screenLeft();
        return x <= band || x >= width - band;
    }

    /**
     * Правая полоса: вверх/вниз — яркость. Левая полоса: вверх/вниз — теплота.
     * Пока палец едет вдоль края, значение меняется на каждый шаг движения.
     */
    private void applyLightDrag(float currentY) {
        int stepPx = Math.max(28, dp(16));
        float delta = currentY - lightAnchorY;
        int steps = (int) (delta / stepPx);
        if (steps == 0) {
            return;
        }
        lightAnchorY += steps * stepPx;
        int direction = steps > 0 ? -1 : +1;
        int count = Math.abs(steps);
        int width = screenWidth();
        int band = width * 18 / 100;
        float x = downX - screenLeft();
        boolean brightness = x >= width - band;
        int value = 0;
        for (int i = 0; i < count; i++) {
            value = brightness
                    ? BooxEink.adjustBrightness(this, direction)
                    : BooxEink.adjustWarmth(this, direction);
            if (!BooxEink.lastError().isEmpty()) {
                break;
            }
        }
        String error = BooxEink.lastError();
        showLightHint(error.isEmpty()
                ? (brightness ? "Яркость " : "Теплота ") + value
                : error);
    }

    private void showLightHint(String textHint) {
        if (lightHint == null) {
            return;
        }
        lightHint.setText(textHint);
        lightHint.setVisibility(View.VISIBLE);
        ui.removeCallbacks(restoreFooter);
        ui.postDelayed(restoreFooter, 1400);
    }

    private boolean chromeOn(int item) {
        switch (item) {
        case RadialMenu.SYSTEM:
            return prefs.chromeSystem();
        case RadialMenu.PAGES:
            return prefs.chromePages();
        case RadialMenu.NAV:
            return prefs.chromeNav();
        case RadialMenu.LIB:
            return prefs.chromeLib();
        case RadialMenu.TITLE:
            return prefs.chromeTitle();
        case RadialMenu.AUTHOR:
            return prefs.chromeAuthor();
        case RadialMenu.DONE:
            return finished;
        default:
            return true;
        }
    }

    private void onMenuItem(int item) {
        if (item == RadialMenu.EXIT) {
            hideMenu();
            finish();
            return;
        }
        if (item == RadialMenu.DONE) {
            hideMenu();
            markFinished();
            return;
        }
        switch (item) {
        case RadialMenu.SYSTEM:
            prefs.setChromeSystem(!prefs.chromeSystem());
            break;
        case RadialMenu.PAGES:
            prefs.setChromePages(!prefs.chromePages());
            break;
        case RadialMenu.NAV:
            prefs.setChromeNav(!prefs.chromeNav());
            break;
        case RadialMenu.LIB:
            prefs.setChromeLib(!prefs.chromeLib());
            break;
        case RadialMenu.TITLE:
            prefs.setChromeTitle(!prefs.chromeTitle());
            break;
        case RadialMenu.AUTHOR:
            prefs.setChromeAuthor(!prefs.chromeAuthor());
            break;
        default:
            return;
        }
        applyChrome(true);
        if (menu != null) {
            menu.refresh();
        }
    }

    private void applyChrome(boolean relayoutPages) {
        if (headerBar == null) {
            return;
        }
        headerBack.setVisibility(prefs.chromeLib() ? View.VISIBLE : View.GONE);
        title.setVisibility(prefs.chromeTitle() ? View.VISIBLE : View.GONE);
        subtitle.setVisibility(prefs.chromeAuthor() ? View.VISIBLE : View.GONE);
        boolean showTitles = prefs.chromeTitle() || prefs.chromeAuthor();
        titles.setVisibility(showTitles ? View.VISIBLE : View.GONE);
        boolean showHeader = prefs.chromeLib() || showTitles;
        headerBar.setVisibility(showHeader ? View.VISIBLE : View.GONE);
        int titleGravity = prefs.chromeLib()
                ? android.view.Gravity.START
                : android.view.Gravity.CENTER_HORIZONTAL;
        titles.setGravity(titleGravity);
        title.setGravity(titleGravity);
        subtitle.setGravity(titleGravity);

        prevButton.setVisibility(prefs.chromeNav() ? View.VISIBLE : View.GONE);
        nextButton.setVisibility(prefs.chromeNav() ? View.VISIBLE : View.GONE);
        footer.setVisibility(prefs.chromePages() ? View.VISIBLE : View.GONE);
        boolean showBottom = prefs.chromeNav() || prefs.chromePages();
        bottomBar.setVisibility(showBottom ? View.VISIBLE : View.GONE);
        showFooter();
        applySystemUi();
        if (relayoutPages && text != null && !text.isEmpty()) {
            relayout();
        }
    }

    private void applySystemUi() {
        View decor = getWindow() != null ? getWindow().getDecorView() : null;
        if (decor == null) {
            return;
        }
        int flags = decor.getSystemUiVisibility();
        flags |= View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
        flags |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
        if (prefs.chromeSystem()) {
            flags &= ~View.SYSTEM_UI_FLAG_HIDE_NAVIGATION;
            flags &= ~View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY;
            flags &= ~View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;
        } else {
            flags |= View.SYSTEM_UI_FLAG_LAYOUT_STABLE;
            flags |= View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;
            flags |= View.SYSTEM_UI_FLAG_HIDE_NAVIGATION;
            flags |= View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY;
        }
        decor.setSystemUiVisibility(flags);
    }

    private void showMenu() {
        if (menu == null) {
            return;
        }
        menu.refresh();
        menu.setVisibility(View.VISIBLE);
        BooxEink.quietRefresh(menu);
    }

    private void hideMenu() {
        if (menu == null || menu.getVisibility() != View.VISIBLE) {
            return;
        }
        menu.setVisibility(View.GONE);
        if (pageHost != null) {
            BooxEink.quietRefresh(pageHost);
        }
    }

    @Override
    public void onBackPressed() {
        if (menu != null && menu.getVisibility() == View.VISIBLE) {
            hideMenu();
            return;
        }
        super.onBackPressed();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applySystemUi();
        }
    }

    private int screenWidth() {
        View decor = getWindow() != null ? getWindow().getDecorView() : null;
        if (decor != null && decor.getWidth() > 0) {
            return decor.getWidth();
        }
        return getResources().getDisplayMetrics().widthPixels;
    }

    private int screenLeft() {
        View decor = getWindow() != null ? getWindow().getDecorView() : null;
        if (decor == null) {
            return 0;
        }
        int[] loc = new int[2];
        decor.getLocationOnScreen(loc);
        return loc[0];
    }

    private void pushProgress() {
        if (!prefs.syncConfigured() || pages == null) {
            return;
        }
        final double percent = currentPercent();
        final int pageNo = page;
        final String id = docId;
        final boolean done = finished || percent >= 0.99;
        worker.execute(() -> {
            try {
                Sync.push(prefs, id, percent, pageNo, "android", done);
            } catch (Exception ignored) {
                // синхронизация фоновая: сбой не мешает чтению
            }
        });
    }

    private void applyPendingPercent() {
        if (pendingPercent < 0 || pages == null || pages.count() <= 1) {
            return;
        }
        int target = (int) Math.round(pendingPercent * (pages.count() - 1));
        pendingPercent = -1;
        if (target <= page || target >= pages.count()) {
            return;
        }
        page = target;
    }

    private void pullProgress() {
        if (!prefs.syncConfigured()) {
            return;
        }
        final String id = docId;
        worker.execute(() -> {
            try {
                final Sync.Progress remote = Sync.pull(prefs, id);
                if (remote == null) {
                    return;
                }
                ui.post(() -> {
                    prefs.setProgressPct(id, uri == null ? "" : uri.toString(),
                            Prefs.percentOf(remote.percentage), remote.updatedAt);
                    if (remote.finished) {
                        finished = true;
                        prefs.setFinished(id, true);
                    }
                    if (remote.percentage <= 0) {
                        return;
                    }
                    pendingPercent = remote.percentage;
                    if (pages == null || pages.count() <= 1) {
                        return;
                    }
                    applyPendingPercent();
                    show();
                });
            } catch (Exception ignored) {
                // без сети остаётся локальная позиция
            }
        });
    }

    @Override
    protected void onResume() {
        super.onResume();
        Theme.applyLight(this);
        applySystemUi();
        if (body != null && (prefs.font() != appliedFont || prefs.fontFace() != appliedFace)) {
            applyReadingFont();
            if (pages != null) {
                relayout();
            }
        }
        if (pageHost != null && pages != null) {
            BooxEink.quietRefresh(pageHost);
        }
    }

    @Override
    protected void onPause() {
        super.onPause();
        ui.removeCallbacks(pushLater);
        stopHold();
        if (pages != null && placeReady) {
            savePlace();
            // Не затираем серверные 9% нулём, если позиция ещё не успела восстановиться.
            int known = prefs.progressPct(docId, uri == null ? "" : uri.toString());
            if (page > 0 || known <= 0 || userMoved) {
                pushProgress();
            }
        }
    }

    @Override
    protected void onDestroy() {
        ui.removeCallbacks(restoreFooter);
        ui.removeCallbacks(pushLater);
        stopHold();
        worker.shutdownNow();
        super.onDestroy();
    }

    private Button smallButton(String label) {
        Button b = new Button(this);
        b.setText(label);
        b.setTextSize(12);
        b.setTextColor(C_TEXT);
        b.setAllCaps(false);
        GradientDrawable d = new GradientDrawable();
        d.setColor(Theme.PANEL_HI);
        d.setCornerRadius(dp(8));
        b.setBackground(d);
        b.setPadding(dp(12), dp(4), dp(12), dp(4));
        b.setMinHeight(0);
        b.setMinimumHeight(0);
        b.setMinimumWidth(0);
        return b;
    }

    private void styleNavButton(Button button) {
        button.setTextSize(15);
        button.setPadding(dp(16), dp(10), dp(16), dp(10));
        button.setMinHeight(dp(44));
        button.setMinimumHeight(dp(44));
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
