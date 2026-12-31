package ru.papatramp.ptreader;

import android.content.ContentResolver;
import android.content.Context;
import android.content.SharedPreferences;
import android.provider.Settings;

import java.util.UUID;

/** Настройки приложения: папка книг, шрифт, сервер и токен синхронизации. */
final class Prefs {

    private static final String FILE = "ptreader";
    private static final String K_FOLDER = "books_folder";
    private static final String K_FONT = "font_size";
    private static final String K_FACE = "font_face";
    private static final String K_SYNC_URL = "sync_url";
    private static final String K_SYNC_USER = "sync_user";
    private static final String K_SYNC_TOKEN = "sync_token";
    private static final String K_LAST_BOOK = "last_book";
    private static final String K_LAST_BOOK_URI = "last_book_uri";
    private static final String K_LAST_BOOK_AT = "last_book_at";
    private static final String K_LAST_PAGE = "last_page";
    private static final String K_LAST_PAGE_URI = "last_page_uri";
    private static final String K_LAST_OFFSET = "last_offset";
    private static final String K_LAST_OFFSET_URI = "last_offset_uri";
    private static final String K_COVER = "cover_size";
    private static final String K_DEVICE_ID = "device_id";
    private static final String K_CHROME_SYSTEM = "chrome_system";
    private static final String K_CHROME_PAGES = "chrome_pages";
    private static final String K_CHROME_NAV = "chrome_nav";
    private static final String K_CHROME_LIB = "chrome_lib";
    private static final String K_CHROME_TITLE = "chrome_title";
    private static final String K_CHROME_AUTHOR = "chrome_author";

    static final String DEFAULT_SYNC_URL = "https://ptsync.papatramp.ru";
    static final int DEFAULT_FONT = 18;
    static final int DEFAULT_COVER = 2;
    static final int MAX_COVER = 4;

    private final SharedPreferences sp;
    private final ContentResolver resolver;

    Prefs(Context ctx) {
        sp = ctx.getSharedPreferences(FILE, Context.MODE_PRIVATE);
        resolver = ctx.getContentResolver();
    }

    String folder() {
        return sp.getString(K_FOLDER, "");
    }

    void setFolder(String path) {
        sp.edit().putString(K_FOLDER, path).apply();
    }

    int font() {
        return sp.getInt(K_FONT, DEFAULT_FONT);
    }

    void setFont(int size) {
        int clamped = Math.max(10, Math.min(72, size));
        sp.edit().putInt(K_FONT, clamped).apply();
    }

    int fontFace() {
        return Fonts.clamp(sp.getInt(K_FACE, Fonts.SYSTEM));
    }

    void setFontFace(int face) {
        sp.edit().putInt(K_FACE, Fonts.clamp(face)).apply();
    }

    String syncUrl() {
        return sp.getString(K_SYNC_URL, DEFAULT_SYNC_URL);
    }

    void setSyncUrl(String url) {
        sp.edit().putString(K_SYNC_URL, url == null ? "" : url.trim()).apply();
    }

    String syncUser() {
        return sp.getString(K_SYNC_USER, "");
    }

    void setSyncUser(String user) {
        sp.edit().putString(K_SYNC_USER, user == null ? "" : user.trim()).apply();
    }

    String syncToken() {
        return sp.getString(K_SYNC_TOKEN, "");
    }

    void setSyncToken(String token) {
        sp.edit().putString(K_SYNC_TOKEN, token == null ? "" : token.trim()).apply();
    }

    boolean syncConfigured() {
        return !syncUrl().isEmpty() && !syncUser().isEmpty() && !syncToken().isEmpty();
    }

    String lastBook() {
        return sp.getString(K_LAST_BOOK, "");
    }

    String lastBookUri() {
        return sp.getString(K_LAST_BOOK_URI, "");
    }

    boolean chromeSystem() {
        return sp.getBoolean(K_CHROME_SYSTEM, true);
    }

    void setChromeSystem(boolean on) {
        sp.edit().putBoolean(K_CHROME_SYSTEM, on).apply();
    }

    boolean chromePages() {
        return sp.getBoolean(K_CHROME_PAGES, true);
    }

    void setChromePages(boolean on) {
        sp.edit().putBoolean(K_CHROME_PAGES, on).apply();
    }

    boolean chromeNav() {
        return sp.getBoolean(K_CHROME_NAV, true);
    }

    void setChromeNav(boolean on) {
        sp.edit().putBoolean(K_CHROME_NAV, on).apply();
    }

    boolean chromeLib() {
        return sp.getBoolean(K_CHROME_LIB, true);
    }

    void setChromeLib(boolean on) {
        sp.edit().putBoolean(K_CHROME_LIB, on).apply();
    }

    boolean chromeTitle() {
        return sp.getBoolean(K_CHROME_TITLE, true);
    }

    void setChromeTitle(boolean on) {
        sp.edit().putBoolean(K_CHROME_TITLE, on).apply();
    }

    boolean chromeAuthor() {
        return sp.getBoolean(K_CHROME_AUTHOR, true);
    }

    void setChromeAuthor(boolean on) {
        sp.edit().putBoolean(K_CHROME_AUTHOR, on).apply();
    }

    int coverSize() {
        return Math.max(0, Math.min(MAX_COVER, sp.getInt(K_COVER, DEFAULT_COVER)));
    }

