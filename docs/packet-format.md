# Packet format

Status: **implemented** (protocol version 59, `game/shared/protocol.*`).
Update this document in the same commit as any protocol change.

## Encoding rules

- All multi-byte integers are **little-endian**.
- Floats are IEEE-754 binary32 (little-endian byte order).
- Strings: `u8 length` followed by UTF-8 bytes, no terminator. Max lengths
  are per-field and enforced on read.
- Serialization goes through `eng::net::ByteWriter` / `ByteReader` (M6).
  `ByteReader` never reads past the end: every accessor returns
  `std::expected`/optional-style failure, and one failure poisons the reader.
- **Never** `memcpy` a struct to the wire. No padding, no host byte order,
  no implicit layout on the wire, ever.
- Every packet begins with `u8 message_type`. Unknown type → drop packet,
  count it, and after repeated abuse, kick.
- `protocol_version` (u16) is checked in the handshake; mismatch → reject.

## Message catalog (initial, stages 1–3)

Channel R = ENet reliable ordered (ch 0), U = unreliable sequenced (ch 1).

| Type | Name | Dir | Ch | Frequency | Max size | Notes |
|------|------|-----|----|-----------|----------|-------|
| 1  | ClientHello     | C→S | R | once | 60 B | version, name, room action, optional room code and profile secret, initial class, spectator flag and public room ID |
| 2  | ServerWelcome   | S→C | R | join or private room reset | 104 B | id, rates, tick, map, team, mode and house rules |
| 3  | ServerReject    | S→C | R | once | 2 B | reason code |
| 4  | PlayerJoined    | S→C | R | on join or team reassignment | 25 B | id, name, team, bot (u8, 0 or 1), peer (u32) |
| 5  | PlayerLeft      | S→C | R | on leave | 2 B | |
| 6  | Input           | C→S | U | 60/s | 54 B | redundant window of 3 and snapshot acknowledgement |
| 7  | Snapshot        | S→C | U | 20/s | 2,720 B | full or delta against this recipient's acknowledged snapshot |
| 8  | FireEvent       | S→C | R | on attack | 25 + 13·pellets B | shooter, weapon slot, **input sequence**, origin, pellet count, one ray (endpoint + victim, 254 for a zombie since M126) per pellet, four attachment IDs, stab flag |
| 9  | PlayerDamaged   | S→C | R | on hit | 12 B | victim, attacker, health after (0–150 times the health scale), damage dealt, and **hit zone** (M35): 0 torso, 1 head, 2 arm, 3 leg. One shot reports one zone — for a shotgun, the best any pellet reached. A zone byte above 3 rejects the message. |
| 10 | PlayerDied      | S→C | R | on death | 4 B | victim, killer, source (u8, 0 weapon, 1 grenade, 2 airstrike, 3 sentry, 4 rocket, 5 zombie) |
| 11 | PlayerRespawned | S→C | R | on respawn | 14 B | |
| 12 | ScoreUpdate     | S→C | R | on change | 6 B | per player |
| 13 | MatchState      | S→C | R | on change + join | 9 B | phase, time remaining, both team scores, mode |
| 14 | WeaponStatus    | S→**owner** | R | on spawn, shot, reload, switch, grenade edge, purchase or rung change | 130 B | tactical inventory, eight weapon states, recoil, aim progress, latest processed weapon input, Quickdraw, ownership, Zombies perks and upgrades, active class |
| 15 | Leaderboard     | S→C | R | on join + match end (M29) | 4 + 34·rows B, ≤ 10 rows per list | career records, ratings and earliest escapes |
| 16 | KillCam         | S→**victim** | R | on death (M30) | 3 + 20·samples B, ≤ 40 samples | the killer's view, oldest first |
| 17 | RtcOffer        | C→S | R | once per WebRTC join (M19b) | 8195 B | SDP; consumed by the signalling router, never by ServerGame |
| 18 | RtcAnswer       | S→C | R | once per WebRTC join (M19b) | 8195 B | SDP |
| 19 | RtcCandidate    | both | R | during ICE (M19b) | 580 B | candidate + media id |
| 20 | ChatSend        | C→S | R | rate limited to 1 per 45 ticks (M50) | 122 B | player-supplied text |
| 21 | ChatMessage     | S→C | R | on relay (M50) | 123 B | sender is the server's answer, not the client's claim |
| 22 | MapChange       | S→C | R | at match end, with rotation (M51) | 66 B | rebuild the world before the next snapshot describes it |
| 23 | GrenadeState    | S→C | U | 20/s (M55) | 2 + 15·grenades B, ≤ 32 | id, thrower, position, kind |
| 24 | GrenadeExploded | S→C | R | on blast (M55) | 20 B | id, thrower, burst position, kind, tick |
| 25 | ObjectiveEvent  | S→C | R | on transition | 5 B | event kind, objective index, player, team |
| 26 | HitConfirm      | S→**shooter** | R | on confirmed hit (M61) | 3 B | hit kind and victim |
| 27 | MatchSummary    | S→C | R | match end | 9 + 43·rows B, ≤ 16 rows | winner, player stats, awards and landing result |
| 28 | VoteCast        | C→S | R | rate limited to 1 per 45 ticks | 2 B | option index |
| 29 | VoteTally       | S→C | R | voting opens and on change | 2 + 67·choices B, ≤ 3 choices | maps, modes and counts |
| 30 | Flashed         | S→**affected player** | R | on flash | 5 B | intensity |
| 31 | Highlight       | S→C | R | at most once at match end, before the summary | 53,450 B | one Play of the Game clip |
| 32 | VoiceFrame      | C↔S | U | 50/s while talking | 105 B | one Opus packet, speaker ID set by the server |
| 33 | VoiceMute       | C→S | R | on mute or unmute | 3 B | changes what the sender hears |
| 34 | RoomSettings    | C→S | R | up to once per second | 103 B | creator requests map, mode, bots, house rules, spectator access and competitive rules |
| 35 | RoomInfo        | S→C | R | private join or settings reply | 109 B | code, recipient's ownership and settings |
| 36 | ProfileProgress | S→C | R | join, equip, rewards and match end | 18 B | player id, XP, level-up flag, best wave, tier, badge, equipped cosmetics, inventory and best Zombies round |
| 37 | RocketExploded | S→C | R | on impact | 22 B | shooter, launch input sequence, blast position and server tick |
| 38 | ClassChoice | C→S | R | rate limited to 1 per 15 ticks | 13 B | primary, secondary, tactical, perk and both attachment sets for the next spawn |
| 39 | PingRequest | C→S | R | up to 3 per 5 s per player | 2 B | callout only |
| 40 | Ping | S→**sender's team** | R | once per resolved ping | 16 B | sender, callout, target kind and fixed world position |
| 41 | MapChunk | C↔S | R | 1–8 per custom map transfer | 8201 B | total file size, offset and JSON bytes |
| 42 | CompetitionAction | C→S | R | on request | 3 B | toggle ready, choose a map, pause or resume |
| 43 | CompetitionState | S→C | R | private join and changes | 1,062 B | ready players, series, scores and pauses |
| 44 | ChallengeProgress | S→**profile owner** | R | public join, rotation and progress changes | 301 B | UTC day, challenge and achievement counters, earned dates and completion notices |
| 45 | EquipCosmetics | C→S | R | up to four per second | 4 B | skin, emblem and spray IDs |
| 46 | SprayRequest | C→S | R | five-second placement cooldown | 1 B | no payload |
| 47 | SprayPlaced | S→C | R | successful placement | 26 B | spray ID, world point and surface normal |
| 48 | ReportPlayer | C→S | R | once per 30 seconds | 7 B | room slot, reason, peer (u32) |
| 49 | AdminRequest | C→S | R | list every 100 ms, command every second | 9 B | action, target, reason, duration |
| 50 | AdminPage | S→admin | R | on request | 2,692 B | up to four rows for one list |
| 51 | ModerationNotice | S→C | R | on change or response | 3 B | notice kind and reason |
| 52 | LibraryRequest | C→S | R | on request | 6 or 63 B | list, publish, download, vote, report or moderate a map |
| 53 | LibraryPage | S→C | R | on listing | ≤ 726 B | up to four shared maps |
| 54 | LibraryResult | S→C | R | on action or listing error | 4 or 61 B | action, status and map identifier |
| 55 | DeathRecap | S→**victim** | R | on death (M140) | 16 B | killer, source, weapon, HP dealt, HP received and killer HP |
| 56 | PartyAction | C→S | R | on player action | 2 B | join, toggle ready, leave, leave together, rematch or open party lobby |
| 57 | PartyState | S→C | R | on private party changes | 3–83 B | lobby state, member count and peer readiness |

### ClientHello (C→S, reliable, once)

| Field            | Type   | Validation |
|------------------|--------|------------|
| protocol_version | u16    | must equal server's, else ServerReject(version) |
| player_name      | string | 1–16 bytes |
| room_action      | u8     | 0 = Quick Play, 1 = join by code, 2 = create private match |
| room_code        | string | only for action 1, exactly four uppercase ASCII letters excluding I and O |
| secret_length    | u8     | 0 for a guest or 16 for a profile |
| secret           | bytes  | exactly `secret_length` raw bytes in recovery code order |
| player_class     | 12 × u8 | same fields and validation as ClassChoice |
| spectator        | u8     | 0 = play, 1 = watch an existing room |
| watch_room       | u32    | public room ID, zero for players and private rooms |

