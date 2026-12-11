"""The test of the merge of one file (assay.loop.merge).

`guard selftest tests.loop.test_merge` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

Each planted case gives the base, ours and theirs copies of one file, and
the text that the merge must give, or a conflict.  The merge must give the
same result for (base, theirs, ours).  The cases hold the ledgers, the
registry, the inventory, the walk list and plain text, each copy that does
not read, and the sequence of the overloads of one mint.  A last case holds
the authority of the gate: a ledger row that a sum made too high becomes
the measured count in the check of the gate.
"""

import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

from assay.core import git, paths, testing
from assay.core import ledger as rule_ledger
from assay.loop import gate, merge
from assay.loop.derive import mint_inventory, walk_units
from assay.setup import merge_driver
from assay.tests.loop import test_gate as planted

# The rules with a ledger of the planted registry of the gate test, and the head of the ledger of door-unit.
RULES = merge.ledger_rules(planted.REGISTRY)
DOORS = "utils/ledgers/door-unit.txt"
DOOR_HEAD = planted.DOOR_LEDGER
SUM = rule_ledger.EqualChange.SUM
AGREE = rule_ledger.EqualChange.AGREE
# The sections and the sites of the planted inventory.
FIXY = "include/fixy/"
CRUCIBLE = "include/crucible/"


@dataclass(frozen=True, slots=True)
class Case:
    """One planted merge: the path, the base, ours and theirs copies, the text that it must give or None for a
    conflict, and the mode of two equal changes."""

    label: str
    path: str
    texts: tuple[str | None, str | None, str | None]
    expected: str | None
    equal: rule_ledger.EqualChange = SUM


def doors(*rows: str) -> str:
    """Return the ledger of door-unit with some rows."""
    return DOOR_HEAD + "".join(f"{row}\n" for row in rows)


def mint_row(group: str, label: str, site: str, hs14: int, shape: str = "token") -> mint_inventory.ShownRow:
    """Return one shown row of the inventory with the flags Y and the HS14 cell of a count."""
    fit = "Y" if shape == "ctx" else mint_inventory.NOT_APPLICABLE
    cells = (f"`{label}`", f"`{site}`", "Y", "Y", "Y", "Y", shape, fit, mint_inventory.hs14_cell(hs14))
    return mint_inventory.ShownRow(group, cells)


def inventory(*rows: mint_inventory.ShownRow) -> str:
    """Return the inventory of some rows, as the writer writes it."""
    return mint_inventory.rendered(list(rows))


def walk(*rows: tuple[str, str, str]) -> str:
    """Return the walk list of some rows, as the writer writes it."""
    return walk_units.list_text(list(rows))


