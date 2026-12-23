"""stamps — write the inputs of the quarantine plugin that the build system tracks.

utils/tools/quarantine/Quarantine.cmake runs `loop stamps` at configure time.
It reads the rule table through utils/assay/core/ruletable.py and writes these
files under the directory OUT:

    facts.txt     The rows that decide a finding: each layer, allow, door,
                  admit, quarantine, host, kernel, language, seal, heavy and
                  light row, with
                  the restrictions of each admit row and with no reason, no
                  measure, no comment and no `until` family.  A new measure of
                  the header costs that moves no header between heavy and
                  light then compiles nothing.  A witness row gives only the
                  name of its class.  A new expression then compiles nothing.
                  An owner row gives its rule, kind, entity, paths and
                  function, and a syscall row gives each of its names.  A
                  size-door row gives its function and its position.  A
                  primitive row gives its function, a deny row gives each of
                  its names, and a region row gives its class and its paths.
                  The plugin reads each kind of row, and each kind changes
                  this text or the text of enforce.txt (KIND_SAMPLES).
                  The lines are sorted.  The stamp of each compile command
                  holds the hash of this file, so a change of a fact compiles
                  each unit again, and a change of a reason compiles nothing.
    enforce.txt   The enforce rows, sorted.  ccache hashes this file
                  (extra_files_to_hash), so a cache hit never gives the object
                  of a compile under different enforce modes.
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
                  dependencies of the unit.  So a change
                  of the mode of a file, or of the count rows of its
                  directory, compiles again only the units with a finding in
                  that file.  For a file with no mode stamp, such as
                  a file that the tree got after the last configure, the plugin
                  names enforce.txt.
    counted.txt   The path of the ledger of each counted rule that the tree
                  holds, one for each line.  Quarantine.cmake makes the
                  configure depend on each one, so a change of a ledger
                  writes the stamps again.

A counted rule is a rule row of utils/tools/quarantine/kinds.def with the
lines counted, which assay.core.kinds reads, as plugin.h does.

The command writes a file only when its content changes, so a configure run
with no change of a fact or a mode makes no unit dirty.  It removes the mode
stamp of a file that no row holds any more, or that does not exist any more.

Usage:
    loop stamps --root ROOT --rules TABLE --out DIR [--build BUILD]
    guard selftest loop.stamps

Exit 0 on success, 1 when the table does not obey its format or a file cannot
be written.
"""

from __future__ import annotations

import argparse
import os
import sys
import tempfile
from pathlib import Path

from assay.core import kinds as plugin_kinds
from assay.core import rows as rows_grammar
from assay.core import ruletable as layer_rules

COUNTED_FILE = "counted.txt"
LEDGERS = Path("utils") / "ledgers"

# The suffixes of a file that a C++ unit can read.  A finding in a file with a
# different suffix gets enforce.txt as its dependency.
SOURCE_SUFFIXES = frozenset((".c", ".cc", ".cpp", ".cxx", ".def", ".h", ".hh", ".hpp", ".hxx", ".inc", ".inl",
                             ".ipp", ".tcc"))
MODES_DIRECTORY = "modes"
# The classes of a file with a mode stamp.  The quarantine rule does not apply to a file of a host row or of a kernel
# row, and that file has no mode stamp.
MODE_CLASSES = frozenset(("base", "quarantined"))


