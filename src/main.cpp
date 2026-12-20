#include <coronet/coronet.hpp>

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "commands.hpp"
#include "config.hpp"
#include "connection.hpp"
#include "replication.hpp"
#include "resp.hpp"
#include "server.hpp"

namespace {

constexpr std::uint16_t kDefaultPort = 6379;

// Serve one client connection. Each connection runs as its own coronet
// coroutine on the single-threaded epoll event loop, so many clients can be
// handled concurrently without blocking one another.
coronet::task<> serve_client(std::shared_ptr<redis::Connection> connection,
                             redis::Server& server) {
    char buffer[4096];
    std::string pending;
    pending.reserve(4096);
    std::string response;
    std::vector<std::string_view> args;
    args.reserve(8);

    while (true) {
        const int received = co_await connection->socket().recv(buffer);
        if (received <= 0) {
            break;
        }
        pending.append(buffer, static_cast<std::size_t>(received));

        response.clear();
        std::size_t consumed = 0;
        bool close_after_write = false;
        while (true) {
            const auto parsed = redis::resp::parse_request(
                std::string_view{pending}.substr(consumed), args);
            if (!parsed) {
                if (parsed.error() == redis::resp::ParseError::invalid) {
                    redis::resp::append_error(
                        response, "ERR Protocol error: invalid request");
                    close_after_write = true;
                }
                break;
            }
            if (*parsed == 0) {
                break;
            }
            consumed += *parsed;

            redis::CommandContext context{server, connection, response,
                                          false, false, false};
            const auto result = co_await redis::execute_command(context, args);
            if (!result) {
                redis::resp::append_error(response, result.error());
            }
        }
        if (consumed > 0) {
            pending.erase(0, consumed);
        }
        if (!response.empty()) {
            connection->enqueue(response);
        }
        if (close_after_write) {
            break;
        }
    }

    connection->close();
    server.pubsub.remove_connection(connection);
    server.replication.remove_replica(connection.get());
}

coronet::task<> run_server(redis::Server& server) {
    coronet::tcp_acceptor acceptor{
        coronet::inet_address{server.config.port}};

    std::fprintf(stderr, "Listening on port %u\n",
                 static_cast<unsigned>(server.config.port));
    std::fflush(stderr);

    while (true) {
        coronet::tcp_socket client = co_await acceptor.accept_socket();
        auto connection =
            std::make_shared<redis::Connection>(std::move(client));
        connection->authenticated = server.auth.default_nopass();
        coronet::co_spawn(serve_client(std::move(connection), server));
    }
}

}  // namespace

int main(int argc, char** argv) {
#if defined(SIGPIPE)
    // A client may disconnect before the server writes its reply; ignore
    // SIGPIPE so a failed send returns EPIPE instead of terminating the server.
    std::signal(SIGPIPE, SIG_IGN);
#endif

    auto config = redis::ServerConfig::from_args(argc, argv);
    if (config.port == 0) {
        config.port = kDefaultPort;
    }

    redis::Server server(std::move(config));
    server.initialize();

    // No try/catch on the request path: coronet's io_context scheduler is not
    // exception-driven, and per-I/O errors are returned directly from the
    // co_await expressions. A startup failure is fatal.
    coronet::io_context ctx;
    if (server.config.is_replica()) {
        ctx.co_spawn(redis::run_replica_client(server));
    }
    ctx.co_spawn(run_server(server));
    ctx.start();
    ctx.join();

    return 0;
}
