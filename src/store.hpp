#pragma once

#include <chrono>
#include <compare>
#include <cstdint>
#include <deque>
#include <expected>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace redis {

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

// Sorted set ordered by (score, member) with O(log n) updates.
class ZSet {
public:
    struct Member {
        double score;
        std::string name;
    };

    struct MemberLess {
        bool operator()(const Member& lhs, const Member& rhs) const noexcept {
            if (lhs.score != rhs.score) {
                return lhs.score < rhs.score;
            }
            return lhs.name < rhs.name;
        }
    };

    using Ordered = std::set<Member, MemberLess>;

    // Returns true when the member is newly inserted.
    bool add(std::string_view name, double score);
    bool remove(std::string_view name);
    const double* score(std::string_view name) const noexcept;
    std::optional<std::size_t> rank(std::string_view name) const noexcept;
    std::size_t size() const noexcept { return scores_.size(); }
    bool empty() const noexcept { return scores_.empty(); }
    const Ordered& ordered() const noexcept { return ordered_; }

private:
    Ordered ordered_;
    std::unordered_map<std::string, double, TransparentStringHash,
                       TransparentStringEqual>
        scores_;
};

using List = std::deque<std::string>;
using Value = std::variant<std::string, List, Stream, ZSet>;

enum class StoreError {
    wrong_type,
};

enum class StreamIdError {
    invalid,
};

std::expected<StreamId, StreamIdError> parse_stream_id(
    std::string_view text) noexcept;

// All client coroutines share one io_context thread, so the store needs no
// locking. Lookups use string views to avoid allocating a temporary key.
class DataStore {
public:
    void set(std::string_view key, std::string_view value);
    void set(std::string_view key, std::string_view value,
             std::chrono::steady_clock::duration ttl);

    std::expected<std::string*, StoreError> get_string(std::string_view key);
    std::expected<std::string*, StoreError> get_or_create_string(
        std::string_view key);
    std::expected<List*, StoreError> get_list(std::string_view key);
    std::expected<List*, StoreError> get_or_create_list(std::string_view key);
    std::expected<Stream*, StoreError> get_stream(std::string_view key);
    std::expected<Stream*, StoreError> get_or_create_stream(std::string_view key);
    std::expected<ZSet*, StoreError> get_zset(std::string_view key);
    std::expected<ZSet*, StoreError> get_or_create_zset(std::string_view key);

    std::string_view type_name(std::string_view key);
    void erase(std::string_view key);
    std::vector<std::string> keys();

    // Monotonic per-key modification counter used by WATCH.
    std::uint64_t version(std::string_view key) const noexcept;
    void touch(std::string_view key) noexcept;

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
    std::unordered_map<std::string, std::uint64_t, TransparentStringHash,
                       TransparentStringEqual>
        versions_;
    std::uint64_t next_version_{0};
};

}  // namespace redis
