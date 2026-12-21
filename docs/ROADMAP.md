# Gooseify — roadmap (M5 onward)

Decided 2026-12-21: Gooseify is for a **public release** with **no backend**. The UI refresh goes **clean modern dark**. After Bed Wars come **SkyWars and Duels**. **Clips and the backend are cut.** M0–M4 are done (see [SPEC.md](SPEC.md)). This splits the old catch-all M5 into smaller milestones, puts a foundations pass in front of the UI refresh, and gives the refresh its own milestone.

Reordered 2026-12-21 after a full project review: reliability and a private beta come before new modes, and lobby tools come before SkyWars and Duels. Milestones keep their numbers, so older notes still make sense.

Order and why:

1. **M5 — Finish Extras** *(done)*
2. **M6 — Foundations** *(done)*
3. **M7 — UI refresh** *(built; its checks in the game are part of the private beta)*
4. **M7.5 — Reliability** *(done)* — fix what the review found, before more is built on top.
5. **Private beta** — check it on real launchers, windows and scaling.
6. **M9 — Lobby tools** *(built; to be checked in game)* — helps the Bed Wars players Gooseify already serves.
7. **M8 — SkyWars and Duels** *(built; to be checked in game)* — needs a stats model per mode first.
8. **M10 — Public release** — parked until the Hypixel key question is settled (see M10).

Features added after M6 use the new design system, so they don't need restyling in M7.

---

## M5 — Finish Extras

What's left from M5, minus themes (now in M7) and clips and the backend (now M11 and M12).

- *(done, part 4)* **Trap alerts tuned** to Hypixel's exact chat wording (trap set off, which trap). The trap lines being logged now are the input.
- *(done, part 3)* **AutoGG / AutoGL**: one line at game end or start, with an optional delay and custom text. One message per game, never repeated.
- *(done, part 3)* **Auto requeue**: `/play` the same mode after you're eliminated or the game ends. Off by default; opening the menu cancels it.
- *(done, part 4)* **Quests HUD**: Bed Wars daily and weekly quests and how far along each one is, from the API.
- *(done, part 2)* **Notch mappings** (left over from M3): vanilla and OptiFine read chat through JNI, not from `latest.log`.

**Done when** every M5 item in SPEC.md is either shipped or has moved to a later milestone, and vanilla and OptiFine show **Game** as the chat source in the Debug tab.

## M6 — Foundations

Nothing new for players here. This makes M7 and everything after it faster and safer.

- *(done, parts 1–2)* **Split `ui.cpp`** (1,000+ lines) into one file per screen (`menu/`, `hud/overlay`, `hud/session`, `hud/game`, `hud/notify`, `tablist`) plus a shared `ui/widgets` and `ui/theme`. Split `game.cpp` the same way (sidebar, tab list, generators, effects, screen).- *(done, part 2)* **Design tokens**: every colour, spacing, radius and font size the code repeats today (`{0.07f, 0.07f, 0.09f, 0.9f}` appears in several places) moves into one `Theme` struct. M7 changes values here, not at every call site.
- *(done, part 3)* **Config versioning**: a `version` field and migrations, so renaming or moving settings in M7 doesn't break existing configs. Also, settings are written atomically (temp file, then rename).
- *(done, part 3)* **Stats disk cache**: stats are kept between injects with a time limit (e.g. 30 min), so a re-inject doesn't fetch the whole lobby again. Hypixel's rate-limit headers are respected, with backoff.
- *(done, part 4)* **Tests**: a small `ctest` target for the pure functions: chat-line parsing, star level, sidebar → place, tag parsing per service. These parsers break when Hypixel changes its wording, so they're worth protecting.
- *(done, part 4)* **CI**: a GitHub Actions Windows build that produces a zipped Release on each push. A version number (git describe) shows in the menu and the log.

**Done when** `ui.cpp` is gone, no colour literals remain outside `theme`, and CI is green.

## M7 — UI refresh

Goal: Gooseify should look like a designed product, not a styled ImGui demo, on every launcher and every resolution.

