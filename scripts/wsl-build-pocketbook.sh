#!/usr/bin/env bash
# Build ptreader.app for PocketBook (ARMv7, softfp ABI of the firmware).
#
# TLS: the firmware ships libcurl built against OpenSSL 1.0.2 together with
# libssl/libcrypto/libz/libcares, so HTTPS works without shipping our own TLS
# stack. We link those shared objects; nothing extra has to be copied to the
# device.
set -euo pipefail

ROOT_WIN="${1:-/mnt/c/Users/papat/Projects/ptreader}"
INK_WIN="${2:-/mnt/c/Users/papat/Tools/pocketbook-inkview/608}"
SDK="/mnt/c/Users/papat/Tools/pocketbook/SDK-B288/usr/arm-obreey-linux-gnueabi/sysroot"
OUT="$ROOT_WIN/build/ptreader.app"
STUB="$ROOT_WIN/third_party/stubs"
DIST="$ROOT_WIN/dist/ptreader-pb"

TOOLROOT="$HOME/Tools/armv7-eabihf--glibc--stable-2024.02-1"
GCC="$TOOLROOT/bin/arm-buildroot-linux-gnueabihf-gcc"
SYSROOT="$TOOLROOT/arm-buildroot-linux-gnueabihf/sysroot"

if [[ ! -x "$GCC" ]]; then
  echo "Bootlin gcc missing at $GCC" >&2
  exit 1
fi

mkdir -p "$ROOT_WIN/build" "$STUB" "$DIST"

# The 7z archive was unpacked on Windows, which drops symlinks; recreate the
# few soname links the linker needs. Copies live in a scratch dir so the SDK
# itself is not modified.
DEVLIB="$ROOT_WIN/build/devlibs-arm"
rm -rf "$DEVLIB"
mkdir -p "$DEVLIB"
CURLDIR="$SDK/libcurl-openssl/usr/lib"
for lib in libssl.so.1.0.0 libcrypto.so.1.0.0 libz.so.1.2.11 libcares.so.2.2.0; do
  cp -f "$SDK/usr/lib/$lib" "$DEVLIB/" 2>/dev/null || { echo "missing $lib in SDK" >&2; exit 1; }
done
cp -f "$CURLDIR/libcurl.so.4.7.0" "$DEVLIB/"
ln -sf libcurl.so.4.7.0   "$DEVLIB/libcurl.so"
ln -sf libcurl.so.4.7.0   "$DEVLIB/libcurl.so.4"
ln -sf libssl.so.1.0.0    "$DEVLIB/libssl.so"
ln -sf libcrypto.so.1.0.0 "$DEVLIB/libcrypto.so"
ln -sf libz.so.1.2.11     "$DEVLIB/libz.so"
ln -sf libcares.so.2.2.0  "$DEVLIB/libcares.so"
ln -sf libcares.so.2.2.0  "$DEVLIB/libcares.so.2"

[[ -f "$STUB/zlib.h" ]] || printf '%s\n' \
  '#ifndef ZLIB_H' '#define ZLIB_H' \
  'typedef unsigned char Bytef;' 'typedef unsigned long uLong;' '#endif' >"$STUB/zlib.h"

SRCS=(
  "$ROOT_WIN/apps/pocketbook/ptreader_pb.c"
  "$ROOT_WIN/src/authors/pt_author.c"
  "$ROOT_WIN/src/reader/pt_gestures.c"
  "$ROOT_WIN/src/reader/pt_pager.c"
  "$ROOT_WIN/src/sync/pt_progress.c"
  "$ROOT_WIN/src/sync/pt_docid.c"
  "$ROOT_WIN/src/sync/pt_http.c"
  "$ROOT_WIN/src/sync/pt_sync_client.c"
  "$ROOT_WIN/src/fs/pt_fs.c"
  "$ROOT_WIN/src/formats/pt_fb2_meta.c"
  "$ROOT_WIN/src/formats/pt_fb2_text.c"
  "$ROOT_WIN/src/formats/pt_cover.c"
  "$ROOT_WIN/src/formats/pt_codec.c"
  "$ROOT_WIN/src/formats/pt_zip.c"
  "$ROOT_WIN/src/formats/pt_book.c"
  "$ROOT_WIN/src/reader/pt_layout.c"
  "$ROOT_WIN/src/library/pt_library.c"
  "$ROOT_WIN/src/config/pt_settings.c"
  "$ROOT_WIN/src/update/pt_update.c"
)

"$GCC" -std=c11 -O2 -DHAVE_INKVIEW=1 -DPT_HTTP_CURL=1 \
  --sysroot="$SYSROOT" \
  -I"$ROOT_WIN/include" -I"$INK_WIN" -I"$STUB" -I"$SDK/usr/include" \
  -o "$OUT" "${SRCS[@]}" \
  -L"$INK_WIN" -L"$DEVLIB" \
  -linkview -lcurl -lz -lcares -lpthread -lm \
  -Wl,-rpath-link,"$INK_WIN" -Wl,-rpath-link,"$DEVLIB" \
  -Wl,--dynamic-linker=/lib/ld-linux.so.3

cp -f "$OUT" "$DIST/ptreader.app"
cp -f "$ROOT_WIN/ptreader.conf.example" "$DIST/" 2>/dev/null || true

file "$OUT"
echo "--- NEEDED ---"
readelf -d "$OUT" | grep NEEDED || true
ls -la "$OUT"
