# disco-parrot

A daily Disco Elysium quote for your desktop, in two forms:

- `wallpaper/` — a native Wayland wallpaper built with Qt 6 and LayerShellQt
  that draws quotes on a configurable background and rotates them
  every day at a configurable local time.
- `disco-parrot` — a Python CLI that prints the same daily quote or delivers
  it as a desktop notification.

Both read dialogues directly from the Elysia SQLite database and share the
speaker and quote filters in `config.json`. An empty quote selection uses
every eligible dialogue; users can curate their own list in the GUI or TUI.

## Native Wayland wallpaper (Qt 6)

The Qt program creates one `wlr-layer-shell` background surface per selected
monitor. It renders the background image, darkened overlay, wrapped quote,
and speaker directly in a Wayland window; it does not generate image files or
delegate wallpaper changes to another program.

It requires:

- A Wayland compositor with `wlr-layer-shell-unstable-v1` support (for
  example Hyprland, Sway, or River).
- Qt 6 with the Qt GUI and SQLite SQL driver modules.
- LayerShellQt 6.
- Qt's Wayland platform plugin (the program refuses to run on X11 or a
  non-Wayland Qt platform).

On Arch, the packages used by this checkout are `qt6-base` and
`layer-shell-qt`. `noto-fonts` supplies the default fonts, though Qt falls
back through fontconfig if they are not installed.

### Build

```sh
mkdir -p wallpaper/build
qmake6 -o wallpaper/build/Makefile wallpaper/disco-parrot-wallpaper.pro
make -C wallpaper/build -j"$(nproc)"
```

The default config and database paths are compiled from the repository root,
so the binary can be launched from any directory. Use `--config FILE` or
`--db FILE` to override them.

### Run

```sh
./wallpaper/build/disco-parrot-wallpaper daemon
```

The daemon stays running, repaints on each daily cutover, watches
`config.json` for edits, and handles monitor hotplug. Running the program
without a subcommand prints usage and exits instead of starting the daemon.

```text
Usage: disco-parrot-wallpaper <command> [options]

Commands:
  daemon    Start the native Wayland wallpaper daemon
  next      Advance the running daemon to the next quote
  configure Open the Qt GUI configuration editor
  tui       Open the terminal configuration editor
  preview   Render one wallpaper image and exit
```

Stop any other wallpaper layer manager (for example `wayle wallpaper cycle` /
awww) while this is running: two background layer surfaces have no portable
stacking guarantee.

For Hyprland, autostart it with the rest of the session:

```lua
hl.exec_cmd("~/Documents/GitHub/disco-parrot/wallpaper/build/disco-parrot-wallpaper daemon")
```

A systemd user unit is also provided:

```sh
mkdir -p ~/.config/systemd/user
cp systemd/disco-parrot-wallpaper.service ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now disco-parrot-wallpaper.service
```

The unit assumes this repository is at `~/Documents/GitHub/disco-parrot`.
Edit `ExecStart` if it lives elsewhere. If the user manager does not import
the Wayland session environment, make sure `WAYLAND_DISPLAY` and
`XDG_RUNTIME_DIR` are available to its services.

### Cycle to the next quote

With the wallpaper service running, advance it immediately:

```sh
./wallpaper/build/disco-parrot-wallpaper next
```

The command contacts the running service through a user-only local socket at
`$XDG_RUNTIME_DIR/disco-parrot-wallpaper.sock` (falling back to a
user-specific path in the temporary directory when `XDG_RUNTIME_DIR` is not
set). It prints the new quote, changes the quote shown on every wallpaper
window, and leaves the background unchanged. Running `next` again advances
again, wrapping around the eligible quote list.

The selected quote is remembered in
`$XDG_STATE_HOME/disco-parrot-wallpaper/state.json` (normally
`~/.local/state/disco-parrot-wallpaper/state.json`). The override survives
configuration reloads and service restarts, but only for the current logical
day: at the next scheduled `change_time` it is cleared and normal date-based
selection resumes. If a speaker-whitelist or quote-id change removes the
overridden quote, the service logs a warning, clears the override, and
returns to scheduled selection. `next` exits non-zero with an error when the
wallpaper service is not running.

### Configure with the GUI

Open the Qt GUI settings editor:

```sh
./wallpaper/build/disco-parrot-wallpaper configure
```

The editor reads the same `config.json` and writes it atomically when you
press **Save**. Canceling leaves the file unchanged. It provides:

- Background file or directory picker, with a button to clear back to the
  built-in backdrop
- Daily local cutover time or fixed interval schedule, plus
  connected-monitor selection
