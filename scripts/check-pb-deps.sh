#!/usr/bin/env bash
# Проверяет, что все .so, нужные ptreader.app, присутствуют в sysroot прошивки.
set -u
APP="${1:-/mnt/c/Users/papat/Projects/ptreader/build/ptreader.app}"
SDK="/mnt/c/Users/papat/Tools/pocketbook/SDK-B288/usr/arm-obreey-linux-gnueabi/sysroot"

echo "--- NEEDED ---"
readelf -d "$APP" | awk '/NEEDED/ {gsub(/\[|\]/,"",$5); print $5}' | while read -r lib; do
  hit=$(find "$SDK/lib" "$SDK/usr/lib" -maxdepth 1 -name "$lib" 2>/dev/null | head -1)
  if [ -n "$hit" ]; then
    echo "  OK   $lib"
  else
    echo "  MISS $lib"
  fi
done
