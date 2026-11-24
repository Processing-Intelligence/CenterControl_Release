/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

#include "collection_manager.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <map>
#include <sstream>
#include <system_error>

#include "cc_log_upper.h"

namespace fs = std::filesystem;

namespace WOLIF {
namespace collection {

namespace {

// Maps a CSV metric column (MetricIndex) to the key emitted by
// PLC::ReadProcessData. The force column is selected per session kind:
// grinding sessions read grinding_force (DB24.16), cutting sessions
// read cutting_force (DB24.20), both landing in the same process_force column.
const char* metricKey(size_t i, CollectionKind kind)
{
    switch (i)
    {
    case IDX_VOLTAGE:       return "motor_voltage";
    case IDX_CURRENT:       return "motor_current";
    case IDX_SPEED:         return "motor_speed";
    case IDX_PROCESS_FORCE:
        return kind == CollectionKind::Cutting ? "cutting_force" : "grinding_force";
    case IDX_POS_X:         return "pos_x";
    case IDX_POS_Y:         return "pos_y";
    case IDX_POS_Z:         return "pos_z";
    case IDX_POS_RX:        return "pos_rx";
    case IDX_POS_RY:        return "pos_ry";
    case IDX_POS_RZ:        return "pos_rz";
    default:                return "";
    }
}

// IEEE CRC32 (nibble table), used for the data-file checksum.
uint32_t crc32Update(uint32_t crc, const void* data, size_t len)
{
    static const uint32_t kTable[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC,
        0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
        0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
    };
    const uint8_t* p = static_cast<const uint8_t*>(data);
    crc = ~crc;
    while (len--) {
        crc = kTable[(crc ^ *p) & 0x0F] ^ (crc >> 4);
        crc = kTable[(crc ^ (*p >> 4)) & 0x0F] ^ (crc >> 4);
        ++p;
    }
    return ~crc;
}

std::string toLower(const std::string& s)
{
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// BoundedSampleQueue
// ---------------------------------------------------------------------------

bool BoundedSampleQueue::push(TelemetrySample sample)
{
    std::lock_guard<std::mutex> lk(mtx_);
    if (queue_.size() >= capacity_) {
        dropped_.fetch_add(1);
        return false;
    }
    queue_.push_back(std::move(sample));
    cv_.notify_one();
    return true;
}

size_t BoundedSampleQueue::takeBatch(std::vector<TelemetrySample>& out,
                                     size_t max_count, int wait_ms)
{
    std::unique_lock<std::mutex> lk(mtx_);
    if (queue_.empty()) {
        cv_.wait_for(lk, std::chrono::milliseconds(wait_ms),
                     [this] { return !queue_.empty(); });
    }
    size_t taken = 0;
    while (taken < max_count && !queue_.empty()) {
        out.push_back(std::move(queue_.front()));
        queue_.pop_front();
        ++taken;
    }
    return taken;
}

void BoundedSampleQueue::wakeAll()
{
    std::lock_guard<std::mutex> lk(mtx_);
    cv_.notify_all();
}

size_t BoundedSampleQueue::size()
{
    std::lock_guard<std::mutex> lk(mtx_);
    return queue_.size();
}

// ---------------------------------------------------------------------------
// CollectionManager - construction / lifecycle
// ---------------------------------------------------------------------------

CollectionManager::CollectionManager(plc::PLC& plc, const CollectionConfig& config)
    : plc_(plc), config_(config), queue_(config.queue_capacity)
{
}

CollectionManager::~CollectionManager()
{
    shutdown();
}

void CollectionManager::start()
{
    if (stopped_.exchange(false) || acquire_thread_.joinable()) {
        return; // already started
    }

    recoverOrphanSessions();

    // Control-plane subscriptions. Type matching isolates each handler even
    // when "process.*" overlaps several concrete event topics.
    subscriptions_.push_back(i_Event_Bus.subscribe<ProcessStateEvent>(
        ProcessStateEvent::kTopic,
        [this](const ProcessStateEvent& ev) { onProcessState(ev); }));
    subscriptions_.push_back(i_Event_Bus.subscribe<EstopEvent>(
        EstopEvent::kTopic,
        [this](const EstopEvent& ev) { onEstop(ev); }));
    subscriptions_.push_back(i_Event_Bus.subscribe<PauseEvent>(
        PauseEvent::kTopic,
        [this](const PauseEvent& ev) { onPause(ev); }));
    subscriptions_.push_back(i_Event_Bus.subscribe<NodeStateEvent>(
        "process.*",
        [this](const NodeStateEvent& ev) { onNodeState(ev); }));
    subscriptions_.push_back(i_Event_Bus.subscribe<ProcessFinishedEvent>(
        ProcessFinishedEvent::kTopic,
        [this](const ProcessFinishedEvent& ev) { onProcessFinished(ev); }));
    subscriptions_.push_back(i_Event_Bus.subscribe<DeviceOfflineEvent>(
        DeviceOfflineEvent::kTopic,
        [this](const DeviceOfflineEvent& ev) {
            if (ev.device.empty() || toLower(ev.device) == "plc")
                notifyPlcOffline();
        }));
    subscriptions_.push_back(i_Event_Bus.subscribe<DeviceOnlineEvent>(
        DeviceOnlineEvent::kTopic,
        [this](const DeviceOnlineEvent& ev) {
            if (ev.device.empty() || toLower(ev.device) == "plc")
                notifyPlcOnline();
        }));

    acquire_thread_ = std::thread(&CollectionManager::acquireLoop, this);
    persist_thread_ = std::thread(&CollectionManager::persistLoop, this);
    CC::LogUpper::Info("CollectionManager started, data_dir={} period={}ms capacity={}",
                  config_.data_dir, config_.period_ms, config_.queue_capacity);
}

void CollectionManager::shutdown()
{
    if (stopped_.exchange(true)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (run_state_ == RUNNING || run_state_ == SUSPENDED) {
            requestCloseLocked(true, (int)CollectionAbortReason::Shutdown,
                               "process shutdown");
        }
    }
    state_cv_.notify_all();
    queue_.wakeAll();

    if (acquire_thread_.joinable()) acquire_thread_.join();
    if (persist_thread_.joinable()) persist_thread_.join();

    subscriptions_.clear(); // RAII unsubscribe
    CC::LogUpper::Info("CollectionManager shutdown");
}

// ---------------------------------------------------------------------------
// Public state-machine entry points
// ---------------------------------------------------------------------------

void CollectionManager::beginSession(CollectionKind kind, SessionMetadata metadata)
{
    CollectionStartedEvent started;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (run_state_ != IDLE) {
            CC::LogUpper::Warn("beginSession ignored: session {} still active", session_.id);
            return;
        }
        beginLocked(kind, metadata);
        run_state_ = RUNNING;
        started.session_id = session_.id;
        started.kind = (int)session_.kind;
        started.wall_epoch_ms = session_.wall_start_ms;
        started.program_num = session_.metadata.program_num;
        started.recipe_name = session_.metadata.recipe_name;
        started.recipe_version = session_.metadata.recipe_version;
        started.part_no = session_.metadata.part_no;
        started.tool_pos = session_.metadata.tool_pos;
        started.operator_name = session_.metadata.operator_name;
        started.source = "collection";
    }
    state_cv_.notify_all();
    queue_.wakeAll();
    CC::LogUpper::Info("collection session started: {} kind={}", started.session_id,
                  kindName(kind));
    if (started.program_num == 0) {
        // 正常工艺程序号必为非 0；为 0 说明是兜底补发或上游未传，属异常/未知会话。
        CC::LogUpper::Warn("session {} opened with program_num=0 (abnormal/unknown: "
                      "fallback start or missing process argument)",
                      started.session_id);
    }
    i_Event_Bus.publish(CollectionStartedEvent::kTopic, started);
}

void CollectionManager::commitSession()
{
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (run_state_ == IDLE) return;
        requestCloseLocked(false, 0, "");
    }
    queue_.wakeAll();
}

void CollectionManager::abortSession(CollectionAbortReason reason,
                                     const std::string& detail)
{
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (run_state_ == IDLE) return;
        requestCloseLocked(true, (int)reason, detail);
    }
    queue_.wakeAll();
}

void CollectionManager::setSuspended(bool suspended)
{
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (suspended && run_state_ == RUNNING) {
            run_state_ = SUSPENDED;
            CC::LogUpper::Info("collection session {} suspended", session_.id);
        } else if (!suspended && run_state_ == SUSPENDED) {
            run_state_ = RUNNING;
            CC::LogUpper::Info("collection session {} resumed", session_.id);
        }
    }
    state_cv_.notify_all();
}

