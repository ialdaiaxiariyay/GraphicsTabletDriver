// Worker thread: keeps the tablet open, decodes reports and drives the injector.
#pragma once

#include "common.h"
#include "tablet.h"
#include "inject.h"
#include "json.h"
#include <atomic>
#include <thread>
#include <mutex>

namespace gtd {

struct DriverStatus {
    bool         running = false;
    bool         connected = false;
    std::string  product;
    std::string  path;
    unsigned     vid = 0, pid = 0;
    unsigned     usagePage = 0, usage = 0;
    uint64_t     packets = 0;
    uint64_t     reconnects = 0;
    double       rate = 0.0;
    std::string  lastError;
    std::string  lastReportHex;
    TabletSample lastSample;
    bool         haveSample = false;
    TabletCaps   caps;
};

class Driver {
public:
    static Driver& Inst();

    void Start();
    void Stop();

    // Force the worker to drop the device and re-enumerate (device hint changed).
    void Reconnect();

    DriverStatus Status() const;
    bool LastSample(TabletSample& out) const;
    Json StatusJson() const;
    Json DevicesJson() const;

private:
    Driver() = default;

    void Worker();
    void HandleSample(const TabletSample& s, const TabletCaps& caps, const Config& cfg);
    void HandleWheel(const TabletSample& s, const Config& cfg);

    std::thread            thread_;
    std::atomic<bool>      stop_{ false };
    std::atomic<bool>      running_{ false };
    std::atomic<bool>      reconnect_{ false };
    mutable std::mutex     mu_;
    DriverStatus           st_;
    std::atomic<uint64_t>  packets_{ 0 };
    int                    lastZ_ = 0;
    bool                   haveZ_ = false;
};

} // namespace gtd
