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

    private static final int C_BG = 0xFF1E2024;
    private static final int C_PANEL = 0xFF282B30;
    private static final int C_PANEL_HI = 0xFF34383E;
    private static final int C_TEXT = 0xFFE4E6EA;
    private static final int C_DIM = 0xFF969BA3;
    private static final int C_ACCENT = 0xFF00CED1;

    private Prefs prefs;
    private LinearLayout content;
    private List<Library.Book> books = new ArrayList<>();
    private String folderError;
    private boolean resumedOnce;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = new Prefs(this);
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

        // Без ScrollView: главный экран целиком помещается на телефоне, а
        // вложенный ScrollView перехватывает касания и кнопки перестают
        // нажиматься.
        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        int pad = dp(20);
        // Сверху отступ под статус-бар: без него кнопка в шапке оказывалась
        // под системной строкой, и касание туда не доходило.
        content.setPadding(pad, dp(48), pad, dp(24));
        root.addView(content, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        return root;
    }

    private void rescan() {
        String folder = prefs.folder();
        content.removeAllViews();
        addHeader();

        if (folder.isEmpty()) {
            folderError = "Папка с книгами не выбрана";
            books = new ArrayList<>();
        } else {
            folderError = null;
            books = Library.scan(this, folder);
            if (books.isEmpty()) {
                folderError = "В папке нет файлов FB2";
            }
        }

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
        title.setText("ptreader");
        title.setTextColor(C_TEXT);
        title.setTextSize(26);
        titles.addView(title);
        TextView sub = new TextView(this);
        sub.setText("Чтение без лишнего");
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
        Library.Book last = Library.findByDocId(this, books, prefs.lastBook());
        if (last == null && !books.isEmpty()) {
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
        int cw = dp(96);
        int chh = dp(140);
        if (bitmap != null) {
            cover.setImageBitmap(bitmap);
            cover.setScaleType(ImageView.ScaleType.CENTER_CROP);
            cover.setBackground(rounded(C_PANEL_HI, dp(8)));
        } else {
            cover.setBackground(rounded(C_PANEL_HI, dp(8)));
        }
        card.addView(cover, new LinearLayout.LayoutParams(cw, chh));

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
        int pages = prefs.lastPage(book.docId);
        bar.setProgress(Math.min(100, pages));
        bar.getProgressDrawable().setColorFilter(C_ACCENT,
                android.graphics.PorterDuff.Mode.SRC_IN);
        info.addView(bar, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(4)));

        TextView status = new TextView(this);
        status.setText("FB2");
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
            item.addView(mini, new LinearLayout.LayoutParams(dp(72), dp(104)));

            TextView caption = new TextView(this);
            caption.setText(book.title);
            caption.setTextColor(C_DIM);
            caption.setTextSize(11);
            caption.setMaxLines(2);
            caption.setPadding(0, dp(6), 0, 0);
            item.addView(caption, new LinearLayout.LayoutParams(dp(72), dp(30)));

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
        prefs.setLastBook(docId);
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

    private GradientDrawable rounded(int color, int radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(radius);
        return d;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