void CollectionManager::notifyPlcOnline()
{
    {
        std::lock_guard<std::mutex> lk(mtx_);
        plc_offline_ = false;
    }
    CC::LogUpper::Info("collection: PLC link online");
}

void CollectionManager::notifyPlcOffline()
{
    {
        std::lock_guard<std::mutex> lk(mtx_);
        plc_offline_ = true;
        offline_tp_ = std::chrono::steady_clock::now();
    }
    CC::LogUpper::Warn("collection: PLC link offline, grace {}ms",
                  config_.disconnect_timeout_ms);
}

uint64_t CollectionManager::droppedCount() const
{
    return queue_.droppedCount();
}

bool CollectionManager::isSessionActive() const
{
    std::lock_guard<std::mutex> lk(mtx_);
    return run_state_ != IDLE;
}

// ---------------------------------------------------------------------------
// Locked state-machine helpers (mts_ held by caller)
// ---------------------------------------------------------------------------

void CollectionManager::beginLocked(CollectionKind kind,
                                    const SessionMetadata& metadata)
{
    session_ = Session();
    session_.id = makeSessionId();
    session_.kind = kind;
    session_.metadata = metadata;
    session_.wall_start_ms = wallNowMs();
    session_.steady_start_ms = steadyNowMs();

    const std::string base =
        config_.data_dir + "/" + kindName(kind) + "_" + session_.id;
    session_.final_path = base + ".csv";
    session_.tmp_path = base + ".csv.tmp";
}

