#include "driver.h"
#include "config.h"
#include <cmath>
#include <deque>

namespace gtd {

Driver& Driver::Inst() {
    static Driver inst;
    return inst;
}

void Driver::Start() {
    if (thread_.joinable()) return;
    stop_ = false;
    running_ = true;
    thread_ = std::thread(&Driver::Worker, this);
}

void Driver::Stop() {
    stop_ = true;
    if (thread_.joinable()) {
        // wake the worker out of a blocking read by asking it to re-enumerate
        reconnect_ = true;
        thread_.join();
    }
    running_ = false;
    std::lock_guard<std::mutex> lock(mu_);
    st_.running = false;
    st_.connected = false;
}

void Driver::Reconnect() { reconnect_ = true; }

DriverStatus Driver::Status() const {
    std::lock_guard<std::mutex> lock(mu_);
    return st_;
}

bool Driver::LastSample(TabletSample& out) const {
    std::lock_guard<std::mutex> lock(mu_);
    if (!st_.haveSample) return false;
    out = st_.lastSample;
    return true;
}

Json Driver::StatusJson() const {
    DriverStatus s = Status();
    Json j = Json::MakeObject();
    j.set("running", s.running);
    j.set("connected", s.connected);
    j.set("product", s.product);
    j.set("path", s.path);
    j.set("vid", (unsigned)s.vid);
    j.set("pid", (unsigned)s.pid);
    j.set("usagePage", (unsigned)s.usagePage);
    j.set("usage", (unsigned)s.usage);
    j.set("packets", (long long)s.packets);
    j.set("reconnects", (long long)s.reconnects);
    j.set("rate", s.rate);
    j.set("lastError", s.lastError);
    j.set("lastReport", s.lastReportHex);
    j.set("backend", Injector::Inst().Backend());
    int il = ProcessIntegrityLevel();
    j.set("integrity", il);
    j.set("integrityName", IntegrityLevelName(il));

    Json st = Json::MakeObject();
    st.set("have", s.haveSample);
    st.set("x", s.lastSample.x);
    st.set("y", s.lastSample.y);
    st.set("pressure", s.lastSample.pressure);
    st.set("z", s.lastSample.z);
    st.set("tip", s.lastSample.tip);
    st.set("inRange", s.lastSample.inRange);
    st.set("eraser", s.lastSample.eraser);
    st.set("buttons", (unsigned)s.lastSample.buttons);
    j.set("state", st);

    j.set("caps", s.caps.toJson());
    return j;
}

Json Driver::DevicesJson() const {
    Json arr = Json::MakeArray();
    auto list = TabletDevice::Enumerate(false);
    for (auto& t : list) {
        Json o = Json::MakeObject();
        o.set("path", t.pathUtf8);
        o.set("product", t.product);
        o.set("manufacturer", t.manufacturer);
        o.set("serial", t.serial);
        o.set("vid", (unsigned)t.vid);
        o.set("pid", (unsigned)t.pid);
        o.set("usagePage", (unsigned)t.usagePage);
        o.set("usage", (unsigned)t.usage);
        o.set("reportLen", t.inputReportLen);
        o.set("digitizer", t.isDigitizer);
        o.set("pen", t.isPen);
        o.set("summary", t.capsSummary);
        o.set("xMax", t.xMax);
        o.set("pressureMax", t.pressureMax);
        o.set("hasTilt", t.hasTilt);
        arr.push(o);
    }
    return arr;
}

// ------------------------------------------------------------------ worker
void Driver::Worker() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        st_.running = true;
    }

    std::string lastDeviceKey;
    std::deque<uint64_t> stamps;

    while (!stop_) {
        Config cfg = ConfigManager::Inst().Get();

        auto list = TabletDevice::Enumerate(false);
        TabletInfo info;
        std::string reason;
        if (!TabletDevice::MatchSelect(list, cfg.device, &info, &reason)) {
            {
                std::lock_guard<std::mutex> lock(mu_);
                st_.connected = false;
                st_.lastError = reason;
                st_.caps = TabletCaps{};
            }
            Sleep((DWORD)(cfg.device.reconnectMs < 300 ? 300 : cfg.device.reconnectMs));
            continue;
        }

        std::string key = info.pathUtf8;
        if (key != lastDeviceKey) {
            lastDeviceKey = key;
            LOGI("tablet found: %s (VID %04X PID %04X) usage page %04X", 
                 info.product.empty() ? "<unnamed>" : info.product.c_str(),
                 info.vid, info.pid, info.usagePage);
        }

        TabletDevice dev;
        std::string err;
        if (!dev.Open(info, &err)) {
            {
                std::lock_guard<std::mutex> lock(mu_);
                st_.connected = false;
                st_.lastError = err;
            }
            LOGW("open failed: %s", err.c_str());
            Sleep((DWORD)(cfg.device.reconnectMs < 300 ? 300 : cfg.device.reconnectMs));
            continue;
        }

        {
            std::lock_guard<std::mutex> lock(mu_);
            st_.connected = true;
            st_.product = info.product;
            st_.path = info.pathUtf8;
            st_.vid = info.vid;
            st_.pid = info.pid;
            st_.usagePage = info.usagePage;
            st_.usage = info.usage;
            st_.caps = dev.Caps();
            st_.lastError.clear();
            st_.reconnects++;
        }
        LOGI("tablet opened: x[%d..%d] y[%d..%d] pressure %s", dev.Caps().xMin, dev.Caps().xMax,
             dev.Caps().yMin, dev.Caps().yMax, dev.Caps().hasPressure ? "yes" : "no");

        lastZ_ = 0;
        haveZ_ = false;
        uint64_t packets = 0;

        while (!stop_) {
            if (reconnect_.exchange(false)) break;

            TabletSample s;
            int r = dev.Read(s, 100);
            if (r < 0) {
                std::lock_guard<std::mutex> lock(mu_);
                st_.lastError = "device disconnected";
                break;
            }
            if (r == 0) continue;

            cfg = ConfigManager::Inst().Get();
            HandleSample(s, dev.Caps(), cfg);
            packets++;

            {
                std::lock_guard<std::mutex> lock(mu_);
                st_.packets = packets;
                st_.lastSample = s;
                st_.haveSample = true;
                st_.lastReportHex = dev.LastReportHex();
            }

            uint64_t now = GetTickCount64();
            stamps.push_back(now);
            while (!stamps.empty() && now - stamps.front() > 1000) stamps.pop_front();
            if ((packets % 32) == 0) {
                std::lock_guard<std::mutex> lock(mu_);
                st_.rate = (double)stamps.size();
            }
        }

        dev.Close();
        {
            std::lock_guard<std::mutex> lock(mu_);
            st_.connected = false;
        }
        if (!stop_) {
            LOGI("tablet closed, retrying");
            Sleep((DWORD)(cfg.device.reconnectMs < 300 ? 300 : cfg.device.reconnectMs));
        }
    }

    std::lock_guard<std::mutex> lock(mu_);
    st_.running = false;
    st_.connected = false;
}

