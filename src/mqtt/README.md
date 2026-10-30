# mqtt

MQTT Bridge:topic、request/response、availability;HA Discovery 与 commission UI topic 为本层内的独立模块。

不得 include CHIP 头文件,只依赖 `model/`、`common/` 与 `matter/NodeEvents.h`。
