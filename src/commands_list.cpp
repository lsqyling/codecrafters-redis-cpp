#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

#include "command_utils.hpp"
#include "resp.hpp"

namespace redis {

namespace {

using Clock = std::chrono::steady_clock;

CommandResult cmd_push(CommandContext& context, const CommandArgs& args,
                       bool left) {
    if (args.size() < 3) {
        return wrong_args(left ? "lpush" : "rpush");
    }
    auto list_result = context.server.store.get_or_create_list(args[1]);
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
    context.server.store.touch(args[1]);
    resp::append_integer(context.response, static_cast<std::int64_t>(list->size()));
    context.server.waiters.notify_key(args[1]);
    return {};
}

CommandResult cmd_rpush(CommandContext& context, const CommandArgs& args) {
    return cmd_push(context, args, false);
}

CommandResult cmd_lpush(CommandContext& context, const CommandArgs& args) {
    return cmd_push(context, args, true);
}

CommandResult cmd_lrange(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 4) {
        return wrong_args("lrange");
    }
    const auto start_result = resp::parse_int64(args[2]);
    const auto stop_result = resp::parse_int64(args[3]);
    if (!start_result || !stop_result) {
        return fail(kErrNotInteger);
    }
    auto list_result = context.server.store.get_list(args[1]);
    if (!list_result) {
        return fail(kWrongType);
    }
    List* list = *list_result;
    if (list == nullptr || list->empty()) {
        resp::append_array_header(context.response, 0);
        return {};
    }

    const auto length = static_cast<std::int64_t>(list->size());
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
    for (std::size_t i = first; i <= last; ++i) {
        resp::append_bulk_string(context.response, (*list)[i]);
    }
    return {};
}

CommandResult cmd_llen(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2) {
        return wrong_args("llen");
    }
    auto list_result = context.server.store.get_list(args[1]);
    if (!list_result) {
        return fail(kWrongType);
    }
    const List* list = *list_result;
    resp::append_integer(
        context.response,
        list == nullptr ? 0 : static_cast<std::int64_t>(list->size()));
    return {};
}

CommandResult cmd_lpop(CommandContext& context, const CommandArgs& args) {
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

    auto list_result = context.server.store.get_list(args[1]);
    if (!list_result) {
        return fail(kWrongType);
    }
    List* list = *list_result;
    if (list == nullptr || list->empty()) {
        if (has_count) {
            resp::append_null_array(context.response);
        } else {
            resp::append_null_bulk_string(context.response);
        }
        return {};
    }

    if (has_count && count == 0) {
        resp::append_array_header(context.response, 0);
        return {};
    }

    if (!has_count) {
        std::string value = std::move(list->front());
        list->pop_front();
        context.server.store.touch(args[1]);
        if (list->empty()) {
            context.server.store.erase(args[1]);
        }
        resp::append_bulk_string(context.response, value);
        return {};
    }

    const auto to_pop = std::min<std::int64_t>(
        count, static_cast<std::int64_t>(list->size()));
    resp::append_array_header(context.response, static_cast<std::size_t>(to_pop));
    for (std::int64_t i = 0; i < to_pop; ++i) {
        resp::append_bulk_string(context.response, list->front());
        list->pop_front();
    }
    context.server.store.touch(args[1]);
    if (list->empty()) {
        context.server.store.erase(args[1]);
    }
    return {};
}

coronet::task<CommandResult> cmd_blpop(CommandContext& context,
                                       const CommandArgs& args) {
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
            auto list_result = context.server.store.get_list(key);
            if (!list_result) {
                co_return fail(kWrongType);
            }
            List* list = *list_result;
            if (list == nullptr || list->empty()) {
                continue;
            }
            std::string value = std::move(list->front());
            list->pop_front();
            context.server.store.touch(key);
            if (list->empty()) {
                context.server.store.erase(key);
            }
            resp::append_array_header(context.response, 2);
            resp::append_bulk_string(context.response, key);
            resp::append_bulk_string(context.response, value);
            co_return CommandResult{};
        }

        Clock::duration remaining = Clock::duration::zero();
        if (has_timeout) {
            const auto now = Clock::now();
            if (now >= deadline) {
                resp::append_null_array(context.response);
                co_return CommandResult{};
            }
            remaining = deadline - now;
        }
        auto waiter = context.server.waiters.register_waiter(keys);
        co_await context.server.waiters.wait(waiter, remaining);
        if (waiter->timed_out) {
            resp::append_null_array(context.response);
            co_return CommandResult{};
        }
    }
}

}  // namespace

void register_list_commands(CommandMap& commands) {
    commands.emplace("RPUSH", CommandSpec{"RPUSH", cmd_rpush, nullptr, true});
    commands.emplace("LPUSH", CommandSpec{"LPUSH", cmd_lpush, nullptr, true});
    commands.emplace("LRANGE", CommandSpec{"LRANGE", cmd_lrange, nullptr, false});
    commands.emplace("LLEN", CommandSpec{"LLEN", cmd_llen, nullptr, false});
    commands.emplace("LPOP", CommandSpec{"LPOP", cmd_lpop, nullptr, true});
    commands.emplace("BLPOP", CommandSpec{"BLPOP", nullptr, cmd_blpop, true});
}

}  // namespace redis
