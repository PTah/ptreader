package ru.papatramp.ptreader;

import android.content.Context;
import android.graphics.Bitmap;
import android.net.Uri;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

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

    /** Кэш разобранных метаданных: разбор FB2 не бесплатный. */
    private static final Map<String, Fb2.Meta> META_CACHE = new HashMap<>();

    private Library() {
    }

    static List<Book> scan(Context ctx, String treeUri) {
        List<Book> books = new ArrayList<>();
        DocTree tree = new DocTree(ctx, treeUri);
        if (!tree.valid()) {
            return books;
        }
        for (DocTree.Entry entry : tree.scan()) {
            Book book = new Book();
            book.uri = entry.uri;
            book.name = entry.name;
            book.mtime = entry.modified;
            Fb2.Meta meta = meta(ctx, entry.uri);
            book.title = meta.title.isEmpty() ? stripExt(entry.name) : meta.title;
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
            book.docId = DocId.shortKey(entry.uri.toString());
            books.add(book);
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

    private static Fb2.Meta meta(Context ctx, Uri uri) {
        String key = uri.toString();
        Fb2.Meta cached = META_CACHE.get(key);
        if (cached != null) {
            return cached;
        }
        Fb2.Meta meta = Fb2.readMeta(ctx, uri);
        if (META_CACHE.size() > 200) {
            META_CACHE.clear();
        }
        META_CACHE.put(key, meta);
        return meta;
    }

    /** Точный document_id: считается по содержимому, как в ядре на C. */
    static String docIdFor(Context ctx, Book book) {
        if (book.docId.length() == 16) {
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
    static Book findByDocId(Context ctx, List<Book> books, String docId) {
        if (docId == null || docId.isEmpty()) {
            return null;
        }
        for (Book b : books) {
            if (b.docId.equals(docId)) {
                return b;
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
