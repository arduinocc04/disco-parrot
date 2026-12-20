import datetime as dt
import importlib.machinery
import importlib.util
import json
import sqlite3
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SCRIPT = ROOT / "disco-parrot"


def load_module():
    loader = importlib.machinery.SourceFileLoader("disco_parrot", str(SCRIPT))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    module = importlib.util.module_from_spec(spec)
    loader.exec_module(module)
    return module


def make_db(path: Path) -> None:
    con = sqlite3.connect(path)
    try:
        con.executescript(
            """
            CREATE TABLE actors (id INT PRIMARY KEY, name TEXT);
            CREATE TABLE dentries (
                conversationid INT,
                id INT,
                actor INT,
                dialoguetext TEXT,
                PRIMARY KEY (conversationid, id)
            );
            INSERT INTO actors VALUES (1, 'Volition');
            INSERT INTO actors VALUES (2, 'Klaasje (Miss Oranje Disco Dancer)');
            INSERT INTO dentries VALUES (
                1, 1, 1,
                '"The road to healing is going to be a long one. Stay the course."'
            );
            INSERT INTO dentries VALUES (
                2, 1, 2,
                '"Mhm," she hums. "There is nothing on Mundi."'
            );
            INSERT INTO dentries VALUES (
                1, 2, 1,
                '"The road to healing is going to be a long one. Stay the course."'
            );
            INSERT INTO dentries VALUES (3, 1, 1, '0');
            INSERT INTO dentries VALUES (3, 2, 1, '   ');
            """
        )
        con.commit()
    finally:
        con.close()


class DiscoParrotTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.mod = load_module()
        cls.quotes = cls.mod.load_quotes()

    def test_quote_data_is_valid(self):
        self.assertGreater(len(self.quotes), 0)
        keys = set()
        for quote in self.quotes:
            self.assertTrue(quote["text"].strip())
            self.assertTrue(quote["speaker"].strip())
            self.assertRegex(quote["source"], r"^\d+:\d+$")
            key = (quote["speaker"], quote["text"])
            self.assertNotIn(key, keys, "duplicate speaker/text pair")
            keys.add(key)

    def test_same_period_same_quote(self):
        morning = dt.datetime(2026, 12, 19, 8, 0)
        evening = dt.datetime(2026, 12, 19, 23, 59)
        self.assertEqual(
            self.mod.pick_quote(self.quotes, morning),
            self.mod.pick_quote(self.quotes, evening),
        )

    def test_daily_rotation_never_repeats_back_to_back(self):
        start = dt.datetime(2026, 1, 1, 9, 0)
        previous = None
        for offset in range(366):
            current = self.mod.pick_quote(self.quotes, start + dt.timedelta(days=offset))
            if previous is not None:
                self.assertNotEqual(current, previous)
            previous = current

    def test_three_quote_cycle_never_repeats_back_to_back(self):
        quotes = self.quotes[:3]
        start = dt.datetime(2026, 1, 1, 9, 0)
        previous = None
        for offset in range(366):
            current = self.mod.pick_quote(quotes, start + dt.timedelta(days=offset))
            if previous is not None:
                self.assertNotEqual(current, previous)
            previous = current
            self.assertIn(current, quotes)

    def test_hourly_rotation_never_repeats_back_to_back(self):
        start = dt.datetime(2026, 12, 19, 0, 0)
        previous = None
        for offset in range(72):
            current = self.mod.pick_quote(
                self.quotes, start + dt.timedelta(hours=offset), hourly=True
            )
            if previous is not None:
                self.assertNotEqual(current, previous)
            previous = current

    def test_whitelist_filters_case_insensitively(self):
        selected, unmatched, unmatched_ids = self.mod.select_quotes(
            self.quotes, ["volition", "  inland empire "], []
        )
        self.assertEqual(unmatched, [])
        self.assertEqual(unmatched_ids, [])
        self.assertTrue(selected)
        self.assertEqual({q["speaker"] for q in selected}, {"Volition", "Inland Empire"})

    def test_empty_whitelist_allows_all(self):
        selected, unmatched, unmatched_ids = self.mod.select_quotes(self.quotes, [], [])
        self.assertEqual(selected, self.quotes)
        self.assertEqual(unmatched, [])
        self.assertEqual(unmatched_ids, [])

    def test_unknown_speaker_is_reported(self):
        selected, unmatched, unmatched_ids = self.mod.select_quotes(
            self.quotes, ["Volition", "Nobody"], []
        )
        self.assertEqual(unmatched, ["Nobody"])
        self.assertEqual(unmatched_ids, [])
        self.assertTrue(all(q["speaker"] == "Volition" for q in selected))

    def test_quote_ids_filter_and_unknown_ids_are_reported(self):
        quotes = [
            {"speaker": "Volition", "text": "Stay the course.", "source": "1:1"},
            {
                "speaker": "Klaasje",
                "text": "Mhm. There is nothing on Mundi.",
                "source": "2:1",
            },
        ]
        selected, unmatched, unmatched_ids = self.mod.select_quotes(
            quotes, [], ["elysia:2:1", "99:99"]
        )
        self.assertEqual(unmatched, [])
        self.assertEqual(unmatched_ids, ["99:99"])
        self.assertEqual(
            selected,
            [
                {
                    "speaker": "Klaasje",
                    "text": "Mhm. There is nothing on Mundi.",
                    "source": "2:1",
                }
            ],
        )

    def test_cli_quote_matches_picker(self):
        when = "2026-12-19T09:00"
        result = subprocess.run(
            [str(SCRIPT), "quote", "--at", when],
            check=True,
            capture_output=True,
            text=True,
        )
        expected = self.mod.pick_quote(self.quotes, dt.datetime.fromisoformat(when))
        self.assertEqual(result.stdout.strip(), self.mod.format_quote(expected))

    def test_extract_quote_text_cleans_markup_and_stage_directions(self):
        self.assertEqual(
            self.mod.extract_quote_text('"Mhm," she hums. "Yes -- *sir*."'),
            "Mhm. Yes — sir.",
        )
        self.assertEqual(
            self.mod.extract_quote_text("TRUE LOVE\nONLY -- NOW"),
            "TRUE LOVE\nONLY — NOW",
        )

    def test_load_quotes_reads_database_directly(self):
        with tempfile.TemporaryDirectory() as tmp:
            db = Path(tmp) / "DiscoElysium.db"
            make_db(db)
            self.assertEqual(
                self.mod.load_quotes(db),
                [
                    {
                        "speaker": "Volition",
                        "text": "The road to healing is going to be a long one. Stay the course.",
                        "source": "1:1",
                    },
                    {
                        "speaker": "Klaasje",
                        "text": "Mhm. There is nothing on Mundi.",
                        "source": "2:1",
                    },
                ],
            )

    def test_load_config_reads_quote_ids(self):
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / "config.json"
            config.write_text(
                json.dumps({"speakers": ["Volition"], "quote_ids": ["1:1"]}),
                encoding="utf-8",
            )
            self.assertEqual(
                self.mod.load_config(config),
                {
                    "speakers": ["Volition"],
                    "quote_ids": ["1:1"],
                    "change_time_seconds": 0,
                    "interval_minutes": 0,
                },
            )
            config.write_text(json.dumps({"quote_ids": "not-a-list"}), encoding="utf-8")
            with self.assertRaises(ValueError):
                self.mod.load_config(config)

    def test_load_config_reads_schedule_and_rejects_invalid_values(self):
        with tempfile.TemporaryDirectory() as tmp:
            config_path = Path(tmp) / "config.json"
            config_path.write_text(
                json.dumps(
                    {
                        "wallpaper": {
                            "change_time": "09:30",
                            "interval_minutes": 5,
                        }
                    }
                ),
                encoding="utf-8",
            )
            loaded = self.mod.load_config(config_path)
            self.assertEqual(loaded["change_time_seconds"], 9 * 3600 + 30 * 60)
            self.assertEqual(loaded["interval_minutes"], 5)

            for wallpaper in (
                {"change_time": "24:00"},
                {"interval_minutes": -1},
                {"interval_minutes": 1.5},
                {"interval_minutes": 525601},
            ):
                config_path.write_text(
                    json.dumps({"wallpaper": wallpaper}), encoding="utf-8"
                )
                with self.assertRaises(ValueError):
                    self.mod.load_config(config_path)

    def test_missing_default_config_falls_back_to_tracked_template(self):
        with tempfile.TemporaryDirectory() as tmp:
            missing = Path(tmp) / "config.json"
            loaded = self.mod.load_config(missing, missing_ok=True)
            template = self.mod.load_config(
                self.mod.DEFAULT_CONFIG_FILE, missing_ok=False
            )
            self.assertEqual(loaded, template)
            with self.assertRaises(FileNotFoundError):
                self.mod.load_config(missing, missing_ok=False)

    def test_schedule_aware_quote_selection(self):
        quotes = self.quotes[:5]
        before = dt.datetime(2026, 12, 21, 10, 7, 30, tzinfo=dt.timezone.utc)
        same_period = before.replace(minute=9, second=59)
        next_period = before.replace(minute=10, second=0)
        self.assertEqual(
            self.mod.pick_quote(quotes, before, interval_minutes=5),
            self.mod.pick_quote(quotes, same_period, interval_minutes=5),
        )
        self.assertNotEqual(
            self.mod.pick_quote(quotes, before, interval_minutes=5),
            self.mod.pick_quote(quotes, next_period, interval_minutes=5),
        )

        cutover = 9 * 3600 + 30 * 60
        self.assertEqual(
            self.mod.pick_quote(
                quotes,
                dt.datetime(2026, 12, 21, 8, 59),
                change_time_seconds=cutover,
            ),
            self.mod.pick_quote(
                quotes,
                dt.datetime(2026, 12, 20, 12, 0),
                change_time_seconds=cutover,
            ),
        )

    def test_missing_database_fails_cleanly(self):
        result = subprocess.run(
            [str(SCRIPT), "quote", "--db", "/nonexistent/DiscoElysium.db"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(result.returncode, 1)
        self.assertIn("disco-parrot:", result.stderr)
        self.assertIn("git submodule", result.stderr)

    def test_cli_respects_whitelist(self):
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / "config.json"
            config.write_text(json.dumps({"speakers": ["Volition"]}), encoding="utf-8")
            result = subprocess.run(
                [str(SCRIPT), "quote", "--config", str(config), "--at", "2026-12-19"],
                check=True,
                capture_output=True,
                text=True,
            )
        self.assertTrue(result.stdout.strip().endswith("— Volition"))

    def test_cli_respects_quote_ids(self):
        expected = self.quotes[0]
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / "config.json"
            config.write_text(
                json.dumps({"quote_ids": [expected["source"]]}), encoding="utf-8"
            )
            result = subprocess.run(
                [str(SCRIPT), "quote", "--config", str(config), "--at", "2026-12-19"],
                check=True,
                capture_output=True,
                text=True,
            )
        self.assertEqual(result.stdout.strip(), self.mod.format_quote(expected))

    def test_cli_respects_interval_schedule(self):
        candidates = self.quotes[:5]
        when = dt.datetime(2026, 12, 21, 10, 7, 30)
        expected = self.mod.pick_quote(candidates, when, interval_minutes=5)
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / "config.json"
            config.write_text(
                json.dumps(
                    {
                        "quote_ids": [quote["source"] for quote in candidates],
                        "wallpaper": {"interval_minutes": 5},
                    }
                ),
                encoding="utf-8",
            )
            result = subprocess.run(
                [
                    str(SCRIPT),
                    "quote",
                    "--config",
                    str(config),
                    "--at",
                    "2026-12-21T10:07:30",
                ],
                check=True,
                capture_output=True,
                text=True,
            )
        self.assertEqual(result.stdout.strip(), self.mod.format_quote(expected))

    def test_cli_fails_when_no_speaker_matches(self):
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / "config.json"
            config.write_text(json.dumps({"speakers": ["Nobody"]}), encoding="utf-8")
            result = subprocess.run(
                [str(SCRIPT), "quote", "--config", str(config)],
                capture_output=True,
                text=True,
            )
        self.assertEqual(result.returncode, 1)
        self.assertIn("no dialogues match", result.stderr)

    def test_cli_speakers_lists_names(self):
        result = subprocess.run(
            [str(SCRIPT), "speakers"],
            check=True,
            capture_output=True,
            text=True,
        )
        self.assertIn("Volition", result.stdout)
        self.assertIn("No whitelist configured", result.stdout)

    def test_cli_speakers_marks_whitelist(self):
        with tempfile.TemporaryDirectory() as tmp:
            config = Path(tmp) / "config.json"
            config.write_text(json.dumps({"speakers": ["volition"]}), encoding="utf-8")
            result = subprocess.run(
                [str(SCRIPT), "speakers", "--config", str(config)],
                check=True,
                capture_output=True,
                text=True,
            )
        self.assertIn("* Volition", result.stdout)
        self.assertIn("1 selected", result.stdout)


if __name__ == "__main__":
    unittest.main()
