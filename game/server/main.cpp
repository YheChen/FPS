#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "engine/assets/asset_cache.h"
#include "engine/assets/paths.h"
#include "engine/core/log.h"
#include "engine/core/time.h"
#include "engine/core/version.h"
#include "engine/net/composite_transport.h"
#include "engine/net/transport.h"
#include "engine/net/websocket_host.h"
#include "game/shared/map_geometry.h"
#include "game/shared/protocol.h"
#if defined(FPS_HAS_WEBRTC)
#include "engine/net/webrtc_host.h"
#endif
#include "game/server/balance_archive.h"
#include "game/server/match_replay.h"
#include "game/server/moderation.h"
#include "game/server/replay_archive.h"
#include "game/server/room_router.h"
#include "game/server/server_game.h"
#include "game/server/signalling_router.h"
#include "game/server/stats_store.h"
#include "game/shared/bot.h"
#include "game/shared/box_map.h"
#include "game/shared/map_markers.h"
#include "game/shared/objectives.h"
#include "game/shared/player_movement.h"
#include "game/shared/replay.h"
#include "game/shared/weapon.h"
#include "game/shared/zombies.h"

namespace {

// Signal handlers can interrupt a network callback, allocator or logger. Only
// touch a lock-free counter here. Drain rooms on the simulation thread.
static_assert(std::atomic<unsigned>::is_always_lock_free);
std::atomic<unsigned> shutdown_requests{0};

void request_shutdown([[maybe_unused]] int number) {
#ifdef _WIN32
    // The Microsoft CRT resets a signal's disposition before calling us.
    std::signal(number, request_shutdown);
#endif
    shutdown_requests.fetch_add(1, std::memory_order_relaxed);
}

struct ServerArgs {
    std::uint16_t port = 7777;             // ENet/UDP (native clients)
    std::optional<std::uint16_t> ws_port;  // WebSocket/TCP (browser clients)
    bool enet = true;                      // --no-enet to run WS-only
    // --webrtc: also accept browser DataChannel clients. Needs --ws-port,
    // because signalling rides that connection.
    bool webrtc = false;
    std::optional<double> run_seconds;
    bool verbose = false;
    std::optional<std::string> record_path;  // --record: write a replay
    std::optional<std::string> replay_path;  // --replay: re-simulate one and exit
    std::optional<std::filesystem::path> replay_dir;
    std::optional<std::filesystem::path> balance_dir;
    std::size_t max_rooms = 4;
    int bots = 0;     // --bots N: fill N slots with AI
    std::string map;  // --map: which arena to host
    // --maps a.glb,b.glb: rotate at match end. The first entry is where the
    // server starts; --map is ignored when this is given.
    game::MatchMode mode = game::MatchMode::Tdm;
    struct Entry {
        std::string path;
        std::optional<game::MatchMode> mode;
    };
    std::vector<Entry> map_rotation;
    game::BotSkill bot_skill = game::BotSkill::Normal;  // --bot-skill
    // Pin a gun for testing. Otherwise bots choose by range.
    std::optional<std::uint8_t> bot_weapon_slot;
    // --stats PATH: career records that outlive the process. Off by default,
    // because a server that suddenly needs a writable path is a server that
    // suddenly has a new way to fail to start.
    std::optional<std::string> stats_path;
    // --zombie-round N: Zombies runs in the public room start at round N.
    std::uint16_t zombie_round = 1;
    // --zombie-crowd N: for measurement, keep N zombies alive at once.
    std::uint8_t zombie_crowd = 0;
};

ServerArgs parse_args(int argc, char** argv) {
    ServerArgs args;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        const auto next_value = [&]() -> std::optional<std::string_view> {
            if (i + 1 < argc) {
                return std::string_view{argv[++i]};
            }
            return std::nullopt;
        };
        if (arg == "--port") {
            if (const auto value = next_value()) {
                std::uint16_t port = 0;
                if (std::from_chars(value->data(), value->data() + value->size(), port).ec ==
                    std::errc{}) {
                    args.port = port;
                }
            }
        } else if (arg == "--ws-port") {
            if (const auto value = next_value()) {
                std::uint16_t port = 0;
                if (std::from_chars(value->data(), value->data() + value->size(), port).ec ==
                    std::errc{}) {
                    args.ws_port = port;
                }
            }
        } else if (arg == "--no-enet") {
            args.enet = false;
        } else if (arg == "--webrtc") {
            args.webrtc = true;
        } else if (arg == "--run-seconds") {
            if (const auto value = next_value()) {
                double seconds = 0.0;
                if (std::from_chars(value->data(), value->data() + value->size(), seconds).ec ==
                    std::errc{}) {
                    args.run_seconds = seconds;
                }
            }
        } else if (arg == "--record") {
            if (i + 1 < argc) {
                args.record_path = argv[++i];
            }
        } else if (arg == "--replay-dir") {
            if (const auto value = next_value())
                args.replay_dir = *value;
        } else if (arg == "--replay") {
            if (i + 1 < argc) {
                args.replay_path = argv[++i];
            }
        } else if (arg == "--max-rooms") {
            const auto value = next_value();
            args.max_rooms = 0;
            if (value) {
                const auto end = value->data() + value->size();
                const auto result = std::from_chars(value->data(), end, args.max_rooms);
                if (result.ec != std::errc{} || result.ptr != end)
                    args.max_rooms = 0;
            }
        } else if (arg == "--bots") {
            if (const auto value = next_value()) {
                int count = 0;
                if (std::from_chars(value->data(), value->data() + value->size(), count).ec ==
                    std::errc{}) {
                    args.bots = std::clamp(count, 0, static_cast<int>(game::kMaxPlayers));
                }
            }
        } else if (arg == "--mode") {
            if (const auto value = next_value()) {
                if (const auto mode = game::match_mode_from_name(*value))
                    args.mode = *mode;
                else
                    eng::log::warn("Unknown --mode '{}'", *value);
            }
        } else if (arg == "--map") {
            if (const auto value = next_value()) {
                args.map = std::string{*value};
            }
        } else if (arg == "--maps") {
            if (const auto value = next_value()) {
                std::string_view rest = *value;
                while (!rest.empty()) {
                    const std::size_t comma = rest.find(',');
                    const std::string_view entry = rest.substr(0, comma);
                    if (!entry.empty()) {
                        const auto sep = entry.rfind(':');
                        std::optional<game::MatchMode> mode;
                        if (sep != std::string_view::npos) {
                            mode = game::match_mode_from_name(entry.substr(sep + 1));
                            if (!mode)
                                eng::log::warn("Unknown mode in '{}', using --mode", entry);
                        }
                        args.map_rotation.push_back({std::string{entry.substr(0, sep)}, mode});
                    }
                    rest = (comma == std::string_view::npos) ? std::string_view{}
                                                             : rest.substr(comma + 1);
                }
            }
        } else if (arg == "--balance-dir") {
            if (const auto value = next_value(); value && !value->empty())
                args.balance_dir = std::filesystem::path(*value);
        } else if (arg == "--stats") {
            if (i + 1 < argc) {
                args.stats_path = argv[++i];
            }
        } else if (arg == "--bot-skill") {
            if (const auto value = next_value()) {
                if (const auto skill = game::bot_skill_from_name(*value)) {
                    args.bot_skill = *skill;
                } else {
                    eng::log::warn("Unknown --bot-skill '{}'; keeping {}", *value,
                                   game::bot_skill_name(args.bot_skill));
                }
            }
        } else if (arg == "--bot-weapon") {
            if (const auto value = next_value()) {
                int slot = 0;
                const auto end = value->data() + value->size();
                // 1-based on the command line to match the client's --weapon
                // and the 1-8 keys; 0-based everywhere inside.
                if (std::from_chars(value->data(), end, slot).ec == std::errc{} && slot >= 1 &&
                    slot <= static_cast<int>(game::kMaxWeapons)) {
                    args.bot_weapon_slot = static_cast<std::uint8_t>(slot - 1);
                } else {
                    eng::log::warn("--bot-weapon '{}' is outside 1..{}", *value, game::kMaxWeapons);
                }
            }
        } else if (arg == "--zombie-round") {
            if (const auto value = next_value()) {
                int round = 0;
                if (std::from_chars(value->data(), value->data() + value->size(), round).ec ==
                    std::errc{})
                    args.zombie_round = static_cast<std::uint16_t>(
                        std::clamp(round, 1, static_cast<int>(game::kMaxZombieRound)));
            }
        } else if (arg == "--zombie-crowd") {
            if (const auto value = next_value()) {
                int count = 0;
                if (std::from_chars(value->data(), value->data() + value->size(), count).ec ==
                    std::errc{})
                    args.zombie_crowd = static_cast<std::uint8_t>(
                        std::clamp(count, 0, static_cast<int>(game::kMaxZombieCrowd)));
            }
        } else if (arg == "--verbose") {
            args.verbose = true;
        } else {
            eng::log::warn("Unknown argument '{}'", arg);
        }
    }
    if (args.map_rotation.empty()) {
        if (args.map.empty())
            args.map = args.mode == game::MatchMode::Zombies ? game::kZombieMaps.front()
                                                             : "maps/arena01.glb";
        args.map_rotation.push_back({args.map, args.mode});
    }
    return args;
}

