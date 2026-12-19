"""loop derive witness-fixtures — write the negative fixture of each witness row of the rule table, or compare them.

usage: loop derive witness-fixtures --write
       loop derive witness-fixtures --check

Fixtures
    Each witness row of utils/rule-table.txt (assay.core.ruletable) names a
    class of the base that attests to a fact that it cannot see.  The row also
    gives the header of the class, the refusal of the compiler and the
    expression of a forger.  For each row, this module writes the fixture
    test/fixy/neg/neg_witness_SLUG_direct_construction.cpp.  The fixture
    tries the expression, and the compiler must refuse it.  The slug is the
    full name of the class with no root namespace fixy or foundation.  It is
    in lowercase, with one underscore for each run of other characters.

    The module also writes the manifest test/fixy/neg/witness-fixtures.json.
    The manifest holds one record for each fixture, with the name of its test
    and its two diagnostics.  It also holds one record for each row, with the
    type and the header.  test/fixy/CMakeLists.txt reads the manifest with
    string(JSON).  It registers one negative compile test for each fixture
    record, and it writes witness_roster.h from the records of the rows.

Diagnostics
    A fixture spells its construction with curly brackets, `T{args}`.  GCC
    writes the constructor that it refuses with parentheses,
    `T(args) [with ...]`.  The pattern `(?<!~)\\bT\\(` then matches a text of
    the compiler, and not the text of the fixture.  It does not match the
    destructor `~T(`, so a refusal of a private destructor alone does not
    pass for a refusal of the constructor (constructor_pattern()).  It is the
    second diagnostic of each fixture.  The first diagnostic is the text of
    the refusal of the row.

Modes
    --write   write each fixture and the manifest, and remove each fixture of
              no row.  A file changes only when its bytes change.
    --check   compare each fixture and the manifest with the rows, and write
              nothing.

    Each mode refuses a row with a header that is not a file of include/, and
    two rows with one slug.  --check also refuses a fixture that is different
    or missing, a fixture of no row and a manifest that is different.  The
    rule derived-files (assay.guard.engines.meta.derived_files) reads the
    same findings (drift()).

Exit 0 when the mode did its work, and 1 when a check finds an error.  Exit 2
on a usage error, and 3 when the rule table does not obey its format.
"""

from __future__ import annotations

import json
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import report as check_report
from assay.core import ruletable
from assay.core.exit import ExitCode
from assay.core.paths import REPO_ROOT, listing

PROGRAM = "loop derive witness-fixtures"
# The rule of the registry that reads the findings of drift().
CHECK = "derived-files"
# The rule table, the directory of the fixtures and the include directory of a tree, relative to its root.
TABLE = ruletable.TABLE.relative_to(REPO_ROOT)
FIXTURE_DIR = Path("test") / "fixy" / "neg"
INCLUDE = Path("include")
FIXTURE_PREFIX = "neg_witness_"
FIXTURE_SUFFIX = "_direct_construction.cpp"
MANIFEST_NAME = "witness-fixtures.json"
WRITER = "loop derive witness-fixtures --write"
# The text of each refusal of a witness row, as GCC writes it.
REFUSAL_TEXTS = {
    "private": "is private within this context",
    "deleted": "use of deleted function",
    "no-match": "no matching function for call",
}
# The root namespaces that a slug drops.
ROOT_NAMESPACES = ("fixy::", "foundation::")
# The brand that an expression can name.  A branded type with no brand is the erased identity, which the rule
# erased-brand counts.  An expression that names one brand at two positions names this brand.  The brand is empty,
# and foundation::brand::IsBrand admits it.  Only a fixture with an expression that names it holds the declaration.
BRAND_DECLARATION = """
// The brand that the expression names.  It is empty, which is all that
// foundation::brand::IsBrand asks of a brand.
struct brand {};
"""
# The tags of arenas that an expression can name (foundation/core/BumpArena.h).  forge::arena is a family tag, which
# no rule counts.  forge::owner::arena is a member tag: the rule brand-escape asks for one member of an arena of the
# tag in its owner, so the owner holds that member, a BumpArena.  An arena of each kind takes a member tag, so a row
# of an epoch arena of the tag names the same owner, and the tag states the budget of the epochs of such an arena
# (epoch_budget).  The rule also refuses a local arena of a member tag, so a row of such an arena puts its construction
# in an operand of sizeof.  Only a fixture with an expression that names a tag holds its declaration.
ARENA_DECLARATION = """
// The family tag of arenas that the expression names.
struct [[= ::foundation::brand::arena_family_brand{}]] arena final {};
"""
OWNER_DECLARATION = """
// The owner of the one arena of the member tag that the expression names.
struct owner {
    struct [[= ::foundation::brand::arena_member_brand{}]] arena final {
        static consteval ::foundation::core::ByteCount epoch_budget() noexcept {
            return ::foundation::core::ByteCount{64};
        }
    };
    ::foundation::core::BumpArena<arena> member =
        ::foundation::core::mint_bump_arena<arena>(::foundation::core::ByteCount{64});
};
"""
# The declarations of the namespace forge, each with the name that an expression spells to need it, in the order of
# the fixture.
FORGE_DECLARATIONS = (
    ("forge::brand", BRAND_DECLARATION),
    ("forge::arena", ARENA_DECLARATION),
    ("forge::owner::", OWNER_DECLARATION),
)


