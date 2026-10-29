# model

Device Model:设备注册表(主键 `(fabric_index, node_id)`)、状态缓存、cluster 属性与 MQTT 属性之间的转换。

只在属性值变化时向上通知,见 `doc/architecture.md`「状态上报」。
