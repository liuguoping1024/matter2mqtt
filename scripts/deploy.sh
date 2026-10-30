#!/usr/bin/env bash
# 把 matter2mqtt 与内置 PAA 快照部署到开发板。
#
# 环境变量(均可覆盖):
#   TARGET       armbian(默认)/ buildroot
#   BOARD        开发板 ssh 地址
#   CHIP_ROOT    connectedhomeip 源码目录,PAA 快照取自其中
#   DEPLOY_PAA   1(默认)同时部署 PAA 快照,0 只部署程序
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
TARGET=${TARGET:-armbian}
BOARD=${BOARD:-root@192.168.66.8}
CHIP_ROOT=${CHIP_ROOT:-/root/project/chip-build/src}
DEPLOY_PAA=${DEPLOY_PAA:-1}

if [ "$DEPLOY_PAA" = 1 ]; then
  STAGE=$(mktemp -d)
  trap 'rm -rf "$STAGE"' EXIT
  mkdir -p "$STAGE/production" "$STAGE/test"
  cp "$CHIP_ROOT"/credentials/production/paa-root-certs/*.der "$STAGE/production/"
  cp "$CHIP_ROOT"/credentials/development/paa-root-certs/*.der "$STAGE/test/"
  tar -C "$STAGE" -cf - production test | ssh "$BOARD" \
    'rm -rf /usr/share/matter2mqtt/paa && mkdir -p /usr/share/matter2mqtt/paa && tar -C /usr/share/matter2mqtt/paa -xf -'
fi

# 开发板走 Wi-Fi,大包丢得厉害,传输常卡住:用 rsync 断点续传,校验通过才替换,不会换上半截文件。
BINARY="$ROOT/out/$TARGET/matter2mqtt.stripped"
SUM=$(sha256sum "$BINARY" | cut -d' ' -f1)
for attempt in 1 2 3 4 5 6 7 8; do
  if rsync -z --partial --inplace --timeout=20 "$BINARY" "$BOARD:/usr/local/bin/matter2mqtt.new"; then
    break
  fi
  echo "transfer interrupted, retrying ($attempt)"
done
ssh "$BOARD" "echo '$SUM  /usr/local/bin/matter2mqtt.new' | sha256sum -c --quiet && chmod 755 /usr/local/bin/matter2mqtt.new && mv -f /usr/local/bin/matter2mqtt.new /usr/local/bin/matter2mqtt"
ssh "$BOARD" 'ls -l /usr/local/bin/matter2mqtt; for d in production test; do echo "paa/$d: $(ls /usr/share/matter2mqtt/paa/$d | wc -l)"; done'
