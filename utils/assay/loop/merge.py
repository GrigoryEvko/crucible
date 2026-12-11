"""merge — the merge of one file of the tree from three copies, which `loop land` and the merge driver of git share.

Purpose
    The composition of `loop land` merges each file that a request and
    main both change (merged_patch() of assay.loop.land).  A rebase or a
    merge of git merges the same files in a work tree.  Both call
    merged_file() of this module, so the two give the same text for each
    file, and they agree on what conflicts.

The kinds
    kind_of() gives the kind of a path:
      * ledger: a file utils/ledgers/RULE.txt of a rule of the registry with
        a ledger.  merge() of assay.core.ledger merges it by the keys of its
        rows.  A ledger with no file has the text None.
      * registry: utils/registry.txt.  It merges by its lines, and on a
        conflict by its rows and their fields (merged_registry()).
      * inventory: misc/mint-inventory.md.  Its rows merge by their keys in
        each section, and the writer of assay.loop.derive.mint_inventory
        writes the summary again from the merged rows.
      * walk: test/layer/walk-checks.txt.  Its rows merge by their check
        files, and the writer of assay.loop.derive.walk_units writes the list.
      * text: each other file.  It merges by its lines with `git merge-file`.

The sum
    Two sides that change one count, such as a count row of a ledger or the
    HS14 cell of a row of the inventory, merge to the base plus the change
    of each side.  The `equal` of merged_file() tells how two equal changes
    of such a count merge.  The composition of `loop land` reads them as two
    changes (EqualChange.SUM), so two raises of a row from 1 to 2 give 3.
    The merge driver of a rebase reads them as one change
    (EqualChange.AGREE), because a branch can hold a commit that main holds
    already in a folded copy (assay.core.ledger).  A summed count can be too high only by the overlap
    of the two changes, and it never hides a rise past the sum of the two
    independent changes.  The result of a rebase is thus provisional, and
    the gate is the authority: its reduce writes the measured count of each
    ledger at the land, and it writes each built file, such as the
    inventory, from the build of the composed tree (assay.loop.gate).
    Merged.is_summed tells that a merge summed a count.

The symmetry
    merged_file() gives the same text for the copies (base, ours, theirs)
    and (base, theirs, ours).  Two adds of names at one place of a list keep
    their sorted order, two reasons of one row join in their sorted order,
    and the rows of the inventory and of the walk list take the order of
    their writers.

Fail closed
    A copy that does not read, a copy that is not in the form of its writer,
    an unknown section or an unknown form of a row gives MergeConflict, and
    the merge writes no guess.  The caller then refuses the request, or the
    driver writes the conflict markers of `git merge-file`.

The driver
    git runs the driver for a file with the attribute merge=crucible-rows
    of .gitattributes, in a rebase, a merge or `git merge-tree`:

        loop merge-file BASE OURS THEIRS PATH [BASE_LABEL OURS_LABEL THEIRS_LABEL]

    BASE, OURS and THEIRS are the files of the three copies (%O, %A and %B
    of gitattributes(5)).  PATH is the path of the file in the tree (%P).
    The three labels (%S, %X and %Y) name the copies in the conflict
    markers.  git runs the driver in the top of the work tree, so the
    driver reads the registry of the work tree there.  The driver reads two
    equal changes of a ledger count as one change (EqualChange.AGREE), as
    the old copy of a commit that main holds folded.  A merged file goes
    into OURS, and the exit is 0.  A conflict, a ledger with no row, which
    has no file, and a copy that cannot be read each give the reason on the
    standard error, the merge of `git merge-file` in OURS, and the exit 1.
    So git stops at the file, also when the lines merge, and a person reads
    it.  `setup install merge-driver` of assay.setup.merge_driver writes the
    configuration of the driver.  With no configuration, git merges each
    such file by its lines.

`guard selftest tests.loop.test_merge` does a test of the module.
"""

import enum
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path, PurePosixPath

from assay.core import git
from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core.exit import ExitCode

