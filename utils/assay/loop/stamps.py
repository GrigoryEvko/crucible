"""stamps — write the inputs of the quarantine plugin that the build system tracks.

utils/tools/quarantine/Quarantine.cmake runs `loop stamps` at configure time.
It reads the rule table through utils/assay/core/ruletable.py and writes the
files below under the directory OUT.  The plugin reads these files and no
other data of the tree, so each input of a compile is in its command or in its
dependency file.

    table.txt     The global rows: each row of the rule table that is no local
                  row and no enforce row.  It is a correct rule table, and
                  the plugin reads it as one.  Its rows are sorted, and it
                  holds the restrictions of each admit row.  It holds a fixed
                  word in place of each reason, each measure and each
                  `until` family, and no comment.  A new measure of the
                  header costs that moves no header between heavy and light
                  then compiles nothing.  A witness row gives only the name
                  of its class, so a new expression compiles nothing.  The
                  stamp of each compile command holds the hash of this file.
                  A change of a global row then compiles each unit again, and
                  a change of a reason compiles nothing.
    local.txt     Each local row, sorted (the local rows).
    files/PATH    The fact file of one source file: its MD5 hash, and each
                  local row that the file can use (the local rows).  The
                  plugin names the fact file of each file that a unit reads in
                  the dependencies of the unit.
    enforce.txt   The enforce rows, and the kinds that the ledgers count in
                  each path (the counted rows), sorted.  The plugin reads it
                  for a file with no mode stamp, and it then names it in the
                  dependencies of the unit.
    modes/PATH    One mode stamp for each source file that a layer row or a
                  quarantine row holds.  The stamp gives two words, each
                  "error" or "report": the enforce mode of each kind of the
                  file, and the enforce mode of its include kinds.  The stamp
                  of a file of the mode error then gives the word RULE:KIND of
                  each count row above zero of its directory in the ledger of
                  each counted rule, sorted (the counted lines of
                  utils/tools/quarantine/plugin.cpp), and then the word of
                  each count row above zero of the file itself, which a kind
                  that the ledger keys on its file writes, such as
                  ungated-body (is_file_keyed_kind of plugin.h).  The plugin
                  names the mode stamp of each file with a finding in the
                  dependencies of the unit.  So a change of the mode of a
                  file, or of the count rows of its directory, compiles again
                  only the units with a finding in that file.
    counted.txt   The path of the ledger of each counted rule that the tree
                  holds, one for each line.  Quarantine.cmake makes the
                  configure depend on each one, so a change of a ledger
                  writes the stamps again.
    files.json    The state of each source file at its last read, for the
                  refresh.

A counted rule is a rule row of utils/tools/quarantine/kinds.def with the
lines counted, which assay.core.kinds reads, as plugin.h does.

The local rows
    A local row decides a finding only at one name or in one file:
      * A witness row and a home row of an entity in a namespace of
        LOCAL_NAMESPACES.  Each file that spells the last name of the entity
        can use the row.  A unit declares the entity only when it reads such
        a file, because the declaration spells the name.  A home row of the
        class combine is global, because the family home asks if the table
        has one.  A home row of one name is global, because it names a
        namespace of each scope.
      * One path of a layer row or of a language row, when the path is a file.
        Only that file can use it.  The path stays in the global row when a
        different file can see its absence (local_paths).
    A change of a local row changes the fact files of the files that can use
    it.  Only the units that read one of these files compile again.

    A name counts as spelled when it stands anywhere in the text of the file,
    also in a comment.  The scan then needs no lexer.  A file that divides a
    name with a line splice gets no fact file.

    The plugin compares the MD5 hash of the fact file with the text that the
    compile read.  When they differ, or when a file has no fact file, the
    plugin reads local.txt and names it in the dependencies.  A name that a
    macro pastes stands in no file, and the plugin then does the same.  A
    fact file that is not current thus makes a unit compile more frequently,
    and it never hides a row.

The refresh
    An edit of a source file changes its hash and can change the names that it
    spells.  With --refresh, the command writes only the fact file and the mode
    stamp of each file that changed since the last run, and it removes those
    of a file that went.  The build runs it before the first compile.  With
    --depfile, the run lists each source file and each directory that it read
    in a dependency file for Ninja, so a build with no such change does not
    run it.  A refresh writes nothing when the rows are not the rows of the
    last configure, because the stamp of the compile commands then does not
    agree with them.  The configure that must follow writes each file.

The command writes a file only when its content changes, so a configure run
with no change of a fact or a mode makes no unit dirty.  It removes the fact
file and the mode stamp of a file that no row holds any more, or that does not
exist any more.

Usage:
    loop stamps --root ROOT --rules TABLE --out DIR [--build BUILD]
                [--refresh [--depfile FILE --stamp FILE]]
    guard selftest loop.stamps

Exit 0 on success, 1 when the table does not obey its format or a file cannot
be written.
"""

from __future__ import annotations

import argparse
import dataclasses
import hashlib
import json
import os
import re
import sys
import tempfile
import time
from pathlib import Path
from typing import NamedTuple

from assay.core import kinds as plugin_kinds
from assay.core import rows as rows_grammar
from assay.core import ruletable as layer_rules

COUNTED_FILE = "counted.txt"
TABLE_FILE = "table.txt"
LOCAL_FILE = "local.txt"
ENFORCE_FILE = "enforce.txt"
STATE_FILE = "files.json"
LEDGERS = Path("utils") / "ledgers"

