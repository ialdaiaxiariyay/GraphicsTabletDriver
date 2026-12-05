#include "web.h"
#include "config.h"
#include "driver.h"
#include "inject.h"
#include "tablet.h"
#include "webui.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstring>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif

namespace gtd {

// ---------------------------------------------------------------- responses
HttpResponse HttpResponse::JsonResponse(const Json& j, int status) {
    HttpResponse r;
    r.status = status;
    r.contentType = "application/json; charset=utf-8";
    r.body = j.dump(2);
    return r;
}

HttpResponse HttpResponse::Text(const std::string& s, const char* ct, int status) {
    HttpResponse r;
    r.status = status;
    r.contentType = ct;
    r.body = s;
    return r;
}

HttpResponse HttpResponse::Error(int status, const std::string& message) {
    Json j = Json::MakeObject();
    j.set("ok", false);
    j.set("error", message);
    return JsonResponse(j, status);
}

static const char* StatusText(int code) {
    switch (code) {
        case 200: return "OK";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 500: return "Internal Server Error";
        default:  return "OK";
    }
}

// ---------------------------------------------------------------- json merge
static Json MergeJson(const Json& base, const Json& patch) {
    if (!base.isObject() || !patch.isObject()) return patch;
    Json out = base;
    for (auto& kv : patch.items()) {
        const Json* cur = out.find(kv.first);
        if (cur && cur->isObject() && kv.second.isObject())
            out.set(kv.first, MergeJson(*cur, kv.second));
        else
            out.set(kv.first, kv.second);
    }
    return out;
}

// ---------------------------------------------------------------- server
WebServer& WebServer::Inst() {
    static WebServer inst;
    return inst;
}

std::string WebServer::BindAddr() const {
    std::lock_guard<std::mutex> lock(mu_);
    return bind_;
}

std::string WebServer::Url() const {
    std::string host = BindAddr();
    if (host == "0.0.0.0" || host == "::" || host.empty()) host = "127.0.0.1";
    return Format("http://%s:%d/", host.c_str(), Port());
}

bool WebServer::Start(int port, const std::string& bindAddr, std::string* err) {
    if (running_.load()) {
        if (err) *err = "web server already running";
        return false;
    }
    port_ = port;
    {
        std::lock_guard<std::mutex> lock(mu_);
        bind_ = bindAddr;
    }
    stop_ = false;
    rebind_ = false;
    running_ = true;
    thread_ = std::thread(&WebServer::AcceptLoop, this, bindAddr);
    return true;
}

void WebServer::RequestRebind() { rebind_ = true; }

void WebServer::Stop() {
    if (!running_.load() && !thread_.joinable()) return;
    stop_ = true;
    if (listen_ != INVALID_SOCKET) {
        // closing the socket makes select() return immediately
        closesocket(listen_);
        listen_ = INVALID_SOCKET;
    }
    if (thread_.joinable()) thread_.join();
    running_ = false;
}

static bool CreateListener(const std::string& bindAddr, int port, SOCKET* out, std::string* err) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        if (err) *err = Format("socket() failed (%d)", WSAGetLastError());
        return false;
    }
    BOOL yes = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    if (bindAddr.empty() || bindAddr == "*" || bindAddr == "any")
        addr.sin_addr.s_addr = INADDR_ANY;
    else if (InetPtonA(AF_INET, bindAddr.c_str(), &addr.sin_addr) != 1)
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(s, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        int e = WSAGetLastError();
        if (err) *err = (e == WSAEADDRINUSE)
                ? Format("port %d is already in use", port)
                : Format("bind() on port %d failed (%d)", port, e);
        closesocket(s);
        return false;
    }
    if (listen(s, 16) == SOCKET_ERROR) {
        if (err) *err = Format("listen() failed (%d)", WSAGetLastError());
        closesocket(s);
        return false;
    }
    *out = s;
    return true;
}

