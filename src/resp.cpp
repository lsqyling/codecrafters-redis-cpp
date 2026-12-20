#include "resp.hpp"

#include <charconv>
#include <cmath>
#include <system_error>

namespace redis::resp {

namespace {

template <typename T>
std::expected<T, ParseError> parse_integer(std::string_view text) noexcept {
    if (text.empty()) {
        return std::unexpected(ParseError::invalid);
    }
    T value{};
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::unexpected(ParseError::invalid);
    }
    return value;
}

std::size_t parse_inline_request(std::string_view data,
                                 std::vector<std::string_view>& args) {
    const auto newline = data.find('\n');
    if (newline == std::string_view::npos) {
        return 0;
    }

    std::string_view line = data.substr(0, newline);
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }

    std::size_t pos = 0;
    while (pos < line.size()) {
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
            ++pos;
        }
        const std::size_t start = pos;
        while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t') {
            ++pos;
        }
        if (pos > start) {
            args.emplace_back(line.substr(start, pos - start));
        }
    }
    return newline + 1;
}

template <typename T>
void append_number(std::string& out, T value) {
    char buffer[32];
    const auto [end, error] =
        std::to_chars(buffer, buffer + sizeof(buffer), value);
    (void)error;
    out.append(buffer, static_cast<std::size_t>(end - buffer));
}

}  // namespace

std::expected<std::int64_t, ParseError> parse_int64(
    std::string_view text) noexcept {
    return parse_integer<std::int64_t>(text);
}

std::expected<std::uint64_t, ParseError> parse_uint64(
    std::string_view text) noexcept {
    return parse_integer<std::uint64_t>(text);
}

std::expected<double, ParseError> parse_double(
    std::string_view text) noexcept {
    if (text.empty()) {
        return std::unexpected(ParseError::invalid);
    }
    double value = 0.0;
    const auto [end, error] = std::from_chars(
        text.data(), text.data() + text.size(), value, std::chars_format::general);
    if (error != std::errc{} || end != text.data() + text.size() ||
        !std::isfinite(value)) {
        return std::unexpected(ParseError::invalid);
    }
    return value;
}

std::expected<std::size_t, ParseError> parse_request(
    std::string_view data, std::vector<std::string_view>& args) {
    args.clear();
    if (data.empty()) {
        return std::unexpected(ParseError::incomplete);
    }

    if (data.front() != '*') {
        const std::size_t consumed = parse_inline_request(data, args);
        if (consumed == 0) {
            return std::unexpected(ParseError::incomplete);
        }
        return consumed;
    }

    const auto header_end = data.find("\r\n");
    if (header_end == std::string_view::npos) {
        return std::unexpected(ParseError::incomplete);
    }
    const auto count = parse_uint64(data.substr(1, header_end - 1));
    if (!count) {
        return std::unexpected(ParseError::invalid);
    }

    std::size_t pos = header_end + 2;
    for (std::uint64_t i = 0; i < *count; ++i) {
        if (pos >= data.size()) {
            return std::unexpected(ParseError::incomplete);
        }
        if (data[pos] != '$') {
            return std::unexpected(ParseError::invalid);
        }
        const auto length_end = data.find("\r\n", pos + 1);
        if (length_end == std::string_view::npos) {
            return std::unexpected(ParseError::incomplete);
        }
        const auto length =
            parse_uint64(data.substr(pos + 1, length_end - pos - 1));
        if (!length) {
            return std::unexpected(ParseError::invalid);
        }
        pos = length_end + 2;
        if (*length > data.size() - pos) {
            return std::unexpected(ParseError::incomplete);
        }
        if (data.size() - pos - *length < 2) {
            return std::unexpected(ParseError::incomplete);
        }
        if (data.compare(pos + *length, 2, "\r\n") != 0) {
            return std::unexpected(ParseError::invalid);
        }
        args.emplace_back(data.data() + pos, static_cast<std::size_t>(*length));
        pos += static_cast<std::size_t>(*length) + 2;
    }
    return pos;
}

void append_simple_string(std::string& out, std::string_view value) {
    out.push_back('+');
    out.append(value);
    out.append("\r\n");
}

void append_error(std::string& out, std::string_view value) {
    out.push_back('-');
    out.append(value);
    out.append("\r\n");
}

void append_integer(std::string& out, std::int64_t value) {
    out.push_back(':');
    append_number(out, value);
    out.append("\r\n");
}

void append_bulk_string(std::string& out, std::string_view value) {
    out.push_back('$');
    append_number(out, value.size());
    out.append("\r\n");
    out.append(value);
    out.append("\r\n");
}

void append_null_bulk_string(std::string& out) {
    out.append("$-1\r\n");
}

void append_null_array(std::string& out) {
    out.append("*-1\r\n");
}

void append_array_header(std::string& out, std::size_t count) {
    out.push_back('*');
    append_number(out, count);
    out.append("\r\n");
}

void append_command(std::string& out,
                    const std::vector<std::string_view>& args) {
    append_array_header(out, args.size());
    for (const auto arg : args) {
        append_bulk_string(out, arg);
    }
}

}  // namespace redis::resp
