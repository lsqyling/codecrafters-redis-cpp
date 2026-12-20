#pragma once

#include <chrono>
#include <coroutine>
#include <coronet/io_context.hpp>
#include <coronet/task.hpp>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace redis {

// Registry for blocked clients (BLPOP / XREAD BLOCK). Waiters only wake a
// suspended coroutine; the command coroutine re-checks the store afterwards,
// which keeps this module independent of list/stream semantics.
class WaiterRegistry {
public:
    struct Waiter {
        std::coroutine_handle<> handle{};
        coronet::io_context* ctx{nullptr};
        std::vector<std::string> keys;
        bool active{true};
        bool timed_out{false};
    };

    std::shared_ptr<Waiter> register_waiter(
        std::span<const std::string_view> keys);
    void unregister_waiter(const std::shared_ptr<Waiter>& waiter);
    void notify_key(std::string_view key);

    // Suspends until notified or until `timeout` elapses. A zero duration means
    // no timeout. After resuming, `waiter->timed_out` tells which path won.
    coronet::task<> wait(std::shared_ptr<Waiter> waiter,
                         std::chrono::steady_clock::duration timeout);

private:
    struct WaitAwaiter {
        std::shared_ptr<Waiter> waiter;

        bool await_ready() const noexcept { return !waiter->active; }
        bool await_suspend(std::coroutine_handle<> handle) noexcept {
            waiter->handle = handle;
            return waiter->active;
        }
        void await_resume() const noexcept {}
    };

    coronet::task<> timeout_task(
        std::shared_ptr<Waiter> waiter,
        std::chrono::steady_clock::duration timeout);

    std::vector<std::shared_ptr<Waiter>> waiters_;
};

}  // namespace redis
