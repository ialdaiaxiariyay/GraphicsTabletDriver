#include "inject.h"
#include <cmath>
#include <cstring>

namespace gtd {

// ---------------------------------------------------------------- synthetic pen API
typedef HSYNTHETICPOINTERDEVICE(WINAPI* PFN_CreateSyntheticPointerDevice)(
        POINTER_INPUT_TYPE, ULONG, POINTER_FEEDBACK_MODE);
typedef BOOL(WINAPI* PFN_InjectSyntheticPointerInput)(
        HSYNTHETICPOINTERDEVICE, const POINTER_TYPE_INFO*, UINT32);
typedef void(WINAPI* PFN_DestroySyntheticPointerDevice)(HSYNTHETICPOINTERDEVICE);

static PFN_CreateSyntheticPointerDevice  pCreateSyntheticPointerDevice = nullptr;
static PFN_InjectSyntheticPointerInput   pInjectSyntheticPointerInput = nullptr;
static PFN_DestroySyntheticPointerDevice pDestroySyntheticPointerDevice = nullptr;

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
#endif

static void LoadPointerApi() {
    static bool once = false;
    if (once) return;
    once = true;
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (!u32) return;
    pCreateSyntheticPointerDevice  = (PFN_CreateSyntheticPointerDevice)GetProcAddress(u32, "CreateSyntheticPointerDevice");
    pInjectSyntheticPointerInput   = (PFN_InjectSyntheticPointerInput)GetProcAddress(u32, "InjectSyntheticPointerInput");
    pDestroySyntheticPointerDevice = (PFN_DestroySyntheticPointerDevice)GetProcAddress(u32, "DestroySyntheticPointerDevice");
    LOGD("pointer api: create=%p inject=%p", (void*)pCreateSyntheticPointerDevice, (void*)pInjectSyntheticPointerInput);
}

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

static void EnableDpiAwareness() {
    static bool once = false;
    if (once) return;
    once = true;
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (!u32) return;
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
#endif
    typedef BOOL(WINAPI* PFN_SetProcessDpiAwarenessContext)(HANDLE);
    auto fn = (PFN_SetProcessDpiAwarenessContext)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
    if (fn) { fn((HANDLE)-4 /* PER_MONITOR_AWARE_V2 */); return; }
    SetProcessDPIAware();
}

// ---------------------------------------------------------------- instance
Injector& Injector::Inst() {
    static Injector inst;
    return inst;
}

static BOOL CALLBACK MonitorEnumProc(HMONITOR hMon, HDC, LPRECT, LPARAM data) {
    auto* vec = reinterpret_cast<std::vector<MonitorDesc>*>(data);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        MonitorDesc d;
        d.index = (int)vec->size();
        d.rect = mi.rcMonitor;
        d.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        d.name = WstrToUtf8(mi.szDevice);
        vec->push_back(d);
    }
    return TRUE;
}

void Injector::RefreshScreens() {
    EnableDpiAwareness();

    std::vector<MonitorDesc> list;
    EnumDisplayMonitors(nullptr, nullptr, MonitorEnumProc, (LPARAM)&list);
    monitors_ = std::move(list);

    virtualDesktop_.left   = GetSystemMetrics(SM_XVIRTUALSCREEN);
    virtualDesktop_.top    = GetSystemMetrics(SM_YVIRTUALSCREEN);
    virtualDesktop_.right  = virtualDesktop_.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    virtualDesktop_.bottom = virtualDesktop_.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    targetValid_ = false;
}

void Injector::RecordEvent(const char* kind, unsigned long long flags, int px, int py,
                           int pressure, bool eraser, bool barrel, bool tip) const {
    std::lock_guard<std::mutex> lock(logMu_);
    log_.push_back(InjectedEvent{ GetTickCount64(), kind, flags, px, py, pressure, eraser, barrel, tip });
    while (log_.size() > 64) log_.pop_front();
}

void Injector::ClearInjectedLog() {
    std::lock_guard<std::mutex> lock(logMu_);
    log_.clear();
}

Json Injector::InjectedLogJson() const {
    std::lock_guard<std::mutex> lock(logMu_);
    Json arr = Json::MakeArray();
    for (auto& e : log_) {
        Json o = Json::MakeObject();
        o.set("t", (long long)e.tick);
        o.set("kind", e.kind);
        o.set("flags", (double)e.flags);
        o.set("x", e.px);
        o.set("y", e.py);
        o.set("p", e.pressure);
        o.set("tip", e.tip);
        o.set("eraser", e.eraser);
        o.set("barrel", e.barrel);
        arr.push(o);
    }
    return arr;
}

