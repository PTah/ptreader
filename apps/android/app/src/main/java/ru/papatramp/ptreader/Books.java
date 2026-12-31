package ru.papatramp.ptreader;

import android.content.Context;
import android.net.Uri;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

/** Общий вход для FB2 и EPUB: метаданные, текст и подпись формата. */
final class Books {

    private Books() {
    }

    static boolean isBook(String name) {
        if (name == null) {
            return false;
        }
        String lower = name.toLowerCase(Locale.ROOT);
        return lower.endsWith(".fb2")
                || lower.endsWith(".epub")
                || lower.endsWith(".fb2.zip")
                || lower.endsWith(".fbz");
    }

    static boolean isEpub(String name) {
        return name != null && name.toLowerCase(Locale.ROOT).endsWith(".epub");
    }

    /** Если библиотека не передала расширение, смотрим сигнатуру файла. */
    static String guessName(Context ctx, Uri uri, String name) {
        String base = name == null || name.trim().isEmpty() ? "book" : name.trim();
        if (isBook(base)) {
            return base;
        }
        try {
            byte[] data = DocTree.readAll(ctx, uri);
            if (Fb2Zip.isZip(data)) {
                if (looksLikeEpub(data)) {
                    return stripExt(base) + ".epub";
                }
                try {
                    Fb2Zip.unwrap(data);
                    String lower = base.toLowerCase(Locale.ROOT);
                    if (lower.endsWith(".zip") || lower.endsWith(".fbz")) {
                        return base;
                    }
                    return stripExt(base) + ".fb2.zip";
                } catch (IOException ignored) {
                    return base;
                }
            }
            String head = new String(data, 0, Math.min(data.length, 256), StandardCharsets.ISO_8859_1)
                    .toLowerCase(Locale.ROOT);
            if (head.contains("fictionbook") || head.contains("<fiction")) {
                return stripExt(base) + ".fb2";
            }
        } catch (Exception ignored) {
            // имя без расширения
        }
        return base;
    }

    private static boolean looksLikeEpub(byte[] data) {
        String probe = new String(data, 0, Math.min(data.length, 256), StandardCharsets.ISO_8859_1)
                .toLowerCase(Locale.ROOT);
        return probe.contains("application/epub+zip") || probe.contains("mimetype");
    }

    private static String stripExt(String name) {
        int dot = name.lastIndexOf('.');
        return dot > 0 ? name.substring(0, dot) : name;
    }

    static String formatLabel(String name) {
        return isEpub(name) ? "EPUB" : "FB2";
    }

    static Fb2.Meta readMeta(Context ctx, Uri uri, String name) {
        if (isEpub(name)) {
            return Epub.readMeta(ctx, uri);
        }
        return Fb2.readMeta(ctx, uri);
    }

    static String load(Context ctx, Uri uri, String name, Fb2.Meta metaOut) throws IOException {
        if (isEpub(name)) {
            return Epub.load(ctx, uri, metaOut);
        }
        return Fb2.load(ctx, uri, metaOut);
    }
}
