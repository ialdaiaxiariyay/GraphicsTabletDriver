// GraphicsTabletDriver - console front-end, lifecycle and Windows service host.
#include "common.h"
#include "config.h"
#include "driver.h"
#include "inject.h"
#include "tablet.h"
#include "web.h"
#include "webui.h"

#include <winsvc.h>
#include <shellapi.h>
#include <atomic>
#include <cstdlib>
#include <thread>
#include <cstring>


#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif
#ifdef _MSC_VER
#pragma comment(lib, "advapi32.lib")
#endif
#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#endif

namespace gtd {
void AppMarkStart();
uint64_t AppUptimeMs();
}

using namespace gtd;

// ---------------------------------------------------------------- globals
static std::atomic<bool>          g_stopRequested{ false };
static HANDLE                     g_stopEvent = nullptr;
static HANDLE                     g_instanceMutex = nullptr;
static SERVICE_STATUS_HANDLE      g_svcStatusHandle = nullptr;
static SERVICE_STATUS             g_svcStatus{};
static bool                       g_consoleMode = true;
static std::wstring               g_configPath;
static int                        g_cliPort = 0;      // 0 = use config
static std::string                g_cliBind;
static bool                       g_cliVerbose = false;
static std::string                g_deviceSpec;      // --device vid:pid

#define GTD_STOP_EVENT L"Local\\GraphicsTabletDriver.Stop"
#define GTD_INSTANCE   L"Local\\GraphicsTabletDriver.Instance"
#define GTD_SERVICE    L"GraphicsTabletDriver"

// ---------------------------------------------------------------- stop handling
static void RequestStop(const char* why) {
    if (g_stopRequested.exchange(true)) return;
    if (why && *why) LOGI("shutdown requested (%s)", why);
    if (g_stopEvent) SetEvent(g_stopEvent);
}

static BOOL WINAPI ConsoleCtrlHandler(DWORD type) {
    switch (type) {
        case CTRL_C_EVENT:        RequestStop("ctrl+c");            return TRUE;
        case CTRL_BREAK_EVENT:    RequestStop("ctrl+break");        return TRUE;
        case CTRL_CLOSE_EVENT:    RequestStop("console closed");    return TRUE;
        case CTRL_LOGOFF_EVENT:   RequestStop("user logoff");       return TRUE;
        case CTRL_SHUTDOWN_EVENT: RequestStop("system shutdown");   return TRUE;
        default: return FALSE;
    }
}

// ---------------------------------------------------------------- winsock
static bool EnsureWinsock() {
    static bool started = false;
    if (started) return true;
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    started = true;
    return true;
}

// ---------------------------------------------------------------- banner
static void PrintBanner(const Config& cfg, bool webStarted, const std::string& webErr) {
    DriverStatus st = Driver::Inst().Status();

    printf("\n");
    printf("  ==============================================================\n");
    printf("   %s %s   (graphics tablet driver)\n", GTD_NAME, GTD_VERSION);
    printf("  --------------------------------------------------------------\n");
    if (st.connected) {
        printf("   Tablet    : %s\n", st.product.empty() ? "(unnamed HID device)" : st.product.c_str());
        printf("   Device ID : VID %04X  PID %04X\n", st.vid, st.pid);
    } else {
        printf("   Tablet    : (not connected - waiting)\n");
    }
    if (cfg.web.enabled) {
        if (webStarted)
            printf("   Web config: %s  [STARTED]\n", WebServer::Inst().Url().c_str());
        else
            printf("   Web config: DISABLED (%s)\n", webErr.c_str());
    } else {
        printf("   Web config: DISABLED (--no-web)\n");
    }
    printf("   Config    : %s\n", WstrToUtf8(g_configPath).c_str());
    printf("   Injection : %s\n", Injector::Inst().Backend().c_str());
    printf("  --------------------------------------------------------------\n");
    printf("   This console owns the driver. Closing this window stops the\n");
    printf("   tablet driver *and* the web configuration service.\n");
    printf("  ==============================================================\n\n");
    fflush(stdout);
}

static void PrintDeviceState(bool connected, const DriverStatus& st) {
    if (connected) {
        printf("[tablet] connected: %s  VID %04X PID %04X\n",
               st.product.empty() ? "(unnamed)" : st.product.c_str(), st.vid, st.pid);
    } else {
        printf("[tablet] disconnected - waiting for the device\n");
    }
    fflush(stdout);
}

