#include "game/client/client_args.h"

#include <charconv>
#include <system_error>

#include "engine/core/log.h"
#include "game/client/mode_display.h"
#include "game/client/server_address.h"
#include "game/client/surf_practice.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/protocol.h"
#include "game/shared/zombies.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace game {

#if defined(__EMSCRIPTEN__)
namespace {
#if defined(FPS_WEB_SERVER_URL)
constexpr auto kWebServer = FPS_WEB_SERVER_URL;
#else
constexpr auto kWebServer = "ws://localhost:7778";
#endif
// A browser has no argv, so connection details come from the query string:
//   fps_client.html?connect=rtc://host:port&name=bob
// That doubles as a shareable join link for a deployed build, and it is the
// only way to drive the client without clicking through the menu -- which is
// what makes an automated browser test of the connection path possible.
// clang-format off
EM_JS(int, fps_read_query_param, (const char* key, char* out, int max), {
    var params = new URLSearchParams(window.location.search);
    var value = params.get(UTF8ToString(key));
    if (value === null) return 0;
    // Do not truncate a malformed invite to a valid four-letter prefix.
    if (value.includes(String.fromCharCode(0)) || lengthBytesUTF8(value) >= max) value = "";
    stringToUTF8(value, out, max);
    return 1;
});
// WebSocket construction throws synchronously for a malformed URL.
// Reject it in the menu so the player can edit the address and retry.
EM_JS(int, fps_valid_address, (const char* address, int port), {
    const host = UTF8ToString(address);
    if (host.includes(' ') || host.includes('#')) return 0;
    try {
        const url = new URL(host.includes('://') ? host.replace(/^rtc/, 'ws') : 'ws://' + host + ':' + port);
        return (url.protocol === 'ws:' || url.protocol === 'wss:') && !url.username && !url.password;
    } catch (e) {
        return 0;
    }
});
// Links can point at arbitrary servers. Show the browser's parsed destination,
// not an inviter-controlled string, before sharing a bearer token.
EM_JS(int, fps_confirm_profile_server, (const char* address, int port), {
    const host = UTF8ToString(address);
    const url = new URL(host.includes('://') ? host.replace(/^rtc/, 'ws') : 'ws://' + host + ':' + port);
    return window.confirm('Join ' + url.origin + '?\n\nThis is a custom server. It will receive your private recovery code and can use your profile. Only continue if you trust it.') ? 1 : 0;
});
// An invitation shares the current web client, never the inviter's name,
// offline bot count or other URL parameters.
EM_JS(void, fps_invite_link, (const char* code, const char* server, char* out, int capacity), {
    const url = new URL(window.location.href);
    url.search = "";
    url.hash = "";
    url.searchParams.set('room', UTF8ToString(code));
    if (server) url.searchParams.set('connect', UTF8ToString(server));
    if (lengthBytesUTF8(url.href) < capacity) stringToUTF8(url.href, out, capacity);
});
// clang-format on

std::optional<std::string> query_param(const char* key) {
    constexpr int kMax = 256;
    std::string buffer(kMax, '\0');
    if (fps_read_query_param(key, buffer.data(), kMax) == 0) {
        return std::nullopt;
    }
    return std::string(buffer.c_str());
}
}  // namespace
#endif

std::string invite_link(const std::string& code, const std::string& address) {
#if defined(__EMSCRIPTEN__)
    char link[2048]{};
    fps_invite_link(code.c_str(), address == kWebServer ? nullptr : address.c_str(), link,
                    static_cast<int>(sizeof(link)));
    return link;
#else
    // A game endpoint does not identify the site hosting the browser client.
    // Self-hosted builds can provide their own web client URL.
    (void)address;
#if defined(FPS_CLIENT_URL)
    return std::string(FPS_CLIENT_URL) + "?room=" + code;
#else
    return "https://fps.yanzhenchen.ca/?room=" + code;
#endif
#endif
}

std::string lobby_address(const std::string& saved) {
#if defined(__EMSCRIPTEN__)
    if (!saved.contains("://"))
        return kWebServer;
    return saved;
#else
    return desktop_lobby_address(saved);
#endif
}

bool valid_server_address(const std::string& host, std::uint16_t port) {
#if defined(__EMSCRIPTEN__)
    return !host.empty() && fps_valid_address(host.c_str(), port);
#else
    return desktop_endpoint(host, port).has_value();
#endif
}

