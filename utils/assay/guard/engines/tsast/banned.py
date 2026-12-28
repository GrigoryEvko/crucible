"""banned — no reserve call on a std container, no file stream or process start, no reinterpret_cast or const_cast,
no line directive, no pragma that stops a warning that carries a fact, no attribute gnu::const, no static_cast from a
pointer to void to a pointer of a type that is no byte type.

Nine kinds
    vector-reserve  misc/GUIDE.md section IV bans `std::vector::reserve`.  The
                    kind reads each call with a member access named `reserve`
                    as its callee: `v.reserve(n)`, `p->reserve(n)`,
                    `v.Base::reserve(n)` and `v.template reserve<T>(n)`.  It
                    refuses the call when the receiver has a std type.  It
                    also refuses the call when the parse tree does not show
                    the type of the receiver (the receiver types).  It reads
                    include/, src/ and bench/.
    file-stream     A runtime directory of `RUNTIME_DIRECTORIES` opens a file
                    only through `fixy::fs::mint_file` or
                    `fixy::fs::mint_file_at`.  The kind reads each name of a
                    C++ file stream or file buffer (`FILE_STREAMS`), with or
                    without a namespace before it.  It also reads each
                    `#include <fstream>`.  A member name does not count.
    process-start   CLAUDE.md, "New code uses the base", bans a raw process
                    start in production code: outside the base no line calls
                    the C library, and only the door files include a system
                    header.  The child holds no Permission and no effect row.  The kind reads each reference to a C
                    library function that makes a process, replaces its image
                    or reaps a child.  Examples are `fork`, `clone`, the exec
                    family, `posix_spawn`, `system`, `popen` and the wait
                    family.  It also reads each system call number of the same
                    kernel entries, such as `SYS_clone` and `__NR_execve`.  A
                    reference is a name in an expression or a template
                    argument.  Before the name, the source has no namespace,
                    or `::`, or std, or a namespace alias of std.  The kind
                    then finds a call, an address, a function pointer and a
                    `using` declaration.  It does not find a member, the name
                    of a declaration or an enumerator, or a name after a
                    different namespace or a class.  It reads include/, src/
                    and vessel/, less the kernel dump of
                    include/crucible/perf/bpf/.
    reinterpret-cast
                    misc/GUIDE.md section III bans `reinterpret_cast`.  Use
                    `std::bit_cast` with the limits of section IV for a copy
                    of the bits of a value, and `std::start_lifetime_as` for
                    the objects of an arena.  The tree of a cast does not
                    keep the keyword as a node, and GCC gives a warning only
                    for a cast from one pointer type to a different pointer
                    type.  Thus, the kind reads each identifier token spelled
                    `reinterpret_cast`.  The word is a keyword and has no
                    other use.  A comment, a string literal and a raw string
                    are nodes of their own, and they give no incorrect
                    finding.  The kind finds a cast on more than one line,
                    and a cast with a space before its `<`.  It reads
                    include/, src/ and vessel/.
    const-cast      CLAUDE.md section 3 bans `const_cast`.  A const_cast of
                    a pointer to const bytes gives a pointer that can write
                    the bytes of the object, and the view of bytes of the
                    quarantine plugin reads such a pointer only in the
                    expression that converts the pointer to the object
                    (utils/tools/quarantine/library.cpp, the byte views).
                    The kind reads each identifier token spelled
                    `const_cast`, as reinterpret-cast reads its keyword, in
                    include/, src/ and vessel/.
    line-directive  A `#line` directive or a GNU line marker, such as
                    `# 12 "include/fixy/atoms/Os.h"`, changes the file that
                    the compiler gives each declaration after it.  The
                    concept IsAtom of fixy/Atom.h reads that file through
                    source_location_of: the seal of an atom family must be in
                    the header of the family, and each atom must be in the
                    file of its seal.  A directive that names a family header
                    forges that seal check, and no property of a type can
                    refuse it.  The kind reads the preprocessing tokens of
                    each preprocessor directive of the parse tree.  It refuses
                    a directive whose name after `#` or `%:` is `line` or a
                    number, also with a line splice in the name or a comment
                    before it.  A comment and a string literal are nodes of
                    their own, so a text `#line` in them gives no finding.  A
                    macro body cannot hold a directive.  The kind reads each
                    C++ file of the tree, also under test/, bench/ and fuzz/.
                    A file that the build writes is not in the tree, and the
                    rule does not read it.
    warning-off     The build makes each warning an error.  The C++ surface
                    counts on some warnings in place of a check of the
                    quarantine plugin: -Wattributes, the conversion family
                    (-Wconversion, -Wsign-conversion, -Wfloat-conversion) and
                    the dangling family (-Wdangling-pointer,
                    -Wdangling-reference, -Wreturn-local-addr), and the groups
                    -Wall and -Wextra that turn on some of them
                    (WARNING_OPTIONS).  A diagnostic pragma can stop such a
                    warning, or make it less than an error, so the kind
                    refuses each spelling of it:
                      * `GCC diagnostic ignored` or `GCC diagnostic warning`
                        with an option of the set, after `#pragma` or in the
                        argument of a macro that makes a pragma
                      * `GCC diagnostic ignored_attributes`, which stops
                        -Wattributes for the attributes of a namespace
                      * a _Pragma whose string is such a pragma
                      * a _Pragma whose operand is no string literal, such as
                        `_Pragma(#text)`, because the rule cannot read the
                        pragma that it makes.
                    The actions error, push and pop stay free.  The kind
                    reads the preprocessing tokens of the whole file, so each
                    arm of a preprocessor conditional and each macro body
                    counts.  A comment and a string literal that is no
                    operand of _Pragma give no finding.  It reads each C++
                    file of the tree, as line-directive does.  The rule
                    no-warning-off of the build engine refuses a flag of a
                    compile that stops such a warning, and the quarantine
                    plugin refuses `#pragma GCC system_header` in a file of
                    the tree.
    const-attribute The attribute const of GCC states that a function reads
                    no memory.  GCC does not test the statement.  When a
                    function with the attribute reads memory, also through a
                    reference or a pointer parameter, GCC can drop a store
                    before the call or give the result of an earlier call.
                    The attribute gnu::pure states that the function writes
                    no memory, and it is the correct word for such a
                    function.  The kind refuses each spelling of the
                    attribute: `[[gnu::const]]`, `[[using gnu: const]]` and
                    `__attribute__((const))`, with other attributes in the
                    list or not, and with the underscores that GCC accepts
                    around each name.  It reads the preprocessing tokens of
                    the whole file, as warning-off does, so a comment and a
                    string literal give no finding.  It reads each C++ file
                    of the tree, as line-directive does.
    cast-from-void  A static_cast from a pointer to void to a pointer to a
                    type that is no byte type.  A read through the result is
                    undefined when the object has a different type, and GCC
                    has no sanitizer of the type rules.  A capture gate of
                    the base reads the type of each capture, so a cast
                    through void also reaches an object that the gate refuses
                    by its type.  The byte types are char, unsigned char,
                    std::byte, std::uint8_t and uint8_t (glibc defines the
                    last two as unsigned char), a type with the attribute
                    gnu::may_alias, and an array of one of them.  The kind
                    reads the target through the type aliases of the scopes
                    around the cast and of the files of the kind, and through
                    std::conditional_t when its two arms have one shape.  A
                    target with no pointer, such as a reference or a template
                    parameter, is no site.  The kind refuses the cast when the
                    operand is a pointer to void, and when the parse tree does
                    not show the type of the operand (the operand rules).  It
                    reads each C++ file of the tree, also under test/, bench/
                    and examples/, but no file under utils/: the quarantine
                    plugin there is code of the GCC host with the C callback
                    ABI of GCC.
    The rule quarantine counts the calls of the first three kinds in a
    quarantined file that a counted configuration compiles.  But its ledger
    admits each count of the tree, it gives a reserve call no kind of its
    own, and no counted configuration compiles vessel/torch.  For these three
    reasons, this rule also reads the quarantined files of its scope.

Refused kinds
    No ledger row admits a cast of the two keywords, a line directive or an
    attribute const.  REFUSED_KINDS names the kinds reinterpret-cast,
    const-cast, line-directive and const-attribute
    (assay.guard.engines.meta.runner, the refused kinds), so a row of such a
    kind admits no finding, and a write
    of the rule refuses each such site.  A row of each other kind admits its
    sites.

Macro bodies
    The rule reads the parse of each macro body (`tsast.macro_bodies`) with
    the same node rules.  In a body, the name of a declaration also counts
    for process-start, because a use site completes a body such as
    `macro_name fork`.  A namespace alias of std comes from the file that
    holds the `#define`.  When a body does not parse, for example a body with
    `#` or `##`, the rule reads its preprocessing tokens.  A reserve then
    counts after a `.` or `->` and before `(` or `<`.  A file stream counts
    when no `.` or `->` is before it.  A name of a process start counts only
    when no `.` or `->` and no namespace other than std or an alias of std is
    before it.  Each token `reinterpret_cast` and `const_cast` counts.  A
    token `static_cast` counts for cast-from-void when the tokens of its
    target end with `*` and do not spell void or a byte type behind one
    pointer, because the tokens do not show the operand.

Operand rules
    The kind cast-from-void reads the operand of a cast with no parentheses
    around it:
      * An address, this, nullptr, a literal and a sum of a pointer and a
        number are no pointer to void.  A call of addressof is an address.
      * A cast to a type gives that type.
      * A name or this->name gives the type of its declaration, as the
        receiver types find it.  A declaration of the type void declares a
        pointer to void.  A type of a header outside the tree is no pointer
        to void.
      * A call gives the result of the function: the result of a function of
        C, of POSIX or of GCC that gives a pointer to void (VOID_RESULTS), or
        the result of each declaration of a function with the name.
      * A member access other than this->name gives the type of each data
        member with the name.
    The declarations that the kind reads are the declarations of the file of
    the cast and of each header that it reads, because a source file sees
    only its own declarations and the headers that it includes.  The
    declarations of a name with different types, a template parameter, auto,
    a read through a pointer and each other expression do not show the type.

Receiver types
    The receiver of a reserve call is a name, a name in parentheses, or
    `this->name`.  The rule finds the declaration of the name in the scopes
    around the call, from the innermost scope out:
      * A local variable before the call, also in the head of a for, if,
        while or switch statement
      * A parameter of the function, of the lambda or of the catch clause
      * A data member of the class of the member function.  For a member
        function with its body out of its class, the class comes from the
        files that the rule reads.
      * A variable at namespace scope before the call, in the same file.
    The rule reads the declared type through the type aliases and the
    typedefs of the scopes around the declaration.  It also reads the aliases
    and the classes that the files of the kind declare.  A name in namespace
    std, or in a namespace alias of std, is a std type.  A name with no
    namespace before it is a std type too when a `using` declaration or a
    `using` directive of std applies to it.  The rule refuses the call when
    the parse tree does not show the type.  These cases do not show it: a
    receiver of a different shape, a name with no declaration in these
    scopes, a `structured binding`, an init-capture, `auto`, `decltype`, a
    template parameter, and a type name that no file of the kind declares.
    The rule refuses a type name that has an alias to a std type and a class
    of the same name.  The message of each refused call gives its case.

What the rule cannot see
    A name that a macro makes with `##`, a system call number that the source
    writes as a literal, and a call through a namespace of a different file
    that holds a `using` directive of std.  For cast-from-void: an alias of
    a pointer to void in a header outside the tree, a function or a data
    member that a header outside the tree declares with the name of a
    declaration of the tree, a cast to a template parameter with no `*`, and
    a functional cast.  The warning -Wold-style-cast refuses a cast of C.
    For const-attribute: an attribute whose name or namespace a macro gives,
    as its body or as its argument.
    For warning-off, two routes stay open by intent, because each one needs
    an author who builds it on purpose:
      * a pragma whose words a macro joins with `##`
      * a wrapper script of the compiler outside the build files, which can
        add a flag that no compile database shows.

Entity
    The entity of a finding is `HOLDER: CALLEE` for vector-reserve,
    `HOLDER: NAME` for file-stream and process-start, and
    `HOLDER: reinterpret_cast<TYPE>` for reinterpret-cast,
    `HOLDER: const_cast<TYPE>` for const-cast and
    `HOLDER: static_cast<TYPE>` for cast-from-void, with the spelling of the
    source (`tsast.spelled()`).  It is `HOLDER: DIRECTIVE` for
    line-directive, with the preprocessing tokens of the directive, and
    `HOLDER: PRAGMA` for warning-off, with the tokens of the diagnostic
    pragma or `_Pragma(OPERAND)`.  It is `HOLDER: ATTRIBUTE` for
    const-attribute, with the tokens of the namespace or of the keyword and
    the name of the attribute.  An
    include of `<fstream>` has the
    name `#include <fstream>`.  When the tree shows no target type of a cast,
    as in a body that does not parse, the entity has the keyword of the cast
    alone.  HOLDER is the signature of the function that holds the site
    (`tsast.function_signature`).  For a site in no function, HOLDER is the
    scope of the site: the names of its namespaces and its classes.  For a
    site in a macro body, HOLDER is `#define NAME`.

Scope
    The scope of the registry is tracked: each C++ file of the tree
    (assay.guard.engines.tsast.runner, the scope).  The kinds line-directive,
    warning-off and const-attribute read each file of that scope.  The kind
    cast-from-void reads each file of that scope less the files under utils/.
    Each other kind reads the files in its directories, less each directory
    test, examples, third_party, external and vendor.  The rule keeps only the
    trees of those files, and it reads the macro bodies of those files only.

Complexity: linear in the bytes of the scope and of its macro bodies, plus a walk of the scopes around each reserve call
and each cast to a pointer, and one pass over the declarations of the files of cast-from-void when a cast needs them.
"""

