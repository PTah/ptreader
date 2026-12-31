package ru.papatramp.ptreader;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.net.Uri;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Разбор EPUB: ZIP + container.xml + OPF + главы spine.
 *
 * Текст собирается в том же виде, что и FB2: абзацы через перевод строки,
 * чтобы Pagination и document_id работали без отдельной ветки чтения.
 */
final class Epub {

    private static final Pattern ROOTFILE =
            Pattern.compile("full-path\\s*=\\s*\"([^\"]+)\"", Pattern.CASE_INSENSITIVE);
    private static final Pattern TITLE =
            Pattern.compile("<dc:title[^>]*>(.*?)</dc:title>",
                    Pattern.CASE_INSENSITIVE | Pattern.DOTALL);
    private static final Pattern CREATOR =
            Pattern.compile("<dc:creator[^>]*>(.*?)</dc:creator>",
                    Pattern.CASE_INSENSITIVE | Pattern.DOTALL);
    private static final Pattern META_COVER =
            Pattern.compile("<meta[^>]*name\\s*=\\s*\"cover\"[^>]*content\\s*=\\s*\"([^\"]+)\"",
                    Pattern.CASE_INSENSITIVE);
    private static final Pattern META_COVER_REV =
            Pattern.compile("<meta[^>]*content\\s*=\\s*\"([^\"]+)\"[^>]*name\\s*=\\s*\"cover\"",
                    Pattern.CASE_INSENSITIVE);
    private static final Pattern ITEM =
            Pattern.compile("<item\\b([^>]*)/?>", Pattern.CASE_INSENSITIVE);
    private static final Pattern ITEMREF =
            Pattern.compile("<itemref\\b([^>]*)/?>", Pattern.CASE_INSENSITIVE);
    private static final Pattern ATTR_ID =
            Pattern.compile("\\bid\\s*=\\s*\"([^\"]+)\"", Pattern.CASE_INSENSITIVE);
    private static final Pattern ATTR_HREF =
            Pattern.compile("\\bhref\\s*=\\s*\"([^\"]+)\"", Pattern.CASE_INSENSITIVE);
    private static final Pattern ATTR_PROPS =
            Pattern.compile("\\bproperties\\s*=\\s*\"([^\"]+)\"", Pattern.CASE_INSENSITIVE);
    private static final Pattern ATTR_IDREF =
            Pattern.compile("\\bidref\\s*=\\s*\"([^\"]+)\"", Pattern.CASE_INSENSITIVE);
    private static final Pattern BLOCK_END = Pattern.compile(
            "</(p|div|h1|h2|h3|h4|h5|h6|li|tr|section|article|blockquote)>",
            Pattern.CASE_INSENSITIVE);
    private static final Pattern BR = Pattern.compile("<br\\s*/?>", Pattern.CASE_INSENSITIVE);
    private static final Pattern TAG = Pattern.compile("<[^>]+>");
    private static final Pattern HEX_ENTITY = Pattern.compile("&#x([0-9a-fA-F]+);");
    private static final Pattern SCRIPT =
            Pattern.compile("<(script|style)[^>]*>.*?</\\1>",
                    Pattern.CASE_INSENSITIVE | Pattern.DOTALL);

    private Epub() {
    }

    static String load(Context ctx, Uri uri, Fb2.Meta metaOut) throws IOException {
        Package pkg = open(DocTree.readAll(ctx, uri));
        if (metaOut != null) {
            fillMeta(pkg, metaOut);
        }
        return extractText(pkg);
    }

    static Fb2.Meta readMeta(Context ctx, Uri uri) {
        Fb2.Meta meta = new Fb2.Meta();
        try {
            fillMeta(open(DocTree.readAll(ctx, uri)), meta);
        } catch (Exception ignored) {
            // пустые поля: интерфейс покажет имя файла
        }
        return meta;
    }

    private static final class Package {
        final Map<String, byte[]> files;
        final String opfPath;
        final String opf;
        final String opfDir;

