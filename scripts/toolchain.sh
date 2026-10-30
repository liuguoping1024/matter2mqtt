# 由 build.sh / build-chip-tool.sh source,按 TARGET 设置交叉编译环境。
#
# TARGET=armbian(默认)
#   用 Debian 多架构提供的交叉编译器与 arm64 库,版本与开发板一致(gcc 12 / glibc 2.36)。
#   前置:
#     dpkg --add-architecture arm64 && apt-get update
#     apt-get install crossbuild-essential-arm64 libssl-dev:arm64 libdbus-1-dev:arm64 \
#         libglib2.0-dev:arm64 libavahi-client-dev:arm64 libreadline-dev:arm64 libyaml-dev:arm64 \
#         libsqlite3-dev:arm64 libmosquitto-dev:arm64 libcjson-dev:arm64
# TARGET=buildroot
#   用产品 SDK 的工具链(gcc 10.2)与 Buildroot sysroot(glibc 2.31)。
#
# 环境变量(均可覆盖):
#   CHIP_ROOT    connectedhomeip 源码目录,需已执行过 scripts/bootstrap.sh
#   SDK_ROOT     产品 SDK 目录(buildroot)
#   BR_OUTPUT    Buildroot 输出目录(buildroot)
#   CROSS        交叉工具链前缀
#   SYSROOT      sysroot,空表示不用(armbian)
#   IS_DEBUG     true/false
#   CHIP_MDNS    platform(avahi,架构决议)/ minimal(CHIP 自带,Linux 下的 CHIP 默认值)

TARGET=${TARGET:-armbian}
CHIP_ROOT=${CHIP_ROOT:-/root/project/chip-build/src}
IS_DEBUG=${IS_DEBUG:-false}
CHIP_MDNS=${CHIP_MDNS:-platform}

case "$TARGET" in
armbian)
  CROSS=${CROSS:-aarch64-linux-gnu-}
  SYSROOT=${SYSROOT:-}
  # 不设 sysroot 时 CHIP 的 pkg-config 直接读环境变量;ninja 触发 gn 重新生成时也需要它。
  export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
  ;;
buildroot)
  SDK_ROOT=${SDK_ROOT:-/root/linuxbox/sdk_a113x_2025r1}
  BR_OUTPUT=${BR_OUTPUT:-$SDK_ROOT/build/output/axg_hubv3_a64_k54_full_release}
  # Buildroot 的 host/bin 包装器和 staging 软链接写死了 SDK 原编译机的路径,这里直接用实际目录。
  CROSS=${CROSS:-$SDK_ROOT/toolchain/gcc/linux-x86/aarch64/gcc-arm-10.2-2020.11-x86_64-aarch64-none-linux-gnu/bin/aarch64-none-linux-gnu-}
  SYSROOT=${SYSROOT:-$BR_OUTPUT/host/aarch64-buildroot-linux-gnu/sysroot}
  ;;
*)
  echo "unknown TARGET: $TARGET" >&2
  exit 1
  ;;
esac

GN_TOOLCHAIN_ARGS="
  target_os=\"linux\"
  target_cpu=\"arm64\"
  is_clang=false
  custom_toolchain=\"custom\"
  target_cc=\"${CROSS}gcc\"
  target_cxx=\"${CROSS}g++\"
  target_ar=\"${CROSS}ar\"
  sysroot=\"${SYSROOT}\"
  is_debug=${IS_DEBUG}
  chip_mdns=\"${CHIP_MDNS}\"
"

# activate.sh 在当前目录检查子模块,需在 CHIP_ROOT 下 source。
activate_chip() {
  pushd "$CHIP_ROOT" >/dev/null
  set +u
  source scripts/activate.sh >/dev/null
  set -u
  popd >/dev/null
}
