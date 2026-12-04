// Embedded HTTP configuration server (port 10240 by default).
#pragma once

#include "common.h"
#include "json.h"
#include <atomic>
#include <string>
#include <thread>
#include <mutex>

namespace gtd {

struct HttpRequest {
    std::string method;
    std::string path;
    std::string query;
    std::string body;
    std::string contentType;
};

struct HttpResponse {
    int         status = 200;
    std::string contentType = "application/json; charset=utf-8";
    std::string body;
    std::string extraHeaders;
    bool        stream = false;      // handled as an event stream, not a fixed body

    static HttpResponse JsonResponse(const Json& j, int status = 200);
    static HttpResponse Text(const std::string& s, const char* ct = "text/plain; charset=utf-8", int status = 200);
    static HttpResponse Error(int status, const std::string& message);
};

class WebServer {
public:
    static WebServer& Inst();

    // Bind and start accepting connections. Returns false with `err` set on failure.
    bool Start(int port, const std::string& bindAddr, std::string* err);
    void Stop();
    void RequestRebind();          // e.g. after the port was changed through the API

    bool   Running() const { return running_.load(); }
    int    Port() const { return (int)port_.load(); }
    std::string BindAddr() const;
    std::string Url() const;

    // Number of requests served / last request time, shown on the console.
    uint64_t RequestCount() const { return requests_.load(); }

private:
    WebServer() = default;

    void AcceptLoop(std::string bindAddr);
    void HandleClient(SOCKET sock);
    void StreamEvents(SOCKET sock);
    HttpResponse Route(const HttpRequest& req);

    std::thread            thread_;
    std::atomic<bool>      stop_{ false };
    std::atomic<bool>      running_{ false };
    std::atomic<bool>      rebind_{ false };
    std::atomic<int>       port_{ 0 };
    mutable std::mutex     mu_;
    std::string            bind_;
    SOCKET                 listen_ = INVALID_SOCKET;
    std::atomic<uint64_t>  requests_{ 0 };
};


} // namespace gtd