def cases() -> list[Case]:
    """Return the planted merges."""
    old = mint_row(FIXY, "mint_old", "include/fixy/Old.h", 3)
    added_a = mint_row(FIXY, "mint_alpha", "include/fixy/Alpha.h", 2)
    added_b = mint_row(FIXY, "mint_beta", "include/fixy/Beta.h", 2)
    product = mint_row(CRUCIBLE, "mint_box", "include/crucible/Box.h", 4, "ctx")
    over_a = mint_row(FIXY, "mint_pair(int)", "include/fixy/Pair.h", 2)
    over_b = mint_row(FIXY, "mint_pair(long)", "include/fixy/Pair.h", 2)
    over_c = mint_row(FIXY, "mint_pair(char)", "include/fixy/Pair.h", 2)
    walk_base = (("crucible/A.cpp", "0.5", "::crucible"), ("crucible/C.cpp", "1.0", "unknown"))
    return [
        Case(
            "two raises of different rows of a ledger keep each raise",
            DOORS,
            (doors("a.h | header-door | 1 | - | -", "b.h | header-door | 1 | - | -"),)
            + (doors("a.h | header-door | 2 | - | -", "b.h | header-door | 1 | - | -"),)
            + (doors("a.h | header-door | 1 | - | -", "b.h | header-door | 3 | - | -"),),
            doors("a.h | header-door | 2 | - | -", "b.h | header-door | 3 | - | -"),
        ),
        Case(
            "two different raises of one row of a ledger merge by a sum",
            DOORS,
            (doors("a.h | header-door | 1 | - | -"), doors("a.h | header-door | 2 | - | -"))
            + (doors("a.h | header-door | 3 | - | -"),),
            doors("a.h | header-door | 4 | - | -"),
        ),
        Case(
            "two equal raises of one row of a ledger sum in the mode SUM",
            DOORS,
            (doors("a.h | header-door | 1 | - | -"),) + (doors("a.h | header-door | 2 | - | -"),) * 2,
            doors("a.h | header-door | 3 | - | -"),
        ),
        Case(
            "two equal raises of one row of a ledger are one raise in the mode AGREE",
            DOORS,
            (doors("a.h | header-door | 1 | - | -"),) + (doors("a.h | header-door | 2 | - | -"),) * 2,
            doors("a.h | header-door | 2 | - | -"),
            AGREE,
        ),
        Case(
            "two different reasons of a summed row join in their sorted order",
            DOORS,
            (doors("a.h | header-door | 1 | - | -"), doors("a.h | header-door | 2 | - | the zeta cause"))
            + (doors("a.h | header-door | 3 | - | an alpha cause"),),
            doors("a.h | header-door | 4 | - | an alpha cause.  the zeta cause"),
        ),
        Case(
            "a copy of a ledger that is not in the form of its writer conflicts",
            DOORS,
            (doors("a.h | header-door | 1 | - | -"), doors("a.h | header-door | 2 | - | -"))
            + (DOOR_HEAD + "a.h  |  header-door | 3 | - | -\n",),
            None,
        ),
        Case(
            "two adds of kinds at one place of a registry row keep their sorted order",
            "utils/registry.txt",
            ("format 1\nrule r engine=plugin kinds=a,z | t\n",)
            + ("format 1\nrule r engine=plugin kinds=a,q,z doc=X | t\n",)
            + ("format 1\nrule r engine=plugin kinds=a,c,z | u\n",),
            "format 1\nrule r engine=plugin kinds=a,c,q,z doc=X | u\n",
        ),
        Case(
            "a field that one side removes and the other side changes conflicts",
            "utils/registry.txt",
            ("format 1\nrule r engine=plugin doc=A | t\n",)
            + ("format 1\nrule r engine=plugin | t\n",)
            + ("format 1\nrule r engine=plugin doc=B | t\n",),
            None,
        ),
        Case(
            "two adds of mints in one section and two raises of one HS14 merge, with the summary of the rows",
            mint_inventory.INVENTORY,
            (inventory(product, old), inventory(product, added_a, replace_hs14(old, 4)))
            + (inventory(product, added_b, replace_hs14(old, 5)),),
            inventory(product, added_a, added_b, replace_hs14(old, 6)),
        ),
        Case(
            "a mint that one side removes and the other side changes conflicts",
            mint_inventory.INVENTORY,
            (inventory(product, old), inventory(product), inventory(product, replace_hs14(old, 4))),
            None,
        ),
        Case(
            "two adds of overloads of one mint in one header conflict, because the text holds no sequence for them",
            mint_inventory.INVENTORY,
            (inventory(over_a), inventory(over_a, over_b), inventory(over_a, over_c)),
            None,
        ),
        Case(
            "an add of an overload by one side keeps the sequence of that side",
            mint_inventory.INVENTORY,
            (inventory(old, over_a), inventory(old, over_a, over_b), inventory(replace_hs14(old, 4), over_a)),
            inventory(replace_hs14(old, 4), over_a, over_b),
        ),
        Case(
            "a copy of the inventory with an unknown line conflicts",
            mint_inventory.INVENTORY,
            (inventory(old), inventory(old, added_a), inventory(old) + "an unknown line\n"),
            None,
        ),
        Case(
            "two adds of rows of the walk list keep each row in the sequence of the writer",
            merge.WALK_PATH,
            (walk(*walk_base), walk(*walk_base, ("crucible/B.cpp", "unmeasured", "unknown")))
            + (walk(*walk_base, ("crucible/D.cpp", "0.1", "::crucible")),),
            walk(*walk_base, ("crucible/B.cpp", "unmeasured", "unknown"), ("crucible/D.cpp", "0.1", "::crucible")),
        ),
        Case(
            "two different weights of one row of the walk list conflict",
            merge.WALK_PATH,
            (walk(*walk_base), walk(("crucible/A.cpp", "0.6", "::crucible"), walk_base[1]))
            + (walk(("crucible/A.cpp", "0.7", "::crucible"), walk_base[1]),),
            None,
        ),
        Case(
            "a plain file merges by its lines",
            "notes.txt",
            ("a\nb\nc\nd\n", "A\nb\nc\nd\n", "a\nb\nc\nD\n"),
            "A\nb\nc\nD\n",
        ),
        Case(
            "two changes of one line of a plain file conflict",
            "notes.txt",
            ("a\nb\n", "A\nb\n", "Z\nb\n"),
            None,
        ),
        Case(
            "one side that removes a plain file that the other side changes conflicts",
            "notes.txt",
            ("a\n", None, "b\n"),
            None,
        ),
    ]