# The suffixes of a file that a C++ unit can read.  A finding in a file with a
# different suffix gets enforce.txt as its dependency, and the plugin reads
# local.txt for such a file.
SOURCE_SUFFIXES = (".c", ".cc", ".cpp", ".cxx", ".def", ".h", ".hh", ".hpp", ".hxx", ".inc", ".inl", ".ipp", ".tcc")
MODES_DIRECTORY = "modes"
FACTS_DIRECTORY = "files"
# The classes of a file with a mode stamp.  The quarantine rule does not apply to a file of a host row or of a kernel
# row, and that file has no mode stamp.
MODE_CLASSES = frozenset(("base", "quarantined"))
# The top namespaces of the entities whose home rows and witness rows are local.  Each file that declares a name in one
# of them is a file of the tree.  is_local_namespace() of utils/tools/quarantine/rule_table.cpp names the same ones.
LOCAL_NAMESPACES = frozenset(("foundation", "fixy", "crucible"))
# The word in place of a reason, a measure or a family.  No finding holds it.
STATED = "stated"
NAME_PATTERN = re.compile(rb"[A-Za-z_][A-Za-z0-9_]*")
# A line splice between two characters of a name.
SPLICED_NAME_PATTERN = re.compile(rb"[A-Za-z0-9_]\\[ \t]*\r?\n[A-Za-z0-9_]")
# A file that changed in this time before a run has the state UNSETTLED, in nanoseconds.  A second change in the same
# tick of the clock of the file system then cannot hide from the next refresh.
SETTLE_NS = 2_000_000_000


class FileState(NamedTuple):
    """The size and the two change times of a source file."""

    size: int
    modified_ns: int
    changed_ns: int


# The state of a file that the next refresh reads again.  No file has this size.
UNSETTLED = FileState(-1, 0, 0)


@dataclasses.dataclass(frozen=True, slots=True)
class LocalRows:
    """The local rows of a table: the rows of each last name, and the rows of each file."""

    names: dict[bytes, tuple[str, ...]]
    files: dict[str, tuple[str, ...]]

    def text(self) -> str:
        """Return the text of local.txt: each row one time, sorted."""
        rows = {row for group in (self.names, self.files) for lines in group.values() for row in lines}
        return "".join(f"{row}\n" for row in sorted(rows))


@dataclasses.dataclass(frozen=True, slots=True)
class Rows:
    """The rows of a table and of the ledgers as the plugin reads them."""

    table: layer_rules.RuleTable
    global_text: str
    local: LocalRows
    enforce_text: str
    counted: dict[str, tuple[str, ...]]
    ledgers: tuple[str, ...]

    def key(self) -> str:
        """Return the hash of each text that decides the content of a fact file or of a mode stamp."""
        texts = (self.global_text, self.local.text(), self.enforce_text)
        own_text = Path(__file__).read_bytes()
        return hashlib.sha256("\0".join(texts).encode() + b"\0" + own_text).hexdigest()


class SourceTree(NamedTuple):
    """Each source file that a row holds, by its path relative to the root, and each directory of the walk."""

    files: dict[str, FileState]
    directories: tuple[str, ...]


def local_paths(table: layer_rules.RuleTable) -> dict[str, str]:
    """Return the name of the layer of each path of a layer row that is local.

    Such a path is a file, and each other file gives the same answers without
    the path in its row:
      * A directory path holds the file and makes it a base file, so the class
        of the file stays.
      * The row keeps one path.  A row with no directory keeps its first file.
      * The lowest rank of a layer path gives the rank of a project root
        (ruletable.root_ranks), and the remaining paths give the same rank.
    Complexity: O(paths * paths).
    """
    kept: dict[str, list[str]] = {}
    for layer in table.layers:
        directories = [path for path in layer.paths if path.endswith("/")]
        kept[layer.name] = directories or [min(layer.paths)]
    bare = dataclasses.replace(
        table, layers=tuple(dataclasses.replace(layer, paths=tuple(kept[layer.name])) for layer in table.layers)
    )
    ranks = layer_rules.root_ranks(bare)
    found: dict[str, str] = {}
    for layer in table.layers:
        for path in layer.paths:
            root = layer_rules.root_of_path(path)
            has_rank = root == "" or ranks.get(root, layer.rank + 1) <= layer.rank
            if path not in kept[layer.name] and bare.class_of(path)[0] == "base" and has_rank:
                found[path] = layer.name
    return found


def local_language_paths(table: layer_rules.RuleTable) -> dict[str, str]:
    """Return the layer of each path of a language row that is a file, for each row that keeps a directory."""
    return {
        path: layer
        for layer, paths in table.languages
        if any(path.endswith("/") for path in paths)
        for path in paths
        if not path.endswith("/")
    }


def is_local_name(entity: str) -> bool:
    """Say if ENTITY is a qualified name in a namespace of LOCAL_NAMESPACES."""
    top, separator, _ = entity.partition("::")
    return bool(separator) and top in LOCAL_NAMESPACES


def is_local_home(home: layer_rules.Home) -> bool:
    """Say if a home row is local (the local rows)."""
    return is_local_name(home.entity) and home.home_class != "combine"


def home_words(home: layer_rules.Home) -> str:
    """Return the words of a home row, with its paths sorted.

    The paths of a row are a set.  The record homed of the plugin gives them in this sequence.
    """
    return " ".join(("home", home.home_class, home.entity, *sorted(home.paths)))


def split_table(table: layer_rules.RuleTable) -> tuple[layer_rules.RuleTable, LocalRows]:
    """Return the table of the global rows of TABLE, and its local rows."""
    layer_paths, language_paths = local_paths(table), local_language_paths(table)
    names: dict[bytes, list[str]] = {}
    for home in filter(is_local_home, table.homes):
        names.setdefault(home.entity.rpartition("::")[2].encode(), []).append(home_words(home))
    for witness in table.witnesses:
        if is_local_name(witness.name):
            names.setdefault(witness.name.rpartition("::")[2].encode(), []).append(f"witness {witness.name}")
    files: dict[str, list[str]] = {}
    for path, layer_name in layer_paths.items():
        files.setdefault(path, []).append(f"layer {layer_name} {path}")
    for path, layer_name in language_paths.items():
        files.setdefault(path, []).append(f"language {layer_name} {path}")
    global_table = dataclasses.replace(
        table,
        layers=tuple(
            dataclasses.replace(layer, paths=tuple(path for path in layer.paths if path not in layer_paths))
            for layer in table.layers
        ),
        languages=tuple(
            (layer, tuple(path for path in paths if path not in language_paths)) for layer, paths in table.languages
        ),
        homes=tuple(home for home in table.homes if not is_local_home(home)),
        witnesses=tuple(witness for witness in table.witnesses if not is_local_name(witness.name)),
    )
    return global_table, LocalRows(
        {name: tuple(sorted(rows)) for name, rows in names.items()},
        {path: tuple(sorted(rows)) for path, rows in files.items()},
    )


