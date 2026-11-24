/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

#ifndef __WOLIF_CENTER_CONTROL_EVENT_EVENT_BUS_H__
#define __WOLIF_CENTER_CONTROL_EVENT_EVENT_BUS_H__

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <typeindex>
#include <unordered_map>
#include <vector>

/// Shorthand for the global event bus singleton.
#define i_Event_Bus WOLIF::event::EventBus::instance()

namespace WOLIF {
namespace event {

/// Optional sink for exceptions escaping event handlers. Install once at
/// startup (e.g. bind it to the project logger); when unset, exceptions are
/// reported to stderr. The sink itself must not throw.
using EventExceptionSink = std::function<void(const std::string&)>;
void SetEventExceptionSink(EventExceptionSink sink);

/// Invoke a void() callback behind a catch-all boundary.
///
/// A throwing subscriber must never escape the dispatcher thread or the
/// publisher thread: an uncaught exception there would std::terminate the
/// whole process. Both the inline dispatch path and ThreadMailbox::run_once()
/// route every handler through this function.
void InvokeSafely(const std::function<void()>& fn) noexcept;

/**
 * @brief Per-thread mailbox that serializes handler invocation on a chosen thread.
 *
 * If a subscriber provides a ThreadMailbox, events are posted into the queue
 * and drained by run_once() on the owning thread. This keeps UI updates on
 * the GUI thread even when publishers run on worker threads.
 */
class ThreadMailbox {
public:
    /// @brief Enqueue a callable.
    void post(std::function<void()> fn);
    /// @brief Execute the next queued callable (blocks until one arrives).
    void run_once();
    /// @brief Stop the mailbox and drop any pending callables.
    void stop();
private:
    std::mutex mtx_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> queue_;
    bool stop_ = false;
};

class EventBus;

/**
 * @brief RAII handle returned by EventBus::subscribe.
 *
 * When the handle goes out of scope, the subscription is automatically
 * disconnected. Move-only; non-copyable.
 */
class SubscriptionHandle {
public:
    SubscriptionHandle() = default;
    SubscriptionHandle(uint64_t id, std::string pattern)
        : id_(id), pattern_(std::move(pattern)) {}
    SubscriptionHandle(const SubscriptionHandle&) = delete;
    SubscriptionHandle& operator=(const SubscriptionHandle&) = delete;
    SubscriptionHandle(SubscriptionHandle&& o) noexcept
        : id_(o.id_), pattern_(std::move(o.pattern_)) { o.id_ = 0; }
    SubscriptionHandle& operator=(SubscriptionHandle&& o) noexcept {
        if (this != &o) { disconnect(); id_ = o.id_; pattern_ = std::move(o.pattern_); o.id_ = 0; }
        return *this;
    }
    ~SubscriptionHandle() { disconnect(); }

    /// @return true if this handle refers to an active subscription.
    bool valid() const { return id_ != 0; }
    /// @brief Disconnect immediately.
    void disconnect();
private:
    uint64_t id_ = 0;
    std::string pattern_;
    friend class EventBus;
};

/**
 * @brief In-process pub/sub event bus with topic prefix matching.
 *
 * Topics use dotted namespaces (e.g. "process.6.state", "device.plc").
 * A subscriber on "process.*" receives every "process.*.state" event; a
 * subscriber on "process.6.state" receives only tool-change state events.
 *
 * Events are POD structs passed by const reference. Publishers may run on any
 * thread; handlers run either inline (synchronously on the publisher thread)
 * or on a ThreadMailbox thread if one is supplied.
 *
 * Singleton.
 */
class EventBus {
public:
    /// @return The singleton instance.
    static EventBus& instance() {
        static EventBus bus;
        return bus;
    }

    /**
     * @brief Subscribe to events on a topic pattern.
     * @tparam T       Event struct type.
     * @param pattern  Exact topic or dotted prefix ending in ".*".
     * @param handler  Callback invoked when a matching event is published.
     * @param affinity Optional mailbox; if non-null, the handler is queued there.
     * @return RAII handle; destructor unsubscribes.
     */
    template<typename T>
    SubscriptionHandle subscribe(const std::string& pattern,
                                std::function<void(const T&)> handler,
                                ThreadMailbox* affinity = nullptr) {
        std::lock_guard<std::mutex> lk(mtx_);
        uint64_t id = next_id_++;
        slots_[pattern].push_back(Slot{
            id, typeid(T),
            [handler, affinity](const void* p){
                const T& ev = *static_cast<const T*>(p);
                if (affinity)
                    affinity->post([handler, ev] { handler(ev); });
                else
                    handler(ev);
            }
        });
        return SubscriptionHandle(id, pattern);
    }

    /**
     * @brief Publish an event on a topic.
     * @tparam T      Event struct type.
     * @param topic   Exact topic, e.g. "process.6.state".
     * @param ev      Event payload.
     *
     * Dispatches to every exact-pattern subscriber and to every prefix pattern
     * formed by successively trimming the topic's trailing segments and
     * appending ".*".
     */
    template<typename T>
    void publish(const std::string& topic, const T& ev) {
        std::vector<std::function<void(const void*)>> calls;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            collect(topic, typeid(T), calls);
            std::string cur = topic;
            while (true) {
                auto dot = cur.rfind('.');
                if (dot == std::string::npos) break;
                cur = cur.substr(0, dot);
                collect(cur + ".*", typeid(T), calls);
                if (cur.find('.') == std::string::npos) break;
            }
        }
        // Dispatch: async if dispatcher is running, otherwise sync inline.
        if (dispatcher_running_.load()) {
            for (auto& fn : calls) {
                default_mailbox_.post([fn, ev] { fn(&ev); });
            }
        } else {
            // Inline on the publisher thread; shield it from a throwing handler.
            for (auto& fn : calls) {
                InvokeSafely([&fn, &ev] { fn(&ev); });
            }
        }
    }

    /// @brief Remove a specific subscription by id.
    void unsubscribe(const std::string& pattern, uint64_t id);

    /// @brief Start the background dispatcher thread.
    ///
    /// Call once at program startup. Until start() is called, publish()
    /// falls back to synchronous inline dispatch.
    void start();

    /// @brief Stop the background dispatcher thread and join.
    void stop();

private:
    struct Slot {
        uint64_t id_;
        std::type_index type_;
        std::function<void(const void*)> fn_;
    };

    void collect(const std::string& pattern,
                 std::type_index t,
                 std::vector<std::function<void(const void*)>>& out);

    EventBus();
    ~EventBus();

    std::mutex mtx_;
    std::unordered_map<std::string, std::vector<Slot>> slots_;
    uint64_t next_id_ = 1;

    ThreadMailbox default_mailbox_;  ///< Default dispatch mailbox (async).
    std::thread dispatcher_;         ///< Background thread running default mailbox.
    std::atomic<bool> dispatcher_running_{false};  ///< Async mode flag.
};

} // namespace event
} // namespace WOLIF

#endif