def replace_hs14(row: mint_inventory.ShownRow, count: int) -> mint_inventory.ShownRow:
    """Return a shown row of the inventory with the HS14 cell of another count."""
    cells = (*row.cells[: mint_inventory.HS14_CELL], mint_inventory.hs14_cell(count))
    return mint_inventory.ShownRow(row.group, cells)


def outcome(root: Path, case: Case, texts: tuple[str | None, str | None, str | None]) -> str | None:
    """Return the text of the merge of some copies of a case, or None for a conflict."""
    try:
        return merge.merged_file(root, case.path, texts, RULES, case.equal).text
    except merge.MergeConflict:
        return None


def planted_cases(expect: testing.Expect) -> None:
    """Hold each planted merge, and the same result with ours and theirs swapped (the symmetry)."""
    with tempfile.TemporaryDirectory(prefix="merge-cases-") as work_text:
        root = Path(work_text)
        git.init(root)
        for case in cases():
            base, ours, theirs = case.texts
            forward = outcome(root, case, (base, ours, theirs))
            backward = outcome(root, case, (base, theirs, ours))
            holds = forward == case.expected and backward == case.expected
            shown = "" if holds else f": the merge gives {forward!r} and swapped {backward!r}, not {case.expected!r}"
            expect(f"{case.label}, also with ours and theirs swapped{shown}", holds)


def kind_cases(expect: testing.Expect) -> None:
    """Hold the kinds: a ledger of a rule with a ledger, the registry, the inventory, the walk list, and text."""
    kinds = {
        DOORS: merge.Kind.LEDGER,
        "utils/ledgers/no-such-rule.txt": merge.Kind.TEXT,
        "utils/registry.txt": merge.Kind.REGISTRY,
        mint_inventory.INVENTORY: merge.Kind.INVENTORY,
        merge.WALK_PATH: merge.Kind.WALK,
        "src/a.cpp": merge.Kind.TEXT,
    }
    found = {path: merge.kind_of(path, RULES) for path in kinds}
    expect(f"each path has its kind: {found}", found == kinds)


