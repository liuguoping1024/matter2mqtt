#include "DeviceState.h"

#include "ColorMath.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

namespace m2m {

namespace {

const AttributeValue * Find(const NodeAttributes & attributes, uint16_t endpoint, uint32_t cluster, uint32_t attribute)
{
    auto entry = attributes.find(AttributePath{ endpoint, cluster, attribute });
    return entry == attributes.end() ? nullptr : &entry->second;
}

std::optional<double> NumberOf(const NodeAttributes & attributes, uint16_t endpoint, uint32_t cluster, uint32_t attribute)
{
    const AttributeValue * value = Find(attributes, endpoint, cluster, attribute);
    if (value == nullptr)
    {
        return std::nullopt;
    }
    if (const auto * number = std::get_if<uint64_t>(value))
    {
        return static_cast<double>(*number);
    }
    if (const auto * number = std::get_if<int64_t>(value))
    {
        return static_cast<double>(*number);
    }
    if (const auto * number = std::get_if<double>(value))
    {
        return *number;
    }
    return std::nullopt;
}

double RoundTo(double value, int digits)
{
    const double factor = std::pow(10, digits);
    return JsRound(value * factor) / factor;
}

} // namespace

SensorPresence SensorPresenceOf(const NodeAttributes & attributes, uint16_t endpoint)
{
    const auto has = [&](uint32_t cluster) { return Find(attributes, endpoint, cluster, 0) != nullptr; };
    return { has(ClusterId::kOccupancy), has(ClusterId::kIlluminance), has(ClusterId::kTemperature), has(ClusterId::kHumidity),
             has(ClusterId::kBooleanState) };
}

std::vector<std::string> EndpointPropertyKeys(const NodeAttributes & attributes, uint16_t endpoint, const LightCapabilities & caps)
{
    std::vector<std::string> keys;
    if (caps.onOff)
    {
        keys.emplace_back("state");
    }
    if (caps.brightness)
    {
        keys.emplace_back("brightness");
    }
    if (caps.colorTemp || caps.hueSaturation || caps.xy)
    {
        keys.emplace_back("color_mode");
    }
    if (caps.hueSaturation || caps.xy)
    {
        keys.emplace_back("color");
    }
    if (caps.colorTemp)
    {
        keys.emplace_back("color_temp");
    }
    const SensorPresence sensors = SensorPresenceOf(attributes, endpoint);
    if (sensors.occupancy)
    {
        keys.emplace_back("occupancy");
    }
    if (sensors.illuminance)
    {
        keys.emplace_back("illuminance");
    }
    if (sensors.temperature)
    {
        keys.emplace_back("temperature");
    }
    if (sensors.humidity)
    {
        keys.emplace_back("humidity");
    }
    if (sensors.contact)
    {
        keys.emplace_back("contact");
    }
    return keys;
}

std::string ResolvedPropertyName(const NodeAttributes & attributes, const std::vector<uint16_t> & endpoints, uint16_t endpoint,
                                 const std::string & key)
{
    int occurrences = 0;
    for (uint16_t candidate : endpoints)
    {
        const std::vector<std::string> keys = EndpointPropertyKeys(attributes, candidate, LightCapabilitiesOf(attributes, candidate));
        occurrences += static_cast<int>(std::count(keys.begin(), keys.end(), key));
    }
    return occurrences > 1 ? key + "_" + std::to_string(endpoint) : key;
}

namespace {

// 不管设备当前是哪种颜色模式,都把其他表示换算出来,消费者不会看到上一个模式的旧值。
void AddColorState(cJSON * state, const NodeAttributes & attributes, uint16_t endpoint, const LightCapabilities & caps)
{
    cJSON * color                   = cJSON_CreateObject();
    const std::optional<double> mode = NumberOf(attributes, endpoint, ClusterId::kColorControl, 8);
    std::optional<double> mireds;

    const auto clampMireds = [&](double value) {
        return std::min(caps.colorTempMaxMireds.value_or(HUGE_VAL), std::max(caps.colorTempMinMireds.value_or(1), value));
    };
    const auto addHueSaturation = [&](const Hsv & hsv) {
        const double hue        = JsRound(hsv.hue);
        const double saturation = JsRound(hsv.saturation);
        cJSON_AddNumberToObject(color, "hue", hue);
        cJSON_AddNumberToObject(color, "saturation", saturation);
        cJSON_AddNumberToObject(color, "h", hue);
        cJSON_AddNumberToObject(color, "s", saturation);
    };

    if (mode == 0.0)
    {
        cJSON_AddStringToObject(state, "color_mode", "hs");
        const std::optional<double> enhancedHue =
            caps.enhancedHue ? NumberOf(attributes, endpoint, ClusterId::kColorControl, 0x4000) : std::nullopt;
        const std::optional<double> rawHue        = NumberOf(attributes, endpoint, ClusterId::kColorControl, 0);
        const std::optional<double> rawSaturation = NumberOf(attributes, endpoint, ClusterId::kColorControl, 1);
        std::optional<double> hue;
        std::optional<double> saturation;
        if (enhancedHue)
        {
            hue = JsRound(*enhancedHue / 65535 * 360);
        }
        else if (rawHue)
        {
            hue = JsRound(*rawHue / 254 * 360);
        }
        if (rawSaturation)
        {
            saturation = JsRound(*rawSaturation / 254 * 100);
        }
        if (hue)
        {
            cJSON_AddNumberToObject(color, "hue", *hue);
        }
        if (saturation)
        {
            cJSON_AddNumberToObject(color, "saturation", *saturation);
        }
        if (hue && saturation)
        {
            cJSON_AddNumberToObject(color, "h", *hue);
            cJSON_AddNumberToObject(color, "s", *saturation);
            const Xy xy = HsvToXy(*hue, *saturation);
            cJSON_AddNumberToObject(color, "x", xy.x);
            cJSON_AddNumberToObject(color, "y", xy.y);
            if (caps.colorTemp)
            {
                mireds = clampMireds(XyToMireds(xy));
            }
        }
    }
    else if (mode == 1.0)
    {
        cJSON_AddStringToObject(state, "color_mode", "xy");
        const std::optional<double> rawX = NumberOf(attributes, endpoint, ClusterId::kColorControl, 3);
        const std::optional<double> rawY = NumberOf(attributes, endpoint, ClusterId::kColorControl, 4);
        if (rawX && rawY)
        {
            const Xy xy{ RoundTo(*rawX / 65535, 4), RoundTo(*rawY / 65535, 4) };
            cJSON_AddNumberToObject(color, "x", xy.x);
            cJSON_AddNumberToObject(color, "y", xy.y);
            if (caps.hueSaturation)
            {
                addHueSaturation(XyToHsv(xy));
            }
            if (caps.colorTemp)
            {
                mireds = clampMireds(XyToMireds(xy));
            }
        }
    }
    else if (mode == 2.0)
    {
        cJSON_AddStringToObject(state, "color_mode", "color_temp");
        mireds = NumberOf(attributes, endpoint, ClusterId::kColorControl, 7);
        if (mireds)
        {
            const Xy xy = MiredsToXy(*mireds);
            if (caps.xy)
            {
                cJSON_AddNumberToObject(color, "x", xy.x);
                cJSON_AddNumberToObject(color, "y", xy.y);
            }
            if (caps.hueSaturation)
            {
                addHueSaturation(XyToHsv(xy));
            }
        }
    }
    else if (caps.colorTemp)
    {
        mireds = NumberOf(attributes, endpoint, ClusterId::kColorControl, 7);
    }

    if (color->child != nullptr)
    {
        cJSON_AddItemToObject(state, "color", color);
    }
    else
    {
        cJSON_Delete(color);
    }
    if (mireds)
    {
        cJSON_AddNumberToObject(state, "color_temp", *mireds);
    }
}

cJSON * EndpointStateJson(const NodeAttributes & attributes, uint16_t endpoint, const LightCapabilities & caps)
{
    cJSON * state = cJSON_CreateObject();

    if (caps.onOff)
    {
        const std::optional<bool> on = OnOffValueOf(attributes, endpoint);
        if (on)
        {
            cJSON_AddStringToObject(state, "state", *on ? "ON" : "OFF");
        }
    }
    if (caps.brightness)
    {
        const std::optional<double> level = NumberOf(attributes, endpoint, ClusterId::kLevelControl, 0);
        if (level)
        {
            cJSON_AddNumberToObject(state, "brightness", *level);
        }
    }
    if (caps.colorTemp || caps.hueSaturation || caps.xy)
    {
        AddColorState(state, attributes, endpoint, caps);
    }

    const std::optional<double> occupancy = NumberOf(attributes, endpoint, ClusterId::kOccupancy, 0);
    if (occupancy)
    {
        cJSON_AddBoolToObject(state, "occupancy", (static_cast<unsigned>(*occupancy) & 1) != 0);
    }

    // Matter 与 Zigbee 编码相同:MeasuredValue = 10000*log10(lux) + 1
    const std::optional<double> illuminance = NumberOf(attributes, endpoint, ClusterId::kIlluminance, 0);
    if (illuminance && *illuminance > 0)
    {
        cJSON_AddNumberToObject(state, "illuminance", JsRound(std::pow(10, (*illuminance - 1) / 10000)));
    }

    const std::optional<double> temperature = NumberOf(attributes, endpoint, ClusterId::kTemperature, 0);
    if (temperature)
    {
        cJSON_AddNumberToObject(state, "temperature", RoundTo(*temperature / 100, 2));
    }

    const std::optional<double> humidity = NumberOf(attributes, endpoint, ClusterId::kHumidity, 0);
    if (humidity)
    {
        cJSON_AddNumberToObject(state, "humidity", RoundTo(*humidity / 100, 2));
    }

    const AttributeValue * contact = Find(attributes, endpoint, ClusterId::kBooleanState, 0);
    if (contact != nullptr)
    {
        if (const auto * value = std::get_if<bool>(contact))
        {
            cJSON_AddBoolToObject(state, "contact", *value);
        }
    }
    return state;
}

// OTA:M1 没有 Provider,不会有可用更新,只报告已安装版本和设备自己的升级状态。
cJSON * UpdateStateJson(const NodeAttributes & attributes)
{
    if (Find(attributes, 0, ClusterId::kOtaRequestor, 2) == nullptr)
    {
        return nullptr;
    }
    const std::optional<double> installed       = NumberOf(attributes, 0, ClusterId::kBasicInformation, 9);
    const std::optional<std::string> versionText = StringAttribute(attributes, 0, ClusterId::kBasicInformation, 10);
    const std::optional<double> updateState     = NumberOf(attributes, 0, ClusterId::kOtaRequestor, 2);
    // UpdateStateEnum:0 Unknown,1 Idle。
    const bool busy = updateState && *updateState != 0 && *updateState != 1;

    std::optional<std::string> display = versionText;
    if (!display && installed)
    {
        display = std::to_string(static_cast<unsigned long long>(*installed));
    }

    cJSON * update          = cJSON_CreateObject();
    const auto addNumberOrNull = [&](const char * key, const std::optional<double> & value) {
        if (value)
        {
            cJSON_AddNumberToObject(update, key, *value);
        }
        else
        {
            cJSON_AddNullToObject(update, key);
        }
    };
    const auto addStringOrNull = [&](const char * key, const std::optional<std::string> & value) {
        if (value)
        {
            cJSON_AddStringToObject(update, key, value->c_str());
        }
        else
        {
            cJSON_AddNullToObject(update, key);
        }
    };
    cJSON_AddStringToObject(update, "state", busy ? "updating" : "idle");
    addNumberOrNull("installed_version", installed);
    addStringOrNull("installed_version_string", display);
    addNumberOrNull("latest_version", installed);
    addStringOrNull("latest_version_string", display);
    cJSON_AddNullToObject(update, "latest_source");
    cJSON_AddNullToObject(update, "latest_release_notes");
    const std::optional<double> progress = NumberOf(attributes, 0, ClusterId::kOtaRequestor, 3);
    if (busy && progress)
    {
        cJSON_AddNumberToObject(update, "progress", *progress);
    }
    return update;
}

} // namespace

LightCapabilities LightCapabilitiesOf(const NodeAttributes & attributes, uint16_t endpoint)
{
    LightCapabilities caps;
    caps.onOff      = Find(attributes, endpoint, ClusterId::kOnOff, 0) != nullptr;
    caps.brightness = Find(attributes, endpoint, ClusterId::kLevelControl, 0) != nullptr;

    const auto features = static_cast<unsigned>(NumberOf(attributes, endpoint, ClusterId::kColorControl, kFeatureMapAttribute).value_or(0));
    caps.hueSaturation  = (features & (1u << 0)) != 0;
    caps.enhancedHue    = (features & (1u << 1)) != 0;
    caps.xy             = (features & (1u << 3)) != 0;
    caps.colorTemp      = (features & (1u << 4)) != 0;
    caps.colorTempMinMireds = NumberOf(attributes, endpoint, ClusterId::kColorControl, 0x400B);
    caps.colorTempMaxMireds = NumberOf(attributes, endpoint, ClusterId::kColorControl, 0x400C);
    return caps;
}

std::vector<uint16_t> OnOffEndpointsOf(const NodeAttributes & attributes)
{
    std::vector<uint16_t> endpoints;
    for (const auto & attribute : attributes)
    {
        if (attribute.first.cluster == ClusterId::kOnOff && attribute.first.attribute == 0)
        {
            endpoints.push_back(attribute.first.endpoint);
        }
    }
    return endpoints;
}

std::vector<uint16_t> RelevantEndpointsOf(const NodeAttributes & attributes)
{
    std::set<uint16_t> endpoints;
    for (const auto & attribute : attributes)
    {
        const uint32_t cluster = attribute.first.cluster;
        if (attribute.first.attribute == 0 &&
            (cluster == ClusterId::kOnOff || cluster == ClusterId::kOccupancy || cluster == ClusterId::kIlluminance ||
             cluster == ClusterId::kTemperature || cluster == ClusterId::kHumidity || cluster == ClusterId::kBooleanState))
        {
            endpoints.insert(attribute.first.endpoint);
        }
    }
    return std::vector<uint16_t>(endpoints.begin(), endpoints.end());
}

std::optional<bool> OnOffValueOf(const NodeAttributes & attributes, uint16_t endpoint)
{
    const AttributeValue * value = Find(attributes, endpoint, ClusterId::kOnOff, 0);
    if (value != nullptr)
    {
        if (const auto * on = std::get_if<bool>(value))
        {
            return *on;
        }
    }
    return std::nullopt;
}

std::optional<std::string> StringAttribute(const NodeAttributes & attributes, uint16_t endpoint, uint32_t cluster, uint32_t attribute)
{
    const AttributeValue * value = Find(attributes, endpoint, cluster, attribute);
    if (value == nullptr)
    {
        return std::nullopt;
    }
    const auto * text = std::get_if<std::string>(value);
    if (text == nullptr)
    {
        return std::nullopt;
    }
    size_t start = 0;
    size_t end   = text->size();
    while (start < end && isspace(static_cast<unsigned char>((*text)[start])) != 0)
    {
        start++;
    }
    while (end > start && isspace(static_cast<unsigned char>((*text)[end - 1])) != 0)
    {
        end--;
    }
    if (start == end)
    {
        return std::nullopt;
    }
    return text->substr(start, end - start);
}

cJSON * DeviceStateJson(const NodeAttributes & attributes)
{
    const std::vector<uint16_t> endpoints = RelevantEndpointsOf(attributes);

    // 只有多个 endpoint 提供同一属性时才加 _<endpoint> 后缀。
    std::map<std::string, int> occurrences;
    for (uint16_t endpoint : endpoints)
    {
        for (const std::string & key : EndpointPropertyKeys(attributes, endpoint, LightCapabilitiesOf(attributes, endpoint)))
        {
            occurrences[key]++;
        }
    }

    cJSON * device = cJSON_CreateObject();
    for (uint16_t endpoint : endpoints)
    {
        cJSON * state = EndpointStateJson(attributes, endpoint, LightCapabilitiesOf(attributes, endpoint));
        for (cJSON * item = state->child; item != nullptr;)
        {
            cJSON * next     = item->next;
            std::string name = item->string;
            if (occurrences[name] > 1)
            {
                name += "_" + std::to_string(endpoint);
            }
            cJSON_AddItemToObject(device, name.c_str(), cJSON_DetachItemViaPointer(state, item));
            item = next;
        }
        cJSON_Delete(state);
    }

    // battery 属于整个设备,取第一个 PowerSource。
    for (const auto & attribute : attributes)
    {
        if (attribute.first.cluster == ClusterId::kPowerSource && attribute.first.attribute == 12)
        {
            const std::optional<double> raw = NumberOf(attributes, attribute.first.endpoint, ClusterId::kPowerSource, 12);
            if (raw)
            {
                cJSON_AddNumberToObject(device, "battery", JsRound(*raw / 2));
            }
            break;
        }
    }

    cJSON * update = UpdateStateJson(attributes);
    if (update != nullptr)
    {
        cJSON_AddItemToObject(device, "update", update);
    }
    return device;
}

} // namespace m2m