def facts_text(table: layer_rules.RuleTable) -> str:
    """Return the canonical text of the rows of TABLE that decide a finding.

    The order of the rows, the order of the paths in a row, a reason, a comment
    and the family of an `until` restriction change nothing in the text.  A row
    with `until` gives each use of its entry a finding, so the text holds the
    word `until` of such a row.
    """
    lines = [f"layer {layer.name} {layer.rank} {' '.join(sorted(layer.paths))}" for layer in table.layers]
    lines += [f"allow {allow.layer} {allow.header}{' until' if allow.until else ''}" for allow in table.allows]
    lines += [f"door {header} {owner}" for header, owner in table.doors]
    for admit in table.admits:
        words = [admit.entry]
        if admit.until:
            words.append("until")
        if admit.arity >= 0:
            words.append(f"arity {admit.arity}")
        if admit.concepts:
            words.append("concepts")
        if admit.parameters:
            words.append("parameters")
        if admit.plain_result:
            words.append("plain-result")
        if admit.consteval_only:
            words.append("consteval-only")
        if admit.unless:
            words.append(f"unless {admit.unless}")
        if admit.in_paths:
            words.append(f"in {' '.join(sorted(admit.in_paths))}")
        lines.append(f"admit {' '.join(words)}")
    lines += [f"quarantine {path}" for path in table.quarantines]
    lines += [f"{exempt.kind} {' '.join(sorted(exempt.paths))}" for exempt in table.exempts]
    lines += [f"language {layer} {' '.join(sorted(paths))}" for layer, paths in table.languages]
    lines += [f"seal {seal.root} {' '.join(sorted(seal.prefixes))}" for seal in table.seals]
    lines += [f"{'heavy' if cost.is_heavy else 'light'} {cost.header}" for cost in table.header_costs]
    lines += [f"cite {cite.predicate} {' '.join(sorted(cite.procedures))}" for cite in table.cites]
    lines += [
        f"grant {grant.file} {grant.alias} {grant.enumeration} {' '.join(sorted(grant.doors))}".rstrip()
        for grant in table.grants
    ]
    lines += [
        f"home {home.home_class} {home.entity} "
        f"{' '.join(sorted(home.paths))}".rstrip()
        for home in table.homes
    ]
    lines += [f"witness {witness.name}" for witness in table.witnesses]
    lines += [
        f"owner {owner.rule} {owner.kind} {owner.entity} {' '.join(sorted(owner.paths))} by={owner.function}"
        for owner in table.owners
    ]
    lines += [f"syscall {name}" for name in table.syscalls]
    lines += [f"primitive {function}" for function in table.primitives]
    lines += [f"deny {name}" for name in table.denied_syscalls]
    lines += [f"size-door {door.function} {door.position}" for door in table.size_doors]
    lines += [f"region {place.region_class} {' '.join(sorted(place.paths))}" for place in table.region_places]
    return "".join(f"{line}\n" for line in sorted(lines))


def enforce_text(table: layer_rules.RuleTable) -> str:
    """Return the canonical text of the enforce rows of TABLE, with the scope of each row."""
    rows = sorted((row.path, row.mode, row.scope) for row in table.enforces)
    return "".join(f"enforce {path} {mode} {scope}\n" for path, mode, scope in rows)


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


def source_files(
    root: Path, table: layer_rules.RuleTable, build: Path | None, counted: dict[str, tuple[str, ...]]
) -> dict[str, str]:
    """Return the enforce mode of each source file that a layer row or a quarantine row holds.

    The walk reads each directory of a row one time.  It skips the build
    directory and each directory that a symbolic link names.  A file of the
    mode error also gets the counted kinds of its directory, and then those of
    the file itself, from COUNTED.
    Complexity: O(files under the rows) times O(rows) for the class and the
    mode.

    Returns:
        A map from the path relative to ROOT to the two modes of the file, each "error" or "report", and then the
        counted kinds RULE:KIND of a file of the mode error.  The first mode is the mode of each kind, and the second is
        the mode of the include kinds
    """
    paths = sorted({path for layer in table.layers for path in layer.paths} | set(table.quarantines))
    candidates: set[str] = set()
    for path in paths:
        target = root / path
        if not path.endswith("/"):
            if target.is_file():
                candidates.add(path)
            continue
        for directory, subdirectories, files in os.walk(target):
            current = Path(directory)
            if build is not None:
                subdirectories[:] = [name for name in subdirectories if (current / name).resolve() != build]
            for name in files:
                if os.path.splitext(name)[1] in SOURCE_SUFFIXES:
                    candidates.add((current / name).relative_to(root).as_posix())
    modes: dict[str, str] = {}
    for relative in sorted(candidates):
        file_class, _ = table.class_of(relative)
        if file_class not in MODE_CLASSES:
            continue
        mode = table.mode_of(relative)
        words = [mode, table.include_mode_of(relative)]
        if mode == "error":
            words += counted.get(directory_of(relative), ())
            words += counted.get(relative, ())
        modes[relative] = " ".join(words)
    return modes


def write_if_changed(path: Path, text: str) -> bool:
    """Write TEXT to PATH when the file does not hold it yet, and return True when it wrote."""
    try:
        if path.read_text(encoding="utf-8") == text:
            return False
    except (FileNotFoundError, NotADirectoryError):
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f"{path.name}.tmp.{os.getpid()}")
    temporary.write_text(text, encoding="utf-8")
    os.replace(temporary, path)
    return True


def remove_stale(modes_root: Path, modes: dict[str, str]) -> int:
    """Remove each mode stamp under MODES_ROOT whose file is not in MODES, and each directory that it empties.

    Returns:
        The number of stamps removed
    """
    removed = 0
    if not modes_root.is_dir():
        return removed
    for directory, _, files in os.walk(modes_root, topdown=False):
        current = Path(directory)
        for name in files:
            stamp = current / name
            if stamp.relative_to(modes_root).as_posix() not in modes:
                stamp.unlink()
                removed += 1
        if current != modes_root and not any(current.iterdir()):
            current.rmdir()
    return removed


