#include "tablet.h"
#include "config.h"
#include <setupapi.h>
#include <memory>
#include <cstring>

// Some toolchains (older MinGW-w64) ship a reduced hidusage.h.
#ifndef HID_USAGE_PAGE_GENERIC
#define HID_USAGE_PAGE_GENERIC              ((USAGE)0x01)
#endif
#ifndef HID_USAGE_PAGE_DIGITIZER
#define HID_USAGE_PAGE_DIGITIZER            ((USAGE)0x0D)
#endif
#ifndef HID_USAGE_PAGE_BUTTON
#define HID_USAGE_PAGE_BUTTON               ((USAGE)0x09)
#endif
#ifndef HID_USAGE_GENERIC_X
#define HID_USAGE_GENERIC_X                 ((USAGE)0x30)
#endif
#ifndef HID_USAGE_GENERIC_Y
#define HID_USAGE_GENERIC_Y                 ((USAGE)0x31)
#endif
#ifndef HID_USAGE_GENERIC_Z
#define HID_USAGE_GENERIC_Z                 ((USAGE)0x32)
#endif
#ifndef HID_USAGE_DIGITIZER_DIGITIZER
#define HID_USAGE_DIGITIZER_DIGITIZER       ((USAGE)0x01)
#endif
#ifndef HID_USAGE_DIGITIZER_PEN
#define HID_USAGE_DIGITIZER_PEN             ((USAGE)0x02)
#endif
#ifndef HID_USAGE_DIGITIZER_LIGHT_PEN
#define HID_USAGE_DIGITIZER_LIGHT_PEN       ((USAGE)0x03)
#endif
#ifndef HID_USAGE_DIGITIZER_TIP_PRESSURE
#define HID_USAGE_DIGITIZER_TIP_PRESSURE    ((USAGE)0x30)
#endif
#ifndef HID_USAGE_DIGITIZER_IN_RANGE
#define HID_USAGE_DIGITIZER_IN_RANGE        ((USAGE)0x32)
#endif
#ifndef HID_USAGE_DIGITIZER_INVERT
#define HID_USAGE_DIGITIZER_INVERT          ((USAGE)0x3C)
#endif
#ifndef HID_USAGE_DIGITIZER_TIP_SWITCH
#define HID_USAGE_DIGITIZER_TIP_SWITCH      ((USAGE)0x42)
#endif
#ifndef HID_USAGE_DIGITIZER_BARREL_SWITCH
#define HID_USAGE_DIGITIZER_BARREL_SWITCH   ((USAGE)0x44)
#endif
#ifndef HID_USAGE_DIGITIZER_ERASER
#define HID_USAGE_DIGITIZER_ERASER          ((USAGE)0x45)
#endif

#ifdef _MSC_VER
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")
#endif

