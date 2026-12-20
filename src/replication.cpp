#include "replication.hpp"

#include <coronet/coronet.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "commands.hpp"
#include "config.hpp"
#include "resp.hpp"
#include "server.hpp"
#include "util.hpp"

namespace redis {

namespace {

constexpr std::string_view kReplId =
    "75cd7bc10c49047e0d163660f3b90625b1af31dc";
constexpr std::string_view kGetAckCommand =
    "*3\r\n$8\r\nREPLCONF\r\n$6\r\nGETACK\r\n$1\r\n*\r\n";
// Known-good 88-byte empty RDB payload (matches the CodeCrafters fixture).
constexpr char kEmptyRdb[] =
    "\x52\x45\x44\x49\x53\x30\x30\x31\x31\xfa\x09\x72\x65\x64\x69\x73\x2d"
    "\x76\x65\x72\x05\x37\x2e\x32\x2e\x30\xfa\x0a\x72\x65\x64\x69\x73\x2d"
    "\x62\x69\x74\x73\xc0\x40\xfa\x05\x63\x74\x69\x6d\x65\xc2\x6d\x08\xbc"
    "\x65\xfa\x08\x75\x73\x65\x64\x2d\x6d\x65\x6d\xc2\xb0\xc4\x10\x00\xfa"
    "\x08\x61\x6f\x66\x2d\x62\x61\x73\x65\xc0\x00\xff\xf0\x6e\x3b\xfe\xc0"
    "\xff\x5a\xa2";

}  // namespace

class ReplicaLink {
public:
    explicit ReplicaLink(coronet::tcp_socket socket)
        : socket_(std::move(socket)) {}

    [[nodiscard]] coronet::tcp_socket& socket() noexcept { return socket_; }

    coronet::task<bool> send_command(
        const std::vector<std::string_view>& args) {
        std::string encoded;
        resp::append_command(encoded, args);
        std::size_t offset = 0;
        while (offset < encoded.size()) {
            const int sent = co_await socket_.send(
                {encoded.data() + offset, encoded.size() - offset});
            if (sent <= 0) {
                co_return false;
            }
            offset += static_cast<std::size_t>(sent);
        }
        co_return true;
    }

    coronet::task<std::optional<std::string>> read_line() {
        while (true) {
            const auto end = buffer_.find("\r\n");
            if (end != std::string::npos) {
                std::string line = buffer_.substr(0, end);
                buffer_.erase(0, end + 2);
                co_return line;
            }
            char chunk[4096];
            const int received = co_await socket_.recv(chunk);
            if (received <= 0) {
                co_return std::nullopt;
            }
            buffer_.append(chunk, static_cast<std::size_t>(received));
        }
    }

    coronet::task<std::optional<std::string>> read_exact(std::size_t length) {
        while (buffer_.size() < length) {
            char chunk[4096];
            const int received = co_await socket_.recv(chunk);
            if (received <= 0) {
                co_return std::nullopt;
            }
            buffer_.append(chunk, static_cast<std::size_t>(received));
        }
        std::string result = buffer_.substr(0, length);
        buffer_.erase(0, length);
        co_return result;
    }

