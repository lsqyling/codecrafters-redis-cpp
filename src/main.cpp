#include <coronet/coronet.hpp>

#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr std::uint16_t kDefaultPort = 6379;
constexpr std::string_view kPong = "+PONG\r\n";

bool parse_size(std::string_view text, std::size_t& value) noexcept {
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

bool ascii_iequals(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        char a = lhs[i];
        char b = rhs[i];
        if (a >= 'A' && a <= 'Z') {
            a = static_cast<char>(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = static_cast<char>(b - 'A' + 'a');
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

struct TransparentStringHash {
    using is_transparent = void;

    std::size_t operator()(std::string_view value) const noexcept {
        return std::hash<std::string_view>{}(value);
    }
    std::size_t operator()(const std::string& value) const noexcept {
        return (*this)(std::string_view{value});
    }
};

struct TransparentStringEqual {
    using is_transparent = void;

    bool operator()(std::string_view lhs, std::string_view rhs) const noexcept {
        return lhs == rhs;
    }
    bool operator()(const std::string& lhs, std::string_view rhs) const noexcept {
        return lhs == rhs;
    }
    bool operator()(std::string_view lhs, const std::string& rhs) const noexcept {
        return lhs == rhs;
    }
    bool operator()(const std::string& lhs, const std::string& rhs) const noexcept {
        return lhs == rhs;
    }
};

// All client coroutines share one io_context thread, so the map needs no
// locking. String views used for lookup avoid allocating a temporary key.
class DataStore {
private:
    using Clock = std::chrono::steady_clock;

    struct Entry {
        std::string value;
        Clock::time_point expires_at{};
        bool has_expiry = false;
    };

public:
    void set(std::string_view key, std::string_view value) {
        set_impl(key, value, Clock::time_point{}, false);
    }

    void set(std::string_view key, std::string_view value,
             Clock::duration ttl) {
        set_impl(key, value, Clock::now() + ttl, true);
    }

    const std::string* get(std::string_view key) {
        const auto it = values_.find(key);
        if (it == values_.end()) {
            return nullptr;
        }
        if (it->second.has_expiry && Clock::now() >= it->second.expires_at) {
            values_.erase(it);
            return nullptr;
        }
        return &it->second.value;
    }

private:
    void set_impl(std::string_view key, std::string_view value,
                  Clock::time_point expires_at, bool has_expiry) {
        const auto it = values_.find(key);
        if (it != values_.end()) {
            it->second.value.assign(value);
            it->second.expires_at = expires_at;
            it->second.has_expiry = has_expiry;
            return;
        }
        Entry entry;
        entry.value.assign(value);
        entry.expires_at = expires_at;
        entry.has_expiry = has_expiry;
        values_.emplace(std::string{key}, std::move(entry));
    }

    std::unordered_map<std::string, Entry, TransparentStringHash,
                       TransparentStringEqual>
        values_;
};

std::size_t parse_inline_request(std::string_view data,
                                 std::vector<std::string_view>& args) {
    const auto newline = data.find('\n');
    if (newline == std::string_view::npos) {
        return 0;
    }

    std::string_view line = data.substr(0, newline);
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }

    std::size_t pos = 0;
    while (pos < line.size()) {
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) {
            ++pos;
        }
        const std::size_t start = pos;
        while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t') {
            ++pos;
        }
        if (pos > start) {
            args.emplace_back(line.substr(start, pos - start));
        }
    }
    return newline + 1;
}

// Parses the first complete Redis request in `data` into `args` (views into
// `data`). Returns the number of bytes consumed, or 0 when the request is
// incomplete. Handles RESP arrays of bulk strings (what redis-cli and the test
// client send) as well as inline commands.
std::size_t parse_request(std::string_view data,
                          std::vector<std::string_view>& args) {
    args.clear();
    if (data.empty()) {
        return 0;
    }

    if (data.front() != '*') {
        return parse_inline_request(data, args);
    }

    const auto header_end = data.find("\r\n");
    if (header_end == std::string_view::npos) {
        return 0;
    }
    std::size_t count = 0;
    if (!parse_size(data.substr(1, header_end - 1), count)) {
        return 0;
    }

    std::size_t pos = header_end + 2;
    for (std::size_t i = 0; i < count; ++i) {
        if (pos >= data.size() || data[pos] != '$') {
            return 0;
        }
        const auto length_end = data.find("\r\n", pos + 1);
        if (length_end == std::string_view::npos) {
            return 0;
        }
        std::size_t length = 0;
        if (!parse_size(data.substr(pos + 1, length_end - pos - 1), length)) {
            return 0;
        }
        pos = length_end + 2;
        if (length > data.size() - pos) {
            return 0;
        }
        if (data.size() - pos - length < 2 ||
            data.compare(pos + length, 2, "\r\n") != 0) {
            return 0;
        }
        args.emplace_back(data.data() + pos, length);
        pos += length + 2;
    }
    return pos;
}

void append_bulk_string(std::string& out, std::string_view value) {
    char header[32];
    header[0] = '$';
    const auto [end, error] =
        std::to_chars(header + 1, header + sizeof(header), value.size());
    (void)error;
    out.append(header, static_cast<std::size_t>(end - header));
    out.append("\r\n");
    out.append(value);
    out.append("\r\n");
}

void handle_command(const std::vector<std::string_view>& args,
                    DataStore& store, std::string& response) {
    if (args.empty()) {
        return;
    }

    const std::string_view command = args[0];
    if (ascii_iequals(command, "PING")) {
        if (args.size() == 1) {
            response.append(kPong);
        } else if (args.size() == 2) {
            append_bulk_string(response, args[1]);
        } else {
            response.append("-ERR wrong number of arguments for 'ping' command\r\n");
        }
        return;
    }

    if (ascii_iequals(command, "ECHO")) {
        if (args.size() != 2) {
            response.append("-ERR wrong number of arguments for 'echo' command\r\n");
            return;
        }
        append_bulk_string(response, args[1]);
        return;
    }

    if (ascii_iequals(command, "SET")) {
        if (args.size() == 3) {
            store.set(args[1], args[2]);
            response.append("+OK\r\n");
            return;
        }
        if (args.size() != 5) {
            response.append("-ERR wrong number of arguments for 'set' command\r\n");
            return;
        }

        std::size_t amount = 0;
        if (!parse_size(args[4], amount) || amount == 0) {
            response.append("-ERR invalid expire time in 'set' command\r\n");
            return;
        }

        if (ascii_iequals(args[3], "EX")) {
            store.set(args[1], args[2],
                      std::chrono::seconds{
                          static_cast<std::chrono::seconds::rep>(amount)});
        } else if (ascii_iequals(args[3], "PX")) {
            store.set(args[1], args[2],
                      std::chrono::milliseconds{
                          static_cast<std::chrono::milliseconds::rep>(amount)});
        } else {
            response.append("-ERR syntax error\r\n");
            return;
        }
        response.append("+OK\r\n");
        return;
    }

    if (ascii_iequals(command, "GET")) {
        if (args.size() != 2) {
            response.append("-ERR wrong number of arguments for 'get' command\r\n");
            return;
        }
        const std::string* value = store.get(args[1]);
        if (value == nullptr) {
            response.append("$-1\r\n");
            return;
        }
        append_bulk_string(response, *value);
        return;
    }

    response.append("-ERR unknown command\r\n");
}

// Serve one client connection. Each connection runs as its own coronet
// coroutine on the single-threaded epoll event loop, so many clients can be
// handled concurrently without blocking one another.
coronet::task<> serve_client(coronet::tcp_socket sock, DataStore& store) {
    char buffer[1024];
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
        while (true) {
            const std::size_t request_size =
                parse_request(std::string_view{pending}.substr(consumed), args);
            if (request_size == 0) {
                break;
            }
            consumed += request_size;
            handle_command(args, store, response);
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

coronet::task<> run_server(std::uint16_t port, DataStore& store) {
    coronet::tcp_acceptor acceptor{coronet::inet_address{port}};

    std::fprintf(stderr, "Listening on port %u\n",
                 static_cast<unsigned>(port));
    std::fflush(stderr);

    while (true) {
        coronet::tcp_socket client = co_await acceptor.accept_socket();
        coronet::co_spawn(serve_client(std::move(client), store));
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
    DataStore store;
    coronet::io_context ctx;
    ctx.co_spawn(run_server(port, store));
    ctx.start();
    ctx.join();

    return 0;
}