// CLI and lobby both accept host:port. URLs keep their own port.
std::string server_host(std::string_view address, std::uint16_t& port) {
#if defined(__EMSCRIPTEN__)
    const auto colon = address.find(':');
    if (colon != std::string_view::npos && colon == address.rfind(':') &&
        !address.contains("://")) {
        const auto tail = address.substr(colon + 1);
        std::uint16_t parsed = 0;
        const auto* end = tail.data() + tail.size();
        const auto result = std::from_chars(tail.data(), end, parsed);
        if (result.ec == std::errc{} && result.ptr == end && parsed != 0) {
            port = parsed;
            address = address.substr(0, colon);
        }
    }
    return std::string(address);
#else
    const auto endpoint = desktop_endpoint(address, port);
    if (!endpoint)
        return {};
    port = endpoint->port;
    return endpoint->host;
#endif
}

ClientArgs parse_client_args(int argc, char** argv) {
    ClientArgs args;
    bool explicit_map = false;
    const auto quality = [&](std::string_view value) {
        if (const auto preset = parse_quality(value))
            args.quality = *preset;
        else
            eng::log::warn("Choose off, low or high for graphics quality");
    };
    bool bot_setup = false;
    const auto bot_mode = [&](std::string_view value) {
        bot_setup = true;
        if (const auto mode = match_mode_from_name(value))
            args.bot_mode = *mode;
        else
            args.error = "Unknown bot match mode. Choose a mode in Play vs Bots.";
    };
    bool invalid_bots = false;
    const auto bot_count = [&](std::string_view value) {
        bot_setup = true;
        int count = 0;
        const auto result = std::from_chars(value.data(), value.data() + value.size(), count);
        invalid_bots = result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
                       count < 0 || count >= kMaxPlayers;
        if (!invalid_bots)
            args.bots = count;
    };
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        const auto next_value = [&]() -> std::optional<std::string_view> {
            if (i + 1 < argc) {
                return std::string_view{argv[++i]};
            }
            return std::nullopt;
        };
        if (arg == "--run-seconds") {
            if (const auto value = next_value()) {
                double seconds = 0.0;
                if (std::from_chars(value->data(), value->data() + value->size(), seconds).ec ==
                    std::errc{}) {
                    args.run_seconds = seconds;
                }
            }
        } else if (arg == "--surf") {
            args.surf = true;
        } else if (arg == "--editor") {
            args.editor = true;
        } else if (arg == "--bots") {
            bot_count(next_value().value_or(""));
        } else if (arg == "--mode") {
            bot_mode(next_value().value_or(""));
        } else if (arg == "--watch") {
            args.watch = next_value().value_or("");
        } else if (arg == "--room") {
            args.room = next_value().value_or("");
        } else if (arg == "--party") {
            args.party = true;
        } else if (arg == "--create-private") {
            args.create_private = true;
        } else if (arg == "--connect") {
            if (const auto value = next_value()) {
                args.connect_host = server_host(*value, args.port);
            }
#if !defined(__EMSCRIPTEN__)
            if (!args.connect_host || args.connect_host->empty())
                args.error = "Use --connect wss://server or a LAN host:port.";
#endif
        } else if (arg == "--port") {
#if defined(__EMSCRIPTEN__)
            if (const auto value = next_value()) {
                std::uint16_t port = 0;
                if (std::from_chars(value->data(), value->data() + value->size(), port).ec ==
                    std::errc{}) {
                    args.port = port;
                }
            }
#else
            if (const auto port = server_port(next_value().value_or("")))
                args.port = *port;
            else
                args.error = "Choose a LAN port between 1 and 65535.";
#endif
        } else if (arg == "--name") {
            if (const auto value = next_value()) {
                args.name = std::string(*value);
            }
        } else if (arg == "--map") {
            if (const auto value = next_value()) {
                args.map = std::string(*value);
                explicit_map = true;
            }
        } else if (arg == "--no-vsync") {
            args.vsync = false;
        } else if (arg == "--quality") {
            quality(next_value().value_or(""));
        } else if (arg == "--tutorial-capture") {
            if (const auto value = next_value())
                args.tutorial_capture = std::string(*value);
        } else if (arg == "--screenshot-at") {
            if (const auto value = next_value()) {
                double seconds = 0.0;
                if (std::from_chars(value->data(), value->data() + value->size(), seconds).ec ==
                        std::errc{} &&
                    seconds >= 0.0) {
                    args.screenshot_at = seconds;
                } else {
                    eng::log::warn("--screenshot-at '{}' is not a non-negative number", *value);
                }
            }
        } else if (arg == "--screenshot-burst") {
            args.screenshot_burst = std::string(next_value().value_or(""));
        } else if (arg == "--frame-study") {
            const auto variant = next_value().value_or("");
            args.study_before = variant == "before";
            args.frame_study = args.study_before || variant == "after";
            if (!args.frame_study)
                args.error = "Choose before or after for the frame study.";
        } else if (arg == "--horde-benchmark") {
            const auto path = next_value();
            args.zombie_baseline = path == "baseline";
            args.horde_benchmark = args.zombie_baseline || path == "instanced";
            if (!args.horde_benchmark)
                args.error = "Choose baseline or instanced for the horde benchmark.";
        } else if (arg == "--auto-door") {
            args.auto_door = true;
        } else if (arg == "--preview-doors" || arg == "--preview-tick") {
            const auto value = next_value();
            std::uint32_t number{};
            if (value && !value->empty()) {
                const auto end = value->data() + value->size();
                const auto parsed = std::from_chars(value->data(), end, number);
                if (parsed.ec == std::errc{} && parsed.ptr == end) {
                    (arg == "--preview-doors" ? args.preview_doors : args.preview_tick) = number;
                    continue;
                }
            }
            args.error = "Door mask and map tick must be unsigned integers.";
        } else if (arg == "--screenshot-phone") {
            args.screenshot_phone = true;
        } else if (arg == "--screenshot-minimap") {
            args.screenshot_minimap = true;
        } else if (arg == "--minimap-trace") {
            args.minimap_trace = true;
        } else if (arg == "--screenshot-players") {
            args.screenshot_players = std::string(next_value().value_or(""));
        } else if (arg == "--screenshot-zombie") {
            args.screenshot_zombie = std::string(next_value().value_or(""));
        } else if (arg == "--screenshot-marker") {
            args.screenshot_marker = std::string(next_value().value_or(""));
        } else if (arg == "--screenshot") {
            if (const auto value = next_value()) {
                args.screenshot = std::string(*value);
            }
        } else if (arg == "--replay") {
            if (const auto value = next_value()) {
                args.replay_path = std::string(*value);
            }
        } else if (arg == "--tactical") {
            args.tactical = true;
        } else if (arg == "--grenade") {
            if (const auto value = next_value()) {
                double seconds = 0.0;
                if (std::from_chars(value->data(), value->data() + value->size(), seconds).ec ==
                        std::errc{} &&
                    seconds >= 0.0) {
                    args.grenade_cook = seconds;
                }
            }
        } else if (arg == "--auto-fire") {
            args.auto_fire = true;
        } else if (arg == "--auto-ping") {
            args.auto_ping = true;
        } else if (arg == "--results-capture") {
            args.results_capture = true;
        } else if (arg == "--scoreboard") {
            args.scoreboard = true;
        } else if (arg == "--aim") {
            args.aim = true;
        } else if (arg == "--auto-walk") {
            args.auto_walk = true;
        } else if (arg == "--optic" || arg == "--suppressor" || arg == "--foregrip" ||
                   arg == "--extended") {
            if (!args.parts)
                args.parts.emplace();
            if (arg == "--optic") {
                const auto value = next_value().value_or("");
                if (value == "dot")
                    args.parts->optic = Attachment::RedDot;
                else if (value == "2x")
                    args.parts->optic = Attachment::Scope2x;
                else if (value == "4x")
                    args.parts->optic = Attachment::Scope4x;
                else
                    args.error = "Choose --optic dot, 2x or 4x.";
            } else if (arg == "--suppressor") {
                args.parts->muzzle = Attachment::Suppressor;
            } else if (arg == "--foregrip") {
                args.parts->grip = Attachment::Foregrip;
            } else {
                args.parts->magazine = Attachment::Extended;
            }
        } else if (arg == "--weapon") {
            if (const auto value = next_value()) {
                std::uint8_t slot = 0;
                if (std::from_chars(value->data(), value->data() + value->size(), slot).ec ==
                        std::errc{} &&
                    slot >= 1) {
                    args.weapon = static_cast<std::uint8_t>(slot - 1);
                }
            }
        } else if (arg == "--audio-trace") {
            args.audio_trace = true;
        } else if (arg == "--sound-cues") {
            args.sound_cues = true;
        } else if (arg == "--fixed-yaw") {
            if (const auto value = next_value()) {
                float yaw = 0.0f;
                if (std::from_chars(value->data(), value->data() + value->size(), yaw).ec ==
                    std::errc{}) {
                    args.fixed_yaw = yaw;
                }
            }
        } else if (arg == "--fixed-pitch") {
            if (const auto value = next_value()) {
                float pitch = 0.0f;
                if (std::from_chars(value->data(), value->data() + value->size(), pitch).ec ==
                    std::errc{}) {
                    args.fixed_pitch = pitch;
                }
            }
        } else if (arg == "--fake-latency") {
            if (const auto value = next_value()) {
                std::from_chars(value->data(), value->data() + value->size(),
                                args.net_sim.latency_ms);
            }
        } else if (arg == "--fake-jitter") {
            if (const auto value = next_value()) {
                std::from_chars(value->data(), value->data() + value->size(),
                                args.net_sim.jitter_ms);
            }
        } else if (arg == "--fake-loss") {
            if (const auto value = next_value()) {
                std::from_chars(value->data(), value->data() + value->size(),
                                args.net_sim.loss_percent);
            }
        } else {
            eng::log::warn("Unknown argument '{}'", arg);
        }
    }