def admit_words(admit: layer_rules.Admit) -> str:
    """Return the words of an admit row, with STATED as the family of `until`."""
    words = ["admit", admit.entry]
    if admit.until:
        words += ["until", STATED]
    if admit.arity >= 0:
        words += ["arity", str(admit.arity)]
    words += [
        word
        for word, is_given in (
            ("concepts", admit.concepts),
            ("parameters", admit.parameters),
            ("plain-result", admit.plain_result),
            ("consteval-only", admit.consteval_only),
        )
        if is_given
    ]
    if admit.unless:
        words += ["unless", admit.unless]
    if admit.in_paths:
        words += ["in", *sorted(admit.in_paths)]
    return " ".join(words)


def table_text(table: layer_rules.RuleTable) -> str:
    """Return the canonical text of the rows of TABLE other than the enforce rows, as a correct rule table.

    The order of the rows, the order of the paths in a row, a reason, a comment
    and the family of an `until` restriction change nothing in the text.  A row
    with `until` gives each use of its entry a finding, so the text holds the
    word `until` of such a row.
    """
    lines = [f"layer {layer.name} {layer.rank} {' '.join(sorted(layer.paths))}" for layer in table.layers]
    lines += [
        f"allow {allow.layer} {allow.header}{f' until {STATED}' if allow.until else ''}" for allow in table.allows
    ]
    lines += [f"door {header} {owner}" for header, owner in table.doors]
    lines += [f"quarantine {path}" for path in table.quarantines]
    lines += [f"language {layer} {' '.join(sorted(paths))}" for layer, paths in table.languages]
    lines += [f"seal {seal.root} {' '.join(sorted(seal.prefixes))}" for seal in table.seals]
    lines += [f"{'heavy' if cost.is_heavy else 'light'} {cost.header}" for cost in table.header_costs]
    lines += [f"cite {cite.predicate} {' '.join(sorted(cite.procedures))}" for cite in table.cites]
    lines += [
        " ".join(("grant", grant.file, grant.alias, grant.enumeration, *sorted(grant.doors))) for grant in table.grants
    ]
    lines += [f"witness <{STATED}.h> private | {witness.name} | {STATED}" for witness in table.witnesses]
    reasoned = [admit_words(admit) for admit in table.admits]
    reasoned += [f"{exempt.kind} {' '.join(sorted(exempt.paths))}" for exempt in table.exempts]
    reasoned += [home_words(home) for home in table.homes]
    reasoned += [
        " ".join(
            (
                "owner",
                owner.rule,
                owner.kind,
                owner.entity,
                *sorted(owner.paths),
                *((f"by={owner.function}",) if owner.function else ()),
            )
        )
        for owner in table.owners
    ]
    reasoned += [f"syscall {name}" for name in table.syscalls]
    reasoned += [f"primitive {function}" for function in table.primitives]
    reasoned += [f"deny {name}" for name in table.denied_syscalls]
    reasoned += [f"size-door {door.function} {door.position}" for door in table.size_doors]
    reasoned += [f"region {place.region_class} {' '.join(sorted(place.paths))}" for place in table.region_places]
    return "".join(f"{line}\n" for line in sorted([*lines, *(f"{words} | {STATED}" for words in reasoned)]))


def enforce_text(table: layer_rules.RuleTable, counted: dict[str, tuple[str, ...]]) -> str:
    """Return the canonical text of the enforce rows of TABLE and of the counted rows, sorted.

    A counted row is `count PATH RULE:KIND...`, with PATH a directory or a file (counted_rows).
    """
    lines = [
        " ".join(("enforce", row.path, row.mode, *((row.scope,) if row.scope != "all" else ())))
        for row in table.enforces
    ]
    lines += [" ".join(("count", path, *words)) for path, words in counted.items()]
    return "".join(f"{line}\n" for line in sorted(lines))


def directory_of(relative: str) -> str:
    """Return the directory of a path relative to the root, with '/' at its end, or "./" for a file at the root.

    It is the key of a ledger row (directory_of of assay.guard.engines.plugin.quarantine).
    """
    parent, slash, _ = relative.rpartition("/")
    return f"{parent}/" if slash else "./"


def counted_rows(root: Path) -> tuple[dict[str, tuple[str, ...]], list[str]]:
    """Return the words RULE:KIND of the count rows above zero of each directory, and the path of each ledger.

    The ledgers are those of the counted rules under ROOT, in the order of
    their rule rows.  A count row is `PATH | KIND | COUNT | ENTITY | REASON`,
    with one word before its cells, so the rows `format`, `rule` and `reason`
    are no count rows.  Complexity: linear in the rows of the ledgers.

    Raises:
        rows_grammar.RowsError: When a ledger does not obey the rows grammar, or a count is no number
        plugin_kinds.KindsError: When kinds.def does not obey its grammar
    """
    kinds: dict[str, set[str]] = {}
    ledgers: list[str] = []
    for rule in plugin_kinds.tree_table().counted_line_rules():
        path = root / LEDGERS / f"{rule}.txt"
        if not path.is_file():
            continue
        ledgers.append(path.as_posix())
        for row in rows_grammar.read(path):
            if len(row.words) != 1 or len(row.cells) < 2:
                continue
            if rows_grammar.number(row.cells[1], 2**32 - 1, row, "the count of a row") > 0:
                kinds.setdefault(row.words[0], set()).add(f"{rule}:{row.cells[0]}")
    return {directory: tuple(sorted(words)) for directory, words in kinds.items()}, ledgers


def read_rows(root: Path, rules: Path) -> Rows:
    """Read the rule table RULES and the ledgers under ROOT.

    Raises:
        layer_rules.TableError: When the table does not obey its format
        rows_grammar.RowsError: When a ledger of a counted rule does not obey its format
        plugin_kinds.KindsError: When kinds.def does not obey its grammar
    """
    table = layer_rules.load(rules)
    counted, ledgers = counted_rows(root)
    global_table, local = split_table(table)
    return Rows(table, table_text(global_table), local, enforce_text(table, counted), counted, tuple(ledgers))