// ---------------------------------------------------------------- http client
static std::string HttpGetLocal(int port, const std::string& path) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return {};
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        return {};
    }
    DWORD timeout = 2000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
    std::string req = "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    send(s, req.c_str(), (int)req.size(), 0);
    std::string out;
    char buf[4096];
    for (;;) {
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        out.append(buf, (size_t)n);
    }
    closesocket(s);
    size_t p = out.find("\r\n\r\n");
    return p == std::string::npos ? out : out.substr(p + 4);
}

// ---------------------------------------------------------------- core run
static int RunCore() {
    Config cfg = ConfigManager::Inst().Get();

    // CLI overrides win over the stored configuration, and are persisted so the
    // service and later consoles share the same settings.
    bool configChanged = false;
    if (g_cliPort > 0 && g_cliPort != cfg.web.port) { cfg.web.port = g_cliPort; configChanged = true; }
    if (!g_cliBind.empty() && g_cliBind != cfg.web.bind) { cfg.web.bind = g_cliBind; configChanged = true; }
    if (g_cliVerbose && !cfg.verbose) { cfg.verbose = true; configChanged = true; }
    if (configChanged) {
        ConfigManager::Inst().Set(cfg);
        std::string err;
        ConfigManager::Inst().Save(&err);
    }
    LogSetVerbose(cfg.verbose);

    Injector::Inst().Init();
    Driver::Inst().Start();

    bool webStarted = false;
    std::string webErr;
    if (cfg.web.enabled) {
        // wait (briefly) for the driver to publish its first device state
        for (int i = 0; i < 20 && !Driver::Inst().Status().connected; ++i) Sleep(25);

        if (!WebServer::Inst().Start(cfg.web.port, cfg.web.bind, &webErr)) {
            LOGE("web server failed to start: %s", webErr.c_str());
        } else {
            webStarted = true;
        }
    }

    PrintBanner(ConfigManager::Inst().Get(), webStarted, webErr);

    // Console lifetime: block until a stop request arrives (ctrl+c, window close,
    // service stop, or `gtd stop`).
    bool lastConnected = Driver::Inst().Status().connected;
    PrintDeviceState(lastConnected, Driver::Inst().Status());

    while (!g_stopRequested.load()) {
        DWORD wait = WaitForSingleObject(g_stopEvent, 500);
        if (wait == WAIT_OBJECT_0) break;

        DriverStatus st = Driver::Inst().Status();
        if (st.connected != lastConnected) {
            lastConnected = st.connected;
            PrintDeviceState(lastConnected, st);
        }
    }

    printf("\n[gtd] shutting down...\n");
    fflush(stdout);

    WebServer::Inst().Stop();
    Driver::Inst().Stop();
    Injector::Inst().Shutdown();

    if (g_consoleMode) {
        printf("[gtd] web configuration service stopped, driver exited.\n");
        fflush(stdout);
    }
    LOGI("stopped");
    return 0;
}

// ---------------------------------------------------------------- service
static void WINAPI ServiceCtrlHandler(DWORD ctrl) {
    switch (ctrl) {
        case SERVICE_CONTROL_STOP:
        case SERVICE_CONTROL_SHUTDOWN:
            g_svcStatus.dwCurrentState = SERVICE_STOP_PENDING;
            g_svcStatus.dwWaitHint = 5000;
            SetServiceStatus(g_svcStatusHandle, &g_svcStatus);
            RequestStop("service stop");
            break;
        case SERVICE_CONTROL_INTERROGATE:
            SetServiceStatus(g_svcStatusHandle, &g_svcStatus);
            break;
        default:
            break;
    }
}

static void WINAPI ServiceMain(DWORD, LPWSTR*) {
    g_consoleMode = false;
    g_svcStatusHandle = RegisterServiceCtrlHandlerW(GTD_SERVICE, ServiceCtrlHandler);
    if (!g_svcStatusHandle) return;

    ZeroMemory(&g_svcStatus, sizeof(g_svcStatus));
    g_svcStatus.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_svcStatus.dwCurrentState = SERVICE_RUNNING;
    g_svcStatus.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN;
    g_svcStatus.dwWin32ExitCode = NO_ERROR;
    SetServiceStatus(g_svcStatusHandle, &g_svcStatus);

    RunCore();

    g_svcStatus.dwCurrentState = SERVICE_STOPPED;
    g_svcStatus.dwControlsAccepted = 0;
    SetServiceStatus(g_svcStatusHandle, &g_svcStatus);
}

