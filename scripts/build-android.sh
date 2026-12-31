#!/usr/bin/env bash
# Сборка ptreader.apk без Gradle: aapt2 + javac + d8 + zipalign + apksigner.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
APP_DIR="$ROOT/apps/android/app"
OUT="$ROOT/build/android"
DIST="$ROOT/dist/ptreader-android"
MIN_SDK="${MIN_SDK:-26}"
TARGET_SDK="${TARGET_SDK:-35}"
VERSION_NAME="$(tr -d '[:space:]' < "$ROOT/VERSION")"
VERSION_CODE="$(python3 - <<'PY'
from pathlib import Path
parts = Path("VERSION").read_text(encoding="utf-8").strip().split(".")
nums = [int(p) for p in parts[:3]]
while len(nums) < 3:
    nums.append(0)
print(nums[0] * 10000 + nums[1] * 100 + nums[2])
PY
)"

find_sdk() {
  local candidates=(
    "${ANDROID_HOME:-}"
    "${ANDROID_SDK_ROOT:-}"
    "$HOME/Library/Android/sdk"
    "$HOME/Android/Sdk"
  )
  local c
  for c in "${candidates[@]}"; do
    if [[ -n "$c" && -d "$c/build-tools" ]]; then
      printf '%s\n' "$c"
      return 0
    fi
  done
  echo "Android SDK не найден (нет build-tools)" >&2
  exit 1
}

find_jdk() {
  local candidates=(
    "/Applications/Android Studio.app/Contents/jbr/Contents/Home"
    "${JAVA_HOME:-}"
  )
  local c
  for c in "${candidates[@]}"; do
    if [[ -n "$c" && -x "$c/bin/javac" ]]; then
      printf '%s\n' "$c"
      return 0
    fi
  done
  echo "JDK не найден (нужен javac)" >&2
  exit 1
}

SDK="$(find_sdk)"
JDK="$(find_jdk)"
export JAVA_HOME="$JDK"
export PATH="$JDK/bin:$PATH"

BUILD_TOOLS="$(ls -1 "$SDK/build-tools" | sort -t. -k1,1n -k2,2n -k3,3n | tail -n 1)"
PLATFORM="$(ls -1 "$SDK/platforms" | grep -E '^android-[0-9]+$' | sort -t- -k2,2n | tail -n 1)"
if [[ -z "$BUILD_TOOLS" || -z "$PLATFORM" ]]; then
  echo "нет build-tools или platforms" >&2
  exit 1
fi

BT="$SDK/build-tools/$BUILD_TOOLS"
ANDROID_JAR="$SDK/platforms/$PLATFORM/android.jar"
AAPT2="$BT/aapt2"
D8="$BT/d8"
ZIPALIGN="$BT/zipalign"
APKSIGNER="$BT/apksigner"
JAVAC="$JDK/bin/javac"
KEYTOOL="$JDK/bin/keytool"
JAR="$JDK/bin/jar"

echo "SDK: $SDK"
echo "build-tools: $BUILD_TOOLS, platform: $PLATFORM, version: $VERSION_NAME ($VERSION_CODE)"

rm -rf "$OUT"
mkdir -p "$OUT" "$DIST" "$OUT/gen" "$OUT/classes" "$OUT/dex" "$OUT/flat"

RES_DIR="$APP_DIR/src/main/res"
MANIFEST="$APP_DIR/src/main/AndroidManifest.xml"
SRC_DIR="$APP_DIR/src/main/java"
RES_ZIP="$OUT/resources.zip"
UNSIGNED="$OUT/app-unsigned.apk"
ALIGNED="$OUT/app-aligned.apk"
SIGNED="$OUT/ptreader.apk"

echo "aapt2 compile..."
if [[ -d "$RES_DIR" ]] && find "$RES_DIR" -type f | grep -q .; then
  "$AAPT2" compile --dir "$RES_DIR" -o "$OUT/flat"
fi

echo "aapt2 link..."
LINK_ARGS=(
  link
  -o "$RES_ZIP"
  --manifest "$MANIFEST"
  -I "$ANDROID_JAR"
  --java "$OUT/gen"
  --min-sdk-version "$MIN_SDK"
  --target-sdk-version "$TARGET_SDK"
  --version-code "$VERSION_CODE"
  --version-name "$VERSION_NAME"
  --auto-add-overlay
)
FLAT_FILES=()
while IFS= read -r flat; do
  FLAT_FILES+=("$flat")
done < <(find "$OUT/flat" -type f -name '*.flat' 2>/dev/null || true)
if [[ ${#FLAT_FILES[@]} -gt 0 ]]; then
  LINK_ARGS+=("${FLAT_FILES[@]}")
fi
"$AAPT2" "${LINK_ARGS[@]}"

echo "javac..."
SOURCES=()
while IFS= read -r src; do
  SOURCES+=("$src")
done < <(find "$SRC_DIR" -type f -name '*.java')
while IFS= read -r src; do
  SOURCES+=("$src")
done < <(find "$OUT/gen" -type f -name '*.java' 2>/dev/null || true)
if [[ ${#SOURCES[@]} -eq 0 ]]; then
  echo "нет исходников .java" >&2
  exit 1
fi
LIGHT_LIB="$ROOT/apps/android/third_party/hiddenapibypass-6.1.jar"
if [[ ! -f "$LIGHT_LIB" ]]; then
  echo "нет $LIGHT_LIB" >&2
  exit 1
fi
"$JAVAC" --release 17 -encoding UTF-8 -classpath "$ANDROID_JAR:$LIGHT_LIB" -d "$OUT/classes" -nowarn "${SOURCES[@]}"

echo "d8..."
CLASS_FILES=()
while IFS= read -r cls; do
  CLASS_FILES+=("$cls")
done < <(find "$OUT/classes" -type f -name '*.class')
"$D8" --lib "$ANDROID_JAR" --min-api "$MIN_SDK" --output "$OUT/dex" "${CLASS_FILES[@]}" "$LIGHT_LIB"

echo "упаковка apk..."
cp "$RES_ZIP" "$UNSIGNED"
"$JAR" uf "$UNSIGNED" -C "$OUT/dex" classes.dex
"$ZIPALIGN" -f 4 "$UNSIGNED" "$ALIGNED"

KEYSTORE="$ROOT/local/ptreader-release.jks"
STORE_PASS="ptreader-local"
if [[ ! -f "$KEYSTORE" ]]; then
  mkdir -p "$(dirname "$KEYSTORE")"
  echo "создаю локальный ключ подписи..."
  "$KEYTOOL" -genkeypair -v -keystore "$KEYSTORE" -alias ptreader -keyalg RSA \
    -keysize 2048 -validity 10000 -storepass "$STORE_PASS" -keypass "$STORE_PASS" \
    -dname "CN=ptreader, O=jdoe, C=RU"
fi
"$APKSIGNER" sign --ks "$KEYSTORE" --ks-key-alias ptreader \
  --ks-pass "pass:$STORE_PASS" --key-pass "pass:$STORE_PASS" \
  --out "$SIGNED" "$ALIGNED"
"$APKSIGNER" verify --print-certs "$SIGNED" | head -n 3

cp "$SIGNED" "$DIST/ptreader.apk"
ls -l "$DIST/ptreader.apk"
echo "APK OK: $DIST/ptreader.apk"
