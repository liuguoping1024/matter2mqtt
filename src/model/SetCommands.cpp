#include "SetCommands.h"

#include "ColorMath.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace m2m {

namespace {

using Type = NodeCommand::Type;

constexpr uint16_t kLevelUp   = 0;
constexpr uint16_t kLevelDown = 1;
constexpr uint16_t kColorStop = 0;
constexpr uint16_t kColorUp   = 1;
constexpr uint16_t kColorDown = 3;

// color_temp_move 的 up/down 文字形式用 zigbee2mqtt 的默认值。
constexpr double kColorTempWordRate = 55;
constexpr double kColorTempWordMin  = 153;
constexpr double kColorTempWordMax  = 370;
constexpr double kColorTempMin      = 0;
constexpr double kColorTempMax      = 600;

const char * const kMoveStepKeys[] = { "brightness_move", "brightness_move_onoff", "brightness_step", "brightness_step_onoff",
                                       "color_temp_move", "colortemp_move",        "color_temp_step", "hue_move",
                                       "hue_step",        "saturation_move",       "saturation_step" };

std::string Trim(const std::string & text)
{
    size_t start = 0;
    size_t end   = text.size();
    while (start < end && isspace(static_cast<unsigned char>(text[start])) != 0)
    {
        start++;
    }
    while (end > start && isspace(static_cast<unsigned char>(text[end - 1])) != 0)
    {
        end--;
    }
    return text.substr(start, end - start);
}

std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
    return text;
}

std::string Describe(const cJSON * item)
{
    if (cJSON_IsString(item))
    {
        return item->valuestring;
    }
    char * printed = cJSON_PrintUnformatted(item);
    std::string text = printed != nullptr ? printed : "";
    cJSON_free(printed);
    return text;
}

uint16_t ToU16(double value)
{
    return static_cast<uint16_t>(Clamp(value, 0, 65535));
}

NodeCommand Make(Type type, double a = 0, double b = 0, uint16_t transitionTime = 0)
{
    NodeCommand command{ type };
    command.a              = ToU16(a);
    command.b              = ToU16(b);
    command.transitionTime = transitionTime;
    return command;
}

// JavaScript 的 Number(x):数字、数字字符串、布尔、null。
std::optional<double> JsNumber(const cJSON * item)
{
    if (cJSON_IsNumber(item))
    {
        return item->valuedouble;
    }
    if (cJSON_IsBool(item))
    {
        return cJSON_IsTrue(item) ? 1 : 0;
    }
    if (cJSON_IsNull(item))
    {
        return 0;
    }
    if (cJSON_IsString(item))
    {
        const std::string text = Trim(item->valuestring);
        if (text.empty())
        {
            return 0;
        }
        char * end         = nullptr;
        const double value = strtod(text.c_str(), &end);
        if (*end == '\0' && std::isfinite(value))
        {
            return value;
        }
    }
    return std::nullopt;
}

// ColorInput / MoveStep 用的 numberOf:只认数字和非空的数字字符串。
std::optional<double> StrictNumber(const cJSON * item)
{
    if (cJSON_IsNumber(item))
    {
        return std::isfinite(item->valuedouble) ? std::optional<double>(item->valuedouble) : std::nullopt;
    }
    if (cJSON_IsString(item))
    {
        const std::string text = Trim(item->valuestring);
        if (text.empty())
        {
            return std::nullopt;
        }
        char * end         = nullptr;
        const double value = strtod(text.c_str(), &end);
        if (*end == '\0' && std::isfinite(value))
        {
            return value;
        }
    }
    return std::nullopt;
}

bool Has(const cJSON * item)
{
    return item != nullptr && !cJSON_IsNull(item);
}

// ---- color 输入 ----

struct ParsedColor
{
    enum class Kind
    {
        kHsv,
        kRgb,
        kXy,
    } kind = Kind::kHsv;
    std::optional<double> hue, saturation, value, direction;
    Rgb rgb{};
    Xy xy{};
};

