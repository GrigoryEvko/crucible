"""counts_file — the counts of one rule in one build, kept in a file so a reduce can read them with no build.

The file
    A counts file holds the counts of the error findings of one counted rule
    of the engine plugin in one build, as the write of the ledger counts them
    (rule_counts() of assay.guard.engines.plugin.runner).  It is JSON:

        {"format": 1, "rule": RULE, "configuration": NAME, "targets": [TARGET, ...],
         "units": N, "counts": [[PATH, KIND, ENTITY, COUNT], ...]}

    NAME is the configuration of the build (assay.core.configuration).  The
    counts hold the findings of the objects of each TARGET, and N is the
    number of these units.  A file with no number gives 0, and one with no
    target names ALL_TARGETS.  The file holds no commit, because a guard reads
    no git history (the rule determinism).  The landing gate keeps the files
    of a round with the commit of that round.  The rows are sorted, so two
    files of the same counts have the same bytes.
    `guard check --counts-out DIR` writes DIR/RULE.json for each counted rule
    that it runs, from the read of its check.  `guard write --counts FILE`
    reads such files as the counts of more builds of a reduce (the stored
    counts of assay.guard.engines.plugin.runner).

    The test guard_plugin writes the files of its build into the folder
    CHECKED_FOLDER of the build, and the landing gate does it for a build
    with no such test.  `guard write --checked-counts` reads them
    in place of the objects of the build (the checked counts of the runner).

`guard selftest tests.guard.test_counts_file` does a test of the module.
"""

import json
from collections.abc import Mapping
from dataclasses import dataclass
from pathlib import Path

from assay.core import cache
from assay.core import ledger as rule_ledger

FORMAT = 1
SUFFIX = ".json"
# The folder of a build with the counts that its last check wrote.  test/CMakeLists.txt gives it to the test
# guard_plugin.
CHECKED_FOLDER = "guard-counts"
# The targets of a check that reads each object of its build.
ALL_TARGETS = ("all",)


class CountsError(ValueError):
    """A counts file does not read, or it holds the counts of a different rule."""


@dataclass(frozen=True, slots=True)
class StoredCounts:
    """The counts of one rule in one build: the configuration, the count of each key, the number of the units and the
    targets of these units."""

    rule: str
    configuration: str
    counts: Mapping[rule_ledger.Key, int]
    units: int = 0
    targets: tuple[str, ...] = ALL_TARGETS


def path_of(directory: Path, rule_id: str) -> Path:
    """Return the counts file of a rule in a directory."""
    return directory / f"{rule_id}{SUFFIX}"


def written(path: Path, stored: StoredCounts) -> None:
    """Write a counts file through a temporary file, so a reader never reads half of it.

    Raises:
        OSError: If the file cannot be written
    """
    rows = sorted([key.path, key.kind, key.entity, count] for key, count in stored.counts.items() if count > 0)
    value = {
        "format": FORMAT,
        "rule": stored.rule,
        "configuration": stored.configuration,
        "targets": list(stored.targets),
        "units": stored.units,
        "counts": rows,
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    cache.write_atomic(path, json.dumps(value, indent=1, sort_keys=True).encode("utf-8"))


def read(path: Path, rule_id: str) -> StoredCounts:
    """Return the counts of a counts file of a rule.

    Raises:
        CountsError: If the file does not read, has a different format, or holds the counts of a different rule
    """
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
        if value.get("format") != FORMAT:
            raise CountsError(f"the counts file {path} has the format {value.get('format')!r}, and not {FORMAT}")
        if value.get("rule") != rule_id:
            raise CountsError(f"the counts file {path} holds the counts of {value.get('rule')!r}, not of {rule_id}")
        counts = {
            rule_ledger.Key(str(path_text), str(kind), str(entity)): int(count)
            for path_text, kind, entity, count in value["counts"]
        }
        targets = tuple(str(target) for target in value.get("targets", ALL_TARGETS))
        return StoredCounts(rule_id, str(value["configuration"]), counts, int(value.get("units", 0)), targets)
    except CountsError:
        raise
    except (OSError, ValueError, TypeError, KeyError, AttributeError) as problem:
        raise CountsError(f"the counts file {path} does not read: {problem}") from None