import enum
import functools
import re
from collections import defaultdict
from collections.abc import Iterator, Sequence
from dataclasses import dataclass
from pathlib import PurePosixPath
from typing import Self

from assay.core import report as check_report
from assay.guard.engines.tsast.runner import TsastContext, has_directory, in_batches
from assay.readers import tsast

RULE = "banned"
RESERVE_KIND = "vector-reserve"
STREAM_KIND = "file-stream"
START_KIND = "process-start"
CAST_KIND = "reinterpret-cast"
CONST_CAST_KIND = "const-cast"
LINE_KIND = "line-directive"
WARNING_KIND = "warning-off"
CONST_ATTRIBUTE_KIND = "const-attribute"
VOID_CAST_KIND = "cast-from-void"
VOID_CAST_KEYWORD = "static_cast"
# The byte types: a pointer to one of them reads the bytes of each object.  glibc defines std::uint8_t and uint8_t
# as unsigned char on each platform of the tree.
BYTE_PRIMITIVES = frozenset({"char"})
BYTE_SIZED = frozenset({"unsigned char"})
BYTE_STD_NAMES = frozenset({"byte", "uint8_t"})
BYTE_GLOBAL_NAMES = frozenset({"uint8_t"})
# The attribute of GCC that lets a type read each object, as a byte type does (tsast.attribute_names).
MAY_ALIAS = frozenset({"gnu::may_alias", "gnu::__may_alias__"})
# The alias template of std that names one of its two type arguments.
CONDITIONAL_NAMES = frozenset({"conditional_t"})
# The functions of C, of POSIX and of GCC that give a pointer to void, by their last name.
VOID_RESULTS = frozenset(
    {
        "malloc",
        "calloc",
        "realloc",
        "aligned_alloc",
        "memcpy",
        "memmove",
        "memset",
        "memchr",
        "mmap",
        "mremap",
        "dlsym",
        "bsearch",
        "operator new",
        "operator new[]",
        "__builtin_malloc",
        "__builtin_calloc",
        "__builtin_realloc",
        "__builtin_aligned_alloc",
        "__builtin_alloca",
        "__builtin_alloca_with_align",
        "__builtin_memcpy",
        "__builtin_memmove",
        "__builtin_memset",
        "__builtin_memchr",
        "__builtin_assume_aligned",
    }
)
# The functions that give the address of their argument, which is no pointer to void.
ADDRESS_RESULTS = frozenset({"addressof", "__builtin_addressof"})
# The directory that the kind cast-from-void does not read: the tools of the tree, such as the quarantine plugin,
# which is code of the GCC host with the C callback ABI of GCC.
VOID_CAST_EXCLUDED = ("utils/",)
# The suffixes of a header: a file that other files include, so its declarations go into the shared index.
HEADER_SUFFIXES = frozenset({".h", ".hpp"})
# The targets behind one pointer that a static_cast of an unparsed macro body can name, as its tokens spell them:
# void and the byte types.
TOKEN_UNREAD_TARGETS = frozenset(
    {"void", "char", "unsigned char", "byte", "uint8_t", "std::byte", "::std::byte", "std::uint8_t", "::std::uint8_t"}
)
# The kinds that no ledger row admits (the refused kinds).
REFUSED_KINDS = frozenset({CAST_KIND, CONST_CAST_KIND, LINE_KIND, CONST_ATTRIBUTE_KIND})
CAST_KEYWORD = "reinterpret_cast"
CONST_CAST_KEYWORD = "const_cast"
# The kind of each keyword of a banned cast.
CAST_KINDS = {CAST_KEYWORD: CAST_KIND, CONST_CAST_KEYWORD: CONST_CAST_KIND}
# The name of a #line directive after `#`.  A GNU line marker has a number in place of the name.
LINE_NAME = "line"
DIGITS = frozenset("0123456789")
# The first token of a directive, and its digraph, and the kind of a preprocessing number (tsast.Token).
DIRECTIVE_MARKS = ("#", "%:")
NUMBER_KIND = "number"
# The warnings that carry a fact for the C++ surface (warning-off): -Wattributes, the conversion family, the dangling
# and return-local-address family, and the two groups that turn on some of them.
WARNING_OPTIONS = frozenset(
    {
        "-Wattributes",
        "-Wconversion",
        "-Wsign-conversion",
        "-Wfloat-conversion",
        "-Wdangling-pointer",
        "-Wdangling-reference",
        "-Wreturn-local-addr",
        "-Wall",
        "-Wextra",
    }
)
# The warnings of WARNING_OPTIONS that also take a level or a list after `=`, such as -Wdangling-pointer=2.
WARNING_LEVELLED = frozenset({"-Wdangling-pointer", "-Wattributes"})
# The words of a diagnostic pragma before its action, the actions that stop a warning or make it less than an error,
# and the action that stops -Wattributes for the attributes of a namespace.
PRAGMA_NAMESPACE = "GCC"
PRAGMA_NAME = "diagnostic"
PRAGMA_ACTIONS = frozenset({"ignored", "warning"})
PRAGMA_ATTRIBUTES_ACTION = "ignored_attributes"
PRAGMA_OPERATOR = "_Pragma"
STRING_KIND = "string"
IDENTIFIER_KIND = "identifier"
# The spellings of the attribute const, of its namespace and of the keyword of an attribute list that GCC accepts
# (const-attribute).
CONST_NAMES = frozenset({"const", "__const", "__const__"})
GNU_NAMESPACES = frozenset({"gnu", "__gnu__"})
ATTRIBUTE_KEYWORDS = frozenset({"__attribute__", "__attribute"})
# A part of the bytes of each file that can hold the attribute const, with no line splice in them: an attribute
# keyword with a const before the next semicolon, and the namespace gnu before a colon and a const, or before one colon.
# A comment on the way is such a part too, because it can hold a semicolon or divide two tokens.  The tokens decide.
CONST_HINT = re.compile(rb"__attribute[^;]*?(?:const|/[*/])|gnu(?:__)?\s*(?:/|:\s*(?:[^:\s]|:\s*(?:/|(?:__)?const)))")
# The brackets of an attribute list and of the arguments in it.  The parse kit reads no digraph of a bracket there.
OPENING_BRACKETS = frozenset({"(", "[", "{"})
CLOSING_BRACKETS = frozenset({")", "]", "}"})
# The nodes that hold a site of warning-off in the sense of its entity: a macro definition, then each other node.
DEFINE_NODES = ("preproc_def", "preproc_function_def")
EXCLUDED_DIRECTORIES = frozenset({"test", "examples", "third_party", "external", "vendor"})
# The directories that each kind reads, in the scope of the registry.
RESERVE_ROOTS = ("include/", "src/", "bench/")
START_ROOTS = ("include/", "src/", "vessel/")
START_EXCLUDED = ("include/crucible/perf/bpf/",)
CAST_ROOTS = ("include/", "src/", "vessel/")
# The runtime directories that open a file only through a fixy door, with the directory of src/ of the same name.
RUNTIME_DIRECTORIES = tuple(
    f"{top}/{name}/"
    for name in ("canopy", "cntp", "cog", "forge", "mimic", "observe", "topology", "warden")
    for top in ("include/crucible", "src")
)
FILE_STREAMS = frozenset(
    {
        "ofstream",
        "ifstream",
        "fstream",
        "filebuf",
        "wofstream",
        "wifstream",
        "wfstream",
        "wfilebuf",
        "basic_ofstream",
        "basic_ifstream",
        "basic_fstream",
        "basic_filebuf",
    }
)
STREAM_HEADER = "<fstream>"
# The C library functions that make a process, replace its image or reap a child.  The set also holds the system
# call numbers of the same kernel entries, for a call of syscall(2).
START_NAMES = frozenset(
    {
        "fork",
        "vfork",
        "_Fork",
        "forkpty",
        "daemon",
        "clone",
        "clone3",
        "__clone",
        "__clone2",
        "execve",
        "execveat",
        "fexecve",
        "execv",
        "execvp",
        "execvpe",
        "execl",
        "execlp",
        "execle",
        "posix_spawn",
        "posix_spawnp",
        "system",
        "popen",
        "pclose",
        "waitpid",
        "wait3",
        "wait4",
        "waitid",
        "SYS_fork",
        "SYS_vfork",
        "SYS_clone",
        "SYS_clone3",
        "SYS_execve",
        "SYS_execveat",
        "__NR_fork",
        "__NR_vfork",
        "__NR_clone",
        "__NR_clone3",
        "__NR_execve",
        "__NR_execveat",
    }
)
# The node types of a class head, and of each declaration of a template parameter.
CLASS_SPECIFIERS = ("class_specifier", "struct_specifier", "union_specifier", "enum_specifier")
# The node types of a class that is part of the holder of a site in no function (the entity).
HOLDER_CLASSES = ("class_specifier", "struct_specifier", "union_specifier")
TEMPLATE_PARAMETERS = (
    "type_parameter_declaration",
    "optional_type_parameter_declaration",
    "variadic_type_parameter_declaration",
    "template_template_parameter_declaration",
    "parameter_declaration",
    "optional_parameter_declaration",
    "variadic_parameter_declaration",
)
# The node types of the parameters of a function, a lambda and a catch clause.
PARAMETERS = ("parameter_declaration", "optional_parameter_declaration", "variadic_parameter_declaration")
# The node types of a preprocessor conditional and of each of its arms.
PREPROCESSOR_ARMS = ("preproc_if", "preproc_ifdef", "preproc_else", "preproc_elif", "preproc_elifdef")
# The largest number of type aliases that the rule reads for one type.
MAX_ALIAS_DEPTH = 16
RESERVE_MESSAGE = (
    "`{entity}` calls reserve on a std container, which misc/GUIDE.md section IV bans: {why}.  Use "
    "std::inplace_vector, a sized constructor, or arena storage"
)
START_MESSAGE = (
    "`{entity}` starts a raw process, which CLAUDE.md, 'New code uses the base', bans in production code.  The "
    "child holds no Permission and no effect row.  Start a thread through mint_permission_fork or the pipeline mints"
)
STREAM_MESSAGE = (
    "`{entity}` uses a C++ file stream in a runtime directory, which opens a file only through a fixy "
    "door.  Use fixy::fs::mint_file or fixy::fs::mint_file_at"
)
CAST_MESSAGE = (
    "`{entity}` spells the keyword reinterpret_cast, which misc/GUIDE.md section III bans.  Use std::bit_cast with "
    "the limits of section IV, or std::start_lifetime_as for the objects of an arena.  No ledger row admits a cast"
)
CONST_CAST_MESSAGE = (
    "`{entity}` spells the keyword const_cast, which CLAUDE.md section 3 bans.  A const object stays const: take a "
    "reference that can write from the owner of the object, or change the parameter.  No ledger row admits a cast"
)
LINE_MESSAGE = (
    "`{entity}` is a line directive.  It changes the file that the compiler gives each declaration after it.  The "
    "concept IsAtom of fixy/Atom.h reads that file through source_location_of: the seal of an atom family must be in "
    "the header of the family, and each atom must be in the file of its seal.  A directive that names a family "
    "header forges that seal check, and no type can refuse it.  Remove the directive.  No ledger row admits it"
)
WARNING_MESSAGE = (
    "`{entity}` stops a warning that carries a fact, or makes it less than an error: {why}.  The build makes each "
    "warning an error, and the C++ surface counts on -Wattributes, the conversion family and the dangling family in "
    "place of a check of the quarantine plugin.  Keep the warning on, and correct the code that it refuses.  A macro "
    "from outside the tree gets a ledger row with its reason"
)
CONST_ATTRIBUTE_MESSAGE = (
    "`{entity}` states that a function reads no memory, and GCC does not test it.  When the function reads memory, "
    "also through a reference or a pointer parameter, GCC can drop a store before the call.  Use gnu::pure, which "
    "states that the function writes no memory.  No ledger row admits the attribute"
)
WARNING_OPTION_WHY = "the pragma names the warning {option}"
WARNING_ATTRIBUTES_WHY = "ignored_attributes stops -Wattributes for the attributes of a namespace"
WARNING_UNREAD_WHY = "the operand of _Pragma is no string literal, so the rule cannot read the pragma that it makes"
VOID_CAST_MESSAGE = (
    "`{entity}` makes a pointer to a type that is no byte type from a pointer to void: {why}.  A read through the "
    "result is undefined when the object has a different type, and no sanitizer of GCC finds it.  Keep the typed "
    "pointer, read the bytes through a pointer to std::byte, start the lifetime through a door of the base, or add a "
    "row with a reason"
)
TOKEN_RESERVE_WHY = "the macro body does not parse, so the parse tree does not show the type of the receiver"
TOKEN_VOID_CAST_WHY = "the macro body does not parse, so the parse tree does not show the target and the operand"


