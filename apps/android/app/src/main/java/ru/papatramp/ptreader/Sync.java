package ru.papatramp.ptreader;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.util.HashSet;
import java.util.Set;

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
        boolean finished;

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
        return push(prefs, docId, percent, page, device, percent >= 0.99);
    }

    static boolean push(Prefs prefs, String docId, double percent, int page, String device,
            boolean finished) throws IOException, JSONException {
        if (!prefs.syncConfigured()) {
            return false;
        }
        JSONObject body = new JSONObject();
        body.put("document_id", docId);
        body.put("percentage", percent);
        body.put("progress", "page:" + page);
        body.put("device", device);
        body.put("device_id", prefs.deviceId());
        body.put("updated_at", System.currentTimeMillis() / 1000L);
        body.put("finished", finished || percent >= 0.99);
        JSONObject res = request("POST", prefs, "/v1/sync/progress", body.toString());
        return res != null && res.optBoolean("stored", false);
    }

    /** null — прогресса на сервере нет. */
    static Progress pull(Prefs prefs, String docId) throws IOException, JSONException {
        if (!prefs.syncConfigured()) {
            return null;
        }
        JSONObject res = request("GET", prefs,
                "/v1/sync/progress/" + URLEncoder.encode(docId, "UTF-8").replace("+", "%20"),
                null);
        if (res == null || res.has("error")) {
            return null;
        }
        Progress p = new Progress();
        p.docId = res.optString("document_id", docId);
        p.percentage = res.optDouble("percentage", 0.0);
        p.updatedAt = res.optLong("updated_at", 0L);
        p.finished = res.optBoolean("finished", false) || p.percentage >= 0.99;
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

    static void syncLibrary(android.content.Context ctx, Prefs prefs)
            throws IOException, JSONException {
        if (!prefs.syncConfigured()) {
            return;
        }
        JSONObject list = request("GET", prefs, "/v1/books", null);
        if (list == null) {
            return;
        }
        JSONArray books = list.optJSONArray("books");
        if (books == null) {
            books = new JSONArray();
        }
        saveRemoteProgress(prefs, books);
        applyRemoteLastBook(ctx, prefs, books);
        String folder = prefs.folder();
        if (folder.isEmpty()) {
            throw new IOException("папка с книгами не выбрана");
        }
        if (!DocTree.canWrite(ctx, folder)) {
            throw new IOException("нет права записи в папку книг — выберите папку ещё раз в настройках");
        }
        Library.exportPrivateBooks(ctx, folder);
        Set<String> localIds = Library.localDocIds(ctx, folder);
        Set<String> remoteIds = new HashSet<>();
        for (int i = 0; i < books.length(); i++) {
            JSONObject book = books.getJSONObject(i);
            String docId = book.optString("document_id", "");
            String filename = book.optString("filename", docId + ".fb2");
            if (docId.isEmpty()) {
                continue;
            }
            remoteIds.add(docId);
            if (localIds.contains(docId)) {
                continue;
            }
            byte[] data = download(prefs, "/v1/books/" + docId);
            if (data == null || data.length == 0) {
                continue;
            }
            DocTree.writeBook(ctx, folder, filename, data);
            localIds.add(docId);
        }
        for (Library.Book book : Library.scan(ctx, prefs.folder())) {
            String id = Library.docIdFor(ctx, book);
            if (remoteIds.contains(id)) {
                continue;
            }
            byte[] data;
            if ("file".equals(book.uri.getScheme())) {
                data = readFile(new File(book.uri.getPath()));
            } else {
                data = DocTree.readAll(ctx, book.uri);
            }
            upload(prefs, book.name, data);
        }
    }

    static void saveRemoteProgress(Prefs prefs, JSONArray books) throws JSONException {
        for (int i = 0; i < books.length(); i++) {
            JSONObject book = books.getJSONObject(i);
            String docId = book.optString("document_id", "");
            if (docId.isEmpty() || !book.has("percentage")) {
                continue;
            }
            long at = Math.max(book.optLong("opened_at", 0L), book.optLong("updated_at", 0L));
            prefs.setProgressPct(docId, "", Prefs.percentOf(book.optDouble("percentage", 0.0)), at);
        }
    }

    /** Последняя книга на сервере становится текущей, если её читали позже, чем открывали книгу на этом устройстве. */
    static void applyRemoteLastBook(android.content.Context ctx, Prefs prefs, JSONArray books)
            throws JSONException {
        String bestId = "";
        long bestAt = 0L;
        for (int i = 0; i < books.length(); i++) {
            JSONObject book = books.getJSONObject(i);
            String docId = book.optString("document_id", "");
            long at = Math.max(book.optLong("opened_at", 0L), book.optLong("updated_at", 0L));
            if (docId.isEmpty() || at <= bestAt) {
                continue;
            }
            bestAt = at;
            bestId = docId;
        }
        if (bestId.isEmpty() || bestAt <= prefs.lastBookAt()) {
            return;
        }
        Library.Book match = Library.findByDocId(ctx, Library.scan(ctx, prefs.folder()), bestId);
        if (match == null || match.uri == null) {
            return;
        }
        prefs.rememberRemoteLastBook(bestId, match.uri.toString(), bestAt);
    }

    private static byte[] download(Prefs prefs, String path) throws IOException {
        HttpURLConnection conn = open(prefs, "GET", path);
        try {
            int code = conn.getResponseCode();
            if (code != 200) {
                return null;
            }
            return readBytes(conn.getInputStream());
        } finally {
            conn.disconnect();
        }
    }

    private static void upload(Prefs prefs, String filename, byte[] data) throws IOException {
        if (data == null || data.length == 0) {
            return;
        }
        HttpURLConnection conn = open(prefs, "PUT", "/v1/books");
        try {
            conn.setDoOutput(true);
            conn.setRequestProperty("Content-Type", "application/octet-stream");
            conn.setRequestProperty("X-Filename",
                    URLEncoder.encode(filename, "UTF-8").replace("+", "%20"));
            conn.setFixedLengthStreamingMode(data.length);
            try (OutputStream out = conn.getOutputStream()) {
                out.write(data);
            }
            conn.getResponseCode();
        } finally {
            conn.disconnect();
        }
    }

    private static HttpURLConnection open(Prefs prefs, String method, String path)
            throws IOException {
        String base = prefs.syncUrl();
        if (base.isEmpty() || !base.startsWith("https://")) {
            throw new IOException("нужен https://");
        }
        String clean = base.endsWith("/") ? base.substring(0, base.length() - 1) : base;
        HttpURLConnection conn = (HttpURLConnection) new URL(clean + path).openConnection();
        conn.setRequestMethod(method);
        conn.setConnectTimeout(20000);
        conn.setReadTimeout(20000);
        conn.setRequestProperty("X-Auth-User", prefs.syncUser());
        conn.setRequestProperty("X-Auth-Key", prefs.syncToken());
        return conn;
    }

    private static byte[] readBytes(InputStream in) throws IOException {
        ByteArrayOutputStream bos = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int n;
        while ((n = in.read(buf)) > 0) {
            bos.write(buf, 0, n);
        }
        in.close();
        return bos.toByteArray();
    }

    private static byte[] readFile(File file) throws IOException {
        try (FileInputStream in = new FileInputStream(file)) {
            return readBytes(in);
        }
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
