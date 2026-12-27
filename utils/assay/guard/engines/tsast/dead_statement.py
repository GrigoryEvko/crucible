"""dead-statement — no statement after a jump in the same block, the same case of a switch or the same arm.

Rule
    A container is a compound statement, the statements of one case of a
    switch, or one arm of a preprocessor conditional.  A jump is a return, a
    co_return, a break, a continue, a goto, a throw, or a call that never
    returns.  A statement after a jump in the same container never runs.  The
    rule refuses:
      after-jump  the first statement after a jump in its container, when no
                  label and no case stands between them.  The next
                  statements of the same container are the same defect, and
                  they give no more findings
    A goto can reach a label, and the switch reaches a case, so the
    statements after one of them run.  The next arm of a preprocessor
    conditional is not part of the arm of the jump.

    GCC compiles such a statement with no diagnostic.  GCC accepts the
    option -Wunreachable-code, and the option does nothing.

Calls that never return
    A call never returns when it calls one of these functions:
      * fatal, unreachable or assume_unreachable of the base, with the
        qualifier fixy or foundation::core, or with no qualifier
      * abort, exit, _Exit, quick_exit, terminate or unreachable of the
        standard library, with the qualifier std, or with no qualifier
      * abort, exit, _Exit or quick_exit of the C library at the global
        scope, __builtin_unreachable and __builtin_trap
      * a function that a declaration of the same file marks [[noreturn]] or
        [[gnu::noreturn]] outside each function body, when the call names
        the function by its plain name.
    A namespace alias of the file that names std, fixy or foundation::core
    counts as that namespace.  The rule reads no [[noreturn]] of a different
    file, because one name can name two functions in two files: a test
    declares a [[noreturn]] function finish, and a bench calls the member
    finish of a worker, which returns.

No statement
    A comment, a preprocessor line that is not a conditional, and a lone use
    of a pragma macro are no statement.  A pragma macro is a macro whose
    replacement list holds only _Pragma operators and uses of pragma macros,
    or nothing, in each of its definitions in the scope.  The end of an
    opt-out region, CRUCIBLE_END_I_KNOW_WHAT_IM_DOING of
    foundation/Quarantine.h, is a pragma macro.  A preprocessor conditional
    after a jump is a statement when its first arm holds a statement.

What the rule does not see
      * A statement after an if, a switch or a loop whose paths each jump.
        The rule reads one container, and it does not follow the flow
      * A call of a function that only a different file marks [[noreturn]],
        such as the cold abort helpers of the base headers
      * A statement in the replacement list of a macro, and a jump that a
        use of a macro holds

Scope
    Each C++ file of the tree.

The rule has no ledger, and each finding is an error.

Complexity: linear in the number of nodes of the files, plus the tokens of the macro definitions times the rounds of
the pragma macros.
"""

from collections.abc import Iterable, Sequence
from pathlib import PurePosixPath

from assay.core import report as check_report
from assay.guard.engines.tsast.runner import TsastContext
from assay.readers import tsast

RULE = "dead-statement"
KIND = "after-jump"
# The statements that leave their container, with the word of each one in a finding.
JUMPS = {
    "return_statement": "return",
    "co_return_statement": "co_return",
    "break_statement": "break",
    "continue_statement": "continue",
    "goto_statement": "goto",
    "throw_statement": "throw",
}
# The containers, with the word of each one in a finding.
CONTAINERS = {
    "compound_statement": "block",
    "case_statement": "case",
    "preproc_if": "arm",
    "preproc_ifdef": "arm",
    "preproc_else": "arm",
    "preproc_elif": "arm",
    "preproc_elifdef": "arm",
}
# The fields of a container that hold no statement of it: the value of a case, the condition and the name of a
# conditional, and the next arm of a conditional.
NOT_ITEMS = frozenset({"value", "condition", "name", "alternative"})
TARGETS = frozenset({"labeled_statement", "case_statement"})
ARMS = frozenset({"preproc_else", "preproc_elif", "preproc_elifdef"})
CONDITIONALS = frozenset({"preproc_if", "preproc_ifdef"})
NO_STATEMENTS = frozenset({"comment", "preproc_call", "preproc_def", "preproc_function_def", "preproc_include"})
PRAGMA_OPERATOR = "_Pragma"
NORETURN = "noreturn"
NORETURN_NAMESPACES = frozenset({None, "gnu"})
BODIES = frozenset({"compound_statement", "lambda_expression"})
# The declarators around the function declarator of a function that returns a reference or a pointer.
WRAPPED_DECLARATORS = frozenset({"reference_declarator", "pointer_declarator", "attributed_declarator"})
BASE_NORETURN = frozenset({"fatal", "unreachable", "assume_unreachable"})
STD_NORETURN = frozenset({"abort", "exit", "_Exit", "quick_exit", "terminate", "unreachable"})
C_NORETURN = frozenset({"abort", "exit", "_Exit", "quick_exit"})
BUILTIN_NORETURN = frozenset({"__builtin_unreachable", "__builtin_trap"})
# The functions that never return, by the namespace of the call after the namespace aliases.
NORETURN_OF: dict[tuple[str, ...], frozenset[str]] = {
    (): BASE_NORETURN | STD_NORETURN | C_NORETURN | BUILTIN_NORETURN,
    ("fixy",): BASE_NORETURN,
    ("foundation", "core"): BASE_NORETURN,
    ("std",): STD_NORETURN,
}
GLOBAL_NORETURN = C_NORETURN | BUILTIN_NORETURN
ACTION = (
    "Remove the statement.  When a lambda or a function with a deduced return type needs the statement for its type, "
    "write the return type and remove the statement"
)


