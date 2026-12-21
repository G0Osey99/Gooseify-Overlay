# Gooseify

An in-game Hypixel overlay for Minecraft 1.8.9. `Gooseify.exe` injects `gooseify.dll` into the running game. The DLL draws a Dear ImGui menu and a stats table (Bed Wars, SkyWars and Duels) over the game. It works on vanilla, OptiFine, Forge, Lunar and Badlion without a mod loader. See [docs/SPEC.md](docs/SPEC.md) for the design and roadmap.

> **Heads-up:** injecting a DLL into the game is the same technique cheat clients use. Lunar's and Badlion's anticheats, or Hypixel's Watchdog, may flag it. Test on an alt account first.

## What you need

Already on this PC: Git, a JDK (only its `jni.h` is used) and Node.

Still to install, in PowerShell (the first one takes a while and asks for admin):

```powershell
winget install -e --id Microsoft.VisualStudio.2022.BuildTools --override "--passive --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

```powershell
winget install -e --id Kitware.CMake
```

Open a new terminal afterwards so `cmake` is on your PATH.

## Build

```powershell
cmake -B build -A x64
```

```powershell
cmake --build build --config Release
```

The first configure downloads ImGui, MinHook and nlohmann/json. The output goes to `build\Release\`: `Gooseify.exe` and `gooseify.dll`.

Unit tests (chat and sidebar parsing, trap matching, star levels, quest resets, each blacklist service's reply format, and the stats cache, tag services, encounters, notes, `/gs`, party invites, config and auto requeue against a made-up network):

```powershell
ctest --test-dir build -C Release --output-on-failure
```

The version comes from `git describe` and is refreshed on every build. It shows in the log's first line and on the menu's About page. Tag a commit (`git tag v0.6.0`) to get a readable version instead of a commit hash.

GitHub Actions (`.github/workflows/build.yml`) builds Release on every push and pull request, runs the tests, and uploads a zip with the exe, the DLL, its symbols, the README and the licenses.

To check a UI change without the game, the preview renderer draws every screen with sample data into PNG files. It builds on macOS, Linux and Windows (CI uploads its pictures as the `ui-preview` artifact):

```bash
cmake -S tools/preview -B build-preview
cmake --build build-preview
build-preview/gooseify_preview .
```

The look is explained in [docs/DESIGN.md](docs/DESIGN.md). Gooseify carries the Inter font (SIL Open Font License) and Lucide icons (ISC); their licenses are in `assets/fonts`.

## Run

1. Start Minecraft 1.8.9 and join Hypixel.
2. Run `build\Release\Gooseify.exe`. It finds the game window and injects the DLL.
3. Press **Right Shift** to open the menu, paste your Hypixel API key (from developer.hypixel.net) into the *Get started* card and click **Save**. Services then says whether the key works.
4. In a Bed Wars, SkyWars or Duels lobby, type `/who`. The overlay fills in as players load.

**Unload Gooseify** in the menu removes it from the game, so you can rebuild and inject again without restarting Minecraft.

The log, config, Session Stats, encounters, notes, stats cache and ImGui layout live in `%LOCALAPPDATA%\Gooseify\`. Files are written to a temporary file first and then swapped in, so a crash mid-save can't corrupt them. `config.json` carries a version number, and settings from older Gooseify versions are carried over when they're renamed.

Players' stats are kept in `stats_cache.json` for 30 minutes, so re-injecting doesn't look the whole lobby up again. **Clear stats cache** in the menu empties it. API keys in `config.json` are encrypted by Windows for your account (DPAPI), so a copied config doesn't give them away, and on another PC they have to be entered again. If Hypixel refuses your key, lookups pause and the overlay says so once, until you save a new key (or for 10 minutes). Gooseify follows Hypixel's rate-limit headers: when the current window has no requests left, lookups wait for it to reset instead of being refused.

## In-game features (M4, in progress)

- **Modes:** Gooseify reads the mode from the sidebar and switches with it. SkyWars shows stars, KDR, WLR and wins; Duels shows your duel type's title, wins, WLR and best winstreak (all duels together if the type isn't known). Each mode has its own columns, order and colour steps under **Overlay**. The generator timers, trap alert, live counting from chat, quests and auto requeue are Bed Wars only.
- **Player tables:** the overlay and Gooseify's tab list share one set of columns. On the Overlay page, click a column to show or hide it and drag it to reorder, separately for each table (also BBLR, finals, wins and beds; Seen in the overlay, HP in the tab list). Players are grouped by team with a stripe in the team's colour and the team's letter, or sorted by FKDR, stars or tagged players first; your own row is bold. *Compact rows* tightens both tables; windows under 720p get compact rows and leave out Finals, Wins, Beds and BBLR. The four FKDR and star steps where the colour changes are adjustable. A player still loading shows placeholder bars, a nick shows a *Nick* badge and sorts ahead of known players, and a failed lookup says why, with a retry button while the menu is open. When Hypixel or Mojang is down for a moment, players keep loading while Gooseify tries again after 2 and 4 seconds; only then does the row say so, and it keeps trying. Names nobody looks up (hubs and pregame lobbies) show `-`. In team modes a line above the overlay's table gives each team's average FKDR, strongest first (FKDR and stars together), with your own team underlined. Once everyone's stats are in, the strongest team gets a trophy. The line above it is the lobby at a glance: average stars and FKDR, and how many players are tagged or nicked, without counting you (*Lobby summary* on the Overlay page).
- **Your own notes:** mark a player *Avoid* or *Good teammate*, or just write something. Right-click their row in the overlay while the menu is open, or use the menu's **Notes** page. The note shows as your own tag in the overlay, the tab list and chat, and a player you marked *Avoid* sets off the tagged-player notification. Notes are kept in `notes.json` on this computer only, and follow a player's account through name changes.
- **Lookup command:** type `/gs <name>` in the game's chat for a player's stats card: the current mode's figures, tags, your note and earlier games together. Only you see it, and nothing is sent to the server. It needs the game's own chat; where Gooseify can't read the chat box (see Mappings below), the command goes to Hypixel, which says it doesn't know it.
- **Party invites:** when someone invites you to a party, their Bed Wars stats, tags and your note go in your chat and in a notification. Set a minimum FKDR or stars on the Alerts page to skip the notification for anyone under it. Gooseify never accepts or declines an invite. This needs game chat too.
- **Overlay key:** on the Overlay page, pick a key that shows and hides the overlay in game, by pressing it or only while it's held. *Hide during games* puts the overlay away a few seconds after a game starts; the key brings it back.
- **Nicks:** in a game, Gooseify takes each player's UUID from the tab list. One that isn't a real account's, or that belongs to another name, is a nick, even when the nick matches somebody's real name. Who is behind a nick is never shown or looked for.
- **Tab list:** three modes on the menu's Overlay page. **Gooseify** (default) replaces the game's list while you hold the player-list key with Gooseify's own: skin heads, team-coloured names, HP, stars, FKDR, MFKDR, WLR, winstreak, ping and blacklist tags, with the server's header and footer. It's drawn by Gooseify rather than the client, so it looks the same on any launcher (client badges such as Lunar's icon aren't shown). To keep the client's own list from showing too (Lunar draws its own), Gooseify unbinds the player-list key while its list is in use and watches the key itself. The binding is put back whenever a screen is open, while F3 is held, when the game closes and on unload, so options.txt is never saved without it; if it ever were, Gooseify keeps the real key in its config and repairs the binding the next time it loads. While the key is unbound, Controls shows it as NONE only if you look at it outside a screen, which can't happen. **Size** scales it. **Game's own + stars and FKDR** keeps the client's list and adds `[stars✫]` and FKDR to each name, as before. **Game's own** leaves it alone.
- **Services:** the menu's Services page takes a personal key for each extra service. Each is looked up by UUID after Hypixel has found the player, so nicks are never sent anywhere.
  - **Urchin (Coral):** blacklist tags, and MFKDR from Urchin's monthly stats (can be turned off).
  - **Xadia:** blacklist tags. **Verified reports only** hides public reports nobody has verified yet; otherwise they're shown dimmed.
  - **Watcher:** blacklist tags. Entries without evidence are dimmed.
  - **Bordic:** off until you turn it on, since it sends Bordic the UUID of every player Gooseify looks up (settings from before this was opt-in are kept). No key needed. The tab list's PING column shows the player's average ping on the latest day Bordic recorded (Hypixel sends everyone's ping as 1, so the game's own value is useless there); `-` when Bordic has none. When a player hides their winstreak on Hypixel, Bordic's figure is shown instead (`~` when it's an estimate). With an optional key from Vega's Discord bot, Bordic's Cubelify tags are added to the TAGS column (this works with the switch off too; the UUIDs then go to Bordic for the tags) (which tags depends on the key's settings in Vega). Bordic's nick lookup is deliberately not used.
  - In the TAGS column, `...` means a service hasn't answered yet and `?` that one couldn't (hover to see which); an empty cell means none of them had a tag.
  - Tags show as coloured letters in the overlay and the tab list; hover with the menu open to see the service, tag and reason. The tab also shows how many lookups worked or failed, and the last error (for example a refused key).
- **Session Stats:** your own numbers since the session started, for the mode you're in (SkyWars and Duels show KDR, WLR, kills and wins). It carries on if you re-inject within 2 hours (saved in `session.json`) (games, FKDR / WLR / BBLR against your overall, finals, wins, beds). It refreshes 5 s after you're eliminated, a game ends or you change servers, and every 90 s. Final kills, final deaths, beds broken and beds lost are also counted live from chat during a game, so they show up immediately. When Hypixel saves the game, its numbers take over without counting anything twice, and 90 s after a game they replace the live count, so a miscounted final doesn't stay. Wins and losses come from the API only. **Reset session** (in the window, while the menu is open) starts over. Dreams still count for now.
- **Chat tags:** player chat lines (all chat, party, guild, DMs) get a colour-coded `[FKDR]` (KDR in SkyWars, WLR in Duels) or `[NICK]` in front. Anyone not yet looked up is fetched first, and the tag appears when their stats arrive (up to 20 s). In pregame lobbies Hypixel scrambles the names in public chat, so only party, guild and direct messages get a tag there. While you're scrolled up in chat, tags wait so your scroll position isn't reset.
- **Party detector:** when several players join the pregame lobby in the same game tick, they came in as a party (two can be a coincidence, so a pair is a *possible* party). Gooseify says so in chat (`Party of 4 joined (11/16)`, or `Your party of 3 joined`), and the overlay lists this lobby's parties. Hypixel scrambles names in pregame join lines, so it can tell you how big a party is but not who's in it. A party already in the lobby before you arrived can't be seen this way. This needs game chat: it doesn't work when Gooseify is reading latest.log.
- **No /who needed:** Gooseify reads the sidebar to tell a hub, a pregame lobby and a game apart, and its title to know the mode. Once a game starts, the overlay fills from the tab list by itself. In pregame lobbies Hypixel scrambles names, so the list fills at game start, or right away if you `/who`. Going back to a hub empties it. The Debug page (turn on *Developer tools* in About) shows the current place.
- **Encounters:** every game (from the tab list, or a `/who`) records the players with you (once per game) and the mode in `encounters.json`. The overlay's **Seen** column shows how many earlier games you've had with each player (orange from 3), and the menu's **History** page lists everyone with search and last/first seen.
- **NPCs:** Hypixel's lobby NPCs (shown as `[NPC] Name`, or, in hubs, fake players with version-2 UUIDs) are left out of Gooseify's tab list and never looked up. A game also lists its shop NPCs for its first seconds, under random names; they have no team, so once teams are given out Gooseify leaves out anyone who hasn't had one. Lookups only ever start from game tab lists, chat and `/who`, so hub NPCs cost nothing.
- **Tag legend:** under Gooseify's tab list, one entry for each kind of tag on screen (badge, service and meaning). Bordic's ping and language tags are left out; its playtime-gap tag (e.g. `19d`, how long the account was away) and `SL` (safelisted) are kept.
- **Menu look:** the menu uses the same dark panels as the HUDs, Segoe UI Semibold, and Hypixel aqua for what's selected.
- **Faster tab list:** the list is read in the background once a second, so it's there the moment you press Tab, with skins already loading. In a game, lookups start as soon as Hypixel swaps the scrambled pregame names for real ones, instead of waiting 3 s.
- **HUD look:** every HUD is the same component: a header with an icon, rows, and a line saying what will appear when there's nothing yet. **HUD size** on the HUDs page scales them all. While the menu is open, a HUD with nothing live to show draws sample data (marked "Sample"), so a setting's effect shows right away.
- **HUD editor:** *Edit layout* on the HUDs page dims the game and shows every HUD with sample data. Drag them; they snap to the screen edges, the centre and each other (hold Alt to place freely), with guide lines. Each HUD is anchored to its nearest screen corner, so it keeps its place when the window size changes, and has its own size, opacity and *Reset position*, in a small panel that opens beside the selected HUD, stays on screen and hides while you drag. **Layout profiles**: *Default*, *Minimal* and *Streaming* are built in, and the current arrangement can be saved under a name. Positions from before the editor (imgui.ini) are kept.

## Extras (M5, in progress)

- **Game HUD:** in Bed Wars games, the diamond and emerald generator timers (tier and seconds to the next spawn, read from the floating text above the generators; the server only sends that text near a generator, so once you walk away the timer keeps counting from the last reading, shown dim with `~`) and your own active potion effects with time left.
- **Notifications:** pop-ups, set up on the menu's Alerts page (seconds on screen, which kinds). Move the Notifications box in the HUD editor to where they should appear; they stack away from the nearest screen edge and slide in (unless *Reduce motion* is on). Kinds: a party joining your lobby; a player in your lobby with a warning tag from a service (verified reports only) or your own *Avoid*, once per server; your bed destroyed; your trap set off, or Mining Fatigue from walking into an enemy trap; Speed, Strength, Jump Boost or Invisibility 5 seconds from running out; someone inviting you to their party. A trap going off is read from the on-screen title as well as chat, during games only, and the alert names the trap when the text does (It's a Trap!, Counter-Offensive, Alarm, Miner Fatigue). Buying a trap doesn't count. Chat lines and titles that mention a trap are still logged, to check the match against Hypixel's wording.
- **Quests:** your Bed Wars daily and weekly quests and how far along each is (`2/3`, `done`, `not started`), shown in lobbies and hidden during games. Turn it off under **Overlay**. The quest list comes from Hypixel's public quest resource, and your progress from the lookup Session Stats already makes, so it costs no extra Hypixel requests. Dailies reset at midnight Eastern time and weeklies on Thursday night.
- **Automation** (menu tab of the same name; everything is off until you turn it on):
  - **AutoGG / AutoGL:** says `gg` when a game ends (on the `1st Killer` line of the summary) and `glhf` when it starts, once per game, in all chat (`/ac`). The text can be changed; text that starts with `/` is sent as a command.
  - **Auto requeue:** `/play`s the same mode again a few seconds after the game ends, or as soon as you're eliminated if you turn that on (in a party, that can pull the others out of a game they're still playing). Gooseify learns the mode by sending `/locraw` when you join a Bed Wars server and hides the answer from chat. That needs game chat, so it doesn't work when Gooseify is reading latest.log. Opening the menu cancels a pending requeue.
  - Gooseify sends at most one line a second.
- Tab stats, chat tags and Session Stats can be turned off under **Overlay** in the menu.

## How it reads the game (M3)

- **Chat** comes straight from the game's chat list through JNI. `latest.log` is only a fallback, for games whose names aren't in the mapping table yet. The **Debug** tab shows which one is in use.
- **The menu:** a sidebar of pages (Overlay, HUDs, Alerts, Automation; Services, Notes, History; Appearance, About) and a search box that finds a setting on any page. Every setting has a line saying what it does. The menu key can be changed on the About page (click it, press the new key; Esc cancels; the game's own keys, such as W, Space or E, are refused). Tab and the arrow keys move through the menu, Space or Enter uses a control. Esc leaves a text field first (what you typed stays), then clears the search, then leaves the HUD editor, and only then closes the menu. It fades and rises in; *Reduce motion* (Appearance) turns off that and every other animation. *Menu size* (Appearance) scales only the menu, separately from Minecraft's GUI scale and the HUD size, and the menu always shrinks to fit the window (even the default 854 x 480). While the menu is open the mouse pointer is always shown and free: Windows' own cursor, or one Gooseify draws if the game has hidden it.
- **Opening the menu** in game also opens an empty game screen, so the mouse is free on every launcher. **Right Shift** or **Esc** closes it.
- **F2 screenshots** include the overlay. Gooseify also draws into the game's own framebuffer.
- **Debug → Mappings** lists every Minecraft class and member Gooseify looked up, as ok or MISS. Supported: MCP names (Lunar), SRG names (Forge) and Notch names (vanilla and OptiFine, the obfuscated ones; taken from MCP's 1.8.9 mapping file). Badlion still falls back to `latest.log`.

## If the game crashes

- Gooseify catches errors in its own threads and per-frame work, logs them as `error in …: … (recovered)` in `%LOCALAPPDATA%\Gooseify\gooseify.log`, and carries on.
- If something still gets to a fatal error, the log gets a `FATAL:` line with a stack of `module+0xoffset` frames. Before rebuilding, turn the `gooseify_….dll+0x…` frames into function names:

  ```powershell
  .\tools\symbolize.ps1 0x37ab0 0xa1f7d
  ```

  Windows' own crash record (Event Viewer → Application, event 1000) gives a "Fault offset" that works the same way.
- Unload logs each step (`unload: game layer`, `… window hook`, `… JVM`, `… render hook`, `… stopping threads`), so the last step logged is where it stopped.

## License

MIT; see [LICENSE](LICENSE). Dear ImGui, MinHook and nlohmann/json are fetched at build time under their own licenses.