#if defined(__EMSCRIPTEN__)
    if (const auto preset = query_param("quality"))
        quality(*preset);
    if (const auto surf = query_param("surf")) {
        const auto id = *surf == "1" ? kSurfCourses.front().id : *surf;
        for (const auto& course : kSurfCourses) {
            if (id == course.id) {
                args.surf = true;
                args.map = course.path;
                explicit_map = true;
                break;
            }
        }
        if (!args.surf)
            args.error = "Unknown Surf course. Choose a course from Surf in the lobby.";
    }
    const auto bots = query_param("bots");
    if (bots)
        bot_count(*bots);
    if (const auto mode = query_param("mode");
        mode && (args.surf || bots || args.bots || *mode == "zombies"))
        bot_mode(*mode);
    // A plain invite targets this build's server even if the recipient has
    // previously played on a different server.
    if (const auto code = query_param("watch")) {
        args.watch = *code;
        args.connect_host = kWebServer;
    }
    if (const auto code = query_param("room")) {
        args.room = *code;
        args.party = query_param("party") == "1";
        args.connect_host = kWebServer;
    }
    if (const auto connect = query_param("connect")) {
        args.connect_host = server_host(*connect, args.port);
    }
    if (const auto name = query_param("name")) {
        args.name = *name;
    }
