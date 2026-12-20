#pragma once

#include <fstream>
#include <string>
#include <string_view>

#include "config.hpp"

namespace redis {

// Append-only file writer. The on-disk layout matches Redis 7:
//   <dir>/<appenddirname>/<appendfilename>.manifest
//   <dir>/<appenddirname>/<appendfilename>.1.incr.aof
// The manifest is authoritative for the incremental filename when replaying.
class AofWriter {
public:
    explicit AofWriter(const ServerConfig& config) : config_(config) {}

    void initialize();
    [[nodiscard]] std::string read_commands() const;
    void open_for_append();
    void append(std::string_view bytes);

    [[nodiscard]] bool enabled() const noexcept { return enabled_; }

private:
    const ServerConfig& config_;
    bool enabled_{false};
    std::string aof_dir_;
    std::string manifest_path_;
    std::string aof_path_;
    std::ofstream stream_;
};

}  // namespace redis
