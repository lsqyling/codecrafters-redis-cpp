#include "rdb.hpp"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

namespace redis {

namespace {

class RdbReader {
public:
    explicit RdbReader(std::string data) : data_(std::move(data)) {}

    std::expected<void, std::string> load(DataStore& store) {
        if (data_.size() < 9 || data_.compare(0, 5, "REDIS") != 0) {
            return std::unexpected("invalid RDB header");
        }
        pos_ = 9;

        bool has_expiry = false;
        std::uint64_t expiry_ms = 0;
        while (pos_ < data_.size()) {
            const auto opcode = read_u8();
            if (!opcode) {
                return std::unexpected(opcode.error());
            }
            switch (*opcode) {
                case 0xFF:  // EOF
                    return {};
                case 0xFA: {  // AUX
                    auto key = read_string();
                    auto value = read_string();
                    if (!key) return std::unexpected(key.error());
                    if (!value) return std::unexpected(value.error());
                    break;
                }
                case 0xFE: {  // SELECTDB
                    bool encoded = false;
                    auto db = read_length(encoded);
                    if (!db) return std::unexpected(db.error());
                    break;
                }
                case 0xFB: {  // RESIZEDB
                    bool encoded = false;
                    auto keys = read_length(encoded);
                    auto expires = read_length(encoded);
                    if (!keys) return std::unexpected(keys.error());
                    if (!expires) return std::unexpected(expires.error());
                    break;
                }
                case 0xFC: {  // EXPIRETIME_MS
                    if (data_.size() - pos_ < 8) {
                        return std::unexpected("truncated RDB expiry");
                    }
                    expiry_ms = read_u64_le();
                    has_expiry = true;
                    break;
                }
                case 0xFD: {  // EXPIRETIME (seconds)
                    if (data_.size() - pos_ < 4) {
                        return std::unexpected("truncated RDB expiry");
                    }
                    expiry_ms = read_u32_le() * 1000ULL;
                    has_expiry = true;
                    break;
                }
                case 0x00: {  // string key/value
                    auto key = read_string();
                    auto value = read_string();
                    if (!key) return std::unexpected(key.error());
                    if (!value) return std::unexpected(value.error());
                    if (has_expiry) {
                        const auto now = std::chrono::system_clock::now();
                        const auto expiry =
                            std::chrono::system_clock::time_point{
                                std::chrono::milliseconds{
                                    static_cast<std::int64_t>(expiry_ms)}};
                        if (expiry > now) {
                            store.set(
                                *key, *value,
                                std::chrono::duration_cast<
                                    std::chrono::steady_clock::duration>(
                                    expiry - now));
                        }
                    } else {
                        store.set(*key, *value);
                    }
                    has_expiry = false;
                    expiry_ms = 0;
                    break;
                }
                default:
                    return std::unexpected(
                        "unsupported RDB value type/opcode");
            }
        }
        return {};
    }

private:
    std::expected<std::uint8_t, std::string> read_u8() {
        if (pos_ >= data_.size()) {
            return std::unexpected("truncated RDB");
        }
        return static_cast<std::uint8_t>(data_[pos_++]);
    }

    std::uint32_t read_u32_le() noexcept {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(
            data_.data() + pos_);
        const std::uint32_t value =
            static_cast<std::uint32_t>(bytes[0]) |
            (static_cast<std::uint32_t>(bytes[1]) << 8U) |
            (static_cast<std::uint32_t>(bytes[2]) << 16U) |
            (static_cast<std::uint32_t>(bytes[3]) << 24U);
        pos_ += 4;
        return value;
    }

    std::uint64_t read_u64_le() noexcept {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(
            data_.data() + pos_);
        std::uint64_t value = 0;
        for (unsigned i = 0; i < 8U; ++i) {
            value |= static_cast<std::uint64_t>(bytes[i]) << (8U * i);
        }
        pos_ += 8;
        return value;
    }

    std::expected<std::uint64_t, std::string> read_length(bool& encoded) {
        auto first = read_u8();
        if (!first) {
            return std::unexpected(first.error());
        }
        const auto prefix = static_cast<std::uint8_t>(*first >> 6U);
        if (prefix == 0) {
            encoded = false;
            return static_cast<std::uint64_t>(*first & 0x3fU);
        }
        if (prefix == 1) {
            auto second = read_u8();
            if (!second) return std::unexpected(second.error());
            encoded = false;
            return (static_cast<std::uint64_t>(*first & 0x3fU) << 8U) |
                   *second;
        }
        if (prefix == 2) {
            if (data_.size() - pos_ < 4) {
                return std::unexpected("truncated RDB length");
            }
            encoded = false;
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(
                data_.data() + pos_);
            const std::uint64_t value =
                (static_cast<std::uint64_t>(bytes[0]) << 24U) |
                (static_cast<std::uint64_t>(bytes[1]) << 16U) |
                (static_cast<std::uint64_t>(bytes[2]) << 8U) |
                static_cast<std::uint64_t>(bytes[3]);
            pos_ += 4;
            return value;
        }
        encoded = true;
        return static_cast<std::uint64_t>(*first & 0x3fU);
    }