std::optional<ParsedColor> RgbOf(std::optional<double> r, std::optional<double> g, std::optional<double> b)
{
    if (!r || !g || !b)
    {
        return std::nullopt;
    }
    ParsedColor color;
    color.kind = ParsedColor::Kind::kRgb;
    color.rgb  = { Clamp(*r / 255, 0, 1), Clamp(*g / 255, 0, 1), Clamp(*b / 255, 0, 1) };
    return color;
}

std::optional<ParsedColor> HsvOf(bool hueGiven, std::optional<double> hue, bool saturationGiven, std::optional<double> saturation,
                                 bool valueGiven, std::optional<double> value, std::optional<double> direction)
{
    // 写了却读不出来的分量算错误,不算部分颜色。
    if ((hueGiven && !hue) || (saturationGiven && !saturation) || (valueGiven && !value))
    {
        return std::nullopt;
    }
    if (!hue && !saturation)
    {
        return std::nullopt;
    }
    ParsedColor color;
    color.kind       = ParsedColor::Kind::kHsv;
    color.hue        = hue;
    color.saturation = saturation;
    color.value      = value;
    color.direction  = direction;
    return color;
}

std::optional<ParsedColor> HsvOfTriple(double a, double b, double c, std::optional<double> direction)
{
    return HsvOf(true, a, true, b, true, c, direction);
}

std::optional<ParsedColor> FromHsl(std::optional<double> hue, std::optional<double> saturation, std::optional<double> lightness,
                                   std::optional<double> direction)
{
    if (!hue || !saturation || !lightness)
    {
        return std::nullopt;
    }
    const Hsv hsv = HslToHsv(*hue, *saturation, *lightness);
    return HsvOfTriple(hsv.hue, hsv.saturation, hsv.value, direction);
}

// "255,0,0" 这种逗号形式,zigbee2mqtt 按整数解析。
std::optional<std::array<double, 3>> TripleOf(const cJSON * item)
{
    if (!cJSON_IsString(item))
    {
        return std::nullopt;
    }
    std::array<double, 3> parts{};
    const char * cursor = item->valuestring;
    for (size_t i = 0; i < parts.size(); i++)
    {
        char * end = nullptr;
        parts[i]   = static_cast<double>(strtol(cursor, &end, 10));
        if (end == cursor)
        {
            return std::nullopt;
        }
        const char * comma = strchr(end, ',');
        if (i + 1 < parts.size())
        {
            if (comma == nullptr)
            {
                return std::nullopt;
            }
            cursor = comma + 1;
        }
        else if (comma != nullptr)
        {
            return std::nullopt;
        }
    }
    return parts;
}

