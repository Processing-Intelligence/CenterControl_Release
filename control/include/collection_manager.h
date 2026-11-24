/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 *
 * CollectionManager: version-controlled data-acquisition sessions.
 *
 * Two planes are deliberately separated:
 *   - control plane (low frequency) travels over EventBus: process state,
 *     estop, pause, PLC online/offline and the collection.* session events;
 *   - data plane (high frequency, 20 ms telemetry) never touches EventBus.
 *     An acquisition thread polls PLC::ReadProcessData on a steady clock and
 *     pushes TelemetrySample into a bounded queue; a persist thread drains the
 *     queue and writes CSV in batches.
 *
 * A session brackets one grinding/cutting run. It is opened on the running
 * edge, can be suspended (pause keeps the file open), and is always closed
 * exactly once - either committed or aborted - even on shutdown. Data is first
 * written to "<name>.csv.tmp" and atomically renamed to "<name>.csv" when the
 * session closes, so a crash leaves a recognizable orphan file.
 */

#ifndef __WOLIF_CENTER_CONTROL_COLLECTION_MANAGER_H__
#define __WOLIF_CENTER_CONTROL_COLLECTION_MANAGER_H__

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "PLC.h"
#include "event_bus.h"
#include "events.h"

namespace WOLIF {
namespace collection {

// Event types live in WOLIF::event; alias them for this namespace.
using WOLIF::event::CollectionAbortReason;
using WOLIF::event::CollectionCommittedEvent;
using WOLIF::event::CollectionKind;
using WOLIF::event::CollectionStartedEvent;
using WOLIF::event::CollectionAbortedEvent;
using WOLIF::event::DeviceOfflineEvent;
using WOLIF::event::DeviceOnlineEvent;
using WOLIF::event::EstopEvent;
using WOLIF::event::NodeStateEvent;
using WOLIF::event::PauseEvent;
using WOLIF::event::ProcessFinishedEvent;
using WOLIF::event::ProcessStateEvent;
using WOLIF::event::SubscriptionHandle;

/// Number of metric columns written to CSV, in fixed column order.
/// process_force is one column fed by either grinding_force or cutting_force
/// depending on the active session kind.
constexpr size_t kMetricCount = 10;

enum MetricIndex : size_t {
    IDX_VOLTAGE       = 0,
    IDX_CURRENT       = 1,
    IDX_SPEED         = 2,
    IDX_PROCESS_FORCE = 3,
    IDX_POS_X         = 4,
    IDX_POS_Y         = 5,
    IDX_POS_Z         = 6,
    IDX_POS_RX        = 7,
    IDX_POS_RY        = 8,
    IDX_POS_RZ        = 9,
};

/// One acquisition frame. Bad-quality frames keep quality_ok=false and empty
/// metric cells instead of being filled with fake zeros.
struct TelemetrySample {
    uint64_t seq = 0;
    int64_t  steady_ms = 0;   ///< monotonic timestamp for interval/jitter checks
    int64_t  wall_ms = 0;     ///< system_clock epoch ms for archiving alignment
    bool     quality_ok = false;
    std::array<double, kMetricCount> values{};
};

struct CollectionConfig {
    int    period_ms             = 20;      ///< acquisition tick
    size_t queue_capacity        = 5000;    ///< ~100 s buffer at 20 ms
    int    flush_interval_ms     = 200;     ///< persist thread wake/batch interval
    int    disconnect_timeout_ms = 3000;    ///< PLC offline grace period before abort
    std::string data_dir         = "./depend/data";
};

/// Version-control metadata captured when a session opens. Fields stay empty
/// until the process-side publishers supply them.
struct SessionMetadata {
    int32_t     program_num = 0;     ///< GrindUnit/CutUnit arg (PLC ProgramNum); 0 = abnormal/unknown (fallback start or missing arg)
    std::string recipe_name;
    int32_t     recipe_version = 0;
    std::string part_no;
    uint8_t     tool_pos = 0;
    std::string operator_name;
};

/**
 * Bounded queue with overload accounting. When full, the newest frame is
 * dropped and the dropped counter increases; the acquisition tick is never
 * blocked by a slow disk.
 */
class BoundedSampleQueue {
public:
    explicit BoundedSampleQueue(size_t capacity) : capacity_(capacity) {}

