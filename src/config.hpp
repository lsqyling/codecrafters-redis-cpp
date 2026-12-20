#pragma once

#include <cstdint>
#include <string>

namespace redis {

struct ServerConfig {
    std::uint16_t port{6379};
    std::string dir;
    std::string dbfilename{"dump.rdb"};
    bool appendonly{false};
    std::string appenddirname{"appendonlydir"};
    std::string appendfilename{"appendonly.aof"};
    std::string appendfsync{"everysec"};
    std::string replicaof_host;
    std::uint16_t replicaof_port{0};

    [[nodiscard]] bool is_replica() const noexcept {
        return !replicaof_host.empty();
    }

    static ServerConfig from_args(int argc, char** argv);
};

}  // namespace redis
