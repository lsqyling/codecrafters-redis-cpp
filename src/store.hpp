#pragma once

#include <chrono>
#include <compare>
#include <cstdint>
#include <deque>
#include <expected>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace redis {

struct StreamId {
    std::uint64_t ms{0};
    std::uint64_t seq{0};

    friend bool operator==(const StreamId&, const StreamId&) = default;
    friend auto operator<=>(const StreamId&, const StreamId&) = default;

    [[nodiscard]] std::string to_string() const;
};

struct StreamEntry {
    StreamId id;
    std::vector<std::pair<std::string, std::string>> fields;
};

struct Stream {
    std::vector<StreamEntry> entries;
    StreamId last_id{};
};

using List = std::deque<std::string>;
using Value = std::variant<std::string, List, Stream>;

enum class StoreError {
    wrong_type,
};

enum class StreamIdError {
    invalid,
};

std::expected<StreamId, StreamIdError> parse_stream_id(
    std::string_view text) noexcept;

struct TransparentStringHash {
    using is_transparent = void;

    std::size_t operator()(std::string_view value) const noexcept {
        return std::hash<std::string_view>{}(value);
    }
    std::size_t operator()(const std::string& value) const noexcept {
        return (*this)(std::string_view{value});
    }
};

struct TransparentStringEqual {
    using is_transparent = void;

    bool operator()(std::string_view lhs, std::string_view rhs) const noexcept {
        return lhs == rhs;
    }
    bool operator()(const std::string& lhs, std::string_view rhs) const noexcept {
        return lhs == rhs;
    }
    bool operator()(std::string_view lhs, const std::string& rhs) const noexcept {
        return lhs == rhs;
    }
    bool operator()(const std::string& lhs, const std::string& rhs) const noexcept {
        return lhs == rhs;
    }
};

// All client coroutines share one io_context thread, so the store needs no
// locking. Lookups use string views to avoid allocating a temporary key.
class DataStore {
public:
    void set(std::string_view key, std::string_view value);
    void set(std::string_view key, std::string_view value,
             std::chrono::steady_clock::duration ttl);

    std::expected<const std::string*, StoreError> get_string(
        std::string_view key);
    std::expected<List*, StoreError> get_list(std::string_view key);
    std::expected<List*, StoreError> get_or_create_list(std::string_view key);
    std::expected<Stream*, StoreError> get_stream(std::string_view key);
    std::expected<Stream*, StoreError> get_or_create_stream(std::string_view key);

    std::string_view type_name(std::string_view key);
    void erase(std::string_view key);

private:
    using Clock = std::chrono::steady_clock;

    struct Entry {
        Value value;
        Clock::time_point expires_at{};
        bool has_expiry{false};
    };

    Entry* find(std::string_view key);
    void set_impl(std::string_view key, std::string_view value,
                  Clock::time_point expires_at, bool has_expiry);

    std::unordered_map<std::string, Entry, TransparentStringHash,
                       TransparentStringEqual>
        values_;
};

}  // namespace redis
