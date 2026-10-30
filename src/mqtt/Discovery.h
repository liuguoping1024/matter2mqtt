#pragma once

#include "model/DeviceState.h"

#include <map>
#include <string>
#include <vector>

namespace m2m {

// Home Assistant MQTT Discovery,行为与现有 bridge 的 Discovery.ts 一致。
// 与它的差异:commissionUi 为 false 时不发布配网相关实体,否则这些实体永远没有状态。

constexpr char kDiscoveryPrefix[] = "homeassistant";

// topic -> payload
using DiscoveryMessages = std::map<std::string, std::string>;

DiscoveryMessages BridgeDiscoveryMessages(const std::string & prefix, const std::string & version, bool commissionUi);
DiscoveryMessages DeviceDiscoveryMessages(const std::string & prefix, const std::string & version, const std::string & device,
                                          const NodeAttributes & attributes);

} // namespace m2m
