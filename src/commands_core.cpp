#include <cstdint>
#include <chrono>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "command_utils.hpp"
#include "resp.hpp"

namespace redis {

namespace {

bool glob_match(std::string_view pattern, std::string_view text) {
    std::size_t p = 0;
    std::size_t t = 0;
    std::size_t star = std::string_view::npos;
    std::size_t match = 0;
    while (t < text.size()) {
        if (p < pattern.size() &&
            (pattern[p] == '?' || pattern[p] == text[t])) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            match = t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++match;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') {
        ++p;
    }
    return p == pattern.size();
}

CommandResult cmd_ping(CommandContext& context, const CommandArgs& args) {
    if (!context.connection->subscriptions.empty()) {
        if (args.size() > 2) {
            return wrong_args("ping");
        }
        resp::append_array_header(context.response, 2);
        resp::append_bulk_string(context.response, "pong");
        resp::append_bulk_string(
            context.response,
            args.size() == 2 ? args[1] : std::string_view{});
        return {};
    }
    if (args.size() == 1) {
        resp::append_simple_string(context.response, "PONG");
    } else if (args.size() == 2) {
        resp::append_bulk_string(context.response, args[1]);
    } else {
        return wrong_args("ping");
    }
    return {};
}

CommandResult cmd_echo(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2) {
        return wrong_args("echo");
    }
    resp::append_bulk_string(context.response, args[1]);
    return {};
}

CommandResult cmd_set(CommandContext& context, const CommandArgs& args) {
    if (args.size() == 3) {
        context.server.store.set(args[1], args[2]);
        resp::append_simple_string(context.response, "OK");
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
        context.server.store.set(
            args[1], args[2],
            std::chrono::seconds{
                static_cast<std::chrono::seconds::rep>(*amount)});
    } else if (ascii_iequals(args[3], "PX")) {
        context.server.store.set(
            args[1], args[2],
            std::chrono::milliseconds{
                static_cast<std::chrono::milliseconds::rep>(*amount)});
    } else {
        return fail("ERR syntax error");
    }
    resp::append_simple_string(context.response, "OK");
    return {};
}

CommandResult cmd_get(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2) {
        return wrong_args("get");
    }
    auto value = context.server.store.get_string(args[1]);
    if (!value) {
        return fail(kWrongType);
    }
    if (*value == nullptr) {
        resp::append_null_bulk_string(context.response);
    } else {
        resp::append_bulk_string(context.response, **value);
    }
    return {};
}

CommandResult cmd_incr(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2) {
        return wrong_args("incr");
    }
    auto value = context.server.store.get_string(args[1]);
    if (!value) {
        return fail(kWrongType);
    }

    std::int64_t current = 0;
    if (*value != nullptr) {
        const auto parsed = resp::parse_int64(**value);
        if (!parsed) {
            return fail(kErrNotInteger);
        }
        current = *parsed;
    }
    if (current == std::numeric_limits<std::int64_t>::max()) {
        return fail(kErrNotInteger);
    }
    const std::int64_t next = current + 1;
    const std::string text = std::to_string(next);
    if (*value == nullptr) {
        context.server.store.set(args[1], text);
    } else {
        **value = text;
        context.server.store.touch(args[1]);
    }
    resp::append_integer(context.response, next);
    return {};
}

CommandResult cmd_type(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2) {
        return wrong_args("type");
    }
    resp::append_simple_string(context.response,
                               context.server.store.type_name(args[1]));
    return {};
}

CommandResult cmd_keys(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2) {
        return wrong_args("keys");
    }
    const auto keys = context.server.store.keys();
    std::size_t count = 0;
    for (const auto& key : keys) {
        if (glob_match(args[1], key)) {
            ++count;
        }
    }
    resp::append_array_header(context.response, count);
    for (const auto& key : keys) {
        if (glob_match(args[1], key)) {
            resp::append_bulk_string(context.response, key);
        }
    }
    return {};
}

CommandResult cmd_config(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 2 || !ascii_iequals(args[1], "GET")) {
        return fail("ERR CONFIG subcommand not supported");
    }
    if (args.size() != 3) {
        return wrong_args("config");
    }
    const auto& config = context.server.config;
    std::string value;
    if (ascii_iequals(args[2], "dir")) {
        value = config.dir;
    } else if (ascii_iequals(args[2], "dbfilename")) {
        value = config.dbfilename;
    } else if (ascii_iequals(args[2], "appendonly")) {
        value = config.appendonly ? "yes" : "no";
    } else if (ascii_iequals(args[2], "appenddirname")) {
        value = config.appenddirname;
    } else if (ascii_iequals(args[2], "appendfilename")) {
        value = config.appendfilename;
    } else if (ascii_iequals(args[2], "appendfsync")) {
        value = config.appendfsync;
    } else {
        resp::append_array_header(context.response, 0);
        return {};
    }
    resp::append_array_header(context.response, 2);
    resp::append_bulk_string(context.response, args[2]);
    resp::append_bulk_string(context.response, value);
    return {};
}

CommandResult cmd_select(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2) {
        return wrong_args("select");
    }
    resp::append_simple_string(context.response, "OK");
    return {};
}

}  // namespace

void register_core_commands(CommandMap& commands) {
    commands.emplace("PING", CommandSpec{"PING", cmd_ping, nullptr, false});
    commands.emplace("ECHO", CommandSpec{"ECHO", cmd_echo, nullptr, false});
    commands.emplace("SET", CommandSpec{"SET", cmd_set, nullptr, true});
    commands.emplace("GET", CommandSpec{"GET", cmd_get, nullptr, false});
    commands.emplace("INCR", CommandSpec{"INCR", cmd_incr, nullptr, true});
    commands.emplace("TYPE", CommandSpec{"TYPE", cmd_type, nullptr, false});
    commands.emplace("KEYS", CommandSpec{"KEYS", cmd_keys, nullptr, false});
    commands.emplace("CONFIG", CommandSpec{"CONFIG", cmd_config, nullptr, false});
    commands.emplace("SELECT", CommandSpec{"SELECT", cmd_select, nullptr, false});
}

}  // namespace redis
