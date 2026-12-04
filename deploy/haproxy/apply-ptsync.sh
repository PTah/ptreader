#!/usr/bin/env bash
# Добавляет ptsync.jdoe.ru в HAProxy (home): ACL в fe_https + backend.
set -euo pipefail

CFG=/etc/haproxy/haproxy.cfg

if grep -q 'host_ptsync' "$CFG"; then
  echo "ACL уже есть, правлю только backend"
else
  # ACL рядом с остальными host_* в frontend fe_https
  sudo sed -i '/acl host_haos    hdr(host) -i haos.jdoe.ru/a\    acl host_ptsync  hdr(host) -i ptsync.jdoe.ru' "$CFG"
  # Маршрут — после маршрута haos
  sudo sed -i '/use_backend bk_haos        if host_haos/a\    use_backend bk_ptsync      if host_ptsync' "$CFG"
fi

if grep -q 'backend bk_ptsync' "$CFG"; then
  echo "backend уже есть"
else
  sudo tee -a "$CFG" >/dev/null <<'EOF'

# ptsync (https://ptsync.jdoe.ru): прогресс чтения, backend 10.0.0.1:8787.
# Публикуется только по HTTPS; plain http на сервисе наружу не выставляется.
backend bk_ptsync
    mode http
    balance roundrobin
    option httpchk
    http-check send meth GET uri /v1/health ver HTTP/1.1 hdr Host ptsync.jdoe.ru
    http-check expect status 200
    http-request set-header X-Forwarded-Host %[req.hdr(Host)]
    http-request set-header X-Forwarded-Proto https if { ssl_fc }
    http-request set-header X-Forwarded-Proto http if !{ ssl_fc }
    http-request set-header X-Forwarded-Port 443 if { ssl_fc }
    http-request set-header X-Forwarded-Port 80 if !{ ssl_fc }
    server ptsync1 10.0.0.1:8787 check inter 10s rise 2 fall 3
EOF
fi

echo "--- проверка конфигурации ---"
sudo haproxy -c -f "$CFG"
