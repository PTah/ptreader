package ru.papatramp.ptreader;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.util.Base64;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Разбор FB2: название, авторы, обложка и текст.
 *
 * Повторяет поведение ядра на C (pt_fb2_meta.c, pt_fb2_cover.c, pt_fb2_text.c):
 * авторы берутся только из title-info, чтобы не дублироваться из document-info,
 * а пробелы между тегами схлопываются — иначе текст разъезжается пустыми
 * строками.
 */
final class Fb2 {

    static final class Meta {
        String title = "";
        String series = ""; /* имя без номера тома */
        int seriesNum;
        final List<String> authors = new ArrayList<>();
        Bitmap cover;
    }

    private static final Pattern TITLE_INFO =
            Pattern.compile("<title-info[^>]*>(.*?)</title-info>", Pattern.DOTALL);
    private static final Pattern TITLE =
            Pattern.compile("<book-title[^>]*>(.*?)</book-title>", Pattern.DOTALL);
    private static final Pattern AUTHOR =
            Pattern.compile("<author[^>]*>(.*?)</author>", Pattern.DOTALL);
    private static final Pattern FIRST =
            Pattern.compile("<first-name[^>]*>(.*?)</first-name>", Pattern.DOTALL);
    private static final Pattern LAST =
            Pattern.compile("<last-name[^>]*>(.*?)</last-name>", Pattern.DOTALL);
    private static final Pattern MIDDLE =
            Pattern.compile("<middle-name[^>]*>(.*?)</middle-name>", Pattern.DOTALL);
    private static final Pattern NICK =
            Pattern.compile("<nickname[^>]*>(.*?)</nickname>", Pattern.DOTALL);
    private static final Pattern COVERPAGE =
            Pattern.compile("<coverpage[^>]*>(.*?)</coverpage>", Pattern.DOTALL);
    private static final Pattern HREF = Pattern.compile("href\\s*=\\s*\"#([^\"]+)\"");
    private static final Pattern BINARY = Pattern.compile(
            "<binary[^>]*id\\s*=\\s*\"([^\"]+)\"[^>]*>(.*?)</binary>", Pattern.DOTALL);
    private static final Pattern BODY = Pattern.compile("<body[^>]*>(.*?)</body>", Pattern.DOTALL);
    private static final Pattern BLOCK_END =
            Pattern.compile("</(p|v|subtitle|text-author|title|section)>", Pattern.CASE_INSENSITIVE);
    private static final Pattern TAG = Pattern.compile("<[^>]+>");

    private Fb2() {
    }

    /** Читает файл по URI и возвращает разобранный текст (с обложкой в Meta). */
    static String load(Context ctx, android.net.Uri uri, Meta metaOut) throws IOException {
        byte[] data = DocTree.readAll(ctx, uri);
        String xml = new String(data, StandardCharsets.UTF_8);
        if (metaOut != null) {
            fillMeta(xml, metaOut);
        }
        return extractBody(xml);
    }

    static Meta readMeta(Context ctx, android.net.Uri uri) {
        Meta meta = new Meta();
        try {
            byte[] data = DocTree.readAll(ctx, uri);
            fillMeta(new String(data, StandardCharsets.UTF_8), meta);
        } catch (IOException ignored) {
            // останутся пустые поля, интерфейс покажет имя файла
        }
        return meta;
    }