class TypeIndex:
    """The named classes and the type aliases of the files of a kind, by the last part of each name.

    A declaration in a function body is local, and the index does not hold
    it.  The receiver rule finds a local declaration through the scopes
    around its use.  The index makes its tables on the first query.  An index
    with a shared index also gives the declarations of the shared index: the
    kind cast-from-void gives each source file an index of its own tree with
    the index of the headers as the shared index.
    """

    def __init__(self, trees: Sequence[tsast.Tree], shared: TypeIndex | None = None) -> None:
        """Keep the trees of the files of the kind, and the shared index of the declarations that they also see."""
        self._trees = tuple(trees)
        self._shared = shared
        self._std_names: dict[str, frozenset[str]] = {}
        self._aliases: dict[str, list[tsast.NamespaceAlias]] = {}
        self._usings: dict[str, list[tsast.UsingDecl]] = {}
        # The shape of each class head and alias that the kind cast-from-void read (head_pointee).
        self.pointees: dict[tsast.Node, Pointee] = {} if shared is None else shared.pointees

    def prepare(self) -> None:
        """Make the tables of the index now, so the forked children of this process share them."""
        self.classes("")
        self.functions("")

    @staticmethod
    def place(node: tsast.Node) -> str:
        """Return the file and the line of a node as `PATH:LINE`."""
        return f"{PurePosixPath(node.tree.path).as_posix()}:{node.line}"

    @functools.cached_property
    def _tables(self) -> tuple[dict[str, list[tsast.Node]], dict[str, list[tsast.Node]]]:
        """Return the class heads by name and the alias and typedef declarations by name.

        Complexity: O(total nodes of the trees), one time.
        """
        classes: defaultdict[str, list[tsast.Node]] = defaultdict(list)
        aliases: defaultdict[str, list[tsast.Node]] = defaultdict(list)
        for tree in self._trees:
            for node in tree.find(*CLASS_SPECIFIERS, "alias_declaration", "type_definition"):
                if is_local(node):
                    continue
                for name in declared_type_names(node):
                    (classes if node.type in CLASS_SPECIFIERS else aliases)[name].append(node)
        return dict(classes), dict(aliases)

    def classes(self, name: str) -> list[tsast.Node]:
        """Return each class, struct, union and enum head at namespace or class scope with the name."""
        found = self._tables[0].get(name, [])
        return found if self._shared is None else found + self._shared.classes(name)

    def aliases(self, name: str) -> list[tsast.Node]:
        """Return each alias declaration and typedef at namespace or class scope that declares the name."""
        found = self._tables[1].get(name, [])
        return found if self._shared is None else found + self._shared.aliases(name)

    @functools.cached_property
    def _declared(self) -> tuple[dict[str, list[Typed]], dict[str, list[Typed]]]:
        """Return the functions and the data members by name, each with its type and its declarator.

        Only the kind cast-from-void reads these tables.  A declaration that declares no function and no data member
        costs no walk to its scope.  Complexity: O(total nodes of the trees), one time.
        """
        functions: defaultdict[str, list[Typed]] = defaultdict(list)
        members: defaultdict[str, list[Typed]] = defaultdict(list)
        for tree in self._trees:
            for item in tree.find("function_definition", "declaration", "field_declaration"):
                declarators = [
                    child
                    for child in item.children
                    if child.field == "declarator"
                    and (item.type == "field_declaration" or is_function_declarator(child))
                ]
                if not declarators or is_local(item):
                    continue
                for declarator in declarators:
                    name = tsast.leaf_name(declarator)
                    if not name:
                        continue
                    if is_function_declarator(declarator):
                        functions[name].append(Typed(item.child_by_field("type"), declarator))
                    else:
                        members[name].append(Typed(item.child_by_field("type"), declarator))
        return dict(functions), dict(members)

    def functions(self, name: str) -> list[Typed]:
        """Return each declaration and definition of a function with the name, at namespace or class scope."""
        found = self._declared[0].get(name, [])
        return found if self._shared is None else found + self._shared.functions(name)

    def members(self, name: str) -> list[Typed]:
        """Return each data member with the name, in each class of the trees."""
        found = self._declared[1].get(name, [])
        return found if self._shared is None else found + self._shared.members(name)

    def std_names(self, tree: tsast.Tree) -> frozenset[str]:
        """Return std and the namespace aliases of std of one tree, one time for each tree."""
        key = PurePosixPath(tree.path).as_posix()
        if key not in self._std_names:
            self._std_names[key] = std_names(tree)
        return self._std_names[key]

    def namespace_aliases(self, tree: tsast.Tree) -> list[tsast.NamespaceAlias]:
        """Return the namespace aliases of one tree, one time for each tree."""
        key = PurePosixPath(tree.path).as_posix()
        if key not in self._aliases:
            self._aliases[key] = tsast.namespace_aliases(tree)
        return self._aliases[key]

    def using_names(self, tree: tsast.Tree) -> list[tsast.UsingDecl]:
        """Return the using-declarations and the using-directives of one tree, one time for each tree."""
        key = PurePosixPath(tree.path).as_posix()
        if key not in self._usings:
            self._usings[key] = tsast.using_names(tree)
        return self._usings[key]


class Shown(enum.IntEnum):
    """What the parse tree shows about the type of a receiver.  A larger value is a stronger reason to refuse a call."""

    NOT_STD = 0
    UNKNOWN = 1
    STD = 2


@dataclass(frozen=True, slots=True)
class Verdict:
    """The type verdict on one receiver, or on one type that a receiver can have, with the reason of a refusal."""

    shown: Shown
    why: str = ""


@dataclass(frozen=True, slots=True)
class Typed:
    """A declaration of a function or a data member: its type and the declarator of its name."""

    type: tsast.Node | None
    declarator: tsast.Node


class Base(enum.IntEnum):
    """The type at the end of the pointers of a type (the kind cast-from-void)."""

    OTHER = 0
    BYTE = 1
    VOID = 2
    UNKNOWN = 3


@dataclass(frozen=True, slots=True)
class Pointee:
    """The pointers of a type and the type at their end, with the reason when the parse tree does not show the type.

    A function type has no pointer to data, so it is depth 0 and OTHER.  An array has the shape of its element.
    """

    depth: int
    base: Base
    why: str = ""

    def deeper(self, layers: int) -> Pointee:
        """Return the same type behind more pointers."""
        return Pointee(self.depth + layers, self.base, self.why)


def after_member_access(tokens: Sequence[tsast.Token], index: int) -> bool:
    """Return True when a member access (`.` or `->`) is before a token.  The search goes back over `template` and `X ::`."""
    at = index - 1
    while at >= 1 and tokens[at].text == "::" and tokens[at - 1].kind == "identifier":
        at -= 2
    if at >= 0 and tokens[at].text == "template":
        at -= 1
    return at >= 0 and tokens[at].text in (".", "->")


