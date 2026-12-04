package ru.papatramp.ptreader;

import java.io.InputStream;
import java.security.MessageDigest;

/**
 * Идентификатор книги, совпадающий с тем, что считает ядро на C.
 *
 * Формула продублирована из src/sync/pt_docid.c: FNV-1a по началу, середине и
 * концу файла, затем имя файла и размер. Без совпадения прогресс, отправленный
 * с телефона, не совпадёт с прогрессом ридера.
 */
final class DocId {

    private static final long FNV_OFFSET = -3750763034362895579L; /* 14695981039346656037 */
    private static final long FNV_PRIME = 1099511628211L;
    private static final int SAMPLE = 4096;

    private DocId() {
    }

    /** По уже прочитанным данным — так же, как считает C для файла на диске. */
    static String fromBytes(byte[] data, String fileName) {
        long size = data.length;
        long hash = FNV_OFFSET;
        hash = update(hash, data, 0, Math.min(SAMPLE, data.length));
        if (size > (long) SAMPLE * 2L) {
            int mid = (int) (size / 2);
            hash = update(hash, data, mid, Math.min(SAMPLE, data.length - mid));
        }
        if (size > SAMPLE) {
            int tail = (int) (size - SAMPLE);
            hash = update(hash, data, tail, Math.min(SAMPLE, data.length - tail));
        }
        byte[] name = fileName.getBytes(java.nio.charset.StandardCharsets.UTF_8);
        hash = update(hash, name, 0, name.length);
        hash ^= size;
        return String.format(java.util.Locale.US, "fnv1a-%016x", hash);
    }

    private static long update(long hash, byte[] data, int offset, int len) {
        long h = hash;
        for (int i = offset; i < offset + len; i++) {
            h ^= (data[i] & 0xFF);
            h *= FNV_PRIME;
        }
        return h;
    }

    /** Короткий ключ для хранения кэша по URI. */
    static String shortKey(String uri) {
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-1");
            byte[] d = md.digest(uri.getBytes(java.nio.charset.StandardCharsets.UTF_8));
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 8; i++) {
                sb.append(String.format("%02x", d[i]));
            }
            return sb.toString();
        } catch (Exception e) {
            return Integer.toHexString(uri.hashCode());
        }
    }

    static byte[] readStream(InputStream in, int limit) throws java.io.IOException {
        java.io.ByteArrayOutputStream bos = new java.io.ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int total = 0;
        int n;
        while ((n = in.read(buf)) > 0) {
            if (limit > 0 && total + n > limit) {
                bos.write(buf, 0, Math.max(0, limit - total));
                break;
            }
            bos.write(buf, 0, n);
            total += n;
        }
        return bos.toByteArray();
    }
}
