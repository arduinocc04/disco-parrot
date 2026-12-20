# disco-parrot

A random Disco Elysium quote every day, delivered as a desktop notification.

The quote for a given day (or hour) is chosen deterministically from the
curated dialogue ids in `quote_ids.txt`, resolved against the Elysia SQLite
database in `sources/elysia`, so it stays the same no matter how often the
script runs and automatically changes at midnight (or on the hour with
`--hourly`). The picker also avoids showing the same quote two periods in a
row.

## Usage

```sh
./disco-parrot quote                   # print today's quote
./disco-parrot notify                  # show today's quote as a notification
./disco-parrot notify --hourly         # rotate every hour instead of every day
./disco-parrot quote --at 2026-12-19   # preview the quote for a given date
./disco-parrot speakers                # list available speakers and quote counts
```

The notification is sent with `notify-send`, using the speaker as the title
and the quote as the body.

## Speaker whitelist

Edit `config.json` next to the script to restrict quotes to specific speakers:

```json
{
  "speakers": ["Volition", "Inland Empire", "Kim Kitsuragi"]
}
```

- An empty list (or a missing `config.json`) allows all speakers.
- Matching is case-insensitive and ignores extra whitespace.
- Run `./disco-parrot speakers` to list every speaker and its quote count;
  selected speakers are marked with `*`.
- Pass `--config FILE` to `quote`, `notify`, or `speakers` to use a different
  config file.
- Unknown speaker names produce a warning. If the whitelist matches no quotes
  at all, the script exits with an error.

## Daily notification (systemd user timer)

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

1. The current date (`YYYY-MM-DD`, or `YYYY-MM-DD-HH` with `--hourly`) is
   hashed with SHA-256.
2. The hash selects an index in the eligible quotes (the curated ids in
   `quote_ids.txt`, loaded directly from `sources/elysia/db/DiscoElysium.db`
   and filtered by the speaker whitelist in `config.json` if one is set).
3. If that index matches the previous period's index, the next quote is used
   so the same quote never appears twice in a row.

No state file, network access, or scheduled job is needed for the rotation
itself — only the timer that sends the notification.

## Quote data

`quote_ids.txt` lists 297 curated `conversation:dialogue` references from the
Disco Elysium dialogue database in
[arda-y/elysia](https://github.com/arda-y/elysia), selected for personal,
non-commercial use (Disco Elysium © ZA/UM). The script reads each row's speaker
and text directly from `sources/elysia/db/DiscoElysium.db`; no quote text is
copied into this repository. Wrapping quotes, markdown emphasis, and inline
stage directions are cleaned up at read time.

Add, remove, or reorder quote ids in `quote_ids.txt` (one `conversation:dialogue`
id per line; lines starting with `#` are comments), then run
`./disco-parrot quote` to preview. To add an id without copying text, use the
helper below.

## Source data (git submodules)

The dialogue database is tracked as a git submodule rather than copied into
this repository:

- `sources/elysia` — the fan-extracted Disco Elysium dialogue database
  (`db/DiscoElysium.db`).

After cloning, initialize it with:

```sh
git submodule update --init --recursive
```

The notification script reads `sources/elysia/db/DiscoElysium.db` directly at
runtime. `tools/quotes_from_sources.py` reads the same checkout to maintain
`quote_ids.txt`:

```sh
# Rank candidate lines from the Elysia database (skips quotes already present)
python3 tools/quotes_from_sources.py extract --speaker Volition --limit 20

# Add a quote id to quote_ids.txt (validates it against the database)
python3 tools/quotes_from_sources.py add 778:11

# Verify every id resolves to unique, non-empty quote text
python3 tools/quotes_from_sources.py verify
```

`verify` exits non-zero if an id is missing or resolves to empty or duplicate
quote text. To use a different database or id list, pass `--db FILE` or
`--ids FILE` to `quote`, `notify`, or `speakers`.

## Requirements

- Python 3 (standard library only; `sqlite3` is used to read the Elysia database)
- `notify-send` (package `libnotify` on Arch)
- A running notification daemon (you already use `wayle notify`)

## Tests

```sh
python3 -m unittest discover -s tests -v
```