// Headless determinism check using the same simulation as the theater.
int run_replay(const std::filesystem::path& path, const game::Replay& replay,
               const game::MapGeometry& map) {
    eng::log::info("Replay '{}': {} {}, start tick {}, {} ticks, {} events", path.string(),
                   replay.map_path, game::match_mode_name(replay.mode), replay.start_tick,
                   replay.end_tick - replay.start_tick, replay.events.size());

    const auto start = std::chrono::steady_clock::now();
    game::MatchReplay player(map, replay);
    while (!player.finished())
        player.step();
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    eng::log::info("Replay finished in {:.3f} s, checksum {:08x}: {}", elapsed.count(),
                   player.checksum(), player.game().status_json());
    if (player.checksum() != replay.checksum) {
        eng::log::error("Replay diverged: expected checksum {:08x}", replay.checksum);
        return 1;
    }
    return 0;
}

#if defined(FPS_HAS_WEBRTC)
// Adapts eng::WebRtcHost to the narrow interface SignallingRouter talks to.
//
// The two Signal types are deliberately not shared. game/ must keep building
// when libdatachannel was never fetched, which is the default -- so the
// router cannot name a type that lives in the optional half, and this
// four-line copy is what buys that.
class WebRtcSignallingHost final : public game::SignallingHost {
public:
    explicit WebRtcSignallingHost(eng::WebRtcHost& host) : host_(host) {}

