#include "keyboard_configurator/night_light.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace kb::cfg {

namespace {

constexpr double kPi = 3.14159265358979323846;

double smoothstep(double a, double b, double x) {
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

// Sunrise and sunset in minutes after UTC midnight (NOAA approximation, as
// hourbright uses).
void sunUtcMinutes(int year_day, double lat, double lon, double& rise, double& set) {
    const double g = 2.0 * kPi / 365.0 * year_day;
    const double eq = 229.18 * (0.000075 + 0.001868 * std::cos(g) - 0.032077 * std::sin(g) -
                                0.014615 * std::cos(2 * g) - 0.040849 * std::sin(2 * g));
    const double dec = 0.006918 - 0.399912 * std::cos(g) + 0.070257 * std::sin(g) -
                       0.006758 * std::cos(2 * g) + 0.000907 * std::sin(2 * g) -
                       0.002697 * std::cos(3 * g) + 0.00148 * std::sin(3 * g);
    const double phi = lat * kPi / 180.0;
    const double x = std::cos(90.833 * kPi / 180.0) / (std::cos(phi) * std::cos(dec)) -
                     std::tan(phi) * std::tan(dec);
    const double ha = std::clamp(std::acos(std::clamp(x, -1.0, 1.0)) * 180.0 / kPi, 1.0, 179.0);
    rise = 720.0 - 4.0 * (lon + ha) - eq;
    set = 720.0 - 4.0 * (lon - ha) - eq;
}

std::time_t utcMidnight(std::time_t now) {
    std::tm local{};
    ::localtime_r(&now, &local);
    std::tm utc{};
    utc.tm_year = local.tm_year;
    utc.tm_mon = local.tm_mon;
    utc.tm_mday = local.tm_mday;
    return ::timegm(&utc);
}

}  // namespace

void NightLight::configure(const NightConfig& config) {
    config_ = config;
    config_.temperature = std::clamp(config_.temperature, 1500.0, 6500.0);
    config_.dim = std::clamp(config_.dim, 0.2, 1.0);
    config_.fade_minutes = std::clamp(config_.fade_minutes, 1.0, 240.0);
    lat_ = config.latitude;
    lon_ = config.longitude;
    location_source_ = lat_ && lon_ ? "config" : "";
    if (!lat_ || !lon_) {
        // hourbright keeps the location it learned (GeoClue, KDE) here.
        const char* state = std::getenv("XDG_STATE_HOME");
        const char* home = std::getenv("HOME");
        const std::string path = state && *state ? std::string(state) + "/hourbright/location"
                                                 : std::string(home ? home : "") + "/.local/state/hourbright/location";
        std::ifstream in(path);
        double lat = 0, lon = 0;
        if (in >> lat >> lon && std::fabs(lat) <= 90 && std::fabs(lon) <= 180 && (lat != 0 || lon != 0)) {
            lat_ = lat;
            lon_ = lon;
            location_source_ = "hourbright";
        }
    }
}

bool NightLight::sunTimes(std::time_t now, std::time_t& sunrise, std::time_t& sunset) const {
    if (!lat_ || !lon_) {
        std::tm local{};
        ::localtime_r(&now, &local);
        local.tm_hour = 6;
        local.tm_min = 30;
        local.tm_sec = 0;
        sunrise = std::mktime(&local);
        local.tm_hour = 18;
        sunset = std::mktime(&local);
        return false;
    }
    std::tm local{};
    ::localtime_r(&now, &local);
    double rise = 0, set = 0;
    sunUtcMinutes(local.tm_yday, *lat_, *lon_, rise, set);
    const std::time_t base = utcMidnight(now);
    sunrise = base + static_cast<std::time_t>(rise * 60.0);
    sunset = base + static_cast<std::time_t>(set * 60.0);
    return true;
}

double NightLight::strength(std::time_t now) const {
    if (config_.mode == "on") return 1.0;
    if (config_.mode != "auto") return 0.0;
    std::time_t rise = 0, set = 0;
    sunTimes(now, rise, set);
    const double half = config_.fade_minutes * 30.0;  // seconds either side
    const double t = static_cast<double>(now);
    // Before noon only dawn matters; after it, only dusk.
    if (t < 0.5 * (static_cast<double>(rise) + static_cast<double>(set))) {
        return 1.0 - smoothstep(rise - half, rise + half, t);
    }
    return smoothstep(set - half, set + half, t);
}

void NightLight::kelvinToRgb(double kelvin, double out[3]) {
    // Tanner Helland's fit to the blackbody locus.
    const double t = std::clamp(kelvin, 1000.0, 40000.0) / 100.0;
    double r, g, b;
    if (t <= 66) {
        r = 255;
        g = 99.4708025861 * std::log(t) - 161.1195681661;
        b = t <= 19 ? 0 : 138.5177312231 * std::log(t - 10) - 305.0447927307;
    } else {
        r = 329.698727446 * std::pow(t - 60, -0.1332047592);
        g = 288.1221695283 * std::pow(t - 60, -0.0755148492);
        b = 255;
    }
    r = std::clamp(r, 0.0, 255.0);
    g = std::clamp(g, 0.0, 255.0);
    b = std::clamp(b, 0.0, 255.0);
    const double m = std::max({r, g, b, 1.0});
    out[0] = r / m;
    out[1] = g / m;
    out[2] = b / m;
}

void NightLight::multipliers(double s, double out[3]) const {
    double warm[3];
    kelvinToRgb(config_.temperature, warm);
    const double dim = 1.0 - (1.0 - config_.dim) * s;
    for (int i = 0; i < 3; ++i) out[i] = (1.0 + (warm[i] - 1.0) * s) * dim;
}

std::string NightLight::describe(std::time_t now) const {
    if (config_.mode == "off") return "off";
    char buf[160];
    std::time_t rise = 0, set = 0;
    const bool located = sunTimes(now, rise, set);
    std::tm r{}, s{};
    ::localtime_r(&rise, &r);
    ::localtime_r(&set, &s);
    std::snprintf(buf, sizeof buf, "%s %.0f%% (%.0f K), sunrise %02d:%02d, sunset %02d:%02d%s",
                  config_.mode.c_str(), strength(now) * 100.0, config_.temperature, r.tm_hour, r.tm_min,
                  s.tm_hour, s.tm_min,
                  located ? (" (location from " + location_source_ + ")").c_str() : " (fixed hours: no location)");
    return buf;
}

}  // namespace kb::cfg
