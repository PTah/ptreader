#ifndef PT_UPDATE_H
#define PT_UPDATE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PT_UPDATE_VER_MAX 32
#define PT_UPDATE_NAME_MAX 128
#define PT_UPDATE_URL_MAX 512
#define PT_UPDATE_HASH_MAX 65
#define PT_UPDATE_ERR_MAX 192

typedef struct PtUpdateInfo {
    int available;
    int same_version;
    int asset_found;
    int build_differs;
    char current[PT_UPDATE_VER_MAX];
    char latest[PT_UPDATE_VER_MAX];
    char asset_name[PT_UPDATE_NAME_MAX];
    char asset_url[PT_UPDATE_URL_MAX];
    char sidecar_url[PT_UPDATE_URL_MAX];
    char build_hash[PT_UPDATE_HASH_MAX];
    char local_hash[PT_UPDATE_HASH_MAX];
    char error[PT_UPDATE_ERR_MAX];
} PtUpdateInfo;

const char *pt_update_current_version(void);

/* -1 / 0 / 1. «v0.9.14» и «0.9.14» равны; недостающие части — нули. */
int pt_update_compare_versions(const char *a, const char *b);

/* Первый sha256 (64 hex) из текста подписи, как у sha256sum. 0 — найден. */
int pt_update_parse_sha256(const char *text, char *out, size_t cap);

int pt_update_sha256_file(const char *path, char *out, size_t cap);

/* Публичный GitHub releases/latest. 0 — ответ разобран (available может быть 0). */
int pt_update_check(PtUpdateInfo *out);

/* Скачать, проверить хеш exe, запустить подменщик. 0 — приложение можно закрывать. */
int pt_update_install(const PtUpdateInfo *info, char *err, size_t err_cap);

#ifdef _WIN32
/* Режим --apply-update: ждёт старый PID, меняет exe, перезапускает.
 * Возвращает 1, если флаг был и процесс должен завершиться с *exit_code. */
int pt_update_apply_if_requested(int *exit_code);
#endif

#ifdef __cplusplus
}
#endif

#endif
