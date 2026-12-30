"""Count the members of the libraries that own a block of the heap and do not say when it ends.

usage: check_member_words.py SOURCE_ROOT

Words
    A member that owns a block says when the block ends, with one of three words
    as the place of its type: WithHolder, UntilReplaced or HandedOn (the owner of
    a member of foundation/core/Storage.h).  A member with no word is handed on,
    and nothing at the member shows it.  The check counts such members of
    include/, src/ and vessel/, and the count must be MEMBERS_WITH_NO_WORD.  A
    lower count fails too, so the number always tells how many members are left.

Silent member
    A data member, a base class, or an alias in a class, is silent when its type
    names an owner of OWNERS by value with no word, also inside of an Option, a
    Record or a different wrapper.  Each name of one declaration counts.  The
    place Alloc is no word, although HandedOn is a second name of it.  An owner
    behind a borrow, such as a Ref, belongs to somebody else.  An owner in a
    Keyed never moves, so it needs no word.

Place that the check cannot read
    The check reads the text of a type and resolves no name.  So it stops, and
    names the place, for each of these in a class that KNOWN_TYPES does not list:
      - an owner whose place is a different name, such as a parameter or an alias
      - a data member with the type of a decltype, and an alias of a decltype that
        calls the mint of an owner
      - a macro call or a macro body that names an owner with no word
      - a file that does not parse

Report
    The check names the silent members in the files that the branch changes, and
    each silent member when git gives no such file.

Limits
    A member whose type is an alias at namespace scope, an alias of a different
    class or a type parameter does not count: the text of the member names no
    owner.

Complexity: linear in the nodes of the parsed files.
"""

import re
import sys
from collections.abc import Iterator, Sequence
from pathlib import Path
from typing import NamedTuple

ROOT = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "utils"))
from assay.core import git  # noqa: E402
from assay.readers import tsast  # noqa: E402

# The count of the silent members.
MEMBERS_WITH_NO_WORD = 116

# Each owner of a block of the heap that can move, with the position of its place, or None
# for an owner whose plain name has no place.
OWNERS: dict[str, int | None] = {
    "Box": 1, "HeapArray": 1, "MaskedArray": 1, "SegmentList": 1, "SlotMap": 4, "SmallList": 2, "HeapBitSet": 1,
    "AlignedBytes": 1, "AnyAlignedBytes": 1, "SwissTableBuffer": 1, "HeapColumnsOf": 0, "HeapTextOf": 0, "GrowTextOf": 0,
    "HeapColumns": None, "HeapText": None, "GrowText": None,
}  # fmt: skip
# The names that a place can have, besides Alloc.  The block of a HeapPlace ends with its scope.
STATED_PLACES = frozenset({"WithHolder", "UntilReplaced", "HandedOn", "HeapPlace"})
# The templates whose argument is no owner that the member must say something about.  The
# last two are the bases of an owner class, and their argument is the class itself.
QUIET = ("Ref", "RefMut", "View", "ViewMut", "Link", "BoxWord", "BoxCell", "CallRef", "Keyed", "OwnerCore", "RunReadVerbs")
# The types that a person resolved, by the file and the text of the type, with the reason
# that the member needs no word.  A row that no member uses is an error.
KNOWN_TYPES: dict[tuple[str, str], str] = {
    ("include/foundation/core/Walk.h", "decltype(std::declval<Inner const&>().begin_())"): "a cursor owns nothing",
    ("include/foundation/core/Walk.h", "decltype(std::declval<Inner const&>().end_())"): "a cursor owns nothing",
    ("include/foundation/reflect/Refusal.h", "decltype(sizeof(0))"): "a count owns nothing",
    ("include/foundation/AlignedBytes.h", "AlignedBytes<Align, Place>"): "a KeyedBytes never moves",
    ("include/foundation/core/LiveList.h", "SegmentList<T, Place>"): "a LiveList never moves",
    ("include/fixy/os/Fs.h", "::foundation::core::HeapArray<std::byte, Marker>"): "a RebuiltLog is a result of one function",
}
# The macro that writes the doors of an owner class.  It writes no member.
DOOR_MACRO = "CRUCIBLE_OWNER_OF_A_MEMBER"
ROOTS = ("include/", "src/", "vessel/")