def source_tree(root: Path, table: layer_rules.RuleTable, build: Path | None) -> SourceTree:
    """Return the state of each source file that a layer row or a quarantine row holds.

    The walk reads each directory of a row one time.  It skips the build
    directory and each directory that a symbolic link names.
    Complexity: O(files under the rows).
    """
    files: dict[str, FileState] = {}
    directories: set[str] = set()
    start = f"{root.as_posix()}/"
    skipped = build.as_posix() if build is not None else ""

    def add(path: str, status: os.stat_result) -> None:
        files[path[len(start) :]] = FileState(status.st_size, status.st_mtime_ns, status.st_ctime_ns)

    paths = {path for layer in table.layers for path in layer.paths} | set(table.quarantines)
    waiting: list[str] = []
    for path in sorted(paths):
        target = f"{start}{path}"
        if path.endswith("/") and os.path.isdir(target):
            waiting.append(target[:-1])
        elif not path.endswith("/") and os.path.isfile(target):
            add(target, os.stat(target))
    while waiting:
        directory = waiting.pop()
        if directory in directories or directory == skipped:
            continue
        directories.add(directory)
        with os.scandir(directory) as entries:
            for entry in entries:
                if entry.is_dir(follow_symlinks=False):
                    waiting.append(entry.path)
                elif entry.name.endswith(SOURCE_SUFFIXES) and entry.is_file():
                    add(entry.path, entry.stat())
    return SourceTree(files, tuple(sorted(directories)))


def mode_text(rows: Rows, relative: str) -> str | None:
    """Return the mode stamp of the file RELATIVE, or None for a file with no mode stamp (modes/PATH).

    Complexity: O(rows).
    """
    if rows.table.class_of(relative)[0] not in MODE_CLASSES:
        return None
    mode = rows.table.mode_of(relative)
    words = [mode, rows.table.include_mode_of(relative)]
    if mode == "error":
        words += rows.counted.get(directory_of(relative), ())
        words += rows.counted.get(relative, ())
    return f"{' '.join(words)}\n"


def fact_text(rows: Rows, relative: str, data: bytes) -> str | None:
    """Return the fact file of the file RELATIVE with the text DATA, or None when a line splice divides a name.

    Complexity: linear in the bytes of the file.
    """
    if b"\\" in data and SPLICED_NAME_PATTERN.search(data) is not None:
        return None
    spelled = rows.local.names.keys() & set(NAME_PATTERN.findall(data))
    lines = {line for name in spelled for line in rows.local.names[name]}
    lines.update(rows.local.files.get(relative, ()))
    digest = hashlib.md5(data, usedforsecurity=False).hexdigest()
    return "".join(f"{line}\n" for line in (f"source {digest}", *sorted(lines)))


def write_if_changed(path: Path, text: str) -> bool:
    """Write TEXT to PATH when the file does not hold it yet, and return True when it wrote."""
    try:
        if path.read_text(encoding="utf-8") == text:
            return False
    except FileNotFoundError, NotADirectoryError:
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f"{path.name}.tmp.{os.getpid()}")
    temporary.write_text(text, encoding="utf-8")
    os.replace(temporary, path)
    return True


def remove_stale(directory_root: Path, kept: set[str]) -> int:
    """Remove each file under DIRECTORY_ROOT that is not in KEPT, and each directory that it empties.

    Returns:
        The number of files removed
    """
    removed = 0
    if not directory_root.is_dir():
        return removed
    for directory, _, files in os.walk(directory_root, topdown=False):
        current = Path(directory)
        for name in files:
            stamp = current / name
            if stamp.relative_to(directory_root).as_posix() not in kept:
                stamp.unlink()
                removed += 1
        if current != directory_root and not any(current.iterdir()):
            current.rmdir()
    return removed


def read_state(path: Path, key: str) -> dict[str, FileState] | None:
    """Return the state of the source files of the last run with the rows of KEY, or None when it had other rows."""
    try:
        state = json.loads(path.read_text(encoding="utf-8"))
        if state["key"] != key:
            return None
        return {relative: FileState(*fields) for relative, fields in state["files"].items()}
    except OSError, ValueError, KeyError, TypeError:
        return None


@dataclasses.dataclass(frozen=True, slots=True)
class Written:
    """The result of a run: the files written, the files removed, and the source tree that it read."""

    written: int
    removed: int
    tree: SourceTree


def fact_texts(root: Path, rows: Rows, files: list[str]) -> dict[str, str | None]:
    """Return the fact file of each of FILES, or None for a file with none.  A file that went after the walk has none."""
    texts: dict[str, str | None] = {}
    for relative in files:
        try:
            texts[relative] = fact_text(rows, relative, (root / relative).read_bytes())
        except FileNotFoundError:
            texts[relative] = None
    return texts


def mode_texts(rows: Rows, files: list[str]) -> dict[str, str | None]:
    """Return the mode stamp of each of FILES, or None for a file with none.

    The files of one directory that no row names have one stamp.  Complexity: O(rows) for each directory and for each
    file that a row names, and linear in the files.
    """
    table = rows.table
    named = {path for layer in table.layers for path in layer.paths} | set(table.quarantines) | rows.counted.keys()
    named |= {path for exempt in table.exempts for path in exempt.paths} | {row.path for row in table.enforces}
    of_directory: dict[str, str | None] = {}
    texts: dict[str, str | None] = {}
    for relative in files:
        directory = directory_of(relative)
        if relative in named:
            texts[relative] = mode_text(rows, relative)
        else:
            if directory not in of_directory:
                of_directory[directory] = mode_text(rows, relative)
            texts[relative] = of_directory[directory]
    return texts


