#include "commands.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "resp.hpp"

namespace redis {

namespace {

constexpr std::string_view kWrongType =
    "WRONGTYPE Operation against a key holding the wrong kind of value";
constexpr std::string_view kErrNotInteger =
    "ERR value is not an integer or out of range";
constexpr std::string_view kErrXaddZero =
    "ERR The ID specified in XADD must be greater than 0-0";
constexpr std::string_view kErrXaddTooSmall =
    "ERR The ID specified in XADD is equal or smaller than the target stream "
    "top item";
constexpr std::string_view kErrInvalidStreamId =
    "ERR Invalid stream ID specified as stream command argument";

using Clock = std::chrono::steady_clock;

bool ascii_iequals(std::string_view lhs, std::string_view rhs) noexcept {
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

CommandResult fail(std::string_view message) {
    return std::unexpected(std::string{message});
}

CommandResult wrong_args(std::string_view command) {
    std::string message = "ERR wrong number of arguments for '";
    message.append(command);
    message.append("' command");
    return std::unexpected(std::move(message));
}

CommandResult cmd_ping(const std::vector<std::string_view>& args,
                       std::string& response) {
    if (args.size() == 1) {
        resp::append_simple_string(response, "PONG");
    } else if (args.size() == 2) {
        resp::append_bulk_string(response, args[1]);
    } else {
        return wrong_args("ping");
    }
    return {};
}

CommandResult cmd_echo(const std::vector<std::string_view>& args,
                       std::string& response) {
    if (args.size() != 2) {
        return wrong_args("echo");
    }
    resp::append_bulk_string(response, args[1]);
    return {};
}

CommandResult cmd_set(const std::vector<std::string_view>& args,
                      DataStore& store, std::string& response) {
    if (args.size() == 3) {
        store.set(args[1], args[2]);
        resp::append_simple_string(response, "OK");
        return {};
    }
    if (args.size() != 5) {
        return wrong_args("set");
    }

    const auto amount = resp::parse_int64(args[4]);
    if (!amount || *amount <= 0) {
        return fail("ERR invalid expire time in 'set' command");
    }

    if (ascii_iequals(args[3], "EX")) {
        store.set(args[1], args[2],
                  std::chrono::seconds{
                      static_cast<std::chrono::seconds::rep>(*amount)});
    } else if (ascii_iequals(args[3], "PX")) {
        store.set(args[1], args[2],
                  std::chrono::milliseconds{
                      static_cast<std::chrono::milliseconds::rep>(*amount)});
    } else {
        return fail("ERR syntax error");
    }
    resp::append_simple_string(response, "OK");
    return {};
}

CommandResult cmd_get(const std::vector<std::string_view>& args,
                      DataStore& store, std::string& response) {
    if (args.size() != 2) {
        return wrong_args("get");
    }
    auto value = store.get_string(args[1]);
    if (!value) {
        return fail(kWrongType);
    }
    if (*value == nullptr) {
        resp::append_null_bulk_string(response);
    } else {
        resp::append_bulk_string(response, **value);
    }
    return {};
}

CommandResult cmd_type(const std::vector<std::string_view>& args,
                       DataStore& store, std::string& response) {
    if (args.size() != 2) {
        return wrong_args("type");
    }
    resp::append_simple_string(response, store.type_name(args[1]));
    return {};
}

CommandResult cmd_push(const std::vector<std::string_view>& args,
                       DataStore& store, WaiterRegistry& waiters,
                       std::string& response, bool left) {
    if (args.size() < 3) {
        return wrong_args(left ? "lpush" : "rpush");
    }

    auto list_result = store.get_or_create_list(args[1]);
    if (!list_result) {
        return fail(kWrongType);
    }
    List* list = *list_result;
    for (std::size_t i = 2; i < args.size(); ++i) {
        if (left) {
            list->emplace_front(args[i]);
        } else {
            list->emplace_back(args[i]);
        }
    }

    resp::append_integer(response, static_cast<std::int64_t>(list->size()));
    waiters.notify_key(args[1]);
    return {};
}

CommandResult cmd_lrange(const std::vector<std::string_view>& args,
                         DataStore& store, std::string& response) {
    if (args.size() != 4) {
        return wrong_args("lrange");
    }
    const auto start_result = resp::parse_int64(args[2]);
    const auto stop_result = resp::parse_int64(args[3]);
    if (!start_result || !stop_result) {
        return fail(kErrNotInteger);
    }

    auto list_result = store.get_list(args[1]);
    if (!list_result) {
        return fail(kWrongType);
    }
    List* list = *list_result;
    if (list == nullptr || list->empty()) {
        resp::append_array_header(response, 0);
        return {};
    }

    const auto length = static_cast<std::int64_t>(list->size());
    std::int64_t start = *start_result;
    std::int64_t stop = *stop_result;
    if (start < 0) {
        start += length;
    }
    if (stop < 0) {
        stop += length;
    }
    if (start < 0) {
        start = 0;
    }
    if (stop >= length) {
        stop = length - 1;
    }
    if (start >= length || stop < 0 || start > stop) {
        resp::append_array_header(response, 0);
        return {};
    }

    const auto first = static_cast<std::size_t>(start);
    const auto last = static_cast<std::size_t>(stop);
    resp::append_array_header(response, last - first + 1);
    for (std::size_t i = first; i <= last; ++i) {
        resp::append_bulk_string(response, (*list)[i]);
    }
    return {};
}

CommandResult cmd_llen(const std::vector<std::string_view>& args,
                       DataStore& store, std::string& response) {
    if (args.size() != 2) {
        return wrong_args("llen");
    }
    auto list_result = store.get_list(args[1]);
    if (!list_result) {
        return fail(kWrongType);
    }
    const List* list = *list_result;
    resp::append_integer(
        response,
        list == nullptr ? 0 : static_cast<std::int64_t>(list->size()));
    return {};
}

CommandResult cmd_lpop(const std::vector<std::string_view>& args,
                       DataStore& store, std::string& response) {
    if (args.size() != 2 && args.size() != 3) {
        return wrong_args("lpop");
    }
    const bool has_count = args.size() == 3;
    std::int64_t count = 1;
    if (has_count) {
        const auto parsed = resp::parse_int64(args[2]);
        if (!parsed || *parsed < 0) {
            return fail(kErrNotInteger);
        }
        count = *parsed;
    }

    auto list_result = store.get_list(args[1]);
    if (!list_result) {
        return fail(kWrongType);
    }
    List* list = *list_result;
    if (list == nullptr || list->empty()) {
        if (has_count) {
            resp::append_null_array(response);
        } else {
            resp::append_null_bulk_string(response);
        }
        return {};
    }

    if (has_count && count == 0) {
        resp::append_array_header(response, 0);
        return {};
    }

    if (!has_count) {
        std::string value = std::move(list->front());
        list->pop_front();
        if (list->empty()) {
            store.erase(args[1]);
        }
        resp::append_bulk_string(response, value);
        return {};
    }

    const auto to_pop = std::min<std::int64_t>(
        count, static_cast<std::int64_t>(list->size()));
    resp::append_array_header(response, static_cast<std::size_t>(to_pop));
    for (std::int64_t i = 0; i < to_pop; ++i) {
        resp::append_bulk_string(response, list->front());
        list->pop_front();
    }
    if (list->empty()) {
        store.erase(args[1]);
    }
    return {};
}

coronet::task<CommandResult> cmd_blpop(
    const std::vector<std::string_view>& args, DataStore& store,
    WaiterRegistry& waiters, std::string& response) {
    if (args.size() < 3) {
        co_return wrong_args("blpop");
    }
    const auto timeout_result = resp::parse_double(args.back());
    if (!timeout_result || *timeout_result < 0.0) {
        co_return fail("ERR timeout is not a float or out of range");
    }

    const double timeout_seconds = *timeout_result;
    const std::vector<std::string_view> keys(args.begin() + 1,
                                             args.end() - 1);
    const bool has_timeout = timeout_seconds > 0.0;
    Clock::time_point deadline{};
    if (has_timeout) {
        Clock::duration timeout =
            std::chrono::duration_cast<Clock::duration>(
                std::chrono::duration<double>(timeout_seconds));
        if (timeout <= Clock::duration::zero()) {
            timeout = Clock::duration{1};
        }
        deadline = Clock::now() + timeout;
    }

    while (true) {
        for (const auto key : keys) {
            auto list_result = store.get_list(key);
            if (!list_result) {
                co_return fail(kWrongType);
            }
            List* list = *list_result;
            if (list == nullptr || list->empty()) {
                continue;
            }

            std::string value = std::move(list->front());
            list->pop_front();
            if (list->empty()) {
                store.erase(key);
            }
            resp::append_array_header(response, 2);
            resp::append_bulk_string(response, key);
            resp::append_bulk_string(response, value);
            co_return CommandResult{};
        }

        Clock::duration remaining = Clock::duration::zero();
        if (has_timeout) {
            const auto now = Clock::now();
            if (now >= deadline) {
                resp::append_null_array(response);
                co_return CommandResult{};
            }
            remaining = deadline - now;
        }

        auto waiter = waiters.register_waiter(keys);
        co_await waiters.wait(waiter, remaining);
        if (waiter->timed_out) {
            resp::append_null_array(response);
            co_return CommandResult{};
        }
    }
}

std::uint64_t current_time_ms() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto count =
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    return count > 0 ? static_cast<std::uint64_t>(count) : 0;
}

CommandResult cmd_xadd(const std::vector<std::string_view>& args,
                       DataStore& store, WaiterRegistry& waiters,
                       std::string& response) {
    if (args.size() < 5 || ((args.size() - 3) % 2) != 0) {
        return wrong_args("xadd");
    }

    auto stream_result = store.get_stream(args[1]);
    if (!stream_result) {
        return fail(kWrongType);
    }
    Stream* stream = *stream_result;
    const StreamId last =
        stream == nullptr ? StreamId{} : stream->last_id;

    StreamId id{};
    const std::string_view id_spec = args[2];
    if (id_spec == "*") {
        const auto now = current_time_ms();
        if (now > last.ms) {
            id = StreamId{now, 0};
        } else {
            id = StreamId{last.ms, last.seq + 1};
        }
    } else {
        const auto dash = id_spec.find('-');
        if (dash != std::string_view::npos &&
            id_spec.substr(dash + 1) == "*") {
            const auto ms = resp::parse_uint64(id_spec.substr(0, dash));
            if (!ms) {
                return fail(kErrInvalidStreamId);
            }
            if (*ms < last.ms) {
                return fail(kErrXaddTooSmall);
            }
            id = StreamId{*ms, *ms == last.ms ? last.seq + 1 : 0};
            if (id <= last) {
                return fail(kErrXaddTooSmall);
            }
        } else {
            const auto parsed = parse_stream_id(id_spec);
            if (!parsed) {
                return fail(kErrInvalidStreamId);
            }
            id = *parsed;
            if (id == StreamId{0, 0}) {
                return fail(kErrXaddZero);
            }
            if (id <= last) {
                return fail(kErrXaddTooSmall);
            }
        }
    }

    if (stream == nullptr) {
        auto created = store.get_or_create_stream(args[1]);
        if (!created) {
            return fail(kWrongType);
        }
        stream = *created;
    }

    StreamEntry entry;
    entry.id = id;
    entry.fields.reserve((args.size() - 3) / 2);
    for (std::size_t i = 3; i + 1 < args.size(); i += 2) {
        entry.fields.emplace_back(std::string{args[i]},
                                  std::string{args[i + 1]});
    }
    stream->entries.push_back(std::move(entry));
    stream->last_id = id;

    resp::append_bulk_string(response, id.to_string());
    waiters.notify_key(args[1]);
    return {};
}

CommandResult cmd_xrange(const std::vector<std::string_view>& args,
                         DataStore& store, std::string& response) {
    if (args.size() != 4) {
        return wrong_args("xrange");
    }

    auto stream_result = store.get_stream(args[1]);
    if (!stream_result) {
        return fail(kWrongType);
    }
    const Stream* stream = *stream_result;

    StreamId start{};
    if (args[2] != "-") {
        const auto parsed = parse_stream_id(args[2]);
        if (!parsed) {
            return fail(kErrInvalidStreamId);
        }
        start = *parsed;
    }

    StreamId end{std::numeric_limits<std::uint64_t>::max(),
                 std::numeric_limits<std::uint64_t>::max()};
    if (args[3] != "+") {
        const auto parsed = parse_stream_id(args[3]);
        if (!parsed) {
            return fail(kErrInvalidStreamId);
        }
        end = *parsed;
    }

    if (stream == nullptr) {
        resp::append_array_header(response, 0);
        return {};
    }

    std::size_t count = 0;
    for (const auto& entry : stream->entries) {
        if (entry.id >= start && entry.id <= end) {
            ++count;
        }
    }

    resp::append_array_header(response, count);
    for (const auto& entry : stream->entries) {
        if (entry.id < start || entry.id > end) {
            continue;
        }
        resp::append_array_header(response, 2);
        resp::append_bulk_string(response, entry.id.to_string());
        resp::append_array_header(response, entry.fields.size() * 2);
        for (const auto& [field, value] : entry.fields) {
            resp::append_bulk_string(response, field);
            resp::append_bulk_string(response, value);
        }
    }
    return {};
}

std::expected<bool, std::string_view> collect_xread(
    DataStore& store, const std::vector<std::string>& keys,
    const std::vector<StreamId>& ids, std::size_t max_count,
    std::string& response) {
    struct Slice {
        const Stream* stream;
        std::size_t key_index;
        std::size_t begin;
        std::size_t count;
    };

    std::vector<Slice> slices;
    slices.reserve(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i) {
        auto stream_result = store.get_stream(keys[i]);
        if (!stream_result) {
            return std::unexpected(kWrongType);
        }
        const Stream* stream = *stream_result;
        if (stream == nullptr) {
            continue;
        }

        const auto& entries = stream->entries;
        const auto it = std::upper_bound(
            entries.begin(), entries.end(), ids[i],
            [](const StreamId& value, const StreamEntry& entry) {
                return value < entry.id;
            });
        const auto begin = static_cast<std::size_t>(it - entries.begin());
        std::size_t available = entries.size() - begin;
        if (available == 0) {
            continue;
        }
        if (available > max_count) {
            available = max_count;
        }
        if (available == 0) {
            continue;
        }
        slices.push_back(Slice{stream, i, begin, available});
    }

    if (slices.empty()) {
        return false;
    }

    resp::append_array_header(response, slices.size());
    for (const auto& slice : slices) {
        resp::append_array_header(response, 2);
        resp::append_bulk_string(response, keys[slice.key_index]);
        resp::append_array_header(response, slice.count);
        const auto& entries = slice.stream->entries;
        for (std::size_t j = 0; j < slice.count; ++j) {
            const auto& entry = entries[slice.begin + j];
            resp::append_array_header(response, 2);
            resp::append_bulk_string(response, entry.id.to_string());
            resp::append_array_header(response, entry.fields.size() * 2);
            for (const auto& [field, value] : entry.fields) {
                resp::append_bulk_string(response, field);
                resp::append_bulk_string(response, value);
            }
        }
    }
    return true;
}

coronet::task<CommandResult> cmd_xread(
    const std::vector<std::string_view>& args, DataStore& store,
    WaiterRegistry& waiters, std::string& response) {
    std::optional<std::int64_t> block_ms;
    std::size_t max_count = std::numeric_limits<std::size_t>::max();

    std::size_t pos = 1;
    while (pos < args.size()) {
        if (ascii_iequals(args[pos], "BLOCK")) {
            if (pos + 1 >= args.size()) {
                co_return wrong_args("xread");
            }
            const auto value = resp::parse_int64(args[pos + 1]);
            if (!value || *value < 0) {
                co_return fail("ERR timeout is not an integer or out of range");
            }
            block_ms = *value;
            pos += 2;
        } else if (ascii_iequals(args[pos], "COUNT")) {
            if (pos + 1 >= args.size()) {
                co_return wrong_args("xread");
            }
            const auto value = resp::parse_int64(args[pos + 1]);
            if (!value || *value < 0) {
                co_return fail(kErrNotInteger);
            }
            max_count = static_cast<std::size_t>(*value);
            pos += 2;
        } else if (ascii_iequals(args[pos], "STREAMS")) {
            ++pos;
            break;
        } else {
            co_return fail("ERR syntax error");
        }
    }

    if (pos >= args.size()) {
        co_return wrong_args("xread");
    }
    const std::size_t remaining = args.size() - pos;
    if ((remaining % 2) != 0) {
        co_return fail(
            "ERR Unbalanced XREAD list of streams: for each stream key an ID "
            "or '$' must be specified.");
    }
    const std::size_t stream_count = remaining / 2;

    std::vector<std::string> keys;
    std::vector<StreamId> ids;
    keys.reserve(stream_count);
    ids.reserve(stream_count);
    for (std::size_t i = 0; i < stream_count; ++i) {
        keys.emplace_back(args[pos + i]);
    }
    for (std::size_t i = 0; i < stream_count; ++i) {
        const auto id_text = args[pos + stream_count + i];
        auto stream_result = store.get_stream(keys[i]);
        if (!stream_result) {
            co_return fail(kWrongType);
        }
        const Stream* stream = *stream_result;
        if (id_text == "$") {
            ids.push_back(stream == nullptr ? StreamId{} : stream->last_id);
        } else {
            const auto parsed = parse_stream_id(id_text);
            if (!parsed) {
                co_return fail(kErrInvalidStreamId);
            }
            ids.push_back(*parsed);
        }
    }

    const bool should_block = block_ms.has_value();
    const bool has_timeout = should_block && *block_ms > 0;
    Clock::time_point deadline{};
    if (has_timeout) {
        deadline = Clock::now() +
                   std::chrono::duration_cast<Clock::duration>(
                       std::chrono::milliseconds(*block_ms));
    }

    std::vector<std::string_view> key_views;
    key_views.reserve(keys.size());
    for (const auto& key : keys) {
        key_views.emplace_back(key);
    }

    while (true) {
        const auto collected =
            collect_xread(store, keys, ids, max_count, response);
        if (!collected) {
            co_return fail(collected.error());
        }
        if (*collected) {
            co_return CommandResult{};
        }
        if (!should_block) {
            resp::append_null_array(response);
            co_return CommandResult{};
        }

        Clock::duration remaining_time = Clock::duration::zero();
        if (has_timeout) {
            const auto now = Clock::now();
            if (now >= deadline) {
                resp::append_null_array(response);
                co_return CommandResult{};
            }
            remaining_time = deadline - now;
        }

        auto waiter = waiters.register_waiter(key_views);
        co_await waiters.wait(waiter, remaining_time);
        if (waiter->timed_out) {
            resp::append_null_array(response);
            co_return CommandResult{};
        }
    }
}

}  // namespace

coronet::task<CommandResult> execute_command(
    const std::vector<std::string_view>& args, DataStore& store,
    WaiterRegistry& waiters, std::string& response) {
    if (args.empty()) {
        co_return CommandResult{};
    }

    const std::string_view command = args[0];
    if (ascii_iequals(command, "PING")) {
        co_return cmd_ping(args, response);
    }
    if (ascii_iequals(command, "ECHO")) {
        co_return cmd_echo(args, response);
    }
    if (ascii_iequals(command, "SET")) {
        co_return cmd_set(args, store, response);
    }
    if (ascii_iequals(command, "GET")) {
        co_return cmd_get(args, store, response);
    }
    if (ascii_iequals(command, "TYPE")) {
        co_return cmd_type(args, store, response);
    }
    if (ascii_iequals(command, "RPUSH")) {
        co_return cmd_push(args, store, waiters, response, false);
    }
    if (ascii_iequals(command, "LPUSH")) {
        co_return cmd_push(args, store, waiters, response, true);
    }
    if (ascii_iequals(command, "LRANGE")) {
        co_return cmd_lrange(args, store, response);
    }
    if (ascii_iequals(command, "LLEN")) {
        co_return cmd_llen(args, store, response);
    }
    if (ascii_iequals(command, "LPOP")) {
        co_return cmd_lpop(args, store, response);
    }
    if (ascii_iequals(command, "BLPOP")) {
        const auto result = co_await cmd_blpop(args, store, waiters, response);
        co_return result;
    }
    if (ascii_iequals(command, "XADD")) {
        co_return cmd_xadd(args, store, waiters, response);
    }
    if (ascii_iequals(command, "XRANGE")) {
        co_return cmd_xrange(args, store, response);
    }
    if (ascii_iequals(command, "XREAD")) {
        const auto result = co_await cmd_xread(args, store, waiters, response);
        co_return result;
    }

    co_return fail("ERR unknown command '" + std::string{command} + "'");
}

}  // namespace redis