# The paths of the kinds of files (the kinds).
INVENTORY_PATH = "misc/mint-inventory.md"
WALK_PATH = "test/layer/walk-checks.txt"
LEDGER_SUFFIX = ".txt"
# The first words of a row of the registry (merged_registry()).
REGISTRY_ROW_WORDS = ("rule", "path")
# The count of the words of a call of the driver with no labels and with the three labels, the labels when git gives
# none, and the largest exit of `git merge-file` that is a count of conflicts (the driver).
PLAIN_WORDS = 4
LABELED_WORDS = 7
DEFAULT_LABELS = ("base", "ours", "theirs")
MOST_CONFLICTS = 127
PROGRAM = "loop merge-file"
USAGE = f"usage: {PROGRAM} BASE OURS THEIRS PATH [BASE_LABEL OURS_LABEL THEIRS_LABEL]"


class MergeConflict(Exception):
    """The three copies of a file do not merge, or a copy does not read (fail closed)."""


class Kind(enum.StrEnum):
    """The kind of a file, which tells how its copies merge (the kinds)."""

    LEDGER = "ledger"
    REGISTRY = "registry"
    INVENTORY = "inventory"
    WALK = "walk"
    TEXT = "text"


@dataclass(frozen=True, slots=True)
class Merged:
    """The merge of one file: its text, or None for no file, and whether it summed two changes of a count."""

    text: str | None
    is_summed: bool = False


def ledger_rule(path: str, rules: Mapping[str, rule_registry.Rule]) -> rule_registry.Rule | None:
    """Return the rule of a ledger path among the rules with a ledger, or None for a path of no such ledger."""
    pure = PurePosixPath(path)
    if pure.parent.as_posix() != rule_ledger.LEDGER_DIRECTORY or pure.suffix != LEDGER_SUFFIX:
        return None
    return rules.get(pure.stem)


def ledger_rules(registry_text: str | None) -> dict[str, rule_registry.Rule]:
    """Return each rule with a ledger of a registry text, by its id.

    A registry that does not read gives no rule, and each ledger then merges as text.
    """
    if registry_text is None:
        return {}
    registry, problems = rule_registry.examine(registry_text)
    if problems:
        return {}
    return {rule_id: rule for rule_id, rule in registry.rules.items() if rule.policy != rule_registry.Policy.NONE}


def kind_of(path: str, rules: Mapping[str, rule_registry.Rule]) -> Kind:
    """Return the kind of a path of the tree (the kinds)."""
    if ledger_rule(path, rules) is not None:
        return Kind.LEDGER
    if path == rule_registry.REGISTRY_PATH:
        return Kind.REGISTRY
    if path == INVENTORY_PATH:
        return Kind.INVENTORY
    if path == WALK_PATH:
        return Kind.WALK
    return Kind.TEXT


def merged_file(
    root: Path,
    path: str,
    texts: tuple[str | None, str | None, str | None],
    rules: Mapping[str, rule_registry.Rule],
    equal: rule_ledger.EqualChange = rule_ledger.EqualChange.SUM,
) -> Merged:
    """Return the merge of the base, ours and theirs copies of one file of the tree.

    A copy of None is no file.  `root` is a git repository, which `git merge-file` needs.  `rules` gives each rule with
    a ledger (ledger_rules()).  `equal` tells how two sides that change one count of a ledger to one value merge.

    Raises:
        MergeConflict: If the copies conflict, or a copy does not read (fail closed)
    """
    base, ours, theirs = texts
    rule = ledger_rule(path, rules)
    if rule is not None:
        return merged_ledger(rule, path, texts, equal)
    if ours == base or ours == theirs:
        return Merged(theirs)
    if theirs == base:
        return Merged(ours)
    if base is None or ours is None or theirs is None:
        raise MergeConflict(f"{path}: one side adds or removes the file, and the other side changes it")
    sides = (base, ours, theirs)
    kind = kind_of(path, rules)
    if kind is Kind.REGISTRY:
        return Merged(merged_registry_text(root, sides))
    if kind is Kind.INVENTORY:
        return merged_inventory(sides, equal)
    if kind is Kind.WALK:
        return Merged(merged_walk(sides))
    merged = merged_lines(root, sides)
    if merged is None:
        raise MergeConflict(f"{path}: the two sides change the same lines")
    return Merged(merged)