NAME = r"(?<![A-Za-z0-9_~])(?:(?:::)?[A-Za-z_][A-Za-z0-9_]*::)*"
OWNER = re.compile(NAME + r"(" + "|".join(OWNERS) + r")(?![A-Za-z0-9_:])")
QUIET_TEMPLATE = re.compile(NAME + r"(?:" + "|".join(QUIET) + r")\s*<")
COMMENT_OR_TEXT = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', re.DOTALL)
# A decltype of the mint of an owner, which gives an owner with no word.
OWNER_MINT = re.compile(r"decltype.*\b(?:freeze|mint_\w*(?:box|array|list|map|bit_set|columns|text|bytes|table)\w*)\s*[<(]", re.DOTALL)
CLASS_SPECIFIERS = ("class_specifier", "struct_specifier", "union_specifier", "enum_specifier")
# The nodes of a class body that hold members of the class.
MEMBER_HOLDERS = ("preproc_if", "preproc_ifdef", "preproc_elif", "preproc_elifdef", "preproc_else", "template_declaration")
WORDS_TEXT = (
    "Give the member one of the three words of foundation/core/Storage.h as the place of its type:\n"
    "  WithHolder     the block ends when the object around the member ends, and no code moves it out\n"
    "  UntilReplaced  the same, but an assignment can put a new block in its place\n"
    "  HandedOn       a function moves the owner out of the member"
)


class Finding(NamedTuple):
    """One place in a class: its file, its line, its text, and the reason when the check cannot read it."""

    path: str
    line: int
    text: str
    unread: str | None


def arguments_at(text: str, start: int) -> tuple[list[str], int]:
    """Return the template arguments after the bracket at start, and the position after the closing bracket.

    A sign < or > inside of round, square or curly brackets is no bracket.
    """
    closing = {"(": ")", "[": "]", "{": "}", "<": ">"}
    arguments, open_brackets, first, at = [], [">"], start + 1, start + 1
    while at < len(text) and open_brackets:
        sign = text[at]
        if sign == open_brackets[-1]:
            open_brackets.pop()
        elif sign in "([{" or (sign == "<" and open_brackets[-1] == ">"):
            open_brackets.append(closing[sign])
        if not open_brackets or (sign == "," and len(open_brackets) == 1):
            arguments.append(text[first:at].strip())
            first = at + 1
        at += 1
    return arguments, at


def judge(text: str, kind: str) -> tuple[bool, str | None]:
    """Return if a type names an owner by value with no word, and the reason when the text does not tell it."""
    text = COMMENT_OR_TEXT.sub(" ", text)
    if "decltype" in text if kind == "a member" else OWNER_MINT.search(text) is not None:
        return False, "a decltype gives the type"
    while (quiet := QUIET_TEMPLATE.search(text)) is not None:
        text = text[: quiet.start()] + " " + text[arguments_at(text, quiet.end() - 1)[1] :]
    unread = None
    for found in OWNER.finditer(text):
        position = OWNERS[found[1]]
        if position is None:
            return True, None
        bracket = found.end() + len(text[found.end() :]) - len(text[found.end() :].lstrip())
        if text[bracket : bracket + 1] != "<":
            continue
        arguments, end = arguments_at(text, bracket)
        if text[end:].lstrip().startswith("::"):
            continue
        place = arguments[position].split("<")[0].split("::")[-1].strip() if len(arguments) > position else "Alloc"
        if place == "Alloc":
            return True, None
        if place not in STATED_PLACES:
            unread = f"the place {place} of the {found[1]} is no word"
    return False, unread


def count_owners(member: tsast.Node) -> int:
    """Return the count of the objects or aliases of one declaration that hold the type of it by value."""
    if member.type == "alias_declaration":
        return 1
    if any(child.type == "storage_class_specifier" and child.text == "static" for child in member.children):
        return 0
    holders = [child for child in member.children if child.field == "declarator"]
    return sum(
        holder.type not in ("pointer_declarator", "reference_declarator", "function_declarator")
        and next(iter(holder.descendants("function_declarator")), None) is None
        for holder in holders
    )


