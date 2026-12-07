"""The test of the list of the denied system calls of foundation/os/Syscall.h against the deny rows.

The check file test/layer/checks/foundation/os/Syscall.cpp holds the names of
the deny rows of the rule syscalls in the text kDeniedCalls, and it refuses an
enumerator of foundation::os::Syscall with one of the names.  The plugin reads
the deny rows of utils/rule-table.txt.  This test fails when the two lists hold
different names or a different order, so a new deny row also reaches the check.

`guard selftest tests.guard.test_denied_syscalls` runs the test.  Each case
prints one line.  Exit 0 when each case holds, else 1.
"""

import re
import sys
from collections.abc import Callable

from assay.core import ruletable
from assay.core.paths import REPO_ROOT

CHECK_FILE = REPO_ROOT / "test" / "layer" / "checks" / "foundation" / "os" / "Syscall.cpp"
# The definition of the list: its name, then each string literal up to the semicolon.
DEFINITION = re.compile(r"\bkDeniedCalls\s*=\s*((?:\"[^\"]*\"\s*)+);")
LITERAL = re.compile(r"\"([^\"]*)\"")


class ListError(Exception):
    """The check file holds no definition of the list."""


def listed_names(text: str) -> tuple[str, ...]:
    """Return each name of the list kDeniedCalls of the text of a check file, in its order.

    Complexity: linear in the length of the text.

    Raises:
        ListError: If the text holds no definition of the list
    """
    found = DEFINITION.search(text)
    if found is None:
        raise ListError('the check file holds no definition kDeniedCalls = "...";')
    joined = "".join(LITERAL.findall(found.group(1)))
    return tuple(joined.split(" ")) if joined else ()


def difference(listed: tuple[str, ...], denied: tuple[str, ...]) -> str:
    """Return the first difference of the list and the deny rows, or "" when they agree."""
    if listed == denied:
        return ""
    missing = [name for name in denied if name not in listed]
    extra = [name for name in listed if name not in denied]
    if missing or extra:
        return f"the deny rows name {missing} that the list lacks, and the list names {extra} that no row denies"
    return "the list holds the names of the deny rows in a different order"


def planted_cases(expect: Callable[[str, bool], None]) -> None:
    """Check the read of the list and the compare on planted texts."""
    text = 'inline constexpr core::TextView kDeniedCalls =\n    "kill tkill "\n    "brk";\n'
    expect("a list of two literals gives each name", listed_names(text) == ("kill", "tkill", "brk"))
    expect("the same names agree", difference(("kill", "brk"), ("kill", "brk")) == "")
    expect("a missing name is a difference", "lacks" in difference(("kill",), ("kill", "brk")))
    expect("an extra name is a difference", "no row denies" in difference(("kill", "brk", "fork"), ("kill", "brk")))
    expect("a moved name is a difference", "order" in difference(("brk", "kill"), ("kill", "brk")))
    try:
        listed_names("int other = 0;\n")
        is_refused = False
    except ListError:
        is_refused = True
    expect("a text with no list is refused", is_refused)


def tree_cases(expect: Callable[[str, bool], None]) -> None:
    """Check that the list of the check file of the tree is the list of the deny rows of its rule table."""
    denied = ruletable.load().denied_syscalls
    listed = listed_names(CHECK_FILE.read_text(encoding="utf-8"))
    problem = difference(listed, denied)
    if problem:
        print(f"  {CHECK_FILE.relative_to(REPO_ROOT)}: {problem}.  Write the names of the deny rows into kDeniedCalls")
    expect("the list of the check file is the list of the deny rows", denied != () and problem == "")


def main(argv: list[str]) -> int:
    """Run each case, and print one line for each.

    Returns:
        0 when each case holds, 1 when a case fails, 2 for a usage error
    """
    if argv:
        print("usage: guard selftest tests.guard.test_denied_syscalls", file=sys.stderr)
        return 2
    failures: list[str] = []

    def expect(name: str, holds: bool) -> None:
        print(f"  {'ok  ' if holds else 'FAIL'} {name}")
        if not holds:
            failures.append(name)

    planted_cases(expect)
    tree_cases(expect)
    if failures:
        print(f"tests.guard.test_denied_syscalls: FAILED, {len(failures)} case(s) did not hold")
        return 1
    print("tests.guard.test_denied_syscalls: every case holds.")
    return 0
