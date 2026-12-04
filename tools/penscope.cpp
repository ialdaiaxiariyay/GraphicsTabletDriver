// penscope - what a Windows Ink (WM_POINTER) application actually receives.
//
// Draw on the window: it shows pointer type, pen flags, pressure and a live
// stroke, and can log every pointer event to a CSV.
//
//   penscope [seconds] [out.csv]
//
#include <windows.h>
#include <windowsx.h>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct Sample {
    ULONGLONG t;
    POINTER_INPUT_TYPE type;
    UINT32 id;
    DWORD  flags;
    DWORD  penFlags;
    DWORD  penMask;
    UINT32 pressure;
    POINT  pt;
    INT32  tiltX, tiltY;
};

static std::vector<Sample> g_samples;
static std::vector<POINT>  g_stroke;
static std::vector<int>    g_widths;
static CRITICAL_SECTION    g_cs;
static FILE*               g_csv = nullptr;
static ULONGLONG           g_start = 0;
static ULONGLONG           g_deadline = 0;

static void push(const Sample& s) {
    EnterCriticalSection(&g_cs);
    g_samples.push_back(s);
    if (g_samples.size() > 4000) g_samples.erase(g_samples.begin(), g_samples.begin() + 1000);

    bool touching = (s.flags & POINTER_FLAG_INCONTACT) != 0;
    if (touching) {
        g_stroke.push_back(s.pt);
        g_widths.push_back((int)(1 + s.pressure / 1024 * 20));
        if (g_stroke.size() > 6000) { g_stroke.clear(); g_widths.clear(); }
    }

    if (g_csv) {
        fprintf(g_csv, "%llu,%s,%lu,%u,%lu,%.6f,%ld,%ld,%ld,%ld\n",
                (unsigned long long)(s.t - g_start),
                s.type == PT_PEN ? "pen" : s.type == PT_TOUCH ? "touch" :
                s.type == PT_MOUSE ? "mouse" : "other",
                (unsigned long)s.flags,
                s.pressure,
                (unsigned long)s.penFlags,
                (double)s.pressure / 1024.0,
                (long)s.pt.x, (long)s.pt.y, (long)s.tiltX, (long)s.tiltY);
    }
    LeaveCriticalSection(&g_cs);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERENTER:
        case WM_POINTERLEAVE: {
            UINT32 id = GET_POINTERID_WPARAM(wp);
            POINTER_INPUT_TYPE type = PT_POINTER;
            GetPointerType(id, &type);

            POINTER_PEN_INFO pi{};
            POINTER_INFO info{};
            Sample s{};
            s.t = GetTickCount64();
            s.id = id;
            s.type = type;
            s.pt.x = GET_X_LPARAM(lp); s.pt.y = GET_Y_LPARAM(lp);

            if (type == PT_PEN && GetPointerPenInfo(id, &pi)) {
                s.flags = pi.pointerInfo.pointerFlags;
                s.penFlags = pi.penFlags;
                s.penMask = pi.penMask;
                s.pressure = pi.pressure;
                s.tiltX = pi.tiltX;
                s.tiltY = pi.tiltY;
                s.pt = pi.pointerInfo.ptPixelLocation;
            } else if (GetPointerInfo(id, &info)) {
                s.flags = info.pointerFlags;
                s.penFlags = 0;
                s.penMask = 0;
                s.pressure = 0;
                s.pt = info.ptPixelLocation;
            }
            push(s);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            HBRUSH bg = CreateSolidBrush(RGB(16, 20, 28));
            FillRect(dc, &rc, bg);
            DeleteObject(bg);

            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(180, 200, 220));
            SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));

            EnterCriticalSection(&g_cs);
            Sample last{};
            bool have = !g_samples.empty();
            if (have) last = g_samples.back();

            char line[256];
            const char* ptype = last.type == PT_PEN ? "PEN" : last.type == PT_TOUCH ? "TOUCH" :
                                last.type == PT_MOUSE ? "MOUSE" : "OTHER";
            snprintf(line, sizeof line, "pointer: %s   id=%u   pressure=%u / 1024   events=%zu",
                     ptype, last.id, last.pressure, g_samples.size());
            TextOutA(dc, 16, 14, line, (int)strlen(line));

            snprintf(line, sizeof line, "flags=0x%08lX   penFlags=0x%lX   penMask=0x%lX   tilt=(%ld,%ld)",
                     (unsigned long)last.flags, (unsigned long)last.penFlags,
                     (unsigned long)last.penMask, (long)last.tiltX, (long)last.tiltY);
            TextOutA(dc, 16, 34, line, (int)strlen(line));

            snprintf(line, sizeof line, "tip=%d  inContact=%d  inRange=%d",
                     (last.flags & POINTER_FLAG_DOWN) ? 1 : (last.flags & POINTER_FLAG_INCONTACT) ? 1 : 0,
                     (last.flags & POINTER_FLAG_INCONTACT) ? 1 : 0,
                     (last.flags & POINTER_FLAG_INRANGE) ? 1 : 0);
            TextOutA(dc, 16, 54, line, (int)strlen(line));

            // pressure bar
            RECT bar{ 16, 82, rc.right - 16, 104 };
            HBRUSH bbg = CreateSolidBrush(RGB(30, 40, 52));
            FillRect(dc, &bar, bbg);
            DeleteObject(bbg);
            RECT fill = bar;
            fill.right = bar.left + (LONG)((bar.right - bar.left) * (last.pressure / 1024.0));
            HBRUSH bfg = CreateSolidBrush(RGB(56, 189, 248));
            FillRect(dc, &fill, bfg);
            DeleteObject(bfg);

            // stroke with variable width
            if (g_stroke.size() > 1) {
                POINT prev = g_stroke[0];
                int prow = g_widths[0];
                for (size_t i = 1; i < g_stroke.size(); ++i) {
                    HPEN pen = CreatePen(PS_SOLID, prow < 1 ? 1 : prow, RGB(56, 189, 248));
                    HGDIOBJ old = SelectObject(dc, pen);
                    MoveToEx(dc, prev.x, prev.y, nullptr);
                    LineTo(dc, g_stroke[i].x, g_stroke[i].y);
                    SelectObject(dc, old);
                    DeleteObject(pen);
                    prev = g_stroke[i];
                    prow = g_widths[i];
                }
            }
            LeaveCriticalSection(&g_cs);

            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_TIMER:
            if (g_deadline && GetTickCount64() > g_deadline) PostQuitMessage(0);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

