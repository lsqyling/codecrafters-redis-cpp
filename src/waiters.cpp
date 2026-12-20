#include "waiters.hpp"

#include <coronet/coronet.hpp>

namespace redis {

namespace {

bool contains_key(const std::vector<std::string>& keys,
                  std::string_view key) noexcept {
    for (const auto& candidate : keys) {
        if (candidate == key) {
            return true;
        }
    }
    return false;
}

}  // namespace

std::shared_ptr<WaiterRegistry::Waiter> WaiterRegistry::register_waiter(
    std::span<const std::string_view> keys) {
    auto waiter = std::make_shared<Waiter>();
    waiter->ctx = coronet::this_io_context();
    waiter->keys.reserve(keys.size());
    for (const auto key : keys) {
        waiter->keys.emplace_back(key);
    }
    waiters_.push_back(waiter);
    return waiter;
}

void WaiterRegistry::unregister_waiter(
    const std::shared_ptr<Waiter>& waiter) {
    for (auto it = waiters_.begin(); it != waiters_.end(); ++it) {
        if (*it == waiter) {
            waiters_.erase(it);
            return;
        }
    }
}

void WaiterRegistry::notify_key(std::string_view key) {
    for (std::size_t i = 0; i < waiters_.size();) {
        const auto waiter = waiters_[i];
        if (!waiter->active) {
            waiters_[i] = std::move(waiters_.back());
            waiters_.pop_back();
            continue;
        }
        if (!contains_key(waiter->keys, key)) {
            ++i;
            continue;
        }

        waiter->active = false;
        if (waiter->ctx != nullptr && waiter->handle != nullptr) {
            waiter->ctx->spawn_handle(waiter->handle);
        }
        waiters_[i] = std::move(waiters_.back());
        waiters_.pop_back();
    }
}

coronet::task<> WaiterRegistry::timeout_task(
    std::shared_ptr<Waiter> waiter,
    std::chrono::steady_clock::duration timeout) {
    (void)co_await coronet::async::timeout(timeout);
    if (!waiter->active) {
        co_return;
    }

    waiter->active = false;
    waiter->timed_out = true;
    unregister_waiter(waiter);
    if (waiter->ctx != nullptr && waiter->handle != nullptr) {
        waiter->ctx->spawn_handle(waiter->handle);
    }
}

coronet::task<> WaiterRegistry::wait(
    std::shared_ptr<Waiter> waiter,
    std::chrono::steady_clock::duration timeout) {
    if (timeout > std::chrono::steady_clock::duration::zero()) {
        coronet::co_spawn(timeout_task(waiter, timeout));
    }
    co_await WaitAwaiter{waiter};
    unregister_waiter(waiter);
}

}  // namespace redis