def write_stamps(root: Path, rules: Path, out: Path, build: Path | None) -> tuple[int, int]:
    """Write facts.txt, enforce.txt, counted.txt and the mode stamps of the rule table RULES under OUT.

    Returns:
        The number of files written and the number of mode stamps removed

    Raises:
        layer_rules.TableError: When the table does not obey its format
        rows_grammar.RowsError: When a ledger of a counted rule does not obey its format
        plugin_kinds.KindsError: When kinds.def does not obey its grammar
    """
    table = layer_rules.load(rules)
    counted, ledgers = counted_rows(root)
    written = int(write_if_changed(out / "facts.txt", facts_text(table)))
    written += int(write_if_changed(out / "enforce.txt", enforce_text(table)))
    written += int(write_if_changed(out / COUNTED_FILE, "".join(f"{ledger}\n" for ledger in ledgers)))
    modes = source_files(root, table, build, counted)
    modes_root = out / MODES_DIRECTORY
    for relative, mode in modes.items():
        written += int(write_if_changed(modes_root / relative, f"{mode}\n"))
    return written, remove_stale(modes_root, modes)


# The rows of each kind of ROW_KINDS of assay.core.ruletable, for the self-test.  Each word of a row that the plugin
# reads differs between two rows of its kind.  The rows come after the row of the layer low, and each one alone makes a
# correct table.
KIND_SAMPLES = {
    "layer": ("layer high 1 include/high/", "layer top 1 include/high/", "layer high 2 include/high/",
              "layer high 1 include/top/"),
    "allow": ("allow low <cstdint>", "allow low <cstddef>", "allow low <cstdint> until Scalar"),
    "door": ("door <unistd.h> src/a.cpp", "door <fcntl.h> src/a.cpp", "door <unistd.h> src/b.cpp"),
    "admit": ("admit std::move | r", "admit std::forward | r", "admit std::move arity 1 | r",
              "admit std::move plain-result | r", "admit std::move in include/low/ | r"),
    "quarantine": ("quarantine app/", "quarantine lib/"),
    "host": ("host app/ | r", "host lib/ | r"),
    "kernel": ("kernel app/ | r", "kernel lib/ | r"),
    "enforce": ("enforce app/ report", "enforce app/ error", "enforce lib/ report", "enforce app/ report include"),
    "language": ("language low include/low/A.h", "language low include/low/B.h"),
    "seal": ("seal include/low/A.h include/ledger/", "seal include/low/B.h include/ledger/",
             "seal include/low/A.h include/book/"),
    "heavy": ("heavy <vector> | 1 s", "heavy <map> | 1 s"),
    "light": ("light <vector> | 1 s", "light <map> | 1 s"),
    "cite": ("cite low::Positive positive", "cite low::Negative positive", "cite low::Positive above_zero"),
    "grant": ("grant include/low/A.h low::calls low::Id", "grant include/low/B.h low::calls low::Id",
              "grant include/low/A.h low::other low::Id", "grant include/low/A.h low::calls low::Number",
              "grant include/low/A.h low::calls low::Id include/low/B.h"),
    "home": ("home owner low::A include/low/A.h | r", "home trait low::A include/low/A.h | r",
             "home owner low::B include/low/A.h | r", "home owner low::A include/low/B.h | r"),
    "witness": ("witness <low/A.h> private | low::A | low::A{}", "witness <low/A.h> private | low::B | low::B{}"),
    "owner": ("owner owners door-use low::a include/low/ | r", "owner owners testing-use low::a include/low/ | r",
              "owner owners door-use low::b include/low/ | r", "owner owners door-use low::a include/ | r",
              "owner owners door-use low::a include/low/ by=low::c | r"),
    "syscall": ("syscall futex | r", "syscall poll | r"),
    "primitive": ("primitive low::raw_syscall | r", "primitive low::raw_call | r"),
    "deny": ("deny brk | r", "deny fork | r"),
    "size-door": ("size-door low::check 0 | r", "size-door low::take 0 | r", "size-door low::check 1 | r"),
    "region": ("region ABI: app/ | r", "region PROBE: app/ | r", "region ABI: lib/ | r"),
}


