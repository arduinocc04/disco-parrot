#!/usr/bin/env python3
"""Curate and verify quote ids against the pinned Elysia submodule.

Quote text and speakers are read directly from
``sources/elysia/db/DiscoElysium.db``; this helper only manages the curated
list of ``conversation:dialogue`` ids in ``quote_ids.txt``.

Run ``git submodule update --init --recursive`` first if the Elysia checkout
is empty.

Usage:
    python3 tools/quotes_from_sources.py extract --speaker Volition --limit 20
    python3 tools/quotes_from_sources.py add 778:11 762:511
    python3 tools/quotes_from_sources.py verify
"""

from __future__ import annotations

import argparse
import json
import re
import sqlite3
import sys
import unicodedata
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable, Iterator

ROOT = Path(__file__).resolve().parent.parent
QUOTE_IDS_FILE = ROOT / "quote_ids.txt"
ELYSIA_DB = ROOT / "sources" / "elysia" / "db" / "DiscoElysium.db"
SUBMODULE_HINT = "run: git submodule update --init --recursive"
QUOTE_IDS_HEADER = (
    "# Curated Disco Elysium dialogue references, one conversation:dialogue id per line.\n"
    "# Quote text and speakers are read directly from sources/elysia/db/DiscoElysium.db.\n"
    "# Lines starting with # are comments. Use tools/quotes_from_sources.py to edit/verify.\n"
    "\n"
)

SPEAKER_ALIASES = {
    "Perception (Sight)": "Perception",
    "Perception (Hearing)": "Perception",
    "Perception (Smell)": "Perception",
    "Perception (Taste)": "Perception",
    "Klaasje (Miss Oranje Disco Dancer)": "Klaasje",
    "Cindy the SKULL": "Cindy the Skull",
    "Door, Room #3": "Door, Apartment #28",
}

NARRATION_RE = re.compile(
    r"\b(?:he|she|it|they|the lieutenant|the old man|the kid)\s+"
    r"(?:says?|said|asks?|replies|replied|whispers?|shouts?|mutters?|looks?|"
    r"looked|nods?|nodded|smiles?|smiled|shrugs?|shrugged|turns?|turned|"
    r"stares?|stared|glances?|glanced|walks?|walked|exclaims?|exclaimed|"
    r"adds?|added|continues?|continued|pauses?|paused|sighs?|sighed|"
    r"shakes?|shook|puts?|pulls?|points?|pointed)\b",
    re.IGNORECASE,
)
GAMEY_RE = re.compile(
    r"^(?:you should|you can|you could|you need|you have to|you might|try to|"
    r"go to|go back|find |talk to|ask |look at|check |take |pick |put |"
    r"give |tell |let's|maybe you|remember to|make sure|consider |use |wait |"
    r"time to|i think you|you're going to|you are going to)",
    re.IGNORECASE,
)
THEME_RE = re.compile(
    r"\b(?:revachol|martinaise|capital|capitalism|communism|revolution|pale|"
    r"soul|mind|heart|human|mankind|humanity|love|hate|death|life|world|god|"
    r"heaven|hope|despair|darkness|dark|light|dream|memory|truth|justice|law|"
    r"freedom|beauty|art|disco|miracle|impossible|eternity|universe|cosmos|"
    r"stars|sky|city|street|rain|snow|drunk|pain|suffering|dignity|honour|"
    r"honor|loneliness|sadness|joy|meaning|purpose|nothingness|void|ghost|"
    r"guilt|shame|regret|mercy|forgiveness|police|cop|detective|officer)\b",
    re.IGNORECASE,
)


def _strip_wrapping_quotes(text: str) -> str:
    text = text.strip()
    while len(text) >= 2 and text[0] in "\"'" and text[-1] == text[0]:
        if text[0] in text[1:-1]:
            break
        text = text[1:-1].strip()
    return text


def _join_quote_segments(segments: list[str]) -> str:
    result = ""
    for segment in segments:
        segment = _strip_wrapping_quotes(re.sub(r"\s+", " ", segment).strip())
        if not segment:
            continue
        if not result:
            result = segment
            continue
        if result.endswith(",") and segment[:1].isupper():
            result = result[:-1] + "."
        result += " " + segment
    return result


