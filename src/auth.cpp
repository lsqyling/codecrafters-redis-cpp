#include "auth.hpp"

#include "sha256.hpp"

namespace redis {

bool AuthState::authenticate(std::string_view username,
                             std::string_view password) const {
    if (username != "default") {
        return false;
    }
    if (default_user_.nopass) {
        return true;
    }
    const std::string hash = sha256_hex(password);
    for (const auto& candidate : default_user_.passwords) {
        if (candidate == hash) {
            return true;
        }
    }
    return false;
}

}  // namespace redis
