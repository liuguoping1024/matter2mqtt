#pragma once

#include <optional>
#include <string>

namespace m2m {

// 颜色换算,行为与现有 bridge 的 ColorMath.ts 一致(源自 zigbee-herdsman-converters)。

struct Rgb
{
    double r, g, b; // 0..1
};

struct Xy
{
    double x, y; // 0..1
};

struct Hsv
{
    double hue;        // 0-360
    double saturation; // 0-100
    double value;      // 0-100
};

// JavaScript 的 Math.round。
double JsRound(double value);
double Clamp(double value, double min, double max);

Rgb HsvToRgb(double hue, double saturation, double value = 100);
Xy HsvToXy(double hue, double saturation);
Xy RgbToXy(const Rgb & rgb);
Hsv RgbToHsv(const Rgb & rgb);
Hsv HslToHsv(double hue, double saturation, double lightness);
std::optional<Rgb> HexToRgb(const std::string & hex);
Rgb XyToRgb(const Xy & xy);
Hsv XyToHsv(const Xy & xy);
double XyToMireds(const Xy & xy);
Xy MiredsToXy(double mireds);

} // namespace m2m