def members_in(holder: tsast.Node) -> Iterator[tsast.Node]:
    """Yield each member, alias and macro call of a class body, also inside of an #if and of a template."""
    for child in holder.children:
        if child.type in MEMBER_HOLDERS:
            yield from members_in(child)
        elif child.type in ("field_declaration", "alias_declaration", "type_definition", "macro_invocation"):
            yield child


def typed_places_of(tree: tsast.Tree) -> Iterator[tuple[tsast.Node, str, int, str]]:
    """Yield each place of a class that can hold an owner: its node, the text of its type, its count and its kind."""
    for body in tree.find("field_declaration_list"):
        for member in members_in(body):
            if member.type == "macro_invocation":
                name = member.child_by_field("name")
                if name is None or name.text != DOOR_MACRO:
                    yield member, member.text, 1, "a macro call"
                continue
            kind = member.child_by_field("type")
            if kind is not None and kind.type not in CLASS_SPECIFIERS:
                yield member, kind.text, count_owners(member), "a member" if member.type == "field_declaration" else "an alias"
    for bases in tree.find("base_class_clause"):
        for base in bases.children:
            yield base, base.text, 1, "a base"


def findings_of(trees: Sequence[tsast.Tree]) -> Iterator[Finding]:
    """Yield each silent member of the trees, and each place that the check cannot read."""
    for tree in trees:
        if (error := tsast.first_error(tree)) is not None:
            yield Finding(str(tree.path), error[0], error[1], "the file does not parse")
        for node, text, count, kind in typed_places_of(tree):
            if count == 0 or (str(tree.path), text) in KNOWN_TYPES:
                continue
            is_silent, unread = judge(text, kind)
            if is_silent and kind == "a macro call":
                is_silent, unread = False, "a macro can write a member"
            if is_silent or unread is not None:
                shown = " ".join(node.text.split())[:120]
                yield from [Finding(str(tree.path), node.line, shown, unread)] * (1 if unread is not None else count)
    for body in tsast.macro_bodies(trees):
        name = body.define.child_by_field("name")
        text = body.define.text.replace("\\\n", "\n")
        if (name is None or name.text != DOOR_MACRO) and judge(text, "a macro body") != (False, None):
            shown = " ".join(text.split())[:120]
            yield Finding(str(body.define.tree.path), body.define.line, shown, "a macro can write a member")


# Each shape of a class, with the count of its silent members, or None when the check must stop.
CASES: dict[str, int | None] = {
    "struct A { Box<int> b; };": 1,
    "struct A { ::fixy::Option<::fixy::Box<State>> b; };": 1,
    "struct A { HeapArray<Pair<int, char>, core::Alloc, 64> b; };": 1,
    "struct A { Record<HeapArray<Ts>...> b; };": 1,
    "struct A { ::fixy::SlotMap<Lease, Slots, Tag> b; };": 1,
    "struct A { Tagged<::fixy::HeapText, Source> b; ::fixy::HeapColumns<int, char> c; };": 2,
    "struct A { HeapTextOf<Alloc> b; HeapColumnsOf<core::Alloc, int, char> c; };": 2,
    "struct A { Box<int> first, second, *third; };": 2,
    "struct A {\n#if defined(X)\n    Box<int> b;\n#else\n    Box<char> b;\n#endif\n};": 2,
    "struct A { typedef Box<int> Row; };": 1,
    "struct A { template <class T> using Row = Box<T>; };": 1,
    "struct A { using Row = Box<int>; };": 1,
    "struct A : Holds<Box<int>> { };": 1,
    "struct A { struct B { Box<int> b; } b; };": 1,
    "void f() { struct A { Box<int> b[4]; }; }": 1,
    "struct A { [[no_unique_address]] mutable Box<int> b = [](int x) { return mint(x); }(3); };": 1,
    "struct A { Box<int /* , WithHolder */> b; };": 1,
    "struct A { HeapArray<int, Alloc, (sizeof(int) > 4 ? 8 : 4)> b; };": 1,
    "struct A { HeapArray<int, WithHolder, (sizeof(int) > 4 ? 8 : 4)> b; };": 0,
    "struct A { Box<int, WithHolder> b; HeapArray<Pair<int, char>, ::fixy::UntilReplaced, 64> c; };": 0,
    "struct A { HeapTextOf<HandedOn> b; Box<int, HeapPlace<Brand>> c; FixedHeapArray<int, 4> d; int e; };": 0,
    "struct A { SlotMap<int, Slots, Tag, std::uint32_t, WithHolder> b; };": 0,
    "struct A { Ref<Box<int>> b; Keyed<MaskedArray<Slot>, Brand> c; Box<int>& d; };": 0,
    "struct A { Box<int> make(int x); static Box<int> shared; };": 0,
    "class A : public OwnerCore<State, Box<int>> { CRUCIBLE_OWNER_OF_A_MEMBER(Box, Box<T>); };": 0,
    "template <class P> struct A { Box<int, P> b; };": None,
    "using Mine = Alloc; struct A { Box<int, Mine> b; };": None,
    "struct A { decltype(mint_box<int>(kAlloc)) b; };": None,
    "struct A { decltype(make()) b; };": None,
    "struct A { using Row = decltype(core::mint_heap_array<int>(kAlloc, count, 0)); };": None,
    "struct A { using Row = decltype(Value); using Word = typename HeapArray<int, Place>::element_type; };": 0,
    "#define FIELD(T, n) T n\nstruct A { FIELD(Box<int>, b); };": None,
    "#define ROW Box<int> row;\nstruct A { ROW };": None,
    "struct A { int x = ; ) Box<int> b; Box<char> c; };": None,
}


