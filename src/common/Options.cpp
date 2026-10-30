#include "Options.h"

#include "Log.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <getopt.h>
#include <map>
#include <sys/stat.h>
#include <vector>
#include <yaml.h>

namespace m2m {

namespace {

using ValueMap = std::map<std::string, std::string>;

struct OptionDef
{
    const char * name;
    const char * env;
    bool isFlag;
    const char * defaultValue;
    const char * help;
};

constexpr const char * kConfigOption  = "config";
constexpr const char * kStorageOption = "storage-path";
constexpr const char * kMqttUrlOption = "mqtt-url";

const OptionDef kOptions[] = {
    { kConfigOption, "CONFIG", false, "", "Config file (default <storage-path>/config.yaml, skipped if missing)" },
    { kStorageOption, "STORAGE_PATH", false, "/data/matter2mqtt", "Storage path to keep persistent data" },
    { "vendorid", "VENDOR_ID", false, "4939", "Vendor ID for the Fabric" },
    { "fabricid", "FABRIC_ID", false, "2", "Fabric ID for the Fabric" },
    { "default-fabric-label", "DEFAULT_FABRIC_LABEL", false, "hubv3", "Fabric label" },
    { "log-level", "LOG_LEVEL", false, "info", "critical, error, warning, info, debug, verbose" },
    { "log-level-sdk", "LOG_LEVEL_SDK", false, "error", "Matter SDK log level: none, error, progress, detail, automation" },
    { "log-file", "LOG_FILE", false, "", "Log file (default stderr)" },
    { "primary-interface", "PRIMARY_INTERFACE", false, "", "Primary network interface for link-local addresses" },
    { "bluetooth-adapter", "BLUETOOTH_ADAPTER", false, "0", "Bluetooth adapter HCI ID (0 for hci0)" },
    { "paa-root-cert-dir", "PAA_ROOT_CERT_DIR", false, "", "Additional directory of PAA root certificates (DER)" },
    { "enable-test-net-dcl", "ENABLE_TEST_NET_DCL", true, "false", "Trust test-net PAA certificates and test CD signing keys" },
    { kMqttUrlOption, "MQTT_URL", false, "mqtt://127.0.0.1:1883", "Broker URL, credentials go in the config file" },
    { "mqtt-prefix", "MQTT_PREFIX", false, "matter2mqtt", "Topic prefix" },
    { "mqtt-client-id", "MQTT_CLIENT_ID", false, "matter2mqtt", "MQTT client id" },
    { "homeassistant-discovery", "HOMEASSISTANT_DISCOVERY", true, "false", "Publish Home Assistant MQTT discovery" },
    { "commission-ui-topics", "COMMISSION_UI_TOPICS", true, "false", "Publish retained commissioning UI topics" },
};

// 只能写在配置文件里的键。
const char * const kConfigOnlyKeys[] = { "mqtt-username", "mqtt-password", "wifi-ssid", "wifi-password" };

void PrintUsage(const char * program)
{
    printf("Usage: %s [options]\n\nEvery option can also be set by its environment variable or in the config file.\n\n", program);
    for (const OptionDef & option : kOptions)
    {
        printf("  --%-24s %s [%s]%s%s\n", option.name, option.help, option.env, option.defaultValue[0] != '\0' ? " default: " : "",
               option.defaultValue);
    }
    printf("  --%-24s Show this help\n", "help");
}

bool IsKnownConfigKey(const std::string & key)
{
    for (const OptionDef & option : kOptions)
    {
        if (key == option.name)
        {
            return key != kConfigOption;
        }
    }
    for (const char * configOnlyKey : kConfigOnlyKeys)
    {
        if (key == configOnlyKey)
        {
            return true;
        }
    }
    return false;
}

bool ParseCommandLine(int argc, char * argv[], ValueMap & values, bool & helpRequested)
{
    std::vector<option> longOptions;
    for (const OptionDef & def : kOptions)
    {
        longOptions.push_back({ def.name, def.isFlag ? optional_argument : required_argument, nullptr, 0 });
    }
    const int helpIndex = static_cast<int>(longOptions.size());
    longOptions.push_back({ "help", no_argument, nullptr, 0 });
    longOptions.push_back({ nullptr, 0, nullptr, 0 });

    int index = 0;
    int result;
    while ((result = getopt_long(argc, argv, "", longOptions.data(), &index)) != -1)
    {
        if (result != 0)
        {
            return false; // getopt 已打印错误
        }
        if (index == helpIndex)
        {
            helpRequested = true;
            return true;
        }
        const OptionDef & def = kOptions[index];
        values[def.name]      = optarg != nullptr ? optarg : (def.isFlag ? "true" : "");
    }
    if (optind < argc)
    {
        fprintf(stderr, "unexpected argument: %s\n", argv[optind]);
        return false;
    }
    return true;
}

void ReadEnvironment(ValueMap & values)
{
    for (const OptionDef & def : kOptions)
    {
        const char * value = getenv(def.env);
        if (value != nullptr && value[0] != '\0')
        {
            values[def.name] = value;
        }
    }
}

const char * ScalarValue(const yaml_node_t * node)
{
    return reinterpret_cast<const char *>(node->data.scalar.value);
}

bool ParseConfigDocument(yaml_document_t & document, const std::string & path, ValueMap & values)
{
    yaml_node_t * root = yaml_document_get_root_node(&document);
    if (root == nullptr)
    {
        return true; // 空文件
    }
    if (root->type != YAML_MAPPING_NODE)
    {
        fprintf(stderr, "%s: top level must be a mapping\n", path.c_str());
        return false;
    }
    for (yaml_node_pair_t * pair = root->data.mapping.pairs.start; pair < root->data.mapping.pairs.top; pair++)
    {
        yaml_node_t * key   = yaml_document_get_node(&document, pair->key);
        yaml_node_t * value = yaml_document_get_node(&document, pair->value);
        if (key == nullptr || value == nullptr || key->type != YAML_SCALAR_NODE || value->type != YAML_SCALAR_NODE)
        {
            fprintf(stderr, "%s: only flat \"key: value\" entries are supported\n", path.c_str());
            return false;
        }
        if (!IsKnownConfigKey(ScalarValue(key)))
        {
            fprintf(stderr, "%s: unknown key \"%s\"\n", path.c_str(), ScalarValue(key));
            return false;
        }
        values[ScalarValue(key)] = ScalarValue(value);
    }
    return true;
}

bool LoadConfigFile(const std::string & path, ValueMap & values)
{
    FILE * file = fopen(path.c_str(), "r");
    if (file == nullptr)
    {
        fprintf(stderr, "cannot open config file %s: %s\n", path.c_str(), strerror(errno));
        return false;
    }

    yaml_parser_t parser;
    if (yaml_parser_initialize(&parser) == 0)
    {
        fclose(file);
        fprintf(stderr, "cannot initialize YAML parser\n");
        return false;
    }
    yaml_parser_set_input_file(&parser, file);

    bool ok = false;
    yaml_document_t document;
    if (yaml_parser_load(&parser, &document) == 0)
    {
        fprintf(stderr, "%s:%zu: %s\n", path.c_str(), parser.problem_mark.line + 1, parser.problem);
    }
    else
    {
        ok = ParseConfigDocument(document, path, values);
        yaml_document_delete(&document);
    }
    yaml_parser_delete(&parser);
    fclose(file);
    return ok;
}

bool ParseUnsigned(const char * name, const std::string & text, uint64_t min, uint64_t max, uint64_t & value)
{
    errno       = 0;
    char * end  = nullptr;
    value       = strtoull(text.c_str(), &end, 0);
    bool syntax = !text.empty() && text[0] != '-' && *end == '\0' && errno == 0;
    if (!syntax || value < min || value > max)
    {
        fprintf(stderr, "invalid value for --%s: %s\n", name, text.c_str());
        return false;
    }
    return true;
}

bool ParseBool(const char * name, const std::string & text, bool & value)
{
    if (text == "1" || text == "true" || text == "yes" || text == "on")
    {
        value = true;
        return true;
    }
    if (text == "0" || text == "false" || text == "no" || text == "off")
    {
        value = false;
        return true;
    }
    fprintf(stderr, "invalid value for --%s: %s\n", name, text.c_str());
    return false;
}

// mqtt://user:password@host 这种写法会让密码出现在 ps 或进程环境里。
bool UrlHasCredentials(const std::string & url)
{
    size_t start = url.find("://");
    start        = start == std::string::npos ? 0 : start + 3;
    size_t end   = url.find('/', start);
    return url.substr(start, end == std::string::npos ? end : end - start).find('@') != std::string::npos;
}

std::string Lookup(const ValueMap & values, const char * name)
{
    auto entry = values.find(name);
    return entry != values.end() ? entry->second : std::string();
}

bool IsSdkLogLevel(const std::string & level)
{
    return level == "none" || level == "error" || level == "progress" || level == "detail" || level == "automation";
}

bool Convert(const ValueMap & values, Options & options)
{
    uint64_t number = 0;
    if (!ParseUnsigned("vendorid", Lookup(values, "vendorid"), 1, 0xFFFE, number))
    {
        return false;
    }
    options.vendorId = static_cast<uint16_t>(number);
    if (!ParseUnsigned("fabricid", Lookup(values, "fabricid"), 1, UINT64_MAX, options.fabricId))
    {
        return false;
    }
    if (!ParseUnsigned("bluetooth-adapter", Lookup(values, "bluetooth-adapter"), 0, UINT32_MAX, number))
    {
        return false;
    }
    options.bluetoothAdapter = static_cast<uint32_t>(number);
    if (!ParseBool("enable-test-net-dcl", Lookup(values, "enable-test-net-dcl"), options.enableTestNetDcl) ||
        !ParseBool("homeassistant-discovery", Lookup(values, "homeassistant-discovery"), options.homeassistantDiscovery) ||
        !ParseBool("commission-ui-topics", Lookup(values, "commission-ui-topics"), options.commissionUiTopics))
    {
        return false;
    }

    options.storagePath        = Lookup(values, kStorageOption);
    options.defaultFabricLabel = Lookup(values, "default-fabric-label");
    options.logLevel           = Lookup(values, "log-level");
    options.logLevelSdk        = Lookup(values, "log-level-sdk");
    options.logFile            = Lookup(values, "log-file");
    options.primaryInterface   = Lookup(values, "primary-interface");
    options.paaRootCertDir     = Lookup(values, "paa-root-cert-dir");
    options.mqttUrl            = Lookup(values, kMqttUrlOption);
    options.mqttPrefix         = Lookup(values, "mqtt-prefix");
    options.mqttClientId       = Lookup(values, "mqtt-client-id");
    options.mqttUsername       = Lookup(values, "mqtt-username");
    options.mqttPassword       = Lookup(values, "mqtt-password");
    options.wifiSsid           = Lookup(values, "wifi-ssid");
    options.wifiPassword       = Lookup(values, "wifi-password");

    LogLevel level;
    if (!ParseLogLevel(options.logLevel.c_str(), level))
    {
        fprintf(stderr, "invalid value for --log-level: %s\n", options.logLevel.c_str());
        return false;
    }
    if (!IsSdkLogLevel(options.logLevelSdk))
    {
        fprintf(stderr, "invalid value for --log-level-sdk: %s\n", options.logLevelSdk.c_str());
        return false;
    }
    if (options.storagePath.empty())
    {
        fprintf(stderr, "--storage-path must not be empty\n");
        return false;
    }
    return true;
}

} // namespace

ParseStatus ParseOptions(int argc, char * argv[], Options & options)
{
    ValueMap commandLine;
    ValueMap environment;
    bool helpRequested = false;
    if (!ParseCommandLine(argc, argv, commandLine, helpRequested))
    {
        return ParseStatus::kError;
    }
    if (helpRequested)
    {
        PrintUsage(argv[0]);
        return ParseStatus::kExit;
    }
    ReadEnvironment(environment);

    // 密码只能放配置文件;配置文件权限由用户控制,命令行和环境变量则对其他进程可见。
    for (const ValueMap * layer : { &commandLine, &environment })
    {
        if (UrlHasCredentials(Lookup(*layer, kMqttUrlOption)))
        {
            fprintf(stderr, "--mqtt-url must not contain credentials, set mqtt-username and mqtt-password in the config file\n");
            return ParseStatus::kError;
        }
    }

    ValueMap values;
    for (const OptionDef & def : kOptions)
    {
        values[def.name] = def.defaultValue;
    }

    // 配置文件的默认位置取决于 storage-path,所以先从命令行和环境变量确定它。
    ValueMap early = values;
    for (const auto & entry : environment)
    {
        early[entry.first] = entry.second;
    }
    for (const auto & entry : commandLine)
    {
        early[entry.first] = entry.second;
    }

    const std::string explicitConfig = Lookup(early, kConfigOption);
    const std::string configPath     = !explicitConfig.empty() ? explicitConfig : Lookup(early, kStorageOption) + "/config.yaml";
    struct stat configStat;
    const bool configExists = stat(configPath.c_str(), &configStat) == 0;

    if (!explicitConfig.empty() && !configExists)
    {
        fprintf(stderr, "config file not found: %s\n", configPath.c_str());
        return ParseStatus::kError;
    }
    if (configExists)
    {
        ValueMap fileValues;
        if (!LoadConfigFile(configPath, fileValues))
        {
            return ParseStatus::kError;
        }
        if (explicitConfig.empty() && fileValues.count(kStorageOption) != 0)
        {
            fprintf(stderr, "%s: storage-path has no effect in the default config file, use --config\n", configPath.c_str());
            return ParseStatus::kError;
        }
        const bool hasSecret = fileValues.count("mqtt-password") != 0 || fileValues.count("wifi-password") != 0;
        if (hasSecret && (configStat.st_mode & (S_IRWXG | S_IRWXO)) != 0)
        {
            fprintf(stderr, "warning: %s contains a password but is accessible by group or others\n", configPath.c_str());
        }
        for (const auto & entry : fileValues)
        {
            values[entry.first] = entry.second;
        }
    }

    for (const ValueMap * layer : { &environment, &commandLine })
    {
        for (const auto & entry : *layer)
        {
            values[entry.first] = entry.second;
        }
    }

    return Convert(values, options) ? ParseStatus::kOk : ParseStatus::kError;
}

} // namespace m2m
