#include "ColorMath.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace m2m {

namespace {

double Round4(double value)
{
    return JsRound(value * 10000) / 10000;
}

double Linearize(double value)
{
    return value > 0.04045 ? std::pow((value + 0.055) / 1.055, 2.4) : value / 12.92;
}

// Wide RGB D65 矩阵,需要线性 RGB。
Xy LinearRgbToXy(const Rgb & rgb)
{
    const double X   = rgb.r * 0.664511 + rgb.g * 0.154324 + rgb.b * 0.162028;
    const double Y   = rgb.r * 0.283881 + rgb.g * 0.668433 + rgb.b * 0.047685;
    const double Z   = rgb.r * 0.000088 + rgb.g * 0.07231 + rgb.b * 0.986039;
    const double sum = X + Y + Z;
    if (sum == 0)
    {
        return { 0, 0 };
    }
    return { Round4(X / sum), Round4(Y / sum) };
}

} // namespace

double JsRound(double value)
{
    return std::floor(value + 0.5);
}

double Clamp(double value, double min, double max)
{
    return std::min(max, std::max(min, value));
}

Rgb HsvToRgb(double hue, double saturation, double value)
{
    const double h = std::fmod(std::fmod(hue, 360) + 360, 360) / 360 * 6;
    const double s = Clamp(saturation, 0, 100) / 100;
    const double v = Clamp(value, 0, 100) / 100;
    const double i = std::floor(h);
    const double f = h - i;
    const double p = v * (1 - s);
    const double q = v * (1 - f * s);
    const double t = v * (1 - (1 - f) * s);
    switch (static_cast<int>(i) % 6)
    {
    case 0:
        return { v, t, p };
    case 1:
        return { q, v, p };
    case 2:
        return { p, v, t };
    case 3:
        return { p, q, v };
    case 4:
        return { t, p, v };
    default:
        return { v, p, q };
    }
}

Xy HsvToXy(double hue, double saturation)
{
    return RgbToXy(HsvToRgb(hue, saturation));
}

Xy RgbToXy(const Rgb & rgb)
{
    return LinearRgbToXy({ Linearize(rgb.r), Linearize(rgb.g), Linearize(rgb.b) });
}

Hsv RgbToHsv(const Rgb & rgb)
{
    const double max   = std::max({ rgb.r, rgb.g, rgb.b });
    const double min   = std::min({ rgb.r, rgb.g, rgb.b });
    const double delta = max - min;
    double hue;
    if (delta == 0)
    {
        hue = 0;
    }
    else if (max == rgb.r)
    {
        hue = (rgb.g - rgb.b + delta * (rgb.g < rgb.b ? 6 : 0)) / (6 * delta);
    }
    else if (max == rgb.g)
    {
        hue = (rgb.b - rgb.r + delta * 2) / (6 * delta);
    }
    else
    {
        hue = (rgb.r - rgb.g + delta * 4) / (6 * delta);
    }
    return { Round4(hue * 360), Round4(max == 0 ? 0 : (delta / max) * 100), Round4(max * 100) };
}

Hsv HslToHsv(double hue, double saturation, double lightness)
{
    const double value = (saturation * std::min(lightness, 100 - lightness)) / 100 + lightness;
    return { hue, value == 0 ? 0 : Round4(200 * (1 - lightness / value)), Round4(value) };
}

std::optional<Rgb> HexToRgb(const std::string & hex)
{
    size_t start = 0;
    size_t end   = hex.size();
    while (start < end && isspace(static_cast<unsigned char>(hex[start])) != 0)
    {
        start++;
    }
    while (end > start && isspace(static_cast<unsigned char>(hex[end - 1])) != 0)
    {
        end--;
    }
    if (start < end && hex[start] == '#')
    {
        start++;
    }
    if (end - start != 6)
    {
        return std::nullopt;
    }
    unsigned value = 0;
    for (size_t i = start; i < end; i++)
    {
        const unsigned char digit = static_cast<unsigned char>(hex[i]);
        if (isxdigit(digit) == 0)
        {
            return std::nullopt;
        }
        value = value * 16 + static_cast<unsigned>(isdigit(digit) != 0 ? digit - '0' : tolower(digit) - 'a' + 10);
    }
    return Rgb{ ((value >> 16) & 255) / 255.0, ((value >> 8) & 255) / 255.0, (value & 255) / 255.0 };
}

Rgb XyToRgb(const Xy & xy)
{
    const double z = 1 - xy.x - xy.y;
    const double Y = 1;
    const double X = (Y / xy.y) * xy.x;
    const double Z = (Y / xy.y) * z;
    double r       = X * 1.656492 - Y * 0.354851 - Z * 0.255038;
    double g       = -X * 0.707196 + Y * 1.655397 + Z * 0.036152;
    double b       = X * 0.051713 - Y * 0.121364 + Z * 1.01153;
    // 按比例缩回范围内,直接截断会偏色。
    const double max = std::max({ r, g, b });
    if (max > 1)
    {
        r /= max;
        g /= max;
        b /= max;
    }
    const auto sane = [](double value) { return std::isnan(value) || value < 0 ? 0 : value; };
    return { sane(r), sane(g), sane(b) };
}

Hsv XyToHsv(const Xy & xy)
{
    return RgbToHsv(XyToRgb(xy));
}

double XyToMireds(const Xy & xy)
{
    const double n      = (xy.x - 0.332) / (0.1858 - xy.y);
    const double kelvin = std::fabs(437 * std::pow(n, 3) + 3601 * std::pow(n, 2) + 6861 * n + 5517);
    return JsRound(1e6 / kelvin);
}

Xy MiredsToXy(double mireds)
{
    const double kelvin = Clamp(1e6 / mireds, 1667, 25000);
    const double k2     = kelvin * kelvin;
    const double k3     = k2 * kelvin;
    const double x      = kelvin <= 4000 ? -0.2661239e9 / k3 - 0.2343589e6 / k2 + (0.8776956e3 / kelvin + 0.17991)
                                         : -3.0258469e9 / k3 + 2.1070379e6 / k2 + (0.2226347e3 / kelvin + 0.24039);
    const double x2     = x * x;
    const double x3     = x2 * x;
    double y;
    if (kelvin <= 2222)
    {
        y = -1.1063814 * x3 - 1.3481102 * x2 + 2.18555832 * x - 0.20219683;
    }
    else if (kelvin <= 4000)
    {
        y = -0.9549476 * x3 - 1.37418593 * x2 + 2.09137015 * x - 0.16748867;
    }
    else
    {
        y = 3.081758 * x3 - 5.8733867 * x2 + 3.75112997 * x - 0.37001483;
    }
    return { Round4(x), Round4(y) };
}

} // namespace m2m
