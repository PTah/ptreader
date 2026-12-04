package ru.papatramp.ptreader;

import android.content.ContentResolver;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;

/**
 * Доступ к папке книг через SAF (content://).
 *
 * Начиная с Android 11 прямой путь к /sdcard приложению недоступен, поэтому
 * папка выбирается системным диалогом, а файлы читаются через DocumentsContract.
 * Рекурсивный обход сделан вручную: библиотека DocumentFile требует
 * отдельной зависимости, а нужных вызовов здесь всего три.
 */
final class DocTree {

    static final class Entry {
        final Uri uri;
        final String name;
        final long size;
        final long modified;

        Entry(Uri uri, String name, long size, long modified) {
            this.uri = uri;
            this.name = name;
            this.size = size;
            this.modified = modified;
        }
    }

    private final Context ctx;
    private final String treeUri;

    DocTree(Context ctx, String treeUri) {
        this.ctx = ctx;
        this.treeUri = treeUri;
    }

    boolean valid() {
        return treeUri != null && !treeUri.isEmpty();
    }

    /** Все файлы .fb2 в дереве, рекурсивно. */
    List<Entry> scan() {
        List<Entry> out = new ArrayList<>();
        if (!valid()) {
            return out;
        }
        Uri root = Uri.parse(treeUri);
        String rootId;
        try {
            rootId = DocumentsContract.getTreeDocumentId(root);
        } catch (IllegalArgumentException e) {
            return out;
        }
        walk(root, rootId, out, 0);
        return out;
    }

    private void walk(Uri tree, String docId, List<Entry> out, int depth) {
        if (depth > 10) {
            return;
        }
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId);
        String[] projection = {
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_SIZE,
                DocumentsContract.Document.COLUMN_LAST_MODIFIED
        };
        try (Cursor c = ctx.getContentResolver().query(children, projection, null, null, null)) {
            if (c == null) {
                return;
            }
            while (c.moveToNext()) {
                String id = c.getString(0);
                String name = c.getString(1);
                String mime = c.getString(2);
                long size = c.isNull(3) ? 0 : c.getLong(3);
                long modified = c.isNull(4) ? 0 : c.getLong(4);
                if (name == null) {
                    continue;
                }
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
                    walk(tree, id, out, depth + 1);
                } else if (name.toLowerCase().endsWith(".fb2")) {
                    Uri file = DocumentsContract.buildDocumentUriUsingTree(tree, id);
                    out.add(new Entry(file, name, size, modified));
                }
            }
        } catch (Exception ignored) {
            // нет доступа к отдельной ветке — пропускаем её
        }
    }

    /** Содержимое файла целиком. */
    static byte[] readAll(Context ctx, Uri uri) throws IOException {
        ContentResolver resolver = ctx.getContentResolver();
        try (InputStream in = resolver.openInputStream(uri)) {
            if (in == null) {
                throw new IOException("нет доступа к файлу");
            }
            ByteArrayOutputStream bos = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = in.read(buf)) > 0) {
                bos.write(buf, 0, n);
            }
            return bos.toByteArray();
        }
    }

    /** Человеческое имя папки для настроек. */
    static String displayName(Context ctx, String treeUri) {
        if (treeUri == null || treeUri.isEmpty()) {
            return "";
        }
        try {
            Uri uri = Uri.parse(treeUri);
            String docId = DocumentsContract.getTreeDocumentId(uri);
            Uri doc = DocumentsContract.buildDocumentUriUsingTree(uri, docId);
            String[] projection = {DocumentsContract.Document.COLUMN_DISPLAY_NAME};
            try (Cursor c = ctx.getContentResolver().query(doc, projection, null, null, null)) {
                if (c != null && c.moveToFirst()) {
                    return c.getString(0);
                }
            }
        } catch (Exception ignored) {
            // остаётся URI
        }
        return treeUri;
    }
}
