#!/usr/bin/env bash
# Ставит ptsync (API синхронизации + веб-читалка) на этот Ubuntu/Debian-хост.
# Запуск из корня клона: sudo bash scripts/install-ptsync.sh
# Повторный запуск обновляет код и веб, база и книги сохраняются.
set -euo pipefail

SERVICE_USER=ptsync
OPT_DIR=/opt/ptsync
DATA_DIR=/var/lib/ptsync
ENV_DIR=/etc/ptsync
ENV_FILE=${ENV_DIR}/ptsync.env
UNIT_DST=/etc/systemd/system/ptsync.service

die() {
    echo "ошибка: $*" >&2
    exit 1
}

need_root() {
    if [[ ${EUID} -ne 0 ]]; then
        die "запустите от root: sudo bash scripts/install-ptsync.sh"
    fi
}

script_dir() {
    local src=${BASH_SOURCE[0]}
    while [[ -L ${src} ]]; do
        src=$(readlink "${src}")
    done
    cd "$(dirname "${src}")" && pwd
}

repo_root() {
    local here
    here=$(script_dir)
    local root
    root=$(cd "${here}/.." && pwd)
    [[ -f ${root}/sync/server/ptsync_server.py ]] || die "не найден sync/server/ptsync_server.py — запускайте из клона репозитория"
    [[ -f ${root}/sync/server/ptsync-admin.py ]] || die "не найден sync/server/ptsync-admin.py"
    [[ -f ${root}/apps/web/index.html ]] || die "не найден apps/web/index.html"
    [[ -f ${root}/deploy/ptsync/ptsync.service ]] || die "не найден deploy/ptsync/ptsync.service"
    printf '%s\n' "${root}"
}

strip_cr_install() {
    local src=$1 dest=$2 mode=$3 owner=$4 group=$5
    local tmp
    tmp=$(mktemp)
    sed 's/\r$//' "${src}" >"${tmp}"
    install -o "${owner}" -g "${group}" -m "${mode}" "${tmp}" "${dest}"
    rm -f "${tmp}"
}

