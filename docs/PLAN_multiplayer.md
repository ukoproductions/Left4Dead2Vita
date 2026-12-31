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
| Flyout: Quick Match (`QuickMatch_coop`), Single Player (`SoloPlay_coop`), Custom Match (`CustomMatch_coop`), Play with Friends (`FriendsMatch_coop`). | Quick Match joins a public game of that mode, or opens one (1.0.0). Play with Friends lists that mode's games, public or on the LAN. Single Player is today's path. Custom Match (Play Online) lists the open lobbies of every mode, with Create Lobby below them (1.0.3; until then it opened the create screen at once). |
| gamesettings_coopcreate.res: Mission, Difficulty, Game Access (DropDownGameAccess.res: Invite Only, Friends Only, Public, **System Link Game** `GameNetwork_lan`), Server Type, Create Lobby. | Mission, Chapter, Difficulty, **Game Access**: "System Link Game" is ad hoc. **Public** is seen by everyone who looks for a game (1.0.0), and can be joined by its address as well. **Private** is for those who are invited (1.0.3). Friends Only stays disabled. Then Create Lobby. |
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

## How players find each other over the internet (1.0.1, 1.0.2)

Why it changed: the first real log of 1.0.0 showed that the public table (next section) works, but slowly and badly for this. Joining it took about
15 s, and it listed 36 addresses of which most were long gone. Halo CE Vita (github.com/ChupathingyCE/halo-ce-vita) found a way that works between
Vitas: public MQTT servers to find each other, then straight from Vita to Vita. We use that idea. Its messages and its code are not ours to take (it is
GPL-3.0-only) and were not taken, and its own servers are not used either.

Code: `source/net/meet.*` (hosts and seekers), `mqtt.*` (a small MQTT 5 client, **[MQTT n]**), `seal.*` (encryption), `online.*` (which way is used).

**The meeting places.** Some MQTT servers are open to everybody for trying things out: broker.hivemq.com, broker.emqx.io, test.mosquitto.org and
mqtt.eclipseprojects.io, all on port 1883. They pass short messages on by topic. All of them are used at the same time, so one that is down does not matter.
**[Obs, 2026-12-26]** HiveMQ and Mosquitto do all that is needed. EMQX's says that it keeps messages but only passes them on. Eclipse's did not answer.

- **A host** keeps a listing under `l4d2vita/1/g/<name>` on every server: the game as the list shows it, and a public key. It is said again every 30 s, and
  the server drops it when the host goes, at the latest 90 s after it was last heard of. `<name>` comes from the key, not from the player.
- **A server that keeps nothing** (1.0.2): the host asks for its own listing once more, which a server that keeps it must send again **[MQTT 3.8.4]**. If nothing comes within 2 s, the host listens to
  `l4d2vita/1/q/+` there. Everybody who comes asks under it who is open, twice, and the host says its listing again, once a second at most.
- **Who looks for a game** reads all listings at once, and writes to each host under `l4d2vita/1/h/<name>`: "I am at these addresses". The host answers
  under `l4d2vita/1/s/<name>` with its own.
- **Then both knock:** small packets to each other's addresses, for a few seconds. That opens the routers of both homes. From then on they talk straight to
  each other through the game's own socket. The servers see nothing of the lobby or the game.
