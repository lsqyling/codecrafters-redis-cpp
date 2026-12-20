#include <algorithm>
#include <chrono>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "command_utils.hpp"
#include "resp.hpp"

namespace redis {

namespace {

constexpr std::string_view kErrXaddZero =
    "ERR The ID specified in XADD must be greater than 0-0";
constexpr std::string_view kErrXaddTooSmall =
    "ERR The ID specified in XADD is equal or smaller than the target stream "
    "top item";
constexpr std::string_view kErrInvalidStreamId =
    "ERR Invalid stream ID specified as stream command argument";

std::uint64_t current_time_ms() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto count =
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    return count > 0 ? static_cast<std::uint64_t>(count) : 0;
}

CommandResult cmd_xadd(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 5 || ((args.size() - 3) % 2) != 0) {
        return wrong_args("xadd");
    }
    auto stream_result = context.server.store.get_stream(args[1]);
    if (!stream_result) {
        return fail(kWrongType);
    }
    Stream* stream = *stream_result;
    const StreamId last = stream == nullptr ? StreamId{} : stream->last_id;

    StreamId id{};
    const std::string_view id_spec = args[2];
    if (id_spec == "*") {
        const auto now = current_time_ms();
        id = now > last.ms ? StreamId{now, 0}
                           : StreamId{last.ms, last.seq + 1};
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
        auto created = context.server.store.get_or_create_stream(args[1]);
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
    context.server.store.touch(args[1]);
    resp::append_bulk_string(context.response, id.to_string());
    context.server.waiters.notify_key(args[1]);
    return {};
}

CommandResult cmd_xrange(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 4) {
        return wrong_args("xrange");
    }
    auto stream_result = context.server.store.get_stream(args[1]);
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
        resp::append_array_header(context.response, 0);
        return {};
    }

    std::size_t count = 0;
    for (const auto& entry : stream->entries) {
        if (entry.id >= start && entry.id <= end) {
            ++count;
        }
    }
    resp::append_array_header(context.response, count);
    for (const auto& entry : stream->entries) {
        if (entry.id < start || entry.id > end) {
            continue;
        }
        resp::append_array_header(context.response, 2);
        resp::append_bulk_string(context.response, entry.id.to_string());
        resp::append_array_header(context.response, entry.fields.size() * 2);
        for (const auto& [field, value] : entry.fields) {
            resp::append_bulk_string(context.response, field);
            resp::append_bulk_string(context.response, value);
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

coronet::task<CommandResult> cmd_xread(CommandContext& context,
                                       const CommandArgs& args) {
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
        auto stream_result = context.server.store.get_stream(keys[i]);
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
    using Clock = std::chrono::steady_clock;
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
        const auto collected = collect_xread(
            context.server.store, keys, ids, max_count, context.response);
        if (!collected) {
            co_return fail(collected.error());
        }
        if (*collected) {
            co_return CommandResult{};
        }
        if (!should_block) {
            resp::append_null_array(context.response);
            co_return CommandResult{};
        }
        Clock::duration remaining_time = Clock::duration::zero();
        if (has_timeout) {
            const auto now = Clock::now();
            if (now >= deadline) {
                resp::append_null_array(context.response);
                co_return CommandResult{};
            }
            remaining_time = deadline - now;
        }
        auto waiter = context.server.waiters.register_waiter(key_views);
        co_await context.server.waiters.wait(waiter, remaining_time);
        if (waiter->timed_out) {
            resp::append_null_array(context.response);
            co_return CommandResult{};
        }
    }
}

}  // namespace

void register_stream_commands(CommandMap& commands) {
    commands.emplace("XADD", CommandSpec{"XADD", cmd_xadd, nullptr, true});
    commands.emplace("XRANGE", CommandSpec{"XRANGE", cmd_xrange, nullptr, false});
    commands.emplace("XREAD", CommandSpec{"XREAD", nullptr, cmd_xread, false});
}

}  // namespace redis
