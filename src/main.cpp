#include <coronet/coronet.hpp>

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "commands.hpp"
#include "resp.hpp"
#include "store.hpp"
#include "waiters.hpp"

namespace {

constexpr std::uint16_t kDefaultPort = 6379;

// Serve one client connection. Each connection runs as its own coronet
// coroutine on the single-threaded epoll event loop, so many clients can be
// handled concurrently without blocking one another.
coronet::task<> serve_client(coronet::tcp_socket sock, redis::DataStore& store,
                             redis::WaiterRegistry& waiters) {
    char buffer[4096];
    std::string pending;
    pending.reserve(4096);
    std::string response;
    std::vector<std::string_view> args;
    args.reserve(8);

    while (true) {
        const int received = co_await sock.recv(buffer);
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

            const auto result = co_await redis::execute_command(
                args, store, waiters, response);
            if (!result) {
                redis::resp::append_error(response, result.error());
            }
        }
        if (consumed > 0) {
            pending.erase(0, consumed);
        }

        // A send may write only part of the buffer; keep going until the whole
        // response has been handed to the kernel.
        std::size_t offset = 0;
        while (offset < response.size()) {
            const int sent = co_await sock.send(
                {response.data() + offset, response.size() - offset});
            if (sent <= 0) {
                co_return;
            }
            offset += static_cast<std::size_t>(sent);
        }
        if (close_after_write) {
            break;
        }
    }
}

coronet::task<> run_server(std::uint16_t port, redis::DataStore& store,
                           redis::WaiterRegistry& waiters) {
    coronet::tcp_acceptor acceptor{coronet::inet_address{port}};

    std::fprintf(stderr, "Listening on port %u\n",
                 static_cast<unsigned>(port));
    std::fflush(stderr);

    while (true) {
        coronet::tcp_socket client = co_await acceptor.accept_socket();
        coronet::co_spawn(serve_client(std::move(client), store, waiters));
    }
}

}  // namespace

int main(int argc, char** argv) {
#if defined(SIGPIPE)
    // A client may disconnect before the server writes its reply; ignore
    // SIGPIPE so a failed send returns EPIPE instead of terminating the server.
    std::signal(SIGPIPE, SIG_IGN);
#endif

    std::uint16_t port = kDefaultPort;
    if (argc > 1) {
        port = static_cast<std::uint16_t>(std::atoi(argv[1]));
    }

    // No try/catch on the request path: coronet's io_context scheduler is not
    // exception-driven, and per-I/O errors are returned directly from the
    // co_await expressions. A startup failure (e.g. port already in use) is
    // fatal and terminates the process.
    redis::DataStore store;
    redis::WaiterRegistry waiters;
    coronet::io_context ctx;
    ctx.co_spawn(run_server(port, store, waiters));
    ctx.start();
    ctx.join();

    return 0;
}