    private static void fillMeta(String xml, Meta meta) {
        String scope = xml;
        Matcher ti = TITLE_INFO.matcher(xml);
        if (ti.find()) {
            scope = ti.group(1);
        }
        Matcher t = TITLE.matcher(scope);
        if (t.find()) {
            meta.title = unescape(t.group(1)).trim();
        }
        // Серия: <sequence name="..." number="..."/>
        Matcher seq = Pattern.compile("<sequence[^>]*>").matcher(scope);
        if (seq.find()) {
            String tag = seq.group();
            Matcher nm = Pattern.compile("name\\s*=\\s*\"([^\"]*)\"").matcher(tag);
            String number = "";
            Matcher num = Pattern.compile("number\\s*=\\s*\"([^\"]*)\"").matcher(tag);
            if (num.find()) {
                number = num.group(1).trim();
            }
            if (nm.find()) {
                String name = unescape(nm.group(1)).trim();
                if (name.length() >= 2
                        && ((name.startsWith("\"") && name.endsWith("\""))
                                || (name.startsWith("'") && name.endsWith("'")))) {
                    name = name.substring(1, name.length() - 1).trim();
                }
                meta.series = name;
                if (!number.isEmpty()) {
                    try {
                        meta.seriesNum = Integer.parseInt(number.trim());
                    } catch (NumberFormatException ignored) {
                        meta.seriesNum = 0;
                    }
                }
            }
        }
        Matcher a = AUTHOR.matcher(scope);
        while (a.find()) {
            String block = a.group(1);
            String given = firstGroup(FIRST, block);
            String family = firstGroup(LAST, block);
            String middle = firstGroup(MIDDLE, block);
            String nick = firstGroup(NICK, block);
            StringBuilder name = new StringBuilder();
            if (!given.isEmpty() || !family.isEmpty()) {
                if (!given.isEmpty()) {
                    name.append(given);
                }
                if (!middle.isEmpty()) {
                    if (name.length() > 0) {
                        name.append(' ');
                    }
                    name.append(middle);
                }
                if (!family.isEmpty()) {
                    if (name.length() > 0) {
                        name.append(' ');
                    }
                    name.append(family);
                }
            } else if (!nick.isEmpty()) {
                name.append(nick);
            }
            String value = name.toString().trim();
            if (!value.isEmpty() && !meta.authors.contains(value)) {
                // Один и тот же человек в разном порядке слов (ФИО и ФИ) —
                // это дубль, а не два автора. Сравниваем по множеству слов.
                boolean duplicate = false;
                for (String existing : meta.authors) {
                    if (samePerson(existing, value)) {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate) {
                    meta.authors.add(value);
                }
            }
        }
        meta.cover = readCover(xml);
    }

    /** Совпадение по набору слов без учёта регистра и порядка. */
    private static boolean samePerson(String a, String b) {
        String[] wa = a.toLowerCase(java.util.Locale.ROOT).split("[\\s.,]+");
        String[] wb = b.toLowerCase(java.util.Locale.ROOT).split("[\\s.,]+");
        java.util.Set<String> sa = new java.util.HashSet<>();
        for (String w : wa) {
            if (!w.isEmpty()) {
                sa.add(w);
            }
        }
        int common = 0;
        java.util.Set<String> sb = new java.util.HashSet<>();
        for (String w : wb) {
            if (w.isEmpty()) {
                continue;
            }
            sb.add(w);
            if (sa.contains(w)) {
                common++;
            }
        }
        if (sa.isEmpty() || sb.isEmpty()) {
            return false;
        }
        // совпали все слова одного из вариантов — это один человек
        return common == sa.size() || common == sb.size();
    }

    private static String extractBody(String xml) {
        Matcher body = BODY.matcher(xml);
        String inner = body.find() ? body.group(1) : xml;
        inner = BLOCK_END.matcher(inner).replaceAll("\n");
        inner = TAG.matcher(inner).replaceAll("");
        inner = unescape(inner);

        // Пробельный «воздух» между тегами схлопываем, абзацы оставляем.
        String[] lines = inner.split("\n");
        StringBuilder out = new StringBuilder(inner.length());
        boolean pendingBlank = false;
        for (String line : lines) {
            String trimmed = line.replace('\u00A0', ' ').trim().replaceAll("[ \\t]{2,}", " ");
            if (trimmed.isEmpty()) {
                pendingBlank = out.length() > 0;
                continue;
            }
            if (pendingBlank) {
                out.append("\n\n");
                pendingBlank = false;
            } else if (out.length() > 0) {
                out.append('\n');
            }
            out.append(trimmed);
        }
        return out.toString();
    }

    private static Bitmap readCover(String xml) {
        String id = null;
        Matcher cp = COVERPAGE.matcher(xml);
        if (cp.find()) {
            Matcher href = HREF.matcher(cp.group(1));
            if (href.find()) {
                id = href.group(1);
            }
        }
        String chosen = null;
        Matcher bin = BINARY.matcher(xml);
        while (bin.find()) {
            if (id == null || id.equals(bin.group(1))) {
                chosen = bin.group(2);
                if (id != null) {
                    break;
                }
            }
        }
        if (chosen == null) {
            return null;
        }
        try {
            byte[] bytes = Base64.decode(chosen.replaceAll("\\s", ""), Base64.DEFAULT);
            return BitmapFactory.decodeByteArray(bytes, 0, bytes.length);
        } catch (IllegalArgumentException e) {
            return null;
        }
    }

    private static String firstGroup(Pattern p, String text) {
        Matcher m = p.matcher(text);
        return m.find() ? unescape(m.group(1)).trim() : "";
    }

    static String unescape(String s) {
        return s.replace("&lt;", "<")
                .replace("&gt;", ">")
                .replace("&quot;", "\"")
                .replace("&apos;", "'")
                .replace("&nbsp;", " ")
                .replace("&#160;", " ")
                .replace("&amp;", "&");
    }
}