The server checks the version before reading the name, room request (M79),
secret (M81), class (M83) or spectator fields (M94). Older clients
receive a version mismatch.
For Quick Play and creation, the secret length follows the action directly.
A private join includes the room code between them. Unknown actions,
invalid codes, missing or invalid lengths, truncated tokens, invalid classes
and extra bytes all reject the hello. A failed private join never redirects
to a public match.

With `spectator = 1`, action 0 selects a public room by the numeric `id` in
`/status.json` (`?watch=ID`). A wire ID of zero selects the first public room. Action 1
requires a private code (`?watch=CODE`) and `watch_room = 0`. The server rejects
action 2 for spectators, a public ID combined with a private code, or a nonzero
`watch_room` for players. Both spectator fields are required even for players.

Online players send a random 128-bit bearer token. Each consecutive byte
becomes two lowercase hexadecimal digits in the recovery code, high digit
first. The server keys profiles by the SHA-1 digest of those 32 ASCII
characters. It never logs or echoes the token. ENet sends it unencrypted.
Guest hellos, including the spectator client and WebSocket smoke probe,
have no persistent profile or reconnect reservation.

### ClassChoice (M83 and M111, protocol 54, C→S, reliable)

The same twelve bytes precede the spectator fields in every `ClientHello`.
The initial class is available for the first spawn even when joining a
match in progress. Later choices use message 38.

| Field | Type | Accepted values |
|---|---|---|
| primary | u8 | 0 rifle, 1 SMG, 2 shotgun, 3 sniper, 6 LMG |
| secondary | u8 | 5 pistol, 7 rocket launcher |
| tactical | u8 | 1 smoke, 2 flash |
| perk | u8 | 0 Quickdraw, 1 Light Step, 2 Flak Jacket, 3 Hardline |
| primary_parts | 4 × u8 | optic, muzzle, grip, magazine on the primary |
| secondary_parts | 4 × u8 | same order on the secondary |

Each byte is an attachment ID. Zero keeps the stock part in any socket.
Other values must match both the socket and the gun. Unknown IDs, wrong
sockets, incompatible guns and truncated records reject the entire message.

| ID | Part | Socket | Guns |
|---|---|---|---|
| 1 | red dot | optic | rifle, SMG, shotgun, pistol, LMG |
| 2 | 2× scope | optic | rifle, SMG, LMG |
| 3 | 4× scope | optic | rifle, LMG |
| 4 | suppressor | muzzle | rifle, SMG, sniper, pistol |
| 5 | compensator | muzzle | rifle, SMG, shotgun, pistol, LMG |
| 6 | foregrip | grip | all primaries |
| 7 | extended magazine | magazine | all primaries and the pistol |

Replay version 19 uses the same class record for each player in the
starting roster, for joining players and for later changes. The replay
stores the original arsenal. Playback applies each player's modifiers
once at spawn. Earlier replay versions are rejected.

The server identifies the player by connection and validates the complete
record before accepting a choice. It ignores changes within 15 ticks of
the last accepted change. A choice applies at the next spawn. The server
supplies the knife and frag and derives the weapon mask from the selected
slots. In Search & Destroy the shop controls ownership. Class parts apply
to the corresponding guns when bought. Gun Game, Duel, One in the Chamber
and team B in Infected use stock weapons.
The hello still requires a valid class, including a perk in the range 0–3.

### ServerReject (S→C, reliable, once)

The single `u8` reason is 1 for a version mismatch, 2 for a full room or
server, 3 for an invalid name, 4 for a malformed room request or an
unknown code, 5 for a ban, 6 for malformed profile data, 7 for a profile
already connected, 8 for an invalid initial class or 9 for a room that
disallows spectators. An unknown public room ID also returns 4 and a full
spectator pool returns 2. Protocol 26 added the ban reason and a bot flag
to PlayerJoined so the scoreboard can track human mutes when a room host
changes the bot count. If the server changes the
requested name, it also sends the player their own PlayerJoined entry
after the welcome so that the local scoreboard shows the assigned name.
A balanced team change refreshes the affected `PlayerJoined` entries
even for players outside the recipient's visibility set.

### ServerWelcome (S→C, reliable)

| Field            | Type | Notes |
|------------------|------|-------|
| player_id        | u8   | 0–15 for players, 255 for a spectator |
| tick_rate        | u8   | 60 |
| snapshot_rate    | u8   | 20 |
| server_tick      | u32  | client seeds its tick estimate from this |
| map_name         | string ≤ 64 | map to load for the assigned room |
| team             | u8   | 0 = A, 1 = B, ignored for spectators |
| mode             | u8   | same enum as RoomSettings |
| rules            | 29 B | authoritative house rules, including for spectators |

Clients install the rules from the reliable welcome before simulating the
first input or rebuilding a previous session. This also covers offline play,
late joins and changes that keep the same map.

### Spectator stream (M94, extended in M97 and M102, protocol 41)

Each room has 16 spectator places independent of its 16 player slots.
Spectators have no team, vote or player ID. The client checks that the
welcome matches the role it requested. The room accepts spectator chat and authorized admin requests
after the handshake. Spectator traffic stays out of replays.

The server holds full, unfiltered snapshots and gameplay events for at
least 1,800 ticks (30 seconds at 60 Hz). Roster, score, profile tiers, badges and
competition updates follow the same timeline. The delay clock advances even when a
pause holds the simulation clock. A new spectator starts from the latest
eligible frame. While the buffer fills, the welcome identifies the map
with tick zero and the server withholds match state. Spectator chat is
immediate and separate.

### ProfileProgress (M81, extended through M126, protocol 48, S→C, reliable)

| Field | Type | Validation |
|-------|------|------------|
| player_id | u8 | 0–15, the slot in this room |
| xp | u32 | total career XP, including any award just earned |
| level_up | u8 | 1 when an award raised the player's level, otherwise 0 |
| best_wave | u16 | 0–32000, highest wave reached in a completed Survival run, 0 if none |
| tier | u8 | 0 Unranked, 1 Bronze, 2 Silver, 3 Gold, 4 Platinum, 5 Diamond |
| badge | u8 | 0 for none, 1–4 for earning at least 1, 5, 15 or 30 permanent achievements respectively |
| skin, emblem, spray | 3 × u8 | 0 for stock or none, otherwise an owned item 1–3 |
| owned | u16 | bits 0–2 skins, 3–5 emblems, 6–8 sprays. Higher bits must be clear. |
| best_round | u16 | 0–999, highest round reached in a finished Zombies run, 0 if none |

On join, the new client receives one message per profile in the room. If
the newcomer has a profile, the server also sends its progress to existing
clients. The flag is clear on join. When a player earns a challenge or
achievement reward and at match end, the server broadcasts the updated
totals and flags any level increases. Clients derive the displayed level
from XP. Recovery codes and profile keys stay out of both this message and
the leaderboard, where profiles and older records can share a display name.

The server reports Unranked until the profile has completed ten rated
matches. The numeric rating, its uncertainty and the rated match count
stay on the server.

### Cosmetics (M120, protocol 45)

**EquipCosmetics** asks to replace all three selections, in the same
order as ProfileProgress. A client cannot grant ownership. The server
checks the profile, broadcasts accepted changes and sends the original
selection only to the requester on denial. Each category unlocks items
1, 2 and 3 at levels 2, 5 and 10 respectively.

**SprayRequest** sends no aim or artwork. The server tests the last
authoritative view against the nearest wall within 4 m. All four corners
must fit. Successful placements have a 300-tick cooldown and attempts are
at least 6 ticks apart. **SprayPlaced** carries a nonzero spray ID (u8),
position (three finite f32) and unit normal (three finite f32, squared
length within 0.001 of 1 and absolute y at most 0.5). Human players within
32 m receive it, and spectators follow the delayed stream. No decal state
enters movement, snapshots or replays.

### ChallengeProgress (M102, M132 and M133, protocol 53, S→profile owner, reliable)

The server sends the full state to the profile owner in public rooms.
Guests, other players and spectators receive no copy. Only the server
counts match events and awards XP. Clients use the server's UTC day to
look up the same goals and descriptions in `game/shared/challenge_catalog.inc`.

| Field | Type | Validation |
|-------|------|------------|
| day | u32 | 1–2,932,896 UTC days since 1970-01-01 |
| challenges | 6 × u16 | Three dailies, then three weeklies, each from zero to the selected goal |
| achievements | 46 × u16 | Permanent counters in catalog order, each from zero to its goal |
| earned | 46 × u32 | Zero until the corresponding achievement reaches its goal, then a UTC day from 1 through `day` |
| completed | 2 × u32 | Low word first. Bits 0–5 indicate newly completed challenges and 6–51 newly earned achievements. Bits 52–63 must be zero. |

Only slots at their goal can trigger notices. Newly earned achievements
must be dated `day`. A single event can set several bits.
Joining or rotating sends zero notice bits so reconnecting
does not repeat a celebration. Stats version 9 saves the same 292-byte
state per profile without the notice bits. Versions 5–7 stored 40 counters
and dates (256 bytes), version 8 stored 44 (280 bytes). The reader fills
missing slots with zero. Goals 44 and 45 (zero based) reward a first escape
and escaping with the entire squad, including at least one teammate.
A separate u16 following the best round on disk records the earliest escape
or zero. A nonzero value ranges from 15 through the profile’s highest round. An all-zero state on disk
means the profile has no progress yet, including profiles from older files.

### Reports and remote administration (M121, protocol 46, reliable)