    std::optional<std::uint32_t> accept_offer(const std::string& sdp,
                                              const std::string& address) override {
        return host_.accept_offer(sdp, address);
    }
    void add_remote_candidate(std::uint32_t peer, const std::string& candidate,
                              const std::string& mid) override {
        host_.add_remote_candidate(peer, candidate, mid);
    }
    void take_signals(std::vector<Signal>& out) override {
        raw_.clear();
        host_.take_signals(raw_);
        for (const eng::WebRtcHost::Signal& signal : raw_) {
            out.push_back({signal.peer,
                           signal.type == eng::WebRtcHost::Signal::Type::Answer
                               ? Signal::Type::Answer
                               : Signal::Type::Candidate,
                           signal.data, signal.mid});
        }
    }

private:
    eng::WebRtcHost& host_;
    std::vector<eng::WebRtcHost::Signal> raw_;
};
#endif  // FPS_HAS_WEBRTC

}  // namespace

int main(int argc, char** argv) try {
    if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::printf("fps_server %s (protocol %u)\n", eng::version_string(),
                    static_cast<unsigned>(game::kProtocolVersion));
        return 0;
    }
    eng::log::set_level(eng::log::Level::Info);
    eng::log::info("FPS dedicated server starting (engine {})", eng::version_string());

    const ServerArgs args = parse_args(argc, argv);
    if (!args.replay_path && (std::signal(SIGTERM, request_shutdown) == SIG_ERR ||
                              std::signal(SIGINT, request_shutdown) == SIG_ERR)) {
        eng::log::error("Cannot register server shutdown signals");
        return 1;
    }
    if (args.max_rooms == 0 || args.max_rooms > 64) {
        eng::log::error("--max-rooms must be between 1 and 64");
        return 1;
    }
    if (args.verbose) {
        eng::log::set_level(eng::log::Level::Debug);
    }

    // --- load map collision (headless) ------------------------------------
    const auto assets_root = eng::find_assets_root();
    if (!assets_root) {
        eng::log::error("Could not locate the assets/ directory");
        return 1;
    }
    // Parse the first map and every subsequent entry the same way. Only
    // collision and markers are needed on the headless server.
    eng::AssetCache assets{*assets_root, /*decode_images=*/false};
    // The recording selects the map, including its paired traversal markers.
    std::optional<game::Replay> replay;
    if (args.replay_path) {
        replay = game::read_replay_file(*args.replay_path);
        if (!replay) {
            eng::log::error("Cannot read replay '{}': missing, damaged or incompatible",
                            *args.replay_path);
            return 1;
        }
    }
    std::vector<game::MapGeometry> rotation;
    for (const auto& entry : args.map_rotation) {
        game::MapGeometry geometry;
        geometry.name = eng::normalize_asset_path(replay ? replay->map_path : entry.path);
        geometry.mode = replay ? replay->mode : entry.mode.value_or(args.mode);
        if (geometry.name.empty() || eng::asset_path_escapes_root(geometry.name)) {
            eng::log::error("Map '{}' is not a path inside assets/", entry.path);
            return 1;
        }
        if (replay && geometry.name.starts_with(game::kCustomMapPrefix)) {
            // Only read the bounded sibling file. Do not follow arbitrary
            // paths supplied by the recording. Verify its content ID too.
            const auto file = std::filesystem::path(*args.replay_path).parent_path() / "map.json";
            std::ifstream layout(file, std::ios::binary);
            std::string json(game::kBoxMapBytes + 1, ' ');
            layout.read(json.data(), static_cast<std::streamsize>(json.size()));
            json.resize(static_cast<std::size_t>(layout.gcount()));
            std::string error;
            const auto map = game::read_box_map(json, error);
            if (!map || game::custom_map_path(json) != geometry.name ||
                !game::validate_box_map(*map, &geometry.markers).empty() ||
                std::find(map->modes.begin(), map->modes.end(), geometry.mode) ==
                    map->modes.end()) {
                eng::log::error("Missing or invalid review map beside the replay");
                return 1;
            }
            geometry.custom = std::make_shared<game::BoxMap>(*map);
            geometry.meshes = game::box_meshes(*map);
            return run_replay(*args.replay_path, *replay, geometry);
        }
        const auto* model = assets.model(geometry.name);
        if (!model) {
            eng::log::error("Could not load map '{}'", geometry.name);
            return 1;
        }
        std::string error;
        auto markers = game::parse_map_markers(model->nodes, error);
        if (!markers) {
            eng::log::error("Invalid map '{}': {}", geometry.name, error);
            return 1;
        }
        geometry.markers = std::move(*markers);
        geometry.meshes = game::map_meshes(*model);
        if (args.replay_path) {
            return run_replay(*args.replay_path, *replay, geometry);
        }
        eng::log::info("Map '{}': {} spawns, {} pickups", geometry.name,
                       geometry.markers.spawns.size(), geometry.markers.pickups.size());
        rotation.push_back(std::move(geometry));
    }

    // Never shift slots if an asset is missing. Both peers index the
    // same list and the Search wallet uses the slot as its bit number.
    game::Arsenal arsenal;
    for (const auto& weapon : game::kWeaponNames) {
        const auto text =
            eng::read_text_file(*assets_root / "weapons" / (std::string(weapon) + ".cfg"));
        const auto parsed = text ? game::parse_weapon_config(*text) : std::nullopt;
        if (!parsed || parsed->name != weapon) {
            eng::log::error("Missing or invalid weapon config for '{}'", weapon);
            return 1;
        }
        arsenal.weapons.push_back(*parsed);
    }
    if (!arsenal.at(game::kKnifeSlot).melee || !arsenal.at(game::kRocketSlot).rocket) {
        eng::log::error("Expected a knife in slot 5 and a rocket launcher in slot 8");
        return 1;
    }

    // Validate every mode before opening a listener, including a mode
    // that will only be played after the first match.
    game::BotConfig bot_config = game::bot_config_for(args.bot_skill);
    bot_config.weapon_slot = args.bot_weapon_slot;
    if (args.bots > 0)
        eng::log::info("Bot skill: {}", game::bot_skill_name(args.bot_skill));
    game::StatsStore stats;
    if (args.stats_path)
        stats = game::StatsStore::open(*args.stats_path);
    // The container's writable volume holds career stats and bans as well.
    const auto data_dir = args.stats_path ? std::filesystem::path(*args.stats_path).parent_path()
                                          : std::filesystem::path{};
    game::ReplayArchive archive(args.replay_dir.value_or(data_dir / "replays"),
                                game::ReplayArchive::Access::ReadWrite);
    std::optional<game::BalanceArchive> balance;
    if (args.balance_dir)
        balance.emplace(*args.balance_dir);
    game::RoomRouter server(std::move(rotation), std::move(arsenal), args.max_rooms, args.bots,
                            bot_config, &stats, args.record_path);
    server.enable_archive(archive);
    server.enable_reviews(archive);
    server.first().set_zombie_start_round(args.zombie_round);
    server.first().set_zombie_crowd(args.zombie_crowd);
    if (balance)
        server.enable_balance([&balance](std::string_view match) {
            if (!balance->save(match))
                eng::log::warn("Failed to save public match balance data");
        });
    server.enable_moderation(data_dir / "fps_bans.txt", *assets_root / "moderation.txt");
    game::AdminConsole console;
    // One spare handshake gets a reasoned rejection even when games are full.
    const auto capacity = args.max_rooms * (game::kMaxPlayers + game::kMaxSpectators) + 1;

    // --- transports: ENet (native) and/or WebSocket (browser) -------------
    std::vector<std::unique_ptr<eng::IServerTransport>> transports;
    if (args.enet) {
        auto host = eng::NetHost::create_server(args.port, capacity);
        if (!host) {
            return 1;
        }
        transports.push_back(std::make_unique<eng::NetHost>(std::move(*host)));
    }
    if (args.ws_port) {
        auto host = eng::WebSocketHost::create_server(*args.ws_port, capacity);
        if (!host) {
            return 1;
        }
        // The listener calls this from net.poll() on the simulation thread.
        // The server outlives the composite transport, including this handler.
        host->set_get_handler(
            [&server,
             &archive](std::string_view path) -> std::optional<eng::WebSocketHost::GetResponse> {
                if (path == "/status.json")
                    return server.status_json();
                if (path == "/leaderboard.json")
                    return server.first().leaderboard_json();
                if (path == "/ratings.json")
                    return server.first().ratings_json();
                if (path == "/replays.json")
                    return archive.list_json();
                constexpr std::string_view prefix = "/replays/";
                if (path.starts_with(prefix))
                    return archive.open(path.substr(prefix.size()));
                return std::nullopt;
            });
        transports.push_back(std::make_unique<eng::WebSocketHost>(std::move(*host)));
    }
    // The WebRTC host is a CompositeTransport child like any other, so
    // ServerGame cannot tell a DataChannel player from an ENet one.