Json Injector::MonitorsJson() const {
    Json arr = Json::MakeArray();
    for (auto& m : monitors_) {
        Json o = Json::MakeObject();
        o.set("index", m.index);
        o.set("left", (int)m.rect.left);
        o.set("top", (int)m.rect.top);
        o.set("width", (int)(m.rect.right - m.rect.left));
        o.set("height", (int)(m.rect.bottom - m.rect.top));
        o.set("primary", m.primary);
        o.set("name", m.name);
        arr.push(o);
    }
    return arr;
}

RECT Injector::TargetRect(const MappingSettings& m) const {
    RECT r = virtualDesktop_;
    if (m.monitor != "all" && !monitors_.empty()) {
        int idx = atoi(m.monitor.c_str());
        if (idx >= 0 && idx < (int)monitors_.size()) r = monitors_[idx].rect;
    }
    double w = (double)(r.right - r.left);
    double h = (double)(r.bottom - r.top);
    RECT out;
    out.left   = r.left + (LONG)llround(m.left * w);
    out.top    = r.top + (LONG)llround(m.top * h);
    out.right  = r.left + (LONG)llround(m.right * w);
    out.bottom = r.top + (LONG)llround(m.bottom * h);
    if (out.right <= out.left) out.right = out.left + 1;
    if (out.bottom <= out.top) out.bottom = out.top + 1;
    return out;
}

// ---------------------------------------------------------------- init
bool Injector::Init() {
    LoadPointerApi();
    EnableDpiAwareness();
    RefreshScreens();

    if (!penTried_ && pCreateSyntheticPointerDevice && pInjectSyntheticPointerInput) {
        penTried_ = true;
        penDev_ = pCreateSyntheticPointerDevice(PT_PEN, 1, POINTER_FEEDBACK_DEFAULT);
        if (penDev_) {
            LOGI("synthetic pen backend ready (Windows Ink, pressure supported)");
        } else {
            DWORD err = GetLastError();
            int il = ProcessIntegrityLevel();
            LOGW("CreateSyntheticPointerDevice failed (%lu), using the mouse backend", err);
            if (il >= 0 && il < SECURITY_MANDATORY_MEDIUM_RID)
                LOGW("process integrity is %s: Windows blocks pointer injection below Medium;"
                     " run gtd normally (not from a sandboxed/low-integrity shell) for pressure input",
                     IntegrityLevelName(il));
        }
    }
    return true;
}

void Injector::Shutdown() {
    if (penDev_ && pDestroySyntheticPointerDevice) {
        pDestroySyntheticPointerDevice((HSYNTHETICPOINTERDEVICE)penDev_);
    }
    penDev_ = nullptr;
}

std::string Injector::Backend() const {
    std::string s = "mouse";
    if (penDev_) s = "pen";
    return s;
}

// ---------------------------------------------------------------- injection
void Injector::SendPenEvent(UINT32 flags, int px, int py, int pressure, bool eraser, bool barrel) {
    const char* kind = (flags & POINTER_FLAG_DOWN) ? "down"
                     : (flags & POINTER_FLAG_UP)   ? "up"
                     : (flags & POINTER_FLAG_INCONTACT) ? "move" : "hover";
    RecordEvent(kind, flags, px, py, pressure, eraser, barrel,
                (flags & (POINTER_FLAG_DOWN | POINTER_FLAG_INCONTACT)) != 0);

    if (!penDev_ || !pInjectSyntheticPointerInput) return;   // backend unavailable

    POINTER_TYPE_INFO info{};
    info.type = PT_PEN;
    info.penInfo.pointerInfo.pointerType = PT_PEN;
    info.penInfo.pointerInfo.ptPixelLocation.x = px;
    info.penInfo.pointerInfo.ptPixelLocation.y = py;
    info.penInfo.pointerInfo.pointerFlags = flags;
    info.penInfo.penMask = PEN_MASK_PRESSURE;
    info.penInfo.pressure = (UINT32)(pressure < 0 ? 0 : pressure);
    info.penInfo.penFlags = (UINT32)((eraser ? PEN_FLAG_ERASER | PEN_FLAG_INVERTED : 0) | (barrel ? PEN_FLAG_BARREL : 0));
    if (!pInjectSyntheticPointerInput((HSYNTHETICPOINTERDEVICE)penDev_, &info, 1)) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            LOGW("InjectSyntheticPointerInput failed (%lu)", GetLastError());
        }
    }
}

