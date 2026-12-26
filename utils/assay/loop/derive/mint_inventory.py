"""loop derive mint-inventory — write misc/mint-inventory.md, the list of each section XXI mint, or compare it.

usage: loop derive mint-inventory --write [--build-dir DIR]
       loop derive mint-inventory --stdout [--build-dir DIR]
       loop derive mint-inventory --check [--build-dir DIR]

Mints
    The quarantine plugin writes a record of each mint into the objects of a
    build (utils/tools/quarantine/declaration.cpp, the rule mint).
    assay.guard.engines.plugin.declarations reads the records in the scope of
    the rule mint.  The rule mint and the inventory read the same records.
    DIR is the build directory, with REPO_ROOT/build as the default.

    Each object of the build must hold the records of the stamp of its
    compile command (expect_full_census()).  A build with one object that
    does not, such as a partly built tree after a rebase, gives exit 3 and
    writes no file.  The stamp names the plugin and the rule table, and not
    the sources, so an object older than its sources gives the mints of the
    older sources.  The gate builds the target all before it writes the
    inventory.

    The records of a mint can stand only in the sentinel unit of its header.
    So a build with an unread header (assay.guard.engines.plugin.runner), such
    as the build of the preset tsan, does not apply: --check compares nothing
    and --write writes no file (expect_each_header()).

Rows
    One row is one function: an overload is a row of its own, and a
    declaration and its definition are one row at the definition.  A section
    is a layer root and its first directory.  The inventory holds no line
    numbers, because an edit above a mint moves its line.

Carve-outs
    A row of utils/ledgers/mint.txt with the kind mint-unconstrained
    admits a mint with a gate on values that no concept can see, and the
    inventory shows "- (pre)".

Fixtures
    The HS14 count of a row is the number of negative-compile fixtures of its
    own layer that name the mint.  Two layers can declare mints of one name,
    and a fixture of one layer says nothing about a gate of the other.  A
    fixture directory is a directory in test/ with the name neg or a name
    that ends with _neg.  The fixtures of test/fixy/ and test/foundation/ are
    the fixtures of the substrate layer, include/foundation/ and
    include/fixy/.  Each other fixture is a fixture of the crucible layer.  A
    fixture does not compile, and the parse trees of assay.readers.tsast give
    its names.  More than one class of a layer can have a member mint of one
    name.  Then a fixture counts for the mint of one class only when the
    fixture also names that class or an alias of the class
    (declarations.aliases()).

Check
    --check compares misc/mint-inventory.md with the rows of the build.  The
    rule derived-files (assay.guard.engines.meta.derived_files) reads the
    same finding (drift()), and the rule mint reads the same rows.

Inputs
    The landing gate writes the inventory for each change that can change it
    (the built files of assay.loop.gate).  is_input() tells if a change of
    one path can change it:
      * a file of include/, which holds the mints
      * a file of test/layer/, which compiles each header alone, so each
        mint of include/ has records
      * a fixture: a file in a directory of test/ with the name neg or a
        name that ends with _neg (the fixtures)
      * a file of the quarantine plugin, which writes the records
      * a build file, which can change the arms that a build compiles
      * the ledger of the rule mint (the carve-outs), the registry, the rule
        table, and the inventory itself.
    A change of a file of src/ or of a different test changes no record,
    because the unit of each header of test/layer/ compiles the header
    alone.  The gate adds the modules of the import closure of this module,
    which give the bytes of the inventory.

Exit 0 when the mode did its work, 1 on drift and 2 on a usage error.  Exit 3
when the build, the records of one of its objects or the pinned tree-sitter
kit is not available.
"""

from __future__ import annotations

import itertools
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path, PurePosixPath

from assay.core import jobserver, ruletable
from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.core.exit import ExitCode
from assay.core.paths import REPO_ROOT
from assay.guard.engines.plugin import declarations, runner
from assay.readers import sections as plugin_sections
from assay.readers import tsast

