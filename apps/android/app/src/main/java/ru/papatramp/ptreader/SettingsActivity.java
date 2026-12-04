package ru.papatramp.ptreader;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;

/** Экран настроек: шрифт, папка книг, сервер синхронизации и токен. */
public class SettingsActivity extends Activity {

    private static final int REQ_FOLDER = 1001;

    private static final int C_BG = 0xFF1E2024;
    private static final int C_PANEL = 0xFF282B30;
    private static final int C_PANEL_HI = 0xFF34383E;
    private static final int C_TEXT = 0xFFE4E6EA;
    private static final int C_DIM = 0xFF969BA3;
    private static final int C_ACCENT = 0xFF00CED1;

    private Prefs prefs;
    private TextView fontValue;
    private TextView folderValue;
    private EditText urlField;
    private EditText userField;
    private EditText tokenField;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = new Prefs(this);
        setContentView(build());
    }

    private View build() {
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(C_BG);
        int pad = dp(20);
        // Верхний отступ — под статус-бар: иначе заголовок и кнопки уходят
        // под системную строку и перестают принимать касания.
        root.setPadding(pad, dp(48), pad, dp(24));

        TextView title = new TextView(this);
        title.setText("Настройки");
        title.setTextColor(C_TEXT);
        title.setTextSize(24);
        root.addView(title);

        root.addView(buildFontRow());
        root.addView(buildFolderRow());
        root.addView(buildSyncBlock());

        Button toMain = new Button(this);
        toMain.setText("На главный");
        toMain.setAllCaps(false);
        toMain.setTextColor(C_TEXT);
        toMain.setBackground(rounded(C_ACCENT, dp(8)));
        toMain.setOnClickListener(v -> finish());
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(18);
        root.addView(toMain, lp);

        scroll.addView(root);
        return scroll;
    }

    private View buildFontRow() {
        LinearLayout row = row(C_PANEL);
        TextView label = new TextView(this);
        label.setText("Размер шрифта");
        label.setTextColor(C_TEXT);
        label.setTextSize(15);
        row.addView(label, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        Button minus = squareButton("−");
        minus.setOnClickListener(v -> changeFont(-2));
        row.addView(minus);

        fontValue = new TextView(this);
        fontValue.setText(String.valueOf(prefs.font()));
        fontValue.setTextColor(C_ACCENT);
        fontValue.setTextSize(16);
        fontValue.setGravity(Gravity.CENTER);
        row.addView(fontValue, new LinearLayout.LayoutParams(dp(48),
                ViewGroup.LayoutParams.WRAP_CONTENT));

        Button plus = squareButton("+");
        plus.setOnClickListener(v -> changeFont(+2));
        row.addView(plus);
        return row;
    }

    private View buildFolderRow() {
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setBackground(rounded(C_PANEL, dp(12)));
        int p = dp(14);
        column.setPadding(p, p, p, p);

        TextView label = new TextView(this);
        label.setText("Папка с книгами");
        label.setTextColor(C_TEXT);
        label.setTextSize(15);
        column.addView(label);

        folderValue = new TextView(this);
        folderValue.setText(prefs.folder().isEmpty() ? "не выбрана"
                : DocTree.displayName(this, prefs.folder()));
        folderValue.setTextColor(C_DIM);
        folderValue.setTextSize(12);
        folderValue.setPadding(0, dp(4), 0, dp(10));
        column.addView(folderValue);

        Button pick = new Button(this);
        pick.setText("Выбрать…");
        pick.setAllCaps(false);
        pick.setTextColor(C_TEXT);
        pick.setBackground(rounded(C_PANEL_HI, dp(8)));
        pick.setOnClickListener(v -> chooseFolder());
        column.addView(pick, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(12);
        column.setLayoutParams(lp);
        return column;
    }

    private View buildSyncBlock() {
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setBackground(rounded(C_PANEL, dp(12)));
        int p = dp(14);
        column.setPadding(p, p, p, p);

        TextView label = new TextView(this);
        label.setText("Синхронизация");
        label.setTextColor(C_TEXT);
        label.setTextSize(15);
        column.addView(label);

        TextView hint = new TextView(this);
        hint.setText("Только https://. Логин и токен выдаются на сервере (docs/tokens.md).");
        hint.setTextColor(C_DIM);
        hint.setTextSize(11);
        hint.setPadding(0, dp(2), 0, dp(8));
        column.addView(hint);

        urlField = field(prefs.syncUrl(), "адрес сервера");
        column.addView(urlField);
        userField = field(prefs.syncUser(), "пользователь");
        column.addView(userField);
        tokenField = field(prefs.syncToken(), "токен устройства");
        column.addView(tokenField);

        LinearLayout buttons = new LinearLayout(this);
        buttons.setOrientation(LinearLayout.HORIZONTAL);

        Button save = new Button(this);
        save.setText("Сохранить");
        save.setAllCaps(false);
        save.setTextColor(C_TEXT);
        save.setBackground(rounded(C_PANEL_HI, dp(8)));
        save.setOnClickListener(v -> saveSync());
        buttons.addView(save);

        Button check = new Button(this);
        check.setText("Проверить");
        check.setAllCaps(false);
        check.setTextColor(C_TEXT);
        check.setBackground(rounded(C_PANEL_HI, dp(8)));
        check.setOnClickListener(v -> checkSync());
        LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        blp.leftMargin = dp(8);
        buttons.addView(check, blp);

        column.addView(buttons);

        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(12);
        column.setLayoutParams(lp);
        return column;
    }

    private EditText field(String value, String hint) {
        EditText e = new EditText(this);
        e.setText(value);
        e.setHint(hint);
        e.setTextColor(C_TEXT);
        e.setHintTextColor(C_DIM);
        e.setTextSize(13);
        e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        e.setBackground(rounded(C_PANEL_HI, dp(8)));
        e.setPadding(dp(10), dp(8), dp(10), dp(8));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(6);
        e.setLayoutParams(lp);
        return e;
    }

    private void changeFont(int delta) {
        prefs.setFont(prefs.font() + delta);
        fontValue.setText(String.valueOf(prefs.font()));
    }

    private void chooseFolder() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(intent, REQ_FOLDER);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQ_FOLDER || resultCode != RESULT_OK || data == null
                || data.getData() == null) {
            return;
        }
        Uri uri = data.getData();
        try {
            getContentResolver().takePersistableUriPermission(uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException ignored) {
            // некоторые провайдеры не дают persistable — папка всё равно доступна
        }
        String treeUri = uri.toString();
        prefs.setFolder(treeUri);
        folderValue.setText(DocTree.displayName(this, treeUri));
        Toast.makeText(this, "Папка выбрана", Toast.LENGTH_SHORT).show();
    }

    private void saveSync() {
        String url = urlField.getText().toString().trim();
        if (!url.isEmpty() && !url.startsWith("https://")) {
            Toast.makeText(this, "Адрес должен начинаться с https://", Toast.LENGTH_LONG).show();
            return;
        }
        prefs.setSyncUrl(url);
        prefs.setSyncUser(userField.getText().toString());
        prefs.setSyncToken(tokenField.getText().toString());
        Toast.makeText(this, "Сохранено", Toast.LENGTH_SHORT).show();
    }

    private void checkSync() {
        saveSync();
        // Сеть нельзя трогать в главном потоке: Android бросает
        // NetworkOnMainThreadException и приложение падает. Запрос уходит
        // в фоновый поток, тост показываем обратно в UI.
        new Thread(() -> {
            final String error = Sync.check(prefs);
            runOnUiThread(() -> Toast.makeText(this,
                    error == null ? "Сервер отвечает" : "Ошибка: " + error,
                    Toast.LENGTH_LONG).show());
        }).start();
    }

    private LinearLayout row(int color) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setBackground(rounded(color, dp(12)));
        int p = dp(14);
        row.setPadding(p, p, p, p);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.topMargin = dp(12);
        row.setLayoutParams(lp);
        return row;
    }

    private Button squareButton(String label) {
        Button b = new Button(this);
        b.setText(label);
        b.setTextSize(16);
        b.setTextColor(C_TEXT);
        b.setAllCaps(false);
        b.setBackground(rounded(C_PANEL_HI, dp(8)));
        b.setMinWidth(0);
        b.setMinimumWidth(0);
        b.setMinHeight(0);
        b.setMinimumHeight(0);
        b.setPadding(dp(10), 0, dp(10), 0);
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
