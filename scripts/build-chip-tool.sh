#!/usr/bin/env bash
# M0:交叉编译 aarch64 版 chip-tool。TARGET 与其余环境变量见 scripts/toolchain.sh。
#
#   OUT          输出目录,默认 $CHIP_ROOT/out/<TARGET>-arm64-chip-tool
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
source "$ROOT/scripts/toolchain.sh"
OUT=${OUT:-$CHIP_ROOT/out/$TARGET-arm64-chip-tool}

activate_chip
cd "$CHIP_ROOT"
gn gen "$OUT" --root=examples/chip-tool --args="$GN_TOOLCHAIN_ARGS"
ninja -C "$OUT" chip-tool

"${CROSS}strip" -o "$OUT/chip-tool.stripped" "$OUT/chip-tool"
file "$OUT/chip-tool.stripped"
ls -l "$OUT/chip-tool" "$OUT/chip-tool.stripped"