PROGRAM = "loop derive mint-inventory"
# The rule of the registry that reads the findings of drift().
CHECK = "derived-files"
INVENTORY = "misc/mint-inventory.md"
DEFAULT_BUILD = "build"
# The HS14 floor (misc/GUIDE.md section XVIII): two negative-compile fixtures for each mint.
HS14_FLOOR = 2
# The start of an HS14 cell, and the mark of a count under the floor.
HS14_PREFIX = "HS14: "
HS14_MARK = " ⚠"
# The cell of an axis that does not apply to the row.  "-" is a shortfall.
NOT_APPLICABLE = "·"
# The heading of a section, the head of the table of a section, the heading of the summary and the head of its table.
SECTION_MARK = "## "
ROW_HEAD = "| mint | site | nd | cx | ne | rq | cb | fit | HS14 |\n|---|---|---|---|---|---|---|---|---|\n"
SUMMARY = "Summary"
SUMMARY_HEAD = (
    "| layer | mints | ctx | token | member | ctx with no fit | under the HS14 floor |\n|---|---|---|---|---|---|---|\n"
)
# The count of the cells of a row, and the place of the site, the shape (cb), the fit and the HS14 cell.
ROW_CELLS = 9
SITE_CELL = 1
SHAPE_CELL = 6
FIT_CELL = 7
HS14_CELL = 8
SUBSTRATE_ROOTS = ("include/foundation/", "include/fixy/")
SUBSTRATE_TESTS = ("fixy", "foundation")
FIXTURE_SUFFIXES = (".h", ".hpp", ".cpp", ".cc")
# The fixtures whose names one child reads (fixture_names()).
NAMES_BATCH = 250
CRUCIBLE = "crucible"
SUBSTRATE = "substrate"
CARVE_RQ = "mint-unconstrained"
WRITER = "python3 utils/bin/loop derive mint-inventory --write"
# The files and the prefixes of the paths whose change can change the inventory, and the names of the build files
# (the inputs).  is_fixture() gives the fixtures.
INPUT_FILES = frozenset({INVENTORY, "utils/ledgers/mint.txt", "utils/registry.txt", "utils/rule-table.txt"})
INPUT_PREFIXES = ("include/", "test/layer/", "utils/tools/quarantine/")
BUILD_FILE_NAMES = ("CMakeLists.txt", "CMakePresets.json")
BUILD_FILE_SUFFIX = ".cmake"


class InventoryError(Exception):
    """The inventory cannot be made: the build, the records or the ledger of the rule mint cannot be read."""


@dataclass(frozen=True, slots=True)
class ShownRow:
    """One row of the inventory as text: its section and its nine cells (the shown rows).

    rendered() writes the inventory from such rows, and shown_rows() reads them back.  The summary reads only these
    cells, so the merge of assay.loop.merge renders a merged inventory with the writer of this module.
    """

    group: str
    cells: tuple[str, ...]


@dataclass(frozen=True, slots=True)
class Row:
    """One mint, with the facts that the inventory shows for it (the rows).

    `family` is crucible or substrate, the layer of the site.  `hs14` is the number of fixtures of its layer that
    name the mint (the fixtures).  `is_overloaded` is True when its header has a second mint of the same name.
    """

    mint: declarations.Mint
    group: str
    family: str
    hs14: int
    is_overloaded: bool
    is_rq_carved: bool

    @property
    def name(self) -> str:
        """Return `Class::name` for a member mint, or the bare name."""
        record = self.mint.record
        return f"{record.class_name}::{record.name}" if record.has_owner else record.name

    @property
    def label(self) -> str:
        """Return the name, with the parameter types when the header overloads the mint."""
        return f"{self.name}{self.mint.record.parameters}" if self.is_overloaded else self.name


def family_of(path: str) -> str:
    """Return the layer of a header path: substrate in include/foundation/ and include/fixy/, else crucible."""
    return SUBSTRATE if path.startswith(SUBSTRATE_ROOTS) else CRUCIBLE


def group_of(path: str) -> str:
    """Return the section of a header path: a layer root and its first directory, or the root itself."""
    parts = Path(path).parts
    depth = 3 if len(parts) > 3 else 2
    return "/".join(parts[:depth]) + "/"


def is_fixture(path: str) -> bool:
    """Tell if a path of the tree is a fixture: a file in a directory of test/ named neg or *_neg (the fixtures)."""
    parts = PurePosixPath(path).parts
    return len(parts) > 2 and parts[0] == "test" and (parts[-2] == "neg" or parts[-2].endswith("_neg"))