def merged_ledger(
    rule: rule_registry.Rule,
    path: str,
    texts: tuple[str | None, str | None, str | None],
    equal: rule_ledger.EqualChange,
) -> Merged:
    """Return the merge of a ledger by its rows (merge() of assay.core.ledger).

    A side that keeps the base gives the other side, unless the policy of the rule is a count and `equal` is a sum.
    Then two equal changes go through merge() too, which sums them (the sum).

    Raises:
        MergeConflict: If the merge of the ledger conflicts, or a copy does not read
    """
    base, ours, theirs = texts
    is_count_sum = rule.policy == rule_registry.Policy.COUNT and equal == rule_ledger.EqualChange.SUM
    if ours == base:
        return Merged(theirs)
    if theirs == base or (ours == theirs and not is_count_sum):
        return Merged(ours)
    try:
        merged = rule_ledger.merge(rule, texts, path, equal)
    except rule_ledger.LedgerError as problem:
        raise MergeConflict(str(problem)) from None
    return Merged(merged.text, bool(merged.summed))


# ── The lines ──────────────────────────────────────────────────────────────


def merged_lines(root: Path, texts: tuple[str, str, str]) -> str | None:
    """Merge the base, ours and theirs texts by their lines with `git merge-file`, or give None on a conflict.

    Raises:
        git.GitError: If git cannot run, or `git merge-file` gives an error
    """
    base, ours, theirs = (git.hash_object(root, text.encode("utf-8")) for text in texts)
    name = git.merge_file(root, ours, base, theirs)
    return None if name is None else (git.blobs(root, [name])[0] or b"").decode("utf-8")


def chosen[Item](base: Item, ours: Item, theirs: Item, what: str) -> Item:
    """Return the side that changed an item, or the item that the two sides agree on.

    Raises:
        MergeConflict: If the two sides change the item differently
    """
    if ours == base:
        return theirs
    if theirs == base or ours == theirs:
        return ours
    raise MergeConflict(f"the two sides change {what} differently")


def merged_rows[Key, Value](
    sides: tuple[Mapping[Key, Value], Mapping[Key, Value], Mapping[Key, Value]],
    merge_value: Callable[[Key, Value, Value, Value], Value],
    what: str,
) -> dict[Key, Value]:
    """Merge three maps of rows by their keys, and give the merged rows in no set sequence.

    A row that one side keeps takes the other side, which can remove it.  `merge_value` merges a row that the two
    sides change, and it gets the base, ours and theirs copies.  Complexity: linear in the keys.

    Raises:
        MergeConflict: If one side removes a row that the other side changes, or the two sides add one key
            differently
    """
    merged: dict[Key, Value] = {}
    base, ours, theirs = sides
    for key in {*base, *ours, *theirs}:
        copies = (base.get(key), ours.get(key), theirs.get(key))
        if copies[1] == copies[0]:
            value = copies[2]
        elif copies[2] == copies[0]:
            value = copies[1]
        elif copies[0] is None or copies[1] is None or copies[2] is None:
            if copies[1] != copies[2]:
                raise MergeConflict(f"the two sides add, remove or change the row {key} of {what} differently")
            value = copies[1]
        else:
            value = merge_value(key, copies[0], copies[1], copies[2])
        if value is not None:
            merged[key] = value
    return merged


# ── The registry ───────────────────────────────────────────────────────────


def merged_words(root: Path, texts: tuple[str, str, str]) -> str | None:
    """Merge the base, ours and theirs copies of one text cell by their words, or give None on a conflict.

    Each word goes on a line of its own, and a space between two spaces gives an empty word, so the join restores each
    space of the text.
    """
    split = tuple("".join(f"{word}\n" for word in text.split(" ")) for text in texts)
    merged = merged_lines(root, (split[0], split[1], split[2]))
    return None if merged is None else " ".join(merged.split("\n")[:-1])