### 7.1 Direction (before any code)
- *(done, part 1: docs/DESIGN.md)* **Clean modern dark** (like Lunar or Discord): flat dark panels, one accent colour, a modern sans-serif font, quiet borders, smooth but short motion. Next, settle the type scale, spacing, corner radius and how panels sit over the game.
- *(done differently, part 1)* **Mock the menu and the main HUDs in Figma first**, then build. Changes are much cheaper in mocks than in C++. Instead of Figma mocks, `tools/preview` draws the real screens with sample data into PNGs on any OS (and in CI), so every change can be looked at without the game.
- *(menu header done, part 5: the Lucide bird and the wordmark in Inter; the launcher and releases still to do)* A Gooseify mark (logo or wordmark) for the menu header, the launcher and releases.

### 7.2 Type and icons
- *(done, part 1)* **Ship our own fonts** in the DLL (e.g. Inter or Geist for the UI, a monospace face for numbers) instead of relying on Segoe UI from `C:\Windows\Fonts`. They look the same on every PC.
- *(done, part 1)* Numbers use tabular figures so columns don't jitter as they change.
- *(done, part 1)* **Icon font** (a Lucide subset) for menu navigation, toggles and HUD headers.
- *(done, part 1)* Fonts are rasterised at the actual screen scale, and re-rasterised when the window size changes, so text stays sharp at every HUD size.