void Injector::MoveMouseAbsolute(int px, int py) {
    RECT v = virtualDesktop_;
    int w = v.right - v.left;
    int h = v.bottom - v.top;
    if (w <= 1) w = 2;
    if (h <= 1) h = 2;

    double nx = (double)(px - v.left) * 65535.0 / (double)(w - 1);
    double ny = (double)(py - v.top) * 65535.0 / (double)(h - 1);
    if (nx < 0) nx = 0;
    if (nx > 65535) nx = 65535;
    if (ny < 0) ny = 0;
    if (ny > 65535) ny = 65535;

    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = (LONG)llround(nx);
    in.mi.dy = (LONG)llround(ny);
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    SendInput(1, &in, sizeof(INPUT));
}

static void SendMouseButton(int button, bool down) {
    DWORD flag = 0;
    switch (button) {
        case 0: flag = down ? MOUSEEVENTF_LEFTDOWN   : MOUSEEVENTF_LEFTUP;   break;
        case 1: flag = down ? MOUSEEVENTF_RIGHTDOWN  : MOUSEEVENTF_RIGHTUP;  break;
        case 2: flag = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; break;
        case 3: flag = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP; break;
        default: return;
    }
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = flag;
    if (button == 3) in.mi.mouseData = XBUTTON1;
    SendInput(1, &in, sizeof(INPUT));
}

void Injector::InjectMouse(int px, int py, int pressure, bool tip, bool eraser, bool barrel) {
    RecordEvent(tip ? (mouseDown_ == 0 ? "mouse-down" : "mouse-move") : (mouseDown_ ? "mouse-up" : "mouse-hover"),
                (unsigned long long)(tip ? 1 : 0), px, py, pressure, eraser, barrel, tip);
    MoveMouseAbsolute(px, py);
    lastPx_ = px; lastPy_ = py;
    lastTip_ = tip;
    lastEraser_ = eraser;

    int want = tip ? (eraser ? 2 : 1) : 0;
    if (want != mouseDown_) {
        if (mouseDown_) SendMouseButton(mouseDown_ == 2 ? 1 : 0, false);
        if (want)       SendMouseButton(want == 2 ? 1 : 0, true);
        mouseDown_ = want;
    }
    (void)pressure; (void)barrel;
}

void Injector::InjectPen(int px, int py, int pressure, bool tip, bool eraser, bool barrel) {
    UINT32 flags;
    if (tip) {
        flags = lastTip_
              ? (POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT)
              : (POINTER_FLAG_DOWN   | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT);
    } else {
        // keep INRANGE so the app still sees the hover position after a lift
        flags = lastTip_ ? (POINTER_FLAG_UP | POINTER_FLAG_INRANGE)
                         : (POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE);
    }
    SendPenEvent(flags, px, py, tip ? pressure : 0, eraser, barrel);
    lastTip_ = tip;
    lastPx_ = px; lastPy_ = py;
    lastPressure_ = pressure;
    lastEraser_ = eraser;
    mouseDown_ = 0;
}

