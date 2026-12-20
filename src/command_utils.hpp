#pragma once

#include <cmath>
#include <string>
#include <string_view>
#include <utility>

#include "commands.hpp"
#include "util.hpp"

namespace redis {

inline constexpr std::string_view kWrongType =
    "WRONGTYPE Operation against a key holding the wrong kind of value";
inline constexpr std::string_view kErrNotInteger =
    "ERR value is not an integer or out of range";

inline CommandResult fail(std::string_view message) {
    return std::unexpected(std::string{message});
}

inline CommandResult wrong_args(std::string_view command) {
    std::string message = "ERR wrong number of arguments for '";
    message.append(command);
    message.append("' command");
    return std::unexpected(std::move(message));
}

inline bool valid_number(double value) noexcept {
    return std::isfinite(value);
}

}  // namespace redis