All reasons use a single byte. Values 0–3 mean cheating, abuse, offensive
name and other. Fields without a reason must carry 3.

**ReportPlayer** carries a room slot (u8, 0–15), reason (u8) and the
nonzero peer ID (u32) from that player's `PlayerJoined` entry. The server
requires the slot and peer to match another human in the same room, so an
in-flight report cannot follow a reused slot. The server derives the
identities, map, time, recent chat and replay reference itself. Only the
reporter receives the acknowledgement.

**AdminRequest** carries an action (u8), target (u32), reason and duration
in minutes (u16). The server checks the current connection's profile
against its admin list for every request. A client cannot grant itself a role.

| Action | Target | Other fields |
|--------|--------|--------------|
| 0 players, 1 reports, 2 bans, 3 maps | zero-based page, 0–65,535 | other, 0 |
| 4 warn, 5 kick | server peer ID | reason, 0 |
| 6 toggle mute | server peer ID | other, 0 |
| 7 ban address and associated profile, 8 ban profile | server peer ID | reason, 1–10,080 |
| 9 unban | nonzero ban ID | other, 0 |
| 10 change map | zero-based rotation index | other, 0 |
| 11 resolve report | nonzero report ID | other, 0 |

**AdminPage** carries a list action (u8, 0–3), page index (u32, 0–65,535),
more (u8, 0 or 1), row count (u8, 0–4), then that many rows. An empty
page or the final possible page cannot have more rows. Each row carries a
distinct ID (u32), title (u8 length, 1–64 bytes) and detail (u16 length,
0–600 bytes). Neither text field accepts ASCII control characters or DEL.
Report and ban IDs are nonzero. Rows use the target IDs above, without
addresses or full profile keys.

**ModerationNotice** carries a kind (u8) and reason. Kinds 0–8 are admin
granted, admin revoked, reported, warned, kicked, banned, done, denied
and slow down. Only kinds 2–5 carry a reason other than 3. A removal notice
precedes disconnect. An active ban on a new connection sends the notice
before the ordinary banned rejection.

Desktop and browser WSS connections verify TLS before ClientHello.
They use the same binary messages through Caddy. ENet and plain WS send
profile secrets and moderation traffic in clear text. Use a trusted
server over WSS for remote administration.

### Shared map library (M122, protocol 47, reliable)

All strings in these messages have a u8 byte length prefix. A map
identifier is exactly `maps/custom-<digest>.json` with the 40 lowercase
hex digits of SHA-1 over the original JSON bytes. The server looks up this
identifier in its own library. It never treats the identifier as a file
path supplied by the player.

**LibraryRequest** carries an action (u8), map identifier, page (u16) and
report reason (u8, as for ReportPlayer). Actions 0–8 in order are Newest,
Popular, Publish, Download, Vote, Report, Remove, Feature and Unfeature.
Newest and Popular take an empty map identifier and zero-based page
0–31. Every other action takes a map identifier and page zero. Only
Report can carry a reason other than Other.

**LibraryPage** answers a successful Newest or Popular request. It
contains the requested order (u8), page (u16), more (u8, 0 or 1) and
row count (u8, 0–4). More requires a full page before page 31. Each row
contains a distinct map identifier, name and author (each 1–48 bytes,
no control bytes, at least one non-space), a mode count (u8) and that
many distinct mode bytes (at least one). Plays and votes are u32 counts.
The last two u8 flags, featured and voted by this requester, are 0 or 1.
A positive voted flag requires at least one vote. No profile identifier
is included.

**LibraryResult** carries action (u8), status (u8) and map identifier
(empty only for a listing error). Status values 0–9 in order are Ok,
Missing, Invalid, Filtered, Full, Limit, Duplicate, Denied, SlowDown
and StorageError. The server checks a completed match before accepting
one vote per profile and map. It checks admin privileges for Remove,
Feature and Unfeature. A report targets the saved library entry.

For Publish the owner sends MapChunk packets first. For Download the
server sends the chunks immediately before the successful LibraryResult.
A private room owner can select a published map by identifier in
RoomSettings without uploading it again. A public room can select only
featured library maps. Map changes and welcomes use the same verified
transfer, including on the delayed spectator timeline.

### Leaderboard (M29, M91, M97, M126 and M133, protocol 53, S→C, reliable)

Three lists follow the message type. Each starts with its own row count
(u8, 0–10) followed by the rows in server order. Each row carries
the display name (string, 1–16 bytes), career kills, deaths and matches
(three u32 values), `best_wave` (u16, 0–32000), `tier` (u8, as above) and
`best_round` (u16, 0–999).

The first list ranks career kills, except in Survival where it ranks
completed runs by highest wave per profile, and in Zombies by highest
round per profile. The second list ranks
profiles by descending skill rating and rejects Unranked rows. The
third list ranks successful Zombies escapes. Its `best_round` values are
15–999 in nondecreasing order. Ties sort by name then by profile ID.
The list is empty in other modes. No list exposes profile IDs or exact ratings.

### Private rooms (M79, extended in M96 and M119, protocol 44)

The server accepts **RoomSettings** only from the creator's connection,
at most once per second. Changes to the map, mode, bots or competitive rules
require warmup or the results screen. Once a series starts, those settings
stay fixed through the last map. The server checks map and mode availability
and whether the bots fit alongside the human players.

| Field | Type | Validation |
|-------|------|------------|
| map   | string | 1–64 bytes, normalized asset-relative path without `..` segments, colons or ASCII control characters |
| mode  | u8 | 0 FFA, 1 TDM, 2 CTF, 3 Domination, 4 Search & Destroy, 5 Gun Game, 6 Kill Confirmed, 7 Hardpoint, 8 Survival, 9 Infected, 10 One in the Chamber, 11 Duel, 12 Zombies |
| bots  | u8 | 0–15. Survival requires 0 and reserves a seat for enemies. Zombies accepts 0–3 allies in private rooms and 0 in public rooms, with at most eight occupied seats including allies. |
| skill | u8 | 0 = Easy, 1 = Normal, 2 = Hard, 3 = Deadly |
| rules | 29 B | house rules in the order below |
| spectators | u8 | 0 = disabled, 1 = allowed (default) |
| ready_up | u8 | 0 = ordinary warmup, 1 = wait for every human player to ready |
| best_of | u8 | 0 = single match, 1, 3 or 5 = series length limit |
| overtime | u8 | 0 = ordinary finish, 1 = play pairs of rounds at one win below the target on each side (normally 6–6) in Search |
| pauses | u8 | 0 = disabled, 1 = allow team pauses and automatic pauses on disconnect |

The last four fields default to zero. The server limits series to team
matches on rotation maps, excluding Survival, Zombies and Infected. It accepts
overtime only in Search and rejects pauses in FFA, Gun Game, Infected and
One in the Chamber.

**House rules** have the same format in a welcome, a settings request,
the settings in a room reply and a version 19 replay. The replay stores
them immediately after the bot weapon slot. Earlier replays are rejected.

| Fields in wire order | Type | Validation |
|---|---|---|
| time limit | u16 | 10–1,800 seconds in FFA, TDM, CTF, Domination, Kill Confirmed and Hardpoint. Other modes require the default 300 and keep their own clocks. |
| score limit | u16 | 0 selects the original goal. The timed modes also accept 1–1,000, Search and Duel 1–15. |
| gravity, speed, jump height | 3 × f32 | finite multipliers, 0.5–2 each |
| health, damage | 2 × f32 | finite multipliers of 0.1–1.5 and 0.25–10 respectively |
| weapon slots | u8 | nonzero bit mask, bit 0 = rifle through bit 7 = rocket. Gun Game, Infected and One in the Chamber require 255. |
| headshots only, grenades, killstreaks, hardcore | 4 × u8 | each 0 or 1, defaults 0, 1, 1, 0. Headshots only excludes Gun Game, Zombies, rocket-only games and Duel launcher rounds without an allowed pistol or knife. |

With a restricted weapon list the owned mask must be a nonempty subset
of the allowed slots. The raised weapon must be owned. Health in a snapshot
is bounded by the ceiling of the scaled maximum. Disabling grenades clears
both grenade slots and cooking. No preset ID travels over the network.

**RoomInfo** starts with a `string` code using the same alphabet and length
as `ClientHello`, followed by a `u8` owner flag (1 for the creator, 0 for
everyone else) and the ten fields above in order, without another type
byte. The server sends it only to players in that private room.

A change to spectator access alone is allowed during play and leaves the
match running. Disabling access disconnects current spectators with reason
9. Reopening starts a fresh 30-second buffer.

An accepted change to map, mode, bots or competitive rules restarts the
match. Each player receives a new `ServerWelcome`, roster and `RoomInfo`
on the same connection. Player IDs can change. The tick and input sequence
numbers continue across the reset.
If the server declines a creator's request, it sends that player the current
`RoomInfo` without a reset.

### Private parties (M141 and M145, protocol 59, reliable)

**PartyAction** carries one u8. The server derives the actor from the
connection. Only private players can send actions. Spectators cannot act.

| Value | Action |
| --- | --- |
| 0 | Join the party. |
| 1 | Toggle party readiness independently of competition ready-up. |
| 2 | Leave the party and stay in the room. |
| 3 | Leave together. A host in the party sends members back to their individual menus. |
| 4 | Rematch. A lone host or a host in the party can restart an ended match with the current settings. An unfinished series still controls map changes. |
| 5 | Return to the connected party lobby after a single match. Only the host in the party can request this. |

