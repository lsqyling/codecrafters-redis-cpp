#pragma once

#include <coronet/task.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "connection.hpp"

namespace redis {

class Server;

inline constexpr std::string_view kReplicaAckWaitKey =
    "__redis_replica_ack__";

// Master-side replication state. Client-side (replica) logic lives in
// run_replica_client().
class ReplicationState {
public:
    explicit ReplicationState(bool is_replica = false);

    void add_replica(const std::shared_ptr<Connection>& connection);
    void remove_replica(const Connection* connection);
    [[nodiscard]] std::size_t replica_count();
    [[nodiscard]] std::size_t count_acked(std::uint64_t target);

    // Writes bytes to every replica and advances the master offset.
    void propagate(std::string_view bytes);
    void send_getack();

    std::string replid;
    std::uint64_t offset{0};
    bool is_replica{false};

private:
    std::vector<std::weak_ptr<Connection>> replicas_;
    void prune_closed();
};

void append_full_resync_response(std::string& out,
                                    const ReplicationState& replication);

// Connects to the configured master, performs the Redis handshake and applies
// the replication stream. Intended to run as a background coroutine.
coronet::task<> run_replica_client(Server& server);

}  // namespace redis