- Overlay slider, font selectors, quote and speaker font sizes, color pickers,
  and alignment selection
- Searchable speaker checklist with quote counts and select-all/allow-all
  actions
- Searchable **Quotes** tab over every SQLite dialogue, with checkboxes for
  curating a specific quote pool, select/clear-visible actions, and a
  count of matched, total, and selected dialogues
- Live rendered preview that updates as settings change and uses the current
  date, speaker whitelist, quote selection, background, and appearance
  settings
- **Next quote** button beside the preview that cycles through currently
  eligible dialogues without changing the saved configuration; appearance
  edits keep the quote you are previewing when it remains eligible

The GUI can be opened while the daemon is running or stopped. A running
daemon notices the saved `config.json` and applies it without a restart.
Saving is blocked if the speaker and quote filters leave no eligible
dialogues. Use `--config FILE` or `--db FILE` to edit or preview against
different files.

### Configure in the terminal (TUI)

Open the full-screen terminal configurator:

```sh
./wallpaper/build/disco-parrot-wallpaper tui
```

The TUI edits the same `config.json` and uses the same validation and atomic
save behavior as the GUI. It provides five tabs:

- **General** — background path, Daily/Fixed interval schedule mode, local
  cutover time, interval in minutes, and comma-separated monitor names
- **Appearance** — overlay, quote and speaker fonts and sizes, colors, and
  alignment
- **Speakers** — searchable checklist with quote counts, select-all, and
  clear-all actions
- **Quotes** — searchable checklist over every dialogue from SQLite, showing
  each quote's `conversation:dialogue` ID, speaker, and text
- **Preview** — a scrollable summary of the selected logical date, quote,
  background choice, selected quote count, eligible dialogue count, and
  current appearance settings

Use `Tab`, `Shift-Tab`, or `1`–`5` to switch tabs. `↑`/`↓` moves the
selection, `Enter` edits or activates, `Space` toggles speaker checkboxes,
`←`/`→` adjusts appearance values, and `s` or `Ctrl-S` saves. Pressing `q`
while there are unsaved changes asks for confirmation before discarding them;
`Esc` cancels an edit or a pending quit. For speaker filtering, press `/` and
type a name; `a` selects all speakers and `c` clears the selection (an empty
selection allows every speaker). The Quotes tab uses the same keys: `/`
searches by text, speaker, or dialogue ID, `Space` toggles the current quote,
`a` selects all filtered dialogues, and `c` clears the entire quote selection.

The TUI requires an interactive terminal and exits with an error when stdin
or stdout is redirected. Like the GUI, it can be opened while the daemon is
running or stopped, and a running daemon reloads the saved file automatically.
Use `--config FILE` or `--db FILE` to target different files.

### Preview one wallpaper

Use `--output` to render a PNG and exit without creating a Wayland window:

```sh
./wallpaper/build/disco-parrot-wallpaper preview \
  --at 2026-12-21T09:30 \
  --size 1920x1080 \
  --output /tmp/disco-preview.png
```

`--at` accepts an ISO date or date-time and is useful for previewing the
cutover. `--size` defaults to `1920x1080`.

### Wallpaper configuration

Settings live in `config.json` at the repository root, which is listed in
`.gitignore` so personal paths and choices are never committed. The portable
defaults are tracked in `config.default.json` with an empty `background`
(built-in backdrop).

If `config.json` does not exist, the Qt commands create it by copying
`config.default.json` on first run, while the Python CLI falls back to reading
`config.default.json` directly. You can also create it manually:

```sh
cp config.default.json config.json
```

Set `background` to an image file, a directory, or `""` for the built-in
backdrop; `~` and paths relative to `config.json` are supported.

```json
{
  "speakers": ["Shivers", "Inland Empire", "Volition"],
  "quote_ids": ["778:11", "572:19"],
  "wallpaper": {
    "change_time": "09:00",
    "interval_minutes": 0,
    "background": "~/Documents/GitHub/dotfiles/wallpapers",
    "monitors": [],
    "overlay_opacity": 0.62,
    "font": "Noto Serif",
    "font_size": 64,
    "speaker_font": "Noto Sans",
    "speaker_font_size": 22,
    "colors": {
      "quote": "#f3eee2",
      "speaker": "#d8b46a"
    },
    "alignment": "center"
  }
}
```