def is_input(path: str) -> bool:
    """Tell if a change of a path of the tree can change the inventory, other than a module of the code (the inputs)."""
    name = PurePosixPath(path).name
    is_build_file = name in BUILD_FILE_NAMES or name.endswith(BUILD_FILE_SUFFIX)
    return path in INPUT_FILES or path.startswith(INPUT_PREFIXES) or is_build_file or is_fixture(path)


def fixture_files(root: Path) -> dict[str, list[Path]]:
    """Return the fixture files of each layer, relative to the root and sorted (the fixtures).

    Complexity: linear in the directories in test/.
    """
    found: dict[str, list[Path]] = {CRUCIBLE: [], SUBSTRATE: []}
    test_dir = root / "test"
    if not test_dir.is_dir():
        return found
    for directory in sorted(path for path in test_dir.rglob("*") if path.is_dir()):
        if directory.name != "neg" and not directory.name.endswith("_neg"):
            continue
        relative = directory.relative_to(root)
        family = SUBSTRATE if relative.parts[1] in SUBSTRATE_TESTS else CRUCIBLE
        found[family] += sorted(
            path.relative_to(root) for path in directory.iterdir() if path.suffix in FIXTURE_SUFFIXES
        )
    return {family: sorted(set(paths)) for family, paths in found.items()}


def fixture_names(root: Path, paths: Sequence[Path]) -> list[frozenset[str]]:
    """Return the names that the code of each fixture spells: identifiers, fields, types and namespaces.

    A comment that names a mint is no use of it, and the parse tree holds no identifier in a comment.

    Complexity: one parse of each fixture, with NAMES_BATCH fixtures in each child.

    Raises:
        tsast.KitMissing: If the pinned kit is not installed
        jobserver.ChildFailed: If a child gives no names
    """
    kinds = ("identifier", "field_identifier", "type_identifier", "namespace_identifier")

    def names_of(batch: Sequence[Path]) -> list[frozenset[str]]:
        """Return the names that each fixture of one batch spells."""
        trees = tsast.parse([root / path for path in batch], strict=False)
        return [frozenset(tsast.spelled(node) for node in tree.find(*kinds)) for tree in trees]

    # The children read the kit from the cache of this process, and a missing kit gives its error here.
    if paths:
        tsast.kit_dir()
    batches = list(itertools.batched(paths, NAMES_BATCH, strict=False))
    return [names for found in jobserver.each_forked(names_of, batches) for names in found]


def fixture_count(
    mint: declarations.Mint, carriers: int, names: Sequence[frozenset[str]], aliases: dict[str, frozenset[str]]
) -> int:
    """Return the number of fixtures that name one mint (the fixtures).

    Complexity: linear in the fixtures.
    """
    record = mint.record
    if record.has_owner and carriers > 1:
        spellings = {record.class_name} | aliases.get(record.owner, frozenset())
        return sum(1 for spelled in names if record.name in spelled and spellings & spelled)
    return sum(1 for spelled in names if record.name in spelled)


def carved(root: Path, rule: rule_registry.Rule) -> frozenset[str]:
    """Return the entities that the ledger of the rule mint admits with the kind of the carve-outs.

    Raises:
        InventoryError: If the ledger does not obey its grammar
    """
    try:
        ledger = rule_ledger.read(rule, root)
    except (rows_grammar.RowsError, OSError) as problem:
        raise InventoryError(f"the ledger of {rule.id} cannot be read: {problem}") from None
    return frozenset(key.entity for key in ledger.base if key.kind == CARVE_RQ)


def expect_full_census(context: runner.PluginContext) -> None:
    """Raise InventoryError when the census of the build does not hold the records of each object (a half-built tree).

    An object with no section, with a section that does not read, or with the section of a different stamp gives no
    record.  Its mints are then missing from the rows, and the inventory of the other objects is not the inventory of
    the tree.

    Raises:
        NotApplicable: If the build does not apply, or the call gives no build directory
        InventoryError: If an object of the build has no record of its plugin
        runner.BuildError: If the build cannot be read
    """
    census = context.census()
    if not census.problems:
        return
    first = census.problems[0]
    raise InventoryError(
        f"{len(census.problems)} of the {census.objects} objects of {context.build_shown()} have no current plugin "
        f"records, such as {first.path} ({first.message}).  The records of the other objects are not the mints of the "
        f"tree.  Build the target all of {context.build_shown()} first, then run this command again"
    )