def merged_set(texts: tuple[str, str, str]) -> str:
    """Merge the base, ours and theirs copies of a list of names with commas: each side keeps its adds and removes.

    The names that stay keep their sequence in the side that moves them, else in the base.  Each side adds its names
    in runs after an anchor, the last name before the run in that side that stays.  Two different runs at one anchor
    go in their sorted order, so the merge does not depend on which side is ours.  Complexity: O(n log n) in the
    names.

    Raises:
        MergeConflict: If the two sides move the names that stay differently
    """
    base, ours, theirs = (text.split(",") for text in texts)
    return ",".join(merged_names((base, ours, theirs)))


def merged_names(lists: tuple[Sequence[str], Sequence[str], Sequence[str]]) -> list[str]:
    """Merge the base, ours and theirs copies of a sequence of names as merged_set() does.

    Raises:
        MergeConflict: If the two sides move the names that stay differently
    """
    base, ours, theirs = lists
    removed = (set(base) - set(ours)) | (set(base) - set(theirs))
    stays = {item for item in base if item not in removed}
    kept = list(
        chosen(
            tuple(item for item in base if item in stays),
            tuple(item for item in ours if item in stays),
            tuple(item for item in theirs if item in stays),
            "the sequence of the names of a list",
        )
    )
    runs: dict[str, list[tuple[str, ...]]] = {}
    for side in (ours, theirs):
        anchor = ""
        run: list[str] = []
        for item in (*side, None):
            if item is None or item in kept:
                if run and tuple(run) not in runs.setdefault(anchor, []):
                    runs[anchor].append(tuple(run))
                run = []
                anchor = item or anchor
            elif item not in base:
                run.append(item)
    result: list[str] = []
    for anchor in ("", *kept):
        if anchor:
            result.append(anchor)
        for run_names in sorted(runs.get(anchor, [])):
            result += [item for item in run_names if item not in result]
    return result


def merged_row(root: Path, rows: tuple[str, str, str]) -> str:
    """Merge three copies of one row of the registry by its fields (the registry).

    A word KEY=VALUE merges by its value: a value of a list with commas merges by merged_set(), and a text cell after
    a bar merges by its words.  The fields keep the sequence that merged_names() gives.  Each other change of one field
    by the two sides is a conflict.

    Raises:
        MergeConflict: If the two sides change one field differently, and the field merges by no rule of this function
    """
    base, ours, theirs = rows
    if ours == base or ours == theirs:
        return theirs if ours == base else ours
    if theirs == base:
        return ours
    parts = [row.split(" | ") for row in rows]
    if len({len(part) for part in parts}) != 1:
        raise MergeConflict(f"the two sides change the cells of the registry row {ours.split(' ', 2)[:2]} differently")
    heads = [part[0].split(" ") for part in parts]
    if len({tuple(words[:2]) for words in heads}) != 1:
        raise MergeConflict("the two sides change the key of a registry row")
    # Each word KEY=VALUE maps KEY to "=VALUE", and a word with no sign maps to "", so a join gives the word back.
    fields = [{word.partition("=")[0]: "".join(word.partition("=")[1:]) for word in words[2:]} for words in heads]
    words = heads[1][:2]
    shown = " ".join(words)
    values: dict[str, str] = {}
    for key in {*fields[0], *fields[1], *fields[2]}:
        sides = (fields[0].get(key), fields[1].get(key), fields[2].get(key))
        if sides[1] == sides[0] or sides[1] == sides[2] or sides[2] == sides[0]:
            value = sides[2] if sides[1] == sides[0] else sides[1]
        elif all(side is not None and side.startswith("=") for side in sides) and "," in f"{sides[1]}{sides[2]}":
            value = "=" + merged_set((str(sides[0])[1:], str(sides[1])[1:], str(sides[2])[1:]))
        else:
            raise MergeConflict(f"the two sides change the field {key} of the registry row {shown} differently")
        if value is not None:
            values[key] = value
    order = merged_names((list(fields[0]), list(fields[1]), list(fields[2])))
    if set(values) - set(order):
        raise MergeConflict(f"the fields of the registry row {shown} have no sequence")
    words += [f"{key}{values[key]}" for key in order if key in values]
    cells: list[str] = []
    for index in range(1, len(parts[1])):
        copies = (parts[0][index], parts[1][index], parts[2][index])
        if copies[1] == copies[0] or copies[1] == copies[2] or copies[2] == copies[0]:
            cell: str | None = copies[2] if copies[1] == copies[0] else copies[1]
        else:
            cell = merged_words(root, copies)
        if cell is None:
            raise MergeConflict(f"the two sides change the same words of a text of the registry row {shown}")
        cells.append(cell)
    return " | ".join([" ".join(words), *cells])