        Package(Map<String, byte[]> files, String opfPath, String opf) {
            this.files = files;
            this.opfPath = opfPath;
            this.opf = opf;
            int slash = opfPath.lastIndexOf('/');
            this.opfDir = slash >= 0 ? opfPath.substring(0, slash + 1) : "";
        }
    }

    private static Package open(byte[] data) throws IOException {
        Map<String, byte[]> files = unzip(data);
        byte[] container = find(files, "META-INF/container.xml");
        if (container == null) {
            throw new IOException("нет META-INF/container.xml");
        }
        Matcher root = ROOTFILE.matcher(decodeText(container));
        if (!root.find()) {
            throw new IOException("в container.xml нет rootfile");
        }
        String opfPath = normalize(root.group(1));
        byte[] opfBytes = find(files, opfPath);
        if (opfBytes == null) {
            throw new IOException("нет OPF: " + opfPath);
        }
        return new Package(files, opfPath, decodeText(opfBytes));
    }

    private static void fillMeta(Package pkg, Fb2.Meta meta) {
        Matcher title = TITLE.matcher(pkg.opf);
        if (title.find()) {
            meta.title = htmlText(title.group(1)).trim();
        }
        Matcher creator = CREATOR.matcher(pkg.opf);
        while (creator.find()) {
            String name = htmlText(creator.group(1)).trim();
            if (!name.isEmpty() && !meta.authors.contains(name)) {
                meta.authors.add(name);
            }
        }
        meta.cover = readCover(pkg);
    }

    private static String extractText(Package pkg) {
        Map<String, String> hrefById = manifest(pkg.opf);
        StringBuilder out = new StringBuilder();
        Matcher spine = ITEMREF.matcher(pkg.opf);
        while (spine.find()) {
            String idref = attr(ATTR_IDREF, spine.group(1));
            if (idref.isEmpty()) {
                continue;
            }
            String href = hrefById.get(idref);
            if (href == null) {
                continue;
            }
            byte[] chapter = find(pkg.files, resolve(pkg.opfDir, href));
            if (chapter == null) {
                continue;
            }
            String text = htmlToPlain(decodeText(chapter));
            if (text.isEmpty()) {
                continue;
            }
            if (out.length() > 0) {
                out.append("\n\n");
            }
            out.append(text);
        }
        return out.toString();
    }

    private static Bitmap readCover(Package pkg) {
        String coverId = "";
        Matcher cover = META_COVER.matcher(pkg.opf);
        if (cover.find()) {
            coverId = cover.group(1);
        } else {
            Matcher rev = META_COVER_REV.matcher(pkg.opf);
            if (rev.find()) {
                coverId = rev.group(1);
            }
        }
        String href = null;
        Matcher item = ITEM.matcher(pkg.opf);
        while (item.find()) {
            String attrs = item.group(1);
            String id = attr(ATTR_ID, attrs);
            String itemHref = attr(ATTR_HREF, attrs);
            String props = attr(ATTR_PROPS, attrs).toLowerCase(Locale.ROOT);
            if (props.contains("cover-image") && !itemHref.isEmpty()) {
                href = itemHref;
                break;
            }
            if (!coverId.isEmpty() && coverId.equals(id) && !itemHref.isEmpty()) {
                href = itemHref;
            }
        }
        if (href == null) {
            return null;
        }
        byte[] image = find(pkg.files, resolve(pkg.opfDir, href));
        if (image == null) {
            return null;
        }
        return BitmapFactory.decodeByteArray(image, 0, image.length);
    }

    private static Map<String, String> manifest(String opf) {
        Map<String, String> hrefById = new HashMap<>();
        Matcher item = ITEM.matcher(opf);
        while (item.find()) {
            String attrs = item.group(1);
            String id = attr(ATTR_ID, attrs);
            String href = attr(ATTR_HREF, attrs);
            if (!id.isEmpty() && !href.isEmpty()) {
                hrefById.put(id, href);
            }
        }
        return hrefById;
    }

