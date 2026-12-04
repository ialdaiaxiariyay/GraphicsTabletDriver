// hidprobe - list HID collections and dump the reports they actually emit.
// Used to identify the pen / express-key / wheel collections of a tablet.
//
//   hidprobe [vid:pid] [seconds]
//
#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <mutex>

#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")

struct Dev {
    std::wstring path;
    unsigned vid = 0, pid = 0;
    unsigned usagePage = 0, usage = 0;
    int reportLen = 0;
    std::string product;
};

static std::mutex g_printMutex;
static std::atomic<uint64_t> g_total{ 0 };
static FILE* g_capture = nullptr;
static std::mutex g_capMutex;

static void printLine(const std::string& s) {
    std::lock_guard<std::mutex> lock(g_printMutex);
    fputs(s.c_str(), stdout);
    fflush(stdout);
}

static std::vector<Dev> enumerate(unsigned wantVid, unsigned wantPid, bool filter) {
    std::vector<Dev> out;
    GUID guid{};
    HidD_GetHidGuid(&guid);
    HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return out;

    for (DWORD i = 0;; ++i) {
        SP_DEVICE_INTERFACE_DATA did{};
        did.cbSize = sizeof(did);
        if (!SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &did)) break;

        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &did, nullptr, 0, &need, nullptr);
        if (!need) continue;

        std::vector<BYTE> buf(need);
        auto* det = (PSP_DEVICE_INTERFACE_DETAIL_DATA_W)buf.data();
        det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof(info);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &did, det, need, &need, &info)) continue;

        HANDLE h = CreateFileW(det->DevicePath, GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;

        HIDD_ATTRIBUTES attr{};
        attr.Size = sizeof(attr);
        HidD_GetAttributes(h, &attr);
        if (filter && (attr.VendorID != wantVid || attr.ProductID != wantPid)) {
            CloseHandle(h);
            continue;
        }

        Dev d;
        d.path = det->DevicePath;
        d.vid = attr.VendorID;
        d.pid = attr.ProductID;

        PHIDP_PREPARSED_DATA pp = nullptr;
        if (HidD_GetPreparsedData(h, &pp)) {
            HIDP_CAPS caps{};
            if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS) {
                d.usagePage = caps.UsagePage;
                d.usage = caps.Usage;
                d.reportLen = caps.InputReportByteLength;
            }
            HidD_FreePreparsedData(pp);
        }
        wchar_t name[256] = {};
        if (HidD_GetProductString(h, name, sizeof(name))) {
            char utf8[512] = {};
            WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof(utf8), nullptr, nullptr);
            d.product = utf8;
        }
        CloseHandle(h);
        out.push_back(d);
    }
    SetupDiDestroyDeviceInfoList(set);
    return out;
}

