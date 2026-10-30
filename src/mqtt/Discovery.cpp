#include "Discovery.h"

#include <algorithm>
#include <cjson/cJSON.h>
#include <optional>

namespace m2m {

namespace {

constexpr char kBridgeId[]        = "matter2mqtt_bridge";
constexpr char kValueState[]      = "{{ value_json.state }}";

std::string TakeJson(cJSON * json)
{
    char * printed   = cJSON_PrintUnformatted(json);
    std::string text = printed != nullptr ? printed : "";
    cJSON_free(printed);
    cJSON_Delete(json);
    return text;
}

void AddOptionalString(cJSON * object, const char * key, const std::optional<std::string> & value)
{
    if (value)
    {
        cJSON_AddStringToObject(object, key, value->c_str());
    }
}

cJSON * Origin(const std::string & version)
{
    cJSON * origin = cJSON_CreateObject();
    cJSON_AddStringToObject(origin, "name", "matter2mqtt");
    cJSON_AddStringToObject(origin, "sw_version", version.c_str());
    return origin;
}

cJSON * BridgeDevice(const std::string & version)
{
    cJSON * device = cJSON_CreateObject();
    cJSON * ids    = cJSON_AddArrayToObject(device, "identifiers");
    cJSON_AddItemToArray(ids, cJSON_CreateString(kBridgeId));
    cJSON_AddStringToObject(device, "name", "Matter2MQTT Bridge");
    cJSON_AddStringToObject(device, "manufacturer", "ThirdReality");
    cJSON_AddStringToObject(device, "model", "matter2mqtt");
    cJSON_AddStringToObject(device, "sw_version", version.c_str());
    return device;
}

cJSON * BridgeAvailability(const std::string & prefix)
{
    cJSON * list = cJSON_CreateArray();
    cJSON * item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "topic", (prefix + "/bridge/state").c_str());
    cJSON_AddStringToObject(item, "value_template", kValueState);
    cJSON_AddItemToArray(list, item);
    return list;
}

} // namespace

