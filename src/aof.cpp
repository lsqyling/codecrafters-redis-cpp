#include "aof.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace redis {

namespace {

std::string read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    std::ostringstream contents;
    contents << input.rdbuf();
    return contents.str();
}

}  // namespace

void AofWriter::initialize() {
    enabled_ = config_.appendonly;
    if (!enabled_) {
        return;
    }

    std::error_code error;
    aof_dir_ = (std::filesystem::path(config_.dir) / config_.appenddirname).string();
    std::filesystem::create_directories(aof_dir_, error);

    manifest_path_ =
        (std::filesystem::path(aof_dir_) /
         (config_.appendfilename + ".manifest"))
            .string();

    std::string incremental_name = config_.appendfilename + ".1.incr.aof";
    if (std::filesystem::exists(manifest_path_, error)) {
        std::ifstream manifest(manifest_path_);
        std::string line;
        while (std::getline(manifest, line)) {
            std::istringstream tokens(line);
            std::string keyword;
            std::string name;
            tokens >> keyword >> name;
            if (keyword == "file" && !name.empty()) {
                incremental_name = name;
                break;
            }
        }
    } else {
        std::ofstream manifest(manifest_path_, std::ios::trunc);
        manifest << "file " << incremental_name << " seq 1 type i\n";
        manifest.flush();
    }

    aof_path_ =
        (std::filesystem::path(aof_dir_) / incremental_name).string();
    if (!std::filesystem::exists(aof_path_, error)) {
        std::ofstream create(aof_path_, std::ios::binary | std::ios::app);
    }
}

std::string AofWriter::read_commands() const {
    if (!enabled_ || aof_path_.empty()) {
        return {};
    }
    return read_file(aof_path_);
}

void AofWriter::open_for_append() {
    if (!enabled_) {
        return;
    }
    stream_.open(aof_path_, std::ios::binary | std::ios::app);
}

void AofWriter::append(std::string_view bytes) {
    if (!enabled_ || !stream_.is_open() || bytes.empty()) {
        return;
    }
    stream_.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    stream_.flush();
}

}  // namespace redis
