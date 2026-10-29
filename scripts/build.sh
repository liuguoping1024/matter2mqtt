#!/usr/bin/env bash
# 交叉编译 matter2mqtt。TARGET 与其余环境变量见 scripts/toolchain.sh。
#
#   OUT          输出目录,默认 out/<TARGET>
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
source "$ROOT/scripts/toolchain.sh"
OUT=${OUT:-$ROOT/out/$TARGET}

# connectedhomeip 将来作为 submodule 放在 third_party/connectedhomeip;在那之前链接到 CHIP_ROOT。
if [ ! -e "$ROOT/third_party/connectedhomeip" ]; then
  ln -s "$CHIP_ROOT" "$ROOT/third_party/connectedhomeip"
fi

activate_chip
cd "$ROOT"
gn gen "$OUT" --args="$GN_TOOLCHAIN_ARGS"
ninja -C "$OUT" matter2mqtt

"${CROSS}strip" -o "$OUT/matter2mqtt.stripped" "$OUT/matter2mqtt"
ls -l "$OUT/matter2mqtt" "$OUT/matter2mqtt.stripped"