// ---------------------------------------------------------------- pipeline
void Injector::Process(const TabletSample& s, const TabletCaps& caps, const Config& cfg) {
    const MappingSettings& m = cfg.mapping;
    const PenSettings& pen = cfg.pen;

    // screen rectangle follows the current configuration
    RECT r = TargetRect(m);
    if (!targetValid_ || memcmp(&r, &target_, sizeof(RECT)) != 0) {
        target_ = r;
        targetValid_ = true;
    }

    int x0 = caps.xMin, x1 = caps.xMax;
    int y0 = caps.yMin, y1 = caps.yMax;
    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;

    double tx = (double)(s.x - x0) / (double)(x1 - x0);
    double ty = (double)(s.y - y0) / (double)(y1 - y0);
    tx = tx < 0 ? 0 : (tx > 1 ? 1 : tx);
    ty = ty < 0 ? 0 : (ty > 1 ? 1 : ty);

    if (m.flipX) tx = 1.0 - tx;
    if (m.flipY) ty = 1.0 - ty;
    if (m.leftHanded) tx = 1.0 - tx;

    int w = target_.right - target_.left;
    int h = target_.bottom - target_.top;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    int px = target_.left + (int)llround(tx * (w - 1));
    int py = target_.top + (int)llround(ty * (h - 1));

    // optional exponential smoothing (0 = off)
    if (pen.smooth > 0.001) {
        if (smoothX_ < 0) { smoothX_ = px; smoothY_ = py; }
        double a = 1.0 - pen.smooth;
        smoothX_ += (px - smoothX_) * a;
        smoothY_ += (py - smoothY_) * a;
        px = (int)llround(smoothX_);
        py = (int)llround(smoothY_);
    }

    // pressure curve - the device range wins unless the user pinned it manually
    double pn = 0.0;
    if (caps.hasPressure) {
        int lo = pen.pressureMin, hi = pen.pressureMax;
        if (pen.pressureAuto) { lo = caps.pressureCap.logicalMin; hi = caps.pressureCap.logicalMax; }
        if (hi <= lo) { lo = caps.pressureCap.logicalMin; hi = caps.pressureCap.logicalMax; }
        if (hi <= lo) hi = lo + 1;
        pn = (double)(s.pressure - lo) / (double)(hi - lo);
        pn = pn < 0 ? 0 : (pn > 1 ? 1 : pn);
        if (pen.curve != 1.0) pn = pow(pn, pen.curve);
    }
    int penPressure = (int)llround(pn * 1024.0);

    // relative mode: move by delta instead of absolute positioning
    if (pen.mode == "relative") {
        if (lastRawX_ >= 0 && lastRawY_ >= 0) {
            int dx = s.x - lastRawX_;
            int dy = s.y - lastRawY_;
            INPUT in{};
            in.type = INPUT_MOUSE;
            in.mi.dx = (LONG)llround((double)dx * w / (double)(x1 - x0));
            in.mi.dy = (LONG)llround((double)dy * h / (double)(y1 - y0));
            in.mi.dwFlags = MOUSEEVENTF_MOVE;
            SendInput(1, &in, sizeof(INPUT));
        }
        lastRawX_ = s.x;
        lastRawY_ = s.y;
    }

    if (pen.inject == "mouse") {
        InjectMouse(px, py, penPressure, s.tip, s.eraser, s.barrel || (s.buttons & 2));
    } else {
        InjectPen(px, py, penPressure, s.tip, s.eraser, s.barrel || (s.buttons & 2));
        if (pen.inject == "both" && pen.mode != "relative") MoveMouseAbsolute(px, py);
    }
}

// ---------------------------------------------------------------- actions
WORD KeyNameToVk(const std::string& raw) {
    std::string n = ToLower(Trim(raw));
    if (n.empty()) return 0;
    if (n.size() == 1) {
        char c = n[0];
        if (c >= 'a' && c <= 'z') return (WORD)('A' + (c - 'a'));
        if (c >= '0' && c <= '9') return (WORD)c;
    }
    struct { const char* name; WORD vk; } table[] = {
        {"ctrl", VK_CONTROL}, {"control", VK_CONTROL}, {"shift", VK_SHIFT}, {"alt", VK_MENU},
        {"win", VK_LWIN}, {"tab", VK_TAB}, {"enter", VK_RETURN}, {"return", VK_RETURN},
        {"space", VK_SPACE}, {"esc", VK_ESCAPE}, {"escape", VK_ESCAPE},
        {"backspace", VK_BACK}, {"delete", VK_DELETE}, {"del", VK_DELETE},
        {"insert", VK_INSERT}, {"home", VK_HOME}, {"end", VK_END},
        {"pageup", VK_PRIOR}, {"pagedown", VK_NEXT},
        {"up", VK_UP}, {"down", VK_DOWN}, {"left", VK_LEFT}, {"right", VK_RIGHT},
        {"minus", VK_OEM_MINUS}, {"plus", VK_OEM_PLUS}, {"equal", VK_OEM_PLUS},
        {"comma", VK_OEM_COMMA}, {"period", VK_OEM_PERIOD},
        {"bracketleft", VK_OEM_4}, {"lbracket", VK_OEM_4},
        {"bracketright", VK_OEM_6}, {"rbracket", VK_OEM_6},
        {"backslash", VK_OEM_5}, {"semicolon", VK_OEM_1}, {"quote", VK_OEM_7},
        {"slash", VK_OEM_2}, {"backquote", VK_OEM_3},
        {"volumeup", VK_VOLUME_UP}, {"volumedown", VK_VOLUME_DOWN}, {"mute", VK_VOLUME_MUTE},
        {"playpause", VK_MEDIA_PLAY_PAUSE}, {"nexttrack", VK_MEDIA_NEXT_TRACK},
        {"prevtrack", VK_MEDIA_PREV_TRACK},
    };
    for (auto& e : table) if (n == e.name) return e.vk;

    if (n.size() >= 2 && n[0] == 'f') {
        int num = atoi(n.c_str() + 1);
        if (num >= 1 && num <= 24) return (WORD)(VK_F1 + num - 1);
    }
    return 0;
}