def expect_each_header(context: runner.PluginContext) -> None:
    """Raise NotApplicable when the build of the context has an unread header, whose mints the rows do not hold.

    Raises:
        NotApplicable: If the build has an unread header, the build does not apply, or the call gives no build directory
        InventoryError: If the build cannot be read
    """
    try:
        unread = sorted(context.census().unread_headers)
    except runner.BuildError as problem:
        raise InventoryError(str(problem)) from None
    if unread:
        raise runner.NotApplicable(
            f"{context.build_shown()} keeps the sentinel units of {len(unread)} headers out of the target all, such as "
            f"{unread[0]}, so its records do not hold each mint.  Use a build with CRUCIBLE_EACH_LAYER_UNIT, such as "
            f"the build of the preset default"
        )


def rows_of(context: runner.PluginContext) -> list[Row]:
    """Return one row for each mint of the build of the context, sorted by section, name, path and entity.

    Complexity: linear in the records and the fixtures, and one kit run for the fixtures.

    Raises:
        NotApplicable: If the build does not apply, or the call gives no build directory
        InventoryError: If the build, a record, the rule table or the ledger of the rule mint cannot be read, or an
            object of the build has no current records (expect_full_census())
        tsast.KitMissing: If the pinned kit is not installed
    """
    try:
        expect_full_census(context)
        rule = declarations.rule_of(context, declarations.MINT_RULE)
        mints = declarations.mints(context, rule)
        aliases = declarations.aliases(context, rule)
    except (runner.BuildError, plugin_sections.EntityError, ruletable.TableError) as problem:
        raise InventoryError(str(problem)) from None
    carve_outs = carved(context.root, rule)
    files = fixture_files(context.root)
    names = {family: fixture_names(context.root, paths) for family, paths in files.items()}
    carriers: dict[tuple[str, str], set[str]] = {}
    # The mints of one name in one class, or with no class, of one header: the overloads of the name.
    sites: dict[tuple[str, str, str], int] = {}
    for mint in mints:
        carriers.setdefault((family_of(mint.path), mint.record.name), set()).add(mint.record.owner)
        site = (mint.path, mint.record.owner, mint.record.name)
        sites[site] = sites.get(site, 0) + 1
    rows = [
        Row(
            mint,
            group_of(mint.path),
            family_of(mint.path),
            fixture_count(
                mint, len(carriers[(family_of(mint.path), mint.record.name)]), names[family_of(mint.path)], aliases
            ),
            sites[(mint.path, mint.record.owner, mint.record.name)] > 1,
            mint.record.entity in carve_outs,
        )
        for mint in mints
    ]
    return sorted(rows, key=lambda row: (row.group, row.name, row.mint.path, row.mint.record.entity))


def cells(row: Row) -> list[str]:
    """Return the cells of one row: mint, site, nd, cx, ne, rq, cb, fit and HS14."""
    mint = row.mint.record
    if mint.is_constexpr:
        cx = "Y"
    else:
        cx = NOT_APPLICABLE if mint.is_projection else "-"
    if not mint.is_template:
        rq = NOT_APPLICABLE
    elif mint.is_constrained:
        rq = "Y"
    else:
        rq = "- (pre)" if row.is_rq_carved else "-"
    fit = ("Y" if mint.is_gated else "-") if mint.shape == "ctx" else NOT_APPLICABLE
    return [
        f"`{row.label}`",
        f"`{row.mint.path}`",
        "Y" if mint.is_nodiscard else "-",
        cx,
        "Y" if mint.is_noexcept else "-",
        rq,
        mint.shape,
        fit,
        hs14_cell(row.hs14),
    ]


def hs14_cell(count: int) -> str:
    """Return the HS14 cell of a count of fixtures, with the mark of a count under HS14_FLOOR."""
    return f"{HS14_PREFIX}{count}" + (HS14_MARK if count < HS14_FLOOR else "")


def hs14_count(cell: str) -> int:
    """Return the count of fixtures of an HS14 cell.

    Raises:
        ValueError: If the cell is not in the form that hs14_cell() gives
    """
    count = int(cell.removeprefix(HS14_PREFIX).removesuffix(HS14_MARK))
    if hs14_cell(count) != cell:
        raise ValueError(f"the HS14 cell {cell!r} is not in the form of the writer")
    return count