// 优先级与 zigbee-herdsman-converters 的 Color.fromConverterArg 相同。
std::optional<ParsedColor> ParseColorInput(const cJSON * input)
{
    if (cJSON_IsString(input))
    {
        const std::string text = Trim(input->valuestring);
        const std::optional<Rgb> rgb = HexToRgb(text);
        if (!text.empty() && text[0] == '#' && rgb)
        {
            ParsedColor color;
            color.kind = ParsedColor::Kind::kRgb;
            color.rgb  = *rgb;
            return color;
        }
        return std::nullopt;
    }
    if (!cJSON_IsObject(input))
    {
        return std::nullopt;
    }

    const auto field = [&](const char * name) { return cJSON_GetObjectItemCaseSensitive(input, name); };
    const cJSON * x = field("x");
    const cJSON * y = field("y");
    const cJSON * r = field("r");
    const cJSON * g = field("g");
    const cJSON * b = field("b");
    const cJSON * h = field("h");
    const cJSON * s = field("s");
    const cJSON * l = field("l");
    const cJSON * v = field("v");
    const cJSON * hue        = field("hue");
    const cJSON * saturation = field("saturation");
    const std::optional<double> direction = StrictNumber(field("direction"));

    if (Has(x) && Has(y))
    {
        const std::optional<double> parsedX = StrictNumber(x);
        const std::optional<double> parsedY = StrictNumber(y);
        if (!parsedX || !parsedY)
        {
            return std::nullopt;
        }
        ParsedColor color;
        color.kind = ParsedColor::Kind::kXy;
        color.xy   = { *parsedX, *parsedY };
        return color;
    }
    if (Has(r) && Has(g) && Has(b))
    {
        return RgbOf(StrictNumber(r), StrictNumber(g), StrictNumber(b));
    }
    if (Has(field("rgb")))
    {
        const auto triple = TripleOf(field("rgb"));
        return triple ? RgbOf((*triple)[0], (*triple)[1], (*triple)[2]) : std::nullopt;
    }
    if (Has(field("hex")))
    {
        const cJSON * hex = field("hex");
        const std::optional<Rgb> rgb = cJSON_IsString(hex) ? HexToRgb(hex->valuestring) : std::nullopt;
        if (!rgb)
        {
            return std::nullopt;
        }
        ParsedColor color;
        color.kind = ParsedColor::Kind::kRgb;
        color.rgb  = *rgb;
        return color;
    }
    if (Has(h) && Has(s) && Has(l))
    {
        return FromHsl(StrictNumber(h), StrictNumber(s), StrictNumber(l), direction);
    }
    if (Has(field("hsl")))
    {
        const auto triple = TripleOf(field("hsl"));
        return triple ? FromHsl((*triple)[0], (*triple)[1], (*triple)[2], direction) : std::nullopt;
    }
    // {h,s,b}:有色相和饱和度时 b 就是 HSV 的 value。
    if (Has(h) && Has(s) && Has(b))
    {
        return HsvOf(true, StrictNumber(h), true, StrictNumber(s), true, StrictNumber(b), direction);
    }
    if (Has(field("hsb")))
    {
        const auto triple = TripleOf(field("hsb"));
        return triple ? HsvOfTriple((*triple)[0], (*triple)[1], (*triple)[2], direction) : std::nullopt;
    }
    if (Has(h) && Has(s) && Has(v))
    {
        return HsvOf(true, StrictNumber(h), true, StrictNumber(s), true, StrictNumber(v), direction);
    }
    if (Has(field("hsv")))
    {
        const auto triple = TripleOf(field("hsv"));
        return triple ? HsvOfTriple((*triple)[0], (*triple)[1], (*triple)[2], direction) : std::nullopt;
    }
    if (Has(h) || Has(s))
    {
        return HsvOf(Has(h), StrictNumber(h), Has(s), StrictNumber(s), false, std::nullopt, direction);
    }
    if (Has(hue) || Has(saturation))
    {
        return HsvOf(Has(hue), StrictNumber(hue), Has(saturation), StrictNumber(saturation), false, std::nullopt, direction);
    }
    return std::nullopt;
}

NodeCommand HueSaturationCommand(std::optional<double> hueIn, std::optional<double> saturationIn, std::optional<double> direction,
                                 const LightCapabilities & caps, uint16_t transitionTime)
{
    const std::optional<double> hue =
        hueIn ? std::optional<double>(std::fmod(std::fmod(*hueIn, 360) + 360, 360)) : std::nullopt;
    const std::optional<double> saturation =
        saturationIn ? std::optional<double>(JsRound(Clamp(*saturationIn, 0, 100) / 100 * 254)) : std::nullopt;

    if (hue && saturation)
    {
        return caps.enhancedHue ? Make(Type::kEnhancedMoveToHueAndSaturation, JsRound(*hue / 360 * 65535), *saturation, transitionTime)
                                : Make(Type::kMoveToHueAndSaturation, JsRound(*hue / 360 * 254), *saturation, transitionTime);
    }
    if (hue)
    {
        return caps.enhancedHue ? Make(Type::kEnhancedMoveToHue, JsRound(*hue / 360 * 65535), direction.value_or(0), transitionTime)
                                : Make(Type::kMoveToHue, JsRound(*hue / 360 * 254), direction.value_or(0), transitionTime);
    }
    return Make(Type::kMoveToSaturation, saturation.value_or(0), 0, transitionTime);
}