Entering the party lobby keeps the room code and roster. The server holds
the end of intermission until the host starts a match or leaves the party.
If any player outside the party is present, the server holds for at most
60 cumulative seconds with such players. Ready flags clear on entry and
on match reset. Hosting a rematch does not require social readiness.

**PartyState** starts with a u8 state and a u8 member count (0–16).
Each member has a unique nonzero u32 peer ID from `PlayerJoined` and a
u8 ready flag (0 or 1). Private players receive their own `PlayerJoined`
too, including after a new welcome. This keeps party status tied to the
same human when player slots move.

A roster replaces the previous list. State 0 is ordinary membership,
including an empty party. State 1 requires an empty roster and directs
the recipient to disconnect. State 2 requires a nonempty roster and
shows the connected party lobby. Only party members receive 1 or 2.
All other state values are invalid.

### CompetitionAction and CompetitionState (M96, protocol 37, reliable)

**CompetitionAction** has two u8 fields. The first is 0 to toggle ready,
1 to ban or pick a map, 2 to request a pause or 3 to resume. The second is
the zero-based map index (0–15) for action 1 and must be zero otherwise.
The server derives the player and team from the connection, validates
the current stage, turn and available maps, and reserves early resume
for the room creator. Players can toggle ready once per 15 ticks during
warmup, after map selection. Spectators cannot act.

**CompetitionState** replaces the previous state in full. Ready-up and
pauses work independently of series play.

| Field in wire order | Type | Validation |
|---|---|---|
| ready | u16 | bit per player slot, least significant bit for slot 0 |
| stage | u8 | 0 off, 1 ban, 2 pick, 3 playing, 4 finished |
| turn | u8 | 0 team A or 1 team B, identifies the acting team during bans and picks |
| map_count | u8 | 0 when off, otherwise 1–16 |
| maps | string × map_count | distinct map paths, same rules as RoomSettings |
| banned | u16 | bit per map, no bits beyond map_count, at least one map remains in a series |
| pick_count | u8 | 0 when off or banning, 0–4 while picking, 1, 3 or 5 during play or after the series |
| picks | u8 × pick_count | ordered, unbanned indices into maps |
| index | u8 | current zero-based position in picks, 0 before play |
| score | two u8 | maps won by A and B, both 0 before play |
| pauses | two u8 | pauses remaining for A and B on this map, 0–2 each |
| pause_team | u8 | 0 team A, 1 team B, 255 none |
| pause_ticks | u16 | 0–3600, must be 0 when pause_team is 255 |

Team A acts first. Teams alternate until at most `best_of` maps remain,
then continue taking turns to pick the play order. A map can repeat only
after every available map has been picked once in that pass. During play
the sum of the scores equals `index` until a decisive result, then
`index + 1` during intermission. A draw repeats the same map. The series
finishes when one team wins a majority of the picks.

A named team with zero ticks indicates a pending pause in Search. A manual
pause starts at round end in Search and immediately elsewhere. A dropped
player triggers an immediate pause without spending a team allowance.
During the countdown the server updates players once per second, ignores
gameplay inputs and continues to send full snapshots with the simulation
tick held fixed. The creator can resume early. Each new map restores both
teams' allowances.

### MapChunk (M92, protocol 35, reliable)

| Field | Type | Validation |
|-------|------|------------|
| total | u32 | 1–65536 bytes in the complete JSON file |
| offset | u16 | multiple of 8192, strictly less than total |
| length | u16 | exactly `min(8192, total - offset)` |
| data | bytes | exactly length bytes of the file, without a terminator |

Only a private room's creator can upload, during warmup or after a match.
Offset zero starts a new transfer. Subsequent chunks must keep the same
total and follow the previous chunk without gaps or overlaps. Each room
buffers at most one pending upload. Chunks stay below the WebSocket frame
limit even with headers.

For a room change the creator follows the chunks with `RoomSettings`.
For publication the creator sends `LibraryRequest` instead. The identifier is
`maps/custom-<digest>.json`, where the digest is the 40 lowercase hex
digits of SHA-1 over the exact file bytes. The identifier never selects a
file on disk. The server checks the complete length and digest, parses and
validates the map, and checks the requested mode against the declared modes
before replacing the match. Validation attempts are limited to one per
second, including failures. A rejected request leaves the current map
intact. The owner can reuse its identifier for settings changes without
uploading again.

The server sends the active file to each room member on the same reliable
channel before `ServerWelcome`, including on a late join or reconnect.
Clients verify the welcome's identifier and validate the map before use.
Switching to a built-in map or closing the room discards the custom file.
Public rooms reject uploads. For a featured map the server also sends
chunks before `MapChange`, or before `ServerWelcome` for a late join.
Clients verify the bytes before using the map for play or previews.

### InputCommand (C→S, unreliable, 60/s)

Carries the newest command plus the previous 2 (loss redundancy):

| Field                | Type | Validation |
|----------------------|------|------------|
| newest_sequence      | u32  | must be > last processed; window-limited (≤ last+64) |
| client_tick          | u32  | sanity vs. server tick estimate |
| view_tick            | u32  | the tick the client was RENDERING remote players at; drives server-side rewind, clamped to [current − 15, current] on use. 0 = no estimate yet |
| count                | u8   | 1–3 |
| per command (wire order): |  | |
| · yaw                | f32  | finite and \|yaw\| ≤ 8 rad — a wrapped angle plus slack; the reader rejects, it does not re-wrap |
| · pitch              | f32  | finite and within ±89° (`kMaxPitch`) plus 0.01 rad of slack |
| · buttons            | u16  | bits 0–13 in order are fwd, back, left, right, jump, fire, reload, sprint, crouch, aim, frag, streak, use, tactical. Bits 14–15 must be zero |
| · weapon_slot        | u8   | desired weapon 0–7, sent as state every tick so a lost packet cannot drop a switch |
| · purchase           | u8   | 0–10 as listed under Search & Destroy |
| snapshot_ack         | u32  | once after all commands, newest successfully reconstructed snapshot tick, 0 requests a full frame |

With the knife equipped, Fire (bit 5) requests a slash and Aim (bit 9)
requests a stab. Pressing both requests one stab. The server computes
damage and enforces a shared cooldown for both attacks. With the sniper
equipped, a command can set both Aim and Fire to shoot accurately on the
first tick of raising the scope.

The server simulates one command per player per tick. A missing sequence
can wait six ticks for a redundant copy. After three consecutive ticks
with more than one pending command, the server combines consecutive
repeats of the applied buttons and weapon slot without purchases. It uses
the last repeat's aim and sequence, preserving the first sample of each
press and release. It never combines across a missing sequence. A snapshot
acknowledges every sample through the selected sequence, so the predictor
retires skipped samples alongside the simulated one.

Replay version 19 uses this scheduling rule on the same recorded arrivals.
Version 18 could simulate an older input from the same burst and produce
a different checksum. The network packet layout remains unchanged.

Rate limit: > 200 input packets/s (`kMaxInputPacketsPerSecond`) drops the
connection on the packet that crosses it; the counter resets every 60 ticks.
Ten malformed messages (`kMaxBadMessages`) also kick.

### Snapshot (S→C, unreliable, 20/s)

M69 filters the player list separately for each recipient. A missing entry
means the client must stop drawing and sounding that player until a fresh
sample arrives. A gap longer than two snapshot intervals starts a new track.
An eliminated player follows the same mask as the teammate they watch. The roster
still comes from reliable joins and departures.

Hidden flag and bomb carriers retain their ids but their marker positions
are zeroed. Enemy respawn notifications omit the precise spawn by writing
zero coordinates. Damage events report zero remaining health to recipients
who lack the victim's state. Use the death event to identify a kill.

In protocol 32 (M87) the client acknowledges its newest **decoded** snapshot.
The server keeps the last 32 frames sent to that client after visibility
filtering. The client keeps the last 32 it reconstructed. Only a fresh input
sequence can advance the acknowledgement to a tick in the server's history.
A stale or unknown nonzero acknowledgement cannot displace a usable one.
Zero clears it. An absent or expired baseline, or a mode change, requires
a full frame. The client drops a delta whose baseline it lacks and never
acknowledges a partially decoded frame.

#### Snapshot header

| Field | Type | Notes |
|---|---|---|
| server_tick | u32 | newer than the last accepted tick |
| last_processed_input_seq | u32 | recipient's reconciliation point |
| baseline_tick | u32 | 0 for a full frame, otherwise a retained tick strictly before server_tick |
| recipient | u8 | player ID 0–15 required in the presence mask, or 255 for spectators |
| present | u16 | bit i set when slot i is visible now |
| changed | u16 | deltas only, a subset of present including every newly visible slot |
| sections | u16 | deltas only, bits 0–6 select replacement sections below, bit 7 replaces broken, bit 8 the zombies (M126), bit 9 the Zombies economy (M127), bit 10 boss and acid (M129), bit 11 open_doors (M112), bits 12–15 zero |
| broken | 2 × u32 | full frames and deltas with bit 7 set, low word first, before player rows |
| open_doors | u32 | full frames and deltas with bit 11 set, after any broken mask and before player rows |

The complete header including message type is 28 bytes for a full frame
and 20 for a delta plus 8 whenever the broken mask changes and 4 whenever
the open door mask changes. Protocol 48
widened the section mask to two bytes when the zombies took the ninth bit. In protocol
39, bit i is set when glass or crate i has broken. All 64 bits are legal.
The server clears the mask at match start and each Search round. Clients
replace the whole mask before reconciling movement across that geometry.
Partial crate health stays on the server. A full frame sets no explicit change masks. It carries
every present row and every applicable section. Recipient 255 encodes
every row as remote. Spectators send no inputs or acknowledgements and
receive only full frames. Players require their own ID.