    /// @return false when the queue was full (frame dropped, counter bumped).
    bool push(TelemetrySample sample);

    /// Wait up to wait_ms for data, then move up to max frames into out.
    /// @return number of frames appended to out (may be 0 on timeout).
    size_t takeBatch(std::vector<TelemetrySample>& out, size_t max_count, int wait_ms);

    void wakeAll();
    uint64_t droppedCount() const { return dropped_.load(); }
    size_t size();

private:
    mutable std::mutex mtx_;
    std::condition_variable cv_;
    std::deque<TelemetrySample> queue_;
    size_t capacity_;
    std::atomic<uint64_t> dropped_{0};
};

class CollectionManager {
public:
    explicit CollectionManager(plc::PLC& plc,
                               const CollectionConfig& config = CollectionConfig());
    ~CollectionManager();

    /// Register bus subscriptions and start the two worker threads.
    void start();

    /// Close any open session (aborted, reason=Shutdown) and join threads.
    void shutdown();

    // ---- Session state machine (normally driven by bus events) ----
    void beginSession(CollectionKind kind, SessionMetadata metadata = SessionMetadata());
    void commitSession();
    void abortSession(CollectionAbortReason reason, const std::string& detail);
    void setSuspended(bool suspended);

    // ---- PLC link state (fed by DeviceOffline/Online events) ----
    void notifyPlcOnline();
    void notifyPlcOffline();

    uint64_t droppedCount() const;
    bool isSessionActive() const;

private:
    enum RunState { IDLE, RUNNING, SUSPENDED, CLOSING };

    struct Session {
        std::string id;
        CollectionKind kind = CollectionKind::Unknown;
        SessionMetadata metadata;
        int64_t wall_start_ms = 0;
        int64_t steady_start_ms = 0;
        std::string tmp_path;
        std::string final_path;
        uint64_t seq = 0;
        uint64_t sample_count = 0;
        uint64_t bad_quality_count = 0;
        bool abnormal = false;
        int abort_reason = 0;
        std::string abort_detail;
    };

    plc::PLC& plc_;
    CollectionConfig config_;
    BoundedSampleQueue queue_;
    std::vector<SubscriptionHandle> subscriptions_;

    std::thread acquire_thread_;
    std::thread persist_thread_;
    std::atomic<bool> stopped_{false};

    mutable std::mutex mtx_;
    std::condition_variable state_cv_;
    RunState run_state_ = IDLE;
    Session session_;
    bool plc_offline_ = false;
    std::chrono::steady_clock::time_point offline_tp_;

    // Owned exclusively by the persist thread.
    std::ofstream output_;
    uint32_t crc32_ = 0;

    void acquireLoop();
    void persistLoop();

    // Callers must hold mtx_.
    void beginLocked(CollectionKind kind, const SessionMetadata& metadata);
    void requestCloseLocked(bool abnormal, int reason, const std::string& detail);

    // Persist-thread-only file helpers.
    void recoverOrphanSessions();
    void openSessionFile();
    void writeRows(const std::vector<TelemetrySample>& batch);
    void closeSessionFile();
    static std::string kindName(CollectionKind kind);
    static std::string makeSessionId();
    static int64_t wallNowMs();
    static int64_t steadyNowMs();

    // Event handlers (run on the bus dispatcher thread; keep them short).
    void onProcessState(const ProcessStateEvent& ev);
    void onEstop(const EstopEvent& ev);
    void onPause(const PauseEvent& ev);
    void onNodeState(const NodeStateEvent& ev);
    void onProcessFinished(const ProcessFinishedEvent& ev);
};

} // namespace collection
} // namespace WOLIF

#endif // __WOLIF_CENTER_CONTROL_COLLECTION_MANAGER_H__
