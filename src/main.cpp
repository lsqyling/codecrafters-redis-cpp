#include <coronet/coronet.hpp>

#include <charconv>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

constexpr std::uint16_t kDefaultPort = 6379;
constexpr char kPong[] = "+PONG\r\n";

std::optional<std::size_t> parse_size(std::string_view text) {
    std::size_t value = 0;
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

// Returns the length of the first complete Redis request in `data`, or 0 when
// more bytes are needed (or the data is malformed). Handles RESP arrays of
// bulk strings (what redis-cli and the test client send) and inline commands.
// This makes pipelined requests work: several commands may arrive in a single
// recv(), and each one must get its own reply.
std::size_t complete_request_size(std::string_view data) {
    if (data.empty()) {
        return 0;
    }

    if (data.front() != '*') {
        const auto newline = data.find('\n');
        return newline == std::string_view::npos ? 0 : newline + 1;
    }

    const auto header_end = data.find("\r\n");
    if (header_end == std::string_view::npos) {
        return 0;
    }
    const auto count = parse_size(data.substr(1, header_end - 1));
    if (!count) {
        return 0;
    }

    std::size_t pos = header_end + 2;
    for (std::size_t i = 0; i < *count; ++i) {
        if (pos >= data.size() || data[pos] != '$') {
            return 0;
        }
        const auto length_end = data.find("\r\n", pos + 1);
        if (length_end == std::string_view::npos) {
            return 0;
        }
        const auto length =
            parse_size(data.substr(pos + 1, length_end - pos - 1));
        if (!length) {
            return 0;
        }
        pos = length_end + 2;
        if (*length > data.size() - pos) {
            return 0;
        }
        if (data.size() - pos - *length < 2 ||
            data.compare(pos + *length, 2, "\r\n") != 0) {
            return 0;
        }
        pos += *length + 2;
    }
    return pos;
}

// Serve one client connection. Each connection runs as its own coronet
// coroutine on the single-threaded epoll event loop, so many clients can be
// handled concurrently without blocking one another.
coronet::task<> serve_client(coronet::tcp_socket sock) {
    char buffer[1024];
    std::string pending;

    while (true) {
        const int received = co_await sock.recv(buffer);
        if (received <= 0) {
            break;
        }
        pending.append(buffer, static_cast<std::size_t>(received));

        // The current CodeCrafters stage only sends PING, so reply with PONG
        // for every complete request (the same behaviour as the starter).
        std::string response;
        std::size_t consumed = 0;
        while (true) {
            const std::size_t request_size =
                complete_request_size(std::string_view{pending}.substr(consumed));
            if (request_size == 0) {
                break;
            }
            consumed += request_size;
            response.append(kPong, sizeof(kPong) - 1);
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
    }
}

coronet::task<> run_server(std::uint16_t port) {
    coronet::tcp_acceptor acceptor{coronet::inet_address{port}};

    std::fprintf(stderr, "Listening on port %u\n",
                 static_cast<unsigned>(port));
    std::fflush(stderr);

    while (true) {
        coronet::tcp_socket client = co_await acceptor.accept_socket();
        coronet::co_spawn(serve_client(std::move(client)));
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
    coronet::io_context ctx;
    ctx.co_spawn(run_server(port));
    ctx.start();
    ctx.join();

    return 0;
}
