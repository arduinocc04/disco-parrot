# disco-parrot

[![Version](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2Farduinocc04%2Fdisco-parrot%2Fmain%2Fbadges%2Fversion.json)](https://github.com/arduinocc04/disco-parrot/tags)
[![AUR](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2Farduinocc04%2Fdisco-parrot%2Fmain%2Fbadges%2Faur.json)](https://aur.archlinux.org/packages/disco-parrot-git)
[![License](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2Farduinocc04%2Fdisco-parrot%2Fmain%2Fbadges%2Flicense.json)](LICENSE)

A daily Disco Elysium quote on your wayland desktop.
- users can curate their own list in the GUI.

## Source data (git submodules)

The dialogue database is tracked as a git submodule rather than copied into
this repository:

- `sources/elysia` — the fan-extracted Disco Elysium dialogue database
  (`db/DiscoElysium.db`).

## Install
### Requirements
- A Wayland compositor with `wlr-layer-shell-unstable-v1` (e.g. Hyprland)
- Qt 6 with the Qt GUI and SQLite SQL driver modules.
- LayerShellQt 6.
- Qt's Wayland platform plugin (the program refuses to run on X11 or a
  non-Wayland Qt platform).
- `qt6-base`, `make` for build
### Arch
It's on AUR!
- `aur sync disco-parrot-git`
### Manual

for Disco Elysium quotes db:
```sh
git submodule update --init --recursive
```

Build:
```sh
mkdir -p build
qmake6 -o build/Makefile disco-parrot.pro
make -C build -j"$(nproc)"
```

## Usage
```sh
./build/disco-parrot daemon
```
The daemon stays running, repaints on each daily cutover, watches
`~/.config/disco-parrot/config.json` for edits.

```text
Usage: disco-parrot <command> [options]

Commands:
  daemon    Start the native Wayland wallpaper daemon
  next      Advance the running daemon to the next quote
  configure Open the Qt GUI configuration editor
  preview   Render one wallpaper image and exit
```

### Preview one wallpaper

Use `--output` to render a PNG and exit without creating a Wayland window:

```sh
./build/disco-parrot preview \
  --at 2026-12-21T09:30 \
  --size 1920x1080 \
  --output /tmp/disco-preview.png
```

`--at` accepts an ISO date or date-time and is useful for previewing the
cutover. `--size` defaults to `1920x1080`.

### Wallpaper configuration

Settings live in `~/.config/disco-parrot/config.json` (or
`$XDG_CONFIG_HOME/disco-parrot/config.json` when `XDG_CONFIG_HOME` is set).
If it does not exist, the `daemon`, `configure`, and `preview` commands create
it by copying `config.default.json` on first run.

The program watches the configuration file. Saving a valid change applies it
without a restart.

## License

The source code in this repository is licensed under the MIT License. See
[`LICENSE`](LICENSE).

This license applies only to this project's source code. It does not cover the
Disco Elysium quotes, dialogue data, or the `sources/elysia` submodule, which
remain the property of their respective rights holders. Disco Elysium and its
dialogue are © ZA/UM. This project is unofficial and is not affiliated with or
endorsed by ZA/UM.