def extract_quote_text(raw: str) -> str:
    """Clean a raw Elysia dialogue row into display text."""
    text = raw.replace("\xa0", " ")
    text = (
        text.replace("’", "'")
        .replace("‘", "'")
        .replace("“", '"')
        .replace("”", '"')
    )
    text = re.sub(r"(?<=\s)--+(?=\s)", "—", text)
    text = text.replace("--", "—").replace("*", "")
    text = re.sub(r"[ \t]+", " ", text)
    text = re.sub(r" *\n *", "\n", text).strip()

    segments = re.findall(r'"([^"]*)"', text, flags=re.S)
    if segments:
        joined = _join_quote_segments(segments)
        if joined:
            text = joined

    text = _strip_wrapping_quotes(text)
    text = re.sub(r"\s+([,.!?;:])", r"\1", text)
    text = re.sub(r"([!?])\.", r"\1", text)
    text = re.sub(r"[ \t]+", " ", text)
    text = re.sub(r" *\n *", "\n", text)
    return text.strip()


def normalize(text: str) -> str:
    """Case/punctuation-insensitive key used to detect duplicate quotes."""
    text = unicodedata.normalize("NFKC", text)
    text = (
        text.replace("’", "'")
        .replace("‘", "'")
        .replace("“", '"')
        .replace("”", '"')
    )
    text = re.sub(r"--+", "—", text).replace("*", "")
    return re.sub(r"\s+", " ", text).strip().lower().strip("\"'")


def parse_elysia_ref(ref: str) -> tuple[int, int]:
    """Parse ``CID:DID`` or ``elysia:CID:DID`` into integer ids."""
    value = ref.strip().removeprefix("elysia:")
    parts = value.split(":")
    if len(parts) != 2 or not all(part.isdigit() for part in parts):
        raise ValueError(f"invalid Elysia dialogue reference {ref!r}; use CID:DID")
    return int(parts[0]), int(parts[1])


def _require_db(db_path: Path) -> None:
    if not db_path.exists():
        raise FileNotFoundError(
            f"Elysia dialogue database not found at {db_path}; {SUBMODULE_HINT}"
        )


def load_quote_ids(path: Path) -> list[tuple[int, int]]:
    """Read curated ``conversationid:dialogueid`` references from a text file."""
    ids: list[tuple[int, int]] = []
    seen: set[tuple[int, int]] = set()
    with path.open(encoding="utf-8") as handle:
        for line_number, raw_line in enumerate(handle, 1):
            line = raw_line.strip()
            if not line or line.startswith("#"):
                continue
            value = line.removeprefix("elysia:")
            parts = value.split(":")
            if len(parts) != 2 or not all(part.isdigit() for part in parts):
                raise ValueError(
                    f"{path}:{line_number}: expected conversation:dialogue id, got {line!r}"
                )
            key = (int(parts[0]), int(parts[1]))
            if key not in seen:
                seen.add(key)
                ids.append(key)
    if not ids:
        raise ValueError(f"{path}: no dialogue ids listed")
    return ids


def iter_elysia_lines(db_path: Path) -> Iterator[tuple[int, int, str, str]]:
    """Yield ``(conversationid, dialogueid, actor, raw_text)`` rows."""
    _require_db(db_path)
    con = sqlite3.connect(db_path)
    try:
        cursor = con.execute(
            """
            SELECT d.conversationid, d.id, a.name, d.dialoguetext
            FROM dentries d
            JOIN actors a ON a.id = d.actor
            WHERE d.dialoguetext != '0' AND TRIM(d.dialoguetext) != ''
            """
        )
        yield from cursor
    finally:
        con.close()


def fetch_elysia_quote(db_path: Path, ref: str) -> dict[str, str]:
    """Load one cleaned quote record from the Elysia SQLite database."""
    conversationid, dialogueid = parse_elysia_ref(ref)
    source_id = f"{conversationid}:{dialogueid}"
    _require_db(db_path)
    con = sqlite3.connect(db_path)
    try:
        row = con.execute(
            """
            SELECT a.name, d.dialoguetext
            FROM dentries d
            JOIN actors a ON a.id = d.actor
            WHERE d.conversationid = ? AND d.id = ?
            """,
            (conversationid, dialogueid),
        ).fetchone()
    finally:
        con.close()
    if row is None:
        raise ValueError(f"Elysia dialogue reference {source_id} was not found")
    actor, raw_text = row
    speaker = SPEAKER_ALIASES.get(actor, actor)
    return {
        "speaker": speaker,
        "text": extract_quote_text(raw_text),
        "source": source_id,
    }


def load_curated_quotes(ids_path: Path, db_path: Path) -> list[dict[str, str]]:
    """Resolve every curated id to its cleaned quote text from the database."""
    _require_db(db_path)
    if not ids_path.exists():
        return []
    quote_ids = load_quote_ids(ids_path)
    con = sqlite3.connect(db_path)
    try:
        quotes: list[dict[str, str]] = []
        for conversationid, dialogueid in quote_ids:
            row = con.execute(
                """
                SELECT a.name, d.dialoguetext
                FROM dentries d
                JOIN actors a ON a.id = d.actor
                WHERE d.conversationid = ? AND d.id = ?
                """,
                (conversationid, dialogueid),
            ).fetchone()
            if row is None:
                raise ValueError(
                    f"{ids_path}: dialogue {conversationid}:{dialogueid} not found in {db_path}"
                )
            actor, raw_text = row
            quotes.append(
                {
                    "speaker": SPEAKER_ALIASES.get(actor, actor),
                    "text": extract_quote_text(raw_text),
                }
            )
    finally:
        con.close()
    return quotes