int main(int argc, char** argv) {
    int seconds = 0;             // 0 = run until closed
    const char* csvPath = nullptr;
    if (argc > 1) seconds = atoi(argv[1]);
    if (argc > 2) csvPath = argv[2];

    // per-monitor DPI awareness so WM_POINTER pixel coordinates are physical
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    InitializeCriticalSection(&g_cs);
    g_start = GetTickCount64();
    if (seconds > 0) g_deadline = g_start + (ULONGLONG)seconds * 1000;
    if (csvPath) g_csv = fopen(csvPath, "w");
    if (g_csv) fprintf(g_csv, "ms,type,flags,pressure,penFlags,pressureNorm,x,y,tiltX,tiltY\n");

    WNDCLASSW wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"GtdPenScope";
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32515));  // IDC_CROSS
    RegisterClassW(&wc);

    RECT r{ 0, 0, 760, 520 };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowW(L"GtdPenScope", L"PenScope - Windows Ink (WM_POINTER) 输入检测",
                              WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              r.right - r.left, r.bottom - r.top,
                              nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) { printf("CreateWindow failed %lu\n", GetLastError()); return 1; }

    printf("PenScope ready. Draw inside the window with the pen.\n");
    if (csvPath) printf("logging to %s\n", csvPath);
    fflush(stdout);

    if (g_deadline) SetTimer(hwnd, 1, 500, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_csv) fclose(g_csv);
    return 0;
}
