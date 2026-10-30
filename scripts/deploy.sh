#!/usr/bin/env bash
# 把 matter2mqtt 与内置 PAA 快照部署到开发板。
#
# 环境变量(均可覆盖):
#   TARGET       armbian(默认)/ buildroot
#   BOARD        开发板 ssh 地址
#   CHIP_ROOT    connectedhomeip 源码目录,PAA 快照取自其中
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
TARGET=${TARGET:-armbian}
BOARD=${BOARD:-root@192.168.66.8}
CHIP_ROOT=${CHIP_ROOT:-/root/project/chip-build/src}

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT

mkdir -p "$STAGE/production" "$STAGE/test"
cp "$CHIP_ROOT"/credentials/production/paa-root-certs/*.der "$STAGE/production/"
cp "$CHIP_ROOT"/credentials/development/paa-root-certs/*.der "$STAGE/test/"

tar -C "$STAGE" -cf - production test | ssh "$BOARD" \
  'rm -rf /usr/share/matter2mqtt/paa && mkdir -p /usr/share/matter2mqtt/paa && tar -C /usr/share/matter2mqtt/paa -xf -'
# 先传到临时名再改名,程序在运行时也能替换。
scp -q "$ROOT/out/$TARGET/matter2mqtt.stripped" "$BOARD:/usr/local/bin/matter2mqtt.new"
ssh "$BOARD" 'chmod 755 /usr/local/bin/matter2mqtt.new && mv /usr/local/bin/matter2mqtt.new /usr/local/bin/matter2mqtt'
ssh "$BOARD" 'ls -l /usr/local/bin/matter2mqtt; for d in production test; do echo "paa/$d: $(ls /usr/share/matter2mqtt/paa/$d | wc -l)"; done'
