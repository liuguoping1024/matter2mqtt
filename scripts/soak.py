#!/usr/bin/env python3
"""长时间运行测试:定时通过 MQTT 控制灯,核对设备上报的状态,记录日志。

在开发板上运行,只用标准库和 mosquitto_pub / mosquitto_sub。MQTT 账号放在 --mqtt-config-dir 下的
mosquitto_pub、mosquitto_sub 文件里(两个工具经 XDG_CONFIG_HOME 读),不出现在命令行。

每隔 --interval 秒动一盏灯(轮流),发完等 <prefix>/<node> 上报符合预期的状态才算成功。
日志是 JSON Lines:
  action     一条命令的结果和耗时
  link       availability、bridge/state 的变化
  daemon     matter2mqtt 进程变化(崩溃重启)
  sample     每小时的内存、消息量

看结果:soak.py --report <日志>
"""

import argparse
import collections
import datetime
import json
import os
import subprocess
import sys
import threading
import time


def near(value, target, tolerance):
    return isinstance(value, (int, float)) and abs(value - target) <= tolerance


def color_of(state):
    color = state.get("color")
    return color if isinstance(color, dict) else {}


def hs(hue, saturation):
    return (
        {"color": {"hue": hue, "saturation": saturation}},
        lambda s: s.get("color_mode") == "hs" and near(color_of(s).get("hue"), hue, 3) and near(color_of(s).get("saturation"), saturation, 3),
    )


# (名字, 发送的内容, 判断设备是否到位)。相邻两步的状态都不同,否则「到位」说明不了什么。
SEQUENCE = [
    ("on", {"state": "ON"}, lambda s: s.get("state") == "ON"),
    ("bright_254", {"brightness": 254}, lambda s: s.get("brightness") == 254),
    ("red", *hs(0, 100)),
    ("green", *hs(120, 100)),
    ("blue", *hs(240, 100)),
    ("bright_80", {"brightness": 80}, lambda s: s.get("brightness") == 80),
    ("xy", {"color": {"x": 0.3, "y": 0.3}}, lambda s: s.get("color_mode") == "xy" and near(color_of(s).get("x"), 0.3, 0.002) and near(color_of(s).get("y"), 0.3, 0.002)),
    ("warm", {"color_temp": 370}, lambda s: s.get("color_mode") == "color_temp" and s.get("color_temp") == 370),
    ("cool", {"color_temp": 250}, lambda s: s.get("color_mode") == "color_temp" and s.get("color_temp") == 250),
    ("off", {"state": "OFF"}, lambda s: s.get("state") == "OFF"),
]


