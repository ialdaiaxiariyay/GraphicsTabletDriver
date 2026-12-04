// Persistent configuration + thread-safe access.
#pragma once

#include "common.h"
#include "json.h"
#include <mutex>
#include <functional>

namespace gtd {

struct WebSettings {
    bool        enabled = true;
    int         port    = GTD_DEFAULT_PORT;   // 10240 by default, configurable
    std::string bind    = "127.0.0.1";
};

struct DeviceSettings {
    std::string mode         = "auto";   // auto | vidpid | path
    unsigned    vid          = 0;
    unsigned    pid          = 0;
    std::string pathContains;
    int         reconnectMs  = 1000;
};

struct MappingSettings {
    std::string monitor   = "all";       // "all" or "0".."n"
    double      left = 0.0, top = 0.0, right = 1.0, bottom = 1.0; // fractions of target area
    bool        flipX = false, flipY = false;
    bool        leftHanded = false;
};

struct PenSettings {
    bool        pressureAuto = true;     // use the device's logical pressure range
    int         pressureMin = 0;         // raw pressure at which the stroke starts
    int         pressureMax = 4095;      // raw pressure at full stroke
    double      curve       = 1.0;       // >1 = softer, <1 = harder
    double      smooth      = 0.0;       // 0..0.95 smoothing
    std::string mode        = "absolute";// absolute | relative
    std::string inject      = "pen";     // pen | mouse | both
};

struct ButtonBinding {
    int         index  = 0;              // 1-based HID button index
    std::string action = "none";         // mouse:left | mouse:right | mouse:middle |
                                         // key:ctrl+z | key:ctrl+shift+n | none
    // runtime
    bool        wasDown = false;
};

struct WheelSettings {
    std::string source = "z";            // z | buttons | none
    std::string mode   = "scroll";       // scroll | zoom | volume | brush | none
    int         step   = 3;
    bool        invert = false;
};

struct Config {
    WebSettings  web;
    DeviceSettings device;
    MappingSettings mapping;
    PenSettings  pen;
    WheelSettings wheel;
    std::vector<ButtonBinding> buttons;
    bool         verbose = false;

    Json toJson() const;
    bool fromJson(const Json& j, std::string* err);
};

// ---------------------------------------------------------------- manager
class ConfigManager {
public:
    static ConfigManager& Inst();

    void SetPath(const std::wstring& p);
    std::wstring Path() const;

    bool Load(std::string* err);
    bool Save(std::string* err);

    Config Get() const;
    void   Set(const Config& c);
    void   Mutate(const std::function<void(Config&)>& fn, bool persist = true);

private:
    ConfigManager() = default;
    mutable std::mutex mu_;
    Config cfg_;
    std::wstring path_;
};

} // namespace gtd