def _score_candidate(text: str) -> int:
    words = len(text.split())
    score = 0
    if 6 <= words <= 40:
        score += 2
    if text.rstrip("\"'").endswith((".", "!", "?", "…")):
        score += 2
    if THEME_RE.search(text):
        score += 2
    if "—" in text or ": " in text:
        score += 1
    if not GAMEY_RE.match(text):
        score += 1
    if NARRATION_RE.search(text):
        score -= 5
    if text.count('"') >= 2 and not (text.startswith('"') and text.endswith('"')):
        score -= 4
    if "(" in text or ")" in text:
        score -= 2
    return score


def extract_candidates(
    db_path: Path,
    *,
    speakers: Iterable[str] = (),
    min_chars: int = 40,
    max_chars: int = 250,
    limit: int = 50,
    existing_quotes: Iterable[dict[str, str]] = (),
) -> list[dict[str, object]]:
    """Rank quotable dialogue lines from the Elysia database.

    This is a curation helper, not an automatic importer: it returns the
    highest-scoring candidates for a human to review and pass to ``add``.
    """
    wanted_speakers = {normalize(name) for name in speakers if name.strip()}
    existing_norms = [normalize(quote["text"]) for quote in existing_quotes]
    seen: set[str] = set()
    candidates: list[tuple[int, int, int, str, str]] = []

    for conversationid, dialogueid, actor, raw_text in iter_elysia_lines(db_path):
        speaker = SPEAKER_ALIASES.get(actor, actor)
        if wanted_speakers and not (
            normalize(actor) in wanted_speakers or normalize(speaker) in wanted_speakers
        ):
            continue
        if any(char in raw_text for char in "{}[]<>#@$") or "VAR_" in raw_text:
            continue
        text = extract_quote_text(raw_text)
        normalized = normalize(text)
        if not text or normalized in seen:
            continue
        if not (min_chars <= len(text) <= max_chars):
            continue
        if any(
            normalized == old
            or (len(old) >= 45 and old in normalized)
            or (len(normalized) >= 45 and normalized in old)
            for old in existing_norms
        ):
            continue
        seen.add(normalized)
        candidates.append(
            (_score_candidate(text), conversationid, dialogueid, speaker, text)
        )

    candidates.sort(key=lambda item: (-item[0], abs(len(item[4]) - 130)))
    result = []
    for score, conversationid, dialogueid, speaker, text in candidates[:limit]:
        result.append(
            {
                "id": f"{conversationid}:{dialogueid}",
                "speaker": speaker,
                "text": text,
                "score": score,
            }
        )
    return result


def add_ids(
    ids_path: Path,
    db_path: Path,
    refs: Iterable[str],
) -> tuple[list[str], list[str]]:
    """Append validated dialogue ids to ``quote_ids.txt``.

    Returns ``(added_ids, skipped_duplicate_ids)``.
    """
    existing_ids = load_quote_ids(ids_path) if ids_path.exists() else []
    existing = {f"{cid}:{did}" for cid, did in existing_ids}
    added: list[str] = []
    skipped: list[str] = []

    for ref in refs:
        cid, did = parse_elysia_ref(ref)
        key = f"{cid}:{did}"
        if key in existing:
            skipped.append(key)
            continue
        quote = fetch_elysia_quote(db_path, key)
        if not quote["text"]:
            raise ValueError(f"Elysia dialogue reference {key} has no text")
        existing.add(key)
        added.append(key)

    if added:
        if ids_path.exists():
            content = ids_path.read_text(encoding="utf-8")
            if content and not content.endswith("\n"):
                content += "\n"
        else:
            content = QUOTE_IDS_HEADER
        content += "\n".join(added) + "\n"
        ids_path.write_text(content, encoding="utf-8")
    return added, skipped


@dataclass
class VerifyReport:
    total: int = 0
    verified: int = 0
    failures: list[str] | None = None


