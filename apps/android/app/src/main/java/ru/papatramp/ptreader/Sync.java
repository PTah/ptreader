package ru.papatramp.ptreader;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;

/**
 * Клиент ptsync. Только HTTPS — как и в десктопной версии, открытый http://
 * не используется.
 */
final class Sync {

    private static final int TIMEOUT = 12000;

    static final class Progress {
        String docId = "";
        double percentage;
        int page;
        long updatedAt;

        boolean isNewerThan(long other) {
            return updatedAt > other;
        }
    }

    private Sync() {
    }

    /** Проверка живости сервера. Возвращает null при успехе, иначе описание ошибки. */
    static String check(Prefs prefs) {
        try {
            JSONObject res = request("GET", prefs, "/v1/health", null);
            return res != null && res.optBoolean("ok") ? null : "сервер ответил ошибкой";
        } catch (IOException | JSONException e) {
            return e.getMessage() == null ? e.toString() : e.getMessage();
        }
    }

    static boolean push(Prefs prefs, String docId, double percent, int page, String device)
            throws IOException, JSONException {
        if (!prefs.syncConfigured()) {
            return false;
        }
        JSONObject body = new JSONObject();
        body.put("document_id", docId);
        body.put("percentage", percent);
        body.put("progress", "page:" + page);
        body.put("device", device);
        body.put("device_id", device);
        body.put("updated_at", System.currentTimeMillis() / 1000L);
        JSONObject res = request("POST", prefs, "/v1/sync/progress", body.toString());
        return res != null && res.optBoolean("stored", false);
    }

    /** null — прогресса на сервере нет. */
    static Progress pull(Prefs prefs, String docId) throws IOException, JSONException {
        if (!prefs.syncConfigured()) {
            return null;
        }
        JSONObject res = request("GET", prefs, "/v1/sync/progress/" + docId, null);
        if (res == null || res.has("error")) {
            return null;
        }
        Progress p = new Progress();
        p.docId = res.optString("document_id", docId);
        p.percentage = res.optDouble("percentage", 0.0);
        p.updatedAt = res.optLong("updated_at", 0L);
        String prog = res.optString("progress", "");
        if (prog.startsWith("page:")) {
            try {
                p.page = Integer.parseInt(prog.substring(5).trim());
            } catch (NumberFormatException ignored) {
                p.page = 0;
            }
        }
        return p;
    }

    private static JSONObject request(String method, Prefs prefs, String path, String body)
            throws IOException, JSONException {
        String base = prefs.syncUrl();
        if (base.isEmpty()) {
            throw new IOException("адрес сервера не задан");
        }
        if (!base.startsWith("https://")) {
            throw new IOException("нужен https:// — открытый http не используется");
        }
        String clean = base.endsWith("/") ? base.substring(0, base.length() - 1) : base;
        URL url = new URL(clean + path);
        HttpURLConnection conn = (HttpURLConnection) url.openConnection();
        try {
            conn.setRequestMethod(method);
            conn.setConnectTimeout(TIMEOUT);
            conn.setReadTimeout(TIMEOUT);
            conn.setRequestProperty("Content-Type", "application/json; charset=utf-8");
            conn.setRequestProperty("X-Auth-User", prefs.syncUser());
            conn.setRequestProperty("X-Auth-Key", prefs.syncToken());
            if (body != null) {
                conn.setDoOutput(true);
                byte[] payload = body.getBytes(StandardCharsets.UTF_8);
                conn.setFixedLengthStreamingMode(payload.length);
                try (OutputStream out = conn.getOutputStream()) {
                    out.write(payload);
                }
            }
            int code = conn.getResponseCode();
            InputStream stream = code >= 400 ? conn.getErrorStream() : conn.getInputStream();
            String text = stream == null ? "" : readAll(stream);
            if (text.isEmpty()) {
                return null;
            }
            return new JSONObject(text);
        } finally {
            conn.disconnect();
        }
    }

    private static String readAll(InputStream in) throws IOException {
        ByteArrayOutputStream bos = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        int n;
        while ((n = in.read(buf)) > 0) {
            bos.write(buf, 0, n);
        }
        in.close();
        return new String(bos.toByteArray(), StandardCharsets.UTF_8);
    }
}
