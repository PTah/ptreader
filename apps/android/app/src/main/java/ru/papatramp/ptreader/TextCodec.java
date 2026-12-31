package ru.papatramp.ptreader;

import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.Charset;
import java.nio.charset.CharsetDecoder;
import java.nio.charset.CodingErrorAction;
import java.nio.charset.StandardCharsets;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Декодирование FB2/EPUB: UTF-8, UTF-16 и windows-1251.
 *
 * В русской библиотеке часть файлов объявляет windows-1251 или врёт
 * encoding="utf-8". Если читать всё как UTF-8, название и текст становятся
 * кракозябрами и в списке, и на странице.
 */
final class TextCodec {

    private static final Pattern XML_ENCODING =
            Pattern.compile("encoding\\s*=\\s*[\"']([^\"']+)[\"']", Pattern.CASE_INSENSITIVE);
    private static final Pattern HTML_CHARSET =
            Pattern.compile("charset\\s*=\\s*[\"']?([\\w\\-]+)", Pattern.CASE_INSENSITIVE);
    private static final Charset CP1251 = charset("windows-1251", "Cp1251");

    private TextCodec() {
    }

    static String decodeMarkup(byte[] data) {
        if (data == null || data.length == 0) {
            return "";
        }
        if (data.length >= 3
                && (data[0] & 0xFF) == 0xEF
                && (data[1] & 0xFF) == 0xBB
                && (data[2] & 0xFF) == 0xBF) {
            return decodeWith(data, 3, StandardCharsets.UTF_8);
        }
        if (data.length >= 2 && (data[0] & 0xFF) == 0xFF && (data[1] & 0xFF) == 0xFE) {
            return decodeWith(data, 2, StandardCharsets.UTF_16LE);
        }
        if (data.length >= 2 && (data[0] & 0xFF) == 0xFE && (data[1] & 0xFF) == 0xFF) {
            return decodeWith(data, 2, StandardCharsets.UTF_16BE);
        }

        String declared = declaredCharset(data);
        if (declared != null) {
            Charset charset = charset(declared, null);
            if (charset != null) {
                String text = decodeWith(data, 0, charset);
                if (StandardCharsets.UTF_8.equals(charset) && looksBrokenUtf8(data, text)) {
                    return decodeWith(data, 0, CP1251);
                }
                return text;
            }
        }
        if (isValidUtf8(data)) {
            return decodeWith(data, 0, StandardCharsets.UTF_8);
        }
        return decodeWith(data, 0, CP1251);
    }

    private static String declaredCharset(byte[] data) {
        int n = Math.min(data.length, 280);
        String head = new String(data, 0, n, StandardCharsets.ISO_8859_1);
        Matcher xml = XML_ENCODING.matcher(head);
        if (xml.find()) {
            return xml.group(1).trim();
        }
        Matcher html = HTML_CHARSET.matcher(head);
        if (html.find()) {
            return html.group(1).trim();
        }
        return null;
    }

    private static boolean looksBrokenUtf8(byte[] data, String decoded) {
        if (decoded.indexOf('\uFFFD') >= 0) {
            return true;
        }
        return !isValidUtf8(data);
    }

    static boolean isValidUtf8(byte[] data) {
        CharsetDecoder decoder = StandardCharsets.UTF_8.newDecoder()
                .onMalformedInput(CodingErrorAction.REPORT)
                .onUnmappableCharacter(CodingErrorAction.REPORT);
        try {
            decoder.decode(ByteBuffer.wrap(data));
            return true;
        } catch (CharacterCodingException e) {
            return false;
        }
    }

    private static String decodeWith(byte[] data, int offset, Charset charset) {
        return new String(data, offset, data.length - offset, charset);
    }

    private static Charset charset(String name, String fallback) {
        if (name != null) {
            String normalized = name.trim();
            if ("utf8".equalsIgnoreCase(normalized)) {
                return StandardCharsets.UTF_8;
            }
            if ("cp1251".equalsIgnoreCase(normalized)
                    || "windows1251".equalsIgnoreCase(normalized)
                    || "windows-1251".equalsIgnoreCase(normalized)) {
                return CP1251 != null ? CP1251 : Charset.forName("windows-1251");
            }
            try {
                return Charset.forName(normalized);
            } catch (Exception ignored) {
                // неизвестное имя — пробуем запасной вариант
            }
        }
        if (fallback != null) {
            try {
                return Charset.forName(fallback);
            } catch (Exception ignored) {
                return StandardCharsets.UTF_8;
            }
        }
        return null;
    }
}