def write_stamps(root: Path, rules: Path, out: Path, build: Path | None, is_refresh: bool = False) -> Written:
    """Write each file of the stamps of the rule table RULES under OUT, or only those of the changed source files.

    A run with the rows of the last run reads only the files that changed
    since then.  With is_refresh, a run with other rows writes nothing (the
    refresh).  Complexity: linear in the source files, and in the bytes of the
    files that the run reads.

    Raises:
        layer_rules.TableError: When the table does not obey its format
        rows_grammar.RowsError: When a ledger of a counted rule does not obey its format
        plugin_kinds.KindsError: When kinds.def does not obey its grammar
    """
    settled_ns = time.time_ns() - SETTLE_NS
    rows = read_rows(root, rules)
    key = rows.key()
    tree = source_tree(root, rows.table, build)
    earlier = read_state(out / STATE_FILE, key)
    if is_refresh and earlier is None:
        return Written(0, 0, tree)
    written = 0
    if not is_refresh:
        written += write_if_changed(out / TABLE_FILE, rows.global_text)
        written += write_if_changed(out / LOCAL_FILE, rows.local.text())
        written += write_if_changed(out / ENFORCE_FILE, rows.enforce_text)
        written += write_if_changed(out / COUNTED_FILE, "".join(f"{ledger}\n" for ledger in rows.ledgers))
    known = earlier or {}
    changed = [relative for relative, state in sorted(tree.files.items()) if known.get(relative) != state]
    gone = known.keys() - tree.files.keys()
    removed = 0
    for name, texts in (
        (FACTS_DIRECTORY, fact_texts(root, rows, changed)),
        (MODES_DIRECTORY, mode_texts(rows, changed)),
    ):
        held = {relative: text for relative, text in texts.items() if text is not None}
        written += sum(write_if_changed(out / name / relative, text) for relative, text in held.items())
        if earlier is None:
            removed += remove_stale(out / name, set(held))
        else:
            removed += sum(remove_one(out / name, relative) for relative in sorted(gone | (texts.keys() - held.keys())))
    kept = {
        relative: state if max(state.modified_ns, state.changed_ns) < settled_ns else UNSETTLED
        for relative, state in sorted(tree.files.items())
    }
    write_if_changed(out / STATE_FILE, json.dumps({"key": key, "files": kept}, separators=(",", ":")) + "\n")
    return Written(written, removed, tree)


def remove_one(directory_root: Path, relative: str) -> int:
    """Remove the file RELATIVE under DIRECTORY_ROOT and each directory that it empties, and return the files removed."""
    target = directory_root / relative
    try:
        target.unlink()
    except FileNotFoundError, NotADirectoryError:
        return 0
    for directory in target.parents:
        if directory == directory_root or any(directory.iterdir()):
            break
        directory.rmdir()
    return 1


def depfile_text(stamp: Path, root: Path, tree: SourceTree) -> str:
    """Return a dependency file for Ninja: STAMP depends on each source file and on each directory of TREE."""

    def escape(path: str) -> str:
        return path.replace("\\", "\\\\").replace("$", "$$").replace(" ", "\\ ").replace("#", "\\#")

    names = [*tree.directories, *(f"{root.as_posix()}/{relative}" for relative in sorted(tree.files))]
    return " \\\n ".join((f"{escape(stamp.as_posix())}:", *map(escape, names))) + "\n"


# The rows of each kind of ROW_KINDS of assay.core.ruletable, for the self-test.  Each word of a row that the plugin
# reads differs between two rows of its kind.  The rows come after the row of the layer low, and each one alone makes a
# correct table.
KIND_SAMPLES = {
    "layer": ("layer high 1 include/high/", "layer top 1 include/high/", "layer high 2 include/high/",
              "layer high 1 include/top/", "layer high 1 include/high/ include/low/A.h",
              "layer high 1 include/high/ include/low/B.h"),
    "allow": ("allow low <cstdint>", "allow low <cstddef>", "allow low <cstdint> until Scalar"),
    "door": ("door <unistd.h> src/a.cpp", "door <fcntl.h> src/a.cpp", "door <unistd.h> src/b.cpp"),
    "admit": ("admit std::move | r", "admit std::forward | r", "admit std::move arity 1 | r",
              "admit std::move plain-result | r", "admit std::move in include/low/ | r"),
    "quarantine": ("quarantine app/", "quarantine lib/"),
    "host": ("host app/ | r", "host lib/ | r"),
    "kernel": ("kernel app/ | r", "kernel lib/ | r"),
    "enforce": ("enforce app/ report", "enforce app/ error", "enforce lib/ report", "enforce app/ report include"),
    "language": ("language low include/low/A.h", "language low include/low/B.h",
                 "language low include/low/core/ include/low/A.h", "language low include/low/core/ include/low/B.h"),
    "seal": ("seal include/low/A.h include/ledger/", "seal include/low/B.h include/ledger/",
             "seal include/low/A.h include/book/"),
    "heavy": ("heavy <vector> | 1 s", "heavy <map> | 1 s"),
    "light": ("light <vector> | 1 s", "light <map> | 1 s"),
    "cite": ("cite low::Positive positive", "cite low::Negative positive", "cite low::Positive above_zero"),
    "grant": ("grant include/low/A.h low::calls low::Id", "grant include/low/B.h low::calls low::Id",
              "grant include/low/A.h low::other low::Id", "grant include/low/A.h low::calls low::Number",
              "grant include/low/A.h low::calls low::Id include/low/B.h"),
    "home": ("home owner low::A include/low/A.h | r", "home trait low::A include/low/A.h | r",
             "home owner low::B include/low/A.h | r", "home owner low::A include/low/B.h | r",
             "home owner fixy::A include/low/A.h | r", "home trait fixy::A include/low/A.h | r",
             "home owner fixy::B include/low/A.h | r", "home owner fixy::A include/low/B.h | r"),
    "witness": ("witness <low/A.h> private | low::A | low::A{}", "witness <low/A.h> private | low::B | low::B{}",
                "witness <low/A.h> private | fixy::A | fixy::A{}", "witness <low/A.h> private | fixy::B | fixy::B{}"),
    "owner": ("owner owners door-use low::a include/low/ | r", "owner owners testing-use low::a include/low/ | r",
              "owner owners door-use low::b include/low/ | r", "owner owners door-use low::a include/ | r",
              "owner owners door-use low::a include/low/ by=low::c | r"),
    "syscall": ("syscall futex | r", "syscall poll | r"),
    "primitive": ("primitive low::raw_syscall | r", "primitive low::raw_call | r"),
    "deny": ("deny brk | r", "deny fork | r"),
    "size-door": ("size-door low::check 0 | r", "size-door low::take 0 | r", "size-door low::check 1 | r"),
    "region": ("region ABI: app/ | r", "region PROBE: app/ | r", "region ABI: lib/ | r"),
}


