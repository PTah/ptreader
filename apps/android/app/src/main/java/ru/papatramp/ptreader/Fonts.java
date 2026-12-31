package ru.papatramp.ptreader;

import android.graphics.Typeface;

/** Гарнитуры чтения: системные семейства Android, кириллица есть у всех. */
final class Fonts {

    static final int SYSTEM = 0;
    static final int SERIF = 1;
    static final int SANS = 2;
    static final int MONO = 3;
    static final int COUNT = 4;

    private Fonts() {
    }

    static int clamp(int face) {
        if (face < 0 || face >= COUNT) {
            return SYSTEM;
        }
        return face;
    }

    static String label(int face) {
        switch (clamp(face)) {
        case SERIF:
            return "С засечками";
        case SANS:
            return "Без засечек";
        case MONO:
            return "Моноширинный";
        default:
            return "Системный";
        }
    }

    static Typeface typeface(int face) {
        switch (clamp(face)) {
        case SERIF:
            return Typeface.SERIF;
        case SANS:
            return Typeface.SANS_SERIF;
        case MONO:
            return Typeface.MONOSPACE;
        default:
            return Typeface.DEFAULT;
        }
    }
}