@dataclass(frozen=True, slots=True)
class Fixture:
    """One fixture: its file name and its text."""

    name: str
    text: str


@dataclass(frozen=True, slots=True)
class Derivation:
    """The files that the rows of a table give, and the errors of the rows."""

    fixtures: tuple[Fixture, ...]
    manifest: str
    errors: tuple[check_report.Finding, ...]


def key_of(name: str) -> str:
    """Return the full name of a class with no root namespace fixy or foundation."""
    for root in ROOT_NAMESPACES:
        if name.startswith(root):
            return name.removeprefix(root)
    return name


def slug_of(name: str) -> str:
    """Return the slug of a class name (the fixtures).  Complexity: linear in the length of NAME."""
    parts: list[str] = []
    is_run = False
    for character in key_of(name).lower():
        if character.isascii() and character.isalnum():
            parts.append(character)
            is_run = False
        elif not is_run:
            parts.append("_")
            is_run = True
    return "".join(parts).strip("_")


def fixture_name(witness: ruletable.Witness) -> str:
    """Return the file name of the fixture of a witness row."""
    return f"{FIXTURE_PREFIX}{slug_of(witness.name)}{FIXTURE_SUFFIX}"


def base_name(name: str) -> str:
    """Return the last name of the full name of a class, which the compiler writes before `(` when it refuses."""
    return name.rsplit("::", 1)[-1]


def constructor_pattern(name: str) -> str:
    """Return the second diagnostic of the fixture of a class: its constructor as the compiler writes it (the fixtures).

    The pattern is a regular expression of Python, which `loop fixture` searches.  It matches the last name of the
    class and `(` after a character that is no part of a name and is not `~`.  So it does not match the destructor of
    the class, which the compiler writes as `~T(` when it refuses a private destructor.  The pattern holds no `[` and
    no `;`, because CMake splits the list of the diagnostics of a fixture on them.
    """
    return f"(?<!~)\\b{base_name(name)}\\("


def render(witness: ruletable.Witness) -> str:
    """Return the text of the fixture of a witness row."""
    declarations = "".join(text for name, text in FORGE_DECLARATIONS if name in witness.expression)
    return f"""// Written by `{WRITER}` from the witness row of
// {witness.type_} in utils/rule-table.txt.  Edit the row, not this file.
// clang-format off: the writer owns this layout, and --check compares it byte for byte.
//
// {witness.type_} attests to a fact that it cannot see.  The expression below is
// the raw data that a forger gives its constructor, and the fixture keeps the door
// shut: the compiler must refuse the construction with "{REFUSAL_TEXTS[witness.refusal]}".
//
// The second diagnostic is the constructor as the compiler writes it, with
// parentheses.  The source spells it with braces, so the text of the fixture
// cannot match it.

#include {witness.header}

#include <cstddef>
#include <cstdint>
#include <utility>

namespace forge {{
// Stand-ins for the values that a forger must give.  The compiler refuses the
// construction, so no fixture links, and neither stand-in has a body.
template <class T> T& lvalue() noexcept;
template <class T> T&& rvalue() noexcept;
{declarations}}}  // namespace forge

int main() {{
    [[maybe_unused]] auto forged = {witness.expression};
    return 0;
}}
"""


def manifest_text(witnesses: tuple[ruletable.Witness, ...]) -> str:
    """Return the manifest of the rows (the fixtures): the fixture records sorted by name, and then each row."""
    fixtures = sorted(
        (
            {
                "name": fixture_name(witness).removesuffix(".cpp"),
                "reason": REFUSAL_TEXTS[witness.refusal],
                "constructor": constructor_pattern(witness.name),
            }
            for witness in witnesses
        ),
        key=lambda record: record["name"],
    )
    roster = [{"type": witness.type_, "header": witness.header[1:-1]} for witness in witnesses]
    return json.dumps({"writer": WRITER, "fixtures": fixtures, "roster": roster}, indent=2) + "\n"


def derive(root: Path) -> Derivation:
    """Read the witness rows of the table of a tree, and give their files and their errors.

    Complexity: linear in the number of rows.

    Raises:
        ruletable.TableError: When the table does not obey its format
        OSError: When the table cannot be read
    """
    witnesses = ruletable.load(root / TABLE).witnesses
    errors: list[check_report.Finding] = []
    fixtures: list[Fixture] = []
    lines: dict[str, int] = {}  # the name of each fixture, and the line of its row
    for witness in witnesses:
        if not (root / INCLUDE / witness.header[1:-1]).is_file():
            message = f"the header {witness.header} of {witness.name} is not a file of include/"
            errors.append(check_report.Finding("error", TABLE.as_posix(), witness.line, CHECK, message))
        name = fixture_name(witness)
        if name in lines:
            message = (
                f"the class {witness.name} gives the fixture {name}, and the row on line {lines[name]} gives it "
                f"too.  Give one of the two classes a different name"
            )
            errors.append(check_report.Finding("error", TABLE.as_posix(), witness.line, CHECK, message))
        lines[name] = witness.line
        fixtures.append(Fixture(name, render(witness)))
    return Derivation(tuple(fixtures), manifest_text(witnesses), tuple(errors))