- **The letters are sealed** (X25519, ChaCha20-Poly1305, SHA-256; checked against the standards' own examples in `seal_test`). Neither the servers nor others who listen
  can read the addresses in them. The listing (the host's name, campaign, players) is open, as every public game list is.
- **One's own outside address** is asked of two computers that tell it (**[RFC 8489]**, "STUN"): stun.l.google.com:19302 and stun.cloudflare.com:3478. If each sees another port, the
  router is strict (see "Routers" below).
- **Without any message server** for 7 s the public table is used, as in 1.0.0. It stays the second way because those servers promise nothing: Halo CE Vita's notes say that three of them were down for hours on one day in
  October 2026.

**A router that remembers a stranger's packet** (1.0.6, tested in the simulated internet only). A log of 2026-12-27 shows a player who could be joined by a friend, but could not join that
friend: the friend's answer came, and nothing after it. Some routers take a knock that arrives too early for a connection of its own, and then give the player's own packets another port. So both sides now send their first
knocks with a time to live too short to reach the other home (they still open one's own router), and a guest whose way stays shut tries once more from a second socket, which stays open as long as the game reached through it is played.

**Quick Match** (`source/net/quick.*`) waits 4 to 9 s once a message server has answered (by lot, so that of two who start together one hosts), and takes the best game that fits.
For two who press it at nearly the same moment the lot is not enough: a new lobby takes up to a second or so to get onto the other one's list. So (1.0.2) the lobby it opens can be joined at once, but its owner still sees
"Searching for Game..." until it has been on the lists for 3 s. If there is another game that fits by then, one of the two closes their lobby and goes over: the one with the higher lobby number at once, the other one only if nobody has come after 2.5 s
(a lobby opened by hand, or by 1.0.1, never comes). Each lobby is gone to once, and four at most.

**Invites by PSN name (1.0.3).** The Vita's own invitations go through Sony's servers and need a game that Sony knows. Ours go through the same message servers as the search:

- **Who can be invited** (a player who has said yes to going online) listens under `l4d2vita/1/i/<box>`. `<box>` is the first half of the SHA-256 of a fixed text and the player's name in small letters: the servers see no names, but whoever knows a name can work it out.
- **The host** leaves a sealed letter there: who asks, which lobby, what is played. It is said again after 1.5 s (three times), then every 10 s, and every 15 s once the friend's game has answered that it has it. When the lobby closes it says so, and the question goes away.
- **Who presses Cross** goes to the lobby the way everybody does, by knocking. A private lobby is on no list, and answers only those its leader has invited.
- Measured in the simulated internet: an invite arrives after at most 0.3 s, and who accepts is in the lobby after at most 0.9 s. A friend who starts the game a minute and a half later has it after 10 s.

**Limits, against misuse:** 8 invites, 64 games and 64 people at most, 10 key calculations and 10 answers a second, 40 knocks a second. Packets over 2048 bytes are not taken, and a server that breaks a rule is hung up on.

**Privacy.** The message servers and the two STUN computers see the address one connects from, as every server does. The players one meets see it too. It is not written down anywhere for others to read, unless the
public table has to step in.

**Tests.** `online_test` has message servers, mirrors and routers of its own: the list is there after 1.0 s on average (the table: 4.4 s), also with one server dead or lying. In Vita3K two copies met through stand-in servers on
the same PC.

**On the real internet** (2026-12-26, one PC, under `l4d2vita/t/` instead of `l4d2vita/1/` so that no player saw it, and without the table):

| What | Result |
|---|---|
| The program's network code on the PC, all servers | on the list after 0.6 s, in the lobby at once |
| EMQX's server alone | 26.8 s with 1.0.1, 0.8 s with the change above |
| Two copies of the Vita program in Vita3K | met, and played c1m1_hotel together for 40 s; ping 44 ms |
| One lobby for 4 minutes, a new guest every 45 s | 6 of 6 in, each after 0.5 to 0.7 s; when the host's program died, its lobby left the list after 0.1 s |
| Two copies press Quick Match together | 1.0.1: both hosted, and never met. With the change below: both opened a lobby 0.04 s apart, one went over, and was in the other's 1.5 s after both had given up looking; then both played c1m1_hotel |

Both were behind the same router, so they met by their home addresses. Its router does not lead back in what is sent to its outer address, so **the way between two different homes is still only tested in the simulated internet.**

## Joining a game that is running (1.0.6)

- **From where:** the lists show running games as well ("In Game"), Quick Match takes a lobby before a running game, and the pause menu has Invite Friends. As in the original ([Bin] matchmaking.dll 0x100036a0,
  gameui.dll 0x10046745) nobody comes into a game whose finale has started, except in Survival and Scavenge.
- **How many:** as many as the mode takes ([Data] gamemodes.txt): four, but one in Last Man on Earth and Lone Gunman.
- **Who comes** takes over a bot, as in the original ([Bin] server.dll 0x1032b1a0): its place, health and things. Who comes back gets the survivor they had, if a bot has it. Who leaves is followed by a bot with their
  survivor and things (0x1032b6f0).
- **What the newcomer's Vita does:** it loads the map, gets everything that has happened in it since the round began (`GameMsg::Past`: the inputs of the map's entities, in order, and what became of the things), and runs its map
  ahead through that time. On the PC that is 2 ms or less a step.
- **Not told:** a long piece of the map's own music that already plays, and the flames of a molotov that already burns.

## Voices (1.0.6)

- **Speaking:** hold the lower left corner of the screen. In the lobby there is also START VOICE CHAT, which leaves the microphone open: 1.0.7 in the game as well, until it is stopped there or in the options. (In 1.0.6 it closed when the map
  began, and players thought that voices did not work in the game.)
- **An open microphone (1.0.7):** a block is sent when it is well above the room's own noise, and well above what the Vita's speakers send back into it (`voice::Gate`). The share that comes back is measured second by second; of the last minute's the least
  counts, for in that second nobody spoke, and never more than a quarter. [Ours]
- **The sound:** 16,000 samples a second in blocks of 16 ms, 103 bytes each, 6.4 kB a second for every speaker (`source/net/voice.h`; our own coder, no library). Every block stands alone, so a lost one is a gap of 16 ms.
- **The way:** to the host, who hands it on to the others (`kVoiceUp`, `kVoiceDown`), and not twice when lost.
- **Limits:** a block that is not exactly as long as it must be ends the connection. Any 103 bytes give 256 samples and nothing else. More than a voice can be is thrown away.
- **Privacy:** the microphone is open only while the corner is held or after the player opened it. Nothing is recorded or kept, and the choice to open it is not remembered. The voices are **not encrypted** on their way, like the rest of the game's packets.
- **Muting:** each player in the lobby's list; all voices in the options.
- **Tried:** real microphones in a lobby (1.0.6, by word and by a log). In the game only a melody in Vita3K.

## Who is held (1.0.7)

- **The host tells it** with each snapshot while there is something to tell, and for a second after that (`GameMsg::Holds`): for each survivor which infected holds it and how, or that it is thrown, lies there, gets up or stumbles, and since when.
- **A joined Vita shows it with the infected of the same moment** (`NetGame::show_holds`), so that a Jockey and the one he rides move as one. Its own survivor stands where the host has it between two snapshots (`place_self`), and the same code as on the
  host then sets the view from outside, the light and the pose.
- **It is not needed for the rules:** what a hold does to somebody is the host's to work out. A lost message is made good by the next one, 1.0.6 passes over it, and without one for half a second nobody is held.

## Two teams (1.1.0)

- **In the lobby** a player chooses "Infected" where the character goes (`net::kInfectedChoice`). The host puts whoever does so into the second team, the others into the first.
- **The host keeps the round** (`game/scavenge_round.*`, `versus_round.*`, `survival_goals.*`, `app/round_play.*`) and tells it to all (`GameMsg::Round`): the kind, the phase, the clock, who is in which team, the scores. A player tells the host their own best
  time and may ask for a team (`RoundAsk`).
- **Who plays the infected has no survivor.** Their body is one of the host's special infected, driven by them: they send where they are and look (`Cmd`, as a survivor's player does) and what they do (`PzAct`: come to life, use the ability, let go,
  claws, go beside the next survivor). The host checks each of these, works out what comes of it, and tells that player alone how they are (`PzSelf`).
- **While an ability moves the body** (a pounce, a charge) the host moves it, and the player's Vita follows.
- All three messages are bounded and fuzzed like the others.

## The second way: the public table (1.0.0)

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

**Quick Match** looks for 14 to 24 s in this table (3 to 7 s without the internet; there too it goes on looking for 3 s, by the home's broadcast), takes the fullest and then nearest open game of the mode, and
otherwise opens a public lobby of its own. The time is drawn by lot, so that of two players who start together one gives up first and hosts.

**Routers.** Most home routers let the two meet without any setting. Two *strict* ones (each shows a different port to everybody it talks to) cannot meet;
one strict router is fine unless the other one also checks ports. The lobby says so when its own router is strict. There is no relay, and we don't ask
routers to open ports (UPnP).

**Limits, against misuse:** at most 20 questions a second to the table, 12 at once, one computer per address. Only answers that match a random 32-bit number *and* the address that was
asked count. Private, loopback and reserved addresses and ports below 1024 are refused, so false entries can't point a Vita at
somebody's home network. At most 64 people are kept, and knocks are 5 a second at most: a table full of false entries costs 423 packets (15 KB) a minute (measured in a test).

**A search that ends too early (1.0.1).** Now and then a search met only dead computers and stopped with a handful of places known; the game then asked again only minutes later. One that ends with fewer than
eight is now repeated after 5, 10, 20 s and so on. In 160 simulated searches 3 hosts were not found before, none after.

**Privacy.** Whoever plays online by the table shows their internet address: in the table for up to about an hour, and to the players they meet. So:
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

## Where it stands (1.0.6)

- Steps 1 to 3: 0.59.0 to 0.59.2. Step 4: 0.61.0 to 0.62.8. Played on two Vitas over the home network with
  0.61 and 0.62. On 2026-12-26 four players were in one lobby and in the game, with 1.0.1 and 1.0.2 (by word, without a log); a log of 1.0.3 shows two homes playing two chapters together. The ad hoc link has not been seen working.
- Online lobbies: written, and tried with two copies of Vita3K on one PC, which met through the real message servers and through a stand-in for the public table. The table itself has been
  used from a Vita (the log of 1.0.0); the message servers too (the log of 1.0.3: a public lobby on three of them, three players who came to it).
- The protocol is version 14, so every Vita needs the same build (`kPlaysWith` in `source/app/main.cpp`: 1.0.1 to 1.0.5 count as one, and 1.0.6 begins a new one). What is still different from the game is in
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
5. **Online lobbies** (1.0.0): the public table, the list, Quick Match, kicking. (1.0.1): the message servers.
6. (1.0.3) invites, (1.0.6) voices, joining a running game. **Later**: lag compensation, a relay for strict routers.
7. (1.1.0) two teams: the infected as players.