#if defined(FPS_HAS_WEBRTC)
    eng::WebRtcHost* webrtc_host = nullptr;
    if (args.webrtc) {
        if (!args.ws_port) {
            eng::log::error("--webrtc needs --ws-port: signalling rides the WebSocket connection");
            return 1;
        }
        auto host = eng::WebRtcHost::create({.max_peers = capacity, .ice_servers = {}});
        if (!host) {
            return 1;
        }
        auto owned = std::make_unique<eng::WebRtcHost>(std::move(*host));
        webrtc_host = owned.get();
        transports.push_back(std::move(owned));
        eng::log::info("WebRTC DataChannel clients accepted (signalling on the WebSocket port)");
    }
#else
    if (args.webrtc) {
        eng::log::error("--webrtc: this build has no WebRTC support");
        eng::log::error("  rebuild with -DFPS_ENABLE_WEBRTC=ON (see docs/networking.md)");
        return 1;
    }
#endif

    if (transports.empty()) {
        eng::log::error("No transport enabled (use --no-enet only with --ws-port)");
        return 1;
    }
    eng::CompositeTransport net{std::move(transports)};

#if defined(FPS_HAS_WEBRTC)
    std::optional<WebRtcSignallingHost> signalling_host;
    std::optional<game::SignallingRouter> signalling;
    if (webrtc_host != nullptr) {
        signalling_host.emplace(*webrtc_host);
        signalling.emplace(*signalling_host, net);
    }
