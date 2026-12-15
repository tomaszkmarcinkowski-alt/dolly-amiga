"""Verify release inventory reports stable IDs and preserves review cell text."""

import csv
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from locale_release_diff import LANGS, compare, write_review


class ReleaseReview(unittest.TestCase):
    def setUp(self):
        self.prior = {"same": (1, "Saved"), "edited": (2, "Old"),
                      "remove": (3, "Removed"), "translation": (4, "System")}
        self.current = {"same": (1, "Saved"), "edited": (2, "Path: %s\nTry again"),
                        "translation": (4, "System"), "add": (5, "Start\tnow")}
        self.before = {lang:{key:text for key, (_, text) in self.prior.items()} for lang in LANGS}
        self.after = {lang:{key:text for key, (_, text) in self.current.items()} for lang in LANGS}
        self.after["français"]["translation"] = "Système"
        self.after["polski"]["edited"] = "Ścieżka: %s\nSpróbuj ponownie"

    def test_comparison_and_quoted_tsv(self):
        rows = list(compare(self.prior, self.before, self.current, self.after))
        by_key = {key:(change, languages) for key, _, _, change, languages in rows}
        self.assertEqual(by_key["same"], ("", []))
        self.assertEqual(by_key["translation"], ("Translations edited", ["français"]))
        self.assertEqual(by_key["edited"][0], "English edited")
        self.assertEqual(by_key["remove"][0], "Removed")
        self.assertEqual(by_key["add"][0], "Added")
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "review.tsv"
            write_review(path, rows, self.after)
            with path.open(encoding="utf-8-sig", newline="") as file:
                data = {row["Klucz"]:row for row in csv.DictReader(file, delimiter="\t")}
        self.assertEqual(data["remove"]["Angielski przed"], "Removed")
        self.assertEqual(data["remove"]["Angielski teraz"], "")
        self.assertEqual(data["edited"]["Polski"], self.after["polski"]["edited"])
        self.assertEqual(data["translation"]["Francuski"], "Système")
        self.assertEqual(data["add"]["Angielski teraz"], "Start\tnow")

    def test_no_id_reassignment_or_reuse(self):
        with self.assertRaises(ValueError):
            list(compare(self.prior, self.before, {"same":(99,"Saved")}, self.after))
        with self.assertRaises(ValueError):
            list(compare(self.prior, self.before, {"new":(3,"Not the same")}, self.after))


if __name__ == "__main__":
    unittest.main()