static int RunAsService() {
    SERVICE_TABLE_ENTRYW table[] = {
        { (LPWSTR)GTD_SERVICE, (LPSERVICE_MAIN_FUNCTIONW)ServiceMain },
        { nullptr, nullptr }
    };
    if (!StartServiceCtrlDispatcherW(table)) {
        DWORD err = GetLastError();
        if (err == ERROR_FAILED_SERVICE_CONTROLLER_CONNECT)
            fprintf(stderr, "[gtd] not started by the service manager; use `gtd run` instead.\n");
        else
            fprintf(stderr, "[gtd] StartServiceCtrlDispatcher failed (%lu)\n", err);
        return 1;
    }
    return 0;
}

static int InstallService() {
    wchar_t exe[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);

    std::wstring binPath = L"\"" + std::wstring(exe) + L"\" service";
    if (!g_configPath.empty()) binPath += L" --config \"" + g_configPath + L"\"";
    if (g_cliPort > 0) binPath += L" --port " + std::to_wstring(g_cliPort);

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE);
    if (!scm) {
        LOGE("OpenSCManager failed (%lu) - run this command as administrator", GetLastError());
        return 5;
    }

    SC_HANDLE svc = CreateServiceW(
        scm, GTD_SERVICE, L"Graphics Tablet Driver",
        SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START,
        SERVICE_ERROR_NORMAL, binPath.c_str(), nullptr, nullptr, nullptr,
        L"LocalSystem", nullptr);

    if (!svc) {
        DWORD err = GetLastError();
        CloseServiceHandle(scm);
        if (err == ERROR_SERVICE_EXISTS) {
            fprintf(stderr, "Service already installed. Use `gtd uninstall` first.\n");
            return 1;
        }
        LOGE("CreateService failed (%lu) - run this command as administrator", err);
        return 5;
    }

    SERVICE_DESCRIPTIONW desc{};
    desc.lpDescription = (LPWSTR)L"Reads the pen tablet HID stream and injects pressure-sensitive "
                                  L"pointer input. Configuration: built-in web UI.";
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, &desc);

    SC_ACTION actions[3] = {};
    for (auto& a : actions) { a.Type = SC_ACTION_RESTART; a.Delay = 3000; }
    SERVICE_FAILURE_ACTIONSW fa{};
    fa.dwResetPeriod = 86400;
    fa.cActions = 3;
    fa.lpsaActions = actions;
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_FAILURE_ACTIONS, &fa);

    printf("Service installed: %s\n", WstrToUtf8(binPath).c_str());
    printf("Start it with:  sc start %ls\n", GTD_SERVICE);
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return 0;
}

static int UninstallService() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) {
        LOGE("OpenSCManager failed (%lu) - run this command as administrator", GetLastError());
        return 5;
    }
    SC_HANDLE svc = OpenServiceW(scm, GTD_SERVICE, SERVICE_STOP | DELETE | SERVICE_QUERY_STATUS);
    if (!svc) {
        DWORD err = GetLastError();
        CloseServiceHandle(scm);
        if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
            fprintf(stderr, "Service is not installed.\n");
            return 1;
        }
        LOGE("OpenService failed (%lu)", err);
        return 5;
    }

    SERVICE_STATUS status{};
    if (ControlService(svc, SERVICE_CONTROL_STOP, &status)) {
        printf("Stopping service...\n");
        for (int i = 0; i < 50 && status.dwCurrentState != SERVICE_STOPPED; ++i) {
            Sleep(100);
            QueryServiceStatus(svc, &status);
        }
    }
    bool ok = DeleteService(svc) != 0;
    if (ok) printf("Service uninstalled.\n");
    else LOGE("DeleteService failed (%lu)", GetLastError());

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return ok ? 0 : 1;
}

