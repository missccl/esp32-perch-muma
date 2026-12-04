#!/usr/bin/env bash
# Build the SpotPear 1.54 firmware and package one merged 0x0 image for Web Serial.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/web/static/firmware"
ENV_NAME="spotpear-muma-1-54"
ID="spotpear-muma-1-54"
NAME="SpotPear ESP32-S3-AI-1.54-MUMA"
IMAGE="lyrebird-$ID.bin"
BUILD="$ROOT/.pio/build/$ENV_NAME"

if [ -x "$ROOT/.venv/bin/pio" ]; then
  DEFAULT_PIO="$ROOT/.venv/bin/pio"
  DEFAULT_PYTHON="$ROOT/.venv/bin/python"
else
  DEFAULT_PIO="$(command -v pio || echo "$HOME/.platformio/penv/bin/pio")"
  DEFAULT_PYTHON="$(command -v python3)"
fi
PIO="${PIO:-$DEFAULT_PIO}"
PYTHON="${PYTHON:-$DEFAULT_PYTHON}"
ESPTOOL="${ESPTOOL:-$HOME/.platformio/packages/tool-esptoolpy/esptool.py}"

[ -f "$ESPTOOL" ] || { echo "missing: $ESPTOOL" >&2; exit 1; }
VERSION="$(git -C "$ROOT" describe --tags --always --dirty 2>/dev/null || echo dev)"

mkdir -p "$OUT"
rm -f "$OUT"/lyrebird-fire.bin "$OUT"/lyrebird-cores3.bin \
      "$OUT"/manifest-fire.json "$OUT"/manifest-cores3.json \
      "$OUT"/lyrebird-waveshare-amoled-2-16.bin \
      "$OUT"/manifest-waveshare-amoled-2-16.json

echo "==> building $ENV_NAME"
"$PIO" run -e "$ENV_NAME" -d "$ROOT"

"$PYTHON" "$ESPTOOL" --chip esp32s3 merge_bin \
  -o "$OUT/$IMAGE" \
  --flash_mode keep --flash_freq keep --flash_size keep \
  0x0         "$BUILD/bootloader.bin" \
  0x8000      "$BUILD/partitions.bin" \
  0x10000     "$BUILD/firmware.bin"

cat > "$OUT/manifest-$ID.json" <<EOF
{
  "name": "Lyrebird — $NAME",
  "version": "$VERSION",
  "new_install_prompt_erase": false,
  "builds": [
    {
      "chipFamily": "ESP32-S3",
      "parts": [{ "path": "$IMAGE", "offset": 0 }]
    }
  ]
}
EOF

cat > "$OUT/firmware.json" <<EOF
{
  "version": "$VERSION",
  "boards": [
    {
      "id": "$ID",
      "name": "$NAME",
      "chip": "esp32s3",
      "chipFamily": "ESP32-S3",
      "image": "$IMAGE",
      "imageOffset": 0
    }
  ]
}
EOF

echo "$OUT/$IMAGE ($(du -h "$OUT/$IMAGE" | cut -f1))"
echo "done — version $VERSION"