    std::string release_buffer() {
        std::string result = std::move(buffer_);
        buffer_.clear();
        return result;
    }

private:
    coronet::tcp_socket socket_;
    std::string buffer_;
};

namespace {

coronet::task<bool> perform_handshake(ReplicaLink& link, Server& server) {
    if (!co_await link.send_command({"PING"})) {
        co_return false;
    }
    auto response = co_await link.read_line();
    if (!response || response->empty() || (*response)[0] != '+') {
        co_return false;
    }

    const std::string port = std::to_string(server.config.port);
    if (!co_await link.send_command(
            {"REPLCONF", "listening-port", port})) {
        co_return false;
    }
    response = co_await link.read_line();
    if (!response || response->empty() || (*response)[0] != '+') {
        co_return false;
    }

    if (!co_await link.send_command({"REPLCONF", "capa", "psync2"})) {
        co_return false;
    }
    response = co_await link.read_line();
    if (!response || response->empty() || (*response)[0] != '+') {
        co_return false;
    }

    if (!co_await link.send_command({"PSYNC", "?", "-1"})) {
        co_return false;
    }
    response = co_await link.read_line();
    if (!response || response->empty() || (*response)[0] != '+') {
        co_return false;
    }

    auto rdb_header = co_await link.read_line();
    if (!rdb_header || rdb_header->empty() || (*rdb_header)[0] != '$') {
        co_return false;
    }
    const auto length =
        resp::parse_uint64(std::string_view{*rdb_header}.substr(1));
    if (!length) {
        co_return false;
    }
    auto rdb = co_await link.read_exact(static_cast<std::size_t>(*length));
    if (!rdb) {
        co_return false;
    }
    co_return true;
}

coronet::task<> replica_stream(ReplicaLink& link, Server& server,
                               std::string pending) {
    auto apply_connection =
        std::make_shared<Connection>(coronet::tcp_socket{-1});
    apply_connection->authenticated = true;
    std::string response;
    std::vector<std::string_view> args;
    args.reserve(8);

    while (true) {
        const auto parsed = resp::parse_request(pending, args);
        if (!parsed) {
            if (parsed.error() == resp::ParseError::invalid) {
                co_return;
            }
            char chunk[4096];
            const int received = co_await link.socket().recv(chunk);
            if (received <= 0) {
                co_return;
            }
            pending.append(chunk, static_cast<std::size_t>(received));
            continue;
        }

        const std::size_t consumed = *parsed;
        const bool is_getack =
            args.size() >= 2 && ascii_iequals(args[0], "REPLCONF") &&
            ascii_iequals(args[1], "GETACK");

        if (is_getack) {
            const std::string offset = std::to_string(server.replication.offset);
            if (!co_await link.send_command(
                    {"REPLCONF", "ACK", offset})) {
                co_return;
            }
            server.replication.offset += consumed;
        } else {
            server.replication.offset += consumed;
            response.clear();
            CommandContext context{server, apply_connection, response, true,
                                   false, false};
            auto result = co_await execute_command(context, args);
            (void)result;
        }
        pending.erase(0, consumed);
    }
}

}  // namespace

void append_full_resync_response(std::string& out,
                                 const ReplicationState& replication) {
    resp::append_simple_string(
        out, "FULLRESYNC " + replication.replid + " " +
                 std::to_string(replication.offset));
    out.push_back('$');
    out += std::to_string(sizeof(kEmptyRdb) - 1);
    out += "\r\n";
    out.append(kEmptyRdb, sizeof(kEmptyRdb) - 1);
}

ReplicationState::ReplicationState(bool is_replica)
    : replid(kReplId), is_replica(is_replica) {}

void ReplicationState::add_replica(
    const std::shared_ptr<Connection>& connection) {
    connection->is_replica = true;
    connection->replication_ack = 0;
    replicas_.push_back(connection);
}

void ReplicationState::remove_replica(const Connection* connection) {
    for (auto it = replicas_.begin(); it != replicas_.end();) {
        const auto strong = it->lock();
        if (!strong || strong.get() == connection) {
            it = replicas_.erase(it);
        } else {
            ++it;
        }
    }
}

void ReplicationState::prune_closed() {
    for (auto it = replicas_.begin(); it != replicas_.end();) {
        const auto strong = it->lock();
        if (!strong || strong->closed() || !strong->is_replica) {
            it = replicas_.erase(it);
        } else {
            ++it;
        }
    }
}

std::size_t ReplicationState::replica_count() {
    prune_closed();
    return replicas_.size();
}

std::size_t ReplicationState::count_acked(std::uint64_t target) {
    prune_closed();
    std::size_t count = 0;
    for (const auto& weak : replicas_) {
        const auto strong = weak.lock();
        if (strong && strong->replication_ack >= target) {
            ++count;
        }
    }
    return count;
}

void ReplicationState::propagate(std::string_view bytes) {
    offset += bytes.size();
    prune_closed();
    for (const auto& weak : replicas_) {
        const auto strong = weak.lock();
        if (strong) {
            strong->enqueue(bytes);
        }
    }
}

void ReplicationState::send_getack() {
    propagate(kGetAckCommand);
}

coronet::task<> run_replica_client(Server& server) {
    coronet::inet_address address;
    if (!coronet::inet_address::resolve(server.config.replicaof_host,
                                        server.config.replicaof_port,
                                        address)) {
        co_return;
    }

    for (int attempt = 0; attempt < 50; ++attempt) {
        coronet::tcp_socket socket = coronet::tcp_socket::create_tcp(AF_INET);
        const int result = co_await socket.connect(address);
        if (result == 0) {
            ReplicaLink link(std::move(socket));
            const bool ok = co_await perform_handshake(link, server);
            if (!ok) {
                co_return;
            }
            server.replication.offset = 0;
            server.replication.is_replica = true;
            std::string pending = link.release_buffer();
            co_await replica_stream(link, server, std::move(pending));
            co_return;
        }
        (void)co_await coronet::async::timeout(std::chrono::milliseconds(100));
    }
}

}  // namespace redis