void AddColorCommands(const cJSON * message, const LightCapabilities & caps, uint16_t transitionTime, std::vector<NodeCommand> & commands,
                      std::vector<std::string> & warnings)
{
    const cJSON * color = cJSON_GetObjectItemCaseSensitive(message, "color");
    if (color == nullptr)
    {
        return;
    }
    if (!caps.hueSaturation && !caps.xy)
    {
        warnings.emplace_back("color not supported by this endpoint");
        return;
    }
    const std::optional<ParsedColor> parsed = ParseColorInput(color);
    if (!parsed)
    {
        warnings.push_back("unsupported color format " + Describe(color));
        return;
    }

    if (parsed->kind == ParsedColor::Kind::kHsv && caps.hueSaturation)
    {
        if (parsed->value)
        {
            if (caps.brightness)
            {
                commands.push_back(Make(Type::kMoveToLevelWithOnOff, JsRound(Clamp(*parsed->value, 0, 100) / 100 * 254), 0, transitionTime));
            }
            else
            {
                warnings.emplace_back("brightness not supported by this endpoint");
            }
        }
        commands.push_back(HueSaturationCommand(parsed->hue, parsed->saturation, parsed->direction, caps, transitionTime));
        return;
    }

    Xy xy;
    if (parsed->kind == ParsedColor::Kind::kXy)
    {
        xy = { Clamp(parsed->xy.x, 0, 1), Clamp(parsed->xy.y, 0, 1) };
    }
    else if (parsed->kind == ParsedColor::Kind::kRgb)
    {
        xy = RgbToXy(parsed->rgb);
    }
    else
    {
        xy = HsvToXy(parsed->hue.value_or(0), parsed->saturation.value_or(100));
    }

    if (caps.xy)
    {
        commands.push_back(Make(Type::kMoveToColor, JsRound(xy.x * 65535), JsRound(xy.y * 65535), transitionTime));
        return;
    }
    const Hsv hsv = XyToHsv(xy);
    commands.push_back(HueSaturationCommand(hsv.hue, hsv.saturation, std::nullopt, caps, transitionTime));
}

void AddColorTempCommand(const cJSON * message, const LightCapabilities & caps, uint16_t transitionTime,
                         std::vector<NodeCommand> & commands, std::vector<std::string> & warnings)
{
    const cJSON * value = cJSON_GetObjectItemCaseSensitive(message, "color_temp");
    if (value == nullptr)
    {
        return;
    }
    if (!caps.colorTemp)
    {
        warnings.emplace_back("color_temp not supported by this endpoint");
        return;
    }
    std::optional<double> mireds;
    if (cJSON_IsString(value))
    {
        const std::string preset = value->valuestring;
        if (preset == "coolest")
        {
            mireds = caps.colorTempMinMireds.value_or(153);
        }
        else if (preset == "cool")
        {
            mireds = 250;
        }
        else if (preset == "neutral")
        {
            mireds = 370;
        }
        else if (preset == "warm")
        {
            mireds = 454;
        }
        else if (preset == "warmest")
        {
            mireds = caps.colorTempMaxMireds.value_or(500);
        }
    }
    if (!mireds)
    {
        mireds = JsNumber(value);
    }
    if (!mireds)
    {
        warnings.push_back("invalid color_temp \"" + Describe(value) + "\"");
        return;
    }
    const double clamped = std::min(caps.colorTempMaxMireds.value_or(HUGE_VAL), std::max(caps.colorTempMinMireds.value_or(1), JsRound(*mireds)));
    commands.push_back(Make(Type::kMoveToColorTemperature, clamped, 0, transitionTime));
}

// ---- move / step ----