// Dump the report-descriptor field map for one collection.
static void dumpCaps(const Dev& d) {
    HANDLE h = CreateFileW(d.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { printf("    (cannot open for caps)\n"); return; }

    PHIDP_PREPARSED_DATA pp = nullptr;
    if (!HidD_GetPreparsedData(h, &pp)) { CloseHandle(h); return; }

    HIDP_CAPS caps{};
    HidP_GetCaps(pp, &caps);
    printf("    [%X:%X] linkCollections=%u values=%u buttons=%u\n",
           caps.UsagePage, caps.Usage, caps.NumberLinkCollectionNodes,
           caps.NumberInputValueCaps, caps.NumberInputButtonCaps);

    USHORT n = caps.NumberInputValueCaps;
    if (n) {
        std::vector<HIDP_VALUE_CAPS> vc(n);
        if (HidP_GetValueCaps(HidP_Input, vc.data(), &n, pp) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < n; ++i) {
                printf("      value  id=%u link=%u  page=%X usage=%X  bitOff=%u bits=%u count=%u  min=%d max=%d\n",
                       vc[i].ReportID, vc[i].LinkCollection, vc[i].UsagePage, vc[i].Range.UsageMin,
                       (unsigned)vc[i].BitField, vc[i].BitSize, vc[i].ReportCount,
                       (int)vc[i].LogicalMin, (int)vc[i].LogicalMax);
            }
        }
    }
    n = caps.NumberInputButtonCaps;
    if (n) {
        std::vector<HIDP_BUTTON_CAPS> bc(n);
        if (HidP_GetButtonCaps(HidP_Input, bc.data(), &n, pp) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < n; ++i) {
                printf("      button id=%u link=%u  page=%X usage=%X..%X  bitOff=%u count=%u\n",
                       bc[i].ReportID, bc[i].LinkCollection, bc[i].UsagePage,
                       bc[i].Range.UsageMin, bc[i].Range.UsageMax, (unsigned)bc[i].BitField);
            }
        }
    }
    HidD_FreePreparsedData(pp);
    CloseHandle(h);
}
static void reader(Dev d, int seconds) {
    HANDLE h = CreateFileW(d.path.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        printLine("[probe] cannot open path " + std::to_string(d.usagePage) + "\n");
        return;
    }

    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::vector<BYTE> buf((size_t)(d.reportLen > 0 ? d.reportLen : 64) + 2);
    uint64_t count = 0;
    ULONGLONG end = GetTickCount64() + (ULONGLONG)seconds * 1000;
    std::string head = "  -> " + std::to_string(count) + " ";

    while (GetTickCount64() < end) {
        OVERLAPPED ov{};
        ov.hEvent = ev;
        DWORD got = 0;
        ResetEvent(ev);
        BOOL ok = ReadFile(h, buf.data(), (DWORD)buf.size(), &got, &ov);
        if (!ok) {
            if (GetLastError() != ERROR_IO_PENDING) break;
            if (WaitForSingleObject(ev, 200) != WAIT_OBJECT_0) {
                CancelIoEx(h, &ov);
                WaitForSingleObject(ev, 200);
                continue;
            }
            if (!GetOverlappedResult(h, &ov, &got, FALSE)) break;
        }
        if (!got) continue;

        count++;
        g_total++;
        if (g_capture) {
            std::lock_guard<std::mutex> lk(g_capMutex);
            fprintf(g_capture, "%llu,%X,%X,", (unsigned long long)GetTickCount64(), d.usagePage, d.usage);
            for (DWORD k = 0; k < got; ++k) fprintf(g_capture, "%02X", buf[k]);
            fprintf(g_capture, "\n");
        }
        if (count <= 3) {
            std::string hex;
            char b[8];
            for (DWORD k = 0; k < got && k < 24; ++k) {
                snprintf(b, sizeof b, "%02X ", buf[k]);
                hex += b;
            }
            printLine("      [" + std::to_string(d.usagePage) + ":" + std::to_string(d.usage) +
                      "] report #" + std::to_string(count) + " (" + std::to_string(got) + " bytes): " + hex + "\n");
        }
    }

    char summary[160];
    snprintf(summary, sizeof summary, "  <- usage %X:%X  %llu reports in %d s\n",
             d.usagePage, d.usage, (unsigned long long)count, seconds);
    printLine(summary);
    CloseHandle(ev);
    CloseHandle(h);
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    unsigned vid = 0, pid = 0;
    int seconds = 6;
    bool filter = false;

    if (argc > 1 && strchr(argv[1], ':')) {
        unsigned a = 0, b = 0;
        sscanf(argv[1], "%x:%x", &a, &b);
        vid = a; pid = b; filter = true;
    }
    if (argc > 2) seconds = atoi(argv[2]);

    printf("HID probe: %s%s\n", filter ? "filtering " : "all devices",
           filter ? argv[1] : "");
    auto devs = enumerate(vid, pid, filter);
    if (devs.empty()) {
        printf("No matching HID collections.\n");
        return 1;
    }

    printf("%zu collections:\n", devs.size());
    for (auto& d : devs) {
        printf("  %04X:%04X  usage %X:%X  report %d bytes  %s\n",
               d.vid, d.pid, d.usagePage, d.usage, d.reportLen, d.product.c_str());
        dumpCaps(d);
    }
    const char* capPath = getenv("GTD_CAPTURE");
    if (capPath && *capPath) {
        g_capture = fopen(capPath, "w");
        if (g_capture) { fprintf(g_capture, "tick,page,usage,hex\n"); printf("capturing to %s\n", capPath); }
    }

    printf("\nlistening for %d seconds - move the pen / press the keys now...\n\n", seconds);

    std::vector<std::thread> threads;
    for (auto& d : devs) threads.emplace_back(reader, d, seconds);
    for (auto& t : threads) t.join();

    printf("\ntotal reports: %llu\n", (unsigned long long)g_total.load());
    if (g_capture) { fflush(g_capture); fclose(g_capture); }
    return 0;
}
