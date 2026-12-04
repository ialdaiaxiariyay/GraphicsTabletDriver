// GraphicsTabletDriver - shared declarations
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <string>
#include <vector>
#include <cstdint>
#include <cstdio>
#include <cstdarg>

// ---------------------------------------------------------------- version
#define GTD_NAME          "GraphicsTabletDriver"
#define GTD_VERSION       "1.0.0"
#define GTD_DEFAULT_PORT  10240

namespace gtd {

enum class LogLevel { Debug = 0, Info, Warn, Error };

void LogSetVerbose(bool v);
void Log(LogLevel level, const char* fmt, ...);

#define LOGD(...) ::gtd::Log(::gtd::LogLevel::Debug, __VA_ARGS__)
#define LOGI(...) ::gtd::Log(::gtd::LogLevel::Info,  __VA_ARGS__)
#define LOGW(...) ::gtd::Log(::gtd::LogLevel::Warn,  __VA_ARGS__)
#define LOGE(...) ::gtd::Log(::gtd::LogLevel::Error, __VA_ARGS__)

// ---------------------------------------------------------------- string utils
std::string  WstrToUtf8(const std::wstring& w);
std::wstring Utf8ToWstr(const std::string& s);
std::string  Trim(const std::string& s);
std::string  ToLower(std::string s);
std::vector<std::string> Split(const std::string& s, char sep);
bool  StartsWith(const std::string& s, const std::string& p);
bool  EqualsIgnoreCase(const std::string& a, const std::string& b);
std::string Format(const char* fmt, ...);

std::wstring ExePath();
std::wstring ExeDir();
std::string  ExeDirUtf8();
std::wstring DefaultDataDir();
std::wstring DefaultConfigPath();
bool         IsDirWritable(const std::wstring& dir);
// Picks the first writable location: %LOCALAPPDATA%, exe dir, %ProgramData%, %TEMP%.
std::wstring ResolveConfigPath();

// process uptime
void     AppMarkStart();
uint64_t AppUptimeMs();

// Process integrity level (SECURITY_MANDATORY_*_RID); <0 when unknown.
int  ProcessIntegrityLevel();
const char* IntegrityLevelName(int rid);

} // namespace gtd