def row_key(line: str) -> str:
    """Return the key of a row of the registry, its first two words, or "" for a line that is no row (the registry)."""
    words = line.split(" ", 2)
    return f"{words[0]} {words[1]}" if len(words) == 3 and words[0] in REGISTRY_ROW_WORDS else ""


def merged_registry(root: Path, texts: tuple[str, str, str]) -> str:
    """Merge three copies of the registry by its rows: the place of each row by its key, and each row by its fields.

    The merge of the places reads each row as its key, so two changes of one row do not conflict there.  A row that
    one side removes and the other side changes is a conflict.  Complexity: linear in the lines, and one merge of the
    fields for each row that the two sides change.

    Raises:
        MergeConflict: If the places of the rows conflict, or a row does not merge (merged_row())
    """
    lines = [text.splitlines() for text in texts]
    rows = [{row_key(line): line for line in side if row_key(line)} for side in lines]
    for key, line in rows[0].items():
        is_lost = key not in rows[1] and rows[2].get(key, line) != line
        if is_lost or (key not in rows[2] and rows[1].get(key, line) != line):
            raise MergeConflict(
                f"{rule_registry.REGISTRY_PATH}: one side removes the row {key}, and the other side changes it"
            )
    skeleton = tuple("".join(f"{row_key(line) or line}\n" for line in side) for side in lines)
    merged = merged_lines(root, (skeleton[0], skeleton[1], skeleton[2]))
    if merged is None:
        raise MergeConflict(f"{rule_registry.REGISTRY_PATH}: the two sides add, remove or move rows at the same place")
    result: list[str] = []
    for line in merged.splitlines():
        copies = (rows[0].get(line), rows[1].get(line), rows[2].get(line))
        if copies == (None, None, None):
            result.append(line)
            continue
        present = [item for item in copies if item is not None]
        if copies[0] is None and len(set(present)) > 1:
            raise MergeConflict(f"{rule_registry.REGISTRY_PATH}: the two sides add the row {line} differently")
        result.append(merged_row(root, (copies[0] or present[0], copies[1] or present[0], copies[2] or present[0])))
    return "".join(f"{line}\n" for line in result)


def merged_registry_text(root: Path, texts: tuple[str, str, str]) -> str:
    """Merge three copies of the registry by their lines, else by their rows (merged_registry()).

    Raises:
        MergeConflict: If the lines conflict and the rows do not merge either
    """
    merged = merged_lines(root, texts)
    return merged if merged is not None else merged_registry(root, texts)


# ── The inventory ──────────────────────────────────────────────────────────


