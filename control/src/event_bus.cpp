#include "event_bus.h"

#include <cstdio>
#include <exception>

namespace WOLIF{
namespace event{

namespace {

std::mutex g_sink_mtx;
EventExceptionSink g_sink;

void ReportException(const std::string& msg) noexcept
{
    EventExceptionSink sink;
    {
        std::lock_guard<std::mutex> lk(g_sink_mtx);
        sink = g_sink;
    }
    try {
        if (sink)
            sink(msg);
        else
            std::fprintf(stderr, "[event_bus] handler exception: %s\n", msg.c_str());
    } catch (...) {
        // The error report must never cross the noexcept boundary.
    }
}

} // namespace

void SetEventExceptionSink(EventExceptionSink sink)
{
    std::lock_guard<std::mutex> lk(g_sink_mtx);
    g_sink = std::move(sink);
}

void InvokeSafely(const std::function<void()>& fn) noexcept
{
    try {
        fn();
    } catch (const std::exception& e) {
        ReportException(e.what());
    } catch (...) {
        ReportException("unknown exception");
    }
}

EventBus::EventBus() {
    // Does not auto-start the dispatcher. Call start() explicitly.
}

EventBus::~EventBus() {
    stop();
}

void EventBus::start() {
    if (dispatcher_running_.exchange(true)) return;  // Already running.
    dispatcher_ = std::thread([this] {
        while (dispatcher_running_.load()) {
            default_mailbox_.run_once();
        }
    });
}

void EventBus::stop() {
    if (!dispatcher_running_.exchange(false)) return;  // Not running.
    default_mailbox_.stop();
    if (dispatcher_.joinable()) dispatcher_.join();
}
void ThreadMailbox::post(std::function<void()> fn)
{
    std::lock_guard<std::mutex> lk(mtx_);
    queue_.push_back(std::move(fn));
    cv_.notify_one();
}
void ThreadMailbox::run_once()
{
    std::function<void()> fn;
    {
        std::unique_lock<std::mutex> lk(mtx_);
        //wait for nonempty or stop
        cv_.wait(lk, [&]{return !queue_.empty() || stop_;});
        //stop and dont have pending function , return
        if(stop_ && queue_.empty()) return;
        //stop and have pending function or non-stop and have pending function
        fn = std::move(queue_.front());
        queue_.pop_front();
    }
    // Catch-all boundary: a throwing handler must not kill the dispatcher thread.
    InvokeSafely(fn);
}
void ThreadMailbox::stop()
{
    std::lock_guard<std::mutex> lk(mtx_);
    stop_ = true;
    // ?????????????????????????????????????????????????????????????????? UI this???????????????
    queue_.clear();
    //notify all pending function
    cv_.notify_all();
}
void SubscriptionHandle::disconnect()
{
    if (id_ != 0) {
        EventBus::instance().unsubscribe(pattern_, id_);
        id_ = 0;
    }
}

void EventBus::unsubscribe(const std::string &pattern, uint64_t id)
{
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = slots_.find(pattern);
    if(it == slots_.end()) return;
    auto& vec = it->second;
    for(auto v = vec.begin(); v != vec.end(); ++v){
        if(v->id_ == id){
            vec.erase(v);
            break;
        }
    }
    if(vec.empty()) slots_.erase(it);
}

void EventBus::collect(const std::string &pattern, std::type_index t, std::vector<std::function<void(const void *)>> &out)
{
    auto it = slots_.find(pattern);
    if(it == slots_.end()) return;
    for(auto& s: it->second)
        if(s.type_ == t) out.push_back(s.fn_);
}
}
}