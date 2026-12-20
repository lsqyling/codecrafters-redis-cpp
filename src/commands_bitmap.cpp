#include <bit>
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "command_utils.hpp"
#include "resp.hpp"

namespace redis {

namespace {

bool bit_at(std::string_view value, std::uint64_t offset) noexcept {
    const auto byte_index = static_cast<std::size_t>(offset / 8U);
    if (byte_index >= value.size()) {
        return false;
    }
    const auto bit_index = static_cast<unsigned>(offset % 8U);
    return ((static_cast<unsigned char>(value[byte_index]) >>
             (7U - bit_index)) &
            1U) != 0U;
}

void set_bit(std::string& value, std::uint64_t offset, bool on) {
    const auto byte_index = static_cast<std::size_t>(offset / 8U);
    if (value.size() <= byte_index) {
        value.resize(byte_index + 1U, '\0');
    }
    const auto bit_index = static_cast<unsigned>(offset % 8U);
    auto byte = static_cast<unsigned char>(value[byte_index]);
    const auto mask = static_cast<unsigned char>(1U << (7U - bit_index));
    byte = on ? static_cast<unsigned char>(byte | mask)
              : static_cast<unsigned char>(byte & ~mask);
    value[byte_index] = static_cast<char>(byte);
}

CommandResult cmd_setbit(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 4) {
        return wrong_args("setbit");
    }
    const auto offset = resp::parse_int64(args[2]);
    const auto bit = resp::parse_int64(args[3]);
    if (!offset || *offset < 0) {
        return fail("ERR bit offset is not an integer or out of range");
    }
    if (!bit || (*bit != 0 && *bit != 1)) {
        return fail("ERR bit is not an integer or out of range");
    }
    auto string_result = context.server.store.get_or_create_string(args[1]);
    if (!string_result) {
        return fail(kWrongType);
    }
    std::string* value = *string_result;
    const auto position = static_cast<std::uint64_t>(*offset);
    const bool previous = bit_at(*value, position);
    set_bit(*value, position, *bit == 1);
    context.server.store.touch(args[1]);
    resp::append_integer(context.response, previous ? 1 : 0);
    return {};
}

CommandResult cmd_getbit(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 3) {
        return wrong_args("getbit");
    }
    const auto offset = resp::parse_int64(args[2]);
    if (!offset || *offset < 0) {
        return fail("ERR bit offset is not an integer or out of range");
    }
    auto string_result = context.server.store.get_string(args[1]);
    if (!string_result) {
        return fail(kWrongType);
    }
    const bool bit = *string_result != nullptr &&
                     bit_at(**string_result,
                            static_cast<std::uint64_t>(*offset));
    resp::append_integer(context.response, bit ? 1 : 0);
    return {};
}

CommandResult cmd_strlen(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2) {
        return wrong_args("strlen");
    }
    auto string_result = context.server.store.get_string(args[1]);
    if (!string_result) {
        return fail(kWrongType);
    }
    resp::append_integer(
        context.response,
        *string_result == nullptr
            ? 0
            : static_cast<std::int64_t>((*string_result)->size()));
    return {};
}

CommandResult cmd_bitcount(CommandContext& context, const CommandArgs& args) {
    if (args.size() != 2 && args.size() != 4) {
        return wrong_args("bitcount");
    }
    auto string_result = context.server.store.get_string(args[1]);
    if (!string_result) {
        return fail(kWrongType);
    }
    const std::string* value = *string_result;
    if (value == nullptr || value->empty()) {
        resp::append_integer(context.response, 0);
        return {};
    }

    std::int64_t start = 0;
    std::int64_t end = static_cast<std::int64_t>(value->size()) - 1;
    if (args.size() == 4) {
        const auto parsed_start = resp::parse_int64(args[2]);
        const auto parsed_end = resp::parse_int64(args[3]);
        if (!parsed_start || !parsed_end) {
            return fail(kErrNotInteger);
        }
        start = *parsed_start;
        end = *parsed_end;
        const auto length = static_cast<std::int64_t>(value->size());
        if (start < 0) start += length;
        if (end < 0) end += length;
        if (start < 0) start = 0;
        if (end < 0 || start > end || start >= length) {
            resp::append_integer(context.response, 0);
            return {};
        }
        if (end >= length) {
            end = length - 1;
        }
    }

    std::int64_t bits = 0;
    for (std::int64_t i = start; i <= end; ++i) {
        bits += std::popcount(
            static_cast<unsigned char>((*value)[static_cast<std::size_t>(i)]));
    }
    resp::append_integer(context.response, bits);
    return {};
}

CommandResult cmd_bitop(CommandContext& context, const CommandArgs& args) {
    if (args.size() < 4) {
        return wrong_args("bitop");
    }
    const std::string_view operation = args[1];
    const bool is_not = ascii_iequals(operation, "NOT");
    const bool is_and = ascii_iequals(operation, "AND");
    const bool is_or = ascii_iequals(operation, "OR");
    const bool is_xor = ascii_iequals(operation, "XOR");
    if (!is_not && !is_and && !is_or && !is_xor) {
        return fail("ERR syntax error");
    }
    if (is_not && args.size() != 4) {
        return fail("ERR syntax error");
    }

    std::vector<const std::string*> sources;
    sources.reserve(args.size() - 3);
    std::size_t max_length = 0;
    for (std::size_t i = 3; i < args.size(); ++i) {
        auto string_result = context.server.store.get_string(args[i]);
        if (!string_result) {
            return fail(kWrongType);
        }
        sources.push_back(*string_result);
        if (*string_result != nullptr) {
            max_length =
                std::max(max_length, (*string_result)->size());
        }
    }

    std::string result(max_length, '\0');
    for (std::size_t i = 0; i < max_length; ++i) {
        unsigned char value = is_and ? 0xffU : 0x00U;
        for (const auto* source : sources) {
            const auto byte =
                source != nullptr && i < source->size()
                    ? static_cast<unsigned char>((*source)[i])
                    : 0U;
            if (is_and) {
                value = static_cast<unsigned char>(value & byte);
            } else if (is_or) {
                value = static_cast<unsigned char>(value | byte);
            } else if (is_xor) {
                value = static_cast<unsigned char>(value ^ byte);
            } else {
                value = static_cast<unsigned char>(~byte);
            }
        }
        result[i] = static_cast<char>(value);
    }

    if (result.empty()) {
        context.server.store.erase(args[2]);
        context.server.store.touch(args[2]);
    } else {
        context.server.store.set(args[2], result);
    }
    resp::append_integer(context.response,
                         static_cast<std::int64_t>(result.size()));
    return {};
}

}  // namespace

void register_bitmap_commands(CommandMap& commands) {
    commands.emplace("SETBIT", CommandSpec{"SETBIT", cmd_setbit, nullptr, true});
    commands.emplace("GETBIT", CommandSpec{"GETBIT", cmd_getbit, nullptr, false});
    commands.emplace("STRLEN", CommandSpec{"STRLEN", cmd_strlen, nullptr, false});
    commands.emplace("BITCOUNT",
                     CommandSpec{"BITCOUNT", cmd_bitcount, nullptr, false});
    commands.emplace("BITOP", CommandSpec{"BITOP", cmd_bitop, nullptr, true});
}

}  // namespace redis