def final_name(node: tsast.Node) -> tsast.Node | None:
    """Return the field_identifier or identifier that the field of a member access finally names, or None."""
    current: tsast.Node | None = node
    while current is not None:
        if current.type in ("field_identifier", "identifier"):
            return current
        if current.type in ("qualified_identifier", "template_method"):
            current = current.child_by_field("name")
        elif current.type == "dependent_name":
            named = current.children
            current = named[-1] if named else None
        else:
            return None
    return None


def worst(verdicts: Iterator[Verdict | None], empty: str) -> Verdict:
    """Return the strongest verdict, or UNKNOWN with the reason EMPTY.  Of two equal verdicts, the first one wins.

    A None adds nothing: it is an alias that the chain read before.
    """
    found = [verdict for verdict in verdicts if verdict is not None]
    return max(found, key=lambda verdict: verdict.shown) if found else Verdict(Shown.UNKNOWN, empty)


def is_local(node: tsast.Node) -> bool:
    """Return True when a node is in a function body, a lambda or a `requires` expression."""
    return node.ancestor_of_type("compound_statement", "lambda_expression", "requires_expression") is not None


def declared_type_names(node: tsast.Node) -> list[str]:
    """Return the last part of each type name that a class head, an alias declaration or a typedef declares."""
    if node.type == "type_definition":
        names = (tsast.leaf_name(child) for child in node.children if child.field == "declarator")
        return [name for name in names if name]
    named = node.child_by_field("name")
    name = None if named is None else tsast.leaf_name(named)
    return [name] if name else []


def is_function_declarator(declarator: tsast.Node) -> bool:
    """Return True when a declarator declares a function, through pointer, reference and init declarators."""
    current: tsast.Node | None = declarator
    while current is not None and current.type in (
        "init_declarator",
        "pointer_declarator",
        "reference_declarator",
        "attributed_declarator",
    ):
        current = current.child_by_field("declarator")
    return current is not None and current.type == "function_declarator"


# The result of a search for a declaration: its type nodes, the reason when it cannot show a type, or None.
Declared = list[tsast.Node | None] | str | None


def declaration_types(name: str, item: tsast.Node) -> Declared:
    """Return the declared type of NAME when a declaration or a field_declaration declares it (Declared)."""
    if item.type not in ("declaration", "field_declaration"):
        return None
    for declarator in item.children:
        if declarator.field != "declarator" or is_function_declarator(declarator):
            continue
        bound = declarator.child_by_field("declarator") if declarator.type == "init_declarator" else declarator
        if bound is not None and bound.type == "structured_binding_declarator":
            if any(child.text == name for child in bound.children):
                return "a structured binding declares it"
            continue
        if tsast.leaf_name(declarator) == name:
            return [item.child_by_field("type")]
    return None


def items_of(container: tsast.Node) -> Iterator[tsast.Node]:
    """Yield the items of a block, a namespace body or a class body, and the items of each preprocessor arm in it.

    Complexity: O(items), and the depth of the nested arms.
    """
    for item in container.children:
        if item.type in PREPROCESSOR_ARMS:
            yield item
            yield from items_of(item)
        elif item.field != "condition":
            yield item


def items_before(name: str, container: tsast.Node, child: tsast.Node) -> Declared:
    """Return the type of the last declaration of NAME in the items of a block before CHILD.

    An item in a preprocessor arm counts, because a build can select the arm.  Complexity: O(items of the block).
    """
    found: Declared = None
    for item in items_of(container):
        if item == child:
            break
        declared = declaration_types(name, item)
        if declared is not None:
            found = declared
    return found


def member_types(name: str, body: tsast.Node) -> Declared:
    """Return the type of each data member named NAME in a class body, also in a preprocessor arm.

    Complexity: O(members of the class).
    """
    found: list[tsast.Node | None] = []
    for item in items_of(body):
        declared = declaration_types(name, item)
        if isinstance(declared, str):
            return declared
        found += declared or []
    return found or None


def parameter_types(name: str, holder: tsast.Node | None) -> list[tsast.Node | None] | None:
    """Return the type of the parameter named NAME of a parameter list, or None."""
    if holder is None:
        return None
    for parameter in holder.children:
        if parameter.type in PARAMETERS:
            declarator = parameter.child_by_field("declarator")
            if declarator is not None and tsast.leaf_name(declarator) == name:
                return [parameter.child_by_field("type")]
    return None


def function_parameters(function: tsast.Node) -> tsast.Node | None:
    """Return the parameter list of a function definition, through pointer and reference declarators."""
    current = function.child_by_field("declarator")
    while current is not None and current.type != "function_declarator":
        current = current.child_by_field("declarator")
    return None if current is None else current.child_by_field("parameters")


def template_parameter_names(parameters: tsast.Node | None) -> set[str]:
    """Return the name of each parameter of a template parameter list."""
    names: set[str] = set()
    for parameter in [] if parameters is None else parameters.children:
        if parameter.type not in TEMPLATE_PARAMETERS:
            continue
        if parameter.type == "template_template_parameter_declaration":
            heads = [inner for inner in parameter.children if inner.type == "type_parameter_declaration"]
            parameter = heads[-1] if heads else parameter
        named = parameter.child_by_field("name") or parameter.child_by_field("declarator")
        if named is None:
            leaves = [inner for inner in parameter.children if inner.type == "type_identifier"]
            named = leaves[-1] if leaves else None
        name = None if named is None else tsast.leaf_name(named)
        if name:
            names.add(name)
    return names


def template_parameters_around(node: tsast.Node) -> set[str]:
    """Return the name of each parameter of each template declaration around a node."""
    names: set[str] = set()
    owner = node.ancestor_of_type("template_declaration")
    while owner is not None:
        names |= template_parameter_names(owner.child_by_field("parameters"))
        owner = owner.ancestor_of_type("template_declaration")
    return names


def head_declarations(statement: tsast.Node) -> Iterator[tsast.Node]:
    """Yield the declarations in the head of a for, if, while or switch statement."""
    initializer = statement.child_by_field("initializer")
    if initializer is not None:
        yield initializer
    condition = statement.child_by_field("condition")
    if condition is None or condition.type != "condition_clause":
        return
    for part in condition.children:
        if part.type == "init_statement":
            yield from part.children
        else:
            yield part


def scope_types(name: str, node: tsast.Node, child: tsast.Node) -> Declared:
    """Return the declared type of NAME when the scope NODE declares it, seen from its part CHILD (Declared)."""
    kind = node.type
    if kind in ("compound_statement", "translation_unit", "declaration_list", *PREPROCESSOR_ARMS):
        return items_before(name, node, child)
    if kind in ("for_statement", "if_statement", "while_statement", "switch_statement"):
        found: Declared = None
        for declaration in head_declarations(node):
            if declaration != child:
                found = declaration_types(name, declaration) or found
        return found
    if kind == "for_range_loop" and child.field == "body":
        declarator = node.child_by_field("declarator")
        if declarator is not None and declarator.type == "structured_binding_declarator":
            return (
                "a structured binding declares it" if any(part.text == name for part in declarator.children) else None
            )
        if declarator is not None and tsast.leaf_name(declarator) == name:
            return [node.child_by_field("type")]
        return None
    if kind == "catch_clause" and child.field == "body":
        return parameter_types(name, node.child_by_field("parameters"))
    if kind == "lambda_expression":
        captures = node.child_by_field("captures")
        for capture in [] if captures is None else captures.children:
            left = capture.child_by_field("left") if capture.type == "lambda_capture_initializer" else None
            if left is not None and left.text == name:
                return "an init-capture of the lambda declares it"
        declarator = node.child_by_field("declarator")
        return parameter_types(name, None if declarator is None else declarator.child_by_field("parameters"))
    if kind == "function_definition":
        return parameter_types(name, function_parameters(node))
    if kind == "template_declaration" and name in template_parameter_names(node.child_by_field("parameters")):
        return "a template parameter declares it"
    return None


def out_of_class_members(name: str, function: tsast.Node, types: TypeIndex) -> Declared:
    """Return the type of the member NAME of the class of a member function with its body out of its class.

    The class is each class head of the index with the name of the last scope of the function name.
    """
    current = function.child_by_field("declarator")
    while current is not None and current.type != "function_declarator":
        current = current.child_by_field("declarator")
    named = None if current is None else current.child_by_field("declarator")
    parts = None if named is None else tsast.qualified_parts(named)
    if parts is None or len(parts[1]) < 2:
        return None
    found: list[tsast.Node | None] = []
    for head in types.classes(parts[1][-2]):
        body = head.child_by_field("body")
        members = None if body is None else member_types(name, body)
        if isinstance(members, str):
            return members
        found += members or []
    return found or None


def receiver_types(name: str, at: tsast.Node, types: TypeIndex, *, is_member: bool) -> list[tsast.Node | None] | str:
    """Return the type nodes of the declaration of a receiver name, from the innermost scope out, or the reason.

    Complexity: O(depth of the node times the items of each scope on the path).

    Args:
        name: The receiver name
        at: The receiver node
        types: The classes and the aliases of the files of the kind
        is_member: True for `this->name`, which only a data member declares
    """
    child, node = at, at.parent
    while node is not None:
        found: Declared = None
        if node.type == "field_declaration_list":
            found = member_types(name, node)
        elif not is_member:
            found = scope_types(name, node, child)
        if found is None and node.type == "function_definition":
            found = out_of_class_members(name, node, types)
        if found is not None:
            return found
        child, node = node, node.parent
    return f"no declaration of `{name}` is in a scope around the call"


def local_type_heads(name: str, at: tsast.Node) -> list[tsast.Node]:
    """Return the class heads and the aliases named NAME in the blocks and the class bodies around a node.

    The innermost scope that declares the name gives the result.  In a block, only a declaration before the node
    counts.
    """
    child, node = at, at.parent
    while node is not None:
        if node.type in ("compound_statement", "field_declaration_list"):
            heads = []
            for item in items_of(node):
                if item == child and node.type == "compound_statement":
                    break
                for head in (item, item.child_by_field("type")):
                    if (
                        head is not None
                        and head.type in (*CLASS_SPECIFIERS, "alias_declaration", "type_definition")
                        and name in declared_type_names(head)
                    ):
                        heads.append(head)
            if heads:
                return heads
        child, node = node, node.parent
    return []


def std_using(name: str, at: tsast.Node, types: TypeIndex) -> str | None:
    """Return the reason when a using-declaration or a using-directive of std applies to NAME at a node, or None."""
    aliases = types.namespace_aliases(at.tree)
    names = types.std_names(at.tree)
    for using in types.using_names(at.tree):
        if using.kind == "enum" or not tsast.encloses(using.scope, at) or using.node.end > at.start:
            continue
        target = tsast.resolve_namespace(using.target, using.node, aliases, is_global=using.is_global)
        if not target or (target[0] != "std" and using.target[0] not in names):
            continue
        if using.is_directive or target[-1] == name:
            return (
                f"the name can be `std::{name}`, because `{tsast.spelled(using.node)}` "
                f"at {types.place(using.node)} applies to it"
            )
    return None


