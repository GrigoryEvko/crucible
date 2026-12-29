"""The test of the list of the getter names of the rule escape-doors against the member functions of the base.

The list kAccessors of utils/tools/quarantine/declaration.cpp frees a getter with a listed name, when each return of its
body gives a part of the object.  A name that no function of the base has frees only a later function that nobody read.
This test fails when a class of include/foundation/ or include/fixy/ declares no member function with a listed name.

`guard selftest tests.guard.engines.plugin.test_accessor_names` runs the test.  Exit 0 when each case holds, else 1.
"""

import re
import tempfile
from collections.abc import Iterable, Sequence
from pathlib import Path

from assay.core import git, testing
from assay.core.paths import REPO_ROOT
from assay.readers import tsast

PLUGIN_SOURCE = REPO_ROOT / "utils" / "tools" / "quarantine" / "declaration.cpp"
BASE_HEADERS = ("include/foundation", "include/fixy")
DEFINITION = re.compile(r"\bkAccessors\[\]\s*=\s*\{([^}]*)\};")
LITERAL = re.compile(r"\"([^\"]*)\"")
# The nodes that hold a declaration.  The nearest one tells whether a function is a member.
SCOPES = ("field_declaration_list", "friend_declaration", "compound_statement", "declaration_list", "translation_unit")


class ListError(Exception):
    """The plugin source holds no definition of the list."""


def listed_names(text: str) -> tuple[str, ...]:
    """Return each name of the list kAccessors of the text of a plugin source, in its order.

    Complexity: linear in the length of the text.

    Raises:
        ListError: If the text holds no definition of the list
    """
    found = DEFINITION.search(text)
    if found is None:
        raise ListError('the plugin source holds no definition kAccessors[] = {"..."};')
    return tuple(LITERAL.findall(found.group(1)))


def is_member(declarator: tsast.Node) -> bool:
    """Tell whether a function declarator declares a member function of a class, and no friend and no local function."""
    scope = declarator.parent
    while scope is not None and scope.type not in SCOPES:
        scope = scope.parent
    return scope is not None and scope.type == "field_declaration_list"


def member_function_names(root: Path, headers: Iterable[str]) -> frozenset[str]:
    """Return the name of each member function that a class of the headers declares.

    Complexity: linear in the nodes of the headers, times the depth of a declarator.

    Args:
        root: The root of the tree
        headers: The headers, relative to the root
    """
    names: set[str] = set()
    for tree in tsast.parse_files(root, list(headers)):
        for declarator in tree.find("function_declarator"):
            leaf = declarator.child_by_field("declarator")
            name = tsast.leaf_name(leaf) if leaf is not None else None
            if name is not None and is_member(declarator):
                names.add(name)
    return frozenset(names)


def planted_cases(expect: testing.Expect) -> None:
    """Check the read of the list and the read of the member functions on planted texts."""
    text = 'constexpr const char* kAccessors[] = {\n    "data", "peek",\n    "cap",\n};\n'
    expect("a list of two lines gives each name", listed_names(text) == ("data", "peek", "cap"))
    try:
        listed_names("int other = 0;\n")
        is_refused = False
    except ListError:
        is_refused = True
    expect("a text with no list is refused", is_refused)
    header = (
        "class Holder {\npublic:\n    int& declared();\n    constexpr auto& defined() & { int local(); return cell; }\n"
        "    template <class T> T const* shaped() const { return &cell; }\n    friend int befriended(Holder&);\n"
        "    int cell = 0;\n};\nint& of_namespace();\n"
    )
    with tempfile.TemporaryDirectory(prefix="accessor-names-") as scratch:
        (Path(scratch) / "holder.h").write_text(header, encoding="utf-8")
        names = member_function_names(Path(scratch), ["holder.h"])
    expect(
        "a declaration, a definition and a template of a class are member functions, and a friend, a local function, a "
        "field and a function of a namespace are none",
        names == frozenset({"declared", "defined", "shaped"}),
    )


def tree_cases(expect: testing.Expect) -> None:
    """Check that a class of the base declares a member function with each listed name."""
    listed = listed_names(PLUGIN_SOURCE.read_text(encoding="utf-8"))
    headers = [name for name in git.tracked_files(REPO_ROOT, BASE_HEADERS, with_new=True) if name.endswith(".h")]
    declared = member_function_names(REPO_ROOT, headers)
    dead = [name for name in listed if name not in declared]
    expect(
        f"a class of the base has a member function with each name of kAccessors of "
        f"{PLUGIN_SOURCE.relative_to(REPO_ROOT)}.  Remove a name with no such function: {dead}",
        listed != () and dead == [],
    )


def main(argv: Sequence[str]) -> int:
    """Run the test and return its exit code."""
    return testing.run(__name__.removeprefix("assay."), argv, (planted_cases, tree_cases))