bool IsStopWord(const std::string & word)
{
    return word == "stop" || word == "release" || word == "0";
}

// 带符号的数值,或者表示停止的词。stop 用 amount = 0 表示。
std::optional<double> AmountOf(const cJSON * value)
{
    if (cJSON_IsString(value) && IsStopWord(Lower(Trim(value->valuestring))))
    {
        return 0;
    }
    return StrictNumber(value);
}

std::optional<NodeCommand> LevelMove(const cJSON * value, bool withOnOff)
{
    const std::optional<double> amount = AmountOf(value);
    if (!amount)
    {
        return std::nullopt;
    }
    if (*amount == 0)
    {
        return Make(Type::kLevelStop);
    }
    return Make(withOnOff ? Type::kMoveWithOnOff : Type::kMove, *amount > 0 ? kLevelUp : kLevelDown, std::fabs(*amount));
}

std::optional<NodeCommand> LevelStep(const cJSON * value, bool withOnOff, uint16_t transitionTime)
{
    const std::optional<double> amount = StrictNumber(value);
    if (!amount)
    {
        return std::nullopt;
    }
    return Make(withOnOff ? Type::kStepWithOnOff : Type::kStep, *amount > 0 ? kLevelUp : kLevelDown, std::fabs(*amount), transitionTime);
}

std::optional<NodeCommand> ColorMove(const cJSON * value, Type type)
{
    const std::optional<double> amount = AmountOf(value);
    if (!amount)
    {
        return std::nullopt;
    }
    if (*amount == 0)
    {
        return Make(type, kColorStop, 1);
    }
    return Make(type, *amount > 0 ? kColorUp : kColorDown, std::fabs(*amount));
}

std::optional<NodeCommand> ColorStep(const cJSON * value, Type type, uint16_t transitionTime)
{
    const std::optional<double> amount = StrictNumber(value);
    if (!amount)
    {
        return std::nullopt;
    }
    return Make(type, *amount > 0 ? kColorUp : kColorDown, std::fabs(*amount), transitionTime);
}

std::optional<NodeCommand> ColorTempMove(const cJSON * value, const cJSON * message)
{
    double moveMode;
    double rate;
    double minimum = kColorTempMin;
    double maximum = kColorTempMax;

    if (cJSON_IsString(value) && !IsStopWord(Lower(Trim(value->valuestring))))
    {
        const std::string word = Lower(Trim(value->valuestring));
        if (word != "up" && word != "down" && word != "1")
        {
            return std::nullopt;
        }
        moveMode = word == "down" ? kColorDown : kColorUp;
        rate     = StrictNumber(cJSON_GetObjectItemCaseSensitive(message, "rate")).value_or(kColorTempWordRate);
        minimum  = kColorTempWordMin;
        maximum  = kColorTempWordMax;
    }
    else if (cJSON_IsObject(value))
    {
        const std::optional<double> requested = StrictNumber(cJSON_GetObjectItemCaseSensitive(value, "rate"));
        if (!requested)
        {
            return std::nullopt;
        }
        moveMode = *requested == 0 ? kColorStop : (*requested > 0 ? kColorUp : kColorDown);
        rate     = *requested == 0 ? 1 : std::fabs(*requested);
        minimum  = StrictNumber(cJSON_GetObjectItemCaseSensitive(value, "minimum")).value_or(minimum);
        maximum  = StrictNumber(cJSON_GetObjectItemCaseSensitive(value, "maximum")).value_or(maximum);
        if (minimum >= maximum)
        {
            return std::nullopt;
        }
    }
    else
    {
        const std::optional<double> amount = AmountOf(value);
        if (!amount)
        {
            return std::nullopt;
        }
        moveMode = *amount == 0 ? kColorStop : (*amount > 0 ? kColorUp : kColorDown);
        rate     = *amount == 0 ? 1 : std::fabs(*amount);
    }

    NodeCommand command = Make(Type::kMoveColorTemperature, moveMode, rate);
    command.c           = ToU16(minimum);
    command.d           = ToU16(maximum);
    return command;
}

