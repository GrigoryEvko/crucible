"""self-assignment — no assignment gives an object its own value.

Rule
    An assignment with the operator = whose two sides spell one access path
    gives the object its own value, and the code that the author meant does
    not run.  A frequent cause is a parameter with the name of a member, in a
    constructor or a setter, that the body assigns to itself.  The rule
    refuses:
      self-assign  an assignment `P = P` for an access path P
    An access path is one of these, after the removal of parentheses:
      * a name, with or without a namespace or a class
      * a member through `.` or `->` of an access path
      * an element of an access path, with a name, a member path or a literal
        as its index
      * a dereference `*P` of an access path.
    this->m and m are two paths, because m can name a parameter, so
    `this->m = m` is no finding.  A compound operator such as -= or ^= is no
    finding, because `x ^= x` gives zero on purpose.

    GCC has no option for this shape.  -Wself-move refuses only
    `x = std::move(x)`, and -Winit-self of -Wall refuses `int x = x;`.

What the rule does not see
      * A self-assignment through a reference or a pointer to the object,
        such as `auto& same = x; x = same;`
      * A path with a call, such as `x.part() = x.part()`, or an explicit
        call `x.operator=(x)`
      * An assignment in the replacement list of a macro

Scope
    Each C++ file of the tree.

The rule has no ledger, and each finding is an error.

Complexity: linear in the number of nodes of the files.
"""

from pathlib import PurePosixPath

from assay.core import report as check_report
from assay.guard.engines.tsast.runner import TsastContext
from assay.readers import tsast

RULE = "self-assignment"
KIND = "self-assign"
ASSIGN = "="
NAMES = frozenset({"identifier", "field_identifier", "this"})
LITERALS = frozenset({"number_literal", "char_literal"})


def first_gap_token(node: tsast.Node) -> str:
    """Return the first token of a node that is in none of its named children: `.`, `->`, `*` or `&`."""
    tokens = node.gap_tokens()
    return tokens[0] if tokens else ""


def access_path(node: tsast.Node) -> str | None:
    """Return the spelling of an access path, or None for an expression that is no access path.

    The spelling keeps `->` and `.` apart, and it keeps `this->`, so this->m and m give two paths.
    Complexity: linear in the number of nodes of the expression.
    """
    kind = node.type
    if kind in NAMES:
        return tsast.lexeme(node)
    if kind == "qualified_identifier":
        parts = tsast.qualified_parts(node)
        return None if parts is None else ("::" if parts[0] else "") + "::".join(parts[1])
    if kind == "parenthesized_expression":
        inner = tsast.non_comment_children(node)
        return access_path(inner[0]) if len(inner) == 1 else None
    if kind == "field_expression":
        receiver = node.child_by_field("argument")
        field = node.child_by_field("field")
        base = None if receiver is None else access_path(receiver)
        if base is None or field is None or field.type != "field_identifier":
            return None
        return f"{base}{first_gap_token(node)}{tsast.lexeme(field)}"
    if kind == "subscript_expression":
        receiver = node.child_by_field("argument")
        indices = node.child_by_field("indices")
        base = None if receiver is None else access_path(receiver)
        indexes = [] if indices is None else tsast.non_comment_children(indices)
        if base is None or len(indexes) != 1:
            return None
        index = tsast.lexeme(indexes[0]) if indexes[0].type in LITERALS else access_path(indexes[0])
        return None if index is None else f"{base}[{index}]"
    if kind == "pointer_expression" and first_gap_token(node) == "*":
        argument = node.child_by_field("argument")
        base = None if argument is None else access_path(argument)
        return None if base is None else f"*{base}"
    return None


def tree_findings(path: str, tree: tsast.Tree) -> list[check_report.Finding]:
    """Return one error for each assignment of an access path to itself in a tree.

    Complexity: linear in the number of nodes of the tree.
    """
    found: list[check_report.Finding] = []
    for node in tree.find("assignment_expression"):
        if tsast.operator_of(node) != ASSIGN:
            continue
        left = node.child_by_field("left")
        right = node.child_by_field("right")
        target = None if left is None else access_path(left)
        if right is None or target is None or access_path(right) != target:
            continue
        found.append(
            check_report.Finding(
                "error",
                path,
                node.line,
                RULE,
                f"an assignment gives `{target}` its own value, so the assignment does nothing.  Assign the value "
                f"that the code means, such as a parameter to the member of the same name through this->, or "
                f"remove the statement",
                KIND,
            )
        )
    return found


def findings(context: TsastContext) -> list[check_report.Finding]:
    """Give an error for each assignment of an access path to itself, in each file of the scope."""
    each = context.from_trees(
        context.scope_files(), lambda tree: tree_findings(PurePosixPath(tree.path).as_posix(), tree)
    )
    return [finding for found in each for finding in found]