    void setCoverSize(int size) {
        sp.edit().putInt(K_COVER, Math.max(0, Math.min(MAX_COVER, size))).apply();
    }

    /** Ширина обложки в dp для полосы «Последние добавленные». */
    int coverWidthDp() {
        return 84 + coverSize() * 18;
    }

    int coverHeightDp() {
        return Math.round(coverWidthDp() * 1.45f);
    }

    /** Стабильный id устройства: ANDROID_ID, с фолбэком на случайный UUID.
     *  Значение сохраняется один раз, поэтому не меняется между запусками и
     *  не зависит от имени устройства — два одинаково названных телефона
     *  остаются разными устройствами. */
    String deviceId() {
        String stored = sp.getString(K_DEVICE_ID, "");
        if (!stored.isEmpty()) {
            return stored;
        }
        String generated = Settings.Secure.getString(resolver, Settings.Secure.ANDROID_ID);
        if (generated == null || generated.isEmpty() || "9774d56d682e549c".equals(generated)) {
            generated = UUID.randomUUID().toString();
        }
        sp.edit().putString(K_DEVICE_ID, generated).apply();
        return generated;
    }

    void setLastBook(String docId) {
        sp.edit().putString(K_LAST_BOOK, docId).apply();
    }

    void setLastBookUri(String uri) {
        sp.edit().putString(K_LAST_BOOK_URI, uri == null ? "" : uri).apply();
    }

    long lastBookAt() {
        return sp.getLong(K_LAST_BOOK_AT, 0L);
    }

    /** Локально открытая книга: время нужно, чтобы более свежее чтение с другого устройства могло её сменить. */
    void rememberLastBook(String docId, String uri) {
        sp.edit()
                .putString(K_LAST_BOOK, docId == null ? "" : docId)
                .putString(K_LAST_BOOK_URI, uri == null ? "" : uri)
                .putLong(K_LAST_BOOK_AT, System.currentTimeMillis() / 1000L)
                .apply();
    }

    void rememberRemoteLastBook(String docId, String uri, long updatedAt) {
        sp.edit()
                .putString(K_LAST_BOOK, docId == null ? "" : docId)
                .putString(K_LAST_BOOK_URI, uri == null ? "" : uri)
                .putLong(K_LAST_BOOK_AT, updatedAt)
                .apply();
    }

    void setProgressPct(String docId, String uri, int pct) {
        setProgressPct(docId, uri, pct, System.currentTimeMillis() / 1000L);
    }

    void setProgressPct(String docId, String uri, int pct, long updatedAt) {
        int clamped = Math.max(0, Math.min(100, pct));
        android.content.SharedPreferences.Editor edit = sp.edit();
        if (docId != null && !docId.isEmpty()) {
            if (updatedAt < sp.getLong("pctat:" + docId, 0L)) {
                return;
            }
            edit.putInt("pct:" + docId, clamped);
            edit.putLong("pctat:" + docId, updatedAt);
        }
        if (uri != null && !uri.isEmpty()) {
            edit.putInt("pcturi:" + uri, clamped);
        }
        edit.apply();
    }

    int progressPct(String docId, String uri) {
        if (docId != null && !docId.isEmpty() && sp.contains("pct:" + docId)) {
            return sp.getInt("pct:" + docId, 0);
        }
        if (uri != null && !uri.isEmpty() && sp.contains("pcturi:" + uri)) {
            return sp.getInt("pcturi:" + uri, 0);
        }
        return 0;
    }

    static int percentOf(double fraction) {
        return (int) Math.round(Math.max(0.0, Math.min(1.0, fraction)) * 100.0);
    }

    int lastPage(String docId) {
        return sp.getInt(K_LAST_PAGE + ":" + docId, 0);
    }

    void setLastPage(String docId, int page) {
        sp.edit().putInt(K_LAST_PAGE + ":" + docId, Math.max(0, page)).apply();
    }

    int lastPageUri(String uri) {
        if (uri == null || uri.isEmpty()) {
            return 0;
        }
        return sp.getInt(K_LAST_PAGE_URI + ":" + uri, 0);
    }

    void setLastPageUri(String uri, int page) {
        if (uri == null || uri.isEmpty()) {
            return;
        }
        sp.edit().putInt(K_LAST_PAGE_URI + ":" + uri, Math.max(0, page)).apply();
    }

    int lastOffset(String docId) {
        return sp.getInt(K_LAST_OFFSET + ":" + docId, -1);
    }

    void setLastOffset(String docId, int offset) {
        sp.edit().putInt(K_LAST_OFFSET + ":" + docId, Math.max(0, offset)).apply();
    }

    int lastOffsetUri(String uri) {
        if (uri == null || uri.isEmpty()) {
            return -1;
        }
        return sp.getInt(K_LAST_OFFSET_URI + ":" + uri, -1);
    }

    void setLastOffsetUri(String uri, int offset) {
        if (uri == null || uri.isEmpty()) {
            return;
        }
        sp.edit().putInt(K_LAST_OFFSET_URI + ":" + uri, Math.max(0, offset)).apply();
    }

    boolean finished(String docId) {
        return docId != null && !docId.isEmpty() && sp.getBoolean("finished:" + docId, false);
    }

    void setFinished(String docId, boolean finished) {
        if (docId == null || docId.isEmpty()) {
            return;
        }
        sp.edit().putBoolean("finished:" + docId, finished).apply();
    }
}
