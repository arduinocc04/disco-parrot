import contextlib
import importlib.machinery
import importlib.util
import io
import sqlite3
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOL = ROOT / "tools" / "quotes_from_sources.py"


def load_tool():
    loader = importlib.machinery.SourceFileLoader("quotes_from_sources", str(TOOL))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    module = importlib.util.module_from_spec(spec)
    sys.modules[loader.name] = module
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
            INSERT INTO actors VALUES (3, 'Cuno');
            INSERT INTO dentries VALUES (
                1, 1, 1,
                '"The road to healing is going to be a long one. Stay the course."'
            );
            INSERT INTO dentries VALUES (
                1, 2, 1,
                '"The road to healing is going to be a long one. Stay the course."'
            );
            INSERT INTO dentries VALUES (
                2, 1, 2,
                '"Mhm," she hums. "There is nothing on Mundi."'
            );
            INSERT INTO dentries VALUES (3, 1, 3, '"Fuck does Cuno care?"');
            """
        )
        con.commit()
    finally:
        con.close()


class QuotesFromSourcesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.mod = load_tool()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.tmp_path = Path(self.tmp.name)
        self.db = self.tmp_path / "DiscoElysium.db"
        make_db(self.db)

    def test_extract_quote_text_normalizes_markup_and_speech(self):
        self.assertEqual(
            self.mod.extract_quote_text('"Mhm," she hums. "Yes -- *sir*."'),
            "Mhm. Yes — sir.",
        )
        self.assertEqual(
            self.mod.extract_quote_text("TRUE LOVE\nONLY -- NOW"),
            "TRUE LOVE\nONLY — NOW",
        )

    def test_parse_elysia_ref_accepts_prefixed_and_plain_ids(self):
        self.assertEqual(self.mod.parse_elysia_ref("12:34"), (12, 34))
        self.assertEqual(self.mod.parse_elysia_ref("elysia:12:34"), (12, 34))
        with self.assertRaises(ValueError):
            self.mod.parse_elysia_ref("12")
        with self.assertRaises(ValueError):
            self.mod.parse_elysia_ref("a:b")

    def test_fetch_elysia_quote_cleans_text_and_aliases_speaker(self):
        quote = self.mod.fetch_elysia_quote(self.db, "2:1")
        self.assertEqual(quote["speaker"], "Klaasje")
        self.assertEqual(quote["text"], "Mhm. There is nothing on Mundi.")
        self.assertEqual(quote["source"], "2:1")
        with self.assertRaises(ValueError):
            self.mod.fetch_elysia_quote(self.db, "99:99")

    def test_load_quote_ids_skips_comments_and_duplicates(self):
        ids = self.tmp_path / "ids.txt"
        ids.write_text("# comment\n\n1:2\nelysia:1:2\n3:4\n", encoding="utf-8")
        self.assertEqual(self.mod.load_quote_ids(ids), [(1, 2), (3, 4)])
        ids.write_text("not-an-id\n", encoding="utf-8")
        with self.assertRaises(ValueError):
            self.mod.load_quote_ids(ids)

    def test_add_ids_appends_and_skips_duplicates(self):
        ids = self.tmp_path / "ids.txt"
        added, skipped = self.mod.add_ids(ids, self.db, ["2:1", "elysia:2:1"])
        self.assertEqual(added, ["2:1"])
        self.assertEqual(skipped, ["2:1"])
        self.assertEqual(self.mod.load_quote_ids(ids), [(2, 1)])
        self.assertIn("#", ids.read_text(encoding="utf-8"))
        with self.assertRaises(ValueError):
            self.mod.add_ids(ids, self.db, ["99:99"])
        self.assertEqual(self.mod.load_quote_ids(ids), [(2, 1)])

    def test_extract_candidates_filters_speakers_and_existing_quotes(self):
        candidates = self.mod.extract_candidates(
            self.db,
            speakers=["Volition"],
            min_chars=10,
            max_chars=300,
            limit=10,
        )
        self.assertTrue(candidates)
        self.assertTrue(all(item["speaker"] == "Volition" for item in candidates))
        self.assertEqual({item["id"] for item in candidates}, {"1:1"})

        filtered = self.mod.extract_candidates(
            self.db,
            speakers=["Volition"],
            min_chars=10,
            max_chars=300,
            limit=10,
            existing_quotes=[
                {
                    "speaker": "Volition",
                    "text": "The road to healing is going to be a long one. Stay the course.",
                }
            ],
        )
        self.assertEqual(filtered, [])

    def test_verify_ids_reports_success_and_failures(self):
        ids = self.tmp_path / "ids.txt"
        ids.write_text("1:1\n2:1\n99:99\n1:2\n", encoding="utf-8")
        report = self.mod.verify_ids(ids, self.db)
        self.assertEqual(report.total, 4)
        self.assertEqual(report.verified, 2)
        self.assertEqual(len(report.failures), 2)
        self.assertTrue(any("99:99" in failure for failure in report.failures))
        self.assertTrue(any("duplicate" in failure for failure in report.failures))

    def test_cli_verify_exits_cleanly(self):
        ids = self.tmp_path / "ids.txt"
        ids.write_text("1:1\n2:1\n", encoding="utf-8")
        with contextlib.redirect_stdout(io.StringIO()):
            code = self.mod.main(
                ["verify", "--ids", str(ids), "--db", str(self.db)]
            )
        self.assertEqual(code, 0)

    def test_project_ids_verify_against_submodule(self):
        db_path = self.mod.ELYSIA_DB
        if not db_path.exists():
            self.skipTest("source submodule is not initialized")
        report = self.mod.verify_ids(self.mod.QUOTE_IDS_FILE, db_path)
        self.assertGreater(report.total, 0)
        self.assertEqual(report.failures, [])
        self.assertEqual(report.verified, report.total)


if __name__ == "__main__":
    unittest.main()