namespace gtd {

// ------------------------------------------------------------------ caps json
Json TabletCaps::toJson() const {
    Json j = Json::MakeObject();
    j.set("valid", valid);
    j.set("usesReportIds", usesReportIds);
    j.set("xMin", xMin); j.set("xMax", xMax);
    j.set("yMin", yMin); j.set("yMax", yMax);
    j.set("hasX", hasX); j.set("hasY", hasY);
    j.set("hasPressure", hasPressure);
    j.set("pressureMin", pressureCap.logicalMin);
    j.set("pressureMax", pressureCap.logicalMax);
    j.set("hasZ", hasZ); j.set("zMin", zMin); j.set("zMax", zMax);
    j.set("hasTipSwitch", hasTipSwitch);
    j.set("hasInRange", hasInRange);
    j.set("hasInvert", hasInvert);
    j.set("hasEraser", hasEraser);
    j.set("hasBarrel", hasBarrel);
    j.set("buttonCount", buttonCount);

    Json arr = Json::MakeArray();
    for (auto& c : allValueCaps) {
        Json o = Json::MakeObject();
        o.set("page", (unsigned)c.usagePage);
        o.set("usage", (unsigned)c.usage);
        o.set("link", (unsigned)c.linkCollection);
        o.set("reportId", (unsigned)c.reportId);
        o.set("min", c.logicalMin);
        o.set("max", c.logicalMax);
        o.set("bits", (unsigned)c.bitSize);
        arr.push(o);
    }
    j.set("values", arr);

    Json btns = Json::MakeArray();
    for (auto& b : buttonCaps) {
        Json o = Json::MakeObject();
        o.set("page", (unsigned)b.usagePage);
        o.set("link", (unsigned)b.linkCollection);
        o.set("maxUsage", (unsigned)b.maxUsage);
        btns.push(o);
    }
    j.set("buttons", btns);
    return j;
}

// ------------------------------------------------------------------ caps summary
static std::string CapsSummary(PHIDP_PREPARSED_DATA pp, const HIDP_CAPS& caps) {
    std::string s;

    USHORT vlen = caps.NumberInputValueCaps;
    if (vlen) {
        std::vector<HIDP_VALUE_CAPS> vc(vlen);
        if (HidP_GetValueCaps(HidP_Input, vc.data(), &vlen, pp) == HIDP_STATUS_SUCCESS) {
            s += "values: ";
            for (USHORT i = 0; i < vlen; ++i) {
                char b[64];
                snprintf(b, sizeof b, "%X.%X[%ld..%ld] ", (unsigned)vc[i].UsagePage,
                         (unsigned)vc[i].Range.UsageMin,
                         (long)vc[i].LogicalMin, (long)vc[i].LogicalMax);
                s += b;
            }
        }
    }
    USHORT blen = caps.NumberInputButtonCaps;
    if (blen) {
        std::vector<HIDP_BUTTON_CAPS> bc(blen);
        if (HidP_GetButtonCaps(HidP_Input, bc.data(), &blen, pp) == HIDP_STATUS_SUCCESS) {
            s += "buttons: ";
            for (USHORT i = 0; i < blen; ++i) {
                char b[64];
                snprintf(b, sizeof b, "%X.%X-%X ", bc[i].UsagePage, bc[i].Range.UsageMin, bc[i].Range.UsageMax);
                s += b;
            }
        }
    }
    return s;
}
// ------------------------------------------------------------------ enumerate
static std::string WideStringOf(HANDLE h, auto fn) {
    wchar_t buf[512] = {};
    if (fn(h, buf, sizeof buf)) return WstrToUtf8(buf);
    return std::string();
}

std::vector<TabletInfo> TabletDevice::Enumerate(bool digitizersOnly) {
    std::vector<TabletInfo> out;

    GUID hidGuid{};
    HidD_GetHidGuid(&hidGuid);

    HDEVINFO devs = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr,
                                         DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devs == INVALID_HANDLE_VALUE) {
        LOGE("SetupDiGetClassDevs failed (%lu)", GetLastError());
        return out;
    }