HEADER = f"""\
# Mint inventory — auditor snapshot

Generated by `loop derive mint-inventory` from the mint records that the
quarantine plugin writes into the objects of a build
(`utils/tools/quarantine/declaration.cpp`).  The rule mint reads the same
records.  Write it again in the same commit that adds, removes, moves or
renames a `mint_*` factory:

```bash
python3 utils/bin/loop derive mint-inventory --write --build-dir build   # write this file
python3 utils/bin/loop derive mint-inventory --stdout --build-dir build  # print it (read-only)
python3 utils/bin/guard check --rule derived-files --build-dir build     # exit 1 on drift
python3 utils/bin/guard check --rule mint --build-dir build              # a mint under the HS14 floor
```

The rule mint reads `utils/ledgers/mint.txt`, which admits the mints under the
floor today.  A new mint with too few fixtures fails the rule.  A row of the
ledger that admits nothing passes, and the write of the landing gate removes
it, so the file only drains.

The scope is all of `include/`.  One row is one function: an overload is a row
of its own, and a declaration folds into its definition.  A section is a layer
root and its first directory.  The inventory holds no line numbers, because an
edit above a mint moves its line.  A header that overloads a mint names each
overload by its parameter types.

| Column | Meaning |
|---|---|
| `mint` | The factory, with its class for a member, and its parameter types when its header overloads it. |
| `site` | The header of the record with the body of the mint, or else of its first declaration. |
| `nd` | `[[nodiscard]]` on a declaration. |
| `cx` | `constexpr` or `consteval`.  No rule holds this column: section XXI gives no `constexpr` to a mint that allocates or reads runtime state, and `-Winvalid-constexpr` refuses an incorrect `constexpr`.  `{NOT_APPLICABLE}` marks a borrow projection, which returns a view of its own object and is never a constant expression. |
| `ne` | `noexcept`. |
| `rq` | A type-level constraint: a `requires` clause or a concept on a template parameter.  `- (pre)` is a gate on values that a row of the kind mint-unconstrained admits.  `{NOT_APPLICABLE}` marks a mint that is not a template, which cannot have a constraint. |
| `cb` | The authorization shape: `ctx` (the first parameter is `Ctx const&`), `token` (authority from the arguments), or `member` (a non-static method, whose authority is its object).  A static member takes its shape from its parameters. |
| `fit` | For a `ctx` row: a constraint names the context, so the mint refuses a context that does not fit.  `-` means that the mint accepts each context. |
| `HS14` | The number of negative-compile fixtures of the layer of the row that name the mint.  `⚠` marks a count under the floor of {HS14_FLOOR}. |

`-` in a flag column other than `cx` is a shortfall.  `{NOT_APPLICABLE}` means
that the axis does not apply to the row.
"""


def render(rows: Sequence[Row]) -> str:
    """Return the inventory as markdown.  It holds no time stamp, so two renders of one build are equal."""
    return rendered([ShownRow(row.group, tuple(cells(row))) for row in rows])


def rendered(rows: Sequence[ShownRow]) -> str:
    """Return the inventory of some shown rows, in their sequence, with the summary that their cells give.

    The family of a row comes from its site (family_of()).  A row of the shape ctx with no fit is a row whose fit cell
    is not Y.  Complexity: linear in the rows.

    Raises:
        ValueError: If a row has no nine cells, or its HS14 cell is not in the form of hs14_cell()
    """
    out = [HEADER]
    group = None
    for row in rows:
        if len(row.cells) != ROW_CELLS:
            raise ValueError(f"a row of the inventory has {len(row.cells)} cells and not {ROW_CELLS}")
        if row.group != group:
            group = row.group
            out += [f"\n{SECTION_MARK}{group}\n\n", ROW_HEAD]
        out.append("| " + " | ".join(row.cells) + " |\n")
    out += [f"\n{SECTION_MARK}{SUMMARY}\n\n", SUMMARY_HEAD]
    for family, label in (
        (CRUCIBLE, "crucible (`include/crucible/`)"),
        (SUBSTRATE, "substrate (`include/foundation/`, `include/fixy/`)"),
    ):
        mine = [row for row in rows if family_of(row.cells[SITE_CELL].strip("`")) == family]
        shapes = {shape: sum(row.cells[SHAPE_CELL] == shape for row in mine) for shape in ("ctx", "token", "member")}
        unfit = sum(1 for row in mine if row.cells[SHAPE_CELL] == "ctx" and row.cells[FIT_CELL] != "Y")
        under = sum(1 for row in mine if hs14_count(row.cells[HS14_CELL]) < HS14_FLOOR)
        out.append(
            f"| {label} | {len(mine)} | {shapes['ctx']} | {shapes['token']} | {shapes['member']} | {unfit} | {under} |\n"
        )
    return "".join(out)