def is_inside_body(node: tsast.Node, holder: tsast.Node) -> bool:
    """Return True when a function body or a lambda stands between a node and the declaration that holds it."""
    walker = node.parent
    while walker is not None and walker != holder:
        if walker.type in BODIES:
            return True
        walker = walker.parent
    return False


def declared_function(holder: tsast.Node) -> str | None:
    """Return the name of the function that a declaration or a definition declares, or None for a different entity."""
    declarator = holder.child_by_field("declarator")
    while declarator is not None and declarator.type in WRAPPED_DECLARATORS:
        declarator = declarator.child_by_field("declarator")
    if declarator is None or declarator.type != "function_declarator":
        return None
    inner = declarator.child_by_field("declarator")
    return None if inner is None else tsast.leaf_name(inner)


def file_noreturn(tree: tsast.Tree) -> frozenset[str]:
    """Return the name of each function that a declaration of the file marks [[noreturn]] outside each body.

    Complexity: linear in the attributes of the tree times the depth of their nodes.
    """
    names: set[str] = set()
    for attribute in tsast.attributes(tree):
        if attribute.name != NORETURN or attribute.namespace not in NORETURN_NAMESPACES:
            continue
        holder = attribute.node.ancestor_of_type("function_definition", "declaration", "field_declaration")
        if holder is None or is_inside_body(attribute.node, holder):
            continue
        name = declared_function(holder)
        if name is not None:
            names.add(name)
    return frozenset(names)


def is_pragma_list(tokens: Sequence[str], pragmas: set[str]) -> bool:
    """Return True when the tokens are a sequence of NAME and NAME(...), each NAME a pragma macro or _Pragma.

    Complexity: linear in the number of tokens.
    """
    index = 0
    while index < len(tokens):
        if tokens[index] not in pragmas:
            return False
        index += 1
        if index < len(tokens) and tokens[index] == "(":
            depth = 0
            while index < len(tokens):
                depth += 1 if tokens[index] == "(" else -1 if tokens[index] == ")" else 0
                index += 1
                if depth == 0:
                    break
    return True


def macros_of(tree: tsast.Tree) -> list[tuple[str, list[str]]]:
    """Return the name and the tokens of each macro definition of a tree.  Complexity: linear in the tree."""
    found: list[tuple[str, list[str]]] = []
    for define in tree.find("preproc_def", "preproc_function_def"):
        name = define.child_by_field("name")
        if name is not None:
            value = define.child_by_field("value")
            tokens = [] if value is None else [token.text for token in tsast.pp_tokens(value.text)]
            found.append((tsast.lexeme(name), tokens))
    return found


def pragma_macros(defined: Iterable[tuple[str, list[str]]]) -> frozenset[str]:
    """Return each macro whose definitions hold only _Pragma operators and pragma macros, or nothing.

    A definition can use a different pragma macro, so the set grows until a round adds no macro.  Complexity: linear
    in the tokens of the definitions, times the number of rounds.

    Args:
        defined: The macros_of() of each tree
    """
    definitions: dict[str, list[list[str]]] = {}
    for name, tokens in defined:
        definitions.setdefault(name, []).append(tokens)
    found = {PRAGMA_OPERATOR}
    is_growing = True
    while is_growing:
        is_growing = False
        for macro, bodies in definitions.items():
            if macro not in found and all(is_pragma_list(tokens, found) for tokens in bodies):
                found.add(macro)
                is_growing = True
    found.discard(PRAGMA_OPERATOR)
    return frozenset(found)