def head_verdict(head: tsast.Node, name: str, types: TypeIndex, seen: frozenset[tsast.Node]) -> Verdict | None:
    """Return the verdict of one declaration of a type name, or None for an alias that the chain read before."""
    if head.type in CLASS_SPECIFIERS:
        if tsast.namespace_path(head)[:1] == ("std",):
            return Verdict(Shown.STD, f"`{name}` is a class of namespace std")
        return Verdict(Shown.NOT_STD)
    if head in seen:
        return None
    if len(seen) >= MAX_ALIAS_DEPTH:
        return Verdict(Shown.UNKNOWN, f"the aliases of `{name}` form a chain longer than {MAX_ALIAS_DEPTH}")
    inner = type_verdict(head.child_by_field("type"), types, seen | {head})
    if inner.shown is Shown.NOT_STD:
        return inner
    return Verdict(inner.shown, f"{inner.why}, through the alias `{name}` at {types.place(head)}")


def named_verdict(
    at: tsast.Node, is_global: bool, parts: tuple[str, ...], types: TypeIndex, seen: frozenset[tsast.Node]
) -> Verdict:
    """Return the verdict of a type that a name gives.

    Complexity: O(declarations of the name in the index), and one walk to the root of the tree for each alias in the
    chain.
    """
    resolved = tsast.resolve_namespace(parts, at, types.namespace_aliases(at.tree), is_global=is_global)
    if len(resolved) > 1 and (resolved[0] == "std" or (not is_global and parts[0] in types.std_names(at.tree))):
        return Verdict(Shown.STD, f"`{tsast.spelled(at)}` is a type of namespace std")
    if not is_global and resolved[0] in template_parameters_around(at):
        return Verdict(Shown.UNKNOWN, f"`{resolved[0]}` is a template parameter")
    name = resolved[-1]
    if len(resolved) == 1 and not is_global:
        local = local_type_heads(name, at)
        if local:
            return worst(
                (head_verdict(head, name, types, seen) for head in local), f"the aliases of `{name}` form a cycle"
            )
        using = std_using(name, at, types)
        if using is not None:
            return Verdict(Shown.STD, using)
    heads = types.aliases(name) + types.classes(name)
    if not heads:
        return Verdict(Shown.UNKNOWN, f"no file that the rule reads declares the type `{name}`")
    return worst((head_verdict(head, name, types, seen) for head in heads), f"the aliases of `{name}` form a cycle")


def type_verdict(type_node: tsast.Node | None, types: TypeIndex, seen: frozenset[tsast.Node]) -> Verdict:
    """Return the verdict of one declared type: the `type` field of a declaration, a parameter, a member or an alias."""
    if type_node is None:
        return Verdict(Shown.UNKNOWN, "the declaration has no type that the parser reads")
    kind = type_node.type
    if kind == "type_descriptor":
        return type_verdict(type_node.child_by_field("type"), types, seen)
    if kind in ("primitive_type", "sized_type_specifier"):
        return Verdict(Shown.NOT_STD)
    if kind in ("placeholder_type_specifier", "decltype", "auto"):
        return Verdict(Shown.UNKNOWN, f"the declaration spells `{tsast.spelled(type_node)}` and not a type")
    if kind in CLASS_SPECIFIERS:
        named = type_node.child_by_field("name")
        parts = None if named is None else tsast.qualified_parts(named)
        is_std = parts is not None and len(parts[1]) > 1 and parts[1][0] in types.std_names(type_node.tree)
        return (
            Verdict(Shown.STD, f"`{tsast.spelled(type_node)}` is a class of namespace std")
            if is_std
            else Verdict(Shown.NOT_STD)
        )
    parts = tsast.qualified_parts(type_node)
    if parts is None or not parts[1]:
        return Verdict(Shown.UNKNOWN, f"the type `{tsast.spelled(type_node)}` is not a name")
    return named_verdict(type_node, parts[0], parts[1], types, seen)


def receiver_detail(receiver: tsast.Node | None, types: TypeIndex) -> str | None:
    """Return the reason to refuse a reserve call on a receiver, or None when its type is not in std.

    The receiver types section gives the rules.

    Args:
        receiver: The `argument` field of the member access of the call
        types: The classes and the aliases of the files of the kind
    """
    target = receiver
    while target is not None and target.type == "parenthesized_expression":
        inner = tsast.non_comment_children(target)
        target = inner[0] if len(inner) == 1 else None
    if target is None:
        return "the parse tree does not show the type of the receiver: it is not a name"
    field = target.child_by_field("field") if target.type == "field_expression" else None
    this = target.child_by_field("argument") if field is not None else None
    if target.type == "identifier":
        name, is_member = target.text, False
    elif field is not None and field.type == "field_identifier" and this is not None and this.type == "this":
        name, is_member = field.text, True
    else:
        return (
            f"the parse tree does not show the type of the receiver `{tsast.spelled(target)}`: "
            "it is not a name or `this->name`"
        )
    declared = receiver_types(name, target, types, is_member=is_member)
    if isinstance(declared, str):
        return f"the parse tree does not show the type of the receiver `{name}`: {declared}"
    verdict = worst(
        (type_verdict(type_node, types, frozenset()) for type_node in declared), "no declaration gives a type"
    )
    if verdict.shown is Shown.STD:
        return f"the receiver `{name}` has a std type: {verdict.why}"
    if verdict.shown is Shown.UNKNOWN:
        return f"the parse tree does not show the type of the receiver `{name}`: {verdict.why}"
    return None


def reserve_calls(root: tsast.Node, types: TypeIndex) -> Iterator[tuple[tsast.Node, str, str]]:
    """Yield the `reserve` name node, the spelling of the callee and the reason of each refused reserve call."""
    for call in root.descendants("call_expression"):
        callee = call.child_by_field("function")
        if callee is None or callee.type != "field_expression":
            continue
        field = callee.child_by_field("field")
        name = final_name(field) if field is not None else None
        if name is None or name.text != "reserve":
            continue
        detail = receiver_detail(callee.child_by_field("argument"), types)
        if detail is not None:
            yield name, tsast.spelled(callee), detail


def is_reserve_token(tokens: Sequence[tsast.Token], index: int) -> bool:
    """Return True when a token is `reserve` after a member access and before `(` or `<`, in an unparsed body."""
    following = tokens[index + 1].text if index + 1 < len(tokens) else ""
    return tokens[index].text == "reserve" and following in ("(", "<") and after_member_access(tokens, index)


def std_names(tree: tsast.Tree) -> frozenset[str]:
    """Return std and each namespace alias of the file that names std, through chains of aliases."""
    return frozenset({"std"}) | tsast.alias_closure(tsast.namespace_aliases(tree), [("std",)])


def outer_qualified(node: tsast.Node) -> tsast.Node:
    """Return the outermost `qualified_identifier` with NODE as its last name, or NODE itself."""
    outer = node
    while outer.field == "name" and outer.parent is not None and outer.parent.type == "qualified_identifier":
        outer = outer.parent
    return outer


def start_references(root: tsast.Node, names: frozenset[str], is_fragment: bool) -> Iterator[tuple[tsast.Node, str]]:
    """Yield the name node and the spelling of each reference to a process start in a root (the four kinds).

    Args:
        root: The root of a file or of a macro body
        names: std and each namespace alias of std of the file
        is_fragment: True for a macro body, where the name of a declaration is text that a use site completes
    """
    for node in root.descendants_named(START_NAMES, "identifier", "type_identifier"):
        outer = outer_qualified(node)
        if node.type == "type_identifier" and (outer.parent is None or outer.parent.type != "type_descriptor"):
            continue
        if node.parent is not None and node.parent.type == "enumerator":
            continue
        if node.field == "declarator" and not is_fragment:
            continue
        parts = tsast.qualified_parts(outer)
        if parts is None:
            continue
        qualifiers = parts[1][:-1]
        if not qualifiers or (len(qualifiers) == 1 and qualifiers[0] in names):
            yield node, tsast.spelled(outer)


def is_start_token(tokens: Sequence[tsast.Token], index: int, names: frozenset[str]) -> bool:
    """Return True when a token names a process start in an unparsed body, after no member access and no namespace.

    A namespace before the token is permitted when it is std or an alias of std.
    """
    if tokens[index].text not in START_NAMES or after_member_access(tokens, index):
        return False
    if index >= 1 and tokens[index - 1].text == "::":
        qualifier = tokens[index - 2] if index >= 2 else None
        return qualifier is None or qualifier.kind != "identifier" or qualifier.text in names
    return True


def stream_references(root: tsast.Node) -> Iterator[tuple[tsast.Node, str]]:
    """Yield the node and the spelling of each name of a file stream and each include of `<fstream>` in a root.

    The name counts with or without a namespace before it.  A `using` directive or a namespace alias then does not
    hide it.
    """
    for node in root.descendants_named(FILE_STREAMS, "identifier", "type_identifier"):
        yield node, tsast.spelled(outer_qualified(node))
    for node in root.descendants("preproc_include"):
        target = node.child_by_field("path")
        if target is not None and target.text == STREAM_HEADER:
            yield node, f"#include {STREAM_HEADER}"


def is_stream_token(tokens: Sequence[tsast.Token], index: int) -> bool:
    """Return True when a token names a file stream in an unparsed body, with no member access before it."""
    return tokens[index].text in FILE_STREAMS and not after_member_access(tokens, index)


def cast_of(keyword: tsast.Node) -> str:
    """Return `KEYWORD<TYPE>` of the cast that holds a keyword node, or the keyword alone."""
    owner = keyword.parent
    arguments = owner.child_by_field("arguments") if owner is not None and owner.type == "template_function" else None
    return f"{keyword.text}{tsast.spelled(arguments)}" if arguments is not None else keyword.text


def cast_references(root: tsast.Node) -> Iterator[tuple[str, tsast.Node, str]]:
    """Yield the kind, the keyword node and the spelling of each banned cast in a root, in the sequence of the
    source."""
    for node in root.descendants_named(frozenset(CAST_KINDS), "identifier"):
        yield CAST_KINDS[node.text], node, cast_of(node)


def pointer_layers(declarator: tsast.Node | None, *, is_function: bool) -> int | None:
    """Return the pointers that a declarator adds to its type, or None when it declares no pointer to data.

    A reference adds no pointer, and an array has the shape of its element.  With is_function, the count stops at
    the declarator of the function, and it gives the pointers of the result.  Without it, a function gives None.
    """
    depth = 0
    current = declarator
    while current is not None:
        kind = current.type
        if kind in ("pointer_declarator", "abstract_pointer_declarator"):
            depth += 1
        elif kind in ("function_declarator", "abstract_function_declarator"):
            return depth if is_function else None
        elif kind not in (
            "init_declarator",
            "reference_declarator",
            "abstract_reference_declarator",
            "attributed_declarator",
            "parenthesized_declarator",
            "abstract_parenthesized_declarator",
            "array_declarator",
            "abstract_array_declarator",
        ):
            return depth
        current = current.child_by_field("declarator")
    return depth


