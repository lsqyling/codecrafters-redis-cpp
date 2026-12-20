#include <cstdint>
#include <string>
#include <string_view>

#include "command_utils.hpp"
#include "resp.hpp"

namespace redis {

namespace {

CommandResult cmd_zadd(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 4 || ((args.size() - 2) % 2) != 0) {
        return wrong_args("zadd");
    }
    auto zset_result = context.server.store.get_or_create_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    ZSet* zset = *zset_result;
    std::int64_t added = 0;
    for (std::size_t i = 2; i + 1 < args.size(); i += 2) {
        const auto score = resp::parse_double(args[i]);
        if (!score) {
            return fail("ERR value is not a valid float");
        }
        if (zset->add(args[i + 1], *score)) {
            ++added;
        }
    }
    context.server.store.touch(args[1]);
    resp::append_integer(context.response, added);
    return {};
}

CommandResult cmd_zcard(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2) {
        return wrong_args("zcard");
    }
    auto zset_result = context.server.store.get_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    const ZSet* zset = *zset_result;
    resp::append_integer(
        context.response,
        zset == nullptr ? 0 : static_cast<std::int64_t>(zset->size()));
    return {};
}

CommandResult cmd_zrank(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 3) {
        return wrong_args("zrank");
    }
    auto zset_result = context.server.store.get_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    const ZSet* zset = *zset_result;
    if (zset == nullptr) {
        resp::append_null_bulk_string(context.response);
        return {};
    }
    const auto rank = zset->rank(args[2]);
    if (!rank) {
        resp::append_null_bulk_string(context.response);
    } else {
        resp::append_integer(context.response, static_cast<std::int64_t>(*rank));
    }
    return {};
}

CommandResult cmd_zrange(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 4) {
        return wrong_args("zrange");
    }
    const auto start_result = resp::parse_int64(args[2]);
    const auto stop_result = resp::parse_int64(args[3]);
    if (!start_result || !stop_result) {
        return fail(kErrNotInteger);
    }
    auto zset_result = context.server.store.get_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    const ZSet* zset = *zset_result;
    if (zset == nullptr || zset->empty()) {
        resp::append_array_header(context.response, 0);
        return {};
    }

    const auto length = static_cast<std::int64_t>(zset->size());
    std::int64_t start = *start_result;
    std::int64_t stop = *stop_result;
    if (start < 0) start += length;
    if (stop < 0) stop += length;
    if (start < 0) start = 0;
    if (stop >= length) stop = length - 1;
    if (start >= length || stop < 0 || start > stop) {
        resp::append_array_header(context.response, 0);
        return {};
    }

    const auto first = static_cast<std::size_t>(start);
    const auto last = static_cast<std::size_t>(stop);
    resp::append_array_header(context.response, last - first + 1);
    std::size_t index = 0;
    for (const auto& member : zset->ordered()) {
        if (index >= first && index <= last) {
            resp::append_bulk_string(context.response, member.name);
        }
        if (index == last) {
            break;
        }
        ++index;
    }
    return {};
}

CommandResult cmd_zscore(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 3) {
        return wrong_args("zscore");
    }
    auto zset_result = context.server.store.get_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    const ZSet* zset = *zset_result;
    if (zset == nullptr) {
        resp::append_null_bulk_string(context.response);
        return {};
    }
    const double* score = zset->score(args[2]);
    if (score == nullptr) {
        resp::append_null_bulk_string(context.response);
    } else {
        resp::append_bulk_string(context.response, format_double(*score));
    }
    return {};
}

CommandResult cmd_zrem(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 3) {
        return wrong_args("zrem");
    }
    auto zset_result = context.server.store.get_zset(args[1]);
    if (!zset_result) {
        return fail(kWrongType);
    }
    ZSet* zset = *zset_result;
    if (zset == nullptr) {
        resp::append_integer(context.response, 0);
        return {};
    }
    std::int64_t removed = 0;
    for (std::size_t i = 2; i < args.size(); ++i) {
        if (zset->remove(args[i])) {
            ++removed;
        }
    }
    if (removed > 0) {
        context.server.store.touch(args[1]);
        if (zset->empty()) {
            context.server.store.erase(args[1]);
        }
    }
    resp::append_integer(context.response, removed);
    return {};
}

}  // namespace

void register_zset_commands(CommandMap& commands) {
    commands.emplace("ZADD", CommandSpec{"ZADD", cmd_zadd, nullptr, true});
    commands.emplace("ZCARD", CommandSpec{"ZCARD", cmd_zcard, nullptr, false});
    commands.emplace("ZRANK", CommandSpec{"ZRANK", cmd_zrank, nullptr, false});
    commands.emplace("ZRANGE", CommandSpec{"ZRANGE", cmd_zrange, nullptr, false});
    commands.emplace("ZSCORE", CommandSpec{"ZSCORE", cmd_zscore, nullptr, false});
    commands.emplace("ZREM", CommandSpec{"ZREM", cmd_zrem, nullptr, true});
}

}  // namespace redis