    for (DWORD index = 0;; ++index) {
        SP_DEVICE_INTERFACE_DATA did{};
        did.cbSize = sizeof(did);
        if (!SetupDiEnumDeviceInterfaces(devs, nullptr, &hidGuid, index, &did)) break;

        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(devs, &did, nullptr, 0, &needed, nullptr);
        if (needed == 0) continue;

        std::unique_ptr<BYTE[]> buffer(new BYTE[needed]);
        auto* detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(buffer.get());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        SP_DEVINFO_DATA devInfo{};
        devInfo.cbSize = sizeof(devInfo);
        if (!SetupDiGetDeviceInterfaceDetailW(devs, &did, detail, needed, &needed, &devInfo))
            continue;

        TabletInfo ti;
        ti.path = detail->DevicePath;
        ti.pathUtf8 = WstrToUtf8(ti.path);

        HANDLE h = CreateFileW(ti.path.c_str(), GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            h = CreateFileW(ti.path.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        }
        if (h == INVALID_HANDLE_VALUE) continue;

        HIDD_ATTRIBUTES attr{};
        attr.Size = sizeof(attr);
        if (HidD_GetAttributes(h, &attr)) {
            ti.vid = attr.VendorID;
            ti.pid = attr.ProductID;
            ti.version = attr.VersionNumber;
        }
        ti.product      = WideStringOf(h, HidD_GetProductString);
        ti.manufacturer = WideStringOf(h, HidD_GetManufacturerString);
        ti.serial       = WideStringOf(h, HidD_GetSerialNumberString);

        PHIDP_PREPARSED_DATA pp = nullptr;
        if (HidD_GetPreparsedData(h, &pp)) {
            HIDP_CAPS caps{};
            if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS) {
                ti.capsSummary = CapsSummary(pp, caps);
                {
                    auto vmax = [&](USAGE page, USAGE usage, int fallback) -> int {
                        USHORT n = 0;
                        HidP_GetSpecificValueCaps(HidP_Input, page, 0, usage, nullptr, &n, pp);
                        if (!n) return fallback;
                        HIDP_VALUE_CAPS one{};
                        USHORT len = 1;
                        if (HidP_GetSpecificValueCaps(HidP_Input, page, 0, usage, &one, &len, pp)
                                == HIDP_STATUS_SUCCESS)
                            return (int)one.LogicalMax;
                        return fallback;
                    };
                    ti.xMax = vmax(HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_X, 0);
                    ti.yMax = vmax(HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_Y, 0);
                    ti.pressureMax = vmax(HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_TIP_PRESSURE, 0);
                    ti.hasTilt = vmax(HID_USAGE_PAGE_DIGITIZER, 0x3D, -1) >= 0;
                }
                ti.usagePage = caps.UsagePage;
                ti.usage = caps.Usage;
                ti.inputReportLen = caps.InputReportByteLength;
                ti.isDigitizer = (caps.UsagePage == HID_USAGE_PAGE_DIGITIZER);
                ti.isPen = ti.isDigitizer &&
                           (caps.Usage == HID_USAGE_DIGITIZER_PEN ||
                            caps.Usage == HID_USAGE_DIGITIZER_DIGITIZER ||
                            caps.Usage == HID_USAGE_DIGITIZER_LIGHT_PEN);
            }
            HidD_FreePreparsedData(pp);
        }
        CloseHandle(h);

        if (digitizersOnly && !ti.isDigitizer) continue;
        out.push_back(std::move(ti));
    }

    SetupDiDestroyDeviceInfoList(devs);
    return out;
}

// ------------------------------------------------------------------ select
bool TabletDevice::MatchSelect(const std::vector<TabletInfo>& all,
                               const DeviceSettings& cfg,
                               TabletInfo* out, std::string* reason) {
    if (all.empty()) {
        if (reason) *reason = "no HID device present";
        return false;
    }

    if (cfg.mode == "vidpid" || cfg.mode == "path") {
        for (auto& t : all) {
            if (cfg.mode == "vidpid" && t.vid == cfg.vid && t.pid == cfg.pid) { *out = t; return true; }
            if (cfg.mode == "path" && !cfg.pathContains.empty() &&
                ToLower(t.pathUtf8).find(ToLower(cfg.pathContains)) != std::string::npos) {
                *out = t; return true;
            }
        }
        if (reason) *reason = "configured tablet not present";
        return false;
    }

    // auto: prefer a pen/digitizer collection, then anything that looks like a tablet
    const TabletInfo* best = nullptr;
    int bestScore = -1;
    for (auto& t : all) {
        int score = 0;
        if (t.isPen) score = 100;
        else if (t.isDigitizer) score = 70;
        if (t.isDigitizer) {
            // prefer the full resolution / tilt capable pen collection
            if (t.hasTilt) score += 15;
            if (t.xMax >= 16384) score += 12;
            if (t.pressureMax >= 8192) score += 8;
        }
        else {
            std::string p = ToLower(t.product);
            if (p.find("pen") != std::string::npos || p.find("tablet") != std::string::npos ||
                p.find("stylus") != std::string::npos || p.find("digitizer") != std::string::npos)
                score = 40;
            else continue;
        }
        if (score > bestScore) { bestScore = score; best = &t; }
    }
    if (!best) {
        if (reason) *reason = "no digitizer HID collection found";
        return false;
    }
    *out = *best;
    return true;
}

