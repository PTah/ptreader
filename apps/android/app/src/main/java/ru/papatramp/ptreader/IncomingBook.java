package ru.papatramp.ptreader;

import android.content.ClipData;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.net.URLDecoder;
import java.util.Locale;

/**
 * Книга, которую открыла библиотека Кон-Тики, файловый менеджер
 * или другое приложение через ACTION_VIEW.
 */
final class IncomingBook {

    final Uri uri;
    final String name;

    IncomingBook(Uri uri, String name) {
        this.uri = uri;
        this.name = name;
    }

    static IncomingBook fromIntent(Context ctx, Intent intent) throws IOException {
        if (intent == null) {
            return null;
        }
        Uri data = intent.getData();
        if (data == null) {
            ClipData clip = intent.getClipData();
            if (clip != null && clip.getItemCount() > 0) {
                data = clip.getItemAt(0).getUri();
            }
        }
        if (data == null) {
            return null;
        }
        takeReadPermission(ctx, intent, data);
        String name = displayName(ctx, data, intent.getType());
        Uri local = materialize(ctx, data, name);
        if (!Books.isBook(name)) {
            name = Books.guessName(ctx, local, name);
        }
        if (!Books.isBook(name)) {
            throw new IOException("это не FB2 и не EPUB");
        }
        return new IncomingBook(local, name);
    }

    static String displayName(Context ctx, Uri uri, String mime) {
        String name = queryDisplayName(ctx, uri);
        if (name == null || name.isEmpty()) {
            name = lastSegment(uri);
        }
        if (name == null) {
            name = "";
        }
        name = name.trim();
        if (!Books.isBook(name)) {
            String ext = extensionForMime(mime);
            if (!ext.isEmpty() && !name.toLowerCase(Locale.ROOT).endsWith(ext)) {
                name = (name.isEmpty() ? "book" : name) + ext;
            }
        }
        return name;
    }

    private static void takeReadPermission(Context ctx, Intent intent, Uri uri) {
        int flags = intent.getFlags()
                & (Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        if ((flags & Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0) {
            return;
        }
        try {
            ctx.getContentResolver().takePersistableUriPermission(
                    uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (Exception ignored) {
            // временного гранта на время activity достаточно
        }
    }

    private static String queryDisplayName(Context ctx, Uri uri) {
        if (!ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) {
            return null;
        }
        try (Cursor c = ctx.getContentResolver().query(
                uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                String name = c.getString(0);
                if (name != null && !name.isEmpty()) {
                    return name;
                }
            }
        } catch (Exception ignored) {
            // остаётся имя из пути
        }
        return null;
    }

    private static String lastSegment(Uri uri) {
        String last = uri.getLastPathSegment();
        if (last == null || last.isEmpty()) {
            String path = uri.getPath();
            if (path == null || path.isEmpty()) {
                return "";
            }
            int slash = path.lastIndexOf('/');
            last = slash >= 0 ? path.substring(slash + 1) : path;
        } else {
            int slash = last.lastIndexOf('/');
            if (slash >= 0) {
                last = last.substring(slash + 1);
            }
        }
        try {
            last = URLDecoder.decode(last, "UTF-8");
        } catch (Exception ignored) {
            // как есть
        }
        int colon = last.lastIndexOf(':');
        if (colon >= 0 && colon + 1 < last.length() && last.indexOf('/') < 0) {
            // primary:Books/foo.fb2 после decode может остаться путём
        }
        int nested = last.lastIndexOf('/');
        if (nested >= 0) {
            last = last.substring(nested + 1);
        }
        return last;
    }

    private static String extensionForMime(String mime) {
        if (mime == null) {
            return "";
        }
        String m = mime.toLowerCase(Locale.ROOT);
        if (m.contains("epub")) {
            return ".epub";
        }
        if (m.contains("fictionbook") || m.contains("fb2")) {
            return ".fb2";
        }
        return "";
    }

    /**
     * Копия во внутренний кэш: грант URI от библиотеки может пропасть,
     * а чтение и document_id должны открыть файл дважды.
     */
    static Uri materialize(Context ctx, Uri src, String name) throws IOException {
        byte[] data = DocTree.readAll(ctx, src);
        File dir = new File(ctx.getCacheDir(), "open");
        if (!dir.exists() && !dir.mkdirs()) {
            throw new IOException("нет каталога для книги");
        }
        File out = new File(dir, safeName(name));
        try (FileOutputStream fos = new FileOutputStream(out)) {
            fos.write(data);
        }
        return Uri.fromFile(out);
    }

    private static String safeName(String name) {
        String base = name == null ? "" : name.trim();
        if (base.isEmpty()) {
            base = "book.fb2";
        }
        base = base.replace('\\', '_').replace('/', '_');
        if (base.contains("..")) {
            base = base.replace("..", "_");
        }
        return base;
    }
}
