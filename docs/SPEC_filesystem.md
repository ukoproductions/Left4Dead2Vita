# The game's filesystem and the converter's output (task 16a)

Tags as in `docs/PLAN_faithful_port.md`:
- **[Data]** files in the user's install;
- **[SDK]** the public Source SDK 2013, read and not copied;
- **[Bin]** facts from the install's binaries (`engine.dll` here);
- **[Obs]** observed in the running game;
- **[Ours]** our choice;
- **[Pending]** to be confirmed from the game itself.

## 1. Search paths

- **[Data]** `left4dead2/gameinfo.txt`, `GameInfo/FileSystem/SearchPaths`. On L4D2 the `Game`
  paths, highest priority first, are:
  1. `update`
  2. `left4dead2_dlc3`
  3. `left4dead2_dlc2`
  4. `left4dead2_dlc1`
  5. `|gameinfo_path|.` (= `left4dead2`)
  6. `hl2`
- **[SDK]** For a file looked up by relative path, the first search path that has it wins.
  Keys can combine path IDs with `+` (`Game+Mod`). The engine adds language paths
  `<dir>_<language>` ahead of each `Game` path; with English there are none.
- **[Obs]** The game's console command `path` on the user's PC (2026-12-03) confirms the order
  above. It also shows:
  - each `Game` path except `update` and `hl2` has a `GAMEBIN` path `<dir>/bin` just before it;
  - `MOD`, `DEFAULT_WRITE_PATH` and `LOGDIR` are `left4dead2` (the gameinfo folder), not the
    first `Game` path;
  - `AUDIO` lists the same folders as `Game`, without `hl2`;
  - `PLATFORM` is `platform/` and `EXECUTABLE_PATH` is `bin/` at the install root.
- **[Obs]** `show_addon_load_order` at the main menu lists the five `pak01_dir.vpk` files in the
  same order as their search paths.
- **[Data]** In the install, each of the five folders holds one VPK set, `pak01_dir.vpk` plus its
  numbered archives, and `hl2` holds none.
- **[Data]** Some content is loose, not in the VPKs:
  - all 62 maps (`maps/*.bsp`) with their `.nav` and `.lmp`;
  - 26,719 sounds (`sound/**/*.wav`);
  - 30,029 choreography scenes (`*.vcd`);
  - configs, fonts and videos.
- **[Pending]** Within one search path, whether its VPK or its loose files come first. Neither
  `path` nor `show_addon_load_order` shows it (`path` lists folders only). Until confirmed: loose
  files first ([Ours], as the converter has done so far). A conflict between the two is
  reported in the manifest, so the choice is visible.

## 2. Add-ons

- **[Bin]** `engine.dll` looks for add-ons as:
  - `addons/*.vpk`;
  - `addons/workshop/<id>.vpk` (format `workshop\%llu.vpk`);
  - folders `addons/<name>/` with an `addoninfo.txt` (format `%s%s\%s\%s` with
    `addoninfo.txt`).

  It reads `addonlist.txt` (a KeyValues block `AddonList`). It mounts add-ons into the `GAME`
  path ID, and has the console commands `update_addon_paths`, `unload_all_addons`,
  `show_addon_load_order` and `show_addon_metadata`.
- **[Bin]** Per add-on it reads `addoninfo.txt` (metadata) and collects `missions/*.txt` and
  `modes/*.txt` (the strings `CONTENT: (%s)`, `MISSION: %s (%s)`, `MODE: %s (%s)`).
- **[Data]** `left4dead2/addonlist.txt`: one `"<file>" "<0|1>"` pair per add-on, file names
  relative to `addons/` with a backslash (`"workshop\3260067578.vpk" "1"`). `1` is enabled.
- **[Obs]** Add-ons override the base game: a file in an enabled add-on replaces the same path
  in every base search path.
- **[Pending]** The order between add-ons when two have the same file. At the main menu
  `show_addon_load_order` listed no add-ons (the same log has "Unable to enumerate user's
  subscribed files!"), so it needs running again with add-ons mounted, for example after loading
  a map. Until confirmed ([Ours]):
  - add-ons in `addonlist.txt` order, the first listed having the highest priority;
  - add-ons present but not listed come after, in name order, and count as enabled ([Obs]: new
    subscriptions start enabled).

## 3. What the converter does with each file (task 16a)

The converter mounts the install as above and writes one folder, `l4d2vita/`, to be copied to
`ux0:data/` on the Vita:

```
l4d2vita/
  gameinfo.txt                 copied byte for byte from left4dead2/
  addonlist.txt                copied byte for byte
  game/<search path>/...       e.g. game/update/..., game/left4dead2/..., one per Game path
  addons/<add-on>/...          e.g. addons/workshop/3260067578/..., addons/mymod/...
  convert_manifest.txt         every file, its source and what was done with it
```

- **[Ours]** Each search path and add-on keeps its own folder, so the Vita can apply the game's
  own priority rules, and switch add-ons on and off, without converting again (task 16c).
- **[Ours]** Each path keeps the game's relative path, lower-cased as the engine compares paths
  ([SDK] the filesystem is case-insensitive on Windows).

What happens to each file type:

| Action | Types | Why |
|---|---|---|
| **copy** (byte for byte) | `txt res nut cfg vdf lst vmt vcd image manifest rad dict ttf vfont vfe`; `raw` (colour-correction tables), `dat` (compiled captions), `tbl` (VScript save tables), `ekv scr rc` (configs), `vbf` (bitmap fonts) | Text, scripts and data the Vita reads in the game's own format. |
| **pending, then converted** | `bsp lmp nav ain` → 16b-2 (maps); `mdl vvd vtx phy ani` → models; `vtf` → textures; `wav mp3` → sound; `pcf` → particles; `bik` → video | Heavy binaries that get a Vita-ready form in their own task. Listed in the manifest until then. |
| **excluded** | `nuc` (user decision: not decrypted); `dll exe so dylib` (program code, never copied); `vcs` (compiled Direct3D shaders, no use on the Vita GPU); `bak tmp log mdmp` | |
| **unhandled** | anything else | Listed in the manifest, so nothing is dropped silently. |

- **[Ours]** The base game's folders `addons/`, `downloads/` and `bin/` are not walked as part
  of a search path. Add-ons are mounted separately; downloads are a server cache.
- [Ours] A disabled add-on is converted as well, into its own folder, so it can be switched on
  in `addonlist.txt` without converting again.
