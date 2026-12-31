package ru.papatramp.ptreader;

import android.content.ContentResolver;
import android.content.Context;
import android.content.UriPermission;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;

import java.io.ByteArrayOutputStream;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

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

    /** Все книги FB2 и EPUB в дереве, рекурсивно. */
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
        if (depth > 20) {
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
        Cursor c = queryChildren(children, projection);
        if (c == null) {
            return;
        }
        try {
            while (c.moveToNext()) {
                String id = c.getString(0);
                String name = c.getString(1);
                String mime = c.getString(2);
                long size = c.isNull(3) ? 0 : c.getLong(3);
                long modified = c.isNull(4) ? 0 : c.getLong(4);
                if (id == null) {
                    continue;
                }
                if (name == null || name.isEmpty()) {
                    name = id;
                    int slash = name.lastIndexOf('/');
                    if (slash >= 0 && slash + 1 < name.length()) {
                        name = name.substring(slash + 1);
                    }
                }
                if (isDirectory(tree, id, mime, name)) {
                    walk(tree, id, out, depth + 1);
                } else if (Books.isBook(name)) {
                    Uri file = DocumentsContract.buildDocumentUriUsingTree(tree, id);
                    out.add(new Entry(file, name, size, modified));
                }
            }
        } finally {
            c.close();
        }
    }

    private Cursor queryChildren(Uri children, String[] projection) {
        for (int attempt = 0; attempt < 8; attempt++) {
            Cursor c = null;
            try {
                c = ctx.getContentResolver().query(children, projection, null, null, null);
                if (c == null) {
                    return null;
                }
                android.os.Bundle extras = c.getExtras();
                boolean loading = extras != null
                        && extras.getBoolean(DocumentsContract.EXTRA_LOADING, false);
                if (!loading) {
                    return c;
                }
                c.close();
                Thread.sleep(150);
            } catch (Exception e) {
                if (c != null) {
                    c.close();
                }
                return null;
            }
        }
        try {
            return ctx.getContentResolver().query(children, projection, null, null, null);
        } catch (Exception e) {
            return null;
        }
    }

    private boolean isDirectory(Uri tree, String docId, String mime, String name) {
        if (DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
            return true;
        }
        if (mime != null && mime.toLowerCase(java.util.Locale.ROOT).contains("directory")) {
            return true;
        }
        if (Books.isBook(name)) {
            return false;
        }
        if (mime != null && !mime.isEmpty()
                && !"application/octet-stream".equals(mime)
                && !"application/x-directory".equals(mime)) {
            return false;
        }
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, docId);
        try (Cursor probe = ctx.getContentResolver().query(children,
                new String[] {DocumentsContract.Document.COLUMN_DOCUMENT_ID},
                null, null, null)) {
            return probe != null;
        } catch (Exception e) {
            return false;
        }
    }

    /** Есть ли постоянное право писать в выбранную папку книг. */
    static boolean canWrite(Context ctx, String treeUri) {
        if (treeUri == null || treeUri.isEmpty()) {
            return false;
        }
        Uri want = Uri.parse(treeUri);
        String wantId = treeId(want);
        for (UriPermission perm : ctx.getContentResolver().getPersistedUriPermissions()) {
            if (!perm.isWritePermission() || perm.getUri() == null) {
                continue;
            }
            if (want.equals(perm.getUri()) || wantId.equals(treeId(perm.getUri()))) {
                return true;
            }
        }
        return false;
    }

    private static String treeId(Uri uri) {
        try {
            return DocumentsContract.getTreeDocumentId(uri);
        } catch (Exception e) {
            return uri == null ? "" : uri.toString();
        }
    }

    /**
     * Кладёт книгу в корень выбранной папки. Если файл с таким именем уже есть,
     * перезаписывает его: синхронизация хранит книги там же, где их видят
     * остальные программы.
     */
    static Uri writeBook(Context ctx, String treeUri, String filename, byte[] data)
            throws IOException {
        if (treeUri == null || treeUri.isEmpty()) {
            throw new IOException("папка с книгами не выбрана");
        }
        if (data == null || data.length == 0) {
            throw new IOException("пустой файл книги");
        }
        String name = safeFileName(filename);
        Uri tree = Uri.parse(treeUri);
        Uri existing = findChild(ctx, tree, name);
        Uri dest = existing;
        if (dest == null) {
            try {
                String rootId = DocumentsContract.getTreeDocumentId(tree);
                Uri parent = DocumentsContract.buildDocumentUriUsingTree(tree, rootId);
                dest = DocumentsContract.createDocument(
                        ctx.getContentResolver(), parent, mimeFor(name), name);
            } catch (Exception e) {
                throw new IOException("не удалось создать файл в папке книг", e);
            }
        }
        if (dest == null) {
            throw new IOException("нет права записи в папку книг");
        }
        try (OutputStream out = openWrite(ctx, dest)) {
            out.write(data);
        }
        return dest;
    }

    private static OutputStream openWrite(Context ctx, Uri dest) throws IOException {
        try {
            OutputStream out = ctx.getContentResolver().openOutputStream(dest, "wt");
            if (out != null) {
                return out;
            }
        } catch (Exception ignored) {
            // часть провайдеров принимает только режим "w"
        }
        try {
            OutputStream out = ctx.getContentResolver().openOutputStream(dest, "w");
            if (out != null) {
                return out;
            }
        } catch (Exception e) {
            throw new IOException("нет права записи в папку книг", e);
        }
        throw new IOException("нет права записи в папку книг");
    }

    private static Uri findChild(Context ctx, Uri tree, String name) {
        String rootId;
        try {
            rootId = DocumentsContract.getTreeDocumentId(tree);
        } catch (IllegalArgumentException e) {
            return null;
        }
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, rootId);
        String[] projection = {
                DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME
        };
        try (Cursor c = ctx.getContentResolver().query(children, projection, null, null, null)) {
            if (c == null) {
                return null;
            }
            while (c.moveToNext()) {
                String id = c.getString(0);
                String display = c.getString(1);
                if (id != null && name.equals(display)) {
                    return DocumentsContract.buildDocumentUriUsingTree(tree, id);
                }
            }
        } catch (Exception ignored) {
            return null;
        }
        return null;
    }

    static String safeFileName(String filename) {
        String base = filename == null ? "" : filename.trim();
        int slash = Math.max(base.lastIndexOf('/'), base.lastIndexOf('\\'));
        if (slash >= 0 && slash + 1 < base.length()) {
            base = base.substring(slash + 1);
        }
        base = base.replace("..", "_");
        if (base.isEmpty()) {
            return "book.fb2";
        }
        return base;
    }

    private static String mimeFor(String name) {
        String lower = name.toLowerCase(Locale.ROOT);
        if (lower.endsWith(".epub")) {
            return "application/epub+zip";
        }
        if (lower.endsWith(".fb2.zip") || lower.endsWith(".fbz") || lower.endsWith(".zip")) {
            return "application/zip";
        }
        if (lower.endsWith(".fb2")) {
            return "application/x-fictionbook+xml";
        }
        return "application/octet-stream";
    }

    /** Содержимое файла целиком. */
    static byte[] readAll(Context ctx, Uri uri) throws IOException {
        try {
            return readStream(ctx.getContentResolver().openInputStream(uri));
        } catch (Exception first) {
            if (uri != null && ContentResolver.SCHEME_FILE.equals(uri.getScheme())
                    && uri.getPath() != null) {
                try (InputStream in = new FileInputStream(uri.getPath())) {
                    return readStream(in);
                } catch (Exception ignored) {
                    // ниже исходная ошибка
                }
            }
            if (first instanceof IOException) {
                throw (IOException) first;
            }
            throw new IOException(first.getMessage() == null ? "нет доступа к файлу" : first.getMessage(),
                    first);
        }
    }

    private static byte[] readStream(InputStream in) throws IOException {
        if (in == null) {
            throw new IOException("нет доступа к файлу");
        }
        try (InputStream stream = in) {
            ByteArrayOutputStream bos = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = stream.read(buf)) > 0) {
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