void WebServer::AcceptLoop(std::string bindAddr) {
    std::string err;
    if (!CreateListener(bindAddr, Port(), &listen_, &err)) {
        LOGE("web server: %s", err.c_str());
        running_ = false;
        return;
    }
    LOGI("web config server listening on %s", Url().c_str());

    while (!stop_.load()) {
        if (rebind_.exchange(false)) {
            std::string newBind;
            int newPort;
            {
                Config cfg = ConfigManager::Inst().Get();
                newPort = cfg.web.port;
                newBind = cfg.web.bind;
            }
            if (newBind != bindAddr || newPort != Port()) {
                SOCKET old = listen_;
                listen_ = INVALID_SOCKET;
                if (old != INVALID_SOCKET) closesocket(old);
                port_ = newPort;
                {
                    std::lock_guard<std::mutex> lock(mu_);
                    bind_ = newBind;
                }
                bindAddr = newBind;
                std::string e2;
                if (!CreateListener(bindAddr, newPort, &listen_, &e2)) {
                    LOGE("web server rebind failed: %s", e2.c_str());
                    Sleep(1000);
                    listen_ = INVALID_SOCKET;
                    stop_ = true;
                    break;
                }
                LOGI("web config server listening on %s", Url().c_str());
            }
        }

        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(listen_, &rd);
        timeval tv{ 0, 200000 };
        int n = select(0, &rd, nullptr, nullptr, &tv);
        if (n <= 0) continue;

        SOCKET client = accept(listen_, nullptr, nullptr);
        if (client == INVALID_SOCKET) continue;
        std::thread(&WebServer::HandleClient, this, client).detach();
    }

    if (listen_ != INVALID_SOCKET) {
        closesocket(listen_);
        listen_ = INVALID_SOCKET;
    }
    running_ = false;
}

// ---------------------------------------------------------------- http
static std::string HttpResponseString(const HttpResponse& r) {
    std::string out;
    out.reserve(r.body.size() + 256);
    out += "HTTP/1.1 " + std::to_string(r.status) + " " + StatusText(r.status) + "\r\n";
    out += "Content-Type: " + r.contentType + "\r\n";
    out += "Content-Length: " + std::to_string(r.body.size()) + "\r\n";
    out += "Cache-Control: no-store\r\n";
    out += "Connection: close\r\n";
    out += "X-Content-Type-Options: nosniff\r\n";
    if (!r.extraHeaders.empty()) out += r.extraHeaders;
    out += "\r\n";
    out += r.body;
    return out;
}

static bool SendAll(SOCKET s, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int n = send(s, data + sent, (int)(len - sent), 0);
        if (n <= 0) return false;
        sent += (size_t)n;
    }
    return true;
}

