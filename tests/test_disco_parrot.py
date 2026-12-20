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
        texts = set()
        for quote in self.quotes:
            self.assertTrue(quote["text"].strip())
            self.assertTrue(quote["speaker"].strip())
            self.assertNotIn(quote["text"], texts, "duplicate quote text")
            texts.add(quote["text"])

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
        selected, unmatched = self.mod.select_quotes(
            self.quotes, ["volition", "  inland empire "]
        )
        self.assertEqual(unmatched, [])
        self.assertTrue(selected)
        self.assertEqual({q["speaker"] for q in selected}, {"Volition", "Inland Empire"})

    def test_empty_whitelist_allows_all(self):
        selected, unmatched = self.mod.select_quotes(self.quotes, [])
        self.assertEqual(selected, self.quotes)
        self.assertEqual(unmatched, [])

    def test_unknown_speaker_is_reported(self):
        selected, unmatched = self.mod.select_quotes(self.quotes, ["Volition", "Nobody"])
        self.assertEqual(unmatched, ["Nobody"])
        self.assertTrue(all(q["speaker"] == "Volition" for q in selected))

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

    def test_load_quote_ids_skips_comments_and_duplicates(self):
        with tempfile.TemporaryDirectory() as tmp:
            ids = Path(tmp) / "ids.txt"
            ids.write_text("# comment\n\n1:2\nelysia:1:2\n3:4\n", encoding="utf-8")
            self.assertEqual(self.mod.load_quote_ids(ids), [(1, 2), (3, 4)])
        with tempfile.TemporaryDirectory() as tmp:
            ids = Path(tmp) / "ids.txt"
            ids.write_text("not-an-id\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                self.mod.load_quote_ids(ids)

    def test_load_quotes_reads_database_directly(self):
        with tempfile.TemporaryDirectory() as tmp:
            db = Path(tmp) / "DiscoElysium.db"
            ids = Path(tmp) / "ids.txt"
            make_db(db)
            ids.write_text("1:1\nelysia:2:1\n", encoding="utf-8")
            self.assertEqual(
                self.mod.load_quotes(db, ids),
                [
                    {
                        "speaker": "Volition",
                        "text": "The road to healing is going to be a long one. Stay the course.",
                    },
                    {
                        "speaker": "Klaasje",
                        "text": "Mhm. There is nothing on Mundi.",
                    },
                ],
            )

    def test_load_quotes_reports_missing_id(self):
        with tempfile.TemporaryDirectory() as tmp:
            db = Path(tmp) / "DiscoElysium.db"
            ids = Path(tmp) / "ids.txt"
            make_db(db)
            ids.write_text("99:99\n", encoding="utf-8")
            with self.assertRaises(ValueError):
                self.mod.load_quotes(db, ids)

    def test_missing_database_fails_cleanly(self):
        result = subprocess.run(
            [str(SCRIPT), "quote", "--db", "/nonexistent/DiscoElysium.db"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(result.returncode, 1)
        self.assertIn("disco-parrot:", result.stderr)
        self.assertIn("git submodule", result.stderr)

    def test_missing_ids_file_fails_cleanly(self):
        result = subprocess.run(
            [str(SCRIPT), "quote", "--ids", "/nonexistent/quote_ids.txt"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(result.returncode, 1)
        self.assertIn("disco-parrot:", result.stderr)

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
        self.assertIn("no quotes match", result.stderr)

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
