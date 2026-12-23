# Gooseify Overlay

> This is the original overlay. Gooseify is now a whole client with these features built in: [G0Osey99/Gooseify](https://github.com/G0Osey99/Gooseify).

An in-game Hypixel overlay for Minecraft 1.8.9. `Gooseify.exe` injects `gooseify.dll` into the running game. The DLL draws a Dear ImGui menu and a stats table (Bed Wars, SkyWars and Duels) over the game. It works on vanilla, OptiFine, Forge and Lunar without a mod loader. On Badlion, whose names for the game's code Gooseify doesn't know, only the overlay from `/who` and the features that need nothing but chat lines work. See [docs/SPEC.md](docs/SPEC.md) for the design and roadmap.

> Gooseify is not affiliated with or endorsed by Hypixel.

> **Heads-up:** injecting a DLL into the game is the same technique cheat clients use. Lunar's and Badlion's anticheats, or Hypixel's Watchdog, may flag it. Test on an alt account first.

## Install

1. Download the newest zip from [Releases](https://github.com/G0Osey99/Gooseify-Overlay/releases) and unzip all of it into a folder of its own.
2. Open Minecraft 1.8.9 (Lunar, Forge, OptiFine or vanilla, on 64-bit Java).
3. Run `Gooseify.exe`. Windows warns that it doesn't know the publisher, because the files aren't signed: *More info*, then *Run anyway*. Virus scanners may object as well.
4. Click **Inject** next to your game, or turn on **Auto-inject** and it happens by itself.
5. Press **Right Shift** in the game and paste your Hypixel API key into the *Get started* card.

> **About your API key:** Hypixel advises players not to put their key into public mods. Gooseify needs one for stats. It's stored encrypted on your PC and only sent to Hypixel. Without one you get no stats or tags; the rest still works.

Gooseify is in beta: what's published so far hasn't been checked in a real game.

## What you need to build it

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

Tests: the pure parts (parsing, star levels, colours, HUD placement); the stats cache, tag services, encounters, notes, `/gs`, invites and config against a made-up network; chat, AutoGG, AutoGL and requeue; the sidebar, tab list, generators, effects and titles against a stand-in for the game's Java side; Session Stats and quests; and requests against a small server of their own. None of them needs the game:

```powershell
ctest --test-dir build -C Release --output-on-failure --parallel 4
```

`python3 tools/check_mappings.py` checks every Minecraft name in `core/game/mappings.h` against MCP's public list for 1.8.9 (it downloads the list).

`tools/smoke.ps1` runs the real launcher and DLL against a stand-in for the game: inject, unload, inject again, auto-inject. It only runs on a PC where Gooseify was never used, such as CI's.

To publish a version, write its notes in `docs/releases/<tag>.md` and push the tag (`v0.9.0-beta.1`). GitHub Actions builds, tests and publishes it; a tag with `-beta` becomes a pre-release.

The version comes from `git describe` and is refreshed on every build. It shows in the log's first line and on the menu's About page. Between releases it names the last one and how many commits came after it.

GitHub Actions (`.github/workflows/build.yml`) builds Release on every push and pull request, runs the tests and the name check, and uploads a zip with the exe, the DLL, its symbols, the README and the licences of everything inside.

To check a UI change without the game, the preview renderer draws every screen with sample data into PNG files. It builds on macOS, Linux and Windows (CI uploads its pictures as the `ui-preview` artifact, at 854 x 480, 1280 x 720 and 1920 x 1080). It fails if HUDs cover each other:

```bash
cmake -S tools/preview -B build-preview
cmake --build build-preview
build-preview/gooseify_preview . 1280 720
```

The look is explained in [docs/DESIGN.md](docs/DESIGN.md). Gooseify carries the Inter font (SIL Open Font License) and Lucide icons (ISC); their licenses are in `assets/fonts`.

## Run

1. Start Minecraft 1.8.9 and join Hypixel.
2. Run `build\Release\Gooseify.exe` and click **Inject**. It can be done while the game is still starting: Gooseify keeps looking until the game is there.
3. Press **Right Shift** to open the menu, paste your Hypixel API key (from developer.hypixel.net) into the *Get started* card and click **Save**. The card says whether the key works. A development key stops working after a while; a personal key, which you apply for on the same site, doesn't. If you change the menu key (About page), the message in chat names the new one.
4. In a Bed Wars, SkyWars or Duels lobby, type `/who`. The overlay fills in as players load.

**Unload**, in the launcher or on the menu's About page, removes it from the game, so you can rebuild and inject again without restarting Minecraft.

### The launcher

- It lists every open Minecraft and says why one can't be used (another version, 32-bit Java, a game run as administrator).
- **Auto-inject** loads Gooseify into every 1.8.9 that opens while the launcher runs, after a wait you can set. Each game gets it once, so one you unload stays unloaded. Games whose title doesn't say 1.8.9 are left for you to start.
- **Keep running when closed** leaves it by the clock; **Start with Windows** opens it there. Both are off until you turn them on.
- `Gooseify.exe --inject` injects into the one open game without a window. Its exit code is 0 if Gooseify is loaded.
- Its settings are in `launcher.json`, next to the others.

**Updates:** the launcher and the menu ask GitHub once per start whether there's a newer version, and say so. Nothing about you is sent, nothing is downloaded, and it can be turned off in both. Betas are only offered to betas.

The log, config, Session Stats, encounters, notes, stats cache and ImGui layout live in `%LOCALAPPDATA%\Gooseify\`. Files are written to a temporary file first and then swapped in, so a crash mid-save can't corrupt them. If settings or notes can't be saved, the menu says so and offers to try again. `config.json` carries a version number, and settings from older Gooseify versions are carried over when they're renamed.

Players' stats are kept in `stats_cache.json` for 2 hours, so meeting them again or re-injecting doesn't ask Hypixel again. Nicks and blacklist tags are checked again after 30 minutes. *Stats cache* on the About page empties it. API keys in `config.json` are encrypted by Windows for your account (DPAPI), so a copied config doesn't give them away, and on another PC they have to be entered again. If Hypixel refuses your key, lookups pause and the overlay says so once, until you save a new key (or for 10 minutes). Gooseify follows Hypixel's rate-limit headers: when the current window has no requests left, lookups wait for it to reset instead of being refused.

## In-game features

- **Modes:** Gooseify reads the mode from the sidebar and switches with it. SkyWars shows stars, KDR, WLR and wins; Duels shows your duel type's title, wins, WLR and best winstreak (all duels together if the type isn't known). Each mode has its own columns, order and colour steps under **Overlay**. The generator timers, trap alert, live counting from chat, quests and auto requeue are Bed Wars only.
- **Player tables:** the overlay and Gooseify's tab list share one set of columns. On the Overlay page, click a column to show or hide it and drag it to reorder, separately for each table (also BBLR, finals, wins and beds; Seen in the overlay, HP in the tab list). Players are grouped by team with a stripe in the team's colour and the team's letter, or sorted by FKDR, stars or tagged players first; your own row is bold. *Compact rows* tightens both tables; windows under 720p get compact rows and leave out Finals, Wins, Beds and BBLR. Stars look as they do on Hypixel, brackets and gradients included (`[1184✪]`): Bed Wars by prestige, SkyWars exactly as Hypixel sends it. The four steps where FKDR changes colour are adjustable. A player still loading shows placeholder bars, a nick shows a *Nick* badge and sorts ahead of known players, and a failed lookup says why, with a retry button while the menu is open. When Hypixel or Mojang is down for a moment, players keep loading while Gooseify tries again after 2 and 4 seconds; only then does the row say so, and it keeps trying. Names nobody looks up (hubs and pregame lobbies) show `-`. In team modes a line above the overlay's table gives each team's average FKDR, strongest first (FKDR and stars together), with your own team underlined. Once everyone's stats are in, the strongest team gets a trophy. The line above it is the lobby at a glance: average stars and FKDR, and how many players are tagged or nicked, without counting you (*Lobby summary* on the Overlay page).
- **Your own notes:** mark a player *Avoid* or *Good teammate*, or just write something. Right-click their row in the overlay while the menu is open, or use the menu's **Notes** page. The note shows as your own tag in the overlay, the tab list and chat, and a player you marked *Avoid* sets off the tagged-player notification. Notes are kept in `notes.json` on this computer only, and follow a player's account through name changes.
- **Lookup command:** type `/gs <name>` in the game's chat for a player's stats card: the current mode's figures, tags, your note and earlier games together. Only you see it, and nothing is sent to the server. It needs the game's own chat; where Gooseify can't read the chat box (see Mappings below), the command goes to Hypixel, which says it doesn't know it.
- **Backup:** the menu's History page saves your notes and encounters as one file in `backups\`, and restores one from there: of two notes on a player the newer stays, and no game counts twice.
- **In a Bed Wars game:** the overlay's Teams line shows whose bed still stands and how many players are left without one. Eliminated players are crossed out, players about to respawn have a countdown (in the tab list too), and your party is marked.
- **Bed Wars stats for this mode:** *This mode* on the Overlay page switches FKDR, WLR and the rest to solo, doubles, 3s or 4s, whichever you're playing. *Short overlay* leaves only names with their tags, stars and the main ratio.
- **Stats in chat, when you want them:** of whoever says your name, and of your opponent when a 1v1 starts. Both are off until you turn them on. Pointing at a chat tag shows the player's stats, and each tag's service and reason.
- **Party invites:** when someone invites you to a party, their Bed Wars stats, tags and your note go in your chat and in a notification. Set a minimum FKDR or stars on the Alerts page to skip the notification for anyone under it. Gooseify never accepts or declines an invite. This needs game chat too.
- **Overlay key:** on the Overlay page, pick a key that shows and hides the overlay in game, by pressing it or only while it's held. *Hide during games* puts the overlay away a few seconds after a game starts; the key brings it back.
- **Nicks:** in a game, Gooseify takes each player's UUID from the tab list. One that isn't a real account's, or that belongs to another name, is a nick, even when the nick matches somebody's real name. Who is behind a nick is never shown or looked for.
- **Tab list:** three modes on the menu's Overlay page. **Gooseify** (default) replaces the game's list while you hold the player-list key with Gooseify's own: skin heads, team-coloured names, HP, stars, FKDR, MFKDR, WLR, winstreak, ping and blacklist tags, with the server's header and footer. It's drawn by Gooseify rather than the client, so it looks the same on any launcher (client badges such as Lunar's icon aren't shown). To keep the client's own list from showing too (Lunar draws its own), Gooseify unbinds the player-list key while its list is in use and watches the key itself. The binding is put back whenever a screen is open, while F3 is held, when the game closes and on unload, so options.txt is never saved without it; if it ever were, Gooseify keeps the real key in its config and repairs the binding the next time it loads. While the key is unbound, Controls shows it as NONE only if you look at it outside a screen, which can't happen. **Size** scales it. **Game's own + stars and FKDR** keeps the client's list and adds `[stars✫]` and FKDR to each name, as before. **Game's own** leaves it alone.
- **Services:** the menu's Services page takes a personal key for each extra service. A line at the top of the page shows at a glance how each one is doing: working, checking, in trouble, refused, or not set up. It goes by the last answer; hover for more. Each is looked up by UUID after Hypixel has found the player, so nicks are never sent anywhere.
  - **Urchin (Coral):** blacklist tags, and MFKDR from Urchin's monthly stats (can be turned off).
  - **Xadia:** blacklist tags. **Verified reports only** hides public reports nobody has verified yet; otherwise they're shown with a question mark (`BC?`).
  - **Watcher:** blacklist tags. Entries without evidence get a question mark too.
  - **Bordic:** off until you turn it on, since it sends Bordic the UUID of every player Gooseify looks up (settings from before this was opt-in are kept). No key needed. The tab list's PING column shows the player's average ping on the latest day Bordic recorded (Hypixel sends everyone's ping as 1, so the game's own value is useless there); `-` when Bordic has none. When a player hides their winstreak on Hypixel, Bordic's figure is shown instead (`~` when it's an estimate). With an optional key from Vega's Discord bot, Bordic's Cubelify tags are added to the TAGS column (this works with the switch off too; the UUIDs then go to Bordic for the tags) (which tags depends on the key's settings in Vega). Bordic's nick lookup is deliberately not used.
  - In the TAGS column, `...` means a service hasn't answered yet and `?` that one couldn't (hover to see which); an empty cell means none of them had a tag.
  - Tags show as coloured letters in the overlay and the tab list; hover with the menu open to see the service, tag and reason. The tab also shows how many lookups worked or failed, and the last error (for example a refused key).
- **Session Stats:** your own numbers since the session started, for the mode you're in (SkyWars and Duels show KDR, WLR, kills and wins). It carries on if you re-inject within 2 hours (saved in `session.json`) (games, FKDR / WLR / BBLR against your overall, finals, wins, beds). It refreshes 5 s after you're eliminated, a game ends or you change servers, and every 90 s. Final kills, final deaths, beds broken and beds lost are also counted live from chat during a game, so they show up immediately. When Hypixel saves the game, its numbers take over without counting anything twice, and 90 s after a game they replace the live count, so a miscounted final doesn't stay. Wins and losses come from the API only. Turning *Session stats* off on the **HUDs** page stops these requests too. (Hypixel's API policy says not to track sessions this way.) **Reset session** (in the window, while the menu is open) starts over. Dreams and private games don't count, and it says so while you're in one. On the HUDs page you can choose which figures show, add the average game time, and compare with this month instead of overall (needs an Urchin key, FKDR only).
- **Chat tags:** in pregame lobbies and games, and in party, guild and direct messages anywhere, player chat lines get a colour-coded `[FKDR]` (KDR in SkyWars, WLR in Duels) or `[NICK]` in front. Anyone not yet looked up is fetched first, and the tag appears when their stats arrive (up to 20 s). In pregame lobbies Hypixel scrambles the names in public chat, so only party, guild and direct messages get a tag there. While you're scrolled up in chat, tags wait so your scroll position isn't reset.
- **Party detector:** when several players join the pregame lobby in the same game tick, they came in as a party (two can be a coincidence, so a pair is a *possible* party). Gooseify says so in chat (`Party of 4 joined (11/16)`, or `Your party of 3 joined`), and the overlay lists this lobby's parties. Hypixel scrambles names in pregame join lines, so it can tell you how big a party is but not who's in it. A party already in the lobby before you arrived can't be seen this way. This needs game chat: it doesn't work when Gooseify is reading latest.log.
- **No /who needed:** Gooseify reads the sidebar to tell a hub, a pregame lobby and a game apart, and its title to know the mode. Once a game starts, the overlay fills from the tab list by itself. In pregame lobbies Hypixel scrambles names, so the list fills at game start, or right away if you `/who`. Going back to a hub empties it. The Debug page (turn on *Developer tools* in About) shows the current place. Gooseify only reads Hypixel in English, and says so in chat if it's set to another language.
- **Encounters:** every game (from the tab list, or a `/who`) records the players with you (once per game) and the mode in `encounters.json`. The overlay's **Seen** column shows how many earlier games you've had with each player (orange from 3), and the menu's **History** page lists everyone with search and last/first seen.
- **NPCs:** Hypixel's lobby NPCs (shown as `[NPC] Name`, or, in hubs, fake players with version-2 UUIDs) are left out of Gooseify's tab list and never looked up. A game also lists its shop NPCs for its first seconds, under random names; they have no team, so once teams are given out Gooseify leaves out anyone who hasn't had one. Lookups only ever start from game tab lists, chat and `/who`, so hub NPCs cost nothing.
- **Tag legend:** under Gooseify's tab list, one entry for each kind of tag on screen (badge, service and meaning). Bordic's ping and language tags are left out; its playtime-gap tag (e.g. `19d`, how long the account was away) and `SL` (safelisted) are kept.
- **Themes:** the Appearance page has three presets (*Gooseify Dark*, *Midnight*, *Hypixel*), your own accent colour, and colours that don't rely on telling red from green. A theme can be copied as text and pasted on another PC. The font is Inter, carried inside the DLL.
- **Faster tab list:** the list is read in the background once a second, so it's there the moment you press Tab, with skins already loading. In a game, lookups start as soon as Hypixel swaps the scrambled pregame names for real ones, usually within half a second, and up to six players are looked up at once.
- **HUD look:** every HUD is the same component: a header with an icon, rows, and a line saying what will appear when there's nothing yet. **HUD size** on the HUDs page scales them all. While the menu is open, a HUD with nothing live to show draws sample data (marked "Sample"), so a setting's effect shows right away.
- **HUD editor:** *Edit layout* on the HUDs page dims the game and shows every HUD with sample data. Drag them; they snap to the screen edges, the centre and each other (hold Alt to place freely), with guide lines. Each HUD is anchored to its nearest screen corner, so it keeps its place when the window size changes, and has its own size, opacity and *Reset position*, in a small panel that opens beside the selected HUD, stays on screen and hides while you drag. **Layout profiles**: *Default*, *Minimal* and *Streaming* are built in, and the current arrangement can be saved under a name. Applying, replacing or deleting one can be undone. HUDs you haven't moved make way for each other, so they don't overlap in a small window or a full lobby. Positions from before the editor (imgui.ini) are kept.

## Extras

- **Game HUD:** in Bed Wars games, the diamond and emerald generator timers (tier and seconds to the next spawn, read from the floating text above the generators; the server only sends that text near a generator, so once you walk away the timer keeps counting from the last reading, shown dim with `~`) and your own active potion effects with time left, Magic Milk included. It also shows the next event (Diamond II to Game End) with the game's time, and your kills, final kills and beds this game, counted from chat.
- **Notifications:** pop-ups, set up on the menu's Alerts page (seconds on screen, which kinds). Move the Notifications box in the HUD editor to where they should appear; they stack away from the nearest screen edge and slide in (unless *Reduce motion* is on). Kinds: a party joining your lobby; a player in your lobby with a warning tag from a service (verified reports only) or your own *Avoid*, once per server; your bed destroyed; your trap set off, or Mining Fatigue or Blindness from walking into an enemy trap; Speed, Strength, Jump Boost or Invisibility 5 seconds from running out; someone inviting you to their party. Off until you turn them on: another team's bed destroyed, and low arrows (5 or none, while you carry a bow) or Magic Milk about to end. Every kind can also play Windows' notification sound. A trap going off is read from the on-screen title as well as chat, during games only, and the alert names the trap when the text does (It's a Trap!, Counter-Offensive, Alarm, Miner Fatigue). Buying a trap doesn't count. Chat lines and titles that mention a trap are still logged, to check the match against Hypixel's wording.
- **Quests:** your Bed Wars daily and weekly quests and how far along each is (`2/3`, `done`, `not started`), shown in lobbies and hidden during games. Turn it off on the **HUDs** page; it only works while Session Stats is on. The quest list comes from Hypixel's public quest resource, and your progress from the lookup Session Stats already makes, so it costs no extra Hypixel requests. Dailies reset at midnight Eastern time and weeklies on Thursday night.
- **Automation** (menu page of the same name; everything is off until you turn it on):
  - **AutoGG / AutoGL:** says `gg` when a game ends and `glhf` when it starts, once per game, in Bed Wars, SkyWars and Duels. The text goes to everyone. The text can be changed; text that starts with `/` is sent as a command.
  - **Auto requeue** (Bed Wars only)**:** `/play`s the same mode again a few seconds after the game ends, or as soon as you're eliminated if you turn that on (in a party, that can pull the others out of a game they're still playing). Gooseify learns the mode by sending `/locraw` when you join a Bed Wars server and hides the answer from chat. That needs game chat, so it doesn't work when Gooseify is reading latest.log. Opening the menu cancels a pending requeue.
  - Gooseify sends at most one line a second.
- The overlay, the tab list and chat tags are set on the **Overlay** page; Session Stats, the Game HUD and Quests on the **HUDs** page.

## How it reads the game

- **Chat** comes straight from the game's chat list through JNI. `latest.log` is only a fallback, for games whose names aren't in the mapping table yet. The **Debug** page shows which one is in use.
- **The menu:** a sidebar of pages (Overlay, HUDs, Alerts, Automation; Services, Notes, History; Appearance, About) and a search box that finds a setting on any page. Every setting has a line saying what it does. The menu key can be changed on the About page (click it, press the new key; Esc cancels; the game's own keys, such as W, Space or E, are refused). Tab and the arrow keys move through the menu, Space or Enter uses a control. Esc leaves a text field first (what you typed stays), then clears the search, then leaves the HUD editor, and only then closes the menu. It fades and rises in; *Reduce motion* (Appearance) turns off that and every other animation. *Menu size* (Appearance) scales only the menu, separately from Minecraft's GUI scale and the HUD size, and the menu always shrinks to fit the window (even the default 854 x 480). While the menu is open the mouse pointer is always shown and free: Windows' own cursor, or one Gooseify draws if the game has hidden it.
- **Opening the menu** in game also opens an empty game screen, so the mouse is free on every launcher. The menu key (**Right Shift** unless you changed it) or **Esc** closes it. While you type in chat or a text field, Right Shift only makes capitals.
- **F2 screenshots** include the overlay. Gooseify also draws into the game's own framebuffer.
- **Jumpy, though the FPS is fine?** Debug → *Last minute* counts the slow frames and how many were Gooseify's doing. Each minute with slow frames also gets a `last minute:` line in the log. Debug → *Frame test* goes further: the next time Gooseify loads, it times the game before, with and after it (stand still for each), and writes `frame test` lines to the log.
- **Debug → Mappings** lists every Minecraft class and member Gooseify looked up, as ok or MISS. Supported: MCP names (Lunar), SRG names (Forge) and Notch names (vanilla and OptiFine, the obfuscated ones; taken from MCP's 1.8.9 mapping file). Badlion still falls back to `latest.log`.

## If the game crashes

- **Copy crash report**, in the launcher or on the menu's About page, puts what's needed for a [GitHub issue](https://github.com/G0Osey99/Gooseify-Overlay/issues) on your clipboard: the version, your launcher, the errors from the last two runs and the top of Java's own report. API keys, your Windows name, chat and players are left out, and nothing is uploaded.
- Gooseify catches errors in its own threads and per-frame work, logs them as `error in …: … (recovered)` in `%LOCALAPPDATA%\Gooseify\gooseify.log`, and carries on.
- If something still gets to a fatal error, the log gets a `FATAL:` line with a stack of `module+0xoffset` frames. Before rebuilding, turn the `gooseify.dll+0x…` frames into function names:

  ```powershell
  .\tools\symbolize.ps1 0x37ab0 0xa1f7d
  ```

  Windows' own crash record (Event Viewer → Application, event 1000) gives a "Fault offset" that works the same way.
- A native crash (a bad memory access and the like) in Gooseify's code, or in a library while Gooseify is calling it, leaves a `Native error` line with the offsets of our frames, which work with the same script. Java writes its own report, `hs_err_pid….log`, in the game's folder. A crash inside Java itself, or in memory we damaged earlier, is only in Java's report.
- Unload logs each step (`unload: game layer`, `… window hook`, `… JVM`, `… render hook`, `… stopping threads`), so the last step logged is where it stopped.

## License

MIT; see [LICENSE](LICENSE). Dear ImGui (MIT), MinHook (BSD 2-Clause) and nlohmann/json (MIT) are fetched at build time and built in, with the Inter font (OFL) and Lucide icons (ISC). The zip carries all their licences in `licenses`.