def agree(pointees: Iterator[Pointee], name: str) -> Pointee:
    """Return the one shape of the declarations of a name, or UNKNOWN when they differ or none is given."""
    found = set(pointees)
    shapes = {(item.depth, item.base) for item in found}
    if len(shapes) == 1:
        return next(iter(found))
    if not shapes:
        return Pointee(0, Base.UNKNOWN, f"the aliases of `{name}` form a cycle")
    return Pointee(0, Base.UNKNOWN, f"the declarations of `{name}` give different types")


def conditional_pointee(node: tsast.Node, types: TypeIndex, seen: frozenset[tsast.Node]) -> Pointee:
    """Return the shape of std::conditional_t when its two type arguments have one shape (a name of std)."""
    current: tsast.Node | None = node
    while current is not None and current.type == "qualified_identifier":
        current = current.child_by_field("name")
    arguments = None if current is None else current.child_by_field("arguments")
    items = [] if arguments is None else tsast.non_comment_children(arguments)
    if len(items) != 3:
        return Pointee(0, Base.UNKNOWN, f"`{tsast.spelled(node)}` has no two type arguments that the parser reads")
    return agree((type_pointee(item, types, seen) for item in items[1:]), tsast.spelled(node))


def std_pointee(node: tsast.Node, name: str, types: TypeIndex, seen: frozenset[tsast.Node]) -> Pointee:
    """Return the shape of a type of namespace std: std::byte and std::uint8_t are byte types."""
    if name in BYTE_STD_NAMES:
        return Pointee(0, Base.BYTE)
    if name in CONDITIONAL_NAMES:
        return conditional_pointee(node, types, seen)
    return Pointee(0, Base.OTHER)


def head_pointee(head: tsast.Node, name: str, types: TypeIndex, seen: frozenset[tsast.Node]) -> Pointee | None:
    """Return the shape of one declaration of a type name, or None for an alias that the chain read before.

    The index keeps the shape of each head, so a chain reads each alias one time (TypeIndex.pointees).
    """
    if tsast.attribute_names(head) & MAY_ALIAS:
        return Pointee(0, Base.BYTE)
    if head.type in CLASS_SPECIFIERS:
        is_std = tsast.namespace_path(head)[:1] == ("std",)
        return std_pointee(head, name, types, seen) if is_std else Pointee(0, Base.OTHER)
    if head in types.pointees:
        return types.pointees[head]
    if head in seen:
        return None
    if len(seen) >= MAX_ALIAS_DEPTH:
        return Pointee(0, Base.UNKNOWN, f"the aliases of `{name}` form a chain longer than {MAX_ALIAS_DEPTH}")
    inner = type_pointee(head.child_by_field("type"), types, seen | {head})
    if head.type == "type_definition":
        declarators = [
            child for child in head.children if child.field == "declarator" and tsast.leaf_name(child) == name
        ]
        layers = pointer_layers(declarators[0], is_function=False) if declarators else 0
        inner = Pointee(0, Base.OTHER) if layers is None else inner.deeper(layers)
    types.pointees[head] = inner
    return inner


def named_pointee(node: tsast.Node, types: TypeIndex, seen: frozenset[tsast.Node]) -> Pointee:
    """Return the shape of a type that a name gives, through the aliases of the trees and of the scopes around it.

    Complexity: O(declarations of the name in the index), and one walk to the root of the tree for each alias.
    """
    parts = tsast.qualified_parts(node)
    if parts is None or not parts[1]:
        return Pointee(0, Base.UNKNOWN, f"the type `{tsast.spelled(node)}` is not a name")
    is_global, names = parts
    resolved = tsast.resolve_namespace(names, node, types.namespace_aliases(node.tree), is_global=is_global)
    name = resolved[-1]
    if len(resolved) > 1 and (resolved[0] == "std" or (not is_global and names[0] in types.std_names(node.tree))):
        return std_pointee(node, name, types, seen)
    if not is_global and resolved[0] in template_parameters_around(node):
        return Pointee(0, Base.UNKNOWN, f"`{resolved[0]}` is a template parameter")
    if len(resolved) == 1 and not is_global:
        local = local_type_heads(name, at=node)
        if local:
            return agree((shape for head in local if (shape := head_pointee(head, name, types, seen))), name)
        if std_using(name, node, types) is not None:
            return std_pointee(node, name, types, seen)
        if name in BYTE_GLOBAL_NAMES:
            return Pointee(0, Base.BYTE)
    heads = types.aliases(name) + types.classes(name)
    if not heads:
        # A type of a header outside the tree, such as a class of PyTorch or of GCC.
        return Pointee(0, Base.OTHER)
    return agree((shape for head in heads if (shape := head_pointee(head, name, types, seen))), name)


def type_pointee(type_node: tsast.Node | None, types: TypeIndex, seen: frozenset[tsast.Node]) -> Pointee:
    """Return the shape of a type: a type descriptor, or the `type` field of a declaration, a parameter or an alias."""
    if type_node is None:
        return Pointee(0, Base.UNKNOWN, "the declaration has no type that the parser reads")
    kind = type_node.type
    if kind == "type_descriptor":
        layers = pointer_layers(type_node.child_by_field("declarator"), is_function=False)
        inner = type_pointee(type_node.child_by_field("type"), types, seen)
        return Pointee(0, Base.OTHER) if layers is None else inner.deeper(layers)
    if kind == "primitive_type":
        if type_node.text == "void":
            return Pointee(0, Base.VOID)
        return Pointee(0, Base.BYTE if type_node.text in BYTE_PRIMITIVES else Base.OTHER)
    if kind == "sized_type_specifier":
        return Pointee(0, Base.BYTE if tsast.spelled(type_node) in BYTE_SIZED else Base.OTHER)
    if kind in ("placeholder_type_specifier", "decltype", "auto"):
        return Pointee(0, Base.UNKNOWN, f"the declaration spells `{tsast.spelled(type_node)}` and not a type")
    if kind in CLASS_SPECIFIERS:
        return Pointee(0, Base.OTHER)
    return named_pointee(type_node, types, seen)


def declared_pointee(declared: list[tsast.Node | None] | str, name: str, types: TypeIndex) -> Pointee:
    """Return the shape of the declared type of a name, from its type nodes, or UNKNOWN with the reason."""
    if isinstance(declared, str):
        return Pointee(0, Base.UNKNOWN, declared)
    return agree((type_pointee(type_node, types, frozenset()) for type_node in declared), name)


def typed_pointee(found: list[Typed], name: str, types: TypeIndex, *, is_function: bool) -> Pointee:
    """Return the shape of the result of the functions, or of the data members, of one name in the index."""
    if not found:
        what = "function" if is_function else "data member"
        return Pointee(0, Base.UNKNOWN, f"no file that the rule reads declares a {what} `{name}`")
    shapes = []
    for item in found:
        layers = pointer_layers(item.declarator, is_function=is_function)
        inner = type_pointee(item.type, types, frozenset())
        shapes.append(Pointee(0, Base.OTHER) if layers is None else inner.deeper(layers))
    return agree(iter(shapes), name)


def is_void_source(shape: Pointee) -> bool:
    """Return True when a shape is a pointer to void: void at the end of at most one pointer.

    A declared name gives its type with no declarator, so `void* p` gives void at depth 0.
    """
    return shape.base is Base.VOID and shape.depth <= 1


def is_shown_source(shape: Pointee) -> bool:
    """Return True when a shape shows a source that is no pointer to void."""
    return not is_void_source(shape) and (shape.base is not Base.UNKNOWN or shape.depth >= 2)


def static_cast_target(cast: tsast.Node) -> tsast.Node | None:
    """Return the type descriptor of a call `static_cast<TYPE>(...)`, or None for each other call."""
    function = cast.child_by_field("function")
    if function is None or function.type != "template_function":
        return None
    name = function.child_by_field("name")
    if name is None or name.text != VOID_CAST_KEYWORD:
        return None
    arguments = function.child_by_field("arguments")
    items = [] if arguments is None else tsast.non_comment_children(arguments)
    return items[0] if len(items) == 1 and items[0].type == "type_descriptor" else None


def operand_pointee(operand: tsast.Node | None, types: TypeIndex) -> Pointee:
    """Return the shape of the operand of a cast (the operand rules of the kind cast-from-void).

    Complexity: a walk of the scopes around a name, or a look-up of a function or a data member in the index.
    """
    node = operand
    while node is not None and node.type == "parenthesized_expression":
        inner = tsast.non_comment_children(node)
        node = inner[0] if len(inner) == 1 else None
    if node is None:
        return Pointee(0, Base.UNKNOWN, "the cast has no single operand")
    kind = node.type
    if kind in ("null", "this", "string_literal", "raw_string_literal", "concatenated_string", "number_literal"):
        return Pointee(1, Base.OTHER)
    if kind == "pointer_expression":
        is_address = node.text.lstrip().startswith("&")
        return Pointee(1, Base.OTHER) if is_address else Pointee(0, Base.UNKNOWN, "it is a read through a pointer")
    if kind == "binary_expression":
        return Pointee(1, Base.OTHER)
    if kind == "call_expression":
        target = static_cast_target(node)
        if target is not None:
            return type_pointee(target, types, frozenset())
        callee = node.child_by_field("function")
        name = None if callee is None else tsast.leaf_name(callee)
        if not name:
            return Pointee(0, Base.UNKNOWN, "the parser reads no name of the function")
        if name in VOID_RESULTS:
            return Pointee(1, Base.VOID)
        if name in ADDRESS_RESULTS:
            return Pointee(1, Base.OTHER)
        return typed_pointee(types.functions(name), name, types, is_function=True)
    if kind == "identifier":
        return declared_pointee(receiver_types(node.text, node, types, is_member=False), node.text, types)
    if kind == "field_expression":
        argument = node.child_by_field("argument")
        field = node.child_by_field("field")
        name = None if field is None else tsast.leaf_name(field)
        if not name:
            return Pointee(0, Base.UNKNOWN, "the parser reads no name of the member")
        if argument is not None and argument.type == "this":
            return declared_pointee(receiver_types(name, node, types, is_member=True), name, types)
        return typed_pointee(types.members(name), name, types, is_function=False)
    return Pointee(0, Base.UNKNOWN, "it is no name, call, address or cast")


def void_casts(root: tsast.Node, types: TypeIndex) -> Iterator[tuple[tsast.Node, str, str]]:
    """Yield the keyword node, the spelling and the reason of each refused cast from a pointer to void in a root.

    A cast counts when its target is a pointer to a type that is no byte type, and the operand is a pointer to void
    or the parse tree does not show its type (the operand rules).  A source with no keyword static_cast in its bytes
    holds no site, and that test reads no node.
    """
    if VOID_CAST_KEYWORD.encode() not in root.tree.source:
        return
    for function in root.descendants("template_function"):
        cast = function.parent
        keyword = function.child_by_field("name")
        if cast is None or cast.type != "call_expression" or keyword is None:
            continue
        target = static_cast_target(cast)
        if target is None:
            continue
        shape = type_pointee(target, types, frozenset())
        if shape.depth == 0 or (shape.depth == 1 and shape.base in (Base.BYTE, Base.VOID)):
            continue
        arguments = cast.child_by_field("arguments")
        operands = [] if arguments is None else tsast.non_comment_children(arguments)
        operand = operands[0] if len(operands) == 1 else None
        source = operand_pointee(operand, types)
        if is_shown_source(source):
            continue
        spelled_operand = tsast.spelled(operand) if operand is not None else "?"
        why = (
            f"the operand `{spelled_operand}` is a pointer to void"
            if is_void_source(source)
            else f"the parse tree does not show the type of the operand `{spelled_operand}`: {source.why}"
        )
        yield keyword, f"{VOID_CAST_KEYWORD}<{tsast.spelled(target)}>", why