#### Doors, ladders and lifts (M112, protocol 55)

A press of Use (bit 12) requests a door toggle. The server selects the
door by testing the player's view within 2 m. Clients send no door ID.
Bit i of `open_doors` is one when door i is open, in the map's marker
order. The mask replaces all 32 slots together, including when the last
door closes. An omitted delta section inherits the acknowledged mask.
The client rejects bits outside the loaded map's door count and applies
the mask to collision before replaying pending inputs.

Replay version 19 stores the starting mask (u32) after the Zombies crowd
size and before the weapon count. Control 9 opens a door and 10 closes
one. Each carries a zero-based door index (0–31) in the peer field and
two zero bytes after the control code. Playback checks the mask and
indices against the map and applies the recorded states in order.
Ladders use the map's fixed geometry. Lift positions follow the same
server tick cycle in simulation, prediction and playback.

#### Player rows

Rows arrive in ascending slot order. A slot absent from `present` disappears
immediately, even if it was present at the baseline. A present slot absent
from `changed` inherits its entire baseline row. A new slot carries a full
row. A changed slot that existed at the baseline starts with a nonzero u16
field mask followed by the selected fields in bit order. Bits 13–15 must be
zero. Each update gives an absolute replacement value.

| Mask bit | Field | Encoding and limits |
|---|---|---|
| 0–2 | position x, y, z | one bit per coordinate, feet in metres |
| 3–5 | velocity x, y, z | one bit per component in metres per second |
| 6 | yaw | radians |
| 7 | pitch | radians within ±π/2 |
| 8 | state flags | u8, bit 0 on ground, 1 alive, 2 crouching, 3 team B, 4 sprinting, 5 Light Step, other bits zero |
| 9 | movement | slide ticks (u8, 0–36), slide cooldown (u8, 0–90), mantle ticks (u8, 0–12), packed jump and teleport state (u8, bit 0 jump held, bits 1–5 teleport cooldown 0–30, bits 6–7 zero), then a finite 3×f32 target only while mantling |
| 10 | health | u8, maximum 150 for team B in Infected and 100 otherwise, scaled by the announced rules, plus 50 for Hull in Zombies |
| 11 | armor | u8, 0–100 |
| 12 | held gun | u8 slot 0–7 and four attachment IDs valid for that slot in ClassChoice order |

For the recipient, bits 0–7 carry finite f32 values for exact reconciliation.
For everyone else each value takes two bytes, a signed little-endian integer
in two's complement. Position and velocity use the nearest 1/256 step,
saturating at −128 and 32767/256. Yaw wraps to ±π. Yaw and pitch map
their respective ranges ±π and ±π/2 to −32767 through 32767, rounded to
the nearest integer. An angle of −32768 is invalid. The server compares
encoded values, so motion within a rounding interval sends no change and
crossing an interval always sends the new absolute value.

A full player costs 44 bytes for the recipient and 28 for a remote player,
plus 12 while mantling. A delta with all 16 players changing all eight
pose components and everything else unchanged takes 324 bytes.

#### Remaining sections

A set bit replaces the entire section, including its counts. Zero counts
clear previous lists. An unset bit retains the baseline's section. The
mode cannot change in a delta. Only Search & Destroy, Duel, Survival and Zombies use
bit 6, and only Zombies uses bits 8–10.

| Mask bit | Section | Contents in wire order |
|---|---|---|
| 0 | mode and objectives | u8 mode followed by CTF 32 B, Domination 51 B, Gun Game 16 B, Kill Confirmed 33 + 15·tags B, Hardpoint 49 or 61 B, Survival and Zombies 32 B, otherwise 0 B |
| 1 | pickups | u8 count 0–16, then one u16 timer per marker in index order, 0 available or 1–1800 ticks until respawn |
| 2 | private state | streak (u8), rewards (u8, bits 0 UAV, 1 airstrike, 2 sentry, others zero), UAV ticks (u16, 0–600), owned weapon mask (u8), perk (u8, 4 for Gun Game, One in the Chamber and team B in Infected, 0–3 otherwise), active class (12 bytes) |
| 3 | strikes | u8 count 0–16, then 19 bytes per strike |
| 4 | sentries | u8 count 0–16, then 20 bytes per sentry |
| 5 | rockets | u8 count 0–32, then 29 bytes per rocket |
| 6 | round or wave, including private funds | 26 B in Search & Destroy and Duel, 13 + 4·downed B in Survival, 15 + 4·downed B in Zombies |
| 9 | Zombies economy | 93 B plus 2 B per modified player and 5 B per active or cooling trap, before hazards |
| 10 | boss and acid | 1 B plus 6 B for a live boss and 8 B per acid projectile or patch |
| 8 | zombies | u8 count 0–48, then 7 or 10 bytes per zombie (below), written after every other section |

The active class describes this life. Pending selections stay on the
server until spawn. The class describes the gun builds even if the shop
or house rules alter the actual inventory. Only the held gun is public.
A weapon switch or a change of its parts sets player bit 12. A change of
the owner's class alone sets section bit 2.

With unrestricted gear, the owner's class mask has exactly one primary, one secondary and the knife.
Search snapshots also accept a shop mask with a knife and any subset of
the purchasable guns.
Both forms are legal there because Search warmup uses classes and the
match phase travels in a separate message. In Survival and Zombies the player keeps
the knife, at least one primary and at least one secondary. Purchases can
add guns to a class that already has a launcher. Each visible player's Light
Step bit lets listeners suppress footsteps beyond four metres. The
remaining perk information stays private. Gun Game requires a single weapon
bit for the current rung, perk 4 and no Light Step flags. Its reward bits,
UAV timer, strike count and sentry count must all be zero.

Protocol 15 (M60) adds the movement timers and sprint state to the server's
snapshot so prediction can resume partway through a slide or mantle.
Players trigger these moves with existing crouch, sprint and jump inputs.

Protocol 33 (M90) packs the teleport cooldown into the jump byte. Entering
a teleporter sets the timer to 30 ticks at 60 Hz. A change to this timer
alone sets movement bit 9, including when the timer expires. The owning
client restores it before replaying pending inputs. Both peers derive pad
launches and teleports from map markers and movement. A launch in progress
needs only the existing position and velocity fields.

Protocol 17 (M62) introduced health, armor and pickup timers. The server
resolves touches and updates each timer. Protocol 20 (M65) replaces the
fixed eight timers with a counted list. Both peers read the item type and
position from the map's `pickup_<kind>_<n>` nodes. Timer index `n` is the
numeric suffix across all kinds. The list costs one byte on a map without
pickups, 17 bytes on either shipped arena and 33 bytes at the limit.

Protocol 18 (M63) adds killstreaks. The client requests activation through
the streak button. The server determines placement from the player's view.
Each public strike or sentry record carries owner (u8, 0–15), position
(3×f32), yaw (f32, ±3.15 radians) and ticks remaining (u16, 1–120 for a
strike warning, 1–1800 for a sentry). A sentry also carries health (u8,
1–100). Each owner can appear once in each list.

### Weapon slots and rockets (M82, protocol 28)

Slots 0–7 are rifle, SMG, shotgun, sniper, knife, pistol, LMG and rocket
launcher in that order. Inputs, weapon corrections, fire events and
highlights all use this numbering.

The server sends a reliable `FireEvent` on launch. For slot 7 it carries
exactly one ray with victim 255. Its endpoint is the position after one
second of unobstructed flight, so `to - from` gives the launch velocity.
Both this velocity and the velocity in each snapshot must have a magnitude
of 30 m/s within 0.01 m/s for floating-point rounding.

The shooter and input sequence identify a rocket across all three packets.
A snapshot rejects duplicate pairs. Each rocket record and each reliable
`RocketExploded` body starts with the same three fields.

| Field | Type | Validation |
|---|---|---|
| shooter | u8 | player 0–15 |
| input_sequence | u32 | launch command |
| position | 3×f32 | finite, rocket centre in flight or at impact |
| velocity, snapshots only | 3×f32 | finite, speed checked as above |
| tick, RocketExploded only | u32 | server tick of detonation |

The server resolves contact, splash damage and knockback. The usual player
velocity and ground flag in the next snapshot carry the impulse through
reconciliation, including the shooter's own rocket jump.

### Match modes and objectives (M59, extended through M126, protocol 48)

`MatchState` ends with a mode byte after the two u16 scores. Full snapshots
include their own mode and deltas inherit it. This lets the receiver parse
snapshots even when packets on the two channels arrive in a different
order. Modes are 0 FFA, 1 team
deathmatch, 2 capture the flag, 3 Domination, 4 Search & Destroy, 5 Gun Game,
6 Kill Confirmed, 7 Hardpoint, 8 Survival, 9 Infected, 10 One in the
Chamber, 11 Duel (M116, protocol 42) and 12 Zombies (M126, protocol 48).
Room settings and votes use the same
codes. Other values are invalid.

* **CTF** sends two flags in team order. Each carries status (u8, 0 home,
  1 carried, 2 dropped), carrier (u8, player 0–15 if carried, 255 otherwise),
  position (3×f32) and return timer (u16, 1–1200 ticks if dropped, 0 otherwise).
* **Domination** sends three points in A/B/C order. Each carries position
  (3×f32), owner and capturing team (two u8, each 0/1 or 255 for none),
  capture progress (u16, 0–180 player-ticks) and contested (u8, 0 or 1).
