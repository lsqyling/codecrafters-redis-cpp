#pragma once

#include <charconv>
#include <cmath>
#include <string>
#include <string_view>

namespace redis {

inline bool ascii_iequals(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        char a = lhs[i];
        char b = rhs[i];
        if (a >= 'A' && a <= 'Z') {
            a = static_cast<char>(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = static_cast<char>(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

inline std::string ascii_lower(std::string_view text) {
    std::string result{text};
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return result;
}

// Shortest decimal representation that round-trips to the same double.
inline std::string format_double(double value) {
    char buffer[64];
    const auto [end, error] =
        std::to_chars(buffer, buffer + sizeof(buffer), value);
    (void)error;
    return std::string(buffer, static_cast<std::size_t>(end - buffer));
}

inline std::string format_double_fixed(double value, int precision) {
    char buffer[128];
    const auto [end, error] = std::to_chars(
        buffer, buffer + sizeof(buffer), value, std::chars_format::fixed,
        precision);
    (void)error;
    return std::string(buffer, static_cast<std::size_t>(end - buffer));
}

}  // namespace redis
