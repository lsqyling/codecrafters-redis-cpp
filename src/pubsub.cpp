#include "pubsub.hpp"

#include <algorithm>
#include <utility>

#include "resp.hpp"

namespace redis {

void PubSub::subscribe(const std::shared_ptr<Connection>& connection,
                       std::string_view channel) {
    const auto [it, inserted] =
        connection->subscriptions.emplace(std::string{channel});
    if (!inserted) {
        return;
    }
    channels_[std::string{channel}].push_back(connection);
}

std::size_t PubSub::unsubscribe(const std::shared_ptr<Connection>& connection,
                                std::string_view channel) {
    const auto erased = connection->subscriptions.erase(std::string{channel});
    if (erased > 0) {
        const auto it = channels_.find(std::string{channel});
        if (it != channels_.end()) {
            auto& subscribers = it->second;
            subscribers.erase(
                std::remove_if(subscribers.begin(), subscribers.end(),
                               [&](const std::weak_ptr<Connection>& weak) {
                                   const auto strong = weak.lock();
                                   return !strong || strong == connection;
                               }),
                subscribers.end());
            if (subscribers.empty()) {
                channels_.erase(it);
            }
        }
    }
    return connection->subscriptions.size();
}

std::vector<std::string> PubSub::unsubscribe_all(
    const std::shared_ptr<Connection>& connection) {
    std::vector<std::string> channels;
    channels.reserve(connection->subscriptions.size());
    for (const auto& channel : connection->subscriptions) {
        channels.push_back(channel);
    }
    for (const auto& channel : channels) {
        unsubscribe(connection, channel);
    }
    return channels;
}

std::size_t PubSub::publish(std::string_view channel,
                            std::string_view message) {
    const auto it = channels_.find(std::string{channel});
    if (it == channels_.end()) {
        return 0;
    }

    std::string frame;
    resp::append_array_header(frame, 3);
    resp::append_bulk_string(frame, "message");
    resp::append_bulk_string(frame, channel);
    resp::append_bulk_string(frame, message);

    std::size_t delivered = 0;
    auto& subscribers = it->second;
    for (const auto& weak : subscribers) {
        const auto connection = weak.lock();
        if (!connection || connection->closed()) {
            continue;
        }
        connection->enqueue(frame);
        ++delivered;
    }
    // Drop expired weak references eagerly.
    subscribers.erase(
        std::remove_if(subscribers.begin(), subscribers.end(),
                       [](const std::weak_ptr<Connection>& weak) {
                           return weak.expired();
                       }),
        subscribers.end());
    if (subscribers.empty()) {
        channels_.erase(it);
    }
    return delivered;
}

void PubSub::remove_connection(
    const std::shared_ptr<Connection>& connection) {
    for (const auto& channel : connection->subscriptions) {
        const auto it = channels_.find(channel);
        if (it == channels_.end()) {
            continue;
        }
        auto& subscribers = it->second;
        subscribers.erase(
            std::remove_if(subscribers.begin(), subscribers.end(),
                           [&](const std::weak_ptr<Connection>& weak) {
                               const auto strong = weak.lock();
                               return !strong || strong == connection;
                           }),
            subscribers.end());
        if (subscribers.empty()) {
            channels_.erase(it);
        }
    }
    connection->subscriptions.clear();
}

}  // namespace redis