class Soak:
    def __init__(self, args):
        self.args = args
        self.log_file = open(args.log, "a", buffering=1)
        self.lock = threading.Condition()
        self.states = {}
        self.availability = {}
        self.messages = collections.Counter()
        self.stop = False
        self.mqtt_env = dict(os.environ, XDG_CONFIG_HOME=args.mqtt_config_dir)

    def log(self, kind, **fields):
        record = {"t": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"), "kind": kind}
        record.update(fields)
        self.log_file.write(json.dumps(record, ensure_ascii=False) + "\n")

    def subscribe_forever(self):
        prefix = self.args.prefix
        while not self.stop:
            process = subprocess.Popen(
                ["mosquitto_sub", "-v", "-t", prefix + "/+", "-t", prefix + "/+/availability", "-t", prefix + "/bridge/state"],
                stdout=subprocess.PIPE,
                text=True,
                env=self.mqtt_env,
            )
            self.log("link", what="mqtt_sub_started")
            for line in process.stdout:
                self.handle_message(line.rstrip("\n"))
            code = process.wait()
            self.log("link", what="mqtt_sub_exited", code=code)
            time.sleep(5)

    def handle_message(self, line):
        topic, _, payload = line.partition(" ")
        parts = topic[len(self.args.prefix) + 1:].split("/")
        with self.lock:
            if parts == ["bridge", "state"]:
                self.log("link", what="bridge_state", value=payload)
            elif len(parts) == 2 and parts[1] == "availability":
                if self.availability.get(parts[0]) != payload:
                    self.availability[parts[0]] = payload
                    self.log("link", what="availability", node=parts[0], value=payload)
            elif len(parts) == 1 and parts[0] in self.args.nodes:
                try:
                    self.states[parts[0]] = json.loads(payload)
                except ValueError:
                    return
                self.messages[parts[0]] += 1
                self.lock.notify_all()

    def publish(self, topic, message):
        result = subprocess.run(["mosquitto_pub", "-t", topic, "-m", json.dumps(message)], capture_output=True, text=True, timeout=15, env=self.mqtt_env)
        return result.returncode == 0

    def run_step(self, node, step):
        name, message, check = step
        with self.lock:
            matched_before = check(self.states.get(node, {}))
        start = time.monotonic()
        published = False
        try:
            published = self.publish(self.args.prefix + "/" + node + "/set", message)
        except subprocess.TimeoutExpired:
            pass
        ok = False
        if published:
            with self.lock:
                ok = self.lock.wait_for(lambda: check(self.states.get(node, {})), timeout=self.args.timeout)
        record = {"node": node, "action": name, "ok": ok, "ms": int((time.monotonic() - start) * 1000)}
        if not published:
            record["error"] = "publish_failed"
        if matched_before:
            record["matched_before"] = True
        with self.lock:
            record["available"] = self.availability.get(node)
            if not ok:
                state = self.states.get(node, {})
                record["last_state"] = {key: state.get(key) for key in ("state", "brightness", "color_mode", "color_temp")}
        self.log("action", **record)

    def daemon_info(self):
        try:
            output = subprocess.run(["systemctl", "show", "-p", "MainPID,NRestarts,ActiveState", self.args.daemon_unit], capture_output=True, text=True, timeout=10).stdout
        except subprocess.TimeoutExpired:
            return {}
        return dict(line.split("=", 1) for line in output.splitlines() if "=" in line)

    def sample(self, info):
        fields = {}
        pid = info.get("MainPID", "0")
        try:
            with open("/proc/" + pid + "/smaps_rollup") as rollup:
                for line in rollup:
                    key = line.split(":")[0]
                    if key in ("Rss", "Pss", "Pss_Anon", "Swap"):
                        fields[key.lower() + "_kb"] = int(line.split()[1])
            with open("/proc/" + pid + "/status") as status:
                for line in status:
                    if line.startswith("Threads:"):
                        fields["threads"] = int(line.split()[1])
            fields["fds"] = len(os.listdir("/proc/" + pid + "/fd"))
        except OSError:
            fields["daemon"] = "not_running"
        with open("/proc/meminfo") as meminfo:
            for line in meminfo:
                if line.startswith("MemAvailable:"):
                    fields["board_available_mb"] = int(line.split()[1]) // 1024
        with self.lock:
            fields["messages"] = dict(self.messages)
            self.messages.clear()
        self.log("sample", **fields)

    def run(self):
        args = self.args
        deadline = None
        if args.until:
            deadline = datetime.datetime.fromisoformat(args.until).timestamp()
        # 第一次启动才等:给人留时间看灯。重启后(比如板子重启)直接接着跑。
        if os.path.getsize(args.log) == 0 and args.first_delay > 0:
            self.log("info", what="first_delay", seconds=args.first_delay)
            time.sleep(args.first_delay)
        self.log("info", what="started", nodes=args.nodes, interval=args.interval, until=args.until)

        threading.Thread(target=self.subscribe_forever, daemon=True).start()
        time.sleep(3)

        positions = {node: 0 for node in args.nodes}
        turn = 0
        last_daemon = self.daemon_info()
        self.log("daemon", **last_daemon)
        next_sample = time.monotonic()
        while deadline is None or time.time() < deadline:
            info = self.daemon_info()
            if info.get("MainPID") != last_daemon.get("MainPID") or info.get("NRestarts") != last_daemon.get("NRestarts"):
                self.log("daemon", **info)
                last_daemon = info
            if time.monotonic() >= next_sample:
                self.sample(info)
                next_sample += 3600

            cycle_start = time.monotonic()
            node = args.nodes[turn % len(args.nodes)]
            turn += 1
            self.run_step(node, SEQUENCE[positions[node] % len(SEQUENCE)])
            positions[node] += 1
            time.sleep(max(0, args.interval - (time.monotonic() - cycle_start)))

        # 结束:灯都打开,设成普通白光,停掉测试服务。
        for node in args.nodes:
            self.run_step(node, ("final_on", {"state": "ON", "brightness": 200, "color_temp": 370}, lambda s: s.get("state") == "ON"))
        self.log("info", what="finished")
        self.stop = True
        # 一次交给 systemd,且不等待:名单里有脚本自己的 unit,逐个停的话停到自己就没有下文了。
        if args.stop_units:
            subprocess.run(["systemctl", "disable", "--now", "--no-block"] + args.stop_units, capture_output=True)


def percentile(values, ratio):
    values = sorted(values)
    return values[min(len(values) - 1, int(len(values) * ratio))] if values else 0


def report(path):
    actions = collections.defaultdict(list)
    failures = []
    link = []
    daemon = []
    samples = []
    first = last = None
    with open(path) as source:
        for line in source:
            try:
                record = json.loads(line)
            except ValueError:
                continue
            first = first or record["t"]
            last = record["t"]
            if record["kind"] == "action":
                actions[record["node"]].append(record)
                if not record["ok"]:
                    failures.append(record)
            elif record["kind"] == "link" and record.get("what") in ("availability", "bridge_state", "mqtt_sub_exited"):
                link.append(record)
            elif record["kind"] == "daemon":
                daemon.append(record)
            elif record["kind"] == "sample":
                samples.append(record)

    print("时间范围:", first, "~", last, "(UTC)")
    print("\n每盏灯的命令:")
    for node in sorted(actions, key=int):
        records = actions[node]
        ok = [r["ms"] for r in records if r["ok"]]
        print("  灯 %s: %d 次,成功 %d,失败 %d;耗时中位 %d ms,95%% %d ms,最长 %d ms" % (node, len(records), len(ok), len(records) - len(ok), percentile(ok, 0.5), percentile(ok, 0.95), max(ok or [0])))
    print("\n失败 %d 次,最后 10 次:" % len(failures))
    for record in failures[-10:]:
        print("  %s 灯 %s %s available=%s %s" % (record["t"], record["node"], record["action"], record.get("available"), record.get("last_state", record.get("error"))))
    print("\n上下线和连接变化 %d 次,最后 15 次:" % len(link))
    for record in link[-15:]:
        print("  %s %s %s %s" % (record["t"], record.get("what"), record.get("node", ""), record.get("value", record.get("code", ""))))
    print("\n进程记录(NRestarts 增加说明崩溃或被重启):")
    for record in daemon[-8:]:
        print("  %s pid=%s restarts=%s %s" % (record["t"], record.get("MainPID"), record.get("NRestarts"), record.get("ActiveState")))
    print("\n内存(%d 个样本):" % len(samples))
    measured = [s for s in samples if "pss_kb" in s]
    if measured:
        pss = [s["pss_kb"] for s in measured]
        anon = [s["pss_anon_kb"] for s in measured]
        print("  PSS 首 %d kB,末 %d kB,最大 %d kB" % (pss[0], pss[-1], max(pss)))
        print("  匿名内存(最能反映泄漏)首 %d kB,末 %d kB,最大 %d kB" % (anon[0], anon[-1], max(anon)))
        print("  文件描述符 首 %d,末 %d;线程 首 %d,末 %d" % (measured[0]["fds"], measured[-1]["fds"], measured[0]["threads"], measured[-1]["threads"]))
        print("  板子可用内存最低 %d MB" % min(s["board_available_mb"] for s in samples))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--report", metavar="LOG", help="只汇总日志然后退出")
    parser.add_argument("--log", default="/root/m1/soak/soak.jsonl")
    parser.add_argument("--mqtt-config-dir", default="/root/m1/soak/mqtt", help="放 mosquitto_pub、mosquitto_sub 配置文件的目录")
    parser.add_argument("--prefix", default="m2mdev")
    parser.add_argument("--nodes", default="1,2,5", type=lambda text: text.split(","))
    parser.add_argument("--interval", type=int, default=60, help="每隔多少秒动一盏灯")
    parser.add_argument("--timeout", type=int, default=20, help="等设备上报的秒数")
    parser.add_argument("--until", help="结束时间(ISO 8601,带时区);不给就一直跑")
    parser.add_argument("--first-delay", type=int, default=0, help="第一次启动时先等多少秒")
    parser.add_argument("--daemon-unit", default="m2m-soak-daemon.service")
    parser.add_argument("--stop-units", default=[], type=lambda text: text.split(","), help="结束时停掉并禁用的 systemd unit")
    args = parser.parse_args()

    if args.report:
        report(args.report)
        return 0
    open(args.log, "a").close()
    Soak(args).run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