def is_pragma_use(item: tsast.Node, pragmas: frozenset[str]) -> bool:
    """Return True for a lone use of a pragma macro: NAME or NAME(...), with or without a semicolon."""
    node: tsast.Node | None = item
    if item.type == "expression_statement":
        inner = tsast.non_comment_children(item)
        node = inner[0] if len(inner) == 1 else None
    if node is not None and node.type == "call_expression":
        node = node.child_by_field("function")
    if node is not None and node.type == "macro_invocation":
        node = node.child_by_field("name")
    return node is not None and node.type == "identifier" and tsast.lexeme(node) in pragmas


def items_of(container: tsast.Node) -> list[tsast.Node]:
    """Return the statements of a container in their sequence, with no comment and no part of NOT_ITEMS."""
    return [child for child in tsast.non_comment_children(container) if child.field not in NOT_ITEMS]


def holds_statement(conditional: tsast.Node, pragmas: frozenset[str]) -> bool:
    """Return True when the first arm of a preprocessor conditional holds a statement."""
    return any(
        item.type not in NO_STATEMENTS and item.type not in ARMS and not is_pragma_use(item, pragmas)
        for item in items_of(conditional)
    )


def never_returns(call: tsast.Node, noreturn: frozenset[str], aliases: Sequence[tsast.NamespaceAlias]) -> str | None:
    """Return the name of the function of a call that never returns, or None for a different call."""
    function = call.child_by_field("function")
    parts = None if function is None else tsast.qualified_parts(function)
    if function is None or parts is None:
        return None
    is_global, names = parts
    name = names[-1]
    if function.type == "identifier" and name in noreturn:
        return name
    if is_global and len(names) == 1:
        return name if name in GLOBAL_NORETURN else None
    qualifier = tsast.resolve_namespace(names[:-1], call, aliases, is_global=is_global)
    return name if name in NORETURN_OF.get(qualifier, frozenset()) else None


def jump_of(item: tsast.Node, noreturn: frozenset[str], aliases: Sequence[tsast.NamespaceAlias]) -> str | None:
    """Return the word of a jump statement, or None for a statement that can go on to the next statement."""
    if item.type in JUMPS:
        return JUMPS[item.type]
    if item.type != "expression_statement":
        return None
    inner = tsast.non_comment_children(item)
    if len(inner) != 1:
        return None
    if inner[0].type == "throw_expression":
        return "throw"
    if inner[0].type != "call_expression":
        return None
    name = never_returns(inner[0], noreturn, aliases)
    return None if name is None else f"call of {name}"


def tree_findings(path: str, tree: tsast.Tree, pragmas: frozenset[str]) -> list[check_report.Finding]:
    """Return one error for the first statement after each jump of each container of a tree.

    Complexity: linear in the number of nodes of the tree.
    """
    noreturn = file_noreturn(tree)
    aliases = tsast.namespace_aliases(tree)
    found: list[check_report.Finding] = []
    for container in tree.find(*CONTAINERS):
        items = items_of(container)
        for index, item in enumerate(items):
            jump = jump_of(item, noreturn, aliases)
            if jump is None:
                continue
            for after in items[index + 1 :]:
                if after.type in NO_STATEMENTS or is_pragma_use(after, pragmas):
                    continue
                if after.type in TARGETS or after.type in ARMS:
                    break
                if after.type in CONDITIONALS and not holds_statement(after, pragmas):
                    continue
                found.append(
                    check_report.Finding(
                        "error",
                        path,
                        after.line,
                        RULE,
                        f"a statement after the {jump} at line {item.line} in the same "
                        f"{CONTAINERS[container.type]}: it never runs.  {ACTION}",
                        KIND,
                    )
                )
                break
    return found


def findings(context: TsastContext) -> list[check_report.Finding]:
    """Give an error for the first statement after each jump in the same container, in each file of the scope."""
    paths = context.scope_files()
    pragmas = pragma_macros(macro for each in context.from_trees(paths, macros_of) for macro in each)
    each = context.from_trees(paths, lambda tree: tree_findings(PurePosixPath(tree.path).as_posix(), tree, pragmas))
    return sorted((finding for found in each for finding in found), key=lambda item: (item.path, item.line))