ensure_packages() {
    local need=()
    command -v python3 >/dev/null 2>&1 || need+=(python3)
    command -v curl >/dev/null 2>&1 || need+=(curl)
    command -v systemctl >/dev/null 2>&1 || die "нужен systemd (systemctl)"
    if ((${#need[@]})); then
        command -v apt-get >/dev/null 2>&1 || die "нет ${need[*]} и нет apt-get"
        export DEBIAN_FRONTEND=noninteractive
        apt-get update -y
        apt-get install -y "${need[@]}" ca-certificates
    fi
    python3 -c 'import sys; raise SystemExit(0 if sys.version_info >= (3, 8) else 1)' \
        || die "нужен Python 3.8+"
    python3 -c 'import sqlite3, hashlib, http.server' \
        || die "в python3 нет нужных модулей стандартной библиотеки"
}

ensure_user() {
    if ! id -u "${SERVICE_USER}" >/dev/null 2>&1; then
        useradd --system --home-dir "${OPT_DIR}" --no-create-home \
            --shell /usr/sbin/nologin --user-group "${SERVICE_USER}"
    fi
}

ensure_dirs() {
    mkdir -p "${OPT_DIR}/web" "${DATA_DIR}/books" "${ENV_DIR}"
}

install_code() {
    local root=$1
    strip_cr_install "${root}/sync/server/ptsync_server.py" "${OPT_DIR}/ptsync_server.py" 0644 "${SERVICE_USER}" "${SERVICE_USER}"
    strip_cr_install "${root}/sync/server/ptsync-admin.py" "${OPT_DIR}/ptsync-admin.py" 0755 "${SERVICE_USER}" "${SERVICE_USER}"

    local tmp
    tmp=$(mktemp -d)
    cp -a "${root}/apps/web/." "${tmp}/"
    find "${tmp}" -name '__pycache__' -o -name '*.pyc' | xargs -r rm -rf
    local text
    while IFS= read -r -d '' text; do
        sed -i 's/\r$//' "${text}"
    done < <(find "${tmp}" -type f \( -name '*.html' -o -name '*.js' -o -name '*.css' -o -name '*.webmanifest' -o -name '*.json' -o -name '*.svg' \) -print0)
    rm -rf "${OPT_DIR}/web"
    mv "${tmp}" "${OPT_DIR}/web"
    chown -R "${SERVICE_USER}:${SERVICE_USER}" "${OPT_DIR}"
    find "${OPT_DIR}/web" -type d -exec chmod 0755 {} +
    find "${OPT_DIR}/web" -type f -exec chmod 0644 {} +
}

ensure_env() {
    if [[ -f ${ENV_FILE} ]]; then
        echo "оставляю существующий ${ENV_FILE}"
        return
    fi
    local tmp
    tmp=$(mktemp)
    cat >"${tmp}" <<'EOF'
PTSYNC_HOST=0.0.0.0
PTSYNC_PORT=8787
PTSYNC_DB=/var/lib/ptsync/ptsync.sqlite3
PTSYNC_BOOKS=/var/lib/ptsync/books
PTSYNC_WEB=/opt/ptsync/web
PTSYNC_ALLOW_REGISTER=0
EOF
    install -o root -g "${SERVICE_USER}" -m 0640 "${tmp}" "${ENV_FILE}"
    rm -f "${tmp}"
}

install_unit() {
    local root=$1
    strip_cr_install "${root}/deploy/ptsync/ptsync.service" "${UNIT_DST}" 0644 root root
}

fix_data_perms() {
    chown -R "${SERVICE_USER}:${SERVICE_USER}" "${DATA_DIR}"
    chmod 0750 "${DATA_DIR}"
    chmod 0750 "${DATA_DIR}/books"
    if [[ -f ${DATA_DIR}/ptsync.sqlite3 ]]; then
        chmod 0640 "${DATA_DIR}/ptsync.sqlite3"
    fi
}

env_value() {
    local key=$1 default=$2
    local line
    line=$(grep -E "^${key}=" "${ENV_FILE}" | tail -n 1 || true)
    if [[ -z ${line} ]]; then
        printf '%s\n' "${default}"
        return
    fi
    printf '%s\n' "${line#*=}"
}

wait_health() {
    local port=$1
    local i
    for i in $(seq 1 30); do
        if curl -sf "http://127.0.0.1:${port}/v1/health" | grep -q '"ok": true'; then
            return 0
        fi
        sleep 0.4
    done
    journalctl -u ptsync -n 40 --no-pager >&2 || true
    die "сервис не ответил на /v1/health"
}

self_check() {
    local port=$1
    local health html code
    health=$(curl -sf "http://127.0.0.1:${port}/v1/health")
    [[ ${health} == *'"service": "ptsync"'* ]] || die "неожиданный ответ health: ${health}"

    html=$(curl -sf "http://127.0.0.1:${port}/")
    [[ ${html} == *'<title>ptreader</title>'* ]] || die "веб-читалка не открылась на /"
    curl -sf "http://127.0.0.1:${port}/app.js" >/dev/null || die "нет /app.js"
    curl -sf "http://127.0.0.1:${port}/app.css" >/dev/null || die "нет /app.css"
    curl -sf "http://127.0.0.1:${port}/icon-192.png" >/dev/null || die "нет /icon-192.png"

    code=$(curl -s -o /tmp/ptsync-register.json -w '%{http_code}' \
        -X POST "http://127.0.0.1:${port}/v1/users/register" \
        -H 'Content-Type: application/json' \
        -d '{"username":"intruder","password":"x"}')
    [[ ${code} == 403 ]] || die "саморегистрация должна быть закрыта, код ${code}"
    rm -f /tmp/ptsync-register.json

    systemctl is-active --quiet ptsync || die "ptsync.service не active"
    echo "проверка: health, веб-читалка и закрытая регистрация — ок"
}

maybe_create_user() {
    local user=${PTSYNC_ADMIN_USER:-}
    local password=${PTSYNC_ADMIN_PASSWORD:-}
    [[ -n ${user} ]] || return 0
    [[ -n ${password} ]] || die "задан PTSYNC_ADMIN_USER, нужен ещё PTSYNC_ADMIN_PASSWORD"

    local exists
    exists=$(python3 - "${DATA_DIR}/ptsync.sqlite3" "${user}" <<'PY'
import sqlite3, sys
path, user = sys.argv[1], sys.argv[2]
conn = sqlite3.connect(path)
row = conn.execute("SELECT 1 FROM users WHERE username=?", (user,)).fetchone()
print("1" if row else "0")
PY
)
    if [[ ${exists} == 1 ]]; then
        echo "пользователь ${user} уже есть"
        return 0
    fi
    sudo -u "${SERVICE_USER}" python3 "${OPT_DIR}/ptsync-admin.py" user-add --user "${user}" --password "${password}"
}

print_done() {
    local port=$1
    cat <<EOF

ptsync установлен на этот хост.
  служба:     systemctl status ptsync
  health:     curl -s http://127.0.0.1:${port}/v1/health
  веб:        http://<адрес-сервера>:${port}/
  база:       ${DATA_DIR}/ptsync.sqlite3
  книги:      ${DATA_DIR}/books
  настройки:  ${ENV_FILE}

Первый пользователь:
  sudo -u ptsync python3 ${OPT_DIR}/ptsync-admin.py user-add --user reader

TLS этим скриптом не настраивается: снаружи клиенты ждут HTTPS через reverse proxy.
Порт ${port} в интернет без TLS не публикуйте.
EOF
}

main() {
    need_root
    local root
    root=$(repo_root)
    echo "ставлю ptsync на $(hostname) из ${root}"

    ensure_packages
    ensure_user
    ensure_dirs
    install_code "${root}"
    ensure_env
    install_unit "${root}"
    fix_data_perms

    systemctl daemon-reload
    systemctl enable ptsync
    systemctl restart ptsync

    local port
    port=$(env_value PTSYNC_PORT 8787)
    wait_health "${port}"
    fix_data_perms
    maybe_create_user
    self_check "${port}"
    print_done "${port}"
}

main "$@"
