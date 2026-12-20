#include <string>
#include <cstdint>
#include <string_view>
#include <vector>

#include "command_utils.hpp"
#include "resp.hpp"

namespace redis {

namespace {

void append_subscribe_reply(std::string& response, std::string_view kind,
                            std::string_view channel, std::size_t count) {
    resp::append_array_header(response, 3);
    resp::append_bulk_string(response, kind);
    resp::append_bulk_string(response, channel);
    resp::append_integer(response, static_cast<std::int64_t>(count));
}

CommandResult cmd_subscribe(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 2) {
        return wrong_args("subscribe");
    }
    for (std::size_t i = 1; i < args.size(); ++i) {
        context.server.pubsub.subscribe(context.connection, args[i]);
        append_subscribe_reply(context.response, "subscribe", args[i],
                               context.connection->subscriptions.size());
    }
    return {};
}

CommandResult cmd_unsubscribe(CommandContext& context,
                              const CommandArgs& args) {
    if (args.size() == 1) {
        if (context.connection->subscriptions.empty()) {
            resp::append_array_header(context.response, 3);
            resp::append_bulk_string(context.response, "unsubscribe");
            resp::append_null_bulk_string(context.response);
            resp::append_integer(context.response, 0);
            return {};
        }
        std::vector<std::string> channels(
            context.connection->subscriptions.begin(),
            context.connection->subscriptions.end());
        for (const auto& channel : channels) {
            const std::size_t count =
                context.server.pubsub.unsubscribe(context.connection, channel);
            append_subscribe_reply(context.response, "unsubscribe", channel,
                                   count);
        }
        return {};
    }
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::size_t count =
            context.server.pubsub.unsubscribe(context.connection, args[i]);
        append_subscribe_reply(context.response, "unsubscribe", args[i],
                               count);
    }
    return {};
}

CommandResult cmd_publish(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 3) {
        return wrong_args("publish");
    }
    const std::size_t delivered =
        context.server.pubsub.publish(args[1], args[2]);
    resp::append_integer(context.response,
                         static_cast<std::int64_t>(delivered));
    return {};
}

}  // namespace

void register_pubsub_commands(CommandMap& commands) {
    commands.emplace("SUBSCRIBE",
                     CommandSpec{"SUBSCRIBE", cmd_subscribe, nullptr, false});
    commands.emplace("UNSUBSCRIBE",
                     CommandSpec{"UNSUBSCRIBE", cmd_unsubscribe, nullptr, false});
    commands.emplace("PUBLISH",
                     CommandSpec{"PUBLISH", cmd_publish, nullptr, false});
}

}  // namespace redis
