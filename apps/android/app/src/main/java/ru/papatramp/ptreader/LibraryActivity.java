package ru.papatramp.ptreader;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;

/**
 * Библиотека: все книги, по авторам, по сериям, недавние, непрочитанные.
 *
 * Тот же набор видов, что в Windows-версии, чтобы поведение совпадало.
 */
public class LibraryActivity extends Activity {

    private static final int C_BG = 0xFF1E2024;
    private static final int C_PANEL = 0xFF282B30;
    private static final int C_PANEL_HI = 0xFF34383E;
    private static final int C_TEXT = 0xFFE4E6EA;
    private static final int C_DIM = 0xFF969BA3;
    private static final int C_ACCENT = 0xFF00CED1;
    private static final int C_ACCENT_DIM = 0xFF008C91;

    private static final String[] MODES = {"all", "authors", "series", "recent", "unread"};
    private static final String[] MODE_TITLES = {
            "Все книги", "По авторам", "По сериям", "Недавние", "Не прочитанные"
    };

    private Prefs prefs;
    private List<Library.Book> books = new ArrayList<>();
    private int mode;
    private LinearLayout listHolder;
    private LinearLayout tabsRow;
    private EditText searchBox;
    private String query = "";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = new Prefs(this);
        setContentView(build());
        books = Library.scan(this, prefs.folder());
        renderList();
    }

    private View build() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(C_BG);
        int pad = dp(18);
        // Отступ сверху под статус-бар: иначе шапка уходит под системную
        // строку и кнопки перестают принимать касания.
        root.setPadding(pad, dp(38), pad, dp(10));

        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);

        TextView title = new TextView(this);
        title.setText("Библиотека");
        title.setTextColor(C_TEXT);
        title.setTextSize(22);
        header.addView(title, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        Button back = new Button(this);
        back.setText("На главный");
        back.setAllCaps(false);
        back.setTextSize(12);
        back.setTextColor(C_TEXT);
        back.setBackground(rounded(C_PANEL_HI, dp(8)));
        back.setOnClickListener(v -> finish());
        header.addView(back);
        root.addView(header);

        // вкладки видов
        HorizontalScrollView tabScroll = new HorizontalScrollView(this);
        tabScroll.setHorizontalScrollBarEnabled(false);
        tabsRow = new LinearLayout(this);
        tabsRow.setOrientation(LinearLayout.HORIZONTAL);
        tabsRow.setPadding(0, dp(10), 0, dp(6));
        for (int i = 0; i < MODES.length; i++) {
            final int index = i;
            Button tab = new Button(this);
            tab.setText(MODE_TITLES[i]);
            tab.setAllCaps(false);
            tab.setTextSize(12);
            tab.setTextColor(C_TEXT);
            tab.setBackground(rounded(index == mode ? C_ACCENT_DIM : C_PANEL, dp(14)));
            tab.setOnClickListener(v -> {
                mode = index;
                updateTabs();
                renderList();
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.rightMargin = dp(6);
            tabsRow.addView(tab, lp);
        }
        tabScroll.addView(tabsRow);
        root.addView(tabScroll);

        searchBox = new EditText(this);
        searchBox.setHint("Поиск: название, автор, серия");
        searchBox.setHintTextColor(C_DIM);
        searchBox.setTextColor(C_TEXT);
        searchBox.setTextSize(14);
        searchBox.setSingleLine(true);
        searchBox.setBackground(rounded(C_PANEL, dp(8)));
        searchBox.setPadding(dp(12), dp(10), dp(12), dp(10));
        LinearLayout.LayoutParams searchLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        searchLp.topMargin = dp(4);
        searchLp.bottomMargin = dp(6);
        root.addView(searchBox, searchLp);
        searchBox.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {
            }

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {
                query = s == null ? "" : s.toString().trim();
                renderList();
            }

            @Override
            public void afterTextChanged(Editable s) {
            }
        });

        ScrollView scroll = new ScrollView(this);
        listHolder = new LinearLayout(this);
        listHolder.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(listHolder);
        root.addView(scroll, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        return root;
    }

    private void updateTabs() {
        for (int i = 0; i < tabsRow.getChildCount(); i++) {
            View v = tabsRow.getChildAt(i);
            if (v instanceof Button) {
                v.setBackground(rounded(i == mode ? C_ACCENT_DIM : C_PANEL, dp(14)));
            }
        }
    }

    private void renderList() {
        listHolder.removeAllViews();
        List<Library.Book> ordered = new ArrayList<>();
        for (Library.Book book : books) {
            if (matchesQuery(book, query)) {
                ordered.add(book);
            }
        }
        Collections.sort(ordered, comparatorFor(MODES[mode]));

        String currentGroup = null;
        for (Library.Book book : ordered) {
            String group = groupFor(MODES[mode], book);
            if (group != null && !group.equals(currentGroup)) {
                TextView header = new TextView(this);
                header.setText(group);
                header.setTextColor(C_ACCENT);
                header.setTextSize(13);
                header.setPadding(dp(4), dp(14), 0, dp(4));
                listHolder.addView(header);
                currentGroup = group;
            }
            listHolder.addView(buildRow(book));
        }
        if (ordered.isEmpty()) {
            TextView empty = new TextView(this);
            empty.setText(query.isEmpty() ? "Книги не найдены" : "Ничего не найдено по запросу");
            empty.setTextColor(C_DIM);
            empty.setTextSize(14);
            empty.setPadding(dp(4), dp(16), 0, 0);
            listHolder.addView(empty);
        }
    }

    private static boolean matchesQuery(Library.Book book, String q) {
        if (q == null || q.isEmpty()) {
            return true;
        }
        String needle = q.toLowerCase(Locale.getDefault());
        if (book.title.toLowerCase(Locale.getDefault()).contains(needle)) {
            return true;
        }
        if (book.authors.toLowerCase(Locale.getDefault()).contains(needle)) {
            return true;
        }
        return book.series.toLowerCase(Locale.getDefault()).contains(needle);
    }

    private Comparator<Library.Book> comparatorFor(String mode) {
        switch (mode) {
        case "authors":
            return (a, b) -> {
                int c = authorKey(a).compareToIgnoreCase(authorKey(b));
                return c != 0 ? c : a.title.compareToIgnoreCase(b.title);
            };
        case "series":
            return (a, b) -> {
                int c = seriesKey(a).compareToIgnoreCase(seriesKey(b));
                if (c != 0) {
                    return c;
                }
                if (a.seriesNum != b.seriesNum) {
                    return Integer.compare(a.seriesNum, b.seriesNum);
                }
                return a.title.compareToIgnoreCase(b.title);
            };
        case "recent":
        case "unread":
            return (a, b) -> Long.compare(b.mtime, a.mtime);
        default:
            return (a, b) -> a.title.compareToIgnoreCase(b.title);
        }
    }

    private String groupFor(String mode, Library.Book book) {
        if ("authors".equals(mode)) {
            return book.authors;
        }
        if ("series".equals(mode)) {
            return book.series.isEmpty() ? "Без серии" : book.series;
        }
        return null;
    }

    private static String authorKey(Library.Book book) {
        return book.authors;
    }

    private static String seriesKey(Library.Book book) {
        return book.series.isEmpty() ? "\uFFFF" : book.series;
    }

    private View buildRow(final Library.Book book) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setBackground(rounded(C_PANEL, dp(10)));
        int p = dp(10);
        row.setPadding(p, p, p, p);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(6);
        row.setLayoutParams(lp);

        ImageView cover = new ImageView(this);
        Bitmap bitmap = Library.cover(book);
        if (bitmap != null) {
            cover.setImageBitmap(bitmap);
            cover.setScaleType(ImageView.ScaleType.CENTER_CROP);
        }
        cover.setBackground(rounded(C_PANEL_HI, dp(6)));
        row.addView(cover, new LinearLayout.LayoutParams(dp(44), dp(62)));

        LinearLayout info = new LinearLayout(this);
        info.setOrientation(LinearLayout.VERTICAL);
        info.setPadding(dp(12), dp(2), 0, 0);

        TextView title = new TextView(this);
        title.setText(book.title);
        title.setTextColor(C_TEXT);
        title.setTextSize(15);
        title.setMaxLines(2);
        info.addView(title);

        TextView sub = new TextView(this);
        String text = book.authors;
        if (!book.series.isEmpty()) {
            if (book.seriesNum > 0) {
                text = text + "  •  " + book.series + " #" + book.seriesNum;
            } else {
                text = text + "  •  " + book.series;
            }
        }
        sub.setText(text);
        sub.setTextColor(C_DIM);
        sub.setTextSize(11);
        sub.setPadding(0, dp(2), 0, 0);
        info.addView(sub);

        row.addView(info, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        row.setOnClickListener(v -> {
            String docId = Library.docIdFor(this, book);
            prefs.setLastBook(docId);
            Intent intent = new Intent(this, ReaderActivity.class);
            intent.putExtra(ReaderActivity.EXTRA_URI, book.uri.toString());
            intent.putExtra(ReaderActivity.EXTRA_NAME, book.name);
            startActivity(intent);
        });
        return row;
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