def texts_of(table: layer_rules.RuleTable) -> tuple[str, str, str]:
    """Return the texts of table.txt, local.txt and enforce.txt of TABLE, with no counted row."""
    global_table, local = split_table(table)
    return table_text(global_table), local.text(), enforce_text(table, {})


def silent_kinds() -> list[str]:
    """Return each kind of row whose change can leave the inputs of a compile as they are.

    Such a kind has no sample, or two of its samples, or a sample and a table with no row of the kind, give the same
    texts of table.txt, local.txt and enforce.txt.
    """
    layer = "layer low 0 include/low/\n"
    silent: list[str] = []
    for kind in layer_rules.ROW_KINDS:
        rows = KIND_SAMPLES.get(kind, ())
        tables = [layer_rules.parse(layer + row) for row in ("", *(f"{sample}\n" for sample in rows))]
        if len(rows) < 2 or len({texts_of(table) for table in tables}) != len(tables):
            silent.append(kind)
    return silent


def changed_tables() -> list[str]:
    """Return each sample whose table.txt is no correct rule table, or gives a different text when it is read again."""
    layer = "layer low 0 include/low/\n"
    changed: list[str] = []
    for sample in (sample for rows in KIND_SAMPLES.values() for sample in rows):
        text = texts_of(layer_rules.parse(f"{layer}{sample}\n"))[0]
        try:
            is_same = table_text(layer_rules.parse(text)) == text
        except layer_rules.TableError:
            is_same = False
        if not is_same:
            changed.append(sample)
    return changed


def test_local_rows(expect: Expect) -> None:
    """Run the command on a planted tree with local rows, and judge the fact files and the refresh."""
    base_table = ("layer low 0 include/low/\nlayer mid 1 include/mid/ include/low/Door.h\nlayer top 2 include/low/Top.h\n"
                  "quarantine app/\nlanguage low include/low/core/ include/low/Low.h\n"
                  "home owner fixy::Box include/low/Low.h | r\nhome combine fixy::combine_ids include/low/Low.h | r\n"
                  "home trait host include/low/Low.h | r\nhome trait std::hash include/low/Low.h | r\n"
                  "witness <low/Low.h> private | fixy::Seal<int>::Key | fixy::Seal<int>::Key{}\n")
    files = {"include/low/Low.h": "class Box;\n", "include/low/Door.h": "// a comment about Key\n",
             "include/low/Top.h": "\n", "app/main.cpp": "int Boxes;\n", "app/pair.cpp": "Box Key;\n",
             "app/spliced.cpp": "Bo\\\nx value;\n", "app/data.txt": "Box\n"}
    with tempfile.TemporaryDirectory(prefix="quarantine-local-") as scratch:
        root = Path(scratch) / "root"
        out = root / "build" / "quarantine"
        rules = Path(scratch) / "rules.txt"

        def plant(relative: str, text: str) -> None:
            """Write a source file with times before the settle period."""
            path = root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")

        def run(table: str, is_refresh: bool = False) -> Written:
            rules.write_text(table, encoding="utf-8")
            return write_stamps(root, rules, out, (root / "build").resolve(), is_refresh)

        def facts() -> dict[str, list[str]]:
            """Return the lines of each fact file."""
            held = out / FACTS_DIRECTORY
            return {path.relative_to(held).as_posix(): path.read_text(encoding="utf-8").splitlines()
                    for path in held.rglob("*") if path.is_file()}

        def changed_facts(before: dict[str, list[str]]) -> set[str]:
            after = facts()
            return {path for path in before.keys() | after.keys() if before.get(path) != after.get(path)}

        for relative, text in files.items():
            plant(relative, text)
        run(base_table)
        first = facts()
        box, key = "home owner fixy::Box include/low/Low.h", "witness fixy::Seal::Key"
        expect("a file gets each local row whose last name it spells as a full name, also in a comment",
               first["app/pair.cpp"][1:] == [box, key] and first["app/main.cpp"][1:] == []
               and key in first["include/low/Door.h"] and box in first["include/low/Low.h"])
        expect("a fact file starts with the MD5 hash of its file",
               first["app/main.cpp"][0] == f"source {hashlib.md5(b'int Boxes;' + os.linesep.encode()).hexdigest()}")
        expect("a file with a spliced name and a file with no source suffix get no fact file",
               not {"app/spliced.cpp", "app/data.txt"} & first.keys())
        expect("a file gets its own path of a layer row and of a language row",
               "layer mid include/low/Door.h" in first["include/low/Door.h"]
               and "language low include/low/Low.h" in first["include/low/Low.h"])
        global_text = (out / TABLE_FILE).read_text(encoding="utf-8")
        local_text = (out / LOCAL_FILE).read_text(encoding="utf-8")
        expect("a home row of the class combine, of one name and of a namespace outside the tree is global",
               all(f"home {words} include/low/Low.h | {STATED}\n" in global_text
                   for words in ("combine fixy::combine_ids", "trait host", "trait std::hash")))
        expect("a layer row with no directory keeps its first file", "layer top 2 include/low/Top.h\n" in global_text)
        expect("local.txt holds each local row, and table.txt holds none",
               local_text.splitlines() == sorted({line for lines in first.values() for line in lines[1:]})
               and not any(line in global_text for line in (box, key, "include/low/Door.h")))

        run(base_table.replace("home owner fixy::Box include/low/Low.h", "home owner fixy::Box app/"))
        expect("a changed home row changes the fact files of the files that spell its name, and not table.txt",
               changed_facts(first) == {"include/low/Low.h", "app/pair.cpp"}
               and (out / TABLE_FILE).read_text(encoding="utf-8") == global_text)
        run(base_table.replace("include/mid/ include/low/Door.h", "include/mid/"))
        expect("a changed file path of a layer row changes the fact file of that file only, and not table.txt",
               changed_facts(first) == {"include/low/Door.h"}
               and (out / TABLE_FILE).read_text(encoding="utf-8") == global_text)

        run(base_table)
        plant("app/main.cpp", "Box value;\n")
        plant("app/new.cpp", "int Key;\n")
        (root / "app" / "pair.cpp").unlink()
        result = run(base_table, is_refresh=True)
        after = facts()
        expect("a refresh writes the stamps of a changed file and of a new file, and removes those of a file that went",
               changed_facts(first) == {"app/main.cpp", "app/new.cpp", "app/pair.cpp"}
               and after["app/main.cpp"][1:] == [box] and after["app/new.cpp"][1:] == [key]
               and (out / MODES_DIRECTORY / "app" / "new.cpp").is_file()
               and not (out / MODES_DIRECTORY / "app" / "pair.cpp").exists()
               and (result.written, result.removed) == (3, 2))
        run(base_table.replace("fixy::Box", "fixy::Crate"), is_refresh=True)
        expect("a refresh with other rows writes nothing", facts() == after)

        plant("app/new.cpp", "Bo\\\nx value;\n")
        run(base_table, is_refresh=True)
        expect("a refresh removes the fact file of a file that gets a spliced name", "app/new.cpp" not in facts())
        old = time.time_ns() - 2 * SETTLE_NS
        state = {"a.cpp": FileState(1, old, old)}
        (out / STATE_FILE).write_text(json.dumps({"key": "k", "files": state}), encoding="utf-8")
        expect("the state of the files stays with its rows only",
               read_state(out / STATE_FILE, "k") == state and read_state(out / STATE_FILE, "other") is None)

        text = depfile_text(out / "x y.stamp", root, source_tree(root, layer_rules.load(rules), None))
        expect("the dependency file names each source file and each directory, and escapes a space",
               "x\\ y.stamp:" in text and f" {root}/app/main.cpp" in text and f" {root}/include/low \\\n" in text)