def line_directive(text: str) -> str | None:
    """Return the spelling of a directive when its text is `#line` or a GNU line marker, else None.

    The text is the text of a preprocessor directive of the parse tree.  The preprocessing tokens of the text come
    after the line splices, and a comment gives no token (`tsast.pp_tokens`).  The first token is `#` or its digraph
    `%:`, and the second is the name `line` or a number.  A splice in the name, a comment after `#` and the digraph
    thus give no different answer.  Complexity: linear in the length of the text.
    """
    tokens = tsast.pp_tokens(text)
    if len(tokens) < 2 or tokens[0].text not in DIRECTIVE_MARKS:
        return None
    name = tokens[1]
    if name.text != LINE_NAME and not (name.kind == NUMBER_KIND and name.text[0] in DIGITS):
        return None
    return " ".join([tokens[0].text + name.text, *(token.text for token in tokens[2:])])


def line_directives(root: tsast.Node) -> Iterator[tuple[tsast.Node, str]]:
    """Yield each line directive of a root and its spelling, in the sequence of the source (line-directive).

    Complexity: linear in the nodes of the root and in the text of each directive.
    """
    for node in root.descendants("preproc_call"):
        spelling = line_directive(node.text)
        if spelling is not None:
            yield node, spelling


def string_value(text: str) -> str:
    """Return the value of the spelling of one string literal token (warning-off).

    The prefix, the quotation marks and each escape go: an escape gives the character after its backslash, and `\\n`
    and `\\t` give a new line and a tab.  A raw string gives the text between the parentheses of its delimiter.
    Complexity: linear in the length of the spelling.
    """
    first = text.find('"')
    last = text.rfind('"')
    if first < 0 or last <= first:
        return ""
    body = text[first + 1 : last]
    if text[:first].endswith("R"):
        opening = body.find("(")
        closing = body.rfind(")")
        return body[opening + 1 : closing] if 0 <= opening < closing else ""
    pieces: list[str] = []
    index = 0
    while index < len(body):
        if body[index] == "\\" and index + 1 < len(body):
            pieces.append({"n": "\n", "t": "\t"}.get(body[index + 1], body[index + 1]))
            index += 2
        else:
            pieces.append(body[index])
            index += 1
    return "".join(pieces)


def names_warning(option: str) -> bool:
    """Return True when the option of a diagnostic pragma names a warning of WARNING_OPTIONS (warning-off).

    A warning of WARNING_LEVELLED counts also with a level or a list after `=`, such as -Wdangling-pointer=1.
    """
    name, mark, _ = option.partition("=")
    return name in WARNING_OPTIONS and (not mark or name in WARNING_LEVELLED)


def diagnostic_offs(tokens: Sequence[tsast.Token]) -> Iterator[tuple[tsast.Token, str, str]]:
    """Yield each diagnostic pragma of the tokens that stops a warning of WARNING_OPTIONS (warning-off).

    The tokens spell `GCC diagnostic ACTION "OPTION"`: after `#pragma`, in the argument of a macro that makes a
    pragma, or in the string of a _Pragma.  The action ignored stops the warning, and the action warning makes it
    less than an error.  The action ignored_attributes stops -Wattributes for the attributes of a namespace, with
    each option.  Each item is the first token, the spelling of the pragma and the reason.  Complexity: linear in the
    tokens.
    """
    for index in range(len(tokens) - 2):
        head, name, action = tokens[index], tokens[index + 1], tokens[index + 2]
        if any(token.kind != IDENTIFIER_KIND for token in (head, name, action)):
            continue
        if tsast.lexeme(head) != PRAGMA_NAMESPACE or tsast.lexeme(name) != PRAGMA_NAME:
            continue
        verb = tsast.lexeme(action)
        option = tokens[index + 3] if index + 3 < len(tokens) and tokens[index + 3].kind == STRING_KIND else None
        spelling = " ".join(token.text for token in (head, name, action, *([option] if option is not None else [])))
        if verb == PRAGMA_ATTRIBUTES_ACTION:
            yield head, spelling, WARNING_ATTRIBUTES_WHY
        elif verb in PRAGMA_ACTIONS and option is not None and names_warning(string_value(option.text)):
            yield head, spelling, WARNING_OPTION_WHY.format(option=string_value(option.text))


def operand_tokens(tokens: Sequence[tsast.Token], start: int) -> list[tsast.Token]:
    """Return the tokens between the `(` at the index START and its `)`, or no token when no `(` is there.

    Complexity: linear in the tokens of the operand.
    """
    if start >= len(tokens) or tokens[start].text != "(":
        return []
    depth = 0
    for index in range(start, len(tokens)):
        if tokens[index].text == "(":
            depth += 1
        elif tokens[index].text == ")":
            depth -= 1
            if depth == 0:
                return list(tokens[start + 1 : index])
    return list(tokens[start + 1 :])


def pragma_operator_offs(tokens: Sequence[tsast.Token]) -> Iterator[tuple[tsast.Token, str, str]]:
    """Yield each _Pragma of the tokens whose string stops a warning of WARNING_OPTIONS (warning-off).

    A _Pragma whose operand is no string literal, such as `_Pragma(#text)` in a macro body, counts too, because the
    rule cannot read the pragma that it makes.  Each item is the token _Pragma, its spelling and the reason.
    Complexity: linear in the tokens and in the strings of the operands.
    """
    for index, token in enumerate(tokens):
        if token.kind != IDENTIFIER_KIND or tsast.lexeme(token) != PRAGMA_OPERATOR:
            continue
        operand = operand_tokens(tokens, index + 1)
        spelling = f"{PRAGMA_OPERATOR}({' '.join(item.text for item in operand)})"
        if len(operand) != 1 or operand[0].kind != STRING_KIND:
            yield token, spelling, WARNING_UNREAD_WHY
            continue
        for _, _, why in diagnostic_offs(tsast.pp_tokens(string_value(operand[0].text))):
            yield token, spelling, why


def warning_offs(tree: tsast.Tree) -> Iterator[tuple[int, str, str]]:
    """Yield the zero-based row, the spelling and the reason of each site of warning-off of a file.

    The rule reads the preprocessing tokens of the whole file, so a pragma in each arm of a preprocessor conditional
    and in each macro body counts.  A comment gives no token, and a string literal is one token, so a pragma in a
    comment or in a string that is no operand of _Pragma gives no finding.  A file whose bytes hold neither the word
    of a diagnostic pragma nor _Pragma holds no site, and the rule does not lex it.  Complexity: linear in the bytes
    of the file.
    """
    if PRAGMA_NAME.encode() not in tree.source and PRAGMA_OPERATOR.encode() not in tree.source:
        return
    tokens = tsast.pp_tokens(tree.source.decode("utf-8", "replace"))
    sites = [*diagnostic_offs(tokens), *pragma_operator_offs(tokens)]
    for token, spelling, why in sorted(sites, key=lambda site: site[0].row):
        yield token.row, spelling, why


def list_names(tokens: Sequence[tsast.Token], start: int) -> Iterator[tsast.Token]:
    """Yield the tokens of an attribute list from the index START to its closing bracket, less the arguments in it.

    Complexity: linear in the tokens of the list.
    """
    depth = 0
    for index in range(start, len(tokens)):
        if tokens[index].text in OPENING_BRACKETS:
            depth += 1
        elif tokens[index].text in CLOSING_BRACKETS:
            if depth == 0:
                return
            depth -= 1
        elif depth == 0:
            yield tokens[index]


def const_attributes(tree: tsast.Tree) -> Iterator[tuple[int, str]]:
    """Yield the zero-based row and the spelling of each attribute const of GCC in a file (const-attribute).

    The attribute has three forms: `gnu::const`, a `const` in the list after `using gnu:`, and a `const` in the list
    of `__attribute__((...))`.  The tokens of the whole file count, so an attribute in each arm of a preprocessor
    conditional and in each macro body is a site.  The rule lexes only a file with a CONST_HINT, because most files
    hold no such part.  That test reads the bytes with no line splice, because a splice can cut a name.  Complexity:
    linear in the bytes of the file.
    """
    if CONST_HINT.search(tree.source.replace(b"\\\r\n", b"").replace(b"\\\n", b"")) is None:
        return
    tokens = tsast.pp_tokens(tree.source.decode("utf-8", "replace"))
    for index, token in enumerate(tokens[:-2]):
        following, third = tokens[index + 1], tokens[index + 2]
        if token.text in GNU_NAMESPACES and following.text == "::" and third.text in CONST_NAMES:
            yield third.row, f"{token.text}::{third.text}"
        elif token.text in GNU_NAMESPACES and following.text == ":" and index > 0 and tokens[index - 1].text == "using":
            for name in list_names(tokens, index + 2):
                if name.text in CONST_NAMES:
                    yield name.row, f"using {token.text}: {name.text}"
        elif token.text in ATTRIBUTE_KEYWORDS and following.text == "(" and third.text == "(":
            for name in list_names(tokens, index + 3):
                if name.text in CONST_NAMES:
                    yield name.row, f"{token.text}(({name.text}))"


def covers_row(node: tsast.Node, row: int) -> bool:
    """Return True when a node holds a character of the zero-based row: a node that ends at the start of the row
    does not hold it."""
    end_row, end_column = node.end
    return node.start[0] <= row and (row < end_row or (row == end_row and end_column > 0))


def row_holder(root: tsast.Node, row: int) -> str:
    """Return the holder of a site at a zero-based row of a file (the entity of warning-off and const-attribute).

    The holder is `#define NAME` for a site in a macro definition, and the holder of the deepest node at the row for
    each other site (holder_of).  Complexity: the depth of the tree times the children of each node on the way.
    """
    node = root
    child = next((item for item in node.children if covers_row(item, row)), None)
    while child is not None:
        node = child
        child = next((item for item in node.children if covers_row(item, row)), None)
    define = node if node.type in DEFINE_NODES else node.ancestor_of_type(*DEFINE_NODES)
    if define is not None:
        name = define.child_by_field("name")
        return f"#define {tsast.lexeme(name) if name is not None else '?'}"
    return holder_of(node)


def holds(roots: tuple[str, ...], path: str, others: tuple[str, ...] = ()) -> bool:
    """Return True when a file is in one of the roots of a kind, and in none of the other directories."""
    return path.startswith(roots) and not path.startswith(others)


def scope_holder(node: tsast.Node) -> str:
    """Return the scope of a node in no function: the names of its namespaces and its classes, or `-`."""
    parts = [tsast.ANONYMOUS_NAMESPACE if part == "" else part for part in tsast.namespace_path(node)]
    classes: list[str] = []
    holder = node.ancestor_of_type(*HOLDER_CLASSES)
    while holder is not None:
        name = holder.child_by_field("name")
        classes.insert(0, (tsast.leaf_name(name) or "?") if name is not None else "?")
        holder = holder.ancestor_of_type(*HOLDER_CLASSES)
    return "::".join([*parts, *classes]) or "-"


