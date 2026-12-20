#pragma once

#include <coronet/task.hpp>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "store.hpp"
#include "waiters.hpp"

namespace redis {

using CommandResult = std::expected<void, std::string>;

coronet::task<CommandResult> execute_command(
    const std::vector<std::string_view>& args, DataStore& store,
    WaiterRegistry& waiters, std::string& response);

}  // namespace redis