DiscoveryMessages BridgeDiscoveryMessages(const std::string & prefix, const std::string & version, bool commissionUi)
{
    DiscoveryMessages messages;
    const auto bridgeTopic = [&](const std::string & suffix) { return prefix + "/bridge/" + suffix; };

    // 只在发布前补 device、origin、availability,其余字段由调用方先写好,顺序与现有 bridge 一致。
    const auto add = [&](const std::string & component, const std::string & objectId, cJSON * config, bool withAvailability = true) {
        if (withAvailability)
        {
            cJSON_AddItemToObject(config, "availability", BridgeAvailability(prefix));
        }
        cJSON_AddItemToObject(config, "device", BridgeDevice(version));
        cJSON_AddItemToObject(config, "origin", Origin(version));
        messages[std::string(kDiscoveryPrefix) + "/" + component + "/" + kBridgeId + "/" + objectId + "/config"] = TakeJson(config);
    };
    const auto base = [&](const char * name, const std::string & uniqueSuffix) {
        cJSON * config = cJSON_CreateObject();
        cJSON_AddStringToObject(config, "name", name);
        cJSON_AddStringToObject(config, "unique_id", (std::string(kBridgeId) + "_" + uniqueSuffix).c_str());
        return config;
    };

    cJSON * connection = base("Connection state", "connection_state");
    cJSON_AddStringToObject(connection, "state_topic", bridgeTopic("state").c_str());
    cJSON_AddStringToObject(connection, "value_template", kValueState);
    cJSON_AddStringToObject(connection, "payload_on", "online");
    cJSON_AddStringToObject(connection, "payload_off", "offline");
    cJSON_AddStringToObject(connection, "device_class", "connectivity");
    cJSON_AddStringToObject(connection, "entity_category", "diagnostic");
    add("binary_sensor", "connection_state", connection, false);

    cJSON * versionEntity = base("Version", "version");
    cJSON_AddStringToObject(versionEntity, "state_topic", bridgeTopic("info").c_str());
    cJSON_AddStringToObject(versionEntity, "value_template", "{{ value_json.version }}");
    cJSON_AddStringToObject(versionEntity, "entity_category", "diagnostic");
    add("sensor", "version", versionEntity);

    cJSON * nodes = base("Commissioned nodes", "commissioned_nodes");
    cJSON_AddStringToObject(nodes, "state_topic", bridgeTopic("devices").c_str());
    cJSON_AddStringToObject(nodes, "value_template", "{{ value_json | length }}");
    cJSON_AddStringToObject(nodes, "icon", "mdi:devices");
    add("sensor", "commissioned_nodes", nodes);

    if (commissionUi)
    {
        cJSON * status = base("Commission status", "commission_status");
        cJSON_AddStringToObject(status, "state_topic", bridgeTopic("commission_status").c_str());
        add("sensor", "commission_status", status);

        const auto addText = [&](const char * name, const char * id, int max, bool password) {
            cJSON * text = base(name, id);
            cJSON_AddStringToObject(text, "command_topic", bridgeTopic(std::string("request/") + id).c_str());
            cJSON_AddStringToObject(text, "state_topic", bridgeTopic(id).c_str());
            if (password)
            {
                cJSON_AddStringToObject(text, "mode", "password");
            }
            cJSON_AddNumberToObject(text, "max", max);
            cJSON_AddStringToObject(text, "entity_category", "config");
            add("text", id, text);
        };
        addText("WiFi SSID", "wifi_ssid", 32, false);
        addText("WiFi password", "wifi_password", 64, true);
        addText("Thread dataset", "thread_dataset", 255, true);

        cJSON * mode = base("Commission mode", "commission_mode");
        cJSON_AddStringToObject(mode, "command_topic", bridgeTopic("request/commission_mode").c_str());
        cJSON_AddStringToObject(mode, "state_topic", bridgeTopic("commission_mode").c_str());
        cJSON * options = cJSON_AddArrayToObject(mode, "options");
        for (const char * option : { "Auto", "WiFi", "Thread", "Existing (IP)" })
        {
            cJSON_AddItemToArray(options, cJSON_CreateString(option));
        }
        cJSON_AddStringToObject(mode, "entity_category", "config");
        add("select", "commission_mode", mode);

        // 清空时状态是一个空格:空的 retained 会被 broker 丢掉,实体就成了 unknown。这里再去掉。
        cJSON * code = base("Commission code", "commission_code");
        cJSON_AddStringToObject(code, "command_topic", bridgeTopic("request/commission").c_str());
        cJSON_AddStringToObject(code, "command_template", "{\"code\":\"{{ value }}\"}");
        cJSON_AddStringToObject(code, "state_topic", bridgeTopic("commission_code").c_str());
        cJSON_AddStringToObject(code, "value_template", "{{ value | trim }}");
        cJSON_AddStringToObject(code, "entity_category", "config");
        add("text", "commission_code", code);
    }

    cJSON * restart = base("Restart", "restart");
    cJSON_AddStringToObject(restart, "command_topic", bridgeTopic("request/restart").c_str());
    cJSON_AddStringToObject(restart, "payload_press", "{}");
    cJSON_AddStringToObject(restart, "device_class", "restart");
    add("button", "restart", restart);

    return messages;
}

