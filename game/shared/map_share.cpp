#include "game/shared/map_share.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace game {
namespace {
constexpr std::string_view alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64(std::string_view bytes) {
    std::string out;
    unsigned bits = 0;
    unsigned count = 0;
    for (char c : bytes) {
        bits = (bits << 8) | static_cast<unsigned char>(c);
        count += 8;
        while (count >= 6) {
            count -= 6;
            out += alphabet[(bits >> count) & 63u];
        }
    }
    if (count)
        out += alphabet[(bits << (6 - count)) & 63u];
    while (out.size() % 4)
        out += '=';
    return out;
}

std::optional<std::string> unbase64(std::string_view code) {
    if (code.empty() || code.size() > kMaxMapCodeBytes || code.size() % 4 != 0)
        return std::nullopt;
    if (code.ends_with('='))
        code.remove_suffix(code.ends_with("==") ? 2u : 1u);
    std::string bytes;
    unsigned bits = 0;
    unsigned count = 0;
    for (char c : code) {
        const auto digit = alphabet.find(c);
        if (digit == std::string_view::npos)
            return std::nullopt;
        bits = (bits << 6) | static_cast<unsigned>(digit);
        count += 6;
        if (count >= 8) {
            count -= 8;
            bytes += static_cast<char>((bits >> count) & 255u);
        }
    }
    if ((bits & ((1u << count) - 1u)) != 0)
        return std::nullopt;
    return bytes;
}

// FNV-1a catches copy errors, including a code truncated on a token boundary.
std::string header(std::string_view json) {
    std::uint32_t checksum = 2166136261u;
    for (char c : json)
        checksum = (checksum ^ static_cast<unsigned char>(c)) * 16777619u;
    std::string prefix = "M1";
    for (int i = 0; i < 4; ++i) {
        prefix += static_cast<char>(checksum & 255u);
        checksum >>= 8;
    }
    return prefix;
}

}  // namespace

// LZSS. A clear top bit starts a literal run (1..128 bytes). A set top
// bit encodes a match in two bytes: four length bits and eleven distance
// bits. Probe just the last occurrence of a triple to bound encoding work.
std::optional<std::string> encode_map_code(std::string_view json) {
    if (json.empty() || json.size() > kBoxMapBytes)
        return std::nullopt;
    auto bytes = header(json);
    std::array<std::size_t, 4096> last{};
    std::size_t literals = 0;
    for (std::size_t i = 0; i < json.size();) {
        if (i + 3 <= json.size()) {
            unsigned key = 0;
            for (char c : json.substr(i, 3))
                key = key * 31u + static_cast<unsigned char>(c);
            auto& slot = last[key % last.size()];
            const auto distance = i + 1 - slot;
            slot = i + 1;
            if (distance <= i && distance <= 2048) {
                std::size_t n = 0;
                while (n < 18 && i + n < json.size() && json[i + n] == json[i - distance + n])
                    ++n;
                if (n >= 3) {
                    bytes += static_cast<char>(128u | ((n - 3) << 3) | ((distance - 1) >> 8));
                    bytes += static_cast<char>((distance - 1) & 255u);
                    i += n;
                    literals = 0;
                    continue;
                }
            }
        }
        if (literals == 0)
            bytes += '\0';
        bytes[bytes.size() - literals - 1] = static_cast<char>(literals);
        bytes += json[i++];
        literals = (literals + 1) % 128;
    }
    return base64(bytes);
}

std::optional<std::string> decode_map_code(std::string_view code) {
    const auto bytes = unbase64(code);
    if (!bytes || bytes->size() <= 6 || !bytes->starts_with("M1"))
        return std::nullopt;
    std::string out;
    for (std::size_t i = 6; i < bytes->size();) {
        const auto token = static_cast<unsigned char>((*bytes)[i++]);
        if (token < 128) {
            const std::size_t length = token + 1u;
            if (i + length > bytes->size() || out.size() + length > kBoxMapBytes)
                return std::nullopt;
            out.append(*bytes, i, length);
            i += length;
        } else {
            if (i == bytes->size())
                return std::nullopt;
            const std::size_t distance =
                (token & 7u) * 256u + static_cast<unsigned char>((*bytes)[i++]) + 1u;
            const std::size_t length = ((token & 127u) >> 3) + 3u;
            if (distance > out.size() || out.size() + length > kBoxMapBytes)
                return std::nullopt;
            // Overlapping copies are intentional (e.g. repeated characters).
            for (std::size_t j = 0; j < length; ++j)
                out += out[out.size() - distance];
        }
    }
    if (!bytes->starts_with(header(out)))
        return std::nullopt;
    return out;
}
}  // namespace game