bool IsMoveStepKey(const char * key)
{
    for (const char * known : kMoveStepKeys)
    {
        if (strcmp(key, known) == 0)
        {
            return true;
        }
    }
    return false;
}

void AddMoveStepCommands(const cJSON * message, const LightCapabilities & caps, uint16_t transitionTime,
                         std::vector<NodeCommand> & commands, std::vector<std::string> & warnings)
{
    for (const cJSON * item = message->child; item != nullptr; item = item->next)
    {
        const char * key = item->string;
        if (!IsMoveStepKey(key))
        {
            continue;
        }
        const std::string name = key;
        bool capable;
        const char * feature;
        if (name.rfind("brightness", 0) == 0)
        {
            capable = caps.brightness;
            feature = "brightness";
        }
        else if (name.rfind("hue", 0) == 0 || name.rfind("saturation", 0) == 0)
        {
            capable = caps.hueSaturation;
            feature = "hue/saturation";
        }
        else
        {
            capable = caps.colorTemp;
            feature = "color_temp";
        }
        if (!capable)
        {
            warnings.push_back(std::string(feature) + " not supported by this endpoint, ignoring \"" + name + "\"");
            continue;
        }

        std::optional<NodeCommand> command;
        if (name == "brightness_move" || name == "brightness_move_onoff")
        {
            command = LevelMove(item, name == "brightness_move_onoff");
        }
        else if (name == "brightness_step" || name == "brightness_step_onoff")
        {
            command = LevelStep(item, name == "brightness_step_onoff", transitionTime);
        }
        else if (name == "color_temp_move" || name == "colortemp_move")
        {
            command = ColorTempMove(item, message);
        }
        else if (name == "color_temp_step")
        {
            command = ColorStep(item, Type::kStepColorTemperature, transitionTime);
            if (command)
            {
                // Matter 的这条命令必须带上下限,Zigbee 不用。
                command->c = ToU16(kColorTempMin);
                command->d = ToU16(kColorTempMax);
            }
        }
        else if (name == "hue_move")
        {
            command = ColorMove(item, Type::kMoveHue);
        }
        else if (name == "hue_step")
        {
            command = ColorStep(item, Type::kStepHue, transitionTime);
        }
        else if (name == "saturation_move")
        {
            command = ColorMove(item, Type::kMoveSaturation);
        }
        else
        {
            command = ColorStep(item, Type::kStepSaturation, transitionTime);
        }

        if (!command)
        {
            warnings.push_back("invalid " + name + " \"" + Describe(item) + "\"");
            continue;
        }
        commands.push_back(*command);
    }
}

// ---- state / brightness ----