* **Gun Game** sends one rung (u8, 0–7) per player slot, in ID order.
  Rungs correspond to weapon slots 5, 1, 0, 2, 6, 3, 7 and 4 in that order.
* **Kill Confirmed** sends a tag count (u8, 0–24) followed by the live tags
  in drop order. Each tag carries the victim's team (u8, 0 or 1), position
  (3×f32, finite) and lifetime remaining (u16, 1–1800 ticks). Sixteen u16
  scores follow in player ID order. Each counts confirmations plus denials.
  Only confirmations increase the team score.
* **Hardpoint** sends the active hill index (u8, 0–15 in marker order),
  position (3×f32, finite), owner (u8, 0 or 1 for the sole team, 255 for
  none), contested (u8, 0 or 1) and ticks until rotation (u16, 1–3600).
  A contested hill must have owner 255. At 600 ticks or fewer, the next
  hill's position (3×f32, finite) follows. The block ends with sixteen u16
  scores in player ID order, counting seconds each player held a scoring hill.
* **Survival and Zombies** send sixteen u16 revive counts in player ID order. The
  wave, downed players and wallet travel separately in section 6.
* **Infected** uses the two scores for survivor and infected counts, up to
  16 players combined. The live clock runs from 180 seconds to zero. The
  team B flag in each player row identifies infected players. The owning
  client applies the 15% speed bonus when replaying
  inputs from that snapshot. Team B has up to 150 health, only the knife
  (mask 0x10) and perk 4 (none). Team A keeps its class and the usual
  100 health limit. Team B sees the last survivor for one second immediately
  and every ten seconds thereafter, using the existing UAV timer (0–60
  ticks) and visible player rows.
* **One in the Chamber** keeps both scores and the live clock at zero.
  Players have the pistol and knife (mask 0x30) and perk 4.
  `WeaponStatus` carries ammunition after a shot or kill. Each player's
  remaining lives are three minus the deaths in their latest reliable
  `ScoreUpdate`, with a minimum of zero. The winner is a player ID.
* **Duel** (M116) seats two players, one per team. It reuses the Search round
  section below with no bomb: phase 0 is a three second freeze (180 ticks),
  1 a 60 second live round, 3 the three second result. A carrier, site and
  actor are always 255 and progress and money are zero. The two scores are
  rounds won; seven ends the match. Players own the round's weapon, the knife
  and the pistol (`game/shared/duel.h`) with perk 4. Reason 5 (draw) is legal
  only in a duel, for a trade or a round that timed out.

Neither party mode adds bytes after the mode in the objectives section.
Both require zero pickups, streak, rewards, strikes and sentries. Only an
infected recipient can receive a nonzero UAV timer. One in the Chamber
also requires zero rockets. Players without a perk must have Light Step
clear. The receiver validates health and inventory against the reconstructed
team flags even when a delta inherits those fields. Replay version 19 uses
the recorded starting tick, teams and inputs to reproduce both modes.

`ObjectiveEvent` carries four u8 fields in the order below. Teams are
0 or 1. A player is 0–15, with 255 for no individual actor. Reliable delivery
preserves transitions that happen between snapshots.

| Kind | Index | Player | Team |
|---|---|---|---|
| 0 taken, 1 dropped, 2 returned, 3 captured | flag team 0–1 | actor or 255 | acting team |
| 4 point captured | point 0–2 | actor or 255 | capturing team |
| 5 confirmed | tag team 0–1 | collector | opposite team to tag |
| 6 denied | tag team 0–1 | collector | same team as tag |
| 7 hill changed | new hill 0–15 | 255 | ignored |
| 8 promoted | new rung 1–7 | promoted player | player's team |
| 9 demoted | new rung 0–6 | demoted player | player's team |

### Search & Destroy (M64, extended in M96, protocol 37)

Hold Use (bit 12) to plant or defuse. Since protocol 22 and replay version 2
the purchase request has occupied its own byte after the weapon slot. Codes
are 0 none, 1 rifle, 2 SMG, 3 shotgun, 4 sniper, 5 armor, 6 frag, 7 smoke,
8 flash, 9 pistol and 10 LMG. The launcher has no purchase code.
The server checks the buy phase and funds, assigns the
carrier and resolves all interactions.

The server allows up to five missed ticks during a hold. The sixth stops
the interaction. A detonation reuses GrenadeExploded with thrower 255.
The server sends no kill camera in Search. The client follows a living
teammate using the ordinary snapshot history.

Only Search and Duel snapshots carry these fields after the rockets.

| Field | Type | Validation |
|---|---|---|
| phase | u8 | 0 buy, 1 live, 2 planted, 3 result |
| reason | u8 | 0 none, 1 elimination, 2 timeout, 3 detonated, 4 defused, 5 draw (Duel only) |
| attackers, winner | two u8 | 0 team A or 1 team B each |
| round number | u8 | 1–255, attackers must match the round |
| remaining ticks | u16 | 0–600 buy, 0–6900 live, 0–2400 planted, 0–180 result |
| carrier | u8 | 0–15 or 255 for none |
| bomb | 3×f32 | finite position |
| site | u8 | 0 A, 1 B, 255 none |
| actor | u8 | 0–15 or 255 for none |
| progress | u16 | 0–420 interaction ticks |
| money | u16 | recipient's funds, 0–16000 |

Team A attacks in rounds 1–6 and B in 7–12. A regular match ends at seven
wins, with B attacking in round 13 if necessary. With overtime enabled, a
6–6 tie starts a pair of rounds. B attacks in each odd round and A in each
even round until a team leads after a complete pair. If a tie lasts through
round 254 the server reuses round numbers starting at 13. Each team's
`MatchState` score remains a u16 and keeps counting past seven.

### Survival (M91 and M144, protocol 58)

Team A's `MatchState` score is the wave reached (0–32000). During play the
match timer reports seconds left in the break, zero during a wave. Revives
use the existing Use button (bit 12). Purchases use the Search & Destroy
codes above and the server accepts them only during a break.

Section 6 follows the rockets. The server sends it on a full snapshot or
whenever a field changes, including the recipient's money alone.

| Field in wire order | Type | Validation |
|---|---|---|
| wave | u16 | 0 before the first wave, then 1–32000 |
| remaining | u16 | living plus queued enemies, 0 before play, at most 4 + 2 × wave plus one boss every fifth wave (64005 maximum) |
| break_ticks | u16 | 0–1200 ticks until the next wave, 0 outside a break |
| down_mask | u16 | one bit per downed team A player in the current snapshot |
| boss_mask | u16 | zero or one visible team B slot, only on a fifth wave with enemies remaining |
| bleed_ticks, revive_ticks | two u16 per set down bit, in ascending slot order | 1–900 ticks to bleed out, 0–180 ticks of revive progress |
| money | u16 | recipient's funds, 0–16000 |
| reviving | u8 | slot of the casualty this recipient is helping (0–15 with positive revive progress), or 255 |

The revive timers are visible to teammates. Only a living team A recipient
can have a private Use target. Watchers, including a player following the
helper, see 255. The automatic solo rescue in Zombies fills the public
timer without claiming a Use target.

Both masks must fit the current presence mask and must be disjoint, even
when inherited from the baseline. A replacement clears the timers of any
slot absent from the new down mask.

### Zombies (M126–133 and M144, protocol 58)

Up to eight players join team A. The server maintains the horde in its
own pool of 64 entities. Team A's `MatchState` score is the round reached
(0–999), and during play the timer reports seconds left in the break
between rounds. Revives use the Use button, as in Survival. A solo
survivor can automatically revive once per run. The server advances the
same progress counter for 180 ticks. New arrivals during a run have the
alive flag clear and no points. At the next round the server sends
`PlayerRespawned` and sets their balance to the lowest on the team.

Section 6 uses the Survival layout. `wave` is the round
(0–999), `remaining` is the zombies still to kill this round (at most the
eight-player total for that round, or 64 if that is larger, since a server
measuring with `--zombie-crowd` keeps up to 64 up), `break_ticks` is 0–600, `boss_mask` is
zero, and the down mask may name only team A players. Money keeps its
Survival limit and stays at zero. Zombies uses a separate points balance.

After `reviving`, Zombies appends `repair_window` and `repair_ticks` (u8
each). Idle is exactly (255, 0). An active repair names window 0–15 with
fewer than six boards and 1–44 ticks held by this recipient. A completed
board at tick 45, a release or a switch to a different action clears the
hold. A revive and a repair cannot be active together. The receiver checks
the actor and board count after reconstructing the delta, including when
the wave or economy was inherited.

Section 9 comes after the wave and before the horde. It contains sixteen
u32 points totals in player ID order (0–9,999,999), a u16 mask of open
barriers (bit N opens barrier N), then sixteen u8 board counts in window
order (0–6). Unused slots start at zero. A changed section replaces the
entire previous one, so spending the last point or losing the last board
clears it even on a delta. Use is still an input button. The server resolves
the target, price and award using the map and the player's current pose.

Protocol 51 extends section 9 after the board counts with power (u8, 0 or
1), the active crate pad (u8, 0–15), paid draws at that pad (u8, 0–3)
and a u16 mask of modified player slots. Each set bit, in ascending order,
adds the player's u8 perk mask and u8 upgrade mask. Unlisted slots reset
both masks. At least one mask must be nonzero for each listed player,
and no players are listed while power is off. Hull, Ratchet, Relay, Pulse
and Hush occupy bits 0–4 in order. At most four may be set. Upgrades use
weapon slot bits, exclude the knife and must be allowed by the rules.
The recipient must own each of their upgrades. Validate health against the
reconstructed perks, even when a delta changes only one of the two.

