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

- **Tab list stats:** players you've looked up get `[stars✫]` before their name and their FKDR after it, colour-coded. Nicks show `NICK`. Hypixel's rank and team colours are kept. Names that a server or another mod set are left alone. Unloading puts every name back.
- **Session Stats:** your own Bed Wars numbers since the session started. It carries on if you re-inject within 2 hours (saved in `session.json`) (games, FKDR / WLR / BBLR against your overall, finals, wins, beds). It refreshes 5 s after you're eliminated, a game ends or you change servers, and every 90 s. Final kills, final deaths, beds broken and beds lost are also counted live from chat during a game, so they show up immediately. When Hypixel saves the game, its numbers take over without counting anything twice. Wins and losses come from the API only. **Reset session** (in the window, while the menu is open) starts over. Dreams and private games still count for now.
- **Chat tags:** player chat lines (all chat, party, guild, DMs) get a colour-coded `[FKDR]` or `[NICK]` in front. Anyone not yet looked up is fetched first, and the tag appears when their stats arrive (up to 20 s). While you're scrolled up in chat, tags wait so your scroll position isn't reset.
- All three can be turned off under **Overlay** in the menu.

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
