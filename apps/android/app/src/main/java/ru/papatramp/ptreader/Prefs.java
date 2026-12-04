package ru.papatramp.ptreader;

import android.content.Context;
import android.content.SharedPreferences;

/** Настройки приложения: папка книг, шрифт, сервер и токен синхронизации. */
final class Prefs {

    private static final String FILE = "ptreader";
    private static final String K_FOLDER = "books_folder";
    private static final String K_FONT = "font_size";
    private static final String K_SYNC_URL = "sync_url";
    private static final String K_SYNC_USER = "sync_user";
    private static final String K_SYNC_TOKEN = "sync_token";
    private static final String K_LAST_BOOK = "last_book";
    private static final String K_LAST_PAGE = "last_page";

    static final String DEFAULT_SYNC_URL = "https://ptsync.papatramp.ru";
    static final int DEFAULT_FONT = 18;

    private final SharedPreferences sp;

    Prefs(Context ctx) {
        sp = ctx.getSharedPreferences(FILE, Context.MODE_PRIVATE);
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

    void setLastBook(String docId) {
        sp.edit().putString(K_LAST_BOOK, docId).apply();
    }

    int lastPage(String docId) {
        return sp.getInt(K_LAST_PAGE + ":" + docId, 0);
    }

    void setLastPage(String docId, int page) {
        sp.edit().putInt(K_LAST_PAGE + ":" + docId, Math.max(0, page)).apply();
    }
}