Protocol 53 appends a u8 trap mask. Bits 0–3 are trap IDs, the rest
must be zero. In ascending ID order, each set bit adds active ticks
(u16, 0–360), cooldown ticks (u16, 0–1,800) and buyer (u8, 0–15 or 255).
Exactly one timer must be positive. Cooling traps require 255, and an
active trap loses its buyer on disconnect. Power must be on. Omitted
traps reset to idle. Next come pickup ticks (u16, 0–5,400), landed (u8,
0 or 1) and escaped players (u16, one bit per seat, at most eight).
A running timer or landing requires round 15 or later. Landing requires
a zero timer. The mask must be empty until landing. The server samples
feet in world-space boxes. Clients send only their ordinary Use input.

Section 10 replaces the boss and acid list. The high bit of the first
byte signals a live boss. The low seven bits count acid rows (0–16).
If present, the boss comes first. Its u16 serial must name the only
living boss in the reconstructed horde. Health is u16 in thousandths
(1–1,000). The u8 action and u8 ticks left match its state. Zero means
idle, with zero ticks. Charge (1) allows 1–60 ticks of wind-up or 1–45
ticks of travel. Slam (2) allows 1–48 ticks of wind-up. Open (3) means
1–90 ticks of recovery. A dying boss has no health bar.

Every acid row is three signed i16 coordinates in 1/64 m followed by a
u16 lifetime. The high bit distinguishes a landed pool (1–240 ticks)
from a flying projectile (1–120 ticks). Missing rows vanish immediately.
An empty section clears both hazards.

Section 8 reserves a row for the living boss, then prioritizes zombies within 30 m,
then those within 90 m that sit inside a 150° cone ahead of the viewer,
nearest first, at most 48. Rows arrive in strictly ascending serial order.

| Field in wire order | Type | Validation |
|---|---|---|
| head | u8 | bits 0–2 state (0 rising, 1 chasing, 2 winding up, 3 recovering, 4 dying, 5 climbing, 6 tearing boards, 7 boss charging), bits 3–5 kind (0 walker, 1 runner, 2 brute, 3 bloater, 4 spitter, 5 boss), bit 6 hit flash, bit 7 delta |
| serial | u16 | the zombie's id, nonzero and above the previous row's |
| position | 3 × i8 or 3 × i16 | feet in 1/64 m. With the delta bit, the change from the baseline row with the same serial; without it, absolute. A delta row needs a baseline row and must land inside ±512 m. |
| yaw | u8 | heading in 1/256 turns |

The server sends the delta form when every axis moved less than 128 units
since the baseline row, so a walking zombie costs 7 bytes and a new one 10.
A rising zombie's position already includes how far it is still below the
floor. Clients draw from these rows, interpolated like players, and test
their predicted shots against the same capsules.

`FireEvent` rays and `HitConfirm` name 254 for a zombie hit. A death caused
by a zombie, a bloater blast or acid reports kill source 5 and killer
255. A bloater burst uses GrenadeExploded with thrower 255.

Replay version 19 writes the starting round (u16, 1–999) and optional
measurement crowd size (u8, 0–64) after the checksum and before the
open door mask. Other modes require 1 and 0 respectively. House rules
remain part of the recording. Version 15 allows up to three teammates
within eight seats. The simulation restores late entry and tracks whether
the solo rescue has been spent. It replays the Use edges and holds
from inputs. Ownership, ammo, points, barriers, window boards, repair
progress, credit and the zombie's assigned window enter the checksum together with
kind, boss state, attack targets, active acid, power, perk purchase order,
upgrades and crate state. Version 16 also checks the active and cooldown
timers, trap owners, pickup timer, landing flag and individual escape mask.

## Versioning

Any wire change bumps `protocol_version`. No in-protocol backward
compatibility — both binaries ship together.

**"Ship together" is a deployment constraint, not just a slogan.** The client
is a static bundle on a CDN and the server is a container on someone's desk;
they are deployed by different mechanisms and nothing enforces the ordering.
A version bump that reaches only one of them turns every connection into
`ServerReject(VersionMismatch)`. Every bump since M29 has been in that position: M52's
10 → 11, M55's 11 → 12 (grenades), and M57's 12 → 13 (shot prediction).
`tools/server_autodeploy.sh` enforces exactly this and refuses to deploy
across a version gap.

There is one grace in the design: an unknown message *type* is rejected by
`read_message_type` rather than skipped, so a client that somehow saw a newer
message would drop it rather than misparse it. That is a safety net against
corruption, not a compatibility mechanism.

## WebRTC signalling (M19b): RtcOffer 17, RtcAnswer 18, RtcCandidate 19

The only messages the game layer never sees. They ride the WebSocket
connection; a router in front of `ServerGame` consumes them, because a
signalling message reaching the game would be counted as malformed and would
eventually kick the client.

| Field | Type | Notes |
|---|---|---|
| **RtcOffer** (client -> server) | | |
| sdp | long_str | u16 length prefix, <= 8192 |
| **RtcAnswer** (server -> client) | | |
| sdp | long_str | u16 length prefix, <= 8192 |
| **RtcCandidate** (both ways) | | |
| candidate | long_str | u16 length prefix, <= 512 |
| mid | str | u8 length prefix, <= 64 |

`long_str` is a u16-length-prefixed string, added for exactly this: an SDP is
a couple of kilobytes and `str()` caps at 255 bytes. Every other field on this
wire keeps its one-byte prefix, so a 300-byte player name stays impossible.

A hostile peer can claim 60 KB and send none; the reader rejects any length
past the caller's own limit rather than allocating on the claim.

## Text chat (M50): ChatSend 20, ChatMessage 21

| Field | Type | Notes |
|---|---|---|
| **ChatSend** (client -> server) | | |
| text | str | u8 length prefix, <= 120 bytes |
| **ChatMessage** (server -> recipients in the room) | | |
| sender | u8 | 0–15 for a player or 255 for a server announcement (M80) or spectator line (M94) |
| text | str | u8 length prefix, <= 120 bytes, already sanitized |

`ChatSend` carries **no sender field**. There is nothing to forge: the server
stamps the id of the connection the message arrived on. A client that could
name its own sender could put words in another player's mouth.

For spectator chat, the server prefixes filtered text with the spectator's
sanitized name, caps the entire line at 120 bytes and relays it only to
spectators in that room. Slash commands from spectators remain ordinary text.

Over-length is **rejected, not truncated** — `str(kMaxChatLength)` refuses a
length past the cap, so a hostile 200-byte message is dropped at the reader
rather than silently shortened.

`sanitize_chat()` then removes C0 controls and DEL. A newline is the one that
matters: it would let a single message forge a second line in the chat log
*and* in the server's own log, and an ESC could rewrite the terminal of
whoever is tailing `journalctl`. Bytes >= 0x80 are kept so accented names
survive, and truncation never splits a UTF-8 sequence.

## Shot prediction (M57, M120 and M111, protocol 54)

A suppressor limits delivery of the reliable `FireEvent` to its shooter
and listeners whose current viewpoint is within 25 m of the origin, inclusive.
Bots use the same hearing limit. Public spectators have no listening position
and receive no suppressed shots. The replay still records the shot for its
checksum. Unsuppressed gunfire retains the normal broadcast.

The client runs the shared weapon tick (`update_loadout`) on every command
it sends. It predicts the muzzle flash, sound, kick and ammunition count
immediately. It predicts bullet tracers and sparks for hitscan guns.
Knife attacks keep the hit ray for impact feedback and never draw a tracer.
Rocket flight starts on the first server confirmation, either a launch
event or a snapshot.

| Field | Type | Notes |
|---|---|---|
| **FireEvent** `input_sequence` | u32 | after `slot`. The shooter's command the server fired on. The shooter's client pairs the echo with its own prediction of that command (`ShotLedger`, tolerance ±3) and skips the visuals it already drew; an echo matching nothing is drawn in full. Also the pellet seed: `pellet_seed(input_sequence, shooter, pellet)` in `rng.h`, so predicted pellets fly where the server's do |
| **FireEvent** `parts` | 4 × u8 | after all rays, the attachments on the firing slot in ClassChoice order |
| **FireEvent** `stab` | u8 | after the four parts. 1 for a heavy knife stab, 0 for all other attacks. Only slot 4 accepts 1. |
| **WeaponStatus** `input_sequence` | u32 | after `cooking`. The newest input whose weapon tick the loadout below includes — not `last_processed_input`, because the grenade button sends a status before that tick has run |
| `switch_remaining_seconds` | f32 | 0–60, else the message is rejected |
| per weapon, `kMaxWeapons` (8) times | | |
| · ammo | u8 | |
| · cooldown_seconds | f32 | 0–60 |
| · reload_remaining_seconds | f32 | 0–60 |
| · trigger_was_held | u8 | 0 or 1 |

The client snaps its predicted loadout to the status and replays every input
it sent after `input_sequence` through the same tick (`reconcile_loadout`),
exactly as movement reconciles against a snapshot. The timers are
range-checked because the client *runs* them: a NaN or absurd cooldown would
not crash anything, it would leave a gun that never fires again.

### Recoil and hit confirmation (M61, protocol 16)

