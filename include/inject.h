// Pointer injection: synthetic pen (Windows Ink level pressure) with a mouse fallback.
#pragma once

#include "common.h"
#include "config.h"
#include "tablet.h"
#include "json.h"
#include <vector>
#include <deque>
#include <mutex>

namespace gtd {

struct MonitorDesc {
    int         index = 0;
    RECT        rect{};
    bool        primary = false;
    std::string name;
};

class Injector {
public:
    static Injector& Inst();

    bool Init();
    void Shutdown();

    void RefreshScreens();
    const std::vector<MonitorDesc>& Monitors() const { return monitors_; }
    RECT VirtualDesktop() const { return virtualDesktop_; }

    // Rectangle (screen pixels) the pen is mapped into for the given settings.
    RECT TargetRect(const MappingSettings& m) const;

    // Feed one decoded tablet sample through the mapping pipeline.
    void Process(const TabletSample& s, const TabletCaps& caps, const Config& cfg);

    // Express-key / button actions.
    void OnBindings(unsigned buttonsBefore, unsigned buttonsAfter, const Config& cfg);
    void ExecuteAction(const std::string& action, bool down);

    // Utilities used by the web UI for diagnostics.
    bool TestPen(int screenX, int screenY, int pressure);
    void Wheel(int lines, bool horizontal);
    void MoveMouseAbsolute(int px, int py);

    bool PenAvailable() const { return penDev_ != nullptr; }
    std::string Backend() const;

    Json MonitorsJson() const;

    // Diagnostic: the last few injected pointer events (flags included), so a
    // stray right-click can be traced to a specific injection.
    Json InjectedLogJson() const;
    void ClearInjectedLog();

private:
    Injector() = default;

    void InjectPen(int px, int py, int pressure, bool tip, bool eraser, bool barrel);
    void InjectMouse(int px, int py, int pressure, bool tip, bool eraser, bool barrel);
    void SendPenEvent(UINT32 flags, int px, int py, int pressure, bool eraser, bool barrel);

    std::vector<MonitorDesc> monitors_;
    RECT virtualDesktop_{};
    RECT target_{};
    bool targetValid_ = false;

    void* penDev_ = nullptr;               // HSYNTHETICPOINTERDEVICE
    bool  penTried_ = false;
    bool  lastTip_ = false;
    bool  lastEraser_ = false;
    int   lastPx_ = -1, lastPy_ = -1, lastPressure_ = -1;
    double smoothX_ = -1, smoothY_ = -1;
    int   lastRawX_ = -1, lastRawY_ = -1;
    int   mouseDown_ = 0;                  // bitmask of injected mouse buttons

    struct InjectedEvent {
        uint64_t tick;
        const char* kind;
        unsigned long long flags;
        int  px, py, pressure;
        bool eraser, barrel, tip;
    };
    void RecordEvent(const char* kind, unsigned long long flags, int px, int py,
                     int pressure, bool eraser, bool barrel, bool tip) const;
    mutable std::mutex        logMu_;
    mutable std::deque<InjectedEvent> log_;
};

// Keyboard helper (also used for express keys): "ctrl+shift+z" -> events.
bool ParseKeyCombo(const std::string& spec, std::vector<WORD>& vks);
WORD KeyNameToVk(const std::string& name);

} // namespace gtd