class Expect:
    """The judge of the self-test: it prints each expectation and keeps the names of those that fail."""

    def __init__(self) -> None:
        """Make a judge with no failure."""
        self.failures: list[str] = []

    def __call__(self, name: str, holds: bool) -> None:
        """Print the expectation NAME, and keep it when it does not hold."""
        print(f"  {'ok  ' if holds else 'FAIL'} {name}")
        if not holds:
            self.failures.append(name)


def self_test() -> int:
    """Run the script on planted trees and tables, and judge each output."""
    expect = Expect()
    silent = silent_kinds()
    expect(f"a change of a row of each kind changes table.txt, local.txt or enforce.txt: {silent}", not silent)
    expect("each kind of the samples is a kind of the rule table", set(KIND_SAMPLES) <= set(layer_rules.ROW_KINDS))
    changed_samples = changed_tables()
    expect(f"table.txt is a correct rule table with the same rows: {changed_samples}", not changed_samples)
    test_local_rows(expect)

    base_table = ("# a comment\nlayer low 0 include/low/\nallow low <cstdint>\nquarantine app/\n"
                  "admit std::move arity 1 | a cast\nadmit <limits> until Scalar | limits\n"
                  "enforce app/ report\n")
    with tempfile.TemporaryDirectory(prefix="quarantine-stamps-") as scratch:
        root = Path(scratch) / "root"
        out = root / "build" / "quarantine"
        for relative in ("include/low/Low.h", "app/main.cpp", "app/util.h", "app/notes.txt", "build/gen.h",
                         "other/free.cpp"):
            (root / relative).parent.mkdir(parents=True, exist_ok=True)
            (root / relative).write_text("// planted\n", encoding="utf-8")
        rules = Path(scratch) / "rules.txt"

        def run(table_text: str) -> tuple[int, int]:
            rules.write_text(table_text, encoding="utf-8")
            result = write_stamps(root, rules, out, (root / "build").resolve())
            return result.written, result.removed

        def stamps() -> dict[str, tuple[str, int]]:
            modes_root = out / MODES_DIRECTORY
            return {path.relative_to(modes_root).as_posix(): (path.read_text(encoding="utf-8"), path.stat().st_mtime_ns)
                    for path in modes_root.rglob("*") if path.is_file()}

        written, _ = run(base_table)
        first = stamps()
        facts = (out / TABLE_FILE).read_text(encoding="utf-8")
        expect("the first run writes the four files of the rows, and two stamps for each held source file",
               written == 10 and set(first) == {"include/low/Low.h", "app/main.cpp", "app/util.h"})
        expect("a file with no source suffix, a file of the build directory and a file of no row get no stamp",
               not {"app/notes.txt", "build/gen.h", "other/free.cpp"} & set(first))
        expect("table.txt holds no reason, no comment and no `until` family",
               "a cast" not in facts and "comment" not in facts and "Scalar" not in facts
               and f"admit std::move arity 1 | {STATED}\n" in facts)

        reordered = ("layer low 0 include/low/\nquarantine app/\nadmit <limits> until Report | other words\n"
                     "admit std::move arity 1 | a different reason\nallow low <cstdint>\nenforce app/ report\n"
                     "# a new comment\n")
        written, removed = run(reordered)
        expect("a new order, a new reason, a new comment and a new `until` family write nothing",
               written == 0 and removed == 0 and stamps() == first)

        written, _ = run(reordered + "enforce app/sub/ report\n")
        expect("a report row under a report directory changes no mode stamp, and only enforce.txt",
               written == 1 and stamps() == first)

        written, _ = run(reordered + "enforce app/util.h error\n")
        changed = {path for path, value in stamps().items() if first.get(path) != value}
        expect("an error row for one file changes the mode stamp of that file only, and enforce.txt",
               written == 2 and changed == {"app/util.h"} and stamps()["app/util.h"][0] == "error error\n")

        written, _ = run(reordered + "enforce app/ error include\n")
        changed = {path for path, value in stamps().items() if first.get(path) != value}
        expect("an error row of the include scope changes the include mode of each file under its path only",
               written == len(changed) + 1 and changed == {"app/main.cpp", "app/util.h"}
               and stamps()["app/main.cpp"][0] == "report error\n"
               and "enforce app/ error include\n" in (out / ENFORCE_FILE).read_text(encoding="utf-8"))

        run(reordered.replace("allow low <cstdint>", "allow low <cstdint> until Scalar"))
        expect("an allow row with `until` is a fact, and its family is not",
               f"allow low <cstdint> until {STATED}\n" in (out / TABLE_FILE).read_text(encoding="utf-8")
               and "Scalar" not in (out / TABLE_FILE).read_text(encoding="utf-8"))
        run(reordered + "host app/util.h | a planted host tool\n")
        expect("a host row is a fact, and a file of a host row gets no mode stamp",
               f"host app/util.h | {STATED}\n" in (out / TABLE_FILE).read_text(encoding="utf-8")
               and "app/util.h" not in stamps() and "app/main.cpp" in stamps())
        run(reordered)

        written, _ = run(reordered.replace("arity 1", "arity 2"))
        expect("a changed restriction changes table.txt",
               (out / TABLE_FILE).read_text(encoding="utf-8") != facts)

        run(reordered + "language low include/low/Low.h\n")
        expect("a language row with no directory is a global row",
               "language low include/low/Low.h\n" in (out / TABLE_FILE).read_text(encoding="utf-8"))

        ledger = root / LEDGERS / "must-consume.txt"
        ledger.parent.mkdir(parents=True, exist_ok=True)
        ledger.write_text("format 1\nrule must-consume\nreason app/ | planted\napp/ | unconsumed | 2 | - | -\n"
                          "app/ | double-consume | 0 | - | -\ninclude/low/ | unconsumed | 1 | - | -\n",
                          encoding="utf-8")
        uncounted = root / LEDGERS / "owners.txt"
        uncounted.write_text("format 1\nrule owners\nreason app/ | planted\napp/ | door-use | 2 | - | -\n",
                             encoding="utf-8")
        app_error = reordered.replace("enforce app/ report", "enforce app/ error")
        run(app_error)
        counted = stamps()
        expect("a file of the mode error gets each counted kind above zero of its directory, and a report file none",
               counted["app/main.cpp"][0] == "error error must-consume:unconsumed\n"
               and counted["include/low/Low.h"][0] == "report report\n")
        expect("enforce.txt gives the counted kinds above zero of each path",
               "count app/ must-consume:unconsumed\ncount include/low/ must-consume:unconsumed\n"
               in (out / ENFORCE_FILE).read_text(encoding="utf-8"))
        expect("counted.txt names the ledger of a counted rule of kinds.def, and not the ledger of a rule with no "
               "counted lines", (out / COUNTED_FILE).read_text(encoding="utf-8") == f"{ledger.as_posix()}\n")
        uncounted.unlink()
        ledger.write_text("format 1\nrule must-consume\nreason app/ | planted\napp/ | unconsumed | 0 | - | -\n"
                          "include/low/ | unconsumed | 2 | - | -\n", encoding="utf-8")
        run(app_error)
        changed = {path for path, value in stamps().items() if counted.get(path) != value}
        expect("a count row that falls to zero changes the stamps of its directory only, and a report file keeps its",
               changed == {"app/main.cpp", "app/util.h"} and stamps()["app/main.cpp"][0] == "error error\n")
        ledger.write_text("format 1\nrule must-consume\napp/ | unconsumed | many | - | -\n", encoding="utf-8")
        try:
            run(reordered)
            refused_count = False
        except rows_grammar.RowsError:
            refused_count = True
        expect("a ledger row whose count is no number is refused", refused_count)
        ledger.unlink()
        run(reordered)

        (root / "app" / "util.h").unlink()
        _, removed = run(base_table)
        expect("the two stamps of a file that does not exist any more go",
               removed == 2 and "app/util.h" not in stamps())

        try:
            run("bogus row\n")
            refused = False
        except layer_rules.TableError:
            refused = True
        expect("a table that does not obey its format is refused", refused)
    if expect.failures:
        print(f"quarantine_stamps: {len(expect.failures)} expectation(s) failed", file=sys.stderr)
        return 1
    print("quarantine_stamps: every expectation holds.")
    return 0


