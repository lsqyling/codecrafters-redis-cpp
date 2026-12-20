#pragma once

#include <coronet/task.hpp>
#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "connection.hpp"
#include "server.hpp"

namespace redis {

using CommandResult = std::expected<void, std::string>;
using CommandArgs = std::vector<std::string_view>;

struct CommandContext {
    Server& server;
    std::shared_ptr<Connection> connection;
    std::string& response;
    bool from_master{false};  // command came from the replication stream
    bool replaying{false};    // command came from AOF replay
    bool suppress_reply{false};
};

using SyncCommandHandler = CommandResult (*)(CommandContext&, const CommandArgs&);
using AsyncCommandHandler = coronet::task<CommandResult> (*)(CommandContext&,
                                                             const CommandArgs&);

struct CommandSpec {
    std::string_view name;
    SyncCommandHandler sync{nullptr};
    AsyncCommandHandler async{nullptr};
    bool write{false};
};

struct CommandNameHash {
    std::size_t operator()(std::string_view value) const noexcept {
        std::size_t hash = 1469598103934665603ULL;
        for (char c : value) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
            hash ^= static_cast<unsigned char>(c);
            hash *= 1099511628211ULL;
        }
        return hash;
    }
};

struct CommandNameEqual {
    bool operator()(std::string_view lhs, std::string_view rhs) const noexcept;
};

using CommandMap =
    std::unordered_map<std::string_view, CommandSpec, CommandNameHash,
                       CommandNameEqual>;

void register_core_commands(CommandMap& commands);
void register_list_commands(CommandMap& commands);
void register_stream_commands(CommandMap& commands);
void register_zset_commands(CommandMap& commands);
void register_bitmap_commands(CommandMap& commands);
void register_geo_commands(CommandMap& commands);
void register_pubsub_commands(CommandMap& commands);
void register_auth_commands(CommandMap& commands);
void register_replication_commands(CommandMap& commands);

// Full command path: authentication, subscribed-mode checks, MULTI queuing,
// execution and persistence/replication hooks. Returns an error message on
// failure (the caller encodes it as a RESP error).
coronet::task<CommandResult> execute_command(CommandContext& context,
                                             const CommandArgs& args);

// Synchronous lookup used by AOF replay; bypasses transaction/auth logic.
CommandResult execute_sync_command(CommandContext& context,
                                   const CommandArgs& args);

}  // namespace redis
