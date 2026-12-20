#include "store.hpp"

#include <charconv>
#include <system_error>
#include <type_traits>

namespace redis {

namespace {

std::expected<std::uint64_t, StreamIdError> parse_u64(
    std::string_view text) noexcept {
    if (text.empty()) {
        return std::unexpected(StreamIdError::invalid);
    }
    std::uint64_t value = 0;
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::unexpected(StreamIdError::invalid);
    }
    return value;
}

}  // namespace

std::string StreamId::to_string() const {
    std::string result;
    char buffer[48];
    auto [end, error] =
        std::to_chars(buffer, buffer + sizeof(buffer), ms);
    (void)error;
    result.append(buffer, end);
    result.push_back('-');
    auto [seq_end, seq_error] =
        std::to_chars(buffer, buffer + sizeof(buffer), seq);
    (void)seq_error;
    result.append(buffer, seq_end);
    return result;
}

std::expected<StreamId, StreamIdError> parse_stream_id(
    std::string_view text) noexcept {
    if (text.empty()) {
        return std::unexpected(StreamIdError::invalid);
    }

    const auto dash = text.find('-');
    if (dash == std::string_view::npos) {
        const auto ms = parse_u64(text);
        if (!ms) {
            return std::unexpected(StreamIdError::invalid);
        }
        return StreamId{*ms, 0};
    }
    if (text.find('-', dash + 1) != std::string_view::npos) {
        return std::unexpected(StreamIdError::invalid);
    }

    const auto ms = parse_u64(text.substr(0, dash));
    const auto seq = parse_u64(text.substr(dash + 1));
    if (!ms || !seq) {
        return std::unexpected(StreamIdError::invalid);
    }
    return StreamId{*ms, *seq};
}

void DataStore::set(std::string_view key, std::string_view value) {
    set_impl(key, value, Clock::time_point{}, false);
}

void DataStore::set(std::string_view key, std::string_view value,
                    std::chrono::steady_clock::duration ttl) {
    set_impl(key, value, Clock::now() + ttl, true);
}

void DataStore::set_impl(std::string_view key, std::string_view value,
                         Clock::time_point expires_at, bool has_expiry) {
    const auto it = values_.find(key);
    if (it != values_.end()) {
        it->second.value.emplace<std::string>(value);
        it->second.expires_at = expires_at;
        it->second.has_expiry = has_expiry;
        return;
    }

    Entry entry;
    entry.value.emplace<std::string>(value);
    entry.expires_at = expires_at;
    entry.has_expiry = has_expiry;
    values_.emplace(std::string{key}, std::move(entry));
}

DataStore::Entry* DataStore::find(std::string_view key) {
    const auto it = values_.find(key);
    if (it == values_.end()) {
        return nullptr;
    }
    if (it->second.has_expiry && Clock::now() >= it->second.expires_at) {
        values_.erase(it);
        return nullptr;
    }
    return &it->second;
}

std::expected<const std::string*, StoreError> DataStore::get_string(
    std::string_view key) {
    Entry* entry = find(key);
    if (entry == nullptr) {
        return static_cast<const std::string*>(nullptr);
    }
    const auto* value = std::get_if<std::string>(&entry->value);
    if (value == nullptr) {
        return std::unexpected(StoreError::wrong_type);
    }
    return value;
}

std::expected<List*, StoreError> DataStore::get_list(std::string_view key) {
    Entry* entry = find(key);
    if (entry == nullptr) {
        return static_cast<List*>(nullptr);
    }
    auto* list = std::get_if<List>(&entry->value);
    if (list == nullptr) {
        return std::unexpected(StoreError::wrong_type);
    }
    return list;
}

std::expected<List*, StoreError> DataStore::get_or_create_list(
    std::string_view key) {
    Entry* entry = find(key);
    if (entry != nullptr) {
        auto* list = std::get_if<List>(&entry->value);
        if (list == nullptr) {
            return std::unexpected(StoreError::wrong_type);
        }
        return list;
    }

    Entry created;
    created.value.emplace<List>();
    auto [it, inserted] = values_.emplace(std::string{key}, std::move(created));
    (void)inserted;
    return &std::get<List>(it->second.value);
}

std::expected<Stream*, StoreError> DataStore::get_stream(std::string_view key) {
    Entry* entry = find(key);
    if (entry == nullptr) {
        return static_cast<Stream*>(nullptr);
    }
    auto* stream = std::get_if<Stream>(&entry->value);
    if (stream == nullptr) {
        return std::unexpected(StoreError::wrong_type);
    }
    return stream;
}

std::expected<Stream*, StoreError> DataStore::get_or_create_stream(
    std::string_view key) {
    Entry* entry = find(key);
    if (entry != nullptr) {
        auto* stream = std::get_if<Stream>(&entry->value);
        if (stream == nullptr) {
            return std::unexpected(StoreError::wrong_type);
        }
        return stream;
    }

    Entry created;
    created.value.emplace<Stream>();
    auto [it, inserted] = values_.emplace(std::string{key}, std::move(created));
    (void)inserted;
    return &std::get<Stream>(it->second.value);
}

std::string_view DataStore::type_name(std::string_view key) {
    Entry* entry = find(key);
    if (entry == nullptr) {
        return "none";
    }
    return std::visit(
        [](const auto& value) -> std::string_view {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, std::string>) {
                return "string";
            } else if constexpr (std::is_same_v<T, List>) {
                return "list";
            } else {
                return "stream";
            }
        },
        entry->value);
}

void DataStore::erase(std::string_view key) {
    const auto it = values_.find(key);
    if (it != values_.end()) {
        values_.erase(it);
    }
}

}  // namespace redis