| Key | Default | Meaning |
| --- | --- | --- |
| `speakers` | `[]` | Shared speaker whitelist. An empty list allows every speaker. |
| `quote_ids` | `[]` | Optional user-curated `conversation:dialogue` IDs. Empty allows every dialogue after speaker filtering; non-empty restricts the pool to those IDs. Manage this list in the GUI or TUI **Quotes** tab, or edit it directly. |
| `wallpaper.change_time` | `"00:00"` | Local 24-hour `HH:MM` cutover used in daily mode (`interval_minutes` is `0`). |
| `wallpaper.interval_minutes` | `0` | Schedule mode. `0` rotates once daily at `change_time`. A positive value from `1` to `525600` rotates every N minutes, aligned to Unix epoch boundaries (for example `60` at the top of each hour and `5` on five-minute boundaries). |
| `wallpaper.background` | `""` | Empty uses the built-in backdrop. Otherwise an image file or directory. `~` and paths relative to `config.json` are supported. A directory selects a supported image deterministically for each logical day and never repeats the same background two days in a row. |
| `wallpaper.monitors` | `[]` | Empty draws on every monitor. Otherwise a list of output names, matched case-insensitively (for example `["eDP-1"]`; see `hyprctl monitors`). |
| `wallpaper.overlay_opacity` | `0.62` | Black overlay strength over the background, from `0.0` to `1.0`. |
| `wallpaper.font` | `"Noto Serif"` | Quote font family. |
| `wallpaper.font_size` | `64` | Maximum quote font size at 1920x1080; scaled for the monitor and reduced automatically when needed to fit the quote. |
| `wallpaper.speaker_font` | `"Noto Sans"` | Speaker font family. |
| `wallpaper.speaker_font_size` | `22` | Maximum speaker font size at 1920x1080. |
| `wallpaper.colors.quote` | `"#f3eee2"` | Quote color. |
| `wallpaper.colors.speaker` | `"#d8b46a"` | Speaker color. |
| `wallpaper.alignment` | `"center"` | Text alignment: `"left"`, `"center"`, or `"right"`. |

The program watches `config.json`. Saving a valid change applies it without
a restart, including speakers, quote selection, cutover time, monitors,
background, and rendering settings. Invalid JSON or invalid values are logged
and the last valid configuration stays active. Unknown quote IDs are reported
as warnings.

### Rotation schedule

The wallpaper supports two schedule modes:

- **Daily at a local time** (`"interval_minutes": 0`): at or after
  `change_time`, the logical date is today; before `change_time`, it is
  yesterday. A daily cutover at `09:00` therefore changes at 09:00 local time.
- **Fixed interval** (`"interval_minutes"` greater than `0`): the active
  period is `floor(Unix time / interval)`, so intervals are aligned to epoch
  boundaries. `60` changes at the top of each hour; `5` changes on each
  five-minute boundary; `90` changes every 90 minutes. Any whole number from
  1 to 525600 minutes is accepted.

The active period selects both the quote and (when `background` is a
directory) the background image. A `next` override remains active only within
that period; for a five-minute schedule it is cleared automatically at the
next five-minute boundary. The service checks the clock at most every 30
seconds, wakes precisely for nearby boundaries, catches up promptly after
suspend/resume, and does not need a separate systemd timer.

The GUI **General** tab offers a Daily/Fixed interval selector and an interval
value plus minutes/hours/days unit selector. The TUI **General** tab toggles
the mode on the Schedule row and edits the interval as any number of minutes.
Both show a human-readable summary such as `every 5 minutes` or
`every 1 hour 30 minutes`.

If a configured background is missing or unreadable, the program logs a
warning and uses the built-in backdrop. If a configured monitor is not
connected, it logs a warning and keeps running so hotplug can add it later.

## Notification CLI

The Python script prints or notifies today's quote. The wallpaper and
notifier choose the same quote for the same logical date.

```sh
./disco-parrot quote                   # print today's quote
./disco-parrot notify                  # show today's quote as a notification
./disco-parrot notify --hourly         # override the configured schedule with hourly periods
./disco-parrot quote --at 2026-12-19   # preview the quote for a given date
./disco-parrot speakers                # list available speakers and quote counts
```

The notification is sent with `notify-send`, using the speaker as the title
and the quote as the body. Without `--hourly`, the Python CLI follows the
configured daily cutover or fixed interval, so it matches the wallpaper for
the same period. The systemd timer controls *when notifications are sent*;
set its `OnCalendar=` schedule separately if you notify more often than daily.

### Quote and speaker filters

Edit `speakers` and `quote_ids` in `config.json` to restrict quotes for both
the wallpaper and the notification CLI:

```json
{
  "speakers": ["Volition", "Inland Empire", "Kim Kitsuragi"],
  "quote_ids": []
}
```

