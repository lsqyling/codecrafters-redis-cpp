#pragma once

#include <expected>
#include <string>

#include "store.hpp"

namespace redis {

// Loads string keys from an RDB file. A missing file is treated as an empty
// database. Malformed or unsupported data is reported as an error string.
std::expected<void, std::string> load_rdb_file(DataStore& store,
                                               const std::string& path);

}  // namespace redis
