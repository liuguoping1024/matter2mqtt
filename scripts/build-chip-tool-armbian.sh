#!/usr/bin/env bash
# M0:在 x86_64 Debian 12 上交叉编译 Armbian(aarch64)版 chip-tool。
#
# 用 Debian 多架构提供的交叉编译器与 arm64 库,版本与开发板一致(gcc 12 / glibc 2.36)。
# 前置:
#   dpkg --add-architecture arm64 && apt-get update
#   apt-get install crossbuild-essential-arm64 libssl-dev:arm64 libdbus-1-dev:arm64 \
#       libglib2.0-dev:arm64 libavahi-client-dev:arm64 libreadline-dev:arm64
#   CHIP_ROOT 下已执行过 scripts/bootstrap.sh
#
# 环境变量(均可覆盖):
#   CHIP_ROOT    connectedhomeip 源码目录
#   OUT          输出目录
#   CROSS        交叉工具链前缀
#   IS_DEBUG     true/false
#   CHIP_MDNS    platform(avahi,架构决议)/ minimal(CHIP 自带,Linux 下的 CHIP 默认值)
set -euo pipefail

CHIP_ROOT=${CHIP_ROOT:-/root/project/chip-build/src}
OUT=${OUT:-$CHIP_ROOT/out/armbian-arm64-chip-tool}
CROSS=${CROSS:-aarch64-linux-gnu-}
IS_DEBUG=${IS_DEBUG:-false}
CHIP_MDNS=${CHIP_MDNS:-platform}

# 不设 sysroot 时 CHIP 的 pkg-config 直接读环境变量;ninja 触发 gn 重新生成时也需要它。
export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig

cd "$CHIP_ROOT"
set +u
source scripts/activate.sh >/dev/null
set -u

gn gen "$OUT" --root=examples/chip-tool --args="
  target_os=\"linux\"
  target_cpu=\"arm64\"
  is_clang=false
  custom_toolchain=\"custom\"
  target_cc=\"${CROSS}gcc\"
  target_cxx=\"${CROSS}g++\"
  target_ar=\"${CROSS}ar\"
  is_debug=${IS_DEBUG}
  chip_mdns=\"${CHIP_MDNS}\"
"
ninja -C "$OUT" chip-tool

"${CROSS}strip" -o "$OUT/chip-tool.stripped" "$OUT/chip-tool"
file "$OUT/chip-tool.stripped"
ls -l "$OUT/chip-tool" "$OUT/chip-tool.stripped"
