# Multiplayer plan (2026-12-17)

The user's request: ad hoc (LAN) multiplayer in its place in the original menu, then online
play. **All networking code is our own.** The original networking (the public Source SDK 2013's
game-side code, engine.dll facts) is read only to see how things are laid out. It is not copied,
and its wire format is not reproduced. A remote code execution flaw was found in the Source
engine's handling of joining games and parties, and nothing of that code path comes across.

User decisions (2026-12-17):
- Online: **Direct IP first.** On home Wi-Fi it needs no setup. Over the internet the host
  forwards one UDP port. A lobby/relay server may come later.
- (2026-12-25) **Online lobbies, with the players' own Vitas as the servers:** somebody opens a lobby, others see it in a
  list and join. No server of ours. See "How players find each other" below.
- First milestone: **co-op.** 2 to 4 human survivors in Campaign, Realism, Survival and the co-op
  mutations, with bots filling the empty slots. Versus (humans as Special Infected) comes after.
- Testing: two or more real Vitas (ad hoc and online between real hardware).

## Where it goes in the menu ([Data] resource/ui/l4d360ui)

| The game (360 build) | Ours |
| --- | --- |
| mainmenu.res BtnGameModes: X on a mode opens its flyout (CampaignFlyout.res, RealismFlyout...). | The same: X on a mode opens its flyout. |
| Flyout: Quick Match (`QuickMatch_coop`), Single Player (`SoloPlay_coop`), Custom Match (`CustomMatch_coop`), Play with Friends (`FriendsMatch_coop`). | Quick Match joins a public game of that mode, or opens one (1.0.0). Play with Friends lists the games found, public or on the LAN. Single Player is today's path. Custom Match (Play Online) opens the create screen. |
| gamesettings_coopcreate.res: Mission, Difficulty, Game Access (DropDownGameAccess.res: Invite Only, Friends Only, Public, **System Link Game** `GameNetwork_lan`), Server Type, Create Lobby. | Mission, Chapter, Difficulty, **Game Access**: "System Link Game" is ad hoc. **Public** is seen by everyone who looks for a game (1.0.0), and can be joined by its address as well. The friends and invite entries need a service and stay disabled. Then Create Lobby. |
| Joining a System Link game: the found games list (systemlinksearchresults.res, "SYSTEM LINK GAMES FOUND", FoundGames.res). | Play with Friends' place lists the games found: in the public table (1.0.0), by ad hoc or by LAN beacons, plus **Join by address** [Ours] (the Vita's text input dialog) for Direct IP. |
| gamelobby.res: the lobby (players, settings, start). | The lobby, after gamelobby.res. |

The 360 build's strings say "System Link". On Wi-Fi the game's own unconditioned LAN strings fit
better ("Play on LAN", "LAN GAMES FOUND", "Start a game on the local network."). Which label to
show is left for the menu step.

## Security rules (all [Ours], from the request)

- **No code or files cross the network.** Clients load only their own converted data. The host
  sends a map *name*, which is accepted only if it is in the client's own map list. No scripts,
  no VScript text, no file transfer, no downloads, no "custom content".
- Every read is bounds-checked. A reader that runs past its end, or meets a value outside its
  fixed range, fails the whole packet, and the packet is dropped. No allocation is sized from
  the network. Counts are clamped by compile-time maximums.
- No reassembly of fragments. Every message fits one datagram (at most 1200 bytes).
- Strings are length-capped, printable UTF-8 only, and never used as format strings or paths.
- The handshake carries the protocol version and a magic number. Connecting needs a challenge
  cookie the host derives from the sender's address and a per-run secret, so spoofed addresses
  can't take slots, and bad packets cost the host almost nothing.
- Per-address rate limits; a fixed player count; idle connections time out.
- Fuzz tests run on the PC: random and mutated packets into every decoder, with
  AddressSanitizer and UBSan.

## How players find each other over the internet (1.0.0)

Code: `source/net/dht.*` (the table), `source/net/online.*` (hosts and seekers), `source/app/multiplayer.cpp`.
Sources: bittorrent.org/beps, numbers 5, 42 and 43 **[BEP n]**. What is not marked is **[Ours]**.

**The meeting place.** There is no server of ours. BitTorrent's distributed table (the "mainline DHT") **[BEP 5]** is a public notebook
kept by millions of computers: whoever knows a key can write "I am here" under it, and read who else did. Entries last up to
about an hour. We use nothing else of BitTorrent: no files, no torrents.

- **Two keys,** one for hosts and one for seekers, made from a fixed text and our protocol number. So only Vitas of the same protocol
  meet, and the keys say nothing about a player.
- **We only read and write entries.** We never answer other computers' questions, and say so in every packet (`ro` = 1 **[BEP 43]**).
  Our number in the table goes with the outside address **[BEP 42]**.
- **Where to begin:** four well-known computers (router.bittorrent.com and router.utorrent.com 6881, dht.transmissionbt.com 6881,
  dht.libtorrent.org 25401), asked only for the way and never told what we look for; and up to 32 computers remembered from last time
  (`ux0:data/l4d2vita/online.dat`).

**A host** is written down under "hosts", and asks every 4 s who looks for games. To each new seeker it sends a **knock** (8 bytes, no content) at
0, 1 and 3 s, then every 25 s. That opens the host's own router for that player.