### 7.3 Menu redesign
- *(done, part 5; Automation is its own page under Game)* **Sidebar navigation** replaces the tab bar, with icons and groups: *Overlay*, *HUDs*, *Alerts*, *Services*, *History*, *Appearance*, *About*. Debug moves behind a developer toggle.
- *(done, part 5)* **Real controls**: switches instead of checkboxes, segmented controls for modes (tab-list mode), a key binder, colour swatches, and a short description under each setting.
- *(done, part 5: in the sidebar, across every page)* **Settings search** at the top.
- *(done, part 3)* **Live previews**: changing a HUD setting shows the HUD with sample data right away, even outside a game.
- *(done, parts 3 and 5)* **Motion**: the menu fades and slides open, hover and press states ease in and out, and notifications slide in. Everything is short (120–200 ms), and a *Reduce motion* setting turns it off.
- *(partly done, part 5: until there is a key, the Overlay page opens with a card that explains it and takes it; Services checks it against your own stats. No step-by-step guide for the optional services and menu key)* **First-run setup**: a guide for the API key (paste, test, explain what it's for), the optional services and the menu key. It replaces the bare key field.

### 7.4 HUD system
- *(done, part 3; the tab list shares the fonts, header style and colours but stays its own centred window)* **One HUD component** that every HUD uses: a header (icon, title, detail), rows and an empty state. The overlay, Session Stats, Game HUD, notifications and tab list then look alike without copying code.
- *(done, part 3)* **HUD editor mode**: a button in the menu dims the game and shows every HUD with sample data. HUDs snap to screen edges, the centre and each other, show alignment guides, and are anchored to the nearest corner so they stay in place when the window size changes. Each HUD has its own scale, opacity and *Reset position*.
- *(done, part 3)* **Layout profiles** (e.g. *Streaming*, *Minimal*).

### 7.5 Stats overlay and tab list
- *(done, part 4)* **Column chooser and order** (from the spec): pick and drag columns. Stats colours follow configurable thresholds.
- *(done, part 4)* **Your own row in bold**, **team grouping** with team-colour stripes, and a **threat sort** (by FKDR, stars or tags).
- *(done, part 4)* **Density**: compact or comfortable rows.
- *(done, part 4)* Clearer loading, nicked and error states than plain text: skeleton rows, a nick badge, a retry button.

### 7.6 Themes
- *(done, part 2)* Presets, all in the same clean dark style: *Gooseify Dark* (the default), *Midnight* (OLED black), *Hypixel* (aqua and gold accents).
- *(done, part 2)* Custom accent colour, plus export and import of a theme as JSON to share.
- *(done, part 2)* **Colourblind-safe** option for the stats colours (FKDR's red → green scale is the hardest case).

**Done when** every screen uses the shared components and theme, the HUD editor works, and it has been checked on Lunar, Forge and vanilla at 1080p and 1440p, at 100% and 150% Windows scaling.

## M7.5 — Reliability

### Bugs from the review

*Fixed in the code on 2026-12-21; the fullscreen, unload and launcher ones still need checking in the game.*

- Fullscreen (F11) recreates the game window on LWJGL 2: Gooseify moves to the new one.
- Failed lookups are tried again by themselves, waiting longer each time. A refused key isn't retried until it changes.
- Stats of the players in your lobby are refreshed once they're 30 minutes old.
- Players restored from the disk cache are checked with the tag services again, and a check that failed or hasn't finished no longer looks like "no tags".
- *Clear stats cache* looks the current lobby up again.
- Unloading doesn't wait for Hypixel's rate limit to reset.
- Encounters are saved in the background, not on the game thread.
- A damaged config.json is kept as a copy, and one bad setting no longer resets the ones after it.
- The FKDR and star steps apply to chat tags and to the game's own tab list too.
- A game's shop NPCs, listed as players for its first seconds, are no longer looked up or shown as nicks.
- Hypixel or Mojang being down for a moment (a 502) no longer puts an error on every row.
- HUD editor: the selected HUD's settings stay on screen and off the HUD. Menu controls are centred in their rows.
- Launcher: cleans up its old DLL copies and says where Unload is. MinHook is pinned to a release.

### Core mechanics
- *(done)* **UUIDs from the tab list** instead of asking Mojang for each name: faster, and one less service to fail. A UUID that isn't an account's, or belongs to another name, shows as a nick. Still to check in game: what UUIDs Hypixel gives nicks (the log has a line for each nick and for each lobby).
- *(done)* **Lookup priority**: your lobby first (from the tab list or `/who`), then chat senders; players from a lobby you've left are dropped from the queue.
- *(done)* **Bed Wars only when it's Bed Wars**: read the sidebar's title. M8 needs this too.
- *(done)* **Party detector**: two joins in the same tick can be a coincidence, so say *possible party* for pairs.
- *(done)* **Session counts**: fall back to Hypixel's numbers once a game is saved, so a miscounted final or a private game doesn't stay in the session.
- *(done)* **Auto requeue**: default to the end of the game. Requeueing when you're eliminated can pull your party out of a game they're still playing.
- *(done)* **Expired or refused Hypixel key**: pause lookups and show one clear message, instead of an error on every row.
- *(done)* **Compressed replies** from Hypixel (gzip), since a player's data is large.
- *(done)* **Settings are saved when a slider is let go**, not on every frame of the drag.

### Privacy
- *(done)* **Bordic** is opt-in for new installs, and its switch says what it sends. Configs from before keep their setting.
- *(done)* **API keys** encrypted with Windows' DPAPI instead of plain text.

### UI
- *(done)* **Overlay key** (hold or toggle), and an option to hide the overlay a few seconds into a game.
- *(done)* **Nicks near the top** when sorting by FKDR, stars or tags.
- *(done)* **Team summary**: average FKDR per team, with your own team marked.
- *(done)* **Numbers right-aligned** in the player tables.
- *(done)* The sample party notification no longer names players, which the real one can't do.

### Tests
- *(done)* Tests for the logic with state, not only the parsers: lookups, tag checks, encounters, config, session counts and auto requeue.

**Done when** the bugs are fixed and checked in game, and a lobby fills in correctly through a dropped connection, a re-inject and a fullscreen switch.

## Private beta

A handful of players, before anything new is built.

- M7's checks: Lunar, Forge and vanilla (and OptiFine), at 1080p and 1440p, at 100% and 150% Windows scaling.
- F11 in the menu, in a lobby and in a game; unload and re-inject; a whole evening in one session.
- Wording to check against Hypixel: traps, end of game, party joins, the sidebar titles (each is logged once), and what UUIDs nicks have in the tab list. Chat names are scrambled in pregame lobbies, so chat tags leave public chat there alone.

**Done when** a week goes by without a crash or a wrong stat being reported.

## M8 — SkyWars and Duels

Built before M9 (2026-12-21). Everything below is written and tested outside the game; it still needs checking on Hypixel.

- *(done)* **First, a stats model per mode**: Bed Wars, SkyWars and Duels figures are read from the one lookup and cached together.
- *(done)* The overlay detects the mode from the sidebar and switches its columns: **SkyWars** (stars, KDR, WLR, wins) and **Duels** (by duel type: wins, WLR, best winstreak, title). Each mode has its own columns and colour steps.
- *(done)* Session Stats per mode.
- *(done)* Encounters records the mode.
- *(done)* Chat tags show the stat that matters for the current mode.
- Hypixel's API covers both, so this needs no new services. Urchin, Xadia and Watcher tags work in every mode already.

**To check in game:** the sidebar titles and lines in SkyWars and in each duel type (an unknown duel's sidebar is logged once per server), that SkyWars levels and Duels titles match Hypixel's, and that a duel's opponent shows up once names are no longer scrambled.

## M9 — Lobby tools

Built on 2026-12-21. Everything marked done is written and tested outside the game; it still needs checking on Hypixel.

- *(done)* **Auto party finder** (from the spec): incoming party invites show the player's stats and tags; filter by minimum FKDR or stars. You accept or reject each invite, and nothing is accepted for you.
- *(done)* **Your own notes on players**: a local list (*avoid*, *good teammate*, a note) shown as your own tag in the overlay, tab list and chat. You can also add a note from the overlay by right-clicking a row.
- *(done)* **Lookup command**: `/gs <name>` puts a stats card in chat without opening the menu.
- *(done)* **Best-team indicator**: the strongest team in the lobby, from combined stats.
- *(done)* **Lobby summary**: average stars and FKDR, how many tagged or nicked players, parties found.
- *(left out)* **Map dodge**: a notification when the map is on your *avoid* list. It adds little, and helping players dodge queues may raise questions about Hypixel's rules.

**To check in game:** `/gs <name>` on each launcher (Enter closes the chat, the card appears, and Hypixel doesn't answer "Unknown command"), a real party invite of both kinds ("their party" and "Name's party"), and your notes in chat and in both tab lists.

## M10 — Public release

**Parked (2026-12-21).** [Hypixel's API policy](https://developer.hypixel.net/policies) (updated 18 November 2026) tells players not to enter their API key into "any publicly available mod", and it doesn't allow session tracking by polling. That rules out the plan below as written. The choices are a small caching backend with an approved application, staying private, or a release without Hypixel's stats. Ask Hypixel before choosing. Until then, the plan below is unchanged.

With no backend, everything runs on the player's PC, and each player brings their own keys.

- **API keys**: Hypixel development keys expire, which public users will hit all the time. Options without a backend: a clear guide and an in-menu *Key expired* warning with a link to renew, or applying for a Hypixel production key (but a key built into the DLL can be extracted, so that needs a proxy, which is a backend). To decide before this milestone.
- **Launcher app**: a small window instead of a console. It shows status, an *Inject* button, *Inject automatically when Minecraft starts* and a link to the logs.
- **Update check** against GitHub Releases (no server of our own), with release notes in the menu.
- **Signed builds** (an unsigned injector gets flagged by SmartScreen and antivirus) and a portable zip.
- **Crash reports**: a *Copy report* button that gathers the `FATAL:` log and build ID for a GitHub issue, instead of uploading anything. Include Java's `hs_err_pid` file: Gooseify's own handler doesn't see access violations.
- **Player docs**: a README and a short site for players, not just developers, with the anticheat warning up front.
- **Issue templates** on GitHub for bugs and feature requests.

---

## Not planned (unchanged)

See SPEC.md: nothing that automates gameplay, reveals hidden information or finds who is behind a nick.

## Cut

- **Clips** (replay buffer): too costly for what it adds.
- **Backend features**: Gooseify-user icons, friends, cosmetics and voice all need a server, which we won't run.

## Open questions

1. **Hypixel keys for public users**: parked, see M10.
2. **Injection or a Forge mod** for a public version: injecting is what anticheats look for, and Hypixel's allowed-modifications page still needs reading, auto requeue especially.
