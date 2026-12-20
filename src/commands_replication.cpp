#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

#include "command_utils.hpp"
#include "replication.hpp"
#include "resp.hpp"

namespace redis {

namespace {

CommandResult cmd_replconf(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 2) {
        return wrong_args("replconf");
    }
    const std::string_view subcommand = args[1];
    if (ascii_iequals(subcommand, "ACK")) {
        if (args.size() >= 3) {
            const auto offset = resp::parse_uint64(args[2]);
            if (offset && *offset > context.connection->replication_ack) {
                context.connection->replication_ack = *offset;
            }
        }
        context.server.waiters.notify_key(kReplicaAckWaitKey);
        context.suppress_reply = true;
        return {};
    }
    if (ascii_iequals(subcommand, "GETACK")) {
        const std::string offset =
            std::to_string(context.server.replication.offset);
        resp::append_array_header(context.response, 3);
        resp::append_bulk_string(context.response, "REPLCONF");
        resp::append_bulk_string(context.response, "ACK");
        resp::append_bulk_string(context.response, offset);
        return {};
    }
    resp::append_simple_string(context.response, "OK");
    return {};
}

CommandResult cmd_psync(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 3) {
        return wrong_args("psync");
    }
    append_full_resync_response(context.response, context.server.replication);
    context.server.replication.add_replica(context.connection);
    return {};
}

coronet::task<CommandResult> cmd_wait(CommandContext& context,
                                       const CommandArgs& args) {
    if (args.size() != 3) {
        co_return wrong_args("wait");
    }
    const auto required_result = resp::parse_int64(args[1]);
    const auto timeout_result = resp::parse_int64(args[2]);
    if (!required_result || !timeout_result || *required_result < 0 ||
        *timeout_result < 0) {
        co_return fail(kErrNotInteger);
    }
    const auto required = static_cast<std::size_t>(*required_result);
    const std::uint64_t target = context.connection->last_write_offset;
    std::size_t acked =
        context.server.replication.count_acked(target);

    if (target == 0 || required == 0 || acked >= required) {
        resp::append_integer(context.response,
                             static_cast<std::int64_t>(acked));
        co_return CommandResult{};
    }

    context.server.replication.send_getack();
    const bool has_timeout = *timeout_result > 0;
    using Clock = std::chrono::steady_clock;
    Clock::time_point deadline{};
    if (has_timeout) {
        deadline = Clock::now() +
                   std::chrono::duration_cast<Clock::duration>(
                       std::chrono::milliseconds(*timeout_result));
    }
    const std::array<std::string_view, 1> wait_keys{kReplicaAckWaitKey};
    while (context.server.replication.count_acked(target) < required) {
        Clock::duration remaining = Clock::duration::zero();
        if (has_timeout) {
            const auto now = Clock::now();
            if (now >= deadline) {
                break;
            }
            remaining = deadline - now;
        }
        auto waiter = context.server.waiters.register_waiter(wait_keys);
        co_await context.server.waiters.wait(waiter, remaining);
        if (waiter->timed_out) {
            break;
        }
    }
    acked = context.server.replication.count_acked(target);
    resp::append_integer(context.response, static_cast<std::int64_t>(acked));
    co_return CommandResult{};
}

CommandResult cmd_info(CommandContext& context, const CommandArgs& args) {
    if (args.size() > 2) {
        return wrong_args("info");
    }
    const auto& server = context.server;
    std::string payload = "# Replication\r\n";
    if (server.is_master()) {
        payload += "role:master\r\n";
        payload += "connected_slaves:" +
                   std::to_string(server.replication.replica_count()) + "\r\n";
    } else {
        payload += "role:slave\r\n";
        payload += "master_host:" + server.config.replicaof_host + "\r\n";
        payload += "master_port:" +
                   std::to_string(server.config.replicaof_port) + "\r\n";
    }
    payload += "master_replid:" + server.replication.replid + "\r\n";
    payload += "master_repl_offset:" +
               std::to_string(server.replication.offset) + "\r\n";
    resp::append_bulk_string(context.response, payload);
    return {};
}

}  // namespace

void register_replication_commands(CommandMap& commands) {
    commands.emplace("REPLCONF",
                     CommandSpec{"REPLCONF", cmd_replconf, nullptr, false});
    commands.emplace("PSYNC", CommandSpec{"PSYNC", cmd_psync, nullptr, false});
    commands.emplace("WAIT", CommandSpec{"WAIT", nullptr, cmd_wait, false});
    commands.emplace("INFO", CommandSpec{"INFO", cmd_info, nullptr, false});
}

}  // namespace redis
