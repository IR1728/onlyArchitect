#!/usr/bin/env bash
set -euo pipefail

# Build clean-room eapx-writer (Apache-2.0 Jackcess) into a standalone native binary
# via GraalVM native-image (or fallback JAR bundle if native-image is unavailable).

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="${1:-$SCRIPT_DIR/out}"
LIB_DIR="$OUT_DIR/libs"
CLASSES_DIR="$OUT_DIR/classes"

mkdir -p "$LIB_DIR" "$CLASSES_DIR"

JACKCESS_VER="4.0.8"
LANG3_VER="3.17.0"
LOGGING_VER="1.3.4"

download_jar() {
  local group_path="$1" artifact="$2" ver="$3"
  local jar="${artifact}-${ver}.jar"
  local dst="$LIB_DIR/$jar"
  if [ ! -s "$dst" ]; then
    local url="https://repo1.maven.org/maven2/${group_path}/${artifact}/${ver}/${jar}"
    echo "Downloading ${jar}..."
    curl -fsSL --retry 5 --retry-all-errors -o "$dst" "$url"
  fi
}

download_jar "com/healthmarketscience/jackcess" "jackcess" "$JACKCESS_VER"
download_jar "org/apache/commons" "commons-lang3" "$LANG3_VER"
download_jar "commons-logging" "commons-logging" "$LOGGING_VER"

SEP=":"
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) SEP=";" ;;
esac

CP="$LIB_DIR/jackcess-${JACKCESS_VER}.jar${SEP}$LIB_DIR/commons-lang3-${LANG3_VER}.jar${SEP}$LIB_DIR/commons-logging-${LOGGING_VER}.jar"

echo "Compiling EapxWriter.java..."
javac --release 17 -encoding UTF-8 -cp "$CP" -d "$CLASSES_DIR" "$SCRIPT_DIR/src/EapxWriter.java"
mkdir -p "$CLASSES_DIR/META-INF/native-image"
cp "$SCRIPT_DIR/src/META-INF/native-image/reflect-config.json" "$CLASSES_DIR/META-INF/native-image/"
cp "$SCRIPT_DIR/src/META-INF/native-image/resource-config.json" "$CLASSES_DIR/META-INF/native-image/"

jar --create --file "$OUT_DIR/eapx-writer.jar" --main-class EapxWriter -C "$CLASSES_DIR" .

if command -v native-image >/dev/null 2>&1; then
  BIN_NAME="eapx-writer"
  if [ "$SEP" = ";" ]; then BIN_NAME="eapx-writer.exe"; fi
  echo "Building standalone native binary via GraalVM native-image -> $OUT_DIR/$BIN_NAME"
  native-image \
    --no-fallback \
    -O2 \
    -H:+AddAllCharsets \
    "-H:IncludeResources=com/healthmarketscience/jackcess/.*" \
    -Dorg.apache.commons.logging.Log=org.apache.commons.logging.impl.NoOpLog \
    -cp "${OUT_DIR}/eapx-writer.jar${SEP}${CP}" \
    EapxWriter \
    -o "$OUT_DIR/$BIN_NAME"
  "$OUT_DIR/$BIN_NAME" --version
  "$OUT_DIR/$BIN_NAME" --self-test
else
  echo "native-image not found; built runnable JAR at $OUT_DIR/eapx-writer.jar"
  java -cp "${OUT_DIR}/eapx-writer.jar${SEP}${CP}" EapxWriter --version
  java -cp "${OUT_DIR}/eapx-writer.jar${SEP}${CP}" EapxWriter --self-test
fi
