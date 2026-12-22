# Gooseify — roadmap (M5 onward)

Decided 2026-12-21: Gooseify is for a **public release** with **no backend**. The UI refresh goes **clean modern dark**. After Bed Wars come **SkyWars and Duels**. **Clips and the backend are cut.** M0–M4 are done (see [SPEC.md](SPEC.md)). This splits the old catch-all M5 into smaller milestones, puts a foundations pass in front of the UI refresh, and gives the refresh its own milestone.

Replanned 2026-12-21 after an audit of the whole app (injection, game reading, stats, UI, and the product against Hypixel's rules). Nobody can test in the game right now, so everything that can be fixed and tested without it comes first, and **all in-game checks are in one list at the end**. Milestones keep their numbers.

What's next, in order:

1. **M9.5 — Audit fixes** — *done, to be checked in game.* Bugs the audit found by reading the code and running parts of it against made-up input. A few fixes depend on Hypixel's exact wording.
2. **M9.6 — Hypixel's rules** — *done.* What changed, and what stays as it is.
3. **M9.7 — More for each game** — *done, to be checked in game.* The missing features worth the most, apart from Seraph and three that Hypixel's rules speak against.
4. **M10 — Public release** — *done as a beta* (v0.9.0-beta.1 to beta.4). Version 1.0.0 follows once the in-game checks pass.
5. **In-game checks** — last. The list below passed on beta.1 (2026-12-21); what's new since then is still to be checked.

Finished: M5, M6, M7, M7.5, M8 and M9. They're kept below for reference. Sizes: S is about one file, M is several.

---

## M9.5 — Audit fixes

*Done on the branch `m9.5-audit-fixes`; to be checked in game.* Left out, with reasons:
- ~~Watcher's bulk lookup~~: Watcher is asked about one player at a time, your lobby first. Which of its statuses means confirmed still needs one real reply (see In-game checks).
- ~~Badlion's names~~ in the mapping table: its README entry is corrected instead.
- A crash inside Java itself is only in Java's own report (`hs_err_pid….log`), which the log points to.

### Part 1: Nothing gets lost
- [x] **Right Shift while typing** (S): a capital typed with it in Minecraft's chat opens the menu, and in the note editor closes it and loses the note. The menu key has to leave text alone.
- [x] **Dead key after the menu** (S): hold W, open the menu, let go, close it, and the next W press does nothing. Let key releases through to the game.
- [x] **Locked files** (S): if notes, settings or encounters can't be opened at the start, the next save replaces them. Tell "missing" from "can't open", and don't save until they've loaded. Keep a copy of a damaged encounters.json too.
- [x] **Two games at once** (M): each overwrites the other's notes, encounters and settings. Merge before saving.
- [x] **Crash while unloading** (S): a long Bordic tag cut in the middle of a letter makes the last save throw.
- [x] **Notes on nicks** (S): a note on a nick moves to the real owner of that name for good. Mark such notes and never tie them to an account.
- [x] **Encounters** (M): keep the UUID so renamed players keep their history, leave nicks out, prune old entries, and count a game once after a re-inject (`mini12A` and `m12A` are the same server).

### Part 2: The right stats, in time
- [x] **Hub chat uses up Hypixel's limit** (S): everyone who talks costs a request, and a game's players can then stay loading. Keep a reserve for your lobby, and leave public hub chat out unless it's asked for.
- [x] **Tags come too late** (S, then M): tag services answer in the order asked, so chat and old lobbies go first (15 s for one player in a test). Your lobby first, drop players from lobbies you've left, then use the services' bulk lookups.
- [x] **Watcher** (S): look up by UUID, not name; read every type, not only the first; check which status counts as confirmed (needs one real reply).
- [x] **A reply that can't be read looks like "no tags"** (S): show it as failed.
- [x] **A refused service key** (S): try again after 10 minutes, and whenever Save is pressed. Follow `Retry-After`.
- [x] **Dropped connections** (S): half a reply counts as a good one. Treat it as a network error, so it's tried again.
- [x] **Monthly FKDR** (S): can show lifetime numbers when Urchin has no baseline.
- [x] **Tag wording** (S): Urchin's *confirmed* and *closet* cheater are both `CC`, and *replays needed* counts as a warning.
- [x] **Switching accounts in the game** (S): your name is read once, so Session Stats and your own row stay on the old account.

### Part 3: Reading the game
- [x] **Old lobby stays on screen** (S) after a disconnect or Limbo, and the next game can be saved under the old server.
- [x] **Players vanish while they're dead** (S–M): the overlay copies the tab list each second, so rows and team averages jump. Keep the game's roster and dim who's missing.
- [x] **AutoGG never fires in Duels, AutoGL only in Bed Wars** (S–M), though the menu promises every game.
- [x] **Auto requeue in other games** (S): another game's "1st Killer" line can send you to Bed Wars.
- [x] **Generator timers** (M): emerald times are wrong with four teams, and tiers don't move on while you're away.
- [x] **Other games read as Duels** (S): a Murder Mystery lobby with "Mode: Classic" becomes Classic Duels.
- [x] **Lines anyone can type** (S): "Protect your bed…" in chat sets off AutoGL and live counting.
- [x] **Trap names** (S): add the Reveal and Blindness traps, with who set them off. In Castle the line starts with the bed's name.
- [x] **Your own final death** (S) counts as a kill when the line starts "Name's heart was…".
- [x] **Party of strangers** (S): joins that pile up while loading look like a party.
- [x] **AutoGL in team modes** (S): `/ac` probably reaches only your team.
- [x] **Chat tags** (S): lines such as "Winner: Red" are looked up as players.
- [x] **Hypixel in another language** (S): nothing is recognised. Notice it and say so.
- [x] **`latest.log` fallback** (S–M): stops at midnight, may follow another launcher's log, and probably misses coloured lines.

### Part 4: UI
- [x] **Panels over each other** (M): at 854 x 480 with 16 players, Session Stats hides about eight names; it also happens at 1280 x 720. Move default HUDs apart. Same for the Streaming profile, and for notifications over Quests.
- [x] **Tab list in big lobbies** (M): one column with no limit, so about 35 of 80 players fit at 1080p. Wrap it like the game does.
- [x] **Gray and blue teams are too dark** (S): 2.5:1 and 3.6:1 contrast, against DESIGN.md's 4.5:1.
- [x] **HUD editor's Size slider** (S) moves under the pointer while it's dragged, and jumps between sizes.
- [x] **One failed lookup widens the whole table** (S).
- [x] **Unverified tags** (S) are only dimmer (2.1:1). Give them a mark, such as `BC?`.
- [x] **Text under 12 px** (M) when a HUD is made smaller.
- [x] **Search** (S–M): settings show under the wrong page, and "color", "opacity" and theme names find nothing.
- [x] **Controls that mislead** (S): column chips ticked for columns that can't show; "Show a test" does nothing with party alerts off; Enter doesn't save a key; "Clear history" stays armed after you leave the page.
- [x] **Undo** (S–M): applying a layout profile overwrites an unsaved one, and deleting a profile takes one click.
- [x] **Smaller**: unlabelled colour steps, a new session's 0.00 shown as bad, opacity low enough to be unreadable, off switches that barely show, rows that move as stats load.

### Part 5: Launcher and first run
- [x] **Launcher messages** (S): started with a double-click, the window closes before they can be read. A load that takes over 15 s is reported as done.
- [x] **Injecting while the game is loading** (S–M): the game is looked for once, so Gooseify stays half working. Keep trying.
- [x] **API key** (S): trim spaces, add an *Open page* button, show the result where the key was entered, and say that development keys expire.
- [x] **Not 1.8.9** (S–M): newer versions are accepted. Refuse them with a reason.
- [x] **Native crashes** (M) leave nothing in the log.
- [x] **Unloading** (S–M): cancel requests in progress and close the connection, and count frames still inside our code instead of waiting 100 ms.
- [x] **Plain-text keys** (S) can stay in an old `config.damaged-*.json`.
- [x] **Smaller**: Alt+F4 does nothing with the menu open; a menu left open keeps taking the pointer from other windows; failed saves are only in the log.

### Part 6: Tests, licences and true docs
- [x] **Tests** (M): `chat.cpp`, `sidebar.cpp`, `hud.cpp`, `session.cpp`, `quests.cpp` and `http.cpp` have none beyond the helpers they use. Chat and place changes come first; the audit's probes show they run without Windows. Also check `mappings.h` against the public 1.8.9 names in CI.
- [x] **Licences** (S): the zip leaves out Dear ImGui's, MinHook's and nlohmann/json's. Required before anyone else gets a copy.
- [x] **README and SPEC** (S): Badlion gets little more than the `/who` overlay; fonts, colours and where settings are have changed; Watcher isn't asked by UUID; a native crash isn't logged. Themes and layouts aren't described.
- [x] **Menu text** (S): AutoGG, AutoGL and requeue should say which games they work in.
- [x] **Unused** (S): `notifyCorner` does nothing.

**Done when** every item is fixed or crossed out with a reason, each fix that can have a test has one, and the preview shows no overlap at 854 x 480, 1280 x 720 and 1920 x 1080 with 16 players.

## M9.6 — Hypixel's rules

Read on 2026-12-21: the [API policy](https://developer.hypixel.net/policies/) (updated 18 November 2026) and [Allowed Modifications](https://support.hypixel.net/hc/en-us/articles/6472550754962).

**What they say**
- The API may not be polled to track the stats a player earns, "session tracking" included. That is what Session Stats does.
- Players shouldn't put their API key into any publicly available mod, even an allowed one.
- Stats of lobby players should be cached for hours or days. Ours lasted 30 minutes.
- A product must say it isn't affiliated with or endorsed by Hypixel. Ours didn't.
- A modification that doesn't clearly fit an allowed category should be assumed to be disallowed. Automating any gameplay action, and changing how the client talks to the server, are strictly disallowed. HUDs may not add information a player couldn't normally see.

**Done**
- [x] "Not affiliated with or endorsed by Hypixel" in the README, the menu's About page and the launcher.
- [x] Turning Session Stats off stops its requests, not only the window. Quests gets its progress from them, so it only works with Session Stats on.
- [x] Other players' stats are kept for 2 hours. Nicks and blacklist tags are still checked again after 30 minutes.

**Decided (2026-12-21)**
- **Session Stats** stays on by default. It goes against the letter of the API policy, but other clients and mods have the same feature. The switch is there for anyone who'd rather not.
- **Generator times** while you're away, **auto requeue**, **AutoGG / AutoGL** and **HP in the tab list** stay as they are. The ones that send chat or commands for you are off until turned on.

**Not answered by either page**: stats overlays, blacklist tags and injection. Worth asking Hypixel before a public release.

## M9.7 — More for each game

- [x] **Stars in Hypixel's colours**: each prestige's own gradient, bracket and star, in both tab lists, the overlay, `/gs` and party invites.

By value to a player. Nothing here reads hidden information or plays for you. What adds lines to chat, makes a sound or changes which figures show is off until it's turned on.

- [x] **Bed Wars stats for the mode you're in** (M): solo, doubles, threes or fours, not only overall. Hypixel already sends them.
- [x] **Next event and game time** (S–M): Diamond II to Sudden Death, from the sidebar. It also corrects the generator timers.
- [x] **Beds and players left per team** (M), with eliminated players marked. Builds on Part 3's roster.
- [x] **This game's kills, finals and beds** (S–M), from chat, so without the API.
- [x] **Your party marked** in the overlay (M).
- [x] **A shorter overlay** (S–M): name, tags, stars and FKDR, with tags next to the name.
- [x] **Alerts** (S): an optional sound; other teams' beds; "all beds destroyed"; blindness as well as fatigue.
- [x] **Duels opponent card** (S) once their name is known.
- [x] **Backup** (S): export and import notes and encounters.

Picked from Zeachify's changelog (2026-12-21):

- [x] **Dreams and private games don't count** (S–M) in Session Stats, and it says so when a game won't. The scoreboard marks them `[D]` and `[P]`.
- [x] **More in Session Stats** (S–M): average game time, a comparison with this month (needs an Urchin key), and choosing which figures show.
- [x] **Respawn countdown** (S–M) next to dead players in the tab list, from the death messages in chat.
- [x] **Stats when someone says your name** in chat (S), like party invites.
- [x] **Hover a chat tag** (S–M) for its service and reason.
- [x] **A settings button on each HUD** (S) in the HUD editor.
- [x] **Low arrows and Magic Milk alerts** (S–M), from your own inventory and effects.

Not built, with reasons:
- **Seraph tags**: its terms (updated 9 April 2026) neither allow nor forbid clients like this one, and forbid passing its data on without written permission. Ask Seraph first.
- **Requeue for SkyWars and Duels**: M9.6 kept auto requeue to Bed Wars, off by default. More of it is more automation.
- **Session history and stars gained**: Hypixel's API policy says not to track sessions this way. Session Stats already stretches that; this would go further.

Left out: rolling nicks, finding out who is nicked, sniper and cheater warnings, automatic replies, and anything that needs a server.

---

## M10 — Public release

**Decided (2026-12-21)**: a beta now, marked as a pre-release and as untested in game. Players bring their own Hypixel key; the key card, the README and the release notes say that Hypixel advises against giving keys to public mods.

**Done**
- [x] **Launcher app**: a window with every open game and what can be done with it, Auto-inject with a wait time, Unload, an icon by the clock, Start with Windows, restart as administrator, `--inject` for scripts.
- [x] **Update check** against GitHub, in the launcher and the menu, with a switch in both.
- [x] **Copy crash report**, in both: only known kinds of log lines and the top of Java's report, without keys, chat, players or the Windows user name.
- [x] **Releases**: pushing a tag builds, tests and publishes it. CI injects the real DLL into a stand-in for the game.

**Left for later**: signed builds, a guide for players, issue templates.

The plan as it was:

With no backend, everything runs on the player's PC, and each player brings their own keys.

- **API keys**: Hypixel development keys expire, which public users will hit all the time. Options without a backend: a clear guide and an in-menu *Key expired* warning with a link to renew, or applying for a Hypixel production key (but a key built into the DLL can be extracted, so that needs a proxy, which is a backend). To decide before this milestone.
- **Launcher app**: a small window instead of a console. It shows status, an *Inject* button, *Inject automatically when Minecraft starts* and a link to the logs.
- **Update check** against GitHub Releases (no server of our own), with release notes in the menu.
- **Signed builds** (an unsigned injector gets flagged by SmartScreen and antivirus) and a portable zip.
- **Crash reports**: a *Copy report* button that gathers the `FATAL:` log and build ID for a GitHub issue, instead of uploading anything. Include Java's `hs_err_pid` file: Gooseify's own handler doesn't see access violations.
- **Player docs**: a README and a short site for players, not just developers, with the anticheat warning up front.
- **Issue templates** on GitHub for bugs and feature requests.

## In-game checks

Last on purpose: these need someone at the computer, on Hypixel. Do them in this order, since the first ones decide whether the rest mean anything. Then a private beta with a handful of players.

**Since beta.1, still to check**
- Slow frames: Debug → *Last minute* after a few games on beta.2.
- Frames that stay less smooth after unloading: turn on Debug → *Frame test*, unload, then inject again while standing still. Compare the `frame test` lines in the log (before, with, after unloading). Then once more without injecting: only alt-tab out of the game and back, since that can change how Windows shows a fullscreen game.
- F2 screenshots still show the overlay, on each launcher and with F2 rebound: it's now drawn into the picture only when a key is pressed.
- How fast a full lobby fills: the log says `game: players known … ms after the start was seen`, then a `stats` line per player.
- Hypixel's /nick: chat shows your nick, so your own kills, finals and beds aren't counted on the Game HUD while you use it. Note the exact line Hypixel answers /nick with.
- "BED DESTRUCTION > …" arrives as one chat line, so beds count.
- Forge with its loading screen on and auto-inject: the menu key works once the game is up. The log says "drawing from another thread" while it waits.
- Unloading while OBS game capture is running: the capture goes on. The log may say Gooseify's hook stays in.
- Stars: the star shapes and gradients next to Hypixel's own, in Bed Wars and SkyWars, in the overlay and both tab lists.
- M9.7, in a Bed Wars game: the next event and game time against the sidebar; each team's bed and players left; your kills, finals and beds; the countdown after a death (5 s) in the overlay and tab list; crossed-out names once someone is eliminated.
- M9.7, the wording it relies on: party lines (join, leave, transfer, `/party list`), "All beds have been destroyed!", "Your Magic Milk wore off!", and `[D]` and `[P]` on the scoreboard.
- M9.7, turned on by hand: Bed Wars stats for this mode, the short overlay, sounds, other teams' beds, low arrows and Magic Milk, your name in chat, the Duels opponent.
- Point at a chat tag with chat open, on each launcher. Debug → Mappings has no MISS for the new names.
- Save a backup and restore it on another PC. The *Settings* button on each HUD in the editor.

**1. It starts** (each of Lunar, Forge, vanilla, OptiFine)
- The launcher: Inject, Unload, Inject again. Auto-inject with the game opened afterwards, on each client, while it's still loading (raise *Wait first* if one crashes). Close to the clock and back, Start with Windows, a game run as administrator, 150% scaling.
- *Copy crash report* in the menu and the launcher: read it before posting one.
- Inject, open the menu, unload, inject again. Debug → Mappings has no MISS.
- `Gooseify.exe` with no game, a newer Minecraft and a game already loaded says which it is. Inject while the game is still starting, on Forge during its loading screen too.
- Save a wrong key and a good one in *Get started*. *Open page* opens the browser without a hitch.
- F11 in the menu, in a lobby and in a game. Alt-tab and back.
- Hold W, open the menu, let go, close it, press W. Type capitals with Right Shift in chat.
- 1080p and 1440p, at 100% and 150% Windows scaling. With OBS, Discord or Steam overlays on.

**2. It reads the game right**
- Sidebar titles and lines in Bed Wars (Castle and dream modes too), SkyWars and each duel type; an unknown duel's sidebar is logged once per server. Murder Mystery isn't taken for a duel.
- What UUIDs nicks have in the tab list; whether dead players leave it; whether SkyWars or Duels lists have bots that show as nicks.
- Wording of traps, end of game, party joins, and following a party leader to another server.
- Which other games print "1st Killer". Whether `/ac` reaches everyone in team modes.
- Generator times against the real ones, across a tier change and with four teams.

**3. The numbers are right**
- SkyWars levels, Duels titles and Bed Wars figures against Hypixel's own.
- A duel's opponent shows up once names are no longer scrambled.
- One real Watcher entry: which status means confirmed.
- How fast hub chat uses the request limit.

**4. The new tools work**
- `/gs <name>` on each launcher: Enter closes the chat, the card appears, and Hypixel doesn't answer "Unknown command".
- A real party invite of both kinds ("their party" and "Name's party").
- Your notes in chat and in both tab lists.
- Quests isn't on top of Hypixel's sidebar. HUDs can be read over dark maps.

**5. It lasts**
- A whole evening in one session, through a dropped connection, a re-inject and a fullscreen switch.

**Done when** a week goes by without a crash or a wrong stat being reported.

---

# Finished milestones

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

- *(done, parts 1–2)* **Split `ui.cpp`** (1,000+ lines) into one file per screen (`menu/`, `hud/overlay`, `hud/session`, `hud/game`, `hud/notify`, `tablist`) plus a shared `ui/widgets` and `ui/theme`. Split `game.cpp` the same way (sidebar, tab list, generators, effects, screen).
- *(done, part 2)* **Design tokens**: every colour, spacing, radius and font size the code repeats today (`{0.07f, 0.07f, 0.09f, 0.9f}` appears in several places) moves into one `Theme` struct. M7 changes values here, not at every call site.
- *(done, part 3)* **Config versioning**: a `version` field and migrations, so renaming or moving settings in M7 doesn't break existing configs. Also, settings are written atomically (temp file, then rename).
- *(done, part 3)* **Stats disk cache**: stats are kept between injects with a time limit (e.g. 30 min), so a re-inject doesn't fetch the whole lobby again. Hypixel's rate-limit headers are respected, with backoff.
- *(done, part 4)* **Tests**: a small `ctest` target for the pure functions: chat-line parsing, star level, sidebar → place, tag parsing per service. These parsers break when Hypixel changes its wording, so they're worth protecting.
- *(done, part 4)* **CI**: a GitHub Actions Windows build that produces a zipped Release on each push. A version number (git describe) shows in the menu and the log.

**Done when** `ui.cpp` is gone, no colour literals remain outside `theme` (a few still do), and CI is green.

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

## M8 — SkyWars and Duels

Built before M9 (2026-12-21). Everything below is written and tested outside the game; it still needs checking on Hypixel.

- *(done)* **First, a stats model per mode**: Bed Wars, SkyWars and Duels figures are read from the one lookup and cached together.
- *(done)* The overlay detects the mode from the sidebar and switches its columns: **SkyWars** (stars, KDR, WLR, wins) and **Duels** (by duel type: wins, WLR, best winstreak, title). Each mode has its own columns and colour steps.
- *(done)* Session Stats per mode.
- *(done)* Encounters records the mode.
- *(done)* Chat tags show the stat that matters for the current mode.
- Hypixel's API covers both, so this needs no new services. Urchin, Xadia and Watcher tags work in every mode already.

## M9 — Lobby tools

Built on 2026-12-21. Everything marked done is written and tested outside the game; it still needs checking on Hypixel.

- *(done, as party invites only: it doesn't find parties)* **Auto party finder** (from the spec): incoming party invites show the player's stats and tags; filter by minimum FKDR or stars. You accept or reject each invite, and nothing is accepted for you.
- *(done)* **Your own notes on players**: a local list (*avoid*, *good teammate*, a note) shown as your own tag in the overlay, tab list and chat. You can also add a note from the overlay by right-clicking a row.
- *(done)* **Lookup command**: `/gs <name>` puts a stats card in chat without opening the menu.
- *(done)* **Best-team indicator**: the strongest team in the lobby, from combined stats.
- *(done)* **Lobby summary**: average stars and FKDR, how many tagged or nicked players, parties found.
- *(left out)* **Map dodge**: a notification when the map is on your *avoid* list. It adds little, and helping players dodge queues may raise questions about Hypixel's rules.

---

## Not planned (unchanged)

See SPEC.md: nothing that automates gameplay, reveals hidden information or finds who is behind a nick.

## Cut

- **Clips** (replay buffer): too costly for what it adds.
- **Backend features**: Gooseify-user icons, friends, cosmetics and voice all need a server, which we won't run.

## Open questions

1. ~~Hypixel keys for public users~~: their own, with a warning (see M10).
2. **Injection or a Forge mod** for a public version: injecting is what anticheats look for, and Hypixel's allowed-modifications page doesn't mention it.
