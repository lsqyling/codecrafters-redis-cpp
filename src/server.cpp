#include "server.hpp"

#include <filesystem>
#include <cstdio>
#include <utility>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <coronet/net/tcp_socket.hpp>

#include "commands.hpp"
#include "connection.hpp"
#include "rdb.hpp"
#include "resp.hpp"

namespace redis {

Server::Server(ServerConfig config)
    : config(std::move(config)),
      aof(this->config),
      replication(this->config.is_replica()) {}

void Server::initialize() {
    const std::string rdb_path =
        (std::filesystem::path(config.dir) / config.dbfilename).string();
    const auto rdb_result = load_rdb_file(store, rdb_path);
    if (!rdb_result) {
        std::fprintf(stderr, "Failed to load RDB: %s\n",
                     rdb_result.error().c_str());
    }

    aof.initialize();
    std::string pending = aof.read_commands();
    if (!pending.empty()) {
        auto replay_connection =
            std::make_shared<Connection>(coronet::tcp_socket{-1});
        replay_connection->authenticated = true;
        std::string response;
        std::vector<std::string_view> args;
        args.reserve(8);
        while (!pending.empty()) {
            const auto parsed = resp::parse_request(pending, args);
            if (!parsed) {
                break;
            }
            const std::size_t consumed = *parsed;
            response.clear();
            CommandContext context{*this, replay_connection, response,
                                   false, true, false};
            auto result = execute_sync_command(context, args);
            (void)result;
            pending.erase(0, consumed);
        }
    }
    aof.open_for_append();
}

}  // namespace redis