def shown_rows(text: str) -> list[ShownRow]:
    """Return the shown rows of an inventory text, in their sequence: the inverse of rendered().

    The text must be what rendered() gives for these rows, byte for byte.  Complexity: linear in the text.

    Raises:
        ValueError: If the text does not start with HEADER, a line is not in the form of a section or a row, or
            rendered() of the rows does not give the text again
    """
    if not text.startswith(HEADER):
        raise ValueError("the inventory does not start with the header of the writer")
    body = text.removeprefix(HEADER)
    summary_at = body.find(f"\n{SECTION_MARK}{SUMMARY}\n")
    if summary_at < 0:
        raise ValueError("the inventory has no summary")
    rows: list[ShownRow] = []
    group: str | None = None
    for line in body[:summary_at].splitlines():
        if not line or line in ROW_HEAD.splitlines():
            continue
        if line.startswith(SECTION_MARK):
            group = line.removeprefix(SECTION_MARK)
            continue
        cells_of_line = line.split(" | ")
        if group is None or not line.startswith("| ") or not line.endswith(" |") or len(cells_of_line) != ROW_CELLS:
            raise ValueError(f"the line {line!r} of the inventory is not a row of the writer")
        rows.append(ShownRow(group, (cells_of_line[0][2:], *cells_of_line[1:-1], cells_of_line[-1][:-2])))
    if rendered(rows) != text:
        raise ValueError("the inventory is not what the writer gives for its rows")
    return rows


def drift(context: runner.PluginContext) -> list[check_report.Finding]:
    """Return an error when the inventory of the tree is not the inventory of the mint records of the build.

    Complexity: linear in the records and the fixtures (rows_of()).

    Raises:
        NotApplicable: If the build does not apply or has an unread header, or the call gives no build directory
        InventoryError: If the build, a record, the rule table or the ledger of the rule mint cannot be read
        tsast.KitMissing: If the pinned kit is not installed
    """
    expect_each_header(context)
    path = context.root / INVENTORY
    if path.is_file() and path.read_text(encoding="utf-8") == render(rows_of(context)):
        return []
    message = f"the inventory differs from the mint records of the build.  Run: {WRITER} --build-dir BUILD_DIR"
    return [check_report.Finding("error", INVENTORY, 0, CHECK, message)]


def main(argv: list[str]) -> int:
    """Write, print or compare the inventory.

    Args:
        argv: The words after `loop derive mint-inventory`

    Returns:
        The exit code
    """
    from assay.core import cli

    parser = cli.parser(PROGRAM, "write misc/mint-inventory.md from the mint records of a build, or compare it")
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--write", action="store_true", help="write the inventory")
    modes.add_argument("--stdout", action="store_true", help="print the inventory")
    modes.add_argument("--check", action="store_true", help="compare the inventory with the build")
    parser.add_argument("--build-dir", type=Path, default=REPO_ROOT / DEFAULT_BUILD)
    try:
        options = parser.parse_args(argv)
    except SystemExit as stop:
        return ExitCode.OK if stop.code == 0 else ExitCode.USAGE
    context = runner.PluginContext(REPO_ROOT, options.build_dir.resolve())
    try:
        if options.check:
            differences = drift(context)
            for finding in differences:
                check_report.write_line(finding.text(), is_error=True)
            return ExitCode.FINDINGS if differences else ExitCode.OK
        expect_each_header(context)
        rows = rows_of(context)
    except (runner.NotApplicable, InventoryError, tsast.KitMissing) as problem:
        check_report.write_line(f"{PROGRAM}: {problem}", is_error=True)
        return ExitCode.MISSING_INPUT
    text = render(rows)
    if options.stdout:
        check_report.write_line(text.removesuffix("\n"))
        return ExitCode.OK
    (REPO_ROOT / INVENTORY).write_text(text, encoding="utf-8")
    check_report.write_line(f"{PROGRAM}: wrote {INVENTORY} ({len(rows)} mints).", is_error=True)
    return ExitCode.OK