DiscoveryMessages DeviceDiscoveryMessages(const std::string & prefix, const std::string & version, const std::string & device,
                                          const NodeAttributes & attributes)
{
    DiscoveryMessages messages;
    const std::vector<uint16_t> endpoints = RelevantEndpointsOf(attributes);
    const std::string uidBase             = "matter2mqtt_" + device;
    const std::string stateTopic          = prefix + "/" + device;

    const std::optional<std::string> vendor  = StringAttribute(attributes, 0, ClusterId::kBasicInformation, 1);
    const std::optional<std::string> product = StringAttribute(attributes, 0, ClusterId::kBasicInformation, 3);
    const std::optional<std::string> serial  = StringAttribute(attributes, 0, ClusterId::kBasicInformation, 15);

    // 一个实体的公共字段。
    const auto common = [&]() {
        cJSON * config = cJSON_CreateObject();
        cJSON_AddStringToObject(config, "state_topic", stateTopic.c_str());
        cJSON * availability = BridgeAvailability(prefix);
        cJSON * nodeItem     = cJSON_CreateObject();
        cJSON_AddStringToObject(nodeItem, "topic", (stateTopic + "/availability").c_str());
        cJSON_AddItemToArray(availability, nodeItem);
        cJSON_AddItemToObject(config, "availability", availability);
        cJSON_AddStringToObject(config, "availability_mode", "all");
        cJSON * deviceJson = cJSON_CreateObject();
        cJSON * ids        = cJSON_AddArrayToObject(deviceJson, "identifiers");
        cJSON_AddItemToArray(ids, cJSON_CreateString(uidBase.c_str()));
        cJSON_AddStringToObject(deviceJson, "name", product ? product->c_str() : ("Matter node " + device).c_str());
        AddOptionalString(deviceJson, "manufacturer", vendor);
        AddOptionalString(deviceJson, "model", product);
        AddOptionalString(deviceJson, "serial_number", serial);
        cJSON_AddItemToObject(config, "device", deviceJson);
        cJSON_AddItemToObject(config, "origin", Origin(version));
        return config;
    };
    const auto add = [&](const std::string & component, const std::string & objectId, cJSON * config) {
        messages[std::string(kDiscoveryPrefix) + "/" + component + "/" + uidBase + "/" + objectId + "/config"] = TakeJson(config);
    };

    for (uint16_t endpoint : endpoints)
    {
        const LightCapabilities caps        = LightCapabilitiesOf(attributes, endpoint);
        const std::vector<std::string> keys = EndpointPropertyKeys(attributes, endpoint, caps);
        const std::string endpointText      = std::to_string(endpoint);
        const auto nameOf                   = [&](const std::string & key) { return ResolvedPropertyName(attributes, endpoints, endpoint, key); };
        const bool suffixed                 = nameOf("state") != "state";
        const auto entityName               = [&](const std::string & base) { return suffixed ? base + " " + endpointText : base; };
        const std::string commandTopic      = suffixed ? stateTopic + "/" + endpointText + "/set" : stateTopic + "/set";

        if (caps.onOff && caps.brightness)
        {
            cJSON * light = common();
            cJSON_AddStringToObject(light, "schema", "json");
            cJSON_AddStringToObject(light, "name", entityName("Light").c_str());
            cJSON_AddStringToObject(light, "unique_id", (uidBase + "_light_" + endpointText).c_str());
            cJSON_AddStringToObject(light, "command_topic", commandTopic.c_str());
            cJSON_AddBoolToObject(light, "brightness", true);
            cJSON_AddNumberToObject(light, "brightness_scale", 254);
            if (caps.hueSaturation || caps.xy || caps.colorTemp)
            {
                cJSON * modes = cJSON_AddArrayToObject(light, "supported_color_modes");
                if (caps.hueSaturation)
                {
                    cJSON_AddItemToArray(modes, cJSON_CreateString("hs"));
                }
                if (caps.xy)
                {
                    cJSON_AddItemToArray(modes, cJSON_CreateString("xy"));
                }
                if (caps.colorTemp)
                {
                    cJSON_AddItemToArray(modes, cJSON_CreateString("color_temp"));
                }
            }
            if (caps.colorTemp)
            {
                cJSON_AddNumberToObject(light, "min_mireds", caps.colorTempMinMireds.value_or(153));
                cJSON_AddNumberToObject(light, "max_mireds", caps.colorTempMaxMireds.value_or(500));
            }
            add("light", suffixed ? "light_" + endpointText : "light", light);
        }
        else if (caps.onOff)
        {
            cJSON * entity = common();
            cJSON_AddStringToObject(entity, "name", entityName("Switch").c_str());
            cJSON_AddStringToObject(entity, "unique_id", (uidBase + "_switch_" + endpointText).c_str());
            cJSON_AddStringToObject(entity, "command_topic", commandTopic.c_str());
            cJSON_AddStringToObject(entity, "value_template", ("{{ value_json." + nameOf("state") + " }}").c_str());
            cJSON_AddStringToObject(entity, "payload_on", "{\"state\":\"ON\"}");
            cJSON_AddStringToObject(entity, "payload_off", "{\"state\":\"OFF\"}");
            cJSON_AddStringToObject(entity, "state_on", "ON");
            cJSON_AddStringToObject(entity, "state_off", "OFF");
            add("switch", suffixed ? "switch_" + endpointText : "switch", entity);
        }

        const SensorPresence sensors = SensorPresenceOf(attributes, endpoint);
        const auto objectId          = [&](const std::string & base) {
            return std::find(keys.begin(), keys.end(), base) != keys.end() && nameOf(base) != base ? base + "_" + endpointText : base;
        };
        const auto addBinary = [&](const std::string & key, const char * name, const char * deviceClass, bool payloadOn) {
            cJSON * entity = common();
            cJSON_AddStringToObject(entity, "name", entityName(name).c_str());
            cJSON_AddStringToObject(entity, "unique_id", (uidBase + "_" + key + "_" + endpointText).c_str());
            cJSON_AddStringToObject(entity, "device_class", deviceClass);
            cJSON_AddStringToObject(entity, "value_template", ("{{ value_json." + nameOf(key) + " }}").c_str());
            cJSON_AddBoolToObject(entity, "payload_on", payloadOn);
            cJSON_AddBoolToObject(entity, "payload_off", !payloadOn);
            add("binary_sensor", objectId(key), entity);
        };
        const auto addSensor = [&](const std::string & key, const char * name, const char * deviceClass, const char * unit) {
            cJSON * entity = common();
            cJSON_AddStringToObject(entity, "name", entityName(name).c_str());
            cJSON_AddStringToObject(entity, "unique_id", (uidBase + "_" + key + "_" + endpointText).c_str());
            cJSON_AddStringToObject(entity, "device_class", deviceClass);
            cJSON_AddStringToObject(entity, "unit_of_measurement", unit);
            cJSON_AddStringToObject(entity, "state_class", "measurement");
            cJSON_AddStringToObject(entity, "value_template", ("{{ value_json." + nameOf(key) + " }}").c_str());
            add("sensor", objectId(key), entity);
        };

        if (sensors.occupancy)
        {
            addBinary("occupancy", "Occupancy", "motion", true);
        }
        if (sensors.contact)
        {
            // zigbee2mqtt 的语义 contact true 是关着;HA 的 door 类 on 是开着,所以反过来。
            addBinary("contact", "Contact", "door", false);
        }
        if (sensors.illuminance)
        {
            addSensor("illuminance", "Illuminance", "illuminance", "lx");
        }
        if (sensors.temperature)
        {
            addSensor("temperature", "Temperature", "temperature", "\xC2\xB0"
                                                                   "C");
        }
        if (sensors.humidity)
        {
            addSensor("humidity", "Humidity", "humidity", "%");
        }
    }

    // 固件更新实体:M1 只能看版本,点安装会收到 not supported yet。
    if (attributes.count(AttributePath{ 0, ClusterId::kOtaRequestor, 2 }) != 0)
    {
        cJSON * update = common();
        cJSON_AddStringToObject(update, "name", "Firmware");
        cJSON_AddStringToObject(update, "unique_id", (uidBase + "_update").c_str());
        cJSON_AddStringToObject(update, "device_class", "firmware");
        cJSON_AddStringToObject(update, "entity_category", "config");
        cJSON_AddStringToObject(update, "command_topic", (prefix + "/bridge/request/device/ota_update/update").c_str());
        cJSON_AddStringToObject(update, "payload_install", ("{\"id\":\"" + device + "\"}").c_str());
        cJSON_AddStringToObject(update, "value_template",
                                "{\"installed_version\":{{ value_json['update']['installed_version_string'] | tojson }},"
                                "\"latest_version\":{{ value_json['update']['latest_version_string'] | tojson }},"
                                "\"update_percentage\":{{ value_json['update'].get('progress', 'null') }},"
                                "\"in_progress\":{{ (value_json['update']['state'] == 'updating') | lower }},"
                                "\"release_url\":{{ value_json['update']['latest_release_notes'] | tojson }}}");
        add("update", "update", update);
    }

    for (const auto & attribute : attributes)
    {
        if (attribute.first.cluster == ClusterId::kPowerSource && attribute.first.attribute == 12)
        {
            cJSON * battery = common();
            cJSON_AddStringToObject(battery, "name", "Battery");
            cJSON_AddStringToObject(battery, "unique_id", (uidBase + "_battery").c_str());
            cJSON_AddStringToObject(battery, "device_class", "battery");
            cJSON_AddStringToObject(battery, "unit_of_measurement", "%");
            cJSON_AddStringToObject(battery, "state_class", "measurement");
            cJSON_AddStringToObject(battery, "entity_category", "diagnostic");
            cJSON_AddStringToObject(battery, "value_template", "{{ value_json.battery }}");
            add("sensor", "battery", battery);
            break;
        }
    }
    return messages;
}

} // namespace m2m