// ------------------------------------------------------------------ sample
void Driver::HandleSample(const TabletSample& s, const TabletCaps& caps, const Config& cfg) {
    static unsigned prevButtons = 0;

    Injector::Inst().Process(s, caps, cfg);
    Injector::Inst().OnBindings(prevButtons, s.buttons, cfg);
    prevButtons = s.buttons;

    if (cfg.wheel.source == "z") HandleWheel(s, cfg);
}

void Driver::HandleWheel(const TabletSample& s, const Config& cfg) {
    if (cfg.wheel.mode == "none") return;
    if (!haveZ_) { lastZ_ = s.z; haveZ_ = true; return; }
    int delta = s.z - lastZ_;
    lastZ_ = s.z;
    if (delta == 0) return;

    // clamp runaway deltas from absolute encoders
    if (delta > 20) delta = 20;
    if (delta < -20) delta = -20;
    if (cfg.wheel.invert) delta = -delta;

    int lines = delta * cfg.wheel.step;

    if (cfg.wheel.mode == "scroll") {
        Injector::Inst().Wheel(lines, false);
    } else if (cfg.wheel.mode == "zoom") {
        INPUT ctrl{};
        ctrl.type = INPUT_KEYBOARD;
        ctrl.ki.wVk = VK_CONTROL;
        SendInput(1, &ctrl, sizeof(INPUT));
        Injector::Inst().Wheel(lines, false);
        ctrl.ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(1, &ctrl, sizeof(INPUT));
    } else if (cfg.wheel.mode == "volume") {
        int n = abs(delta);
        WORD vk = delta > 0 ? VK_VOLUME_UP : VK_VOLUME_DOWN;
        for (int i = 0; i < n; ++i) {
            INPUT in{};
            in.type = INPUT_KEYBOARD;
            in.ki.wVk = vk;
            SendInput(1, &in, sizeof(INPUT));
            in.ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(1, &in, sizeof(INPUT));
        }
    } else if (cfg.wheel.mode == "brush") {
        int n = abs(delta);
        WORD vk = delta > 0 ? VK_OEM_6 : VK_OEM_4;   // ] / [
        for (int i = 0; i < n; ++i) {
            INPUT in{};
            in.type = INPUT_KEYBOARD;
            in.ki.wVk = vk;
            SendInput(1, &in, sizeof(INPUT));
            in.ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(1, &in, sizeof(INPUT));
        }
    }
}

} // namespace gtd
