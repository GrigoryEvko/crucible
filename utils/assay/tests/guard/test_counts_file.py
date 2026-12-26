"""The test of the counts file of a rule (assay.guard.counts_file).

`guard selftest tests.guard.test_counts_file` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

A counts file must read back as it was written, with its rows sorted and no
row of the count 0.  A file of a different rule, of a different format, or
with no JSON must give CountsError.
"""

import json
import tempfile
from pathlib import Path

from assay.core import ledger as rule_ledger
from assay.core import testing
from assay.guard import counts_file

KEY_A = rule_ledger.Key("src/a/", "std-object", "")
KEY_B = rule_ledger.Key("include/b/", "region", "ABI: a planted region")
GONE = rule_ledger.Key("src/gone/", "std-object", "")


def file_cases(expect: testing.Expect) -> None:
    """Hold the write and the read of a counts file, and each refusal."""
    with tempfile.TemporaryDirectory(prefix="counts-file-") as work_text:
        folder = Path(work_text)
        path = counts_file.path_of(folder, "quarantine")
        stored = counts_file.StoredCounts("quarantine", "default", {KEY_A: 2, KEY_B: 1, GONE: 0}, 7, ("one", "two"))
        counts_file.written(path, stored)
        read = counts_file.read(path, "quarantine")
        value = json.loads(path.read_text(encoding="utf-8"))
        rows = value["counts"]
        plain = folder / "plain.json"
        kept = {key: part for key, part in value.items() if key not in ("units", "targets")}
        plain.write_text(json.dumps(kept), encoding="utf-8")
        bare = counts_file.read(plain, "quarantine")
        expect(
            "a counts file keeps the number of its units and its targets, and a file with none gives 0 and all targets",
            (read.units, read.targets) == (7, ("one", "two"))
            and (bare.units, bare.targets) == (0, counts_file.ALL_TARGETS),
        )
        expect(
            f"a counts file reads back with its configuration and each count above 0, in sorted rows: {rows}",
            read.configuration == "default"
            and dict(read.counts) == {KEY_A: 2, KEY_B: 1}
            and rows == sorted(rows)
            and path.name == "quarantine.json",
        )
        refusals: dict[str, Path] = {}
        refusals["a file of a different rule"] = path
        other = folder / "other.json"
        other.write_text(json.dumps({"format": 9, "rule": "home", "counts": []}), encoding="utf-8")
        refusals["a file of a different format"] = other
        broken = folder / "broken.json"
        broken.write_text("not json", encoding="utf-8")
        refusals["a file with no JSON"] = broken
        for label, refused_path in refusals.items():
            try:
                counts_file.read(refused_path, "home")
                problem = ""
            except counts_file.CountsError as error:
                problem = str(error)
            expect(f"{label} gives CountsError: {problem}", bool(problem))


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (file_cases,))