    static String htmlToPlain(String html) {
        String inner = SCRIPT.matcher(html).replaceAll("");
        inner = BR.matcher(inner).replaceAll("\n");
        inner = BLOCK_END.matcher(inner).replaceAll("\n");
        inner = TAG.matcher(inner).replaceAll("");
        inner = htmlText(inner);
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

    private static String htmlText(String raw) {
        String s = Fb2.unescape(raw);
        s = s.replace("&#160;", " ")
                .replace("&nbsp;", " ")
                .replace("&mdash;", "—")
                .replace("&ndash;", "–")
                .replace("&laquo;", "«")
                .replace("&raquo;", "»")
                .replace("&hellip;", "…")
                .replace("&shy;", "");
        s = replaceEntities(HEX_ENTITY, s, 16);
        s = replaceEntities(Pattern.compile("&#(\\d+);"), s, 10);
        return TAG.matcher(s).replaceAll("");
    }

    private static String replaceEntities(Pattern pattern, String raw, int radix) {
        Matcher num = pattern.matcher(raw);
        StringBuffer buf = new StringBuffer();
        while (num.find()) {
            try {
                int code = Integer.parseInt(num.group(1), radix);
                num.appendReplacement(buf, Matcher.quoteReplacement(String.valueOf((char) code)));
            } catch (Exception e) {
                num.appendReplacement(buf, "");
            }
        }
        num.appendTail(buf);
        return buf.toString();
    }

    static String decodeText(byte[] data) {
        return TextCodec.decodeMarkup(data);
    }

    private static Map<String, byte[]> unzip(byte[] data) throws IOException {
        Map<String, byte[]> files = new HashMap<>();
        try (ZipInputStream zip = new ZipInputStream(new ByteArrayInputStream(data))) {
            ZipEntry entry;
            byte[] buf = new byte[8192];
            while ((entry = zip.getNextEntry()) != null) {
                if (entry.isDirectory()) {
                    continue;
                }
                String name = normalize(entry.getName());
                if (name.contains("..")) {
                    continue;
                }
                ByteArrayOutputStream bos = new ByteArrayOutputStream();
                int n;
                while ((n = zip.read(buf)) > 0) {
                    bos.write(buf, 0, n);
                }
                files.put(name, bos.toByteArray());
            }
        }
        return files;
    }

    private static byte[] find(Map<String, byte[]> files, String path) {
        String key = normalize(path);
        byte[] direct = files.get(key);
        if (direct != null) {
            return direct;
        }
        for (Map.Entry<String, byte[]> e : files.entrySet()) {
            if (e.getKey().equalsIgnoreCase(key)) {
                return e.getValue();
            }
        }
        return null;
    }

    private static String resolve(String baseDir, String href) {
        String path = href;
        int hash = path.indexOf('#');
        if (hash >= 0) {
            path = path.substring(0, hash);
        }
        path = urlDecode(path);
        if (path.startsWith("/")) {
            return normalize(path.substring(1));
        }
        return normalize(baseDir + path);
    }

    private static String normalize(String path) {
        String p = path.replace('\\', '/');
        while (p.startsWith("./")) {
            p = p.substring(2);
        }
        String[] parts = p.split("/");
        List<String> out = new ArrayList<>();
        for (String part : parts) {
            if (part.isEmpty() || ".".equals(part)) {
                continue;
            }
            if ("..".equals(part)) {
                if (!out.isEmpty()) {
                    out.remove(out.size() - 1);
                }
                continue;
            }
            out.add(part);
        }
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < out.size(); i++) {
            if (i > 0) {
                sb.append('/');
            }
            sb.append(out.get(i));
        }
        return sb.toString();
    }

    private static String urlDecode(String value) {
        try {
            return java.net.URLDecoder.decode(value, "UTF-8");
        } catch (Exception e) {
            return value;
        }
    }

    private static String attr(Pattern pattern, String attrs) {
        Matcher m = pattern.matcher(attrs);
        return m.find() ? m.group(1) : "";
    }
}