**A seeker** is written down under "seekers", asks every 4 s for hosts, and sends each one the same query as on the LAN. The answer puts the game on the list,
with its ping. Joining, the lobby and the game then go straight from Vita to Vita over the same socket. Once a game is joined or started, the
table is left alone.

**Quick Match** looks for 14 to 24 s (3 to 7 s without the internet), takes the fullest and then nearest open game of the mode, and
otherwise opens a public lobby of its own. The time is drawn by lot, so that of two players who start together one gives up first and hosts.

**Routers.** Most home routers let the two meet without any setting. Two *strict* ones (each shows a different port to everybody it talks to) cannot meet;
one strict router is fine unless the other one also checks ports. The lobby says so when its own router is strict. There is no relay, and we don't ask
routers to open ports (UPnP).

**Limits, against misuse:** at most 20 questions a second to the table, 12 at once, one computer per address. Only answers that match a random 32-bit number *and* the address that was
asked count. Private, loopback and reserved addresses and ports below 1024 are refused, so false entries can't point a Vita at
somebody's home network. At most 64 people are kept, and knocks are 5 a second at most: a table full of false entries costs 423 packets (15 KB) a minute (measured in a test).

**Privacy.** Whoever plays online shows their internet address: in the public table for up to about an hour, and to the players they meet. So:
- the game asks before the first use after each start, and says exactly that; "No, only this Wi-Fi" keeps everything at home;
- addresses are never shown on the screen (names are), except the host's own Wi-Fi address for friends in the same house;
- nothing else is sent to the table: no name, no game, no map.

**The leader's settings (1.0.0).** [Data] gamelobby.res "EDIT GAME SETTINGS" opens gamesettings_coopedit.res: mission, chapter, difficulty, back. [Ours] The others are told when the leader comes back from it. "PERMISSIONS" opens
dropdownlobbygameaccess.res: Private Game and Public Game (Friends-Only needs a service). A private lobby leaves the public table and answers nobody who looks for games (`Lobby::listed`), so only who has the address gets in.
[Data] A LAN game's access can't be changed, and only the leader changes either.

**Kicking.** In the lobby the host can send a player away (right, choose, X twice). Whoever was kicked stays out of that lobby, by address, so
others in the same home do too.

**Tests.** `tests/host/online_test.cpp` builds an internet of its own: routers of every kind, lost packets, dead and lying computers. The list is
there after 4.3 s on average (10 % of packets lost, 30 % of the computers dead). **The real table has not been tried yet:** that puts the tester's home address in it, so it is the tester's to decide.

## Layout (the game's model, our code)

- **Client/server**, as Source is: the host simulates everything (the director, infected,
  specials, bots, entities and scripts). Clients send input commands (CUserCmd's role: command
  number, view angles, moves, buttons, weapon select). The host sends state snapshots.
- Tick: the host simulates at a fixed rate. L4D2's tickrate is 30 [Data: to confirm from
  engine.dll before use].
- Clients predict their own movement (the shared player::update) and correct to the host's.
  Other entities are interpolated about 100 ms behind (cl_interp 0.1 [SDK]).
- Lag compensation for the clients' hitscan [SDK layout, later].
- Remote humans take the bots' survivor slots. A survivor body is driven by network input
  instead of the bot brain, and a bot takes it back when its player leaves.

## Where it stands (1.0.0)

- Steps 1 to 3: 0.59.0 to 0.59.2. Step 4: 0.61.0 to 0.62.8. Played on two Vitas over the home network with
  0.61 and 0.62. The ad hoc link has not been seen working, and nothing since 0.65.0 has been played on two Vitas.
- Online lobbies: written, and tried with two copies of Vita3K on one PC, which met through a small stand-in for the public table.
- The protocol is version 13, so every Vita needs the same build. What is still different from the game is in
  `KNOWN_ISSUES.md`.

## Steps

1. **Net core** (`source/net`, host-testable). This step:
   - the wire codec (bounds-checked writer/reader, quantised floats and angles);
   - packet header, sequence/ack and a reliable-ordered message queue with resends;
   - the handshake (challenge, version check, slots, rejections), keepalive, timeouts, disconnect;
   - lobby state (players, names, characters, settings);
   - discovery beacons;
   - a transport interface with an in-memory transport (loss, reorder) for tests;
   - tests: round trips, fuzzing, delivery under loss.
2. **Vita transports.** The UDP socket (sceNet) for Direct IP and LAN. The ad hoc link: the
   Vita's ad hoc P2P datagram sockets (SCE_NET_SOCK_DGRAM_P2P, sceNetCtlAdhoc). How the Vita
   joins an ad hoc group is [Est] until it is tried on two Vitas.
3. **Menu**: mode flyouts, Custom Match's create screen with Game Access, the found games
   list, Join by address, the lobby. Two Vitas meet in the lobby (a hardware checkpoint).
4. **In game**: input commands up, snapshots down; remote survivors in the bot slots; client
   prediction and interpolation; map changes and transitions together; disconnects.
5. **Online lobbies** (1.0.0): the public table, the list, Quick Match, kicking.
6. **Later**: lag compensation, joining a running game, a relay for strict routers, friends and invites, Versus (playable Special
   Infected).