    std::expected<std::string, std::string> read_lzf(std::string_view input,
                                                     std::size_t length) {
        std::string output(length, '\0');
        std::size_t in = 0;
        std::size_t out = 0;
        while (in < input.size()) {
            unsigned ctrl = static_cast<unsigned char>(input[in++]);
            if (ctrl < (1U << 5U)) {
                ctrl++;
                if (out + ctrl > length) {
                    return std::unexpected("invalid LZF literal length");
                }
                if (in + ctrl > input.size()) {
                    return std::unexpected("truncated LZF literal");
                }
                std::memcpy(output.data() + out, input.data() + in, ctrl);
                in += ctrl;
                out += ctrl;
            } else {
                std::size_t len = ctrl >> 5U;
                if (in >= input.size()) {
                    return std::unexpected("truncated LZF back-reference");
                }
                const std::size_t offset =
                    ((static_cast<std::size_t>(ctrl & 0x1fU)) << 8U) + 1U;
                if (len == 7U) {
                    len += static_cast<unsigned char>(input[in++]);
                    if (in >= input.size()) {
                        return std::unexpected("truncated LZF back-reference");
                    }
                }
                const std::size_t reference_offset =
                    offset + static_cast<unsigned char>(input[in++]);
                if (reference_offset > out) {
                    return std::unexpected("invalid LZF back-reference");
                }
                len += 2U;
                if (out + len > length) {
                    return std::unexpected("invalid LZF output length");
                }
                for (std::size_t i = 0; i < len; ++i) {
                    output[out] = output[out - reference_offset];
                    ++out;
                }
            }
        }
        if (out != length) {
            return std::unexpected("LZF output length mismatch");
        }
        return output;
    }

    std::expected<std::string, std::string> read_string() {
        bool encoded = false;
        auto length = read_length(encoded);
        if (!length) {
            return std::unexpected(length.error());
        }
        if (!encoded) {
            if (*length > data_.size() - pos_) {
                return std::unexpected("truncated RDB string");
            }
            std::string result(data_.data() + pos_,
                               static_cast<std::size_t>(*length));
            pos_ += static_cast<std::size_t>(*length);
            return result;
        }

        switch (*length) {
            case 0: {  // int8
                auto value = read_u8();
                if (!value) return std::unexpected(value.error());
                return std::to_string(static_cast<std::int8_t>(*value));
            }
            case 1: {  // int16
                if (data_.size() - pos_ < 2) {
                    return std::unexpected("truncated RDB int16");
                }
                const auto* bytes = reinterpret_cast<const std::uint8_t*>(
                    data_.data() + pos_);
                const std::uint16_t raw =
                    static_cast<std::uint16_t>(bytes[0]) |
                    (static_cast<std::uint16_t>(bytes[1]) << 8U);
                pos_ += 2;
                return std::to_string(static_cast<std::int16_t>(raw));
            }
            case 2: {  // int32
                if (data_.size() - pos_ < 4) {
                    return std::unexpected("truncated RDB int32");
                }
                return std::to_string(static_cast<std::int32_t>(read_u32_le()));
            }
            case 3: {  // LZF
                bool plain = false;
                auto compressed_length = read_length(plain);
                if (!compressed_length) {
                    return std::unexpected(compressed_length.error());
                }
                auto plain_length = read_length(plain);
                if (!plain_length) {
                    return std::unexpected(plain_length.error());
                }
                if (plain || *compressed_length > data_.size() - pos_) {
                    return std::unexpected("invalid RDB LZF lengths");
                }
                std::string_view compressed(data_.data() + pos_,
                                            static_cast<std::size_t>(
                                                *compressed_length));
                pos_ += static_cast<std::size_t>(*compressed_length);
                return read_lzf(compressed,
                                static_cast<std::size_t>(*plain_length));
            }
            default:
                return std::unexpected("unknown RDB string encoding");
        }
    }

    std::string data_;
    std::size_t pos_{0};
};

}  // namespace

std::expected<void, std::string> load_rdb_file(DataStore& store,
                                               const std::string& path) {
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        return {};
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return std::unexpected("unable to open RDB file");
    }
    std::string data((std::istreambuf_iterator<char>(input)),
                     std::istreambuf_iterator<char>());
    if (data.empty()) {
        return {};
    }
    RdbReader reader(std::move(data));
    return reader.load(store);
}

}  // namespace redis
