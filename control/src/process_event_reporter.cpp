/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

#include "process_event_reporter.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "cc_log_upper.h"
#include "nlohmann/json.hpp"

#ifdef __linux__
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace WOLIF {
namespace report {

namespace {

const char* kDefaultBaseUrl = "http://127.0.0.1:8021";
const char* kEventPath = "/api/process/event";
const int kTimeoutMs = 1000;  // hard per-socket timeout; the backend can never stall us

std::string toLower(const std::string& s)
{
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

struct HttpUrl {
    bool valid = false;
    bool tls = false;
    std::string host;
    std::string port;
};

// Only plain http is supported (intranet loopback). Anything else disables
// posting instead of pulling in a TLS stack.
HttpUrl parseUrl(const std::string& raw)
{
    HttpUrl u;
    std::string s = raw;
    const std::string httpsPrefix = "https://";
    const std::string httpPrefix = "http://";
    if (s.compare(0, httpsPrefix.size(), httpsPrefix) == 0) {
        u.tls = true;
        s = s.substr(httpsPrefix.size());
    } else if (s.compare(0, httpPrefix.size(), httpPrefix) == 0) {
        s = s.substr(httpPrefix.size());
    }
    // Drop any path/query: only host[:port] is consumed.
    std::size_t slash = s.find('/');
    if (slash != std::string::npos) s = s.substr(0, slash);
    if (s.empty()) return u;
    std::size_t colon = s.rfind(':');
    if (colon == std::string::npos) {
        u.host = s;
        u.port = u.tls ? "443" : "80";
    } else {
        u.host = s.substr(0, colon);
        u.port = s.substr(colon + 1);
    }
    if (u.tls || u.host.empty() || u.port.empty()) return u;
    u.valid = true;
    return u;
}

#ifdef __linux__
// One short-lived blocking HTTP POST with hard timeouts. Returns true only when
// a 2xx status line is seen. Every failure returns false and never throws.
bool httpPostJson(const HttpUrl& u, const std::string& body)
{
    if (!u.valid) return false;

    struct addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo* res = nullptr;
    int gai = getaddrinfo(u.host.c_str(), u.port.c_str(), &hints, &res);
    if (gai != 0 || res == nullptr) {
        if (res) freeaddrinfo(res);
        return false;
    }

    int fd = -1;
    bool ok = false;
    for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        timeval tv;
        tv.tv_sec = kTimeoutMs / 1000;
        tv.tv_usec = (kTimeoutMs % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) return false;

    std::string req;
    req.reserve(256 + body.size());
    req += "POST ";
    req += kEventPath;
    req += " HTTP/1.1\r\n";
    req += "Host: " + u.host + ":" + u.port + "\r\n";
    req += "Content-Type: application/json; charset=utf-8\r\n";
    req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    req += "Connection: close\r\n\r\n";
    req += body;

    const char* p = req.data();
    std::size_t left = req.size();
    while (left > 0) {
        ssize_t n = send(fd, p, left, MSG_NOSIGNAL);
        if (n > 0) {
            p += n;
            left -= static_cast<std::size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            close(fd);
            return false;  // timeout / reset / broken pipe
        }
    }

    char buf[512];
    ssize_t rn = recv(fd, buf, sizeof(buf) - 1, 0);
    if (rn > 0) {
        buf[rn] = '\0';
        int code = 0;
        if (sscanf(buf, "HTTP/%*s %d", &code) == 1 && code >= 200 && code < 300)
            ok = true;
    }
    close(fd);
    return ok;
}
#else
bool httpPostJson(const HttpUrl&, const std::string&) { return false; }
#endif

} // namespace

ProcessEventReporter::ProcessEventReporter(StepTotalProvider total_provider,
                                           ProcessIndexProvider index_provider,
                                           std::string base_url)
    : total_provider_(std::move(total_provider)),
      index_provider_(std::move(index_provider))
{
    if (base_url.empty()) {
        const char* env = std::getenv("STEEL_ROBOT_URL");
        base_url = (env && *env) ? std::string(env) : std::string(kDefaultBaseUrl);
    }
    base_url_ = std::move(base_url);
}

ProcessEventReporter::~ProcessEventReporter()
{
    shutdown();
}

int64_t ProcessEventReporter::wallNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int ProcessEventReporter::safeTotal()
{
    try {
        if (total_provider_) return total_provider_();
    } catch (...) {
    }
    return 0;
}

int ProcessEventReporter::safeProcessIndex()
{
    try {
        if (index_provider_) return index_provider_();
    } catch (...) {
    }
    return -1;
}

void ProcessEventReporter::start()
{
    if (started_.exchange(true)) return;  // already started
    stopped_ = false;

    subscriptions_.push_back(i_Event_Bus.subscribe<WOLIF::event::ProcessStateEvent>(
        WOLIF::event::ProcessStateEvent::kTopic,
        [this](const WOLIF::event::ProcessStateEvent& ev) { onProcessState(ev); }));
    subscriptions_.push_back(i_Event_Bus.subscribe<WOLIF::event::ProcessFinishedEvent>(
        WOLIF::event::ProcessFinishedEvent::kTopic,
        [this](const WOLIF::event::ProcessFinishedEvent& ev) { onProcessFinished(ev); }));
    subscriptions_.push_back(i_Event_Bus.subscribe<WOLIF::event::DeviceOfflineEvent>(
        WOLIF::event::DeviceOfflineEvent::kTopic,
        [this](const WOLIF::event::DeviceOfflineEvent& ev) { onDeviceOffline(ev); }));
    subscriptions_.push_back(i_Event_Bus.subscribe<WOLIF::event::DeviceOnlineEvent>(
        WOLIF::event::DeviceOnlineEvent::kTopic,
        [this](const WOLIF::event::DeviceOnlineEvent& ev) { onDeviceOnline(ev); }));
    subscriptions_.push_back(i_Event_Bus.subscribe<WOLIF::event::EstopEvent>(
        WOLIF::event::EstopEvent::kTopic,
        [this](const WOLIF::event::EstopEvent& ev) { onEstop(ev); }));

    worker_ = std::thread(&ProcessEventReporter::workerLoop, this);
    CC::LogUpper::Info("ProcessEventReporter started, target={}", base_url_);
}

void ProcessEventReporter::beginRun()
{
    // 新一轮 RunList 开始：清零跨轮残留的去重标志与已完成段计数，
    // 再上报 process_start，由后端/前端重置进度条并清除上一轮遗留告警横幅。
    {
        std::lock_guard<std::mutex> lk(mtx_);
        grind_running_ = false;
        cut_running_ = false;
        completed_ = 0;
    }
    Report r;
    r.kind = "process_start";
    r.step_total = safeTotal();
    r.process_index = safeProcessIndex();
    r.wall_ms = wallNowMs();
    enqueue(std::move(r));
    CC::LogUpper::Info("ProcessEventReporter beginRun: progress reset, total={}", r.step_total);
}

void ProcessEventReporter::shutdown()
{
    if (!started_.exchange(false)) return;  // not started / already shut down
    stopped_ = true;
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    subscriptions_.clear();  // RAII unsubscribe
    CC::LogUpper::Info("ProcessEventReporter shutdown, dropped={} post_fail={}",
                       static_cast<unsigned long long>(dropped_.load()),
                       static_cast<unsigned long long>(post_fail_.load()));
}

void ProcessEventReporter::enqueue(Report r)
{
    bool dropped_one = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (queue_.size() >= kQueueCap) {
            queue_.pop_front();
            dropped_one = true;
        }
        queue_.push_back(std::move(r));
    }
    if (dropped_one) {
        dropped_.fetch_add(1);
        CC::LogUpper::Warn("ProcessEventReporter queue full, oldest event dropped (total={})",
                           static_cast<unsigned long long>(dropped_.load()));
    }
    cv_.notify_one();
}

void ProcessEventReporter::onProcessState(const WOLIF::event::ProcessStateEvent& ev)
{
    const std::string unit = toLower(ev.unit);
    bool is_grind = (unit == "grind" || unit == "grinding");
    bool is_cut = (unit == "cut" || unit == "cutting");
    if (!is_grind && !is_cut) return;  // other units are not part of this progress bar
    bool& running_flag = is_grind ? grind_running_ : cut_running_;

    // Edge dedup: poll_error republishes the same state every 200 ms as a
    // fallback, so only react to a real IDLE->RUNNING / RUNNING->IDLE transition.
    if (ev.state == 1) {
        if (running_flag) return;
        running_flag = true;
    } else if (ev.state == 0) {
        if (!running_flag) return;
        running_flag = false;
        ++completed_;
    } else {
        return;
    }

    Report r;
    r.kind = "process_state";
    r.unit = is_grind ? "grind" : "cut";
    r.state = ev.state;
    r.program_num = ev.data;
    r.source = ev.source.empty() ? "process" : ev.source;
    r.step_total = safeTotal();
    r.process_index = safeProcessIndex();
    r.wall_ms = wallNowMs();
    r.step_index = (ev.state == 1) ? completed_ + 1 : completed_;
    enqueue(std::move(r));
}

void ProcessEventReporter::onProcessFinished(const WOLIF::event::ProcessFinishedEvent& ev)
{
    Report r;
    r.kind = "process_finished";
    r.success = ev.success;
    r.error_msg = ev.error_msg;
    r.step_total = safeTotal();
    r.process_index = safeProcessIndex();
    r.wall_ms = wallNowMs();
    enqueue(std::move(r));
}

void ProcessEventReporter::onDeviceOffline(const WOLIF::event::DeviceOfflineEvent& ev)
{
    Report r;
    r.kind = "device_offline";
    r.device = ev.device.empty() ? "plc" : ev.device;
    r.reason = ev.reason;
    r.source = ev.source.empty() ? "poll_error" : ev.source;
    r.wall_ms = wallNowMs();
    enqueue(std::move(r));
}

void ProcessEventReporter::onDeviceOnline(const WOLIF::event::DeviceOnlineEvent& ev)
{
    Report r;
    r.kind = "device_online";
    r.device = ev.device.empty() ? "plc" : ev.device;
    r.source = ev.source.empty() ? "poll_error" : ev.source;
    r.wall_ms = wallNowMs();
    enqueue(std::move(r));
}

void ProcessEventReporter::onEstop(const WOLIF::event::EstopEvent& ev)
{
    if (!ev.active) return;  // reset is conveyed by device_online; only surface the assertion
    Report r;
    r.kind = "estop";
    r.device = "plc";
    r.active = ev.active;
    r.source = ev.source.empty() ? "plc" : ev.source;
    r.wall_ms = wallNowMs();
    enqueue(std::move(r));
}

bool ProcessEventReporter::postOne(const Report& r)
{
    std::string body;
    try {
        nlohmann::json j;
        j["type"] = r.kind;
        j["unit"] = r.unit;
        j["state"] = r.state;
        j["program_num"] = r.program_num;
        j["source"] = r.source;
        j["step_index"] = r.step_index;
        j["step_total"] = r.step_total;
        j["process_index"] = r.process_index;
        j["success"] = r.success;
        j["error_msg"] = r.error_msg;
        j["device"] = r.device;
        j["reason"] = r.reason;
        j["active"] = r.active;
        j["ts"] = r.wall_ms;
        body = j.dump();
    } catch (const std::exception& e) {
        CC::LogUpper::Warn("ProcessEventReporter serialize failed: {}", e.what());
        return false;
    }

    const HttpUrl u = parseUrl(base_url_);
#ifdef __linux__
    if (!u.valid) {
        // Rate-limit the warning: report at most once per failure burst.
        uint64_t n = post_fail_.fetch_add(1);
        if (n == 0) CC::LogUpper::Warn("ProcessEventReporter disabled: unsupported target url: {}", base_url_);
        return false;
    }
#endif
    bool ok = httpPostJson(u, body);
    if (!ok) {
        uint64_t n = post_fail_.fetch_add(1);
        if (n < 3 || n % 100 == 0)
            CC::LogUpper::Warn("ProcessEventReporter post failed (count={}), backend unreachable? url={}",
                               static_cast<unsigned long long>(n + 1), base_url_);
    }
    return ok;
}

void ProcessEventReporter::workerLoop()
{
    while (true) {
        Report r;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait_for(lk, std::chrono::milliseconds(200),
                         [this] { return stopped_.load() || !queue_.empty(); });
            if (stopped_.load() && queue_.empty()) return;
            if (queue_.empty()) continue;
            r = std::move(queue_.front());
            queue_.pop_front();
        }
        try {
            postOne(r);  // all errors are contained inside
        } catch (const std::exception& e) {
            CC::LogUpper::Error("ProcessEventReporter worker exception: {}", e.what());
        } catch (...) {
            CC::LogUpper::Error("ProcessEventReporter worker unknown exception");
        }
    }
}

} // namespace report
} // namespace WOLIF
