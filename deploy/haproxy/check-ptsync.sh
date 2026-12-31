#!/usr/bin/env bash
H="Host: ptsync.jdoe.ru"
echo "--- через 80 ---"
curl -s -o /dev/null -w "code=%{http_code}\n" -H "$H" http://127.0.0.1/v1/health
echo "--- через 443 (SNI ptsync) ---"
curl -s -k -o /dev/null -w "code=%{http_code}\n" --resolve ptsync.jdoe.ru:443:127.0.0.1 \
  https://ptsync.jdoe.ru/v1/health
echo "--- тело ответа 443 ---"
curl -s -k --resolve ptsync.jdoe.ru:443:127.0.0.1 https://ptsync.jdoe.ru/v1/health
echo
echo "--- слушающие порты ---"
sudo -n ss -lnt | grep -E ':(443|80|2222) ' | head -5
