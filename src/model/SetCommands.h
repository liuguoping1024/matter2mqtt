#pragma once

#include "DeviceState.h"
#include "matter/NodeEvents.h"

#include <cjson/cJSON.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace m2m {

// `<node>/set` 的解析,行为与现有 bridge 的 SetCommands.ts、MoveStepCommands.ts、ColorInput.ts 一致
// (zigbee2mqtt 语义)。返回的命令未填 node 和 endpoint。

// 把 payload 规整成消息对象,不能用时返回 nullptr。调用者负责 cJSON_Delete。
cJSON * SetMessageOf(const std::string & payload, const std::optional<std::string> & attribute);

// 按 `_<endpoint>` 后缀拆分。结果里的对象归调用者所有。
std::map<uint16_t, cJSON *> SplitByEndpointSuffix(const cJSON * message, const std::vector<uint16_t> & endpoints, uint16_t defaultEndpoint);

// 返回 false 表示消息完全不可用(没有命令也没有警告)。
bool ParseSetObject(const cJSON * message, const LightCapabilities & caps, std::optional<bool> currentOn,
                    std::vector<NodeCommand> & commands, std::vector<std::string> & warnings);

} // namespace m2m
