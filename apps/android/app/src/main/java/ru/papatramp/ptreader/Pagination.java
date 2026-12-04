package ru.papatramp.ptreader;

import android.graphics.Paint;

import java.util.ArrayList;
import java.util.List;

/**
 * Разбивка текста на страницы по реальным размерам экрана.
 *
 * Строки режутся по словам (как в pt_layout.c на стороне C), страницы — по
 * высоте с учётом межстрочного интервала. Благодаря этому текст не обрезается
 * на границе экрана и не «переезжает» при смене размера шрифта.
 */
final class Pagination {

    private final List<Integer> pageStarts = new ArrayList<>();
    private final List<String> pages = new ArrayList<>();

    int count() {
        return pages.size();
    }

    String page(int index) {
        if (index < 0 || index >= pages.size()) {
            return "";
        }
        return pages.get(index);
    }

    int startOffset(int index) {
        if (index < 0 || index >= pageStarts.size()) {
            return 0;
        }
        return pageStarts.get(index);
    }

    /** Индекс страницы, содержащей смещение в исходном тексте. */
    int pageForOffset(int offset) {
        int found = 0;
        for (int i = 0; i < pageStarts.size(); i++) {
            if (pageStarts.get(i) <= offset) {
                found = i;
            } else {
                break;
            }
        }
        return found;
    }

    static Pagination build(String text, Paint paint, int width, int height) {
        Pagination result = new Pagination();
        if (text == null || text.isEmpty() || width <= 0 || height <= 0) {
            result.pages.add("");
            result.pageStarts.add(0);
            return result;
        }

        Paint.FontMetrics fm = paint.getFontMetrics();
        int lineHeight = (int) Math.ceil(fm.descent - fm.ascent + fm.leading);
        if (lineHeight < 8) {
            lineHeight = 8;
        }
        int linesPerPage = Math.max(1, height / lineHeight);

        int pos = 0;
        int length = text.length();
        int pageStart = 0;
        int linesOnPage = 0;
        StringBuilder current = new StringBuilder();

        while (pos < length) {
            int lineStart = skipSpaces(text, pos);
            if (lineStart >= length) {
                break;
            }
            int lineEnd = lineStart;
            int lastSpace = -1;

            while (lineEnd < length) {
                char c = text.charAt(lineEnd);
                if (c == '\n') {
                    break;
                }
                if (c == ' ') {
                    lastSpace = lineEnd + 1;
                }
                if (paint.measureText(text, lineStart, lineEnd + 1) > width) {
                    break;
                }
                lineEnd++;
            }

            int sliceEnd;
            int nextPos;
            if (lineEnd >= length) {
                sliceEnd = length;
                nextPos = length;
            } else if (text.charAt(lineEnd) == '\n') {
                sliceEnd = lineEnd;
                nextPos = lineEnd + 1;
            } else if (lineEnd == lineStart) {
                sliceEnd = lineStart + 1;
                nextPos = lineStart + 1;
            } else if (lastSpace > lineStart) {
                sliceEnd = lastSpace - 1;
                nextPos = skipSpaces(text, lastSpace);
            } else {
                sliceEnd = lineEnd;
                nextPos = lineEnd;
            }

            String line = text.substring(lineStart, sliceEnd).trim();
            if (linesOnPage >= linesPerPage) {
                result.pages.add(current.toString());
                result.pageStarts.add(pageStart);
                current = new StringBuilder();
                linesOnPage = 0;
                pageStart = lineStart;
            }
            if (current.length() > 0) {
                current.append('\n');
            }
            current.append(line);
            linesOnPage++;
            pos = nextPos;
        }

        result.pages.add(current.toString());
        result.pageStarts.add(pageStart);
        return result;
    }

    private static int skipSpaces(String text, int from) {
        int i = from;
        while (i < text.length()) {
            char c = text.charAt(i);
            if (c != ' ' && c != '\n' && c != '\t') {
                break;
            }
            i++;
        }
        return i;
    }
}
