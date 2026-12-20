#include "config.hpp"

#include <charconv>
#include <filesystem>
#include <string_view>
#include <system_error>

namespace redis {

namespace {

std::uint16_t parse_port(std::string_view text) noexcept {
    std::uint16_t value = 0;
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return 0;
    }
    return value;
}

}  // namespace

ServerConfig ServerConfig::from_args(int argc, char** argv) {
    ServerConfig config;
    config.dir = std::filesystem::current_path().string();

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        auto take_value = [&]() -> std::string_view {
            if (i + 1 >= argc) {
                return {};
            }
            return argv[++i];
        };

        if (arg == "--port") {
            const auto value = take_value();
            if (const auto port = parse_port(value); port != 0) {
                config.port = port;
            }
        } else if (arg == "--dir") {
            config.dir = std::string{take_value()};
        } else if (arg == "--dbfilename") {
            config.dbfilename = std::string{take_value()};
        } else if (arg == "--appendonly") {
            config.appendonly = take_value() == "yes";
        } else if (arg == "--appenddirname") {
            config.appenddirname = std::string{take_value()};
        } else if (arg == "--appendfilename") {
            config.appendfilename = std::string{take_value()};
        } else if (arg == "--appendfsync") {
            config.appendfsync = std::string{take_value()};
        } else if (arg == "--replicaof") {
            const std::string_view value = take_value();
            const auto space = value.find(' ');
            if (space != std::string_view::npos) {
                // CodeCrafters passes the host and port as one argv token:
                // --replicaof "localhost 6379".
                config.replicaof_host = std::string{value.substr(0, space)};
                config.replicaof_port = parse_port(value.substr(space + 1));
            } else if (i + 1 < argc) {
                config.replicaof_host = std::string{value};
                config.replicaof_port = parse_port(argv[++i]);
            } else {
                config.replicaof_host = std::string{value};
            }
        }
    }
    return config;
}

}  // namespace redis
