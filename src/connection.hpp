#pragma once

#include <coronet/net/tcp_socket.hpp>
#include <coronet/task.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace redis {

// Per-connection state. Output is queued so a publisher/replication writer can
// enqueue frames while the connection's own coroutine is blocked on recv().
// Sends are performed with a raw non-blocking send() rather than coronet's
// async send: coronet uses EPOLLONESHOT per fd, so awaiting send() on the same
// fd while another coroutine awaits recv() would overwrite the recv wait.
class Connection : public std::enable_shared_from_this<Connection> {
public:
    explicit Connection(coronet::tcp_socket socket);

    [[nodiscard]] coronet::tcp_socket& socket() noexcept { return socket_; }
    [[nodiscard]] bool closed() const noexcept { return closed_; }

    void enqueue(std::string_view data);
    void close() noexcept { closed_ = true; }

    // Authentication / ACL state.
    bool authenticated{true};

    // MULTI/EXEC and WATCH state.
    bool in_multi{false};
    std::vector<std::vector<std::string>> queued_commands;
    std::unordered_map<std::string, std::uint64_t> watched_keys;

    // Pub/Sub channels this connection is subscribed to.
    std::unordered_set<std::string> subscriptions;

    // Replication state for a connection that sent PSYNC on a master.
    bool is_replica{false};
    std::uint64_t replication_ack{0};

    // Master offset after the last write propagated from this client.
    std::uint64_t last_write_offset{0};

private:
    static coronet::task<> flush_loop(std::shared_ptr<Connection> self);
    void flush_now();

    coronet::tcp_socket socket_;
    std::string outbox_;
    std::size_t outbox_offset_{0};
    bool writing_{false};
    bool closed_{false};
};

}  // namespace redis