- An empty `speakers` list allows all speakers.
- An empty `quote_ids` list allows all dialogues that pass the speaker filter.
- A non-empty `quote_ids` list restricts the pool to those
  `conversation:dialogue` IDs. The `elysia:` prefix is accepted.
- Matching is case-insensitive and ignores extra whitespace.
- Run `./disco-parrot speakers` to list every speaker and its quote count;
  selected speakers are marked with `*`.
- Pass `--config FILE` to `quote`, `notify`, or `speakers` to use a different
  config file.
- Unknown speaker names and unknown quote IDs produce warnings. If the
  resulting eligible pool is empty, the CLI exits with an error.

### Daily notification (systemd user timer)

The units in `systemd/` run `disco-parrot notify` every day at 09:00 local
time. They assume this repository lives at `~/Documents/GitHub/disco-parrot`;
edit `ExecStart` in `disco-parrot.service` if it lives elsewhere.

```sh
mkdir -p ~/.config/systemd/user
cp systemd/disco-parrot.service systemd/disco-parrot.timer ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now disco-parrot.timer
```

Check or trigger it:

```sh
systemctl --user list-timers disco-parrot.timer
systemctl --user start disco-parrot.service   # send today's notification now
```

To rotate hourly instead of daily, add `--hourly` to `ExecStart` in
`disco-parrot.service` and change `OnCalendar=` in `disco-parrot.timer` to
`OnCalendar=hourly`, then run `systemctl --user daemon-reload` and
`systemctl --user restart disco-parrot.timer`.

## How the quote is chosen

1. The period key is the logical date in daily mode (`YYYY-MM-DD`), the epoch
   interval index in interval mode (`interval:N:INDEX`), or `YYYY-MM-DD-HH`
   with the Python CLI's explicit `--hourly` override, and is hashed with
   SHA-256.
2. The eligible quotes are split into two halves. Even period ordinals choose
   from the first half and odd period ordinals choose from the second half,
   using the hash to pick an index inside that half. Adjacent periods
   therefore choose from disjoint sets and can never repeat the same quote,
   even when the eligible list is small.
3. No state file, network access, or scheduled job is needed for the rotation
   itself.

Only the timer/process that applies the quote needs to be scheduled: the
systemd timer for notifications, or the always-running Qt wallpaper service
for the wallpaper.

## Quote data

Both programs query `dentries` directly from
`sources/elysia/db/DiscoElysium.db` in
[arda-y/elysia](https://github.com/arda-y/elysia) for personal,
non-commercial use (Disco Elysium © ZA/UM). No curated quote file is shipped
and no quote text is copied into this repository.

The runtime query reads every non-empty dialogue row with an actor, cleans
wrapping quotes, markdown emphasis, and inline stage directions, then removes
identical `(speaker, text)` duplicates while preserving the first
`conversation:dialogue` ID in database order. The current checkout yields
64,504 unique eligible dialogues. Out of the box every one of them can be
selected; users narrow the pool with `speakers` and `quote_ids` or by
checking specific entries in the configurator **Quotes** tab.

## Source data (git submodules)

The dialogue database is tracked as a git submodule rather than copied into
this repository:

- `sources/elysia` — the fan-extracted Disco Elysium dialogue database
  (`db/DiscoElysium.db`).

After cloning, initialize it with:

```sh
git submodule update --init --recursive
```

Both programs read `sources/elysia/db/DiscoElysium.db` directly at runtime.
No separate quote index or exported text file is required. To use another
compatible SQLite database, pass `--db FILE` to the wallpaper commands or the
Python CLI.

## Requirements

For the Qt wallpaper:

- Qt 6 (`qt6-base`) and LayerShellQt 6 (`layer-shell-qt`)
- `qmake6` and `make` to build
- A running Wayland session with layer-shell support

For the notification CLI:

- Python 3 (standard library only; `sqlite3` is used to read the Elysia
  database)
- `notify-send` (package `libnotify` on Arch) for `disco-parrot notify`
- A running notification daemon (for example `wayle notify`)

## Tests

Python:

```sh
python3 -m unittest discover -s tests -v
```

Qt wallpaper (run offscreen, no Wayland session needed):

```sh
mkdir -p wallpaper/build-tests
qmake6 -o wallpaper/build-tests/Makefile wallpaper/tests/wallpaper_tests.pro
make -C wallpaper/build-tests -j"$(nproc)"
QT_QPA_PLATFORM=offscreen ./wallpaper/build-tests/tst_wallpaper
```
