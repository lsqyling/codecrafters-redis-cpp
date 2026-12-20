#include "store.hpp"

#include <charconv>
#include <iterator>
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
    result.append(buffer, static_cast<std::size_t>(end - buffer));
    result.push_back('-');
    auto [seq_end, seq_error] =
        std::to_chars(buffer, buffer + sizeof(buffer), seq);
    (void)seq_error;
    result.append(buffer, static_cast<std::size_t>(seq_end - buffer));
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

bool ZSet::add(std::string_view name, double score) {
    const auto it = scores_.find(name);
    if (it != scores_.end()) {
        if (it->second == score) {
            return false;
        }
        const auto node = ordered_.find(Member{it->second, it->first});
        if (node != ordered_.end()) {
            ordered_.erase(node);
        }
        it->second = score;
        ordered_.insert(Member{score, it->first});
        return false;
    }
    const auto [inserted, ok] = scores_.emplace(std::string{name}, score);
    (void)ok;
    ordered_.insert(Member{score, inserted->first});
    return true;
}

bool ZSet::remove(std::string_view name) {
    const auto it = scores_.find(name);
    if (it == scores_.end()) {
        return false;
    }
    const auto node = ordered_.find(Member{it->second, it->first});
    if (node != ordered_.end()) {
        ordered_.erase(node);
    }
    scores_.erase(it);
    return true;
}

const double* ZSet::score(std::string_view name) const noexcept {
    const auto it = scores_.find(name);
    return it == scores_.end() ? nullptr : &it->second;
}

std::optional<std::size_t> ZSet::rank(std::string_view name) const noexcept {
    const auto* found_score = score(name);
    if (found_score == nullptr) {
        return std::nullopt;
    }
    const auto it = ordered_.find(Member{*found_score, std::string{name}});
    if (it == ordered_.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(std::distance(ordered_.begin(), it));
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
    } else {
        Entry entry;
        entry.value.emplace<std::string>(value);
        entry.expires_at = expires_at;
        entry.has_expiry = has_expiry;
        values_.emplace(std::string{key}, std::move(entry));
    }
    touch(key);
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

std::expected<std::string*, StoreError> DataStore::get_string(
    std::string_view key) {
    Entry* entry = find(key);
    if (entry == nullptr) {
        return static_cast<std::string*>(nullptr);
    }
    auto* value = std::get_if<std::string>(&entry->value);
    if (value == nullptr) {
        return std::unexpected(StoreError::wrong_type);
    }
    return value;
}

std::expected<std::string*, StoreError> DataStore::get_or_create_string(
    std::string_view key) {
    Entry* entry = find(key);
    if (entry != nullptr) {
        auto* value = std::get_if<std::string>(&entry->value);
        if (value == nullptr) {
            return std::unexpected(StoreError::wrong_type);
        }
        return value;
    }
    Entry created;
    created.value.emplace<std::string>();
    auto [it, inserted] = values_.emplace(std::string{key}, std::move(created));
    (void)inserted;
    return &std::get<std::string>(it->second.value);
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

std::expected<ZSet*, StoreError> DataStore::get_zset(std::string_view key) {
    Entry* entry = find(key);
    if (entry == nullptr) {
        return static_cast<ZSet*>(nullptr);
    }
    auto* zset = std::get_if<ZSet>(&entry->value);
    if (zset == nullptr) {
        return std::unexpected(StoreError::wrong_type);
    }
    return zset;
}

std::expected<ZSet*, StoreError> DataStore::get_or_create_zset(
    std::string_view key) {
    Entry* entry = find(key);
    if (entry != nullptr) {
        auto* zset = std::get_if<ZSet>(&entry->value);
        if (zset == nullptr) {
            return std::unexpected(StoreError::wrong_type);
        }
        return zset;
    }

    Entry created;
    created.value.emplace<ZSet>();
    auto [it, inserted] = values_.emplace(std::string{key}, std::move(created));
    (void)inserted;
    return &std::get<ZSet>(it->second.value);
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
            } else if constexpr (std::is_same_v<T, Stream>) {
                return "stream";
            } else {
                return "zset";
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

std::vector<std::string> DataStore::keys() {
    std::vector<std::string> result;
    result.reserve(values_.size());
    for (auto it = values_.begin(); it != values_.end();) {
        if (it->second.has_expiry && Clock::now() >= it->second.expires_at) {
            it = values_.erase(it);
            continue;
        }
        result.push_back(it->first);
        ++it;
    }
    return result;
}

std::uint64_t DataStore::version(std::string_view key) const noexcept {
    const auto it = versions_.find(key);
    return it == versions_.end() ? 0 : it->second;
}

void DataStore::touch(std::string_view key) noexcept {
    ++next_version_;
    const auto it = versions_.find(key);
    if (it != versions_.end()) {
        it->second = next_version_;
        return;
    }
    versions_.emplace(std::string{key}, next_version_);
}

}  // namespace redis