#endif

    // --- fixed-tick headless loop ------------------------------------------
    eng::Clock clock;
    eng::FixedTimestep step{1.0 / game::kTickRate};
    std::vector<eng::NetEvent> events;
    double last_stats_log = 0.0;
    double next_balance_prune = 60.0;
    std::uint32_t ticks_at_last_log = 0;
    double tick_ms_total = 0.0;
    double tick_ms_peak = 0.0;
    std::uint32_t ticks_timed = 0;

    std::optional<double> drain_deadline;
    bool running = true;
    while (running) {
        const auto requests = shutdown_requests.load(std::memory_order_relaxed);
        if (requests && !server.draining())
            server.begin_drain(net);
        for (const auto& command : console.poll_console())
            if (!server.admin(command, net))
                eng::log::warn("Invalid command, target or settings");
        // The router also bounds the number of simulation ticks. An overloaded
        // server can run slower than real time, so cap wall time separately.
        if (server.draining()) {
            if (!drain_deadline)
                drain_deadline = clock.elapsed() + game::RoomRouter::kDrainSeconds;
            if (requests >= 2 || clock.elapsed() >= *drain_deadline)
                server.force_drain(net);
            if (server.drained())
                break;
        }
        events.clear();
        net.poll(events);
        for (const eng::NetEvent& event : events) {
#if defined(FPS_HAS_WEBRTC)
            // Signalling is consumed here, in front of the game. See
            // signalling_router.h for why it must not reach ServerGame.
            if (signalling && signalling->intercept(event)) {
                continue;
            }
#endif
            server.handle_event(event, net);
        }
#if defined(FPS_HAS_WEBRTC)
        // Every frame, not only when something arrived: answers and
        // candidates are produced asynchronously by the ICE agent, and ICE
        // stalls if they are not delivered.
        if (signalling) {
            signalling->pump();
        }
#endif

        step.advance(clock.tick());
        while (!server.drained() && step.consume_tick()) {
            // Measured outside the simulation, which never sees a clock.
            const auto tick_start = std::chrono::steady_clock::now();
            server.tick(net);
            const std::chrono::duration<double, std::milli> spent =
                std::chrono::steady_clock::now() - tick_start;
            tick_ms_total += spent.count();
            tick_ms_peak = std::max(tick_ms_peak, spent.count());
            ++ticks_timed;
        }
        if (server.drained())
            break;

        const double elapsed = clock.elapsed();
        if (balance && elapsed >= next_balance_prune) {
            balance->prune();
            next_balance_prune = elapsed + 60.0;
        }
        if (elapsed - last_stats_log >= 5.0) {
            const double tick_rate =
                (server.first().current_tick() - ticks_at_last_log) / (elapsed - last_stats_log);
            eng::log::info(
                "tick {} ({:.1f}/s) | players {} | rx {} B tx {} B | {:.3f} ms/tick, peak {:.3f}",
                server.first().current_tick(), tick_rate, server.player_count(),
                net.stats().bytes_received, net.stats().bytes_sent,
                ticks_timed ? tick_ms_total / static_cast<double>(ticks_timed) : 0.0, tick_ms_peak);
            tick_ms_total = 0.0;
            tick_ms_peak = 0.0;
            ticks_timed = 0;
            ticks_at_last_log = server.first().current_tick();
            last_stats_log = elapsed;
        }

        if (args.run_seconds && elapsed >= *args.run_seconds) {
            running = false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    if (server.drained()) {
        // ENet needs another service pass to send a queued notice and process
        // its acknowledgement. Never wait for an unresponsive peer to exit.
        const double until = clock.elapsed() + 0.25;
        do {
            events.clear();
            net.poll(events);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (net.peer_count() && clock.elapsed() < until);
    }

    // Stats are flushed at match end and when a player leaves, but a match
    // runs five minutes and a restart lands wherever it lands -- without this
    // a clean shutdown would drop everything since the last flush, which is
    // most of what happened. Found by playing a match and getting an empty
    // file, not by reasoning about it.
    if (args.stats_path && stats.save())
        eng::log::info("Saved player stats before shutdown");

    server.flush_reports();
    server.flush_reviews();
    server.flush_balance();
    // --record also captures a match interrupted by a clean shutdown.
    if (!server.first().write_replay()) {
        eng::log::error("Failed to write the replay");
        return 1;
    }

    eng::log::info("FPS dedicated server shutting down cleanly");
    return 0;
} catch (const std::invalid_argument& error) {
    eng::log::error("Invalid server configuration: {}", error.what());
    return 1;
}