// ------------------------------------------------------------------ open
bool TabletDevice::Open(const TabletInfo& info, std::string* err) {
    Close();
    info_ = info;

    handle_ = CreateFileW(info.path.c_str(), GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) {
        handle_ = CreateFileW(info.path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    }
    if (handle_ == INVALID_HANDLE_VALUE) {
        if (err) *err = Format("CreateFile failed (%lu)", GetLastError());
        return false;
    }

    if (!HidD_GetPreparsedData(handle_, &pp_)) {
        if (err) *err = "HidD_GetPreparsedData failed";
        Close();
        return false;
    }
    if (HidP_GetCaps(pp_, &hidCaps_) != HIDP_STATUS_SUCCESS) {
        if (err) *err = "HidP_GetCaps failed";
        Close();
        return false;
    }
    if (!ParseCaps()) {
        if (err) *err = "no usable pen axes in the HID report descriptor";
        Close();
        return false;
    }

    readEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!readEvent_) {
        if (err) *err = "CreateEvent failed";
        Close();
        return false;
    }
    ov_ = {};
    ov_.hEvent = readEvent_;

    HidD_SetNumInputBuffers(handle_, 32);
    HidD_FlushQueue(handle_);

    reportBufLen_ = (int)hidCaps_.InputReportByteLength;
    if (reportBufLen_ < 8) reportBufLen_ = 64;
    reportBufLen_ += 1;

    seq_ = 0;
    lastX_ = -1;
    lastY_ = -1;
    return true;
}

void TabletDevice::Close() {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CancelIoEx(handle_, nullptr);
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
    if (readEvent_) { CloseHandle(readEvent_); readEvent_ = nullptr; }
    if (pp_) { HidD_FreePreparsedData(pp_); pp_ = nullptr; }
    caps_ = TabletCaps{};
}

// ------------------------------------------------------------------ caps
static bool GetValueCap(PHIDP_PREPARSED_DATA pp, USAGE page, USAGE usage, ValueCap* out) {
    USHORT len = 0;
    (void)HidP_GetSpecificValueCaps(HidP_Input, (USAGE)page, 0, (USAGE)usage, nullptr, &len, pp);
    if (len == 0) return false;

    std::vector<HIDP_VALUE_CAPS> caps(len);
    bool found = false;
    if (HidP_GetSpecificValueCaps(HidP_Input, (USAGE)page, 0, (USAGE)usage, caps.data(), &len, pp)
            == HIDP_STATUS_SUCCESS && len > 0) {
        out->usagePage      = caps[0].UsagePage;
        out->usage          = caps[0].Range.UsageMin;
        out->linkCollection = caps[0].LinkCollection;
        out->reportId       = caps[0].ReportID;
        out->logicalMin     = caps[0].LogicalMin;
        out->logicalMax     = caps[0].LogicalMax;
        out->bitSize        = caps[0].BitSize;
        found = true;
    }
    return found;
}

