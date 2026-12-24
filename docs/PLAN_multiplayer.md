# Multiplayer plan (2026-12-17)

The user's request: ad hoc (LAN) multiplayer in its place in the original menu, then online
play. **All networking code is our own.** The original networking (the public Source SDK 2013's
game-side code, engine.dll facts) is read only to see how things are laid out. It is not copied,
and its wire format is not reproduced. A remote code execution flaw was found in the Source
engine's handling of joining games and parties, and nothing of that code path comes across.

User decisions (2026-12-17):
- Online: **Direct IP first.** On home Wi-Fi it needs no setup. Over the internet the host
  forwards one UDP port. A lobby/relay server may come later.
- First milestone: **co-op.** 2 to 4 human survivors in Campaign, Realism, Survival and the co-op
  mutations, with bots filling the empty slots. Versus (humans as Special Infected) comes after.
- Testing: two or more real Vitas (ad hoc and online between real hardware).

## Where it goes in the menu ([Data] resource/ui/l4d360ui)

| The game (360 build) | Ours |
| --- | --- |
| mainmenu.res BtnGameModes: X on a mode opens its flyout (CampaignFlyout.res, RealismFlyout...). | The same: X on a mode opens its flyout. |
| Flyout: Quick Match (`QuickMatch_coop`), Single Player (`SoloPlay_coop`), Custom Match (`CustomMatch_coop`), Play with Friends (`FriendsMatch_coop`). | Quick Match and Play with Friends need Xbox LIVE matchmaking. They are shown disabled until a lobby server exists. Single Player is today's path. Custom Match opens the create screen. |
| gamesettings_coopcreate.res: Mission, Difficulty, Game Access (DropDownGameAccess.res: Invite Only, Friends Only, Public, **System Link Game** `GameNetwork_lan`), Server Type, Create Lobby. | Mission, Chapter, Difficulty, **Game Access**: "System Link Game" is ad hoc. **Public** is Direct IP (the host listens on its UDP port). The friends and invite entries need a service and stay disabled. Then Create Lobby. |
| Joining a System Link game: the found games list (systemlinksearchresults.res, "SYSTEM LINK GAMES FOUND", FoundGames.res). | Play with Friends' place lists the games found by ad hoc and LAN beacons, plus **Join by address** [Ours] (the Vita's text input dialog) for Direct IP. |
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

## Where it stands (0.65.0)

- Steps 1 to 3: 0.59.0 to 0.59.2. Step 4: 0.61.0 to 0.62.8. Played on two Vitas over the home network with
  0.61 and 0.62. The ad hoc link has not been seen working, and 0.65.0 and 0.66.0 have not been played together.
- The protocol is version 9, so every Vita needs the same build. What is still different from the game is in
  `KNOWN_ISSUES.md`.
- Step 5 has not been started.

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
5. **Later**: lag compensation, a lobby/relay server, Versus (playable Special Infected).
