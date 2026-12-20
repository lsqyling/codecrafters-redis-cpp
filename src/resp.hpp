#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace redis::resp {

enum class ParseError {
    incomplete,
    invalid,
};

// Parses the first complete request in `data` into `args` (views into `data`)
// and returns the number of bytes consumed.
std::expected<std::size_t, ParseError> parse_request(
    std::string_view data, std::vector<std::string_view>& args);

std::expected<std::int64_t, ParseError> parse_int64(
    std::string_view text) noexcept;
std::expected<std::uint64_t, ParseError> parse_uint64(
    std::string_view text) noexcept;
std::expected<double, ParseError> parse_double(
    std::string_view text) noexcept;

void append_simple_string(std::string& out, std::string_view value);
void append_error(std::string& out, std::string_view value);
void append_integer(std::string& out, std::int64_t value);
void append_bulk_string(std::string& out, std::string_view value);
void append_null_bulk_string(std::string& out);
void append_null_array(std::string& out);
void append_array_header(std::string& out, std::size_t count);
void append_command(std::string& out,
                    const std::vector<std::string_view>& args);

}  // namespace redis::resp
