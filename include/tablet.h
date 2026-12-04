// HID tablet discovery, capability parsing and report decoding.
#pragma once

#include "common.h"
#include "config.h"
#include <hidsdi.h>
#include <hidpi.h>
#include <hidusage.h>
#include <string>
#include <vector>

namespace gtd {

// ---------------------------------------------------------------- device info
struct TabletInfo {
    std::wstring path;
    std::string  pathUtf8;
    unsigned     vid = 0, pid = 0, version = 0;
    std::string  product, manufacturer, serial;
    unsigned     usagePage = 0, usage = 0;
    int          inputReportLen = 0;
    bool         isDigitizer = false;
    bool         isPen = false;
    std::string  capsSummary;   // human readable usage/button summary (debug UI)
    // detail used to pick the best collection of a multi-collection tablet
    int          xMax = 0;
    int          yMax = 0;
    int          pressureMax = 0;
    bool         hasTilt = false;
};

// ---------------------------------------------------------------- capabilities
struct ValueCap {
    unsigned short usagePage = 0;
    unsigned short usage = 0;
    unsigned short linkCollection = 0;
    unsigned short reportId = 0;
    int            logicalMin = 0;
    int            logicalMax = 0;
    unsigned       bitSize = 0;
};

struct ButtonCap {
    unsigned short usagePage = 0;
    unsigned short linkCollection = 0;
    unsigned short reportId = 0;
    unsigned       minUsage = 0;
    unsigned       maxUsage = 0;
};

struct TabletCaps {
    bool     valid = false;
    bool     usesReportIds = false;

    bool     hasX = false, hasY = false, hasPressure = false, hasZ = false;
    int      xMin = 0, xMax = 4095;
    int      yMin = 0, yMax = 4095;
    int      zMin = 0, zMax = 0;

    ValueCap xCap, yCap, pressureCap, zCap, inRangeCap, tipSwitchCap, invertCap, eraserCap, barrelCap;

    bool     hasTipSwitch = false;
    bool     hasInvert = false;
    bool     hasEraser = false;
    bool     hasInRange = false;
    bool     hasBarrel = false;

    // pen state delivered as digitizer-page button usages instead of 1-bit values
    bool     tipSwitchIsButton = false;
    bool     inRangeIsButton = false;
    bool     barrelIsButton = false;
    bool     eraserIsButton = false;

    std::vector<ButtonCap> buttonCaps;
    std::vector<ValueCap>  allValueCaps;   // for the debug page
    unsigned buttonCount = 0;              // highest button usage seen

    Json toJson() const;
};

// ---------------------------------------------------------------- sample
struct TabletSample {
    int      x = 0, y = 0;
    int      pressure = 0;
    int      z = 0;
    bool     tip = false;
    bool     inRange = false;
    bool     eraser = false;
    bool     barrel = false;
    unsigned buttons = 0;        // bitmask, bit0 = button usage 1
    uint64_t seq = 0;
    uint64_t tick = 0;
};

// ---------------------------------------------------------------- device
class TabletDevice {
public:
    TabletDevice() = default;
    ~TabletDevice() { Close(); }

    TabletDevice(const TabletDevice&) = delete;
    TabletDevice& operator=(const TabletDevice&) = delete;

    // Enumerate every present HID collection (optionally digitizers only).
    static std::vector<TabletInfo> Enumerate(bool digitizersOnly);

    // Pick the device to drive, honouring the configuration.
    static bool MatchSelect(const std::vector<TabletInfo>& all,
                            const DeviceSettings& cfg,
                            TabletInfo* out, std::string* reason);

    bool Open(const TabletInfo& info, std::string* err);
    void Close();
    bool IsOpen() const { return handle_ != INVALID_HANDLE_VALUE; }

    // Blocking read with timeout. Returns:
    //   1 -> a decoded sample
    //   0 -> timeout, no data
    //  -1 -> device lost / fatal error (caller should reopen)
    int  Read(TabletSample& out, int timeoutMs);

    const TabletInfo& Info() const { return info_; }
    const TabletCaps& Caps() const { return caps_; }
    std::string LastReportHex() const;

private:
    bool ParseCaps();
    void Decode(const uint8_t* report, DWORD len, TabletSample& out) const;

    HANDLE         handle_ = INVALID_HANDLE_VALUE;
    HANDLE         readEvent_ = nullptr;
    OVERLAPPED     ov_ = {};
    PHIDP_PREPARSED_DATA pp_ = nullptr;
    HIDP_CAPS      hidCaps_ = {};
    TabletInfo     info_;
    TabletCaps     caps_;
    std::vector<uint8_t> lastReport_;
    uint64_t       seq_ = 0;
    int            reportBufLen_ = 0;
    mutable int    lastX_ = -1;
    mutable int    lastY_ = -1;
};

} // namespace gtd