def silent_kinds() -> list[str]:
    """Return each kind of row whose change can leave the inputs of a compile as they are.

    Such a kind has no sample, or two of its samples, or a sample and a table with no row of the kind, give one text of
    facts.txt and one text of enforce.txt.
    """
    layer = "layer low 0 include/low/\n"
    silent: list[str] = []
    for kind in layer_rules.ROW_KINDS:
        rows = KIND_SAMPLES.get(kind, ())
        tables = [layer_rules.parse(layer + row) for row in ("", *(f"{sample}\n" for sample in rows))]
        texts = {facts_text(table) + "\0" + enforce_text(table) for table in tables}
        if len(rows) < 2 or len(texts) != len(tables):
            silent.append(kind)
    return silent


def self_test() -> int:
    """Run the script on planted trees and tables, and judge each output."""
    failures: list[str] = []

    def expect(name: str, holds: bool) -> None:
        print(f"  {'ok  ' if holds else 'FAIL'} {name}")
        if not holds:
            failures.append(name)

    silent = silent_kinds()
    expect(f"a change of a row of each kind of the rule table changes facts.txt or enforce.txt: {silent}", not silent)
    expect("each kind of the samples is a kind of the rule table", set(KIND_SAMPLES) <= set(layer_rules.ROW_KINDS))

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
            return write_stamps(root, rules, out, (root / "build").resolve())

        def stamps() -> dict[str, tuple[str, int]]:
            modes_root = out / MODES_DIRECTORY
            return {path.relative_to(modes_root).as_posix(): (path.read_text(encoding="utf-8"), path.stat().st_mtime_ns)
                    for path in modes_root.rglob("*") if path.is_file()}

        written, _ = run(base_table)
        first = stamps()
        facts = (out / "facts.txt").read_text(encoding="utf-8")
        expect("the first run writes facts.txt, enforce.txt, counted.txt and a stamp for each held source file",
               written == 6 and set(first) == {"include/low/Low.h", "app/main.cpp", "app/util.h"})
        expect("a file with no source suffix, a file of the build directory and a file of no row get no stamp",
               not {"app/notes.txt", "build/gen.h", "other/free.cpp"} & set(first))
        expect("facts.txt holds no reason, no comment and no `until` family",
               "a cast" not in facts and "comment" not in facts and "Scalar" not in facts
               and "admit std::move arity 1\n" in facts)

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
               and "enforce app/ error include\n" in (out / "enforce.txt").read_text(encoding="utf-8"))

        run(reordered.replace("allow low <cstdint>", "allow low <cstdint> until Scalar"))
        expect("an allow row with `until` is a fact, and its family is not",
               "allow low <cstdint> until\n" in (out / "facts.txt").read_text(encoding="utf-8")
               and "Scalar" not in (out / "facts.txt").read_text(encoding="utf-8"))
        run(reordered + "host app/util.h | a planted host tool\n")
        expect("a host row is a fact, and a file of a host row gets no mode stamp",
               "host app/util.h\n" in (out / "facts.txt").read_text(encoding="utf-8")
               and "app/util.h" not in stamps() and "app/main.cpp" in stamps())
        run(reordered)

        written, _ = run(reordered.replace("arity 1", "arity 2"))
        expect("a changed restriction changes facts.txt",
               (out / "facts.txt").read_text(encoding="utf-8") != facts)

        run(reordered + "language low include/low/Low.h\n")
        expect("a language row is a fact",
               "language low include/low/Low.h\n" in (out / "facts.txt").read_text(encoding="utf-8"))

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
        expect("the stamp of a file that does not exist any more goes", removed == 1 and "app/util.h" not in stamps())

        try:
            run("bogus row\n")
            refused = False
        except layer_rules.TableError:
            refused = True
        expect("a table that does not obey its format is refused", refused)
    if failures:
        print(f"quarantine_stamps: {len(failures)} expectation(s) failed", file=sys.stderr)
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
    parser.add_argument("--self-test", action="store_true", help="run the self-test")
    args = parser.parse_args(argv)
    if args.self_test:
        return self_test()
    if args.root is None or args.rules is None or args.out is None:
        parser.error("give --root, --rules and --out, or --self-test")
    build = args.build.resolve() if args.build is not None else None
    try:
        write_stamps(args.root.resolve(), args.rules, args.out, build)
    except (layer_rules.TableError, rows_grammar.RowsError, plugin_kinds.KindsError) as failure:
        print(f"quarantine_stamps: {failure}", file=sys.stderr)
        return 1
    except OSError as failure:
        print(f"quarantine_stamps: cannot write the stamps under {args.out}: {failure}", file=sys.stderr)
        return 1
    return 0