def check_reader() -> None:
    """Refuse a reader that gives a wrong answer for a shape of CASES."""
    trees = tsast.parse_texts([(f"case {index}", text) for index, text in enumerate(CASES)])
    for (text, count), tree in zip(CASES.items(), trees, strict=True):
        found = list(findings_of([tree]))
        answer = None if any(row.unread is not None for row in found) else len(found)
        if answer != count:
            sys.exit(f"the reader of the words gives {answer} and not {count} for: {text}")


def changed_files() -> set[str]:
    """Return the files that differ from the main of the repository, or no file when git gives none."""
    base = git.change_base(ROOT)
    return set(git.changed_files(ROOT, base)) if base is not None else set()


def main() -> int:
    """Count the silent members.  Fail for a place that the check cannot read, and for each other count than the stated one."""
    check_reader()
    paths = [path for path in tsast.tracked_files(ROOT) if path.startswith(ROOTS) and tsast.is_in_cpp_scope(path)]
    if not paths:
        sys.exit(f"git gives no file of {', '.join(ROOTS)} at {ROOT}, so there is no member to count")
    trees = list(tsast.parse_files(ROOT, paths))
    used = {(str(tree.path), text) for tree in trees for _, text, _, _ in typed_places_of(tree)}
    for path, text in KNOWN_TYPES.keys() - used:
        sys.exit(f"{path}: error: no member has the type {text} any more, so remove its row of KNOWN_TYPES")
    findings = list(findings_of(trees))
    unread = [row for row in findings if row.unread is not None]
    for row in unread:
        print(f"{row.path}:{row.line}: error: the check cannot read this place, because {row.unread}: {row.text}")
    if unread:
        print(f"Name the owner in the type of the member, with its word.\n{WORDS_TEXT}")
        return 1
    print(f"{len(findings)} members own a block and have no word, and MEMBERS_WITH_NO_WORD is {MEMBERS_WITH_NO_WORD}")
    if len(findings) < MEMBERS_WITH_NO_WORD:
        print(f"error: fewer members have no word now.  Write MEMBERS_WITH_NO_WORD = {len(findings)} in {Path(__file__).name}")
        return 1
    if len(findings) == MEMBERS_WITH_NO_WORD:
        return 0
    changed = changed_files()
    for row in [row for row in findings if row.path in changed] or findings:
        print(f"{row.path}:{row.line}: error: this member owns a block and does not say when it ends: {row.text}")
    print(f"{WORDS_TEXT}\nThe count must be {MEMBERS_WITH_NO_WORD} again, so the number in {Path(__file__).name} does not go up.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
