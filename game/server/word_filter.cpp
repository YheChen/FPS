#include "game/server/moderation.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <istream>
#include <string>
#include <string_view>
#include <system_error>

#include "engine/core/log.h"
#include "game/shared/protocol.h"

namespace game {
namespace {

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos)
        return {};
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

// Byte-for-byte folding keeps every matching span at the same position in
// the original text. Punctuation, spacing and unlisted words stay intact.
constexpr std::string_view kWordChars = "abcdefghijklmnopqrstuvwxyz0123456789";

std::string ascii_lower(std::string_view text) {
    std::string result{text};
    for (auto& c : result) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return result;
}

std::string fold(std::string_view text) {
    auto result = ascii_lower(text);
    for (auto& c : result) {
        if (c == '0')
            c = 'o';
        else if (c == '1')
            c = 'i';
        else if (c == '3')
            c = 'e';
        else if (c == '@')
            c = 'a';
        else if (c == '$')
            c = 's';
    }
    return result;
}

// Display names are compared as a unit. Keep chat's byte offsets intact by
// applying the extra substitutions and removing separators only here.
std::string name_key(std::string_view text) {
    auto key = fold(text);
    for (auto& c : key) {
        if (c == '4')
            c = 'a';
        else if (c == '5')
            c = 's';
        else if (c == '6' || c == '9')
            c = 'g';
        else if (c == '7')
            c = 't';
        else if (c == '8')
            c = 'b';
        else if (c == '!' || c == '|')
            c = 'i';
    }
    std::erase_if(key, [](char c) { return kWordChars.find(c) == std::string_view::npos; });
    return key;
}

bool contains_name_word(std::string_view key, std::string_view word) {
    // Short entries like "bad" must not hide "badge". For longer entries
    // allow extra repeats but require every original letter, including doubles.
    if (word.size() < 4)
        return key == word;
    while (key.size() >= word.size()) {
        std::size_t matched = 0;
        for (const char c : key) {
            if (c == word[matched]) {
                if (++matched == word.size())
                    return true;
            } else if (matched == 0 || c != word[matched - 1]) {
                break;
            }
        }
        key.remove_prefix(1);
    }
    return false;
}

}  // namespace

WordFilter::WordFilter(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) {
        eng::log::warn("Cannot open word list '{}'", path.string());
        return;
    }
    read_words(file, &path);
}

bool WordFilter::read_words(std::istream& file, const std::filesystem::path* source) {
    bool valid = file.good();
    std::string line;
    while (std::getline(file, line)) {
        if (line.ends_with('\r'))
            line.pop_back();
        const auto word = fold(trim(line));
        if (word.empty() || word.starts_with('#'))
            continue;
        if (word.find_first_not_of(kWordChars) != std::string::npos) {
            valid = false;
            if (source)
                eng::log::warn("Expected a single word per line in '{}'", source->string());
            continue;
        }
        words_.insert(word);
        if (word.size() <= kMaxNameLength)
            name_words_.insert(name_key(word));
    }
    return valid && !file.bad();
}

bool WordFilter::matches(std::string_view text) const {
    return mask(text) != text;
}

bool WordFilter::blocked_name(std::string_view name) const {
    if (matches(name))
        return true;
    const auto blocked = [&](std::string_view candidate) {
        const auto key = name_key(candidate);
        const std::string reversed(key.rbegin(), key.rend());
        return std::any_of(name_words_.begin(), name_words_.end(), [&](const auto& word) {
            return contains_name_word(key, word) || contains_name_word(reversed, word);
        });
    };
    if (blocked(name))
        return true;
    // Symbols such as '!' can be separators as well as replacement letters.
    constexpr std::string_view symbols = "!|@$";
    if (name.find_first_of(symbols) == std::string_view::npos)
        return false;
    std::string plain{name};
    std::erase_if(plain, [&](char c) { return symbols.find(c) != std::string_view::npos; });
    return blocked(plain);
}

bool WordFilter::rankable_name(std::string_view name) const {
    if (name.size() > kMaxNameLength)
        return false;
    name = trim(name);
    if (name.empty() || sanitize_chat(name) != name)
        return false;
    // A pasted non-breaking or zero-width space shouldn't turn the lobby's
    // default into a distinct public name. Keep the displayed spelling intact.
    auto label = ascii_lower(name);
    const auto substitute = [&](std::string_view marker, std::string_view replacement) {
        for (auto pos = label.find(marker); pos != std::string::npos; pos = label.find(marker))
            label.replace(pos, marker.size(), replacement);
    };
    substitute("\xC2\xA0", " ");     // Non-breaking space
    substitute("\xE2\x80\x8B", "");  // Zero-width space
    substitute("\xEF\xBB\xBF", "");  // Byte order mark
    const auto lower = trim(label);
    // Reserve the exact name used by both the health and browser probes.
    // This also excludes their old name-only rows on servers with saved stats.
    if (lower.empty() || lower == "player" || lower == "spectator" || lower == "smoketest")
        return false;
    // Browsers collapse repeated spaces in the generated "Player N" label.
    constexpr std::string_view prefix = "player ";
    if (lower.starts_with(prefix)) {
        const auto suffix = trim(lower.substr(prefix.size()));
        unsigned slot = 0;
        const auto* end = suffix.data() + suffix.size();
        const auto parsed = std::from_chars(suffix.data(), end, slot);
        if (parsed.ec == std::errc{} && parsed.ptr == end && slot < kMaxPlayers &&
            (suffix.size() == 1 || suffix.front() != '0'))
            return false;
    }
    return !blocked_name(name);
}

std::string WordFilter::mask(std::string_view text) const {
    std::string result{text};
    const auto lower = fold(text);
    auto start = lower.find_first_of(kWordChars);
    while (start != std::string::npos) {
        const auto end = std::min(lower.find_first_not_of(kWordChars, start), lower.size());
        if (words_.contains(lower.substr(start, end - start)))
            result.replace(start, end - start, end - start, '*');
        start = lower.find_first_of(kWordChars, end);
    }
    return result;
}

}  // namespace game
