package ru.papatramp.ptreader;

import android.content.Context;
import android.graphics.Bitmap;
import android.net.Uri;

import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Индекс книг: обход выбранной папки, обложки и сортировка по времени
 * изменения.
 *
 * Читаем через SAF (DocumentFile-подобный обход на DocumentsContract), потому
 * что прямой путь к /sdcard приложению недоступен.
 */
final class Library {

    static final class Book {
        Uri uri;
        String name;
        String docId = "";
        String title = "";
        String authors = "";
        String series = "";
        int seriesNum;
        long mtime;
        Bitmap cover;
    }

    /** Кэш разобранных метаданных: разбор FB2/EPUB не бесплатный. */
    private static final Map<String, Fb2.Meta> META_CACHE = new HashMap<>();

    private Library() {
    }

    static File libraryDir(Context ctx) {
        File dir = new File(ctx.getFilesDir(), "library");
        if (!dir.exists()) {
            dir.mkdirs();
        }
        return dir;
    }

    static List<Book> scan(Context ctx, String treeUri) {
        List<Book> books = new ArrayList<>();
        DocTree tree = new DocTree(ctx, treeUri);
        if (tree.valid()) {
            for (DocTree.Entry entry : tree.scan()) {
                books.add(fromUri(ctx, entry.uri, entry.name, entry.modified));
            }
        }
        // Старые скачивания могли остаться во внутренней папке. Пока их не
        // перенесли в общую папку, библиотека приложения их ещё показывает.
        File[] files = libraryDir(ctx).listFiles();
        if (files != null) {
            for (File file : files) {
                if (file.isFile() && Books.isBook(file.getName())) {
                    books.add(fromUri(ctx, Uri.fromFile(file), file.getName(), file.lastModified()));
                }
            }
        }
        Collections.sort(books, new Comparator<Book>() {
            @Override
            public int compare(Book a, Book b) {
                int byTime = Long.compare(b.mtime, a.mtime);
                return byTime != 0 ? byTime : a.title.compareToIgnoreCase(b.title);
            }
        });
        return books;
    }

    private static Book fromUri(Context ctx, Uri uri, String name, long mtime) {
        Book book = new Book();
        book.uri = uri;
        book.name = name;
        book.mtime = mtime;
        Fb2.Meta meta = meta(ctx, uri, name);
        book.title = meta.title.isEmpty() ? stripExt(name) : meta.title;
        StringBuilder names = new StringBuilder();
        for (String a : meta.authors) {
            if (names.length() > 0) {
                names.append(", ");
            }
            names.append(a);
        }
        book.authors = names.length() > 0 ? names.toString() : "Неизвестный автор";
        book.series = meta.series;
        book.seriesNum = meta.seriesNum;
        book.cover = meta.cover;
        book.docId = DocId.shortKey(uri.toString());
        return book;
    }

    /** Переносит книги из внутренней папки приложения в выбранную общую папку. */
    static void exportPrivateBooks(Context ctx, String treeUri) throws java.io.IOException {
        File[] files = libraryDir(ctx).listFiles();
        if (files == null) {
            return;
        }
        Set<String> sharedIds = new HashSet<>();
        DocTree tree = new DocTree(ctx, treeUri);
        if (tree.valid()) {
            for (DocTree.Entry entry : tree.scan()) {
                try {
                    byte[] data = DocTree.readAll(ctx, entry.uri);
                    sharedIds.add(DocId.fromBytes(data, entry.name));
                } catch (Exception ignored) {
                    // файл общей папки не прочитался — внутреннюю копию не удаляем по этому id
                }
            }
        }
        for (File file : files) {
            if (!file.isFile() || !Books.isBook(file.getName())) {
                continue;
            }
            byte[] data;
            try (java.io.FileInputStream in = new java.io.FileInputStream(file)) {
                data = readFully(in);
            }
            String id = DocId.fromBytes(data, file.getName());
            if (!sharedIds.contains(id)) {
                DocTree.writeBook(ctx, treeUri, file.getName(), data);
                sharedIds.add(id);
            }
            if (!file.delete()) {
                file.deleteOnExit();
            }
        }
    }

    private static byte[] readFully(java.io.InputStream in) throws java.io.IOException {
        java.io.ByteArrayOutputStream bos = new java.io.ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int n;
        while ((n = in.read(buf)) > 0) {
            bos.write(buf, 0, n);
        }
        return bos.toByteArray();
    }

    static Set<String> localDocIds(Context ctx, String treeUri) {
        Set<String> ids = new HashSet<>();
        for (Book book : scan(ctx, treeUri)) {
            ids.add(docIdFor(ctx, book));
        }
        return ids;
    }

    private static Fb2.Meta meta(Context ctx, Uri uri, String name) {
        String key = uri.toString();
        Fb2.Meta cached = META_CACHE.get(key);
        if (cached != null) {
            return cached;
        }
        Fb2.Meta meta = Books.readMeta(ctx, uri, name);
        if (META_CACHE.size() > 4000) {
            META_CACHE.clear();
        }
        META_CACHE.put(key, meta);
        return meta;
    }

    static void clearCache() {
        META_CACHE.clear();
    }

    /** Точный document_id: считается по содержимому, как в ядре на C. */
    static String docIdFor(Context ctx, Book book) {
        if (book.docId != null && book.docId.startsWith("fnv1a-")) {
            return book.docId;
        }
        try {
            byte[] data = DocTree.readAll(ctx, book.uri);
            book.docId = DocId.fromBytes(data, book.name);
        } catch (Exception e) {
            book.docId = DocId.shortKey(book.uri.toString());
        }
        return book.docId;
    }

    static Bitmap cover(Book book) {
        return book.cover;
    }

    /** Последняя открытая книга. Сверяем по URI, а точный docId досчитывается
     * при открытии — иначе пришлось бы читать все файлы при старте. */
    static Book findByUri(List<Book> books, String uri) {
        if (uri == null || uri.isEmpty() || books == null) {
            return null;
        }
        for (Book book : books) {
            if (book.uri != null && uri.equals(book.uri.toString())) {
                return book;
            }
        }
        return null;
    }

    static Book findByDocId(Context ctx, List<Book> books, String docId) {
        if (docId == null || docId.isEmpty()) {
            return null;
        }
        for (Book b : books) {
            if (docId.equals(b.docId)) {
                return b;
            }
        }
        if (docId.startsWith("fnv1a-")) {
            for (Book b : books) {
                if (docId.equals(docIdFor(ctx, b))) {
                    return b;
                }
            }
        }
        for (Book b : books) {
            if (DocId.shortKey(b.uri.toString()).equals(docId)) {
                return b;
            }
        }
        return null;
    }

    private static String stripExt(String name) {
        int dot = name.lastIndexOf('.');
        return dot > 0 ? name.substring(0, dot) : name;
    }
}