def merged_inventory(texts: tuple[str, str, str], equal: rule_ledger.EqualChange) -> Merged:
    """Merge three copies of the mint inventory by their rows, and write the summary again (the kinds).

    The key of a row is its section, its mint cell and its site cell.  Each cell that one side changes takes that
    change, and the HS14 cells of a row that the two sides change merge by a sum (the sum).  Two equal changes of an
    HS14 cell sum in the mode SUM of `equal`, and they are one change in the mode AGREE.  The rows take the
    sequence of the writer: the section, the name of the mint, and the site.  The writer then sorts by the entity of
    the record, which the text does not hold.  Rows with one such key, the overloads of one mint in one header, take
    the sequence of each copy that holds them all, when these copies agree.

    Raises:
        MergeConflict: If a copy is not in the form of the writer, the two sides change a cell differently, one side
            removes a row that the other side changes, or the sequence of the overloads is not known
    """
    from assay.loop.derive import mint_inventory

    try:
        sides = tuple(mint_inventory.shown_rows(text) for text in texts)
    except ValueError as problem:
        raise MergeConflict(f"{INVENTORY_PATH}: a copy does not read: {problem}") from None
    keyed: list[dict[tuple[str, str, str], tuple[str, ...]]] = []
    for rows in sides:
        side = {(row.group, row.cells[0], row.cells[mint_inventory.SITE_CELL]): row.cells for row in rows}
        if len(side) != len(rows):
            raise MergeConflict(f"{INVENTORY_PATH}: a copy holds one row two times")
        keyed.append(side)
    is_summed = False

    def merge_cells(
        key: tuple[str, str, str], base: tuple[str, ...], ours: tuple[str, ...], theirs: tuple[str, ...]
    ) -> tuple[str, ...]:
        """Return the cells of a row that the two sides change: each cell by its side, and HS14 by a sum."""
        nonlocal is_summed
        cells: list[str] = []
        for index, copies in enumerate(zip(base, ours, theirs, strict=True)):
            if index != mint_inventory.HS14_CELL:
                cells.append(chosen(*copies, f"the cell {index + 1} of the row {key[1]} of {INVENTORY_PATH}"))
                continue
            try:
                counts = [mint_inventory.hs14_count(cell) for cell in copies]
            except ValueError as problem:
                raise MergeConflict(f"{INVENTORY_PATH}: {problem}") from None
            if counts[1] == counts[2] and equal == rule_ledger.EqualChange.AGREE:
                cells.append(copies[1])
                continue
            is_summed = is_summed or (counts[1] != counts[0] and counts[2] != counts[0])
            cells.append(mint_inventory.hs14_cell(counts[1] + counts[2] - counts[0]))
        return tuple(cells)

    merged = merged_rows((keyed[0], keyed[1], keyed[2]), merge_cells, INVENTORY_PATH)
    ordered = ordered_keys(merged, keyed)
    shown = [mint_inventory.ShownRow(key[0], merged[key]) for key in ordered]
    try:
        return Merged(mint_inventory.rendered(shown), is_summed)
    except ValueError as problem:
        raise MergeConflict(f"{INVENTORY_PATH}: the merged rows do not render: {problem}") from None


def ordered_keys(
    merged: Mapping[tuple[str, str, str], tuple[str, ...]], sides: Sequence[Mapping[tuple[str, str, str], object]]
) -> list[tuple[str, str, str]]:
    """Return the keys of the merged rows of the inventory in the sequence of the writer (merged_inventory()).

    Complexity: O(r log r) in the rows.

    Raises:
        MergeConflict: If the copies that hold each row of one sort key disagree on their sequence, or no copy holds
            them all
    """

    def sort_key(key: tuple[str, str, str]) -> tuple[str, str, str]:
        """Return the section, the name of the mint with no parameter types, and the site of a key."""
        return key[0], key[1].strip("`").split("(", 1)[0], key[2]

    classes: dict[tuple[str, str, str], list[tuple[str, str, str]]] = {}
    for key in merged:
        classes.setdefault(sort_key(key), []).append(key)
    ordered: list[tuple[str, str, str]] = []
    for name in sorted(classes):
        members = classes[name]
        if len(members) == 1:
            ordered += members
            continue
        sequences = {
            tuple(key for key in side if key in members) for side in sides if all(key in side for key in members)
        }
        if len(sequences) != 1:
            raise MergeConflict(
                f"{INVENTORY_PATH}: the sequence of the overloads of {name[1]} in {name[2]} is not known"
            )
        ordered += next(iter(sequences))
    return ordered


# ── The walk list ──────────────────────────────────────────────────────────