bool ParseKeyCombo(const std::string& spec, std::vector<WORD>& vks) {
    vks.clear();
    auto parts = Split(spec, '+');
    for (auto& part : parts) {
        std::string t = Trim(part);
        if (t.empty()) continue;
        WORD vk = KeyNameToVk(t);
        if (!vk) { vks.clear(); return false; }
        vks.push_back(vk);
    }
    return !vks.empty();
}

void Injector::ExecuteAction(const std::string& action, bool down) {
    std::string a = ToLower(Trim(action));
    if (a.empty() || a == "none") return;

    if (StartsWith(a, "mouse:")) {
        std::string what = a.substr(6);
        int btn = -1;
        if (what == "left") btn = 0;
        else if (what == "right") btn = 1;
        else if (what == "middle") btn = 2;
        else if (what == "x1" || what == "back") btn = 3;
        if (btn >= 0) SendMouseButton(btn, down);
        return;
    }
    if (StartsWith(a, "key:")) {
        std::vector<WORD> vks;
        if (!ParseKeyCombo(a.substr(4), vks)) return;
        std::vector<INPUT> events;
        if (down) {
            for (WORD vk : vks) {
                INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wVk = vk;
                events.push_back(in);
            }
        } else {
            for (auto it = vks.rbegin(); it != vks.rend(); ++it) {
                INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wVk = *it;
                in.ki.dwFlags = KEYEVENTF_KEYUP;
                events.push_back(in);
            }
        }
        if (!events.empty()) SendInput((UINT)events.size(), events.data(), sizeof(INPUT));
        return;
    }
    if (a == "wheel:up")   { if (down) Wheel(1, false); return; }
    if (a == "wheel:down") { if (down) Wheel(-1, false); return; }
    if (a == "wheel:left") { if (down) Wheel(-1, true); return; }
    if (a == "wheel:right"){ if (down) Wheel(1, true); return; }
    if (a == "volume:up")   { if (down) { INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wVk = VK_VOLUME_UP; SendInput(1, &in, sizeof in); in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof in);} return; }
    if (a == "volume:down") { if (down) { INPUT in{}; in.type = INPUT_KEYBOARD; in.ki.wVk = VK_VOLUME_DOWN; SendInput(1, &in, sizeof in); in.ki.dwFlags = KEYEVENTF_KEYUP; SendInput(1, &in, sizeof in);} return; }
}

void Injector::OnBindings(unsigned before, unsigned after, const Config& cfg) {
    unsigned pressed  = after & ~before;
    unsigned released = before & ~after;
    if (!pressed && !released) return;

    for (auto& b : cfg.buttons) {
        if (b.index < 1 || b.index > 32) continue;
        unsigned bit = 1u << (b.index - 1);
        if (pressed & bit)  ExecuteAction(b.action, true);
        if (released & bit) ExecuteAction(b.action, false);
    }
}

void Injector::Wheel(int lines, bool horizontal) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
    in.mi.mouseData = (DWORD)(lines * WHEEL_DELTA);
    SendInput(1, &in, sizeof(INPUT));
}

bool Injector::TestPen(int screenX, int screenY, int pressure) {
    if (!penDev_) return false;
    SendPenEvent((POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT),
                 screenX, screenY, pressure, false, false);
    Sleep(60);
    SendPenEvent(POINTER_FLAG_UP, screenX, screenY, 0, false, false);
    lastTip_ = false;
    return true;
}

} // namespace gtd