After the last weapon slot, `WeaponStatus` carries these fields once per
loadout. The client uses them to resume the same recoil pattern and aim
transition on the next input.

| Field | Type | Validation |
|---|---|---|
| recoil yaw | f32 | −1 to 1 radians |
| recoil pitch | f32 | −1 to 1 radians |
| consecutive shots | u8 | 0–32 |
| idle time | f32 | 0–60 seconds |
| aim-down-sights fraction | f32 | 0–1 |
| tactical | u8 | 0 empty, 1 smoke, 2 flash |
| quickdraw | u8 | 0 or 1 |
| owned | u8 | any valid Snapshot weapon mask, must include the raised slot |
| zombie_perks | u8 | bits 0–4, up to four, zero outside Zombies |
| upgrades | u8 | owned slots except the knife, zero outside Zombies |
| active_class | 12 × u8 | the same validated class as the current life's snapshot |

The reliable correction carries both gun builds so the owner derives
magazine capacity and recoil before replaying unacknowledged inputs, even
if the first snapshot after respawn has yet to arrive.

The two Zombies bytes from protocol 51 let an owner replay inputs using the new
magazine capacity, reload time and fire rate when a purchase confirmation
arrives before its corresponding snapshot.

Protocol 29 includes Quickdraw and weapon ownership in the reliable
correction so the client can replay pending inputs with the right switch
and aim timing even if the first snapshot of a new life is lost. Protocol
30 also accepts Gun Game's single weapon. With unrestricted gear a mask without a knife can only
come from Gun Game and requires Quickdraw, grenades, cooking and tactical
to be zero. A knife alone is also legal in Search and Infected. The pistol
and knife together can be a Search purchase or the One in the Chamber loadout.
Only the snapshot carries a mode, so it enforces the mode-specific masks.

The server sends `HitConfirm` reliably to the shooter. The first u8 selects
the marker and sound (0 body, 1 headshot, 2 kill). The second u8 identifies
the victim (0–15), or 254 for a zombie (M126). A lethal hit takes precedence over its hit zone. The
client waits for this message before showing the marker.

## Death recap (M140, protocol 56)

The server sends one reliable `DeathRecap` to the victim only. The public
`PlayerDied` packet stays unchanged. The recap contains no position or
direction and never subscribes the victim to the killer’s health.

| Field | Type | Meaning |
| --- | --- | --- |
| killer | u8 | player 0–15, or 255 for a non-player cause |
| source | u8 | same 0–5 values as PlayerDied. Zombie requires killer 255 |
| weapon | u8 | slot 0–7 for a weapon kill, zero for all other sources |
| dealt | f32 | HP the victim took from the killer |
| received | f32 | HP the victim lost to this killer |
| health | f32 | killer HP at the lethal hit, 0–225 |

Damage counts actual HP loss during the two players’ overlapping lives.
It excludes armour absorption, overkill and hits involving other players.
Healing can push the totals above starting HP. Each total is finite and
saturates at 65,535. A self-kill records zero dealt and zero health.
Killer 255 also requires zero dealt and zero health. The victim freezes
the name at receipt and clears the recap on respawn, including a new
round, or when leaving the match.

## Warmup, results and voting (M67, protocol 21)

The first payload byte of `MatchState` is the phase. Values are 0 for
warmup, 1 for play and 2 for the 20-second results and voting period.
Series use the agreed map order and hold the final results until the
creator starts another match or series.

`MatchSummary` freezes names and stats together so a disconnect or a
reused player slot cannot change the results. Fields appear in this order.

| Field | Type | Validation |
|---|---|---|
| winner | u8 | player ID in FFA, Gun Game or One in the Chamber, otherwise team 0–1, 255 for a draw |
| count | u8 | 0–16 rows |
| per row, id | u8 | unique, 0–15 |
| name | str | 1–16 bytes |
| team | u8 | 0–1 |
| kills, deaths, assists | 3 × u16 | match totals |
| damage, shots fired, shots hit | 3 × u32 | hits ≤ shots |
| objective score | u16 | final rung (1–8) in Gun Game, otherwise match total |
| longest life | u32 | ticks at 60 Hz |
| after the rows, most damage, best accuracy, most objectives | 3 × u8 | row ids, or 255 for no award. Accuracy requires at least 20 shots |
| landed | u8 | 0 or 1, set even for an empty pickup |
| escaped players | u16 | At most eight bits naming team A rows. Zero before landing. When landed, team A wins if any bit is set, team B otherwise. Only named players receive win credit. |

`VoteTally` begins with a u8 count of 1–3 distinct map and mode pairs.
Each entry contains a map path (str, 1–64 bytes), mode (u8, 0–12) and
vote count (u8). The total cannot exceed sixteen. Entry zero is next in the
rotation and wins ties and empty ballots.

`VoteCast` carries a single u8 from 0 to 2. The server checks that this
option is on the open ballot and uses the sending connection to identify
the player. A later vote replaces that player's earlier choice.

## Tactical grenades (M68, protocol 22)

Grenade kinds use a u8. Values are 0 frag, 1 smoke and 2 flash. The tactical
byte in `WeaponStatus` follows aim progress, with 0 for an empty slot.
The frag count remains separate.

`GrenadeState` starts with a u8 count of up to 32 live grenades. Each
entry carries id (u8), thrower (u8 player id or 255), position (3 × f32)
and kind. A reliable `GrenadeExploded` carries a single such entry followed
by the u32 server tick at detonation. Clients use the burst tick and
position to animate smoke without per-tick cloud updates. Late joiners
receive a burst with the original tick for each active cloud.

`Flashed` carries a single finite f32 from 0 to 1. The server computes
each player's intensity independently and sends it only to that player.

## Play of the Game (M70, extended in M120, protocol 43)

The server sends one reliable `Highlight` before `MatchSummary` when the
match has a qualifying kill. It uses clip-relative 60 Hz ticks. The
client can skip playback without changing the server's end timer.

| Field in wire order | Encoding | Limits |
|---|---|---|
| hero, score, duration | u8, u32, u16 | hero must have a track, positive score, 1–480 ticks |
| track count | u8 | 1–16 |
| each track's id, name, team, sample count | u8, str, u8, u8 | unique id 0–15, 1–16 bytes, team 0 or 1, 1–160 samples |
| each sample's tick, feet, yaw, pitch, flags, weapon | u16, 3×f32, i16, i16, u8, u8 | strictly increasing ticks per track, same quantized yaw and pitch as a remote snapshot player, snapshot pose flags (bits 0–4 only), slot 0–7 |
| event count | u8 | 0–64 |
| each event's tick, actor, victim, weapon, from, to | u16, u8, u8, u8, 3×f32, 3×f32 | nondecreasing ticks, actor has a track, victim is a different tracked player or 255 for an attack, slot 0–7 |
| each event's stab flag | u8 | 1 for a heavy knife attack (slot 4, victim 255), 0 for all other attacks and all kills |

Every tick lies between zero and duration inclusive. Attacks and kills can
share a tick. At maximum size, the clip uses 10 fixed bytes, 16 tracks of
20 + 160 × 20 bytes and 64 events of 30 bytes. All floats must be finite.

## Proximity voice (M77, protocol 24)

| Field in wire order | Encoding | Limits |
|---|---|---|
| **VoiceFrame** speaker | u8 | 255 on upload, 0–15 on relay |
| sequence | u16 | per speaker, wraps from 65535 to 0 |
| length | u8 | 1–100 bytes, exactly the remaining payload |
| audio | length bytes | one binary Opus packet, 20 ms at 48 kHz mono, target 20 kbit/s |
| **VoiceMute** speaker | u8 | player slot 0–15 |
| muted | u8 | 1 to mute, 0 to unmute |

The server checks the frame envelope, requires 255 on upload and stamps
the sender's slot from the connection. Clients decode the audio. Teammates
can hear each other across the map. Everyone else, including opponents in
free-for-all, must be within 20 m in three dimensions. Distance is inclusive.
Muted speakers stay muted through map rotation. Disconnecting either player
clears the mute for that pair.

Each sender has a 640-byte budget that refills by 64 bytes per tick
(3840 bytes/s). A frame costs its full wire size with a 48-byte minimum.
Each listener receives up to three simultaneous speakers. A speaker holds a
slot for 12 ticks (200 ms) after the latest relay. Muting or disconnecting
releases the slot immediately.

## Pings and quick callouts (M86, protocol 31)

| Field in wire order | Encoding | Accepted values |
|---|---|---|
| **PingRequest** callout | u8 | 0 automatic, 1 Enemy here, 2 Defend here, 3 Need help, 4 On my way |
| **Ping** player | u8 | sender's slot, 0–15 |
| callout | u8 | same choices as PingRequest |
| kind | u8 | 0 location, 1 enemy, 2 pickup, 3 objective |
| position | 3 × f32 | finite world coordinates x, y, z |

Both messages require an exact length. The server identifies the sender
from the connection and casts an 80 m ray from their eye along their latest
view. A callout selects the wording only. Even “Enemy here” requires a
visible opponent to produce an enemy marker. An enemy ping carries a
single sighting with no target ID or subsequent position updates.

Only living players in team modes can ping during warmup or play. The
server ignores requests while blinded or during a Search & Destroy round
result. Each sender can have three active markers and make three requests
in any 300 ticks. A miss counts as a request and produces no message.
The server sends the result to the sender and their teammates. Enemy
markers last 180 ticks (3 s) and all others last 480 ticks (8 s).
An admin mute blocks requests at the server. A local mute hides incoming
pings from that player for that listener.
