#!/bin/bash
# Build the BLN-AN00 DTB: 4.19 mt6833 base DTB + bln_an00 board overlay.
# Usage: scripts/build_bln_dtb.sh <out_dir> <dest_dir>
set -euo pipefail

OUT="${1:-out}"
DEST="${2:-$OUT/dtb}"
SRC=arch/arm64/boot/dts/mediatek

CPP_FLAGS=(
  -E -nostdinc -undef -D__DTS__
  -I scripts/dtc/include-prefixes
  -I arch/arm64/boot/dts
  -I arch/arm64/boot/dts/include
  -I arch/arm64/boot/dts/mediatek
  -I include
  -I "$OUT/include"
  -I "$PWD/$OUT/include"
  -x assembler-with-cpp
)

mkdir -p "$DEST" "$OUT/dtb-tmp"
DTC="$OUT/scripts/dtc/dtc"
[ -x "$DTC" ] || DTC="$(command -v dtc)"

echo "== preprocess mt6833.dts"
gcc "${CPP_FLAGS[@]}" -o "$OUT/dtb-tmp/mt6833.dts.tmp" "$SRC/mt6833.dts"
echo "== preprocess bln_an00.dts"
gcc "${CPP_FLAGS[@]}" -o "$OUT/dtb-tmp/bln_an00.dts.tmp" "$SRC/bln_an00.dts"

DTC_INC=(-i "$SRC" -i scripts/dtc/include-prefixes -i arch/arm64/boot/dts)
echo "== dtc base"
"$DTC" -@ -O dtb -o "$DEST/mt6833.dtb" -b 0 "${DTC_INC[@]}" "$OUT/dtb-tmp/mt6833.dts.tmp"
echo "== dtc overlay"
"$DTC" -@ -O dtb -o "$DEST/bln_an00.dtbo" -b 0 "${DTC_INC[@]}" "$OUT/dtb-tmp/bln_an00.dts.tmp"

echo "== merge base + overlay"
if command -v fdtoverlay >/dev/null 2>&1; then
  fdtoverlay -i "$DEST/mt6833.dtb" -o "$DEST/bln_an00.dtb" "$DEST/bln_an00.dtbo"
else
  echo "ERROR: fdtoverlay not found" >&2
  exit 1
fi
ls -l "$DEST"