def main(argv: list[str]) -> int:
    """Parse the arguments and write the stamps, or run the self-test.

    Args:
        argv: The words after `loop stamps`

    Returns:
        0 on success, 1 when the table does not obey its format or a file cannot be written
    """
    parser = argparse.ArgumentParser(prog="loop stamps", description=__doc__.split("\n", 1)[0])
    parser.add_argument("--root", type=Path, help="the source root")
    parser.add_argument("--rules", type=Path, help="the rule table")
    parser.add_argument("--out", type=Path, help="the directory of the stamps")
    parser.add_argument("--build", type=Path, help="the build directory, whose files the walk skips")
    parser.add_argument("--refresh", action="store_true", help="write only the stamps of the changed source files")
    parser.add_argument("--depfile", type=Path, help="write the files that the run read to this file, for Ninja")
    parser.add_argument("--stamp", type=Path, help="the output that --depfile names, which the run writes at its end")
    parser.add_argument("--self-test", action="store_true", help="run the self-test")
    args = parser.parse_args(argv)
    if args.self_test:
        return self_test()
    if args.root is None or args.rules is None or args.out is None:
        parser.error("give --root, --rules and --out, or --self-test")
    if (args.depfile is None) != (args.stamp is None):
        parser.error("give --depfile and --stamp together")
    root = args.root.resolve()
    build = args.build.resolve() if args.build is not None else None
    try:
        result = write_stamps(root, args.rules, args.out, build, args.refresh)
        if args.depfile is not None:
            args.depfile.write_text(depfile_text(args.stamp, root, result.tree), encoding="utf-8")
            args.stamp.write_text("", encoding="utf-8")
    except (layer_rules.TableError, rows_grammar.RowsError, plugin_kinds.KindsError) as failure:
        print(f"quarantine_stamps: {failure}", file=sys.stderr)
        return 1
    except OSError as failure:
        print(f"quarantine_stamps: cannot write the stamps under {args.out}: {failure}", file=sys.stderr)
        return 1
    return 0