// zigbee2mqtt light_onoff_brightness 的决策表。返回 nullopt 表示没有命令。错误写入 warnings。
std::optional<NodeCommand> StateBrightnessCommand(const cJSON * message, const LightCapabilities & caps, uint16_t transitionTime,
                                                  std::optional<bool> currentOn, std::vector<std::string> & warnings)
{
    const cJSON * stateItem = cJSON_GetObjectItemCaseSensitive(message, "state");
    bool stateGiven         = false;
    bool stateNull          = false;
    std::string state;
    if (cJSON_IsNull(stateItem))
    {
        stateGiven = true;
        stateNull  = true;
    }
    else if (cJSON_IsBool(stateItem))
    {
        stateGiven = true;
        state      = cJSON_IsTrue(stateItem) ? "on" : "off";
    }
    else if (stateItem != nullptr)
    {
        if (!cJSON_IsString(stateItem))
        {
            warnings.push_back("invalid state \"" + Describe(stateItem) + "\"");
            return std::nullopt;
        }
        stateGiven = true;
        state      = Lower(stateItem->valuestring);
        if (state != "on" && state != "off" && state != "toggle")
        {
            warnings.push_back("invalid state \"" + std::string(stateItem->valuestring) + "\"");
            return std::nullopt;
        }
    }

    const cJSON * brightnessItem = cJSON_GetObjectItemCaseSensitive(message, "brightness");
    const cJSON * percentItem    = cJSON_GetObjectItemCaseSensitive(message, "brightness_percent");
    bool brightnessGiven         = false;
    double brightness            = 0;
    if (brightnessItem != nullptr || percentItem != nullptr)
    {
        brightnessGiven = true;
        const std::optional<double> parsed =
            brightnessItem != nullptr ? JsNumber(brightnessItem) : JsNumber(percentItem);
        bool valid = parsed.has_value();
        if (valid)
        {
            brightness = brightnessItem != nullptr ? *parsed : JsRound(*parsed / 100 * 255);
            if (brightness == 255)
            {
                brightness = 254; // zigbee2mqtt 为兼容接受 255
            }
            valid = brightness >= 0 && brightness <= 254;
        }
        if (!valid)
        {
            warnings.push_back("invalid brightness \"" + Describe(brightnessItem != nullptr ? brightnessItem : percentItem) + "\"");
            return std::nullopt;
        }
    }

    if (!stateGiven && !brightnessGiven)
    {
        return std::nullopt;
    }
    if (!caps.onOff)
    {
        warnings.emplace_back("state/brightness not supported by this endpoint");
        return std::nullopt;
    }
    if (brightnessGiven && !caps.brightness)
    {
        warnings.emplace_back("brightness not supported by this endpoint");
        return std::nullopt;
    }

    if (!brightnessGiven)
    {
        if (stateNull)
        {
            return std::nullopt;
        }
        if (state == "off" && transitionTime > 0 && caps.brightness)
        {
            return Make(Type::kMoveToLevelWithOnOff, 0, 0, transitionTime);
        }
        return Make(state == "on" ? Type::kOn : (state == "off" ? Type::kOff : Type::kToggle));
    }

    std::string target = (stateGiven && !stateNull) ? state : (brightness == 0 ? "off" : "on");
    if (target == "toggle")
    {
        if (!currentOn)
        {
            warnings.emplace_back("toggle with brightness requires a known current state");
            return std::nullopt;
        }
        target = *currentOn ? "off" : "on";
    }

    if (target == "off")
    {
        return Make(Type::kMoveToLevelWithOnOff, 0, 0, transitionTime);
    }
    const double level = brightness == 0 ? 1 : brightness;
    return Make(stateNull ? Type::kMoveToLevel : Type::kMoveToLevelWithOnOff, level, 0, transitionTime);
}

uint16_t TransitionTimeOf(const cJSON * message, std::vector<std::string> & warnings)
{
    const cJSON * transition = cJSON_GetObjectItemCaseSensitive(message, "transition");
    if (transition == nullptr)
    {
        return 0;
    }
    const std::optional<double> seconds = JsNumber(transition);
    if (!seconds || *seconds < 0)
    {
        warnings.push_back("invalid transition \"" + Describe(transition) + "\"");
        return 0;
    }
    return ToU16(JsRound(*seconds * 10));
}

cJSON * ScalarStateMessage(const cJSON * value, const std::string & text)
{
    cJSON * message = cJSON_CreateObject();
    if (cJSON_IsBool(value))
    {
        cJSON_AddBoolToObject(message, "state", cJSON_IsTrue(value));
        return message;
    }
    const std::string lower = Lower(text);
    for (const char * known : { "on", "off", "toggle", "open", "close", "stop", "lock", "unlock" })
    {
        if (lower == known)
        {
            cJSON_AddStringToObject(message, "state", text.c_str());
            return message;
        }
    }
    cJSON_Delete(message);
    return nullptr;
}

bool IsKnownKey(const char * key)
{
    for (const char * known : { "state", "brightness", "brightness_percent", "color", "color_temp", "transition", "rate" })
    {
        if (strcmp(key, known) == 0)
        {
            return true;
        }
    }
    return IsMoveStepKey(key);
}

} // namespace

