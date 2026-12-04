#!/usr/bin/env bash
set -euo pipefail
mkdir -p "$HOME/Tools"
cd "$HOME/Tools"
TGZ=armv7-eabihf--glibc--stable-2024.02-1.tar.bz2
URL="https://toolchains.bootlin.com/downloads/releases/toolchains/armv7-eabihf/tarballs/${TGZ}"
DIR="${TGZ%.tar.bz2}"
if [[ ! -d "$DIR" ]]; then
  echo "Downloading Bootlin armv7 toolchain..."
  curl -L --retry 3 -o "$TGZ" "$URL"
  tar -xjf "$TGZ"
fi
GCC="$HOME/Tools/$DIR/bin/arm-buildroot-linux-gnueabihf-gcc"
if [[ ! -x "$GCC" ]]; then
  GCC=$(find "$HOME/Tools/$DIR" -name 'arm-*-gcc' -type f | head -1 || true)
fi
if [[ -z "${GCC}" || ! -x "$GCC" ]]; then
  echo "Bootlin gcc not found under $HOME/Tools/$DIR" >&2
  exit 1
fi
echo "GCC=$GCC"
"$GCC" --version | head -1
