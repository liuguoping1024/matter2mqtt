#!/usr/bin/env bash
# 在开发板上装好长时间运行测试:matter2mqtt 常驻 + scripts/soak.py。开机自启,到 UNTIL 自动停止并禁用。
#
# 环境变量:
#   BOARD        开发板 ssh 地址
#   UNTIL        结束时间,ISO 8601,带时区
#   FIRST_DELAY  第一次启动时先等多少秒,给人留时间看灯
#   STORAGE      matter2mqtt 的存储目录,里面的 config.yaml 决定 MQTT 前缀和账号
#
# 手动结束:systemctl disable --now m2m-soak.service m2m-soak-daemon.service
# 看结果:  python3 /root/m1/soak/soak.py --report /root/m1/soak/soak.jsonl
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
BOARD=${BOARD:-root@192.168.66.8}
UNTIL=${UNTIL:?need UNTIL, e.g. 2026-11-02T10:00:00+08:00}
FIRST_DELAY=${FIRST_DELAY:-0}
STORAGE=${STORAGE:-/root/m1/data}

rsync -z --partial --timeout=30 "$ROOT/scripts/soak.py" "$BOARD:/tmp/m2m-soak.py"

ssh "$BOARD" "UNTIL='$UNTIL' FIRST_DELAY='$FIRST_DELAY' STORAGE='$STORAGE' bash -s" <<'REMOTE'
set -euo pipefail
mkdir -p -m 700 /root/m1/soak
mv -f /tmp/m2m-soak.py /root/m1/soak/soak.py

# mosquitto_pub/sub 的账号取自 matter2mqtt 的配置文件,不写进命令行和 unit。
umask 077
user=$(sed -n 's/^mqtt-username: //p' "$STORAGE/config.yaml")
password=$(sed -n 's/^mqtt-password: //p' "$STORAGE/config.yaml")
mkdir -p /root/m1/soak/mqtt
for tool in mosquitto_pub mosquitto_sub; do
  printf -- '-h 127.0.0.1\n-u %s\n-P %s\n' "$user" "$password" > "/root/m1/soak/mqtt/$tool"
done
rm -f /root/m1/soak/mqtt.conf
prefix=$(sed -n 's/^mqtt-prefix: //p' "$STORAGE/config.yaml")
umask 022

cat > /etc/systemd/system/m2m-soak-daemon.service <<EOF
[Unit]
Description=matter2mqtt soak test daemon
After=network-online.target mosquitto.service otbr-agent.service
Wants=network-online.target

[Service]
ExecStart=/usr/local/bin/matter2mqtt --storage-path $STORAGE --log-file /root/m1/soak/daemon.log
Restart=always
RestartSec=10

[Install]
WantedBy=multi-user.target
EOF

cat > /etc/systemd/system/m2m-soak.service <<EOF
[Unit]
Description=matter2mqtt soak test, controls the lights on a schedule
After=m2m-soak-daemon.service

[Service]
ExecStart=/usr/bin/python3 /root/m1/soak/soak.py --prefix $prefix --until $UNTIL --first-delay $FIRST_DELAY --stop-units m2m-soak.service,m2m-soak-daemon.service
Restart=on-failure
RestartSec=30

[Install]
WantedBy=multi-user.target
EOF

systemctl daemon-reload
systemctl enable --now m2m-soak-daemon.service m2m-soak.service
systemctl is-active m2m-soak-daemon.service m2m-soak.service
REMOTE