void WebServer::HandleClient(SOCKET sock) {
    DWORD timeout = 5000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&timeout, sizeof(timeout));

    std::string data;
    data.reserve(8192);
    char buf[8192];
    size_t headerEnd = std::string::npos;
    size_t contentLength = 0;

    for (;;) {
        if (headerEnd == std::string::npos) {
            headerEnd = data.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                std::string headers = ToLower(data.substr(0, headerEnd));
                size_t p = headers.find("content-length:");
                if (p != std::string::npos) contentLength = (size_t)atol(headers.c_str() + p + 15);
                if (contentLength > 4u * 1024 * 1024) {
                    SendAll(sock, "HTTP/1.1 413 Payload Too Large\r\nContent-Length: 0\r\n\r\n", 52);
                    closesocket(sock);
                    return;
                }
            }
        }
        if (headerEnd != std::string::npos && data.size() >= headerEnd + 4 + contentLength) break;
        if (data.size() > 8u * 1024 * 1024) break;

        int n = recv(sock, buf, sizeof(buf), 0);
        if (n <= 0) break;
        data.append(buf, (size_t)n);
    }

    HttpRequest req;
    HttpResponse resp;
    if (data.empty()) { closesocket(sock); return; }

    size_t lineEnd = data.find("\r\n");
    std::string requestLine = data.substr(0, lineEnd == std::string::npos ? data.size() : lineEnd);
    {
        auto parts = Split(requestLine, ' ');
        if (parts.size() >= 2) {
            req.method = parts[0];
            std::string target = parts[1];
            size_t q = target.find('?');
            if (q != std::string::npos) {
                req.path = target.substr(0, q);
                req.query = target.substr(q + 1);
            } else {
                req.path = target;
            }
        }
    }

    if (headerEnd != std::string::npos && contentLength > 0) {
        size_t bodyStart = headerEnd + 4;
        if (data.size() >= bodyStart) {
            req.body = data.substr(bodyStart, contentLength);
        }
    }

    if (req.method.empty() || req.path.empty()) {
        resp = HttpResponse::Error(400, "malformed request");
    } else {
        try {
            resp = Route(req);
        } catch (const std::exception& ex) {
            resp = HttpResponse::Error(500, ex.what());
        }
    }

    if (resp.stream) {
        StreamEvents(sock);   // owns the socket from here on
        return;
    }

    requests_++;
    std::string raw = HttpResponseString(resp);
    SendAll(sock, raw.data(), raw.size());
    shutdown(sock, SD_SEND);
    closesocket(sock);
}

// ---------------------------------------------------------------- event stream
void WebServer::StreamEvents(SOCKET sock) {
    static const char header[] =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/event-stream; charset=utf-8\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n"
        "X-Accel-Buffering: no\r\n"
        "\r\n";
    if (!SendAll(sock, header, sizeof(header) - 1)) {
        closesocket(sock);
        return;
    }

    requests_++;
    uint64_t lastSeq = 0;
    ULONGLONG start = GetTickCount64();
    ULONGLONG lastBeat = start;

    while (!stop_.load() && GetTickCount64() - start < 600000) {
        TabletSample s{};
        bool have = Driver::Inst().LastSample(s);
        ULONGLONG now = GetTickCount64();

        if (have && (s.seq != lastSeq || now - lastBeat > 250)) {
            lastSeq = s.seq;
            lastBeat = now;
            char buf[256];
            int n = snprintf(buf, sizeof buf,
                "data: {\"seq\":%llu,\"x\":%d,\"y\":%d,\"p\":%d,\"tip\":%d,\"in\":%d,\"btn\":%u}\n\n",
                (unsigned long long)s.seq, s.x, s.y, s.pressure,
                s.tip ? 1 : 0, s.inRange ? 1 : 0, s.buttons);
            if (n <= 0 || !SendAll(sock, buf, (size_t)n)) break;
        } else if (!have && now - lastBeat > 1000) {
            lastBeat = now;
            if (!SendAll(sock, ": idle\n\n", 8)) break;
        }
        Sleep(6);
    }

    shutdown(sock, SD_SEND);
    closesocket(sock);
}

