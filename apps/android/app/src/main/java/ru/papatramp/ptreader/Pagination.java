package ru.papatramp.ptreader;

import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;

import java.util.ArrayList;
import java.util.List;

/**
 * Разбивка текста на страницы тем же StaticLayout, которым рисует TextView.
 *
 * Страница — кусок исходного текста между началами строк. Так после смены
 * шрифта строки не переносятся второй раз и не уезжают за край экрана.
 */
final class Pagination {

    private final List<Integer> pageStarts = new ArrayList<>();
    private final List<Integer> pageEnds = new ArrayList<>();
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
        if (found < pageEnds.size() && offset >= pageEnds.get(found)
                && found + 1 < pageStarts.size()) {
            return found + 1;
        }
        return found;
    }

    static Pagination build(String text, TextPaint paint, int width, int height,
            float spacingAdd, float spacingMult) {
        Pagination result = new Pagination();
        if (text == null || text.isEmpty() || width <= 0 || height <= 0 || paint == null) {
            result.pages.add("");
            result.pageStarts.add(0);
            result.pageEnds.add(0);
            return result;
        }

        StaticLayout layout = StaticLayout.Builder
                .obtain(text, 0, text.length(), paint, width)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                .setLineSpacing(spacingAdd, spacingMult)
                .setIncludePad(false)
                .setBreakStrategy(Layout.BREAK_STRATEGY_SIMPLE)
                .setHyphenationFrequency(Layout.HYPHENATION_FREQUENCY_NONE)
                .build();

        int lineCount = layout.getLineCount();
        int line = 0;
        while (line < lineCount) {
            int first = line;
            int top = layout.getLineTop(first);
            line++;
            while (line < lineCount
                    && layout.getLineBottom(line) - top <= height) {
                line++;
            }
            int start = layout.getLineStart(first);
            int end = layout.getLineEnd(line - 1);
            if (end < start) {
                end = start;
            }
            result.pageStarts.add(start);
            result.pageEnds.add(end);
            result.pages.add(text.substring(start, Math.min(end, text.length())));
        }
        if (result.pages.isEmpty()) {
            result.pages.add("");
            result.pageStarts.add(0);
            result.pageEnds.add(0);
        }
        return result;
    }
}