bool TabletDevice::ParseCaps() {
    TabletCaps& c = caps_;
    c = TabletCaps{};

    USHORT vlen = hidCaps_.NumberInputValueCaps;
    if (vlen) {
        std::vector<HIDP_VALUE_CAPS> vc(vlen);
        if (HidP_GetValueCaps(HidP_Input, vc.data(), &vlen, pp_) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < vlen; ++i) {
                ValueCap v;
                v.usagePage      = vc[i].UsagePage;
                v.usage          = vc[i].Range.UsageMin;
                v.linkCollection = vc[i].LinkCollection;
                v.reportId       = vc[i].ReportID;
                v.logicalMin     = vc[i].LogicalMin;
                v.logicalMax     = vc[i].LogicalMax;
                v.bitSize        = vc[i].BitSize;
                c.allValueCaps.push_back(v);
                if (v.reportId != 0) c.usesReportIds = true;
            }
        }
    }

    USHORT blen = hidCaps_.NumberInputButtonCaps;
    if (blen) {
        std::vector<HIDP_BUTTON_CAPS> bc(blen);
        if (HidP_GetButtonCaps(HidP_Input, bc.data(), &blen, pp_) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < blen; ++i) {
                ButtonCap b;
                b.usagePage      = bc[i].UsagePage;
                b.linkCollection = bc[i].LinkCollection;
                b.reportId       = bc[i].ReportID;
                b.minUsage       = bc[i].Range.UsageMin;
                b.maxUsage       = bc[i].Range.UsageMax;
                c.buttonCaps.push_back(b);
                if (b.usagePage == HID_USAGE_PAGE_BUTTON && b.maxUsage > c.buttonCount)
                    c.buttonCount = b.maxUsage;
            }
        }
    }

    if (GetValueCap(pp_, HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_X, &c.xCap)) {
        c.hasX = true; c.xMin = c.xCap.logicalMin; c.xMax = c.xCap.logicalMax;
    }
    if (GetValueCap(pp_, HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_Y, &c.yCap)) {
        c.hasY = true; c.yMin = c.yCap.logicalMin; c.yMax = c.yCap.logicalMax;
    }
    if (GetValueCap(pp_, HID_USAGE_PAGE_GENERIC, HID_USAGE_GENERIC_Z, &c.zCap)) {
        c.hasZ = true; c.zMin = c.zCap.logicalMin; c.zMax = c.zCap.logicalMax;
    }

    if (GetValueCap(pp_, HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_TIP_PRESSURE, &c.pressureCap)) {
        c.hasPressure = true;
    } else if (c.hasZ && c.zMax > c.zMin + 10) {
        c.pressureCap = c.zCap;
        c.hasPressure = true;
    }

    c.hasTipSwitch = GetValueCap(pp_, HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_TIP_SWITCH, &c.tipSwitchCap);
    c.hasInRange   = GetValueCap(pp_, HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_IN_RANGE, &c.inRangeCap);
    c.hasInvert    = GetValueCap(pp_, HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_INVERT, &c.invertCap);
    c.hasEraser    = GetValueCap(pp_, HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_ERASER, &c.eraserCap);
    c.hasBarrel    = GetValueCap(pp_, HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_BARREL_SWITCH, &c.barrelCap);

    // Many tablets encode the pen state as *button* usages of the digitizer page
    // (TipSwitch 0x42, InRange 0x32, Barrel 0x44, Eraser 0x45, Invert 0x3C)
    // instead of 1-bit value fields.
    auto hasPageButton = [&](unsigned page, unsigned usage) {
        for (auto& b : c.buttonCaps) {
            if (b.usagePage == page && usage >= b.minUsage && usage <= b.maxUsage) return true;
        }
        return false;
    };
    c.tipSwitchIsButton = hasPageButton(HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_TIP_SWITCH);
    c.inRangeIsButton   = hasPageButton(HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_IN_RANGE);
    c.barrelIsButton    = hasPageButton(HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_BARREL_SWITCH);
    c.eraserIsButton    = hasPageButton(HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_ERASER) ||
                          hasPageButton(HID_USAGE_PAGE_DIGITIZER, HID_USAGE_DIGITIZER_INVERT);
    c.hasTipSwitch |= c.tipSwitchIsButton;
    c.hasInRange   |= c.inRangeIsButton;
    c.hasBarrel    |= c.barrelIsButton;
    c.hasEraser    |= c.eraserIsButton;

    c.valid = c.hasX && c.hasY;
    return c.valid;
}

// ------------------------------------------------------------------ read
int TabletDevice::Read(TabletSample& out, int timeoutMs) {
    if (handle_ == INVALID_HANDLE_VALUE) return -1;

    std::vector<uint8_t> buf((size_t)reportBufLen_, 0);
    DWORD read = 0;
    ResetEvent(readEvent_);
    ov_.Offset = 0;
    ov_.OffsetHigh = 0;

    BOOL ok = ReadFile(handle_, buf.data(), (DWORD)buf.size(), &read, &ov_);
    if (!ok) {
        DWORD err = GetLastError();
        if (err != ERROR_IO_PENDING) return -1;

        DWORD wait = WaitForSingleObject(readEvent_, (DWORD)timeoutMs);
        if (wait == WAIT_TIMEOUT) {
            CancelIoEx(handle_, &ov_);
            WaitForSingleObject(readEvent_, 200);
            DWORD ignored = 0;
            GetOverlappedResult(handle_, &ov_, &ignored, FALSE);
            return 0;
        }
        if (wait != WAIT_OBJECT_0) return -1;
        if (!GetOverlappedResult(handle_, &ov_, &read, FALSE)) return -1;
    }

    if (read == 0) return 0;

    lastReport_.assign((size_t)reportBufLen_, 0);
    memcpy(lastReport_.data(), buf.data(), read < (DWORD)reportBufLen_ ? read : (DWORD)reportBufLen_);

    Decode(buf.data(), read, out);
    out.seq = ++seq_;
    out.tick = GetTickCount64();
    return 1;
}