def holder_of(node: tsast.Node) -> str:
    """Return the holder of a site of a file: the signature of its function, or its scope (the entity)."""
    return tsast.function_signature(node) or scope_holder(node)


def finding(kind: str, path: str, line: int, entity: str, why: str = "") -> check_report.Finding:
    """Return the error of one site of a kind (the entity)."""
    message = {
        RESERVE_KIND: RESERVE_MESSAGE,
        STREAM_KIND: STREAM_MESSAGE,
        START_KIND: START_MESSAGE,
        CAST_KIND: CAST_MESSAGE,
        CONST_CAST_KIND: CONST_CAST_MESSAGE,
        LINE_KIND: LINE_MESSAGE,
        WARNING_KIND: WARNING_MESSAGE,
        CONST_ATTRIBUTE_KIND: CONST_ATTRIBUTE_MESSAGE,
        VOID_CAST_KIND: VOID_CAST_MESSAGE,
    }[kind]
    return check_report.Finding("error", path, line, RULE, message.format(entity=entity, why=why), kind, entity)


@dataclass(frozen=True, slots=True)
class Kinds:
    """The kinds that read one file, less line-directive, warning-off and const-attribute, which read each file."""

    reserve: bool
    stream: bool
    start: bool
    cast: bool
    void_cast: bool

    @classmethod
    def of(cls, path: str) -> Self:
        """Return the kinds with directories that hold a file, or no kind for a file in a directory that none reads."""
        void_cast = not path.startswith(VOID_CAST_EXCLUDED)
        if has_directory(path, EXCLUDED_DIRECTORIES):
            return cls(False, False, False, False, void_cast)
        return cls(
            holds(RESERVE_ROOTS, path),
            holds(RUNTIME_DIRECTORIES, path),
            holds(START_ROOTS, path, START_EXCLUDED),
            holds(CAST_ROOTS, path),
            void_cast,
        )

    @property
    def reads_sites(self) -> bool:
        """Return True when one of the kinds reads the file, so the rule reads its tree and its macro bodies."""
        return self.reserve or self.stream or self.start or self.cast or self.void_cast


# The kinds of a file that only cast-from-void reads, such as a file of test/.
ONLY_VOID_CAST = Kinds(reserve=False, stream=False, start=False, cast=False, void_cast=True)


def is_void_cast_token(tokens: Sequence[tsast.Token], index: int) -> bool:
    """Return True when a token of an unparsed body starts a static_cast to a pointer to a type that is no byte type.

    The tokens between `<` and its `>` are the target.  The target counts when its last token other than const and
    volatile is `*`, and when its other words do not spell void or a byte type behind one pointer.  Complexity:
    linear in the tokens of the target.
    """
    if tsast.lexeme(tokens[index]) != VOID_CAST_KEYWORD or index + 2 >= len(tokens) or tokens[index + 1].text != "<":
        return False
    depth = 1
    target: list[str] = []
    for token in tokens[index + 2 :]:
        if token.text == "<":
            depth += 1
        elif token.text in (">", ">>"):
            depth -= len(token.text)
            if depth <= 0:
                break
        target.append(token.text)
    words = [word for word in target if word not in ("const", "volatile")]
    if not words or words[-1] != "*":
        return False
    spelled = " ".join(words[:-1]).replace(" ::", "::").replace(":: ", "::")
    return not (words.count("*") == 1 and spelled in TOKEN_UNREAD_TARGETS)


def file_findings(tree: tsast.Tree, kinds: Kinds, types: TypeIndex, casts: TypeIndex) -> Iterator[check_report.Finding]:
    """Yield the error of each site of the kinds of one file, but not of its macro bodies.

    Args:
        tree: The tree of the file
        kinds: The kinds that read the file
        types: The classes and the aliases of the files of the kind vector-reserve
        casts: The classes, the aliases, the functions and the data members that the file sees, for cast-from-void
    """
    path = tree.path.as_posix()
    if kinds.void_cast:
        for node, spelling, why in void_casts(tree.root, casts):
            yield finding(VOID_CAST_KIND, path, node.line, f"{holder_of(node)}: {spelling}", why)
    if kinds.reserve:
        for node, callee, why in reserve_calls(tree.root, types):
            yield finding(RESERVE_KIND, path, node.line, f"{holder_of(node)}: {callee}", why)
    if kinds.stream:
        for node, spelling in stream_references(tree.root):
            yield finding(STREAM_KIND, path, node.line, f"{holder_of(node)}: {spelling}")
    if kinds.start:
        for node, spelling in start_references(tree.root, types.std_names(tree), False):
            yield finding(START_KIND, path, node.line, f"{holder_of(node)}: {spelling}")
    if kinds.cast:
        for kind, node, spelling in cast_references(tree.root):
            yield finding(kind, path, node.line, f"{holder_of(node)}: {spelling}")


def body_findings(
    body: tsast.MacroBody, kinds: Kinds, types: TypeIndex, casts: TypeIndex
) -> Iterator[check_report.Finding]:
    """Yield the error of each site of the kinds of the file of one macro body, in the body (the macro bodies).

    The two indexes are the indexes of file_findings().
    """
    path = PurePosixPath(body.define.tree.path).as_posix()
    holder = f"#define {body.name}"
    names = types.std_names(body.define.tree)
    if body.is_parsed:
        sites: list[tuple[str, tsast.Node, str, str]] = []
        if kinds.void_cast:
            sites += [
                (VOID_CAST_KIND, node, spelling, why) for node, spelling, why in void_casts(body.tree.root, casts)
            ]
        if kinds.reserve:
            sites += [(RESERVE_KIND, node, callee, why) for node, callee, why in reserve_calls(body.tree.root, types)]
        if kinds.stream:
            sites += [(STREAM_KIND, node, spelling, "") for node, spelling in stream_references(body.tree.root)]
        if kinds.start:
            sites += [
                (START_KIND, node, spelling, "") for node, spelling in start_references(body.tree.root, names, True)
            ]
        if kinds.cast:
            sites += [(kind, node, spelling, "") for kind, node, spelling in cast_references(body.tree.root)]
        for kind, node, spelling, why in sites:
            yield finding(kind, path, body.origin(node)[0] + 1, f"{holder}: {spelling}", why)
        return
    tokens = tsast.pp_tokens(body.text, body.first_row)
    for index, token in enumerate(tokens):
        if token.kind != "identifier":
            continue
        entity = f"{holder}: {tsast.lexeme(token)}"
        if kinds.void_cast and is_void_cast_token(tokens, index):
            yield finding(VOID_CAST_KIND, path, token.row + 1, entity, TOKEN_VOID_CAST_WHY)
        if kinds.reserve and is_reserve_token(tokens, index):
            yield finding(RESERVE_KIND, path, token.row + 1, entity, TOKEN_RESERVE_WHY)
        if kinds.stream and is_stream_token(tokens, index):
            yield finding(STREAM_KIND, path, token.row + 1, entity)
        if kinds.start and is_start_token(tokens, index, names):
            yield finding(START_KIND, path, token.row + 1, entity)
        if kinds.cast and tsast.lexeme(token) in CAST_KINDS:
            yield finding(CAST_KINDS[tsast.lexeme(token)], path, token.row + 1, entity)


def line_findings(tree: tsast.Tree) -> list[check_report.Finding]:
    """Return the error of each line directive, each pragma that stops a warning and each attribute const of a file."""
    path = tree.path.as_posix()
    return [
        *(
            finding(LINE_KIND, path, node.line, f"{holder_of(node)}: {spelling}")
            for node, spelling in line_directives(tree.root)
        ),
        *(
            finding(WARNING_KIND, path, row + 1, f"{row_holder(tree.root, row)}: {spelling}", why)
            for row, spelling, why in warning_offs(tree)
        ),
        *(
            finding(CONST_ATTRIBUTE_KIND, path, row + 1, f"{row_holder(tree.root, row)}: {spelling}")
            for row, spelling in const_attributes(tree)
        ),
    ]


def is_header(path: str) -> bool:
    """Return True for a header."""
    return PurePosixPath(path).suffix in HEADER_SUFFIXES


def findings(context: TsastContext) -> list[check_report.Finding]:
    """Give an error for each line directive, each pragma that stops a warning and each attribute const of the scope,
    and for each site of each other kind in the files of its directories (the nine kinds, the scope).

    The index of the headers comes first, because the kind cast-from-void reads it in each source.  The workers of
    the engine then share it (assay.guard.engines.tsast.runner).
    """
    paths = context.scope_files()
    header_trees = list(context.trees([path for path in paths if is_header(path) and Kinds.of(path).void_cast]))
    headers = TypeIndex(header_trees)
    headers.prepare()

    def of_file(tree: tsast.Tree) -> list[check_report.Finding]:
        """Return the errors of the lines of a file, and those of a source that only cast-from-void reads."""
        found = line_findings(tree)
        kinds = Kinds.of(tree.path.as_posix())
        if kinds == ONLY_VOID_CAST and not is_header(tree.path.as_posix()):
            casts = TypeIndex([tree], headers)
            found += file_findings(tree, kinds, casts, casts)
            # The macro bodies of a source hold no site when its bytes hold no static_cast.
            for body in context.macro_bodies([tree]) if VOID_CAST_KEYWORD.encode() in tree.source else []:
                found += body_findings(body, kinds, casts, casts)
        return found

    found = [each for errors in context.from_trees(paths, of_file) for each in errors]
    # The other files need the index of all files of the kind vector-reserve, so this process holds their trees.
    held = {tree.path.as_posix(): tree for tree in header_trees}
    kinds_of = {path: Kinds.of(path) for path in paths}
    wanted = [path for path in paths if kinds_of[path].reads_sites]
    wanted = [path for path in wanted if is_header(path) or kinds_of[path] != ONLY_VOID_CAST]
    held.update((tree.path.as_posix(), tree) for tree in context.trees([path for path in wanted if path not in held]))
    kept = [held[path] for path in wanted if path in held]
    types = TypeIndex([tree for tree in kept if kinds_of[tree.path.as_posix()].reserve])
    types.prepare()

    def of_kept(trees: list[tsast.Tree]) -> list[list[check_report.Finding]]:
        """Return the errors of the sites of each file, and then those of its macro bodies."""
        # A source file sees its own declarations and the declarations of the headers.
        casts_of = {
            tree.path.as_posix(): headers if is_header(tree.path.as_posix()) else TypeIndex([tree], headers)
            for tree in trees
        }
        errors = {
            path: list(file_findings(tree, kinds_of[path], types, casts_of[path]))
            for path, tree in ((tree.path.as_posix(), tree) for tree in trees)
        }
        for body in context.macro_bodies(trees):
            path = PurePosixPath(body.define.tree.path).as_posix()
            errors[path] += body_findings(body, kinds_of[path], types, casts_of[path])
        return [errors[tree.path.as_posix()] for tree in trees]

    return found + [each for errors in in_batches(kept, lambda tree: len(tree.source), of_kept) for each in errors]