def merged_walk(texts: tuple[str, str, str]) -> str:
    """Merge three copies of the walk list by the rows of their check files, and write the list (the kinds).

    Each cell that one side changes takes that change.

    Raises:
        MergeConflict: If a copy is not in the form of the writer, the two sides change a cell differently, or one
            side removes a row that the other side changes
    """
    from assay.loop.derive import walk_units

    keyed: list[dict[str, tuple[str, str]]] = []
    for text in texts:
        read = walk_units.read_list_text(text)
        side = {check: (row.weight, row.namespaces) for check, row in read.rows.items()}
        try:
            is_written = walk_units.list_text([(check, *cells) for check, cells in side.items()]) == text
        except ValueError:
            is_written = False
        if read.problems or not is_written:
            raise MergeConflict(f"{WALK_PATH}: a copy is not in the form of the writer")
        keyed.append(side)

    def merge_cells(
        check: str, base: tuple[str, str], ours: tuple[str, str], theirs: tuple[str, str]
    ) -> tuple[str, str]:
        """Return the weight and the namespace cell of a row that the two sides change."""
        weight = chosen(base[0], ours[0], theirs[0], f"the weight of {check} in {WALK_PATH}")
        return weight, chosen(base[1], ours[1], theirs[1], f"the namespaces of {check} in {WALK_PATH}")

    merged = merged_rows((keyed[0], keyed[1], keyed[2]), merge_cells, WALK_PATH)
    return walk_units.list_text([(check, *cells) for check, cells in sorted(merged.items())])


# ── The driver ─────────────────────────────────────────────────────────────


def driven_text(root: Path, files: tuple[Path, Path, Path], path: str) -> str:
    """Return the merge of the three files of the driver, with the rules of the registry of the work tree.

    Raises:
        MergeConflict: If a file cannot be read, the copies conflict, or the merge gives no file
    """
    try:
        texts = tuple(item.read_text(encoding="utf-8") for item in files)
    except (OSError, UnicodeDecodeError) as problem:
        raise MergeConflict(f"a copy of {path} cannot be read: {problem}") from None
    try:
        registry_text: str | None = (root / rule_registry.REGISTRY_PATH).read_text(encoding="utf-8")
    except OSError, UnicodeDecodeError:
        registry_text = None
    rules = ledger_rules(registry_text)
    merged = merged_file(root, path, (texts[0], texts[1], texts[2]), rules, rule_ledger.EqualChange.AGREE)
    if merged.text is None:
        raise MergeConflict(f"the merged {path} has no row, and a ledger with no row has no file")
    return merged.text


def line_merge(root: Path, files: tuple[Path, Path, Path], labels: Sequence[str]) -> None:
    """Merge the three files by their lines into the file ours with `git merge-file`, with conflict markers.

    Raises:
        git.GitError: If git cannot run, or `git merge-file` gives an error
    """
    base, ours, theirs = files
    base_label, ours_label, theirs_label = labels
    labeled = ("-L", ours_label, "-L", base_label, "-L", theirs_label)
    completed = git.run_any_exit(root, "merge-file", *labeled, str(ours), str(base), str(theirs))
    if not 0 <= completed.exit <= MOST_CONFLICTS:
        raise git.GitError(f"`git merge-file` gives an error: {completed.err.strip()}")


def main(argv: list[str]) -> int:
    """Merge three copies of a file into the file ours, or give the lines and the exit 1 on a conflict (the driver)."""
    if len(argv) not in (PLAIN_WORDS, LABELED_WORDS):
        check_report.write_line(USAGE, is_error=True)
        return ExitCode.USAGE
    root = Path.cwd()
    files = (Path(argv[0]), Path(argv[1]), Path(argv[2]))
    path = argv[3]
    labels = tuple(argv[PLAIN_WORDS:]) if len(argv) == LABELED_WORDS else DEFAULT_LABELS
    try:
        text = driven_text(root, files, path)
    except MergeConflict as reason:
        check_report.write_line(f"{PROGRAM}: {path} does not merge by its rows: {reason}", is_error=True)
        try:
            line_merge(root, files, labels)
        except git.GitError as problem:
            check_report.write_line(f"{PROGRAM}: {problem}", is_error=True)
        return ExitCode.FINDINGS
    files[1].write_text(text, encoding="utf-8")
    return ExitCode.OK