std::string TabletDevice::LastReportHex() const {
    std::string s;
    char b[4];
    for (size_t i = 0; i < lastReport_.size(); ++i) {
        if (i) s += ' ';
        snprintf(b, sizeof b, "%02X", lastReport_[i]);
        s += b;
    }
    return s;
}

static bool GetValue(PHIDP_PREPARSED_DATA pp, const ValueCap& cap,
                     const uint8_t* report, DWORD len, int* out) {
    if (!cap.bitSize) return false;
    ULONG value = 0;
    if (HidP_GetUsageValue(HidP_Input, cap.usagePage, cap.linkCollection, cap.usage,
                           &value, pp, (PCHAR)report, len) != HIDP_STATUS_SUCCESS)
        return false;
    *out = (int)value;
    return true;
}

void TabletDevice::Decode(const uint8_t* report, DWORD len, TabletSample& out) const {
    const TabletCaps& c = caps_;
    out = TabletSample{};

    int v = 0;
    bool have = false;

    out.x = lastX_;
    out.y = lastY_;
    if (c.hasX && GetValue(pp_, c.xCap, report, len, &v)) { out.x = v; have = true; }
    if (c.hasY && GetValue(pp_, c.yCap, report, len, &v)) { out.y = v; have = true; }
    if (have) { lastX_ = out.x; lastY_ = out.y; }

    if (c.hasPressure && GetValue(pp_, c.pressureCap, report, len, &v)) out.pressure = v;
    if (c.hasZ && GetValue(pp_, c.zCap, report, len, &v)) out.z = v;

    if (c.hasTipSwitch && GetValue(pp_, c.tipSwitchCap, report, len, &v)) out.tip = v != 0;
    if (c.hasInRange && GetValue(pp_, c.inRangeCap, report, len, &v)) out.inRange = v != 0;
    if (c.hasInvert && GetValue(pp_, c.invertCap, report, len, &v)) out.eraser = v != 0;
    if (!out.eraser && c.hasEraser && GetValue(pp_, c.eraserCap, report, len, &v)) out.eraser = v != 0;
    if (c.hasBarrel && GetValue(pp_, c.barrelCap, report, len, &v)) out.barrel = v != 0;

    for (auto& bc : c.buttonCaps) {
        USAGE list[64] = {};
        ULONG count = 64;
        if (HidP_GetUsages(HidP_Input, bc.usagePage, bc.linkCollection, list, &count,
                           pp_, (PCHAR)report, len) != HIDP_STATUS_SUCCESS)
            continue;

        for (ULONG i = 0; i < count; ++i) {
            USAGE u = list[i];
            if (bc.usagePage == HID_USAGE_PAGE_BUTTON) {
                if (u >= 1 && u <= 32) out.buttons |= (1u << (u - 1));
            } else if (bc.usagePage == HID_USAGE_PAGE_DIGITIZER) {
                switch (u) {
                    case HID_USAGE_DIGITIZER_TIP_SWITCH:    out.tip = true; break;
                    case HID_USAGE_DIGITIZER_IN_RANGE:      out.inRange = true; break;
                    case HID_USAGE_DIGITIZER_BARREL_SWITCH: out.barrel = true; break;
                    case HID_USAGE_DIGITIZER_ERASER:
                    case HID_USAGE_DIGITIZER_INVERT:        out.eraser = true; break;
                    default: break;
                }
            }
        }
    }

    // Devices without an explicit TipSwitch usage report the tip as button 1.
    if (!c.hasTipSwitch && c.buttonCount > 0) out.tip = (out.buttons & 1u) != 0;
    if (!c.hasInRange) out.inRange = true;
}

} // namespace gtd
