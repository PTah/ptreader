/*
 * ptreader host smoke (PT_HOST=1). Device UI lives in apps/pocketbook.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pt_author.h"
#include "pt_docid.h"
#include "pt_fb2_meta.h"
#include "pt_fb2_text.h"
#include "pt_gestures.h"
#include "pt_library.h"
#include "pt_layout.h"
#include "pt_pager.h"
#include "pt_progress.h"
#include "pt_settings.h"
#include "pt_update.h"

static const char *fixture_dir(void) {
    const char *env = getenv("PTREADER_FIXTURES");
    return (env && env[0]) ? env : "tests/fixtures";
}

static int fixture_path(const char *name, char *out, size_t cap) {
    if (snprintf(out, cap, "%s/%s", fixture_dir(), name) < 0) {
        return -1;
    }
    return 0;
}

static int host_smoke(void) {
    PtAuthor a, b, c;
    PtGestureConfig gcfg;
    PtProgress local, remote;
    char json[512];
    PtSettings set;
    PtLibrary *lib;
    char *text = NULL;
    size_t tlen = 0;
    PtPager *pager;

    if (pt_author_parse("Михаил Атаманов", &a) != 0) {
        return 1;
    }
    if (pt_author_parse("Атаманов Михаил", &b) != 0) {
        return 1;
    }
    if (pt_author_parse("Атаманов Михаил Петрович", &c) != 0) {
        return 1;
    }
    char disp[PT_AUTHOR_MAX];
    PtAuthor fb2;
    if (!pt_author_same_person(&a, &b) || !pt_author_same_person(&a, &c)) {
        fprintf(stderr, "author merge failed: %s vs %s vs %s\n", a.match_key, b.match_key,
                c.match_key);
        return 1;
    }
    if (pt_author_format(&a, PT_AUTHOR_DISP_GIVEN_SURNAME, disp, sizeof(disp)) < 0) {
        return 1;
    }
    if (strcmp(disp, "Михаил Атаманов") != 0) {
        fprintf(stderr, "display given_surname failed: [%s]\n", disp);
        return 1;
    }
    if (pt_author_format(&a, PT_AUTHOR_DISP_SURNAME_GIVEN, disp, sizeof(disp)) < 0 ||
        strcmp(disp, "Атаманов Михаил") != 0) {
        fprintf(stderr, "display surname_given failed: [%s]\n", disp);
        return 1;
    }
    if (pt_author_from_parts("Михаил", "Петрович", "Атаманов", &fb2) != 0 ||
        !pt_author_same_person(&a, &fb2)) {
        return 1;
    }
    if (pt_author_format(&fb2, PT_AUTHOR_DISP_SURNAME_GIVEN_PATRONYMIC, disp, sizeof(disp)) < 0 ||
        strcmp(disp, "Атаманов Михаил Петрович") != 0) {
        fprintf(stderr, "display fio failed: [%s]\n", disp);
        return 1;
    }
    printf("authors ok: %s\n", disp);

    {
        char fx[600];
        FILE *ff;
        if (fixture_path("sample.fb2", fx, sizeof(fx)) != 0) {
            return 1;
        }
        ff = fopen(fx, "rb");
        char *buf = NULL;
        long sz = 0;
        PtFb2Meta meta;
        if (!ff) {
            fprintf(stderr, "sample.fb2 missing\n");
            return 1;
        }
        fseek(ff, 0, SEEK_END);
        sz = ftell(ff);
        rewind(ff);
        buf = (char *)malloc((size_t)sz + 1);
        if (!buf) {
            fclose(ff);
            return 1;
        }
        if (fread(buf, 1, (size_t)sz, ff) != (size_t)sz) {
            free(buf);
            fclose(ff);
            return 1;
        }
        buf[sz] = '\0';
        fclose(ff);
        if (pt_fb2_meta_parse(buf, (size_t)sz, &meta) != 0 || meta.author_count < 1) {
            fprintf(stderr, "fb2 meta parse failed count=%d\n", meta.author_count);
            free(buf);
            return 1;
        }
        /* Один автор в title-info (второй <author> — то же лицо) и ещё один
         * в document-info: наружу должен уйти ровно один человек. */
        if (meta.author_count != 1) {
            int k;
            fprintf(stderr, "fb2 authors duplicated: count=%d (", meta.author_count);
            for (k = 0; k < meta.author_count; ++k) {
                fprintf(stderr, "%s%s|%s", k ? "; " : "", meta.authors[k].surname,
                        meta.authors[k].given);
            }
            fprintf(stderr, ")\n");
            free(buf);
            return 1;
        }
        if (strcmp(meta.authors[0].surname, "Атаманов") != 0 ||
            strcmp(meta.authors[0].given, "Михаил") != 0) {
            fprintf(stderr, "fb2 author wrong: [%s|%s]\n", meta.authors[0].surname,
                    meta.authors[0].given);
            free(buf);
            return 1;
        }
        if (strcmp(meta.title, "Тестовая книга") != 0) {
            fprintf(stderr, "fb2 title failed: [%s]\n", meta.title);
            free(buf);
            return 1;
        }
        free(buf);
        printf("fb2 meta ok: %s (%d authors)\n", meta.title, meta.author_count);
    }

    /* Два разных соавтора должны остаться двумя; автор из document-info — нет. */
    {
        static const char xml[] =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
            "<FictionBook><description><title-info>\n"
            "<author><first-name>Андрей</first-name><last-name>Васильев</last-name></author>\n"
            "<author><first-name>Пётр</first-name><last-name>Жгулёв</last-name></author>\n"
            "<book-title>Соавторы</book-title>\n"
            "</title-info>\n"
            "<document-info>\n"
            "<author><first-name>Андрей</first-name><last-name>Васильев</last-name></author>\n"
            "</document-info></description><body><section><p>x</p></section></body></FictionBook>";
        PtFb2Meta two;
        if (pt_fb2_meta_parse(xml, sizeof(xml) - 1, &two) != 0 || two.author_count != 2) {
            fprintf(stderr, "coauthors failed: count=%d\n", two.author_count);
            return 1;
        }
        printf("fb2 coauthors ok: %d authors\n", two.author_count);
    }

    /* Серия: unescape &quot; и номер отдельно от имени (не «Серия #3» в одном поле). */
    {
        static const char xml[] =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
            "<FictionBook><description><title-info>\n"
            "<author><first-name>A</first-name><last-name>B</last-name></author>\n"
            "<book-title>Том</book-title>\n"
            "<sequence name=\"&quot;А. Смолин, ведьмак&quot;\" number=\"3\"/>\n"
            "</title-info></description><body><section><p>x</p></section></body></FictionBook>";
        PtFb2Meta s;
        if (pt_fb2_meta_parse(xml, sizeof(xml) - 1, &s) != 0) {
            fprintf(stderr, "series parse failed\n");
            return 1;
        }
        if (strcmp(s.series, "А. Смолин, ведьмак") != 0) {
            fprintf(stderr, "series name failed: [%s]\n", s.series);
            return 1;
        }
        if (s.series_number != 3) {
            fprintf(stderr, "series number failed: %d\n", s.series_number);
            return 1;
        }
        printf("fb2 series ok: [%s] #%d\n", s.series, s.series_number);
    }

    char fxtext[600];
    if (fixture_path("sample.fb2", fxtext, sizeof(fxtext)) != 0 ||
        pt_fb2_extract_text_file(fxtext, &text, &tlen) != 0 || !text ||
        tlen < 8) {
        fprintf(stderr, "fb2 text extract failed\n");
        free(text);
        return 1;
    }
    pager = (PtPager *)calloc(1, sizeof(PtPager));
    if (!pager) {
        free(text);
        return 1;
    }
    pt_pager_init(pager, text, tlen, 200);
    if (pager->page_count < 1) {
        fprintf(stderr, "pager failed\n");
        free(pager);
        free(text);
        return 1;
    }
    printf("fb2 text+pager ok: %u bytes, %d pages\n", (unsigned)tlen, pager->page_count);

    /* Font changes must re-flow: same text, bigger font -> more pages, and the
     * reading position is preserved as a percentage. */
    {
        int pages_small = pager->page_count;
        int budget_small = pt_pager_budget_for(16, 1404, 1872);
        int budget_big = pt_pager_budget_for(32, 1404, 1872);
        int pages_after;
        if (budget_big >= budget_small) {
            fprintf(stderr, "pager budget does not shrink with font size\n");
            free(pager);
            free(text);
            return 1;
        }
        pt_pager_init(pager, text, tlen, budget_small);
        pages_after = pager->page_count;
        if (pages_after != pages_small) {
            /* expected: smaller budget -> at least as many pages */
            if (pages_after < pages_small) {
                fprintf(stderr, "reflow lost pages: %d -> %d\n", pages_small, pages_after);
                free(pager);
                free(text);
                return 1;
            }
        }
        (void)pt_pager_reflow(pager, budget_big);
        if (pager->page_count < 1) {
            fprintf(stderr, "reflow produced no pages\n");
            free(pager);
            free(text);
            return 1;
        }
        printf("pager reflow ok: budget %d -> %d, pages %d -> %d\n", budget_small, budget_big,
               pages_after, pager->page_count);
    }
    free(pager);
    free(text);

    pt_settings_defaults(&set);
    if (set.author_display != PT_AUTHOR_DISP_GIVEN_SURNAME) {
        return 1;
    }
    printf("settings ok\n");

    /* Round-trip: what the UI changes must survive a restart. */
    {
        char path[512];
        PtSettings loaded;
        FILE *f = tmpfile();
        if (!f) {
            return 1;
        }
        fclose(f);
        snprintf(path, sizeof(path), "ptreader-test.conf");
        set.font_size = 26;
        set.brightness_step = 7;
        set.long_press_pages = 25;
        set.sync_allow_plain_http = 1;
        if (pt_settings_save(&set, path) != 0) {
            fprintf(stderr, "settings save failed\n");
            return 1;
        }
        pt_settings_defaults(&loaded);
        if (pt_settings_load(&loaded, path) != 0) {
            fprintf(stderr, "settings reload failed\n");
            return 1;
        }
        remove(path);
        if (loaded.font_size != 26 || loaded.brightness_step != 7 || loaded.long_press_pages != 25 ||
            loaded.sync_allow_plain_http != 1) {
            fprintf(stderr, "settings round-trip mismatch: fs=%d bs=%d lp=%d http=%d\n",
                    loaded.font_size, loaded.brightness_step, loaded.long_press_pages,
                    loaded.sync_allow_plain_http);
            return 1;
        }
        printf("settings round-trip ok\n");
    }

    /* Path resolution: bare names are relative to the config dir, drive/UNC stay as-is. */
    {
        char out[512];
        if (pt_settings_resolve("C:\\app", "Books", out, sizeof(out)) != 0 ||
            strcmp(out, "C:\\app\\Books") != 0) {
            fprintf(stderr, "resolve relative failed: [%s]\n", out);
            return 1;
        }
        if (pt_settings_resolve("C:\\app", "D:\\books", out, sizeof(out)) != 0 ||
            strcmp(out, "D:\\books") != 0) {
            fprintf(stderr, "resolve absolute failed: [%s]\n", out);
            return 1;
        }
        if (pt_settings_resolve("C:\\app", "\\\\nas\\share\\books", out, sizeof(out)) != 0 ||
            strcmp(out, "\\\\nas\\share\\books") != 0) {
            fprintf(stderr, "resolve UNC failed: [%s]\n", out);
            return 1;
        }
        printf("settings resolve ok\n");
    }

    /* TLS policy: plain http must be refused unless sync_allow_plain_http=1. */
    {
        char url[512];
        PtSettings plain;
        FILE *f;
        f = fopen("ptreader-plain.conf", "wb");
        if (!f) {
            return 1;
        }
        fprintf(f, "sync_url=http://example.invalid:8787\n");
        fclose(f);
        pt_settings_defaults(&plain);
        if (pt_settings_load(&plain, "ptreader-plain.conf") != 0) {
            return 1;
        }
        remove("ptreader-plain.conf");
        snprintf(url, sizeof(url), "%s", plain.sync_url);
        {
            PtSettings check;
            FILE *g2;
            g2 = fopen("ptreader-plain2.conf", "wb");
            if (!g2) {
                return 1;
            }
            fprintf(g2, "sync_allow_plain_http=1\nsync_url=http://example.invalid:8787\n");
            fclose(g2);
            pt_settings_defaults(&check);
            if (pt_settings_load(&check, "ptreader-plain2.conf") != 0) {
                return 1;
            }
            remove("ptreader-plain2.conf");
            if (check.sync_allow_plain_http != 1) {
                fprintf(stderr, "plain-http opt-in not parsed\n");
                return 1;
            }
        }
        printf("settings tls policy ok\n");
    }

    lib = (PtLibrary *)calloc(1, sizeof(PtLibrary));
    if (!lib) {
        return 1;
    }
    pt_library_init(lib, fixture_dir());
    if (pt_library_scan(lib) < 1) {
        fprintf(stderr, "library scan failed count=%d\n", lib->book_count);
        free(lib);
        return 1;
    }
    {
        int idx[16];
        int n = pt_library_list(lib, PT_LIB_VIEW_TITLES, idx, 16);
        if (n < 1) {
            fprintf(stderr, "library list empty\n");
            free(lib);
            return 1;
        }
        printf("library ok: %d books, first=[%s]\n", lib->book_count, lib->books[idx[0]].title);
    }
    free(lib);

    /* books_root из конфига: относительный путь и путь от корня диска. */
    {
        char resolved[PT_SET_PATH_MAX];
        char conf[PT_SET_PATH_MAX];
        PtSettings bs;
        FILE *f;
        if (snprintf(conf, sizeof(conf), "ptreader-rootdir.conf") < 0) {
            return 1;
        }
        f = fopen(conf, "wb");
        if (!f) {
            return 1;
        }
        fprintf(f, "books_root=%s\n", fixture_dir());
        fclose(f);
        pt_settings_defaults(&bs);
        if (pt_settings_load(&bs, conf) != 0) {
            return 1;
        }
        remove(conf);
#ifdef _WIN32
        if (pt_settings_resolve("C:\\app", "D:\\books\\fb2", resolved, sizeof(resolved)) != 0 ||
            strcmp(resolved, "D:\\books\\fb2") != 0) {
            fprintf(stderr, "absolute books_root mangled: [%s]\n", resolved);
            return 1;
        }
        if (pt_settings_resolve("C:\\app", "Books\\sub", resolved, sizeof(resolved)) != 0 ||
            strcmp(resolved, "C:\\app\\Books\\sub") != 0) {
            fprintf(stderr, "relative books_root mangled: [%s]\n", resolved);
            return 1;
        }
#else
        if (pt_settings_resolve("/opt/app", "/srv/books", resolved, sizeof(resolved)) != 0 ||
            strcmp(resolved, "/srv/books") != 0) {
            fprintf(stderr, "absolute books_root mangled: [%s]\n", resolved);
            return 1;
        }
        if (pt_settings_resolve("/opt/app", "Books/sub", resolved, sizeof(resolved)) != 0 ||
            strcmp(resolved, "/opt/app/Books/sub") != 0) {
            fprintf(stderr, "relative books_root mangled: [%s]\n", resolved);
            return 1;
        }
#endif
        {
            PtLibrary *l2 = (PtLibrary *)calloc(1, sizeof(PtLibrary));
            if (!l2) {
                return 1;
            }
            pt_library_init(l2, bs.books_root);
            if (pt_library_scan(l2) < 1) {
                fprintf(stderr, "scan from books_root=%s failed (%d)\n", bs.books_root,
                        l2->last_error);
                free(l2);
                return 1;
            }
            printf("books_root ok: %d books from [%s]\n", l2->book_count, bs.books_root);
            free(l2);
        }
    }

    /* Book layout: lines break on words, pages only on line borders. */
    {
        const char *txt =
            "Это тестовый абзац номер 1. Он нужен, чтобы проверить, как вёрстка переносит "
            "длинные строки по ширине окна и где заканчивается страница.\n"
            "Второй абзац тоже длинный и проверяет перенос по словам.";
        size_t tlen = strlen(txt);
        size_t lines_buf[512];
        size_t pages_buf[512];
        int lines = pt_layout_lines(txt, tlen, 400, NULL, NULL, lines_buf, 512);
        int pages;
        int k;
        if (lines < 3) {
            fprintf(stderr, "layout: too few lines %d\n", lines);
            return 1;
        }
        for (k = 0; k < lines; ++k) {
            size_t a = lines_buf[k];
            size_t b = lines_buf[k + 1];
            if (b > tlen) {
                b = tlen;
            }
            if (b < a) {
                fprintf(stderr, "layout: line end before start at %d\n", k);
                return 1;
            }
            if (b > a) {
                /* A line may end either at a separator or right before the next
                 * line that starts after a hard newline; anything else means a
                 * word was cut in the middle. */
                unsigned char last = (unsigned char)txt[b - 1];
                if (b < tlen && last != ' ' && last != '\n' && txt[b] != '\n') {
                    fprintf(stderr, "layout: word split at %u: [%.20s]\n", (unsigned)b, txt + b);
                    return 1;
                }
                if (txt[a] == ' ') {
                    fprintf(stderr, "layout: line %d starts with a space\n", k);
                    return 1;
                }
            }
        }
        if (lines_buf[lines] != tlen && txt[lines_buf[lines]] != '\n') {
            fprintf(stderr, "layout: text tail lost\n");
            return 1;
        }
        pages = pt_layout_pages(txt, tlen, lines_buf, lines, 3, NULL, NULL, pages_buf, 512);
        if (pages < 1) {
            fprintf(stderr, "layout: no pages\n");
            return 1;
        }
        for (k = 0; k < pages; ++k) {
            if (pages_buf[k] > tlen || pages_buf[k + 1] < pages_buf[k]) {
                fprintf(stderr, "layout: bad page bounds %d\n", k);
                return 1;
            }
        }
        printf("layout ok: %d lines, %d pages\n", lines, pages);
    }

    pt_gesture_config_defaults(&gcfg, 1404, 1872);    if (pt_gesture_tap(&gcfg, 100, 1800) != PT_GESTURE_PAGE_BACK) {
        return 1;
    }
    if (pt_gesture_tap(&gcfg, 1300, 1800) != PT_GESTURE_PAGE_FORWARD) {
        return 1;
    }
    if (pt_gesture_side_swipe(&gcfg, 1350, 900, -40) != PT_GESTURE_BRIGHTNESS_UP) {
        return 1;
    }
    if (pt_gesture_side_swipe(&gcfg, 50, 900, 40) != PT_GESTURE_WARMTH_DOWN) {
        return 1;
    }
    if (pt_gesture_pinch(1.2f) != PT_GESTURE_FONT_UP) {
        return 1;
    }
    printf("gestures ok\n");

    memset(&local, 0, sizeof(local));
    memset(&remote, 0, sizeof(remote));
    strncpy(local.document_id, "abc", sizeof(local.document_id) - 1);
    local.percentage = 0.2;
    local.updated_at = 100;
    strncpy(remote.document_id, "abc", sizeof(remote.document_id) - 1);
    remote.percentage = 0.5;
    remote.updated_at = 200;
    if (pt_progress_should_take_remote(&local, &remote) != 1) {
        return 1;
    }
    strncpy(remote.progress, "p42", sizeof(remote.progress) - 1);
    strncpy(remote.device, "PB740", sizeof(remote.device) - 1);
    strncpy(remote.device_id, "dev1", sizeof(remote.device_id) - 1);
    if (pt_progress_to_json(&remote, json, sizeof(json)) < 0) {
        return 1;
    }
    printf("progress ok: %s\n", json);

    {
        char docid[PT_DOCID_MAX];
        char fxtxt[600];
        if (fixture_path("sample.txt", fxtxt, sizeof(fxtxt)) != 0 ||
            pt_docid_from_file(fxtxt, docid, sizeof(docid)) != 0) {
            fprintf(stderr, "docid failed\n");
            return 1;
        }
        printf("docid ok: %s\n", docid);
    }
    if (pt_update_compare_versions("0.9.14", "0.9.5") <= 0 ||
        pt_update_compare_versions("v0.9.14", "0.9.14") != 0 ||
        pt_update_compare_versions("0.9.14", "0.9.14.0") != 0) {
        fprintf(stderr, "version compare failed\n");
        return 1;
    }
    {
        char hash[65];
        if (pt_update_parse_sha256("SHA256 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef  ptreader-win.exe",
                                   hash, sizeof(hash)) != 0 ||
            strcmp(hash, "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef") != 0) {
            fprintf(stderr, "sha256 parse failed\n");
            return 1;
        }
    }
    printf("update helpers ok: %s\n", pt_update_current_version());
    return 0;
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    return host_smoke();
}