def verify_ids(
    ids_path: Path,
    db_path: Path,
) -> VerifyReport:
    """Verify every curated id exists in the Elysia database and is unique."""
    _require_db(db_path)
    quote_ids = load_quote_ids(ids_path)
    report = VerifyReport(total=len(quote_ids), failures=[])
    con = sqlite3.connect(db_path)
    try:
        seen_texts: dict[str, str] = {}
        for conversationid, dialogueid in quote_ids:
            key = f"{conversationid}:{dialogueid}"
            row = con.execute(
                """
                SELECT a.name, d.dialoguetext
                FROM dentries d
                JOIN actors a ON a.id = d.actor
                WHERE d.conversationid = ? AND d.id = ?
                """,
                (conversationid, dialogueid),
            ).fetchone()
            if row is None:
                report.failures.append(f"{key}: dialogue row not found")
                continue
            actor, raw_text = row
            text = extract_quote_text(raw_text)
            if not text:
                report.failures.append(f"{key}: empty quote text ({actor})")
                continue
            normalized = normalize(text)
            if normalized in seen_texts:
                report.failures.append(
                    f"{key}: duplicate quote text (same as {seen_texts[normalized]})"
                )
                continue
            seen_texts[normalized] = key
            report.verified += 1
    finally:
        con.close()
    return report


def _print_verify_report(report: VerifyReport) -> None:
    print(f"Quote ids: {report.verified}/{report.total} verified")
    if report.failures:
        print("\nFailures:")
        for failure in report.failures:
            print(f"  - {failure}")


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="quotes_from_sources.py",
        description="Extract, add, and verify quotes against the pinned Elysia submodule.",
    )
    subparsers = parser.add_subparsers(dest="command", required=True)

    extract = subparsers.add_parser(
        "extract", help="Rank candidate dialogue lines from the Elysia database"
    )
    extract.add_argument("--db", type=Path, default=ELYSIA_DB, help="Elysia SQLite database")
    extract.add_argument(
        "--speaker",
        action="append",
        default=[],
        help="Restrict to a speaker (repeatable; case-insensitive)",
    )
    extract.add_argument("--min-chars", type=int, default=40)
    extract.add_argument("--max-chars", type=int, default=250)
    extract.add_argument("--limit", type=int, default=50)
    extract.add_argument(
        "--ids",
        type=Path,
        default=QUOTE_IDS_FILE,
        help="Curated id list to exclude already-selected quotes against",
    )
    extract.add_argument(
        "--include-existing",
        action="store_true",
        help="Do not exclude quotes already listed in quote_ids.txt",
    )
    extract.add_argument("--out", type=Path, help="Write JSON Lines candidates to this file")

    add = subparsers.add_parser(
        "add", help="Append one or more Elysia dialogue ids to quote_ids.txt"
    )
    add.add_argument("refs", nargs="+", help="Elysia dialogue ids as CID:DID")
    add.add_argument("--db", type=Path, default=ELYSIA_DB, help="Elysia SQLite database")
    add.add_argument("--ids", type=Path, default=QUOTE_IDS_FILE, help="Curated id list file")

    verify = subparsers.add_parser(
        "verify", help="Verify curated ids against the Elysia submodule data"
    )
    verify.add_argument("--db", type=Path, default=ELYSIA_DB, help="Elysia SQLite database")
    verify.add_argument("--ids", type=Path, default=QUOTE_IDS_FILE, help="Curated id list file")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        if args.command == "extract":
            existing_quotes = (
                []
                if args.include_existing or not args.ids.exists()
                else load_curated_quotes(args.ids, args.db)
            )
            candidates = extract_candidates(
                args.db,
                speakers=args.speaker,
                min_chars=args.min_chars,
                max_chars=args.max_chars,
                limit=args.limit,
                existing_quotes=existing_quotes,
            )
            if args.out:
                args.out.write_text(
                    "\n".join(json.dumps(item, ensure_ascii=False) for item in candidates) + "\n",
                    encoding="utf-8",
                )
                print(f"Wrote {len(candidates)} candidates -> {args.out}")
            else:
                for item in candidates:
                    print(
                        f"[{item['score']}] {item['id']} <{item['speaker']}> {item['text']}"
                    )
            return 0
        if args.command == "add":
            added, skipped = add_ids(args.ids, args.db, args.refs)
            for key in added:
                quote = fetch_elysia_quote(args.db, key)
                print(f"Added {key} <{quote['speaker']}> {quote['text']}")
            print(f"Added {len(added)} id(s), skipped {len(skipped)} duplicate(s) -> {args.ids}")
            return 0
        if args.command == "verify":
            report = verify_ids(args.ids, args.db)
            _print_verify_report(report)
            return 1 if report.failures else 0
    except (OSError, ValueError, sqlite3.Error, json.JSONDecodeError) as exc:
        print(f"quotes_from_sources: {exc}", file=sys.stderr)
        return 1
    return 2


if __name__ == "__main__":
    sys.exit(main())
