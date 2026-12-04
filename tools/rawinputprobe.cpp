// rawinputprobe - log every raw input event (mouse / keyboard / HID) with its
// device name, to see what the system actually receives while drawing.
//
//   rawinputprobe [seconds] [output.csv]
//
#include <windows.h>
#include <hidsdi.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <map>
#include <vector>

#pragma comment(lib, "hid.lib")

static FILE*        g_out = nullptr;
static ULONGLONG    g_start = 0;
static std::map<HANDLE, std::string> g_names;

static std::string wideToUtf8(const wchar_t* w) {
    char buf[512] = {};
    WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, sizeof(buf), nullptr, nullptr);
    return buf;
}

static std::string deviceName(HANDLE h) {
    auto it = g_names.find(h);
    if (it != g_names.end()) return it->second;

    UINT size = 0;
    GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, nullptr, &size);
    std::wstring name;
    if (size) {
        name.resize(size);
        if (GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, &name[0], &size) > 0) name.resize(size - 1);
    }
    std::string out = wideToUtf8(name.c_str());
    g_names[h] = out;
    return out;
}

static void dump(HANDLE h) {
    RID_DEVICE_INFO info{};
    info.cbSize = sizeof(info);
    UINT size = sizeof(info);
    if (GetRawInputDeviceInfoW(h, RIDI_DEVICEINFO, &info, &size) <= 0) return;
    if (g_out) {
        const char* type = "?";
        if (info.dwType == RIM_TYPEMOUSE) type = "mouse";
        else if (info.dwType == RIM_TYPEKEYBOARD) type = "kbd";
        else if (info.dwType == RIM_TYPEHID) type = "hid";
        fprintf(g_out, "device,%s,%s\n", type, deviceName(h).c_str());
    }
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    int seconds = 20;
    const char* path = "rawinput.csv";
    if (argc > 1) seconds = atoi(argv[1]);
    if (argc > 2) path = argv[2];

    g_out = fopen(path, "w");
    if (!g_out) { printf("cannot open %s\n", path); return 1; }
    fprintf(g_out, "ms,kind,detail,device\n");
    g_start = GetTickCount64();

    RAWINPUTDEVICE rid[3] = {};
    rid[0].usUsagePage = 0x01; rid[0].usUsage = 0x02; rid[0].dwFlags = RIDEV_INPUTSINK; rid[0].hwndTarget = nullptr;
    rid[1].usUsagePage = 0x01; rid[1].usUsage = 0x06; rid[1].dwFlags = RIDEV_INPUTSINK; rid[1].hwndTarget = nullptr;
    rid[2].usUsagePage = 0x0D; rid[2].usUsage = 0x02; rid[2].dwFlags = RIDEV_INPUTSINK; rid[2].hwndTarget = nullptr; // pen

    // a hidden message window is required to receive WM_INPUT
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"GtdRawInputProbe";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(0, L"GtdRawInputProbe", L"probe", 0, 0, 0, 0, 0,
                                HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (!hwnd) { printf("CreateWindow failed %lu\n", GetLastError()); return 1; }

    for (auto& r : rid) r.hwndTarget = hwnd;
    if (!RegisterRawInputDevices(rid, 3, sizeof(RAWINPUTDEVICE))) {
        printf("RegisterRawInputDevices failed %lu\n", GetLastError());
        return 1;
    }

    printf("logging %d s of raw input -> %s\n", seconds, path);
    printf("draw on the tablet, press the tip, use the buttons...\n");

    ULONGLONG end = GetTickCount64() + (ULONGLONG)seconds * 1000;
    while (GetTickCount64() < end) {
        MSG msg;
        while (PeekMessageW(&msg, hwnd, 0, 0, PM_REMOVE)) {
            if (msg.message != WM_INPUT) continue;

            UINT size = 0;
            GetRawInputData((HRAWINPUT)msg.lParam, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
            std::vector<BYTE> buf(size);
            if (GetRawInputData((HRAWINPUT)msg.lParam, RID_INPUT, buf.data(), &size,
                                sizeof(RAWINPUTHEADER)) != size)
                continue;

            auto* raw = reinterpret_cast<RAWINPUT*>(buf.data());
            ULONGLONG ms = GetTickCount64() - g_start;

            if (raw->header.dwType == RIM_TYPEMOUSE) {
                const RAWMOUSE& m = raw->data.mouse;
                static DWORD prevFlags = 0;
                if (m.usFlags & MOUSE_MOVE_ABSOLUTE) {
                    fprintf(g_out, "%llu,move_abs,%ld,%ld,%s\n", ms, (long)m.lLastX, (long)m.lLastY,
                            deviceName(raw->header.hDevice).c_str());
                } else if (m.lLastX || m.lLastY) {
                    fprintf(g_out, "%llu,move_rel,%ld,%ld,%s\n", ms, (long)m.lLastX, (long)m.lLastY,
                            deviceName(raw->header.hDevice).c_str());
                }
                DWORD changed = m.usButtonFlags & ~prevFlags;
                if (changed) {
                    fprintf(g_out, "%llu,button,0x%04X,%s\n", ms, changed,
                            deviceName(raw->header.hDevice).c_str());
                    prevFlags = m.usButtonFlags;
                }
            } else if (raw->header.dwType == RIM_TYPEHID) {
                const RAWHID& h = raw->data.hid;
                std::string hex;
                char b[8];
                for (DWORD i = 0; i < h.dwSizeHid * h.dwCount && i < 24; ++i) {
                    snprintf(b, sizeof b, "%02X ", h.bRawData[i]);
                    hex += b;
                }
                fprintf(g_out, "%llu,hid,%lu,%s,%s\n", ms, h.dwSizeHid * h.dwCount, hex.c_str(),
                        deviceName(raw->header.hDevice).c_str());
            }
        }
        Sleep(2);
    }

    fclose(g_out);
    printf("done -> %s\n", path);
    return 0;
}