def authority_cases(expect: testing.Expect) -> None:
    """Hold the authority of the gate: a ledger row that a sum made too high becomes the measured count."""
    with tempfile.TemporaryDirectory(prefix="merge-authority-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        base_text = doors("src/door.cpp | header-door | 2 | door.h | -")
        head = planted.planted_repository(root, {planted.DOOR_PATH: base_text})
        sides = (base_text, base_text.replace("| 2 |", "| 1 |"), base_text.replace("| 2 |", "| 3 |"))
        merged = merge.merged_file(root, planted.DOOR_PATH, sides, RULES, AGREE)
        commit = planted.commit_change(root, planted.DOOR_PATH, merged.text or "", "Take a summed row of a rebase")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        checked = planted.every_gate(work, root, tree)
        candidate = gate.Candidate(head, commit, (planted.DOOR_PATH,))
        verdict, printed = testing.captured(lambda: checked.check(candidate, False))
        measured = git.show(root, verdict.final, planted.DOOR_PATH) if verdict.final else b""
        holds = (
            merged.is_summed
            and "| 2 |" in (merged.text or "")
            and verdict.is_accepted
            and measured == base_text.replace("| 2 |", "| 1 |").encode()
        )
        label = (
            "a rebase merges a lower and a raise of one row by a sum to 2, and the check of the gate writes the "
            "measured count 1 of the build into the commit that it lands"
        )
        expect(label if holds else f"{label}.  The ledger is {measured!r}.  The output of the gate:\n{printed}", holds)


def planted_branches(root: Path, files: dict[str, tuple[str, str, str]]) -> str:
    """Plant a repository with the attributes of the tree, and a branch topic beside its main, and return main.

    Each file maps to its base, main and topic copies.  The base commit holds the registry of the gate test too.
    """
    root.mkdir(parents=True)
    git.init(root)
    attributes = (paths.REPO_ROOT / ".gitattributes").read_text(encoding="utf-8")
    texts = {".gitattributes": attributes, "utils/registry.txt": planted.REGISTRY}
    for path, (base, _main, _topic) in files.items():
        texts[path] = base
    for path, text in texts.items():
        (root / path).parent.mkdir(parents=True, exist_ok=True)
        (root / path).write_text(text, encoding="utf-8")
    base_commit = git.commit_all(root, "Plant the base")
    main_branch = git.run(root, "rev-parse", "--abbrev-ref", "HEAD").decode().strip()
    for path, (_base, _main, topic) in files.items():
        (root / path).write_text(topic, encoding="utf-8")
    git.run(root, "add", "-A")
    tree = git.run(root, "write-tree").decode().strip()
    topic_commit = git.run(
        root, "commit-tree", tree, "-p", base_commit, "-m", "Change the topic", extra=git.SCRATCH_IDENTITY
    )
    git.run(root, "branch", "-f", "topic", topic_commit.decode().strip())
    for path, (_base, main_text, _topic) in files.items():
        (root / path).write_text(main_text, encoding="utf-8")
    git.commit_all(root, "Change main")
    return main_branch


def rebased(work: Path, files: dict[str, tuple[str, str, str]], is_driven: bool) -> tuple[int, dict[str, str]]:
    """Rebase the planted topic onto the planted main, and return the exit and the text of each file after it.

    With `is_driven`, the configuration names the driver of this tree (assay.setup.merge_driver), else none.
    """
    root = work / "repo"
    main_branch = planted_branches(root, files)
    command = merge_driver.driver_command(paths.REPO_ROOT, sys.executable)
    configured = ("-c", f"{merge_driver.DRIVER_KEY}={command}") if is_driven else ()
    completed = git.run_any_exit(root, *configured, "rebase", main_branch, "topic", extra=git.SCRATCH_IDENTITY)
    return completed.exit, {path: (root / path).read_text(encoding="utf-8") for path in files}


def driver_cases(expect: testing.Expect) -> None:
    """Hold the driver of git in a planted rebase and in `git merge-tree`, with the attributes of the tree."""
    base_ledger = doors("a.h | header-door | 4 | - | -", "b.h | header-door | 2 | - | -")
    adjacent = (
        base_ledger,
        doors("a.h | header-door | 5 | - | -", "b.h | header-door | 2 | - | -"),
        doors("a.h | header-door | 4 | - | -", "b.h | header-door | 3 | - | -"),
    )
    summed = (base_ledger, adjacent[1], doors("a.h | header-door | 7 | - | -", "b.h | header-door | 2 | - | -"))
    old = mint_row(FIXY, "mint_old", "include/fixy/Old.h", 3)
    first = mint_row(FIXY, "mint_alpha", "include/fixy/Alpha.h", 2)
    second = mint_row(FIXY, "mint_beta", "include/fixy/Beta.h", 2)
    mints = (inventory(old), inventory(first, old), inventory(second, old))
    clash = (inventory(old), inventory(), inventory(replace_hs14(old, 4)))
    runs = {
        "with the driver, changes of adjacent rows of a ledger merge, and the rebase ends": (
            {DOORS: adjacent},
            True,
            {DOORS: doors("a.h | header-door | 5 | - | -", "b.h | header-door | 3 | - | -")},
        ),
        "with the attribute and no configuration of the driver, the adjacent rows conflict by their lines": (
            {DOORS: adjacent},
            False,
            None,
        ),
        "with the driver, two different raises of one row of a ledger merge by a sum": (
            {DOORS: summed},
            True,
            {DOORS: doors("a.h | header-door | 8 | - | -", "b.h | header-door | 2 | - | -")},
        ),
        "with the driver, two series that each add a mint rebase with no conflict, with the summary of the rows": (
            {mint_inventory.INVENTORY: mints},
            True,
            {mint_inventory.INVENTORY: inventory(first, second, old)},
        ),
        "with the driver, a mint that one side removes and the other side changes stops the rebase with markers": (
            {mint_inventory.INVENTORY: clash},
            True,
            None,
        ),
    }
    for label, (files, is_driven, expected) in runs.items():
        with tempfile.TemporaryDirectory(prefix="merge-driver-") as work:
            status, found = rebased(Path(work), files, is_driven)
        if expected is None:
            holds = status != 0 and all("<<<<<<<" in text for text in found.values())
        else:
            holds = status == 0 and found == expected
        expect(label if holds else f"{label}: the rebase exits {status} and gives {found}", holds)
    with tempfile.TemporaryDirectory(prefix="merge-driver-") as work:
        root = Path(work) / "repo"
        main_branch = planted_branches(root, {mint_inventory.INVENTORY: mints})
        command = merge_driver.driver_command(paths.REPO_ROOT, sys.executable)
        configured = ("-c", f"{merge_driver.DRIVER_KEY}={command}")
        completed = git.run_any_exit(root, *configured, "merge-tree", "--write-tree", main_branch, "topic")
        tree = completed.out.split("\n", 1)[0].strip()
        merged = git.run(root, "show", f"{tree}:{mint_inventory.INVENTORY}").decode() if completed.exit == 0 else ""
        expect(
            "`git merge-tree --write-tree` runs the driver too, so the check of a coordinator agrees with a rebase",
            completed.exit == 0 and merged == inventory(first, second, old),
        )


def configure_cases(expect: testing.Expect) -> None:
    """Hold the configuration of the driver: two keys of the main work tree, no earlier driver, and no second write."""
    with tempfile.TemporaryDirectory(prefix="merge-configure-") as work_text:
        root = Path(work_text) / "repo"
        root.mkdir()
        git.init(root)
        git.run(root, "config", "merge.ledger.driver", "an earlier driver")
        first = merge_driver.configure(root, "python3")
        second = merge_driver.configure(root, "python3")
        driver = git.run(root, "config", "--get", merge_driver.DRIVER_KEY).decode().strip()
        is_old = git.run_any_exit(root, "config", "--get", "merge.ledger.driver").exit == 0
        expected = merge_driver.driver_command(root.resolve(), "python3")
        expect(
            f"the first call removes the earlier driver and writes the two keys, and a second call writes nothing: "
            f"{first} then {second}",
            len(first) == 3
            and first[0].startswith("removed the section merge.ledger")
            and all(line.endswith("(written)") for line in first[1:])
            and len(second) == 2
            and all(line.endswith("(already written)") for line in second)
            and driver == expected
            and not is_old,
        )


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    groups = (planted_cases, kind_cases, authority_cases, driver_cases, configure_cases)
    return testing.run(__name__.removeprefix("assay."), argv, groups, is_lock_test=True)
