# Gooseify

An in-game Hypixel overlay for Minecraft 1.8.9. `Gooseify.exe` injects `gooseify.dll` into the running game. The DLL draws a Dear ImGui menu and a Bed Wars stats table over the game. It works on vanilla, OptiFine, Forge, Lunar and Badlion without a mod loader. See [docs/SPEC.md](docs/SPEC.md) for the design and roadmap.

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

## Run

1. Start Minecraft 1.8.9 and join Hypixel.
2. Run `build\Release\Gooseify.exe`. It finds the game window and injects the DLL.
3. Press **Right Shift** to open the menu, paste your Hypixel API key (from developer.hypixel.net) and click **Save key**.
4. In a Bed Wars lobby, type `/who`. The overlay fills in as players load.

**Unload Gooseify** in the menu removes it from the game, so you can rebuild and inject again without restarting Minecraft.

The log, config and ImGui layout live in `%LOCALAPPDATA%\Gooseify\`.

## In-game features (M4, in progress)

- **Tab list:** three modes in the menu's Overlay tab. **Gooseify** (default) replaces the game's list while you hold the player-list key with Gooseify's own: skin heads, team-coloured names, HP, stars, FKDR, MFKDR, WLR, winstreak, ping and blacklist tags, with the server's header and footer. It's drawn by Gooseify rather than the client, so it looks the same on any launcher (client badges such as Lunar's icon aren't shown). **Size** scales it. **Game's own + stars and FKDR** keeps the client's list and adds `[stars✫]` and FKDR to each name, as before. **Game's own** leaves it alone.
- **Services:** the menu's Services tab takes a personal key for each extra service. Each is looked up by UUID after Hypixel has found the player, so nicks are never sent anywhere.
  - **Urchin (Coral):** blacklist tags, and MFKDR from Urchin's monthly stats (can be turned off).
  - **Xadia:** blacklist tags. **Verified reports only** hides public reports nobody has verified yet; otherwise they're shown dimmed.
  - **Watcher:** blacklist tags. Entries without evidence are dimmed.
  - **Bordic:** no key needed. The tab list's PING column shows the player's average ping on the latest day Bordic recorded (Hypixel sends everyone's ping as 1, so the game's own value is useless there); `-` when Bordic has none. When a player hides their winstreak on Hypixel, Bordic's figure is shown instead (`~` when it's an estimate). With an optional key from Vega's Discord bot, Bordic's Cubelify tags are added to the TAGS column too (which tags depends on the key's settings in Vega). Bordic's nick lookup is deliberately not used.
  - Tags show as coloured letters in the overlay and the tab list; hover with the menu open to see the service, tag and reason. The tab also shows how many lookups worked or failed, and the last error (for example a refused key).
- **Session Stats:** your own Bed Wars numbers since the session started. It carries on if you re-inject within 2 hours (saved in `session.json`) (games, FKDR / WLR / BBLR against your overall, finals, wins, beds). It refreshes 5 s after you're eliminated, a game ends or you change servers, and every 90 s. Final kills, final deaths, beds broken and beds lost are also counted live from chat during a game, so they show up immediately. When Hypixel saves the game, its numbers take over without counting anything twice. Wins and losses come from the API only. **Reset session** (in the window, while the menu is open) starts over. Dreams and private games still count for now.
- **Chat tags:** player chat lines (all chat, party, guild, DMs) get a colour-coded `[FKDR]` or `[NICK]` in front. Anyone not yet looked up is fetched first, and the tag appears when their stats arrive (up to 20 s). While you're scrolled up in chat, tags wait so your scroll position isn't reset.
- **Party detector:** when several players join the pregame lobby in the same game tick, they came in as a party. Gooseify says so in chat (`Party of 4 joined (11/16)`, or `Your party of 3 joined`), and the overlay lists this lobby's parties. Hypixel scrambles names in pregame join lines, so it can tell you how big a party is but not who's in it. A party already in the lobby before you arrived can't be seen this way. This needs game chat: it doesn't work when Gooseify is reading latest.log.
- **No /who needed:** Gooseify reads the sidebar to tell a hub, a pregame lobby and a game apart. Once a Bed Wars game starts, the overlay fills from the tab list by itself. In pregame lobbies Hypixel scrambles names, so the list fills at game start, or right away if you `/who`. Going back to a hub empties it. The Debug tab shows the current place.
- **Encounters:** every game (from the tab list, or a `/who`) records the players with you (once per game) in `encounters.json`. The overlay's **Seen** column shows how many earlier games you've had with each player (orange from 3), and the menu's **Encounters** tab lists everyone with search and last/first seen.
- Tab stats, chat tags and Session Stats can be turned off under **Overlay** in the menu.

## How it reads the game (M3)

- **Chat** comes straight from the game's chat list through JNI. `latest.log` is only a fallback, for games whose names aren't in the mapping table yet. The **Debug** tab shows which one is in use.
- **Opening the menu** in game also opens an empty game screen, so the mouse is free on every launcher. **Right Shift** or **Esc** closes it.
- **F2 screenshots** include the overlay. Gooseify also draws into the game's own framebuffer.
- **Debug → Mappings** lists every Minecraft class and member Gooseify looked up, as ok or MISS. Supported so far: MCP names (Lunar) and SRG names (Forge). Vanilla/OptiFine (obfuscated names) still falls back to `latest.log`.

## If the game crashes

- Gooseify catches errors in its own threads and per-frame work, logs them as `error in …: … (recovered)` in `%LOCALAPPDATA%\Gooseify\gooseify.log`, and carries on.
- If something still gets to a fatal error, the log gets a `FATAL:` line with a stack of `module+0xoffset` frames. Before rebuilding, turn the `gooseify_….dll+0x…` frames into function names:

  ```powershell
  .\tools\symbolize.ps1 0x37ab0 0xa1f7d
  ```

  Windows' own crash record (Event Viewer → Application, event 1000) gives a "Fault offset" that works the same way.
- Unload logs each step (`unload: game layer`, `… window hook`, `… JVM`, `… render hook`, `… stopping threads`), so the last step logged is where it stopped.
