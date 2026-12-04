#include "common.h"
#include <mutex>
#include <cstdlib>

namespace gtd {

// ------------------------------------------------------------------ logging
static std::mutex g_logMutex;
static bool       g_verbose = false;

void LogSetVerbose(bool v) { g_verbose = v; }

static const char* LevelName(LogLevel l) {
    switch (l) {
        case LogLevel::Debug: return "DBG";
        case LogLevel::Info:  return "INF";
        case LogLevel::Warn:  return "WRN";
        default:              return "ERR";
    }
}

void Log(LogLevel level, const char* fmt, ...) {
    if (level == LogLevel::Debug && !g_verbose) return;

    SYSTEMTIME st;
    GetLocalTime(&st);

    char msg[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    std::lock_guard<std::mutex> lock(g_logMutex);
    fprintf(stderr, "[%02d:%02d:%02d.%03d] [%s] %s\n",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, LevelName(level), msg);
    fflush(stderr);
}

// ------------------------------------------------------------------ strings
std::string WstrToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring Utf8ToWstr(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

std::string Trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (unsigned char)s[b] <= ' ') ++b;
    while (e > b && (unsigned char)s[e - 1] <= ' ') --e;
    return s.substr(b, e - b);
}

std::string ToLower(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    out.push_back(cur);
    return out;
}

bool StartsWith(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

bool EqualsIgnoreCase(const std::string& a, const std::string& b) {
    return ToLower(a) == ToLower(b);
}

std::string Format(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return std::string(buf);
}

// ------------------------------------------------------------------ paths
std::wstring ExePath() {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if (n == 0) return L"";
    return std::wstring(buf, n);
}

std::wstring ExeDir() {
    std::wstring p = ExePath();
    size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : p.substr(0, pos);
}

std::string ExeDirUtf8() { return WstrToUtf8(ExeDir()); }

std::wstring DefaultDataDir() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    std::wstring base = (n > 0 && n < MAX_PATH) ? std::wstring(buf, n) : ExeDir();
    std::wstring dir = base + L"\\GraphicsTabletDriver";
    CreateDirectoryW(base.c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring DefaultConfigPath() {
    return DefaultDataDir() + L"\\config.json";
}

bool IsDirWritable(const std::wstring& dir) {
    if (dir.empty()) return false;
    std::wstring probe = dir;
    if (probe.back() != L'\\' && probe.back() != L'/') probe += L'\\';
    probe += L".gtd-write-probe";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

std::wstring ResolveConfigPath() {
    std::wstring local = DefaultDataDir();
    if (IsDirWritable(local)) return local + L"\\config.json";

    std::wstring exeDir = ExeDir();
    if (IsDirWritable(exeDir)) return exeDir + L"\\gtd.json";

    wchar_t buf[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"ProgramData", buf, MAX_PATH) > 0) {
        std::wstring dir = std::wstring(buf) + L"\\GraphicsTabletDriver";
        CreateDirectoryW(dir.c_str(), nullptr);
        if (IsDirWritable(dir)) return dir + L"\\config.json";
    }

    wchar_t tmp[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, tmp) > 0) {
        std::wstring dir = std::wstring(tmp) + L"GraphicsTabletDriver";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\config.json";
    }
    return local + L"\\config.json";
}

// ------------------------------------------------------------------ uptime
static uint64_t g_appStart = 0;

void AppMarkStart() { g_appStart = GetTickCount64(); }
uint64_t AppUptimeMs() { return g_appStart ? GetTickCount64() - g_appStart : 0; }

// ------------------------------------------------------------------ integrity
int ProcessIntegrityLevel() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return -1;

    DWORD len = 0;
    GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &len);
    if (len == 0) { CloseHandle(token); return -1; }

    std::vector<BYTE> buf(len);
    int rid = -1;
    if (GetTokenInformation(token, TokenIntegrityLevel, buf.data(), len, &len)) {
        auto* label = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf.data());
        DWORD* sub = GetSidSubAuthority(label->Label.Sid,
                                        (DWORD)(*GetSidSubAuthorityCount(label->Label.Sid) - 1));
        if (sub) rid = (int)*sub;
    }
    CloseHandle(token);
    return rid;
}

const char* IntegrityLevelName(int rid) {
    if (rid >= SECURITY_MANDATORY_SYSTEM_RID) return "System";
    if (rid >= SECURITY_MANDATORY_HIGH_RID)   return "High (elevated)";
    if (rid >= SECURITY_MANDATORY_MEDIUM_RID) return "Medium";
    if (rid >= SECURITY_MANDATORY_LOW_RID)    return "Low";
    return "Untrusted";
}

} // namespace gtd