static int ShowStatus(int port) {
    std::string body = HttpGetLocal(port, "/api/status");
    if (body.empty()) {
        printf("No running instance on port %d.\n", port);
        return 1;
    }
    Json j;
    std::string err;
    if (!Json::parse(body, j, &err)) {
        printf("Unexpected response from port %d.\n", port);
        return 1;
    }
    const Json* drv = j.find("driver");
    const Json* web = j.find("web");
    printf("%s %s  (pid %d, uptime %llds)\n", GTD_NAME,
           j.find("version") ? j.find("version")->asString().c_str() : "?",
           j.find("pid") ? j.find("pid")->asInt(0) : 0,
           (long long)(j.find("uptimeMs") ? j.find("uptimeMs")->asNumber(0) / 1000.0 : 0));
    if (drv) {
        bool connected = drv->find("connected") && drv->find("connected")->asBool();
        printf("  tablet    : %s\n", connected ? "connected" : "not connected");
        if (connected) {
            printf("  product   : %s\n", drv->find("product")->asString().c_str());
            printf("  vid/pid   : %04X / %04X\n", drv->find("vid")->asInt(0), drv->find("pid")->asInt(0));
            printf("  packets   : %lld  (%.0f Hz)\n",
                   (long long)drv->find("packets")->asNumber(0), drv->find("rate")->asNumber(0));
        }
        printf("  injection : %s\n", drv->find("backend")->asString().c_str());
        std::string le = drv->find("lastError")->asString();
        if (!le.empty()) printf("  last error: %s\n", le.c_str());
    }
    if (web) printf("  web       : %s\n", web->find("url")->asString().c_str());
    return 0;
}

// ---------------------------------------------------------------- args
static void PrintUsage() {
    printf(
        "%s %s - graphics tablet driver with a web configuration UI\n\n"
        "Usage:\n"
        "  gtd [run] [options]      Run the driver in this console. Closing the window\n"
        "                           stops the driver and its web config service.\n"
        "  gtd status               Query the running instance.\n"
        "  gtd stop                 Ask a running instance to shut down.\n"
        "  gtd install              Install as a Windows service (background, admin).\n"
        "  gtd uninstall            Remove the Windows service (admin).\n"
        "  gtd help | --help        This help.\n\n"
        "Options:\n"
        "  --port <n>        Web config port (default %d). Also GTD_PORT.\n"
        "  --bind <addr>     Web bind address (default 127.0.0.1, 0.0.0.0 for LAN).\n"
        "  --config <path>   Configuration file (default %%LOCALAPPDATA%%\\GraphicsTabletDriver\\config.json).\n"
        "  --device <vid:pid>  Force a specific tablet, e.g. 0x1234:0x5678.\n"
        "  --no-web          Do not start the web configuration server.\n"
        "  --verbose         Verbose console logging.\n"
        "  --version         Print the version.\n\n"
        "Examples:\n"
        "  gtd                          start with the web UI on http://127.0.0.1:10240/\n"
        "  gtd --port 8080              same, on a different port\n"
        "  gtd install --port 10240     run as a background service at boot\n",
        GTD_NAME, GTD_VERSION, GTD_DEFAULT_PORT);
}

static bool ParseArgs(int argc, wchar_t** argv, std::string& command, bool& noWeb) {
    command = "run";
    noWeb = false;
    bool first = true;

    for (int i = 1; i < argc; ++i) {
        std::wstring w = argv[i];
        std::string a = WstrToUtf8(w);

        auto nextValue = [&](const char* name) -> std::string {
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value for %s\n", name);
                exit(2);
            }
            return WstrToUtf8(argv[++i]);
        };

        if (a == "--port" || a == "-p") {
            g_cliPort = atoi(nextValue("--port").c_str());
            if (g_cliPort < 1 || g_cliPort > 65535) { fprintf(stderr, "invalid port\n"); return false; }
        } else if (a == "--bind") {
            g_cliBind = nextValue("--bind");
        } else if (a == "--config" || a == "-c") {
            g_configPath = Utf8ToWstr(nextValue("--config"));
        } else if (a == "--device") {
            std::string spec = nextValue("--device");
            size_t sep = spec.find(':');
            if (sep == std::string::npos) { fprintf(stderr, "--device expects vid:pid\n"); return false; }
            // applied after the config is loaded
            g_deviceSpec = spec;
        } else if (a == "--no-web") {
            noWeb = true;
        } else if (a == "--verbose" || a == "-v") {
            g_cliVerbose = true;
        } else if (a == "--help" || a == "-h" || a == "/?") {
            command = "help";
            return true;
        } else if (a == "--version") {
            command = "version";
            return true;
        } else if (a.size() && a[0] == '-') {
            fprintf(stderr, "unknown option: %s\n", a.c_str());
            return false;
        } else if (first) {
            command = a;
            first = false;
        }
    }
    return true;
}


