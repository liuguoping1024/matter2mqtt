#pragma once

#include "matter/NodeEvents.h"

#include <cjson/cJSON.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace m2m {

// 属性缓存到 MQTT 状态的转换,行为与现有 bridge 的 DeviceState.ts、LightCapabilities.ts 一致。

using NodeAttributes = std::map<AttributePath, AttributeValue>;

namespace ClusterId {
constexpr uint32_t kOnOff            = 0x0006;
constexpr uint32_t kLevelControl     = 0x0008;
constexpr uint32_t kBasicInformation = 0x0028;
constexpr uint32_t kOtaRequestor     = 0x002A;
constexpr uint32_t kPowerSource      = 0x002F;
constexpr uint32_t kBooleanState     = 0x0045;
constexpr uint32_t kColorControl     = 0x0300;
constexpr uint32_t kIlluminance      = 0x0400;
constexpr uint32_t kTemperature      = 0x0402;
constexpr uint32_t kHumidity         = 0x0405;
constexpr uint32_t kOccupancy        = 0x0406;
} // namespace ClusterId

constexpr uint32_t kFeatureMapAttribute = 0xFFFC;

struct LightCapabilities
{
    bool onOff         = false;
    bool brightness    = false;
    bool hueSaturation = false;
    bool enhancedHue   = false;
    bool xy            = false;
    bool colorTemp     = false;
    std::optional<double> colorTempMinMireds;
    std::optional<double> colorTempMaxMireds;
};

LightCapabilities LightCapabilitiesOf(const NodeAttributes & attributes, uint16_t endpoint);

std::vector<uint16_t> OnOffEndpointsOf(const NodeAttributes & attributes);
std::vector<uint16_t> RelevantEndpointsOf(const NodeAttributes & attributes);
std::optional<bool> OnOffValueOf(const NodeAttributes & attributes, uint16_t endpoint);

// 空白字符串视为没有。
std::optional<std::string> StringAttribute(const NodeAttributes & attributes, uint16_t endpoint, uint32_t cluster, uint32_t attribute);

struct SensorPresence
{
    bool occupancy, illuminance, temperature, humidity, contact;
};

SensorPresence SensorPresenceOf(const NodeAttributes & attributes, uint16_t endpoint);

// 按能力而不是当前值决定属性名,这样后缀不会随状态变化。
std::vector<std::string> EndpointPropertyKeys(const NodeAttributes & attributes, uint16_t endpoint, const LightCapabilities & caps);

// 只有多个 endpoint 提供同一属性时才加 _<endpoint> 后缀。
std::string ResolvedPropertyName(const NodeAttributes & attributes, const std::vector<uint16_t> & endpoints, uint16_t endpoint,
                                 const std::string & key);

// 设备的完整状态 JSON,调用者负责 cJSON_Delete。
cJSON * DeviceStateJson(const NodeAttributes & attributes);

} // namespace m2m
