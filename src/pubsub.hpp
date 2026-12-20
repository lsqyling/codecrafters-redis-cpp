#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "connection.hpp"

namespace redis {

class PubSub {
public:
    void subscribe(const std::shared_ptr<Connection>& connection,
                   std::string_view channel);
    std::size_t unsubscribe(const std::shared_ptr<Connection>& connection,
                            std::string_view channel);
    std::vector<std::string> unsubscribe_all(
        const std::shared_ptr<Connection>& connection);
    std::size_t publish(std::string_view channel, std::string_view message);
    void remove_connection(const std::shared_ptr<Connection>& connection);

private:
    std::unordered_map<std::string, std::vector<std::weak_ptr<Connection>>>
        channels_;
};

}  // namespace redis
