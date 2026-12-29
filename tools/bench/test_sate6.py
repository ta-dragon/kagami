import argparse
import json
import os
import tempfile
import unittest
from unittest import mock

import kbench
import suites


class SharedTests(unittest.TestCase):
    def test_sate6_split_and_metadata(self):
        for reader, expected in ((suites.sate6_sqlite, 30), (suites.sate6_wireshark, 150)):
            cases = list(reader("unused", kbench.split_of))
            self.assertEqual(len(cases), expected)
            splits = {}
            for case in cases:
                self.assertTrue(case["files"])
                for path in case["lines"]:
                    relative = path.split("/", 2)[-1]
                    if relative in splits:
                        self.assertEqual(case["split"], splits[relative])
                    splits[relative] = case["split"]

    def test_existing_judging(self):
        d = {"cwe": [120], "file": "a.c", "line": 7, "function": "bad"}
        self.assertEqual(kbench.judge({"cwes": [120], "bad": True, "match": "juliet"}, d), "tp")
        self.assertEqual(kbench.judge({"cwes": [120], "bad": False, "match": "lines"}, d), "fp")

    def test_connected_components(self):
        cases = [{"files": ["a.c", "b.c"]}, {"files": ["c.c"]},
                 {"files": ["b.c", "d.c"]}]
        units = kbench.case_units(cases)
        self.assertEqual(sorted(map(len, units)), [1, 2])

    def test_clean_is_limited_to_named_lines(self):
        case = {"cwes": [120], "bad": False, "match": "lines",
                "lines": {"a.c": [7]}, "clean_lines_only": True}
        self.assertEqual(kbench.judge(case, {"cwe": [125], "file": "a.c", "line": 7}), "fp")
        self.assertEqual(kbench.judge(case, {"cwe": [125], "file": "a.c", "line": 8}), "unjudged")

    def test_shared_source_runs_once_for_multiple_cases(self):
        cases = [{"id": ident, "files": ["a.c"], "args": [],
                  "lines": {"a.c": [line]}} for ident, line in [("one", 7), ("two", 9)]]
        defect = {"cwe": [120], "file": "a.c", "line": 7}
        calls = []
        def fake(kagami, root, work, index, tasks, timeout, extra):
            calls.extend(tasks)
            return {tasks[0]["id"]: {"defects": [defect], "seconds": 1, "partial": False}}
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(kbench, "run_batch", fake):
            args = argparse.Namespace(kagami="kagami", out=tmp, jobs=1, batch=1, timeout=5, arg=[])
            kbench.run_shared(args, tmp, cases)
            with open(os.path.join(tmp, "results.jsonl"), encoding="utf-8") as f:
                rows = [json.loads(line) for line in f]
        self.assertEqual(len(calls), 1)
        self.assertEqual([len(r["defects"]) for r in rows], [1, 1])
        self.assertEqual(kbench.judge({**cases[1], "cwes": [120], "bad": True, "match": "lines"},
                                      defect), "near")


if __name__ == "__main__":
    unittest.main()