cJSON * SetMessageOf(const std::string & payload, const std::optional<std::string> & attribute)
{
    cJSON * parsed = cJSON_Parse(payload.c_str());
    if (attribute)
    {
        cJSON * message = cJSON_CreateObject();
        cJSON_AddItemToObject(message, attribute->c_str(), parsed != nullptr ? parsed : cJSON_CreateString(payload.c_str()));
        return message;
    }
    if (parsed == nullptr)
    {
        return ScalarStateMessage(nullptr, Trim(payload));
    }
    if (cJSON_IsObject(parsed))
    {
        return parsed;
    }
    cJSON * message = ScalarStateMessage(parsed, cJSON_IsString(parsed) ? parsed->valuestring : "");
    cJSON_Delete(parsed);
    return message;
}

std::map<uint16_t, cJSON *> SplitByEndpointSuffix(const cJSON * message, const std::vector<uint16_t> & endpoints, uint16_t defaultEndpoint)
{
    std::map<uint16_t, cJSON *> result;
    const auto add = [&](uint16_t endpoint, const std::string & key, const cJSON * value) {
        cJSON *& sub = result[endpoint];
        if (sub == nullptr)
        {
            sub = cJSON_CreateObject();
        }
        cJSON_AddItemToObject(sub, key.c_str(), cJSON_Duplicate(value, true));
    };
    for (const cJSON * item = message->child; item != nullptr; item = item->next)
    {
        const std::string key = item->string;
        const size_t underscore = key.rfind('_');
        bool split              = false;
        if (underscore != std::string::npos && underscore + 1 < key.size() &&
            std::all_of(key.begin() + static_cast<long>(underscore) + 1, key.end(), [](unsigned char c) { return isdigit(c) != 0; }))
        {
            const long endpoint = strtol(key.c_str() + underscore + 1, nullptr, 10);
            if (std::find(endpoints.begin(), endpoints.end(), static_cast<uint16_t>(endpoint)) != endpoints.end())
            {
                add(static_cast<uint16_t>(endpoint), key.substr(0, underscore), item);
                split = true;
            }
        }
        if (!split)
        {
            add(defaultEndpoint, key, item);
        }
    }
    return result;
}

bool ParseSetObject(const cJSON * message, const LightCapabilities & caps, std::optional<bool> currentOn,
                    std::vector<NodeCommand> & commands, std::vector<std::string> & warnings)
{
    const uint16_t transitionTime = TransitionTimeOf(message, warnings);
    const std::optional<NodeCommand> stateCommand = StateBrightnessCommand(message, caps, transitionTime, currentOn, warnings);

    std::vector<NodeCommand> colorCommands;
    AddColorTempCommand(message, caps, transitionTime, colorCommands, warnings);
    AddColorCommands(message, caps, transitionTime, colorCommands, warnings);
    AddMoveStepCommands(message, caps, transitionTime, colorCommands, warnings);

    for (const cJSON * item = message->child; item != nullptr; item = item->next)
    {
        if (!IsKnownKey(item->string))
        {
            warnings.push_back("unsupported attribute \"" + std::string(item->string) + "\"");
        }
    }

    // zigbee2mqtt 的顺序:关灯在最前(有的灯关着时拒绝调色),其他情况开灯在最后。
    const bool turningOff = stateCommand && (stateCommand->type == Type::kOff ||
                                             (stateCommand->type == Type::kMoveToLevelWithOnOff && stateCommand->a == 0));
    if (turningOff)
    {
        commands.push_back(*stateCommand);
    }
    commands.insert(commands.end(), colorCommands.begin(), colorCommands.end());
    if (stateCommand && !turningOff)
    {
        commands.push_back(*stateCommand);
    }
    return !commands.empty() || !warnings.empty();
}

} // namespace m2m
