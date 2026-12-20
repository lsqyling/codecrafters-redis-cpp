#include "commands.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "command_utils.hpp"
#include "resp.hpp"

namespace redis {

bool CommandNameEqual::operator()(std::string_view lhs,
                                  std::string_view rhs) const noexcept {
    return ascii_iequals(lhs, rhs);
}

namespace {

const CommandMap& registry() {
    static const CommandMap commands = [] {
        CommandMap map;
        register_core_commands(map);
        register_list_commands(map);
        register_stream_commands(map);
        register_zset_commands(map);
        register_bitmap_commands(map);
        register_geo_commands(map);
        register_pubsub_commands(map);
        register_auth_commands(map);
        register_replication_commands(map);
        return map;
    }();
    return commands;
}

const CommandSpec* find_spec(std::string_view command) {
    const auto it = registry().find(command);
    return it == registry().end() ? nullptr : &it->second;
}

bool allowed_in_subscribed_mode(std::string_view command) noexcept {
    return ascii_iequals(command, "SUBSCRIBE") ||
           ascii_iequals(command, "UNSUBSCRIBE") ||
           ascii_iequals(command, "PSUBSCRIBE") ||
           ascii_iequals(command, "PUNSUBSCRIBE") ||
           ascii_iequals(command, "PING") || ascii_iequals(command, "QUIT") ||
           ascii_iequals(command, "RESET");
}

void apply_write_hooks(CommandContext& context, const CommandArgs& args) {
    if (context.from_master || context.replaying) {
        return;
    }

    std::string encoded;
    resp::append_command(encoded, args);
    if (context.server.config.appendonly) {
        context.server.aof.append(encoded);
    }
    if (context.server.is_master()) {
        context.server.replication.propagate(encoded);
        context.connection->last_write_offset =
            context.server.replication.offset;
    }
}

coronet::task<CommandResult> execute_direct(CommandContext& context,
                                            const CommandArgs& args) {
    if (args.empty()) {
        co_return CommandResult{};
    }
    const CommandSpec* spec = find_spec(args[0]);
    if (spec == nullptr) {
        co_return fail("ERR unknown command '" + std::string{args[0]} + "'");
    }

    CommandResult result;
    if (spec->async != nullptr) {
        result = co_await spec->async(context, args);
    } else {
        result = spec->sync(context, args);
    }
    if (result && spec->write) {
        apply_write_hooks(context, args);
    }
    co_return result;
}

}  // namespace

CommandResult execute_sync_command(CommandContext& context,
                                   const CommandArgs& args) {
    if (args.empty()) {
        return {};
    }
    const CommandSpec* spec = find_spec(args[0]);
    if (spec == nullptr || spec->sync == nullptr) {
        return fail("ERR unknown command '" + std::string{args[0]} + "'");
    }
    return spec->sync(context, args);
}

coronet::task<CommandResult> execute_command(CommandContext& context,
                                             const CommandArgs& args) {
    if (args.empty()) {
        co_return CommandResult{};
    }

    const std::string_view command = args[0];
    auto& connection = context.connection;

    if (!connection->authenticated && !ascii_iequals(command, "AUTH") &&
        !ascii_iequals(command, "QUIT")) {
        co_return fail("NOAUTH Authentication required.");
    }

    if (!connection->subscriptions.empty() &&
        !allowed_in_subscribed_mode(command)) {
        std::string message = "ERR Can't execute '";
        message += ascii_lower(command);
        message +=
            "': only (P|S)SUBSCRIBE / (P|S)UNSUBSCRIBE / PING / QUIT / RESET "
            "are allowed in this context";
        co_return fail(message);
    }

    if (ascii_iequals(command, "MULTI")) {
        if (connection->in_multi) {
            co_return fail("ERR MULTI calls can not be nested");
        }
        connection->in_multi = true;
        connection->queued_commands.clear();
        resp::append_simple_string(context.response, "OK");
        co_return CommandResult{};
    }

    if (ascii_iequals(command, "EXEC")) {
        if (!connection->in_multi) {
            co_return fail("ERR EXEC without MULTI");
        }
        auto queued = std::move(connection->queued_commands);
        connection->queued_commands.clear();
        connection->in_multi = false;

        bool aborted = false;
        for (const auto& [key, version] : connection->watched_keys) {
            if (context.server.store.version(key) != version) {
                aborted = true;
                break;
            }
        }
        connection->watched_keys.clear();
        if (aborted) {
            resp::append_null_array(context.response);
            co_return CommandResult{};
        }

        resp::append_array_header(context.response, queued.size());
        for (auto& stored : queued) {
            CommandArgs views;
            views.reserve(stored.size());
            for (const auto& arg : stored) {
                views.emplace_back(arg);
            }
            std::string each;
            CommandContext sub_context{context.server, connection, each,
                                       context.from_master, context.replaying,
                                       false};
            auto result = co_await execute_direct(sub_context, views);
            if (!result) {
                resp::append_error(context.response, result.error());
            } else {
                context.response.append(each);
            }
        }
        co_return CommandResult{};
    }

    if (ascii_iequals(command, "DISCARD")) {
        if (!connection->in_multi) {
            co_return fail("ERR DISCARD without MULTI");
        }
        connection->queued_commands.clear();
        connection->in_multi = false;
        connection->watched_keys.clear();
        resp::append_simple_string(context.response, "OK");
        co_return CommandResult{};
    }

    if (ascii_iequals(command, "WATCH")) {
        if (connection->in_multi) {
            co_return fail("ERR WATCH inside MULTI is not allowed");
        }
        if (args.size() < 2) {
            co_return wrong_args("watch");
        }
        for (std::size_t i = 1; i < args.size(); ++i) {
            connection->watched_keys.try_emplace(
                std::string{args[i]}, context.server.store.version(args[i]));
        }
        resp::append_simple_string(context.response, "OK");
        co_return CommandResult{};
    }

    if (ascii_iequals(command, "UNWATCH")) {
        connection->watched_keys.clear();
        resp::append_simple_string(context.response, "OK");
        co_return CommandResult{};
    }

    if (connection->in_multi) {
        std::vector<std::string> queued;
        queued.reserve(args.size());
        for (const auto arg : args) {
            queued.emplace_back(arg);
        }
        connection->queued_commands.push_back(std::move(queued));
        resp::append_simple_string(context.response, "QUEUED");
        co_return CommandResult{};
    }

    co_return co_await execute_direct(context, args);
}

}  // namespace redis
