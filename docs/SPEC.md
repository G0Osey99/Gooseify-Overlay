# Gooseify — spec

Gooseify is our own Minecraft 1.8.9 overlay for Hypixel. It works the way Zeachify does: a small launcher injects a native DLL into the running game (`javaw.exe`). The DLL draws its UI in-game with Dear ImGui and talks to the game through JNI. This works on vanilla, OptiFine, Forge and Lunar with no mod loader needed. Badlion's own names aren't in the mapping table, so there it can only follow `latest.log`.

This is a clean-room build. We use Zeachify's public changelog and the names of its settings to see which features people expect. We don't copy its code, assets or branding.

## How it works

```
Gooseify.exe (launcher)                     javaw.exe (Minecraft)
  ├─ finds the game window (LWJGL / GLFW30)   └─ gooseify.dll
  ├─ takes gooseify.dll from its own folder     ├─ render hook: opengl32!wglSwapBuffers → ImGui (OpenGL2 backend)
  └─ LoadLibraryW via CreateRemoteThread          ├─ input: subclassed WndProc (menu key, swallow input while menu open)
                                                  ├─ jvm: JNI_GetCreatedJavaVMs, game-thread class loader, launcher detection
                                                  ├─ game: chat, sidebar, tab list and titles read through JNI; latest.log as a fallback
                                                  ├─ stats: Mojang name→UUID, Hypixel /v2/player, tag services, cache, worker threads
                                                  └─ config: %LOCALAPPDATA%\Gooseify\config.json
```

## External APIs

| API | Used for | Notes |
|---|---|---|
| `api.mojang.com/users/profiles/minecraft/{name}` | name → UUID | 204/404 usually means the player is nicked |
| `api.hypixel.net/v2/player?uuid=` | Bed Wars / SkyWars / Duels stats, rank | `API-Key` header. The user brings their own key. Development keys expire. |
| Urchin (Coral) | blacklist tags, monthly stats | by UUID, a batch at a time; personal key |
| Xadia, Watcher | blacklist tags | by UUID (Xadia a batch at a time); personal keys |
| Bordic | ping, estimated winstreaks, Cubelify tags | by UUID; off until turned on. Tags need a key |
| `api.hypixel.net/v2/resources/quests` | quest names and targets | public, no key |

## Milestones

1. **M0 — toolchain.** VS Build Tools (C++), CMake. The project builds `gooseify.dll` and `Gooseify.exe`.
2. **M1 — inject + menu.** Inject into the game, ImGui menu on Right Shift, config saves and loads, clean unload.
3. **M2 — Bed Wars stats overlay.** Read the lobby from `latest.log` (`ONLINE:` from `/who`, "has joined", "has quit"), look up each player, and show a table (stars, FKDR, WLR, finals, wins, winstreak). Nicked players are flagged.
4. **M3 — JNI game layer.** *(done: MCP, SRG and Notch names)* Launcher detection, finding classes through the game-thread class loader, a mapping table per launcher (notch names on vanilla/OptiFine, SRG on Forge, Lunar's own names). First uses: print to chat, read chat directly instead of from the log.
5. **M4 — In-game integration.** *(done: tab stats, Session Stats, chat tags, party detector (parties joining after you), encounters)* Tab-list stats and badges, chat tags, Session Stats HUD (session FKDR/WLR/BBLR vs overall), party detector, encounters history.
6. **M5 — Extras.** *(done; to be checked in game)* Game HUD (generators, potions), notifications, trap alerts, quests HUD, AutoGG / AutoGL, auto requeue, Notch mappings.
7. **M6 — Foundations.** *(done)* Split the UI and game code, design tokens, config versioning, stats disk cache, tests, CI.
8. **M7 — UI refresh.** Clean modern dark: Figma mocks, our own fonts and icons, sidebar menu, HUD editor, column chooser, themes.
9. **M7.5 — Reliability.** *(done)*
10. **M8 — SkyWars and Duels.** *(done; to be checked in game)*
11. **M9 — Lobby tools.** *(done; to be checked in game)* Player notes, `/gs` lookups, lobby and team summaries, party invites with stats.
12. **M9.5 — Audit fixes** *(done; to be checked in game)*, **M9.6 — Hypixel's rules** *(done)*, **M9.7 — More for each game** *(done; to be checked in game)*.
13. **M10 — Public release.** *(done as a beta)* Launcher app, update check, crash reports, releases from tags. Signing and player docs are left for later.
14. **In-game checks**, then a private beta.

Details for M5 onward: [ROADMAP.md](ROADMAP.md). Clips and backend features (cosmetics, friends, voice) are cut: Gooseify runs without a server.

## Feature inventory (from Zeachify's settings groups)

Planned, roughly in order:

- **Stats overlay** (BW / SW / Duels / TNT columns, column order, colours, bold self, best-team indicator, encounters)
- **Session Stats HUD**, **tab stats**, **chat tags**, **blacklist tags**
- **Party detector**, **auto party finder** (filter by min FKDR / stars; the user accepts or rejects each request)
- **AutoGG / AutoGL**, **auto requeue**, **map dodge notify**
- **HUDs**: generator timers, quests, trap / potion / fatigue warnings
- **Notifications** (corner and mode per category), **menu theming**
- **Stickers / emoji in chat**
- Cut: **clips**, and everything that needs a backend (**cosmetics**, **friends mini-games**, **voice chat**)

Not planned. These automate gameplay, reveal hidden information or break Hypixel's rules:

- Revealing invisible players' items or other hidden information
- Auto-solving or auto-blocking in-game challenges (math solver, defusal auto-block)
- Auto-rolling and claiming nicks
- Chat auto-spam
- Finding the real account behind a nick (e.g. Bordic's nick lookup from final-kill and bed numbers)