static void ApplyDeviceSpec() {
    if (g_deviceSpec.empty()) return;
    auto parts = Split(g_deviceSpec, ':');
    if (parts.size() != 2) return;
    unsigned vid = (unsigned)strtoul(parts[0].c_str(), nullptr, 0);
    unsigned pid = (unsigned)strtoul(parts[1].c_str(), nullptr, 0);
    ConfigManager::Inst().Mutate([&](Config& c) {
        c.device.mode = "vidpid";
        c.device.vid = vid;
        c.device.pid = pid;
    });
    LOGI("device forced to VID %04X PID %04X", vid, pid);
}

// ---------------------------------------------------------------- main
static int GtdMain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleTitleW(L"GraphicsTabletDriver - tablet driver + web config (closing this window stops it)");

    AppMarkStart();

    std::string command;
    bool noWeb = false;
    if (!ParseArgs(argc, argv, command, noWeb)) {
        PrintUsage();
        return 2;
    }

    if (command == "help") { PrintUsage(); return 0; }
    if (command == "version") { printf("%s %s\n", GTD_NAME, GTD_VERSION); return 0; }

    // config path resolution
    if (g_configPath.empty()) {
        wchar_t env[MAX_PATH] = {};
        DWORD n = GetEnvironmentVariableW(L"GTD_CONFIG", env, MAX_PATH);
        g_configPath = (n > 0 && n < MAX_PATH) ? std::wstring(env, n) : ResolveConfigPath();
    }
    ConfigManager::Inst().SetPath(g_configPath);

    // port from the environment when neither CLI nor config provides one
    if (g_cliPort == 0) {
        wchar_t env[32] = {};
        DWORD n = GetEnvironmentVariableW(L"GTD_PORT", env, 32);
        if (n > 0) g_cliPort = _wtoi(env);
    }

    std::string cfgErr;
    if (!ConfigManager::Inst().Load(&cfgErr) && !cfgErr.empty())
        LOGW("config: %s", cfgErr.c_str());
    if (!IsDirWritable(ConfigManager::Inst().Path().substr(0, ConfigManager::Inst().Path().find_last_of(L"\\/"))))
        LOGE("configuration directory is not writable: %s", WstrToUtf8(ConfigManager::Inst().Path()).c_str());

    ApplyDeviceSpec();

    if (noWeb) {
        ConfigManager::Inst().Mutate([](Config& c) { c.web.enabled = false; });
    }

    EnsureWinsock();   // needed by `status` (HTTP client) and `run` (server)

    if (command == "stop") {
        HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, GTD_STOP_EVENT);
        if (!ev) {
            fprintf(stderr, "No running instance found.\n");
            return 1;
        }
        SetEvent(ev);
        CloseHandle(ev);
        printf("Stop request sent.\n");
        return 0;
    }

    if (command == "status") {
        Config cfg = ConfigManager::Inst().Get();
        int port = g_cliPort > 0 ? g_cliPort : cfg.web.port;
        return ShowStatus(port);
    }

    if (command == "install")   return InstallService();
    if (command == "uninstall") return UninstallService();
    if (command == "service")   return RunAsService();

    if (command != "run") {
        fprintf(stderr, "unknown command: %s\n\n", command.c_str());
        PrintUsage();
        return 2;
    }

    // ---- run
    if (!EnsureWinsock()) {
        LOGE("WSAStartup failed");
        return 1;
    }

    g_instanceMutex = CreateMutexW(nullptr, TRUE, GTD_INSTANCE);
    if (g_instanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        fprintf(stderr, "%s is already running in this session.\n"
                        "Use `gtd status`, or `gtd stop` to stop it.\n", GTD_NAME);
        return 3;
    }

    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, GTD_STOP_EVENT);
    if (!g_stopEvent) {
        LOGE("CreateEvent failed (%lu)", GetLastError());
        return 1;
    }

    // a `gtd stop` issued before this point would have been lost - clear it now
    if (WaitForSingleObject(g_stopEvent, 0) == WAIT_OBJECT_0) ResetEvent(g_stopEvent);

    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

    int rc = RunCore();

    if (g_instanceMutex) CloseHandle(g_instanceMutex);
    if (g_stopEvent) CloseHandle(g_stopEvent);
    return rc;
}

// Portable entry point: wmain would need different CRT flags on MinGW/MSVC.
int main() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    int rc = GtdMain(argc, argv);
    LocalFree(argv);
    return rc;
}