void CollectionManager::requestCloseLocked(bool abnormal, int reason,
                                           const std::string& detail)
{
    if (run_state_ != RUNNING && run_state_ != SUSPENDED) {
        return; // already closing/idle: close is idempotent
    }
    run_state_ = CLOSING;
    session_.abnormal = abnormal;
    session_.abort_reason = reason;
    session_.abort_detail = detail;
    CC::LogUpper::Warn("collection session {} closing abnormal={} reason={} detail={}",
                  session_.id, abnormal, reason, detail);
    state_cv_.notify_all();
}

// ---------------------------------------------------------------------------
// Acquisition thread
// ---------------------------------------------------------------------------

void CollectionManager::acquireLoop()
{
    auto next_tick = std::chrono::steady_clock::now();

    while (!stopped_.load()) {
        try {
            {
                std::unique_lock<std::mutex> lk(mtx_);
                state_cv_.wait(lk, [this] {
                    return stopped_.load() || run_state_ == RUNNING;
                });
                if (stopped_.load()) return;
                next_tick = std::chrono::steady_clock::now();
            }

            next_tick += std::chrono::milliseconds(config_.period_ms);
            // If a tick was missed by a wide margin (e.g. scheduling stall),
            // resync instead of bursting catch-up reads.
            if (next_tick < std::chrono::steady_clock::now()
                    - std::chrono::milliseconds(config_.period_ms)) {
                next_tick = std::chrono::steady_clock::now();
            }
            std::this_thread::sleep_until(next_tick);

            TelemetrySample sample;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                if (stopped_.load()) return;
                if (run_state_ != RUNNING) continue; // suspended/closing

                if (plc_offline_ &&
                    std::chrono::steady_clock::now() - offline_tp_ >
                        std::chrono::milliseconds(config_.disconnect_timeout_ms)) {
                    requestCloseLocked(true,
                                       (int)CollectionAbortReason::PlcDisconnected,
                                       "PLC offline over threshold");
                    continue;
                }
                sample.seq = ++session_.seq;
            }

            sample.steady_ms = steadyNowMs();
            sample.wall_ms = wallNowMs();

            std::map<std::string, double> values;
            int rc = plc_.ReadProcessData(values);
            if (rc == 0) {
                bool complete = true;
                for (size_t i = 0; i < kMetricCount; ++i) {
                    auto it = values.find(metricKey(i, session_.kind));
                    if (it == values.end()) {
                        complete = false;
                    } else {
                        sample.values[i] = it->second;
                    }
                }
                sample.quality_ok = complete;
            }

            if (!sample.quality_ok) {
                std::lock_guard<std::mutex> lk(mtx_);
                ++session_.bad_quality_count;
            }

            if (!queue_.push(std::move(sample))) {
                CC::LogUpper::Warn("collection queue full, a frame was dropped (total={})",
                              queue_.droppedCount());
            }
        } catch (const std::exception& e) {
            CC::LogUpper::Error("acquireLoop exception: {}", e.what());
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        } catch (...) {
            CC::LogUpper::Error("acquireLoop unknown exception");
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}

// ---------------------------------------------------------------------------
// Persist thread
// ---------------------------------------------------------------------------

void CollectionManager::persistLoop()
{
    std::vector<TelemetrySample> batch;

    while (true) {
        try {
            batch.clear();
            size_t count = queue_.takeBatch(batch, 500, config_.flush_interval_ms);

            bool closing = false;
            {
                std::lock_guard<std::mutex> lk(mtx_);
                if (count > 0 && run_state_ != IDLE) {
                    if (!output_.is_open()) openSessionFile();
                    closing = (run_state_ == CLOSING);
                } else {
                    closing = (run_state_ == CLOSING);
                }
            }

            if (count > 0 && output_.is_open()) {
                writeRows(batch);
            }

            if (closing) {
                // Drain everything still queued before finalizing.
                while (true) {
                    batch.clear();
                    size_t rest = queue_.takeBatch(batch, 500, 10);
                    if (rest == 0) break;
                    if (output_.is_open()) writeRows(batch);
                }

                Session snapshot;
                bool abnormal = false;
                {
                    std::lock_guard<std::mutex> lk(mtx_);
                    closeSessionFile(); // summary + rename, fills session counts
                    snapshot = session_;
                    abnormal = session_.abnormal;
                    run_state_ = IDLE;
                    state_cv_.notify_all();
                }

                const uint64_t dropped = queue_.droppedCount();
                const int64_t wall_end = wallNowMs();
                if (abnormal) {
                    CollectionAbortedEvent ev;
                    ev.source = "collection";
                    ev.session_id = snapshot.id;
                    ev.kind = (int)snapshot.kind;
                    ev.reason = snapshot.abort_reason;
                    ev.wall_start_ms = snapshot.wall_start_ms;
                    ev.wall_end_ms = wall_end;
                    ev.sample_count = snapshot.sample_count;
                    ev.dropped_count = dropped;
                    ev.bad_quality_count = snapshot.bad_quality_count;
                    ev.data_file = snapshot.final_path;
                    ev.detail = snapshot.abort_detail;
                    i_Event_Bus.publish(CollectionAbortedEvent::kTopic, ev);
                } else {
                    CollectionCommittedEvent ev;
                    ev.source = "collection";
                    ev.session_id = snapshot.id;
                    ev.kind = (int)snapshot.kind;
                    ev.wall_start_ms = snapshot.wall_start_ms;
                    ev.wall_end_ms = wall_end;
                    ev.sample_count = snapshot.sample_count;
                    ev.dropped_count = dropped;
                    ev.bad_quality_count = snapshot.bad_quality_count;
                    ev.data_file = snapshot.final_path;
                    char hex[16];
                    std::snprintf(hex, sizeof(hex), "%08x", crc32_);
                    ev.checksum = hex;
                    i_Event_Bus.publish(CollectionCommittedEvent::kTopic, ev);
                }
                crc32_ = 0;
            }

            if (stopped_.load() && isSessionActive() == false) {
                return;
            }
        } catch (const std::exception& e) {
            CC::LogUpper::Error("persistLoop exception: {}", e.what());
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        } catch (...) {
            CC::LogUpper::Error("persistLoop unknown exception");
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}

void CollectionManager::openSessionFile()
{
    std::error_code ec;
    fs::create_directories(config_.data_dir, ec);
    if (ec) {
        CC::LogUpper::Error("create data dir failed: {}", ec.message());
        requestCloseLocked(true, (int)CollectionAbortReason::StorageError,
                           "mkdir failed: " + ec.message());
        return;
    }

    output_.open(session_.tmp_path, std::ios::out | std::ios::trunc);
    if (!output_.is_open()) {
        CC::LogUpper::Error("open session file failed: {}", session_.tmp_path);
        requestCloseLocked(true, (int)CollectionAbortReason::StorageError,
                           "open file failed");
        return;
    }
    output_ << std::fixed << std::setprecision(6);
    crc32_ = 0;

    std::ostringstream header;
    header << "# session_id=" << session_.id << "\n"
           << "# kind=" << kindName(session_.kind) << "\n"
           << "# start_wall_ms=" << session_.wall_start_ms << "\n"
           << "# program_num=" << session_.metadata.program_num << "\n"
           << "# recipe=" << session_.metadata.recipe_name
           << " version=" << session_.metadata.recipe_version << "\n"
           << "# part_no=" << session_.metadata.part_no
           << " tool_pos=" << static_cast<int>(session_.metadata.tool_pos) << "\n"
           << "seq,steady_ms,wall_ms,quality,motor_voltage,motor_current,"
              "motor_speed,process_force,pos_x,pos_y,pos_z,pos_rx,pos_ry,pos_rz\n";
    const std::string h = header.str();
    crc32_ = crc32Update(crc32_, h.data(), h.size());
    output_.write(h.data(), static_cast<std::streamsize>(h.size()));
}

void CollectionManager::writeRows(const std::vector<TelemetrySample>& batch)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(6);
    for (const auto& s : batch) {
        oss << s.seq << ',' << s.steady_ms << ',' << s.wall_ms << ','
            << (s.quality_ok ? 1 : 0);
        for (size_t i = 0; i < kMetricCount; ++i) {
            oss << ',';
            if (s.quality_ok) oss << s.values[i];
        }
        oss << '\n';
    }
    const std::string text = oss.str();
    crc32_ = crc32Update(crc32_, text.data(), text.size());
    output_.write(text.data(), static_cast<std::streamsize>(text.size()));
    output_.flush();

    std::lock_guard<std::mutex> lk(mtx_);
    session_.sample_count += static_cast<uint64_t>(batch.size());
}

void CollectionManager::closeSessionFile()
{
    if (!output_.is_open()) {
        // No file was ever opened (e.g. storage error or empty session).
        return;
    }

    std::ostringstream tail;
    tail << std::fixed << std::setprecision(6);
    tail << "# summary result=" << (session_.abnormal ? "aborted" : "committed")
         << " reason=" << session_.abort_reason
         << " samples=" << session_.sample_count
         << " bad_quality=" << session_.bad_quality_count
         << " end_wall_ms=" << wallNowMs()
         << " crc32=" << std::setw(8) << std::setfill('0')
         << std::hex << crc32_ << std::dec << std::setfill(' ') << "\n";
    const std::string text = tail.str();
    output_.write(text.data(), static_cast<std::streamsize>(text.size()));
    output_.flush();
    output_.close();

    std::error_code ec;
    fs::rename(session_.tmp_path, session_.final_path, ec);
    if (ec) {
        CC::LogUpper::Error("rename session file failed: {} -> {}: {}",
                       session_.tmp_path, session_.final_path, ec.message());
    } else {
        CC::LogUpper::Info("session file closed ({}): {}",
                      session_.abnormal ? "aborted" : "committed",
                      session_.final_path);
    }
}

void CollectionManager::recoverOrphanSessions()
{
    std::error_code ec;
    if (!fs::exists(config_.data_dir, ec)) return;

    for (const auto& entry : fs::directory_iterator(config_.data_dir, ec)) {
        if (ec) break;
        const std::string name = entry.path().filename().string();
        const std::string suffix = ".csv.tmp";
        if (name.size() <= suffix.size() ||
            name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) {
            continue;
        }
        fs::path target = entry.path();
        target.replace_filename(name.substr(0, name.size() - suffix.size())
                                + ".incomplete.csv");
        fs::path candidate = target;
        int suffix_idx = 1;
        while (fs::exists(candidate)) {
            candidate = target;
            candidate.replace_filename(target.stem().string() + "_"
                                       + std::to_string(suffix_idx++) + ".csv");
        }
        fs::rename(entry.path(), candidate, ec);
        CC::LogUpper::Warn("recovered orphan session file: {} -> {}",
                      name, candidate.filename().string());
    }
}

// ---------------------------------------------------------------------------
// Bus event handlers
// ---------------------------------------------------------------------------

void CollectionManager::onProcessState(const ProcessStateEvent& ev)
{
    CollectionKind kind = CollectionKind::Unknown;
    const std::string unit = toLower(ev.unit);
    if (unit == "grind" || unit == "grinding") {
        kind = CollectionKind::Grinding;
    } else if (unit == "cut" || unit == "cutting") {
        kind = CollectionKind::Cutting;
    } else {
        return;
    }

    // UnitState: IDLE=0, RUNNING=1 (see events.h).
    if (ev.state == 1) {
        SessionMetadata meta;
        meta.program_num = ev.data; // GrindUnit/CutUnit 形参（PLC ProgramNum）
        beginSession(kind, meta);
    } else if (ev.state == 0) {
        commitSession();
    }
}

void CollectionManager::onEstop(const EstopEvent& ev)
{
    if (ev.active) {
        abortSession(CollectionAbortReason::Estop, "emergency stop pressed");
    }
}

void CollectionManager::onPause(const PauseEvent& ev)
{
    setSuspended(ev.paused);
}

void CollectionManager::onNodeState(const NodeStateEvent& ev)
{
    // NodeState FAILED=3 (see events.h).
    if (ev.state == 3) {
        abortSession(CollectionAbortReason::ProcessFailed,
                     "node failed code=" + std::to_string(ev.error_code));
    }
}

void CollectionManager::onProcessFinished(const ProcessFinishedEvent& ev)
{
    if (!ev.success) {
        abortSession(CollectionAbortReason::ProcessFailed,
                     ev.error_msg.empty() ? "process finished unsuccessfully"
                                          : ev.error_msg);
    }
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

std::string CollectionManager::kindName(CollectionKind kind)
{
    switch (kind) {
    case CollectionKind::Grinding: return "grinding";
    case CollectionKind::Cutting:  return "cutting";
    default:                       return "collect";
    }
}

std::string CollectionManager::makeSessionId()
{
    static std::atomic<unsigned> sequence{0};
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tmv;
    localtime_r(&t, &tmv);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d_%04u",
                  tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                  tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
                  (sequence.fetch_add(1) + 1) % 10000u);
    return std::string(buf);
}

int64_t CollectionManager::wallNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int64_t CollectionManager::steadyNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

} // namespace collection
} // namespace WOLIF
