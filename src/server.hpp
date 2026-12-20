#pragma once

#include <string>

#include "aof.hpp"
#include "auth.hpp"
#include "config.hpp"
#include "pubsub.hpp"
#include "replication.hpp"
#include "store.hpp"
#include "waiters.hpp"

namespace redis {

// Aggregates all server-wide state shared by client coroutines.
class Server {
public:
    explicit Server(ServerConfig config);

    // Loads RDB/AOF data and prepares persistence files. Must run before
    // serving clients and before the io_context starts.
    void initialize();

    [[nodiscard]] bool is_master() const noexcept {
        return !config.is_replica();
    }

    ServerConfig config;
    DataStore store;
    AuthState auth;
    PubSub pubsub;
    AofWriter aof;
    ReplicationState replication;
    WaiterRegistry waiters;
};

}  // namespace redis