def store(path: Path, text: str) -> bool:
    """Write TEXT to PATH only when the bytes of PATH are different.  Return True when the function writes the file."""
    if path.is_file() and path.read_text(encoding="utf-8") == text:
        return False
    path.write_text(text, encoding="utf-8")
    return True


def report_errors(errors: Sequence[check_report.Finding]) -> None:
    """Write each error and the count line."""
    for error in errors:
        check_report.write_line(error.text(), is_error=True)
    check_report.write_line(f"{PROGRAM}: {len(errors)} error(s).", is_error=True)


def written(root: Path) -> ExitCode:
    """Write each fixture and the manifest, and remove each fixture of no row (the modes)."""
    derivation = derive(root)
    if derivation.errors:
        report_errors(derivation.errors)
        return ExitCode.FINDINGS
    directory = root / FIXTURE_DIR
    directory.mkdir(parents=True, exist_ok=True)
    changed = sum(store(directory / fixture.name, fixture.text) for fixture in derivation.fixtures)
    names = {fixture.name for fixture in derivation.fixtures}
    for stale in listing(directory, f"{FIXTURE_PREFIX}*{FIXTURE_SUFFIX}"):
        if stale.name not in names:
            stale.unlink()
            changed += 1
    changed += store(directory / MANIFEST_NAME, derivation.manifest)
    check_report.write_line(
        f"{PROGRAM}: {len(derivation.fixtures)} fixture(s) and {MANIFEST_NAME} in {FIXTURE_DIR}, {changed} file(s) "
        f"changed.",
        is_error=True,
    )
    return ExitCode.OK


def drift(root: Path) -> list[check_report.Finding]:
    """Return an error for each row error, each fixture that is missing, different or of no row, and the manifest.

    Complexity: linear in the rows and the fixtures.

    Raises:
        ruletable.TableError: When the table does not obey its format
        OSError: When the table cannot be read
    """
    derivation = derive(root)
    errors = list(derivation.errors)
    directory = root / FIXTURE_DIR
    repair = f"Run `python3 utils/bin/{WRITER}`."

    def error(name: str, text: str) -> None:
        errors.append(check_report.Finding("error", (FIXTURE_DIR / name).as_posix(), 0, CHECK, f"{text}.  {repair}"))

    for fixture in derivation.fixtures:
        path = directory / fixture.name
        if not path.is_file():
            error(fixture.name, "the fixture of a witness row is missing")
        elif path.read_text(encoding="utf-8") != fixture.text:
            error(fixture.name, "the fixture is different from the text of its row")
    names = {fixture.name for fixture in derivation.fixtures}
    for stray in listing(directory, f"{FIXTURE_PREFIX}*{FIXTURE_SUFFIX}"):
        if stray.name not in names:
            error(stray.name, "the fixture has no witness row")
    manifest = directory / MANIFEST_NAME
    if not manifest.is_file() or manifest.read_text(encoding="utf-8") != derivation.manifest:
        error(
            MANIFEST_NAME,
            "the manifest is missing or different from the rows, and CMake then registers a different set of fixtures",
        )
    return errors


def checked(root: Path) -> ExitCode:
    """Compare each fixture and the manifest with the rows, and write nothing (the modes)."""
    errors = drift(root)
    if errors:
        report_errors(errors)
        return ExitCode.FINDINGS
    check_report.write_line(f"{PROGRAM}: the fixtures and the manifest agree with their rows.", is_error=True)
    return ExitCode.OK


def main(argv: list[str]) -> int:
    """Run one mode (the modes).

    Args:
        argv: The words after `loop derive witness-fixtures`

    Returns:
        The exit code
    """
    from assay.core import cli

    parser = cli.parser(PROGRAM, "write the negative fixture of each witness row of the rule table, or compare them")
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--write", action="store_true", help="write each fixture and the manifest")
    modes.add_argument("--check", action="store_true", help="compare each fixture and the manifest with the rows")
    try:
        options = parser.parse_args(argv)
    except SystemExit as stop:
        return ExitCode.OK if stop.code == 0 else ExitCode.USAGE
    try:
        return written(REPO_ROOT) if options.write else checked(REPO_ROOT)
    except (ruletable.TableError, OSError) as problem:
        check_report.write_line(f"{PROGRAM}: {problem}", is_error=True)
        return ExitCode.MISSING_INPUT