#endif
    if (args.bot_mode == MatchMode::Zombies) {
        if (invalid_bots || args.bots > kMaxZombieBots)
            args.error = "Choose solo or up to three bot teammates for Zombies.";
        if (!explicit_map && args.start_local_match())
            args.map = kZombieMaps.front();
    } else if (invalid_bots) {
        eng::log::warn("Choose a bot count between 1 and {}", kMaxPlayers - 1);
    }
    if (args.watch) {
        const auto& id = *args.watch;
        const auto end = id.data() + id.size();
        const auto result = std::from_chars(id.data(), end, args.watch_room);
        if (args.room || args.create_private || args.bots || args.editor || args.replay_path) {
            args.error = "Choose either play or watch.";
        } else if (result.ec != std::errc{} || result.ptr != end || args.watch_room == 0) {
            args.watch_room = 0;
            args.room = id;
        }
    }
    if (args.room) {
        for (auto& ch : *args.room)
            if (ch >= 'a' && ch <= 'z')
                ch = static_cast<char>(ch - 'a' + 'A');
        if (!valid_room_code(*args.room))
            args.error = "Enter four letters for the room code, excluding I and O.";
    }
    if (args.parts && (!args.weapon || !valid_attachments(*args.weapon, *args.parts)))
        args.error = "Choose a compatible gun with --weapon to preview attachments.";
    if (args.party && (!args.room || args.watch))
        args.error = "Join a party with --room CODE --party.";
    if (args.room && args.create_private)
        args.error = "Choose either --room or --create-private.";
    if ((args.room || args.create_private) && (args.bots || args.replay_path))
        args.error = "Private rooms cannot start an offline match or replay.";
    if (args.surf) {
        if (bot_setup || args.connect_host || args.watch || args.room || args.create_private ||
            args.editor || args.replay_path || args.tutorial_capture || args.frame_study ||
            args.horde_benchmark || args.screenshot_marker ||
            (explicit_map && !is_surf_map(args.map)))
            args.error = "Start Surf practice separately from other maps, matches and replays.";
        else if (!explicit_map)
            args.map = kSurfCourses.front().path;
    }
#if defined(__EMSCRIPTEN__)
    if (args.error.empty() && !args.watch && !args.bots && args.connect_host &&
        *args.connect_host != kWebServer && valid_server_address(*args.connect_host, args.port) &&
        !fps_confirm_profile_server(args.connect_host->c_str(), args.port))
        args.error = "Connection cancelled. Your profile code was not shared.";
#endif
    if ((args.preview_doors || args.preview_tick) && !args.screenshot_marker)
        args.error = "Choose a screenshot marker to preview moving objects.";
    return args;
}

}  // namespace game
