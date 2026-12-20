#include <string>
#include <string_view>

#include "command_utils.hpp"
#include "resp.hpp"
#include "sha256.hpp"

namespace redis {

namespace {

CommandResult cmd_auth(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2 && args.size() != 3) {
        return wrong_args("auth");
    }
    const std::string_view username =
        args.size() == 3 ? args[1] : std::string_view{"default"};
    const std::string_view password = args.back();
    if (!context.server.auth.authenticate(username, password)) {
        return fail(
            "WRONGPASS invalid username-password pair or user is disabled.");
    }
    context.connection->authenticated = true;
    resp::append_simple_string(context.response, "OK");
    return {};
}

CommandResult cmd_acl(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 2) {
        return wrong_args("acl");
    }
    const std::string_view subcommand = args[1];
    if (ascii_iequals(subcommand, "WHOAMI")) {
        if (args.size() != 2) {
            return wrong_args("acl|whoami");
        }
        resp::append_bulk_string(context.response, "default");
        return {};
    }

    if (ascii_iequals(subcommand, "GETUSER")) {
        if (args.size() != 3) {
            return wrong_args("acl|getuser");
        }
        if (!ascii_iequals(args[2], "default")) {
            resp::append_null_array(context.response);
            return {};
        }
        const auto& user = context.server.auth.default_user();
        resp::append_array_header(context.response, 12);
        resp::append_bulk_string(context.response, "flags");
        if (user.nopass) {
            resp::append_array_header(context.response, 3);
            resp::append_bulk_string(context.response, "on");
            resp::append_bulk_string(context.response, "nopass");
            resp::append_bulk_string(context.response, "sanitize-payload");
        } else {
            resp::append_array_header(context.response, 2);
            resp::append_bulk_string(context.response, "on");
            resp::append_bulk_string(context.response, "sanitize-payload");
        }
        resp::append_bulk_string(context.response, "passwords");
        resp::append_array_header(context.response, user.passwords.size());
        for (const auto& hash : user.passwords) {
            resp::append_bulk_string(context.response, hash);
        }
        resp::append_bulk_string(context.response, "commands");
        resp::append_bulk_string(context.response, "+@all");
        resp::append_bulk_string(context.response, "keys");
        resp::append_bulk_string(context.response, "~*");
        resp::append_bulk_string(context.response, "channels");
        resp::append_bulk_string(context.response, "&*");
        resp::append_bulk_string(context.response, "selectors");
        resp::append_array_header(context.response, 0);
        return {};
    }

    if (ascii_iequals(subcommand, "SETUSER")) {
        if (args.size() < 4) {
            return wrong_args("acl|setuser");
        }
        if (!ascii_iequals(args[2], "default")) {
            return fail("ERR only the default user is supported");
        }
        auto& user = context.server.auth.default_user();
        for (std::size_t i = 3; i < args.size(); ++i) {
            const std::string_view rule = args[i];
            if (!rule.empty() && rule.front() == '>') {
                user.passwords.push_back(sha256_hex(rule.substr(1)));
                user.nopass = false;
            } else if (ascii_iequals(rule, "nopass")) {
                user.nopass = true;
            } else if (ascii_iequals(rule, "resetpass")) {
                user.passwords.clear();
                user.nopass = true;
            } else {
                return fail("ERR unsupported ACL rule");
            }
        }
        resp::append_simple_string(context.response, "OK");
        return {};
    }

    return fail("ERR unknown subcommand");
}

}  // namespace

void register_auth_commands(CommandMap& commands) {
    commands.emplace("AUTH", CommandSpec{"AUTH", cmd_auth, nullptr, false});
    commands.emplace("ACL", CommandSpec{"ACL", cmd_acl, nullptr, false});
}

}  // namespace redis
