# Gooseify design

How Gooseify looks and why. The values live in `core/ui/theme.h`; this file explains them. Screens
can be checked without the game: `tools/preview` draws them with sample data into PNG files.

## Direction

- **Product.** An overlay for Hypixel Bed Wars, SkyWars and Duels that tells you, in the second before a fight, who is
  in your lobby and how dangerous they are.
- **Character.** Quick, exact, a little competitive.
- **World.** The things you read mid-game: the scoreboard, the tab list, the hotbar. Small text over
  bright, blocky terrain that changes every second.
- **Moments.** The threat colours in the player tables (stars and FKDR) are the only rich colour on
  screen, because they are the content. Everything around them is graphite and quiet.
- **Signature.** A thin team-colour stripe at the left edge of each player row, the way Hypixel
  colours names by team. It appears on player rows and nowhere else.

## Colour

- One graphite ramp for every surface: `#0f0f10` (menu navigation), `#141415` (menu and HUD
  panels), `#19191b` (groups), `#232325` (inputs, hovered and selected rows). HUD panels are
  slightly transparent; the tab list is opaque because it covers the game's own.
- Borders are hairlines: primary text at 8%.
- Three text roles: primary `#ededed`, secondary `#a1a1a6`, muted `#909096` (headers, captions,
  units). White is kept for the one value that matters in a row. Hypixel's own colours (team names, tags)
  are lightened on our panels until they reach 4.5:1.
- One accent, sky blue `#6cb4ff`, for what's selected or switched on. Never decoration.
- Status colours carry meaning only: good `#4cc38a`, bad `#f0625f`, caution `#f5a524`.
- The FKDR ramp keeps Hypixel's familiar order (grey, white, gold, orange, red) but toned to sit
  together. Stars are Hypixel's own: each prestige's colours, digit by digit, with its bracket and star.

## Themes

Three presets share the same structure: *Gooseify Dark* (the default), *Midnight* (true black for
OLED screens, HUDs more opaque) and *Hypixel* (aqua accent, gold HUD titles). On top of a preset:
a custom accent, and a colourblind-safe option that swaps good/bad and the top of the FKDR scale
for Okabe-Ito colours (sky blue, orange, vermillion), which differ in lightness as well as hue. A
theme can be copied as JSON (every colour token by name) and pasted on another PC.

## Type

- Inter, carried inside the DLL, so it looks the same on every PC. Medium for text, SemiBold for
  titles and names. Digits are tabular (cut into the font), so columns don't jitter.
- Menu sizes at 1080p: 14 body, 12 descriptions, 20 page titles; scaled with the window height.
- HUD text follows the game's own GUI size (window height / 56) times the HUD size setting.
  Headers are 80% of that and muted.
- Every font is rasterised at the size it's drawn at and rebuilt when the window or a HUD size
  changes, so nothing is a scaled bitmap.
- Sentence case everywhere ("Bed Wars", "Finals"); acronyms stay as they are (FKDR, WLR).

## Icons

Lucide, merged into every font, drawn in the muted text colour. Only the icons listed in
`tools/fonts/make_fonts.py` are carried; add one there and rerun it to get a new `ICON_` define.

## Space and shape

- A 4 px grid. Panels pad 16 (menu) and 12 by 8 (HUDs).
- Radii nest: windows 12, controls 8, small badges 4. HUD panels 8.
- Depth comes from surface steps and hairlines, not shadows or glows.

## Menu

A 220 px sidebar on the darkest surface (mark and wordmark, search, three groups of pages, the close
key as a keycap) and the page on the window surface. A page is a title, a line about it, then
sections: a title over a card of rows. A row is a label with a muted description under it and the
control on the right, both centred in the row's height, rows split by hairlines. Controls: switches (accent when on), segmented
controls for modes, sliders with their value beside the track (never under the handle), fields with a Save button where a half-typed value mustn't apply,
swatches for the accent. The active nav item is a surface step with a hairline, its icon in the
accent. Search shows matching rows from every page under small page labels.

## HUDs

Every HUD is one component (`core/ui/hud.cpp`): panel, header (muted icon, title, muted detail),
rows, empty state. Default places keep clear of the chat (bottom left) and the hotbar (bottom
centre): overlay top left, notifications and quests top right, Session Stats above the chat, Game
HUD bottom right. Positions are stored as distances from the nearest corner in 1080p pixels.
A HUD the player hasn't moved makes way for the others; one they placed stays where they put it.

In the editor, the selected HUD's settings sit beside it, never over it or past the screen edge, and
hide during a drag. The toolbar moves to the bottom when a HUD is under it.

## Legibility floors

- HUD panels are 94% opaque (95% in Midnight), so muted text, "no data" dashes and red values keep
  4.5:1 even over snow or a white sky. The values above were chosen against that worst case.
- Text never drops below 12 px, whatever the window, HUD or menu size.
- A HUD's own opacity can't go below 70%: any lower and white text is lost over snow.
- Below 720p the overlay leaves out Finals, Wins, Beds and BBLR and uses compact rows.
- A team is its stripe and its letter (R, B, G...), never colour alone. A tag nobody has verified has a question mark
  (`BC?`), not only a paler colour.
- The menu works from the keyboard: Tab and the arrows move a visible focus ring through every
  control; Space or Enter uses it. Esc leaves a text field, then clears the search, then leaves the
  HUD editor, and only then closes the menu.

## Player tables

One column set (`core/ui/columns.cpp`) draws both the overlay and the tab list. The signature lives
here: a 3 px stripe in the player's team colour at the start of each row, in the panel's padding,
so the names stay aligned. Your own row uses the strong weight. States: loading is placeholder bars
(no spinner), a player nobody is looking up is a dash, a nick is a small tinted badge, an error is muted text with an icon-only retry.
While stats load, the order changes at most every 2 seconds. A tab list too long for the screen wraps into up to four
tables side by side.

## Motion

Short and purposeful: 120 to 200 ms, one ease-out curve. Hover and press change colour; the menu
fades and rises a few pixels when it opens; notifications slide in. *Reduce motion* turns it off.

## Copy

- No exclamation marks, no trailing periods on labels and short hints.
- Empty states say what will appear and when ("Players fill in when a game starts").
- Numbers keep one format per column.
