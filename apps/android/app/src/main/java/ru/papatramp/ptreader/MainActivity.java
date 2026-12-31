package ru.papatramp.ptreader;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import android.net.Uri;
import java.util.ArrayList;
import java.util.List;

/**
 * Главный экран: последняя открытая книга с обложкой, ниже — последние
 * добавленные. Тот же вид, что в Windows-версии.
 */
public class MainActivity extends Activity {

    private static final int C_BG = Theme.BG;
    private static final int C_PANEL = Theme.PANEL;
    private static final int C_PANEL_HI = Theme.PANEL_HI;
    private static final int C_TEXT = Theme.TEXT;
    private static final int C_DIM = Theme.DIM;
    private static final int C_ACCENT = Theme.ACCENT;

    private Prefs prefs;
    private LinearLayout content;
    private List<Library.Book> books = new ArrayList<>();
    private String folderError;
    private boolean resumedOnce;
    private boolean syncingLibrary;
    private boolean skipLibrarySync;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = new Prefs(this);
        Theme.applyLight(this);
        setContentView(buildRoot());
        rescan();
    }

    @Override
    protected void onResume() {
        super.onResume();
        // Пересборка списка после возврата с других экранов — но не при первом
        // показе: onCreate уже всё построил, а повторный rescan() заменил бы
        // view вместе с обработчиками прямо во время касания.
        if (prefs != null && resumedOnce) {
            rescan();
        }
        resumedOnce = true;
    }

    /**
     * Быстрый выбор папки без системного диалога: если в Download/Books лежат
     * книги, забираем доступ у системного провайдера. Обычный путь — диалог в
     * настройках; эта кнопка экономит несколько шагов и помогает, когда диалог
     * недоступен (например, на телевизоре или в автоматизированном тесте).
     */
    private void quickPickFolder() {
        String[] candidates = {"primary:Books", "primary:Download/Books"};
        for (String docId : candidates) {
            android.net.Uri tree = DocumentsContract.buildTreeDocumentUri(
                    "com.android.externalstorage.documents", docId);
            try {
                getContentResolver().takePersistableUriPermission(tree,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (Exception e) {
                continue;
            }
            prefs.setFolder(tree.toString());
            rescan();
            Toast.makeText(this, "Папка выбрана", Toast.LENGTH_SHORT).show();
            return;
        }
        Toast.makeText(this, "Не удалось взять папку — выберите вручную в настройках",
                Toast.LENGTH_LONG).show();
    }

    private View buildRoot() {
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(C_BG);

        // Один ScrollView на весь главный экран: крупные обложки не обрезаются.
        // Вложенный ScrollView раньше перехватывал касания, поэтому он здесь один.
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(C_BG);
        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        int pad = dp(20);
        // Сверху отступ под статус-бар: без него кнопка в шапке оказывалась
        // под системной строкой, и касание туда не доходило.
        content.setPadding(pad, dp(48), pad, dp(24));
        scroll.addView(content, new ScrollView.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        root.addView(scroll, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        return root;
    }

    private void rescan() {
        String folder = prefs.folder();
        content.removeAllViews();

        Library.clearCache();
        books = Library.scan(this, folder);
        android.util.Log.i("ptreader", "scan books=" + books.size() + " folder=" + folder);
        if (folder.isEmpty() && books.isEmpty()) {
            folderError = "Папка с книгами не выбрана";
        } else if (books.isEmpty()) {
            folderError = "В папке нет файлов FB2, FB2.ZIP или EPUB";
        } else {
            folderError = null;
        }
        syncLibraryAsync();

        addHeader();
        addLastBookCard();
        addRecentStrip();

        if (folderError != null) {
            TextView hint = new TextView(this);
            hint.setText(folderError + "\nОткройте настройки и выберите папку.");
            hint.setTextColor(C_DIM);
            hint.setTextSize(14);
            hint.setPadding(0, dp(12), 0, 0);
            content.addView(hint);

            Button quick = pillButton("Взять папку Download/Books");
            quick.setOnClickListener(v -> {
                android.util.Log.i("ptreader", "quickPickFolder tapped");
                quickPickFolder();
            });
            LinearLayout.LayoutParams qlp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            qlp.topMargin = dp(10);
            content.addView(quick, qlp);
        }
    }

    private void addHeader() {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);

        LinearLayout titles = new LinearLayout(this);
        titles.setOrientation(LinearLayout.VERTICAL);
        titles.setPadding(0, 0, dp(8), 0);
        TextView title = new TextView(this);
        title.setText("Papa Tramp's Reader");
        title.setTextColor(C_TEXT);
        title.setTextSize(22);
        titles.addView(title);
        TextView sub = new TextView(this);
        sub.setText(appVersion());
        sub.setTextColor(C_ACCENT);
        sub.setTextSize(12);
        titles.addView(sub);
        // weight=1 отдаёт заголовку свободное место, но кнопка справа должна
        // оставаться кликабельной: без явной ширины она растягивалась под
        // текстом и клики уходили в заголовок.
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        row.addView(titles, tlp);

        Button library = pillButton("Библиотека");
            library.setOnClickListener(v ->
                    startActivity(new Intent(this, LibraryActivity.class)));
        LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        blp.leftMargin = dp(8);
        row.addView(library, blp);

        Button settings = pillButton("Настройки");
        settings.setMinWidth(dp(150));
        settings.setMinimumWidth(dp(150));
        settings.setOnClickListener(v -> {
            android.util.Log.i("ptreader", "open settings");
            startActivity(new Intent(this, SettingsActivity.class));
        });
        row.addView(settings);

        content.addView(row, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
    }

    private void addLastBookCard() {
        Library.Book last = Library.findByUri(books, prefs.lastBookUri());
        if (last == null) {
            last = Library.findByDocId(this, books, prefs.lastBook());
        }
        // Если книгу ещё не открывали, показываем самую свежую. Чужую книгу
        // вместо только что прочитанной больше не подставляем.
        if (last == null && prefs.lastBookUri().isEmpty() && prefs.lastBook().isEmpty()
                && !books.isEmpty()) {
            last = books.get(0);
        }

        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.HORIZONTAL);
        card.setBackground(rounded(C_PANEL, dp(16)));
        int pad = dp(14);
        card.setPadding(pad, pad, pad, pad);

        if (last == null) {
            TextView empty = new TextView(this);
            empty.setText("Откройте любую книгу — она появится здесь");
            empty.setTextColor(C_DIM);
            empty.setTextSize(14);
            empty.setGravity(Gravity.CENTER);
            empty.setPadding(0, dp(28), 0, dp(28));
            card.addView(empty, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            content.addView(card, cardParams());
            return;
        }

        final Library.Book book = last;
        card.setOnClickListener(v -> openBook(book));

        ImageView cover = new ImageView(this);
        Bitmap bitmap = Library.cover(book);
        int cw = dp(prefs.coverWidthDp() + 24);
        int chh = dp(prefs.coverHeightDp() + 36);
        if (bitmap != null) {
            cover.setImageBitmap(bitmap);
            cover.setScaleType(ImageView.ScaleType.CENTER_CROP);
            cover.setBackground(rounded(C_PANEL_HI, dp(8)));
        } else {
            cover.setBackground(rounded(C_PANEL_HI, dp(8)));
        }
        LinearLayout coverCol = new LinearLayout(this);
        coverCol.setOrientation(LinearLayout.VERTICAL);
        coverCol.setGravity(Gravity.CENTER_HORIZONTAL);
        coverCol.addView(cover, new LinearLayout.LayoutParams(cw, chh));

        String docId = prefs.lastBook();
        if (docId == null || docId.isEmpty() || !docId.startsWith("fnv1a-")) {
            docId = Library.docIdFor(this, book);
        }
        int pct = prefs.progressPct(docId, book.uri == null ? "" : book.uri.toString());
        TextView coverPct = new TextView(this);
        coverPct.setText(pct + "%");
        coverPct.setTextColor(C_ACCENT);
        coverPct.setTextSize(13);
        coverPct.setGravity(Gravity.CENTER);
        coverPct.setPadding(0, dp(6), 0, 0);
        coverCol.addView(coverPct, new LinearLayout.LayoutParams(cw, ViewGroup.LayoutParams.WRAP_CONTENT));
        card.addView(coverCol);

        LinearLayout info = new LinearLayout(this);
        info.setOrientation(LinearLayout.VERTICAL);
        info.setPadding(dp(16), dp(4), 0, 0);

        TextView name = new TextView(this);
        name.setText(book.title);
        name.setTextColor(C_TEXT);
        name.setTextSize(20);
        name.setMaxLines(3);
        info.addView(name);

        TextView authors = new TextView(this);
        authors.setText(book.authors);
        authors.setTextColor(C_DIM);
        authors.setTextSize(13);
        authors.setPadding(0, dp(4), 0, dp(12));
        info.addView(authors);

        ProgressBar bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(100);
        bar.setProgress(pct);
        bar.getProgressDrawable().setColorFilter(C_ACCENT,
                android.graphics.PorterDuff.Mode.SRC_IN);
        info.addView(bar, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(4)));

        TextView status = new TextView(this);
        status.setText(Books.formatLabel(book.name));
        status.setTextColor(C_ACCENT);
        status.setTextSize(12);
        status.setPadding(0, dp(8), 0, 0);
        info.addView(status);

        card.addView(info, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        content.addView(card, cardParams());
    }

    private void addRecentStrip() {
        if (books.isEmpty()) {
            return;
        }
        TextView heading = new TextView(this);
        heading.setText("Последние добавленные");
        heading.setTextColor(C_TEXT);
        heading.setTextSize(15);
        heading.setPadding(0, dp(24), 0, dp(10));
        content.addView(heading);

        android.widget.HorizontalScrollView strip = new android.widget.HorizontalScrollView(this);
        strip.setHorizontalScrollBarEnabled(false);
        BooxEink.prepareScroll(strip, C_BG);
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);

        int shown = Math.min(books.size(), 12);
        for (int i = 0; i < shown; i++) {
            final Library.Book book = books.get(i);
            LinearLayout item = new LinearLayout(this);
            item.setOrientation(LinearLayout.VERTICAL);

            ImageView mini = new ImageView(this);
            Bitmap bitmap = Library.cover(book);
            if (bitmap != null) {
                mini.setImageBitmap(bitmap);
                mini.setScaleType(ImageView.ScaleType.CENTER_CROP);
            }
            mini.setBackground(rounded(C_PANEL_HI, dp(8)));
            int coverW = dp(prefs.coverWidthDp());
            int coverH = dp(prefs.coverHeightDp());
            item.addView(mini, new LinearLayout.LayoutParams(coverW, coverH));

            TextView caption = new TextView(this);
            caption.setText(book.title);
            caption.setTextColor(C_DIM);
            caption.setTextSize(11);
            caption.setMaxLines(2);
            caption.setPadding(0, dp(6), 0, 0);
            item.addView(caption, new LinearLayout.LayoutParams(coverW, dp(36)));

            item.setOnClickListener(v -> openBook(book));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.rightMargin = dp(14);
            row.addView(item, lp);
        }
        strip.addView(row);
        content.addView(strip);
    }

    private void openBook(Library.Book book) {
        String docId = Library.docIdFor(this, book);
        prefs.rememberLastBook(docId, book.uri.toString());
        Intent intent = new Intent(this, ReaderActivity.class);
        intent.putExtra(ReaderActivity.EXTRA_URI, book.uri.toString());
        intent.putExtra(ReaderActivity.EXTRA_NAME, book.name);
        startActivity(intent);
    }

    private LinearLayout.LayoutParams cardParams() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(20);
        return lp;
    }

    private Button pillButton(String label) {
        Button b = new Button(this);
        b.setText(label);
        b.setTextSize(13);
        b.setTextColor(C_TEXT);
        b.setAllCaps(false);
        b.setBackground(rounded(C_PANEL_HI, dp(8)));
        b.setPadding(dp(14), dp(6), dp(14), dp(6));
        return b;
    }

    private void syncLibraryAsync() {
        if (skipLibrarySync || syncingLibrary || prefs == null || !prefs.syncConfigured()) {
            return;
        }
        syncingLibrary = true;
        new Thread(() -> {
            try {
                Sync.syncLibrary(this, prefs);
            } catch (Exception e) {
                final String message = e.getMessage() == null ? "синхронизация не удалась" : e.getMessage();
                runOnUiThread(() -> Toast.makeText(this, message, Toast.LENGTH_LONG).show());
            }
            runOnUiThread(() -> {
                syncingLibrary = false;
                if (!isFinishing()) {
                    skipLibrarySync = true;
                    rescan();
                    skipLibrarySync = false;
                }
            });
        }).start();
    }

    private GradientDrawable rounded(int color, int radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(radius);
        return d;
    }

    private String appVersion() {
        try {
            String name = getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
            return name == null ? "" : name;
        } catch (Exception e) {
            return "";
        }
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