// ---------------------------------------------------------------- routes
HttpResponse WebServer::Route(const HttpRequest& req) {
    const std::string& path = req.path;
    const std::string& method = req.method;

    // ---- static assets
    if (method == "GET" || method == "HEAD") {
        if (path == "/" || path == "/index.html")
            return HttpResponse::Text(kAssetIndexHtml, "text/html; charset=utf-8");
        if (path == "/i18n.js")
            return HttpResponse::Text(kAssetI18nJs, "application/javascript; charset=utf-8");
        if (path == "/app.js")
            return HttpResponse::Text(kAssetAppJs, "application/javascript; charset=utf-8");
        if (path == "/style.css")
            return HttpResponse::Text(kAssetStyleCss, "text/css; charset=utf-8");
        if (path == "/favicon.ico")
            return HttpResponse::Text("", "image/x-icon", 204);
    }

    if (!StartsWith(path, "/api/")) return HttpResponse::Error(404, "not found");

    // ---- API
    if (path == "/api/status" && method == "GET") {
        Json j = Json::MakeObject();
        j.set("ok", true);
        j.set("name", GTD_NAME);
        j.set("version", GTD_VERSION);
        j.set("uptimeMs", (long long)AppUptimeMs());
        j.set("pid", (unsigned)GetCurrentProcessId());
        j.set("driver", Driver::Inst().StatusJson());

        Json w = Json::MakeObject();
        w.set("running", Running());
        w.set("port", Port());
        w.set("bind", BindAddr());
        w.set("url", Url());
        w.set("requests", (long long)RequestCount());
        j.set("web", w);
        return HttpResponse::JsonResponse(j);
    }

    if (path == "/api/config" && method == "GET") {
        Config cfg = ConfigManager::Inst().Get();
        return HttpResponse::JsonResponse(cfg.toJson());
    }

    if (path == "/api/config" && (method == "PUT" || method == "POST")) {
        Json patch;
        std::string perr;
        if (!Json::parse(req.body, patch, &perr))
            return HttpResponse::Error(400, "invalid JSON: " + perr);

        Config cur = ConfigManager::Inst().Get();
        Json merged = MergeJson(cur.toJson(), patch);

        Config next;
        std::string verr;
        if (!next.fromJson(merged, &verr))
            return HttpResponse::Error(400, verr.empty() ? "invalid configuration" : verr);

        // rebind only when the listener settings actually changed
        bool needRebind = (next.web.port != cur.web.port) || (next.web.bind != cur.web.bind);
        int  oldPort = cur.web.port;

        ConfigManager::Inst().Set(next);
        std::string serr;
        if (!ConfigManager::Inst().Save(&serr))
            LOGW("config save failed: %s", serr.c_str());

        if (needRebind) {
            LOGI("web port changes %d -> %d, rebinding", oldPort, next.web.port);
            RequestRebind();
        }
        Driver::Inst().Reconnect();
        Injector::Inst().RefreshScreens();

        Json out = Json::MakeObject();
        out.set("ok", true);
        out.set("config", next.toJson());
        out.set("rebind", needRebind);
        out.set("configPath", WstrToUtf8(ConfigManager::Inst().Path()));
        return HttpResponse::JsonResponse(out);
    }

    if (path == "/api/config/reset" && method == "POST") {
        Config def;
        ConfigManager::Inst().Set(def);
        std::string serr;
        ConfigManager::Inst().Save(&serr);
        RequestRebind();
        Driver::Inst().Reconnect();
        return HttpResponse::JsonResponse(def.toJson());
    }

    if (path == "/api/devices" && method == "GET") {
        Json j = Json::MakeObject();
        j.set("ok", true);
        j.set("devices", Driver::Inst().DevicesJson());
        return HttpResponse::JsonResponse(j);
    }

    if (path == "/api/monitors" && method == "GET") {
        Json j = Json::MakeObject();
        j.set("ok", true);
        auto& inj = Injector::Inst();
        j.set("monitors", inj.MonitorsJson());
        RECT v = inj.VirtualDesktop();
        Json vd = Json::MakeObject();
        vd.set("left", (int)v.left);
        vd.set("top", (int)v.top);
        vd.set("width", (int)(v.right - v.left));
        vd.set("height", (int)(v.bottom - v.top));
        j.set("desktop", vd);
        return HttpResponse::JsonResponse(j);
    }

    if (path == "/api/test/pen" && method == "POST") {
        Json body;
        std::string perr;
        if (!req.body.empty() && !Json::parse(req.body, body, &perr))
            return HttpResponse::Error(400, "invalid JSON");
        RECT v = Injector::Inst().VirtualDesktop();
        int x = body.has("x") ? body.find("x")->asInt((int)(v.left + (v.right - v.left) / 2))
                              : (int)(v.left + (v.right - v.left) / 2);
        int y = body.has("y") ? body.find("y")->asInt((int)(v.top + (v.bottom - v.top) / 2))
                              : (int)(v.top + (v.bottom - v.top) / 2);
        int p = body.has("pressure") ? body.find("pressure")->asInt(512) : 512;
        bool ok = Injector::Inst().TestPen(x, y, p);
        Json j = Json::MakeObject();
        j.set("ok", ok);
        j.set("x", x);
        j.set("y", y);
        j.set("pressure", p);
        j.set("backend", Injector::Inst().Backend());
        if (!ok) j.set("error", "synthetic pen backend unavailable");
        return HttpResponse::JsonResponse(j, ok ? 200 : 503);
    }

    if (path == "/api/test/mouse" && method == "POST") {
        Json body;
        std::string perr;
        if (!req.body.empty() && !Json::parse(req.body, body, &perr))
            return HttpResponse::Error(400, "invalid JSON");
        RECT v = Injector::Inst().VirtualDesktop();
        int x = body.has("x") ? body.find("x")->asInt((int)(v.left + (v.right - v.left) / 2)) : 100;
        int y = body.has("y") ? body.find("y")->asInt((int)(v.top + (v.bottom - v.top) / 2)) : 100;
        Injector::Inst().MoveMouseAbsolute(x, y);
        Json j = Json::MakeObject();
        j.set("ok", true);
        j.set("x", x);
        j.set("y", y);
        return HttpResponse::JsonResponse(j);
    }

    if (path == "/api/events" && method == "GET") {
        HttpResponse r;
        r.stream = true;
        r.contentType = "text/event-stream; charset=utf-8";
        return r;
    }

    if (path == "/api/debug/sample" && method == "POST") {
        Json b;
        std::string perr;
        if (!req.body.empty() && !Json::parse(req.body, b, &perr))
            return HttpResponse::Error(400, "invalid JSON");
        DriverStatus st = Driver::Inst().Status();
        if (!st.connected) return HttpResponse::Error(409, "tablet not connected");

        TabletSample s{};
        s.x = b.has("x") ? b.find("x")->asInt(0) : 16000;
        s.y = b.has("y") ? b.find("y")->asInt(0) : 16000;
        s.pressure = b.has("p") ? b.find("p")->asInt(0) : 0;
        s.tip = b.has("tip") ? b.find("tip")->asBool(false) : false;
        s.eraser = b.has("eraser") ? b.find("eraser")->asBool(false) : false;
        s.barrel = b.has("barrel") ? b.find("barrel")->asBool(false) : false;
        s.inRange = true;

        Config cfg = ConfigManager::Inst().Get();
        Injector::Inst().Process(s, st.caps, cfg);

        Json j = Json::MakeObject();
        j.set("ok", true);
        j.set("injected", Injector::Inst().InjectedLogJson());
        return HttpResponse::JsonResponse(j);
    }

    if (path == "/api/debug/injected" && method == "GET") {
        Json j = Json::MakeObject();
        j.set("ok", true);
        j.set("events", Injector::Inst().InjectedLogJson());
        return HttpResponse::JsonResponse(j);
    }

    if (path == "/api/debug/injected/clear" && method == "POST") {
        Injector::Inst().ClearInjectedLog();
        Json j = Json::MakeObject();
        j.set("ok", true);
        return HttpResponse::JsonResponse(j);
    }

    if (path == "/api/reconnect" && method == "POST") {
        Driver::Inst().Reconnect();
        Injector::Inst().RefreshScreens();
        Json j = Json::MakeObject();
        j.set("ok", true);
        return HttpResponse::JsonResponse(j);
    }

    if (path == "/api/hello" && method == "GET") {
        Json j = Json::MakeObject();
        j.set("ok", true);
        j.set("name", GTD_NAME);
        j.set("version", GTD_VERSION);
        j.set("port", Port());
        return HttpResponse::JsonResponse(j);
    }

    return HttpResponse::Error(404, "unknown endpoint");
}

} // namespace gtd
