#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace redis {

struct AclUser {
    bool enabled{true};
    bool nopass{true};
    std::vector<std::string> passwords;  // SHA-256 hex digests
};

class AuthState {
public:
    const AclUser& default_user() const noexcept { return default_user_; }
    AclUser& default_user() noexcept { return default_user_; }

    [[nodiscard]] bool default_nopass() const noexcept {
        return default_user_.nopass;
    }

    bool authenticate(std::string_view username,
                      std::string_view password) const;

private:
    AclUser default_user_;
};

}  // namespace redis
