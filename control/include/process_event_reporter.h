/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

/**
 * @file process_event_reporter.h
 * @brief Weakly-coupled reporter that mirrors low-frequency process events to
 *        the external web visualization backend over HTTP.
 *
 * Design principles (the web backend must never be able to hurt the machine):
 *  - Subscribes only to the low-frequency control-plane events
 *    ProcessStateEvent / ProcessFinishedEvent. The 20 ms telemetry never comes
 *    here. The bus handler only normalizes/dedups and enqueues a small POD; it
 *    never performs any network IO, so the process/bus threads are never blocked.
 *  - A dedicated worker thread drains a bounded queue and opens a short-lived
 *    POSIX TCP connection per event with a hard send/recv timeout. If the
 *    backend is down or slow, the event is dropped and logged: connect/refused
 *    and timeouts cannot propagate back into the工艺 process.
 *  - No Qt / libcurl dependency: POSIX sockets + nlohmann/json only, so the
 *    reporter lives in the pure-C++ control static library.
 *  - poll_error may republish the same ProcessStateEvent as a fallback; state
 *    edges are deduplicated per unit so a segment is never counted twice.
 */

#ifndef __WOLIF_REPORT_PROCESS_EVENT_REPORTER_H__
#define __WOLIF_REPORT_PROCESS_EVENT_REPORTER_H__

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "event_bus.h"
#include "events.h"

namespace WOLIF {
namespace report {

/// Total number of grind(4)/cut(5) segments in the current run-list (denominator).
using StepTotalProvider = std::function<int()>;
/// Current RunList process_index, for diagnostics only.
using ProcessIndexProvider = std::function<int()>;

class ProcessEventReporter {
public:
    ProcessEventReporter(StepTotalProvider total_provider,
                         ProcessIndexProvider index_provider,
                         std::string base_url = std::string());
    ~ProcessEventReporter();

    /// Register bus subscriptions and start the single HTTP worker thread.
    void start();

    /// Mark the start of a new RunList round: reset the per-round edge-dedup
    /// flags and completed-segment counter, and enqueue a "process_start" report
    /// so the backend/web UI clear the previous round's progress and stale alert.
    /// Safe to call from the control thread; internal state is mutex-protected.
    void beginRun();

    /// Stop the worker (join) and release bus subscriptions. Idempotent.
    void shutdown();

    // Non-copyable, non-movable (owns a thread and subscriptions).
    ProcessEventReporter(const ProcessEventReporter&) = delete;
    ProcessEventReporter& operator=(const ProcessEventReporter&) = delete;

private:
    struct Report {
        std::string kind;         // "process_state" | "process_finished"
        std::string unit;         // "grind" | "cut"
        int state = 0;            // 0=IDLE, 1=RUNNING
        int program_num = 0;      // ProcessStateEvent::data (PLC ProgramNum)
        std::string source;       // "process" | "poll_error"
        int step_index = 0;       // 1-based grind/cut segment index
        int step_total = 0;       // grind+cut segment count from the run-list
        int process_index = -1;
        bool success = true;      // process_finished only
        std::string error_msg;    // process_finished only
        std::string device;       // device.offline / device.online / estop
        std::string reason;       // DeviceOfflineEvent::reason
        bool active = false;      // EstopEvent::active
        int64_t wall_ms = 0;      // system_clock epoch ms for cross-host alignment
    };

    // Bus handlers (run on the bus dispatcher thread; keep them tiny).
    void onProcessState(const WOLIF::event::ProcessStateEvent& ev);
    void onProcessFinished(const WOLIF::event::ProcessFinishedEvent& ev);
    void onDeviceOffline(const WOLIF::event::DeviceOfflineEvent& ev);
    void onDeviceOnline(const WOLIF::event::DeviceOnlineEvent& ev);
    void onEstop(const WOLIF::event::EstopEvent& ev);

    void enqueue(Report r);
    void workerLoop();
    bool postOne(const Report& r);   // true=HTTP 2xx; all failures swallowed
    static int64_t wallNowMs();
    int safeTotal();
    int safeProcessIndex();

    StepTotalProvider total_provider_;
    ProcessIndexProvider index_provider_;
    std::string base_url_;

    std::vector<WOLIF::event::SubscriptionHandle> subscriptions_;
    std::thread worker_;
    std::atomic<bool> started_{false};
    std::atomic<bool> stopped_{true};

    std::mutex mtx_;
    std::condition_variable cv_;
    std::deque<Report> queue_;
    static const std::size_t kQueueCap = 64;

    // Edge-dedup / progress counters. Touched only by the bus dispatcher thread.
    bool grind_running_ = false;
    bool cut_running_ = false;
    int completed_ = 0;             // finished grind/cut segments (idle edges)

    std::atomic<uint64_t> dropped_{0};
    std::atomic<uint64_t> post_fail_{0};
};

} // namespace report
} // namespace WOLIF

#endif // __WOLIF_REPORT_PROCESS_EVENT_REPORTER_H__
