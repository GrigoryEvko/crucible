"""codegen-shapes — a hot operation of a core family adds no instruction to its raw code, and a constant-time primitive has no branch.

Parts
    The rule reads the compile database of a build
    (assay.guard.engines.elf.runner, the build), and it has two parts:
      core           the probe pairs of test/shape/core_shapes.cpp (the pairs)
      constant-time  the wrappers of the primitives of foundation::core::ct (the wrappers)
    The core part reads the compile of the probe unit, and the
    constant-time part reads the compile of the release unit
    test/ct/dudect.cpp.  A build with no such compile is an error.  The
    expectations apply to x86_64.  On a host of a different architecture,
    the rule does not apply (exit 77).  A plant gives its parts with rows
    "part NAME" of its plant.txt.

Targets
    The rule compiles each unit for each target of TARGETS: the x86-64
    baseline, x86-64-v3 and x86-64-v4.  It removes each word of the command
    that starts with TARGET_WORDS, and it adds the word -march=TARGET.  A
    word such as -march=native names the processor of the host, and a
    different host then gives different code.  Thus each host gives the
    same verdict for the same tree.  Each finding and each count names its
    target.  The walk and the normalization read the instructions of x86-64
    only.

Pairs
    test/shape/core_shapes.cpp holds two functions for each probe of PROBES.
    The function NAME does one hot operation of a family of
    include/foundation/core.  The function NAME_raw does the same work with
    the raw code that the family replaces:
      * A std::atomic operation
      * A loop on a raw pointer
      * memcpy or memset
      * An access through std::unique_ptr or std::optional
      * std::unreachable
      * A contract_assert
      * The hand match that a combinator of Option or Result replaces.  The
        match pairs with its own raw form in a different pair.
    test/shape/CMakeLists.txt compiles the unit with the flags of the
    foundation library of the build.  Each build then compares the two
    functions of a pair with its own level, `-fharden-` flags and contract
    semantic, for each target (the targets).  A probe declares the
    differences that its family side can add (the verdict).  A plant gives
    its probes with rows of its plant.txt, and PROBES does not apply to it:

        probe NAME [check=KIND[,KIND...]] [branch=yes] [calls=NAME[,NAME...]] [longer=N] | CLAIM

Flags of the pairs
    The probe unit must have the code words of each unit of the target
    foundation, and no other code word.  A code word is a word of the compile
    command that changes the code.  The level, a sanitizer, a `-fharden-`
    flag and the contract semantic count too.  A word that starts with
    TARGET_WORDS does not count, because each compile of the rule replaces
    it (the targets).  Each foundation unit must have the same code words.
    A word that does not change the code, such as a warning, an include
    directory or the debug information, is no code word.

Compiles
    The rule compiles the probe unit again into a scratch directory, one
    time for each target, with the command of the compile database less each
    word that starts with SANITIZER_WORDS.  A sanitizer adds a test to each
    memory access, and the test is not a part of the code of an operation.
    The pattern fill of the preset ubsan-strict (PATTERN_FILL) adds a store
    to each byte of a local with no initializer, and it is not a part of
    that code either: the command takes the zero fill in its place, which
    each build that ships has.
    The verdict reads these compiles.  When the command holds a sanitizer
    word, the rule also compiles the command with its sanitizer words for
    the first target.  The run then prints the counts of each pair with the
    sanitizer, and it gives no verdict for them.  Each compile of the two
    parts starts at the same time as the others, because no compile needs a
    different one.  Each one holds a slot of the jobserver
    (assay.core.jobserver, the slots of a process).  A run after a change of
    a header of the base reads the code of the change.

Walk
    The rule disassembles the object with assay.readers.objdump.  A function
    has a hot part, and it can have a cold part, `NAME [clone .cold]` in a
    section .text.unlikely.  The walk reads the instructions of the two parts,
    with no nop that aligns the code.  An instruction is on a returning path
    when a path from the entry of the hot part goes to it.  A path from it
    must also go to a ret, or to a jump to a different function.  These
    instructions end a path that does not return:
      - a trap: ud2, int3 or hlt
      - a call of a function that does not return (NORETURN_NAMES,
        NORETURN_PREFIXES, and a name with the end NORETURN_SUFFIX)
      - a call before a trap, or at the end of its part.
    A path that does not return is a failure path.  Its kind is the first
    kind of FAILURE_KINDS that has a callee of the path, or trap when the
    path has no such callee.  The verdict reads only the instructions on
    returning paths, in the sequence of their addresses, the hot part first.

Normalization
    Each instruction becomes one text:
      - A general register becomes g64, g32, g16 or g8 for its width.  A
        vector register becomes v128, v256 or v512, and each register `k0`
        to `k7` becomes k.  rsp, rbp, rip, fs and gs keep their names,
        because each one has a specified role.  Two functions with a
        difference only in the allocation of their registers then give the
        same texts.
      - A jump in the function becomes the kind of its target: "->" for code
        that returns, "<-" for the edge of a loop, and "!KIND" for a failure
        path of the kind KIND.  The edge of a loop goes to an earlier
        instruction of the same part, and a path from that instruction comes
        back to the jump.  A jump back to code that does not come back, such
        as an entry block after a tail, is "->".  A conditional jump with one
        returning edge and one failure path names the failure path.
      - A relocation replaces its address with its symbol.  A call and a tail
        jump name their callee.  A local constant .LC12 becomes .LC, and a
        different section symbol, such as a switch table, keeps only the
        kind of its section.  The displacement of rip goes.
      - A displacement of zero goes.  An address on rbp or r13 has no form
        with no displacement, so the assembler writes a zero there.  The
        choice of the register then does not change the text.
      - The mnemonic keeps its lock or rep prefix.  A constant operand and
        each other displacement stay.

Verdict
    The rule finds one longest subsequence of the texts of the two
    functions.  The family-only instructions are the instructions of NAME
    that are not in it.  Each family-only instruction has one class:
      check     a conditional jump into a failure path
      branch    a jump into returning code
      call      a call, or a jump to a different function
      division  div or idiv
      indexed   a memory operand with an index register, other than lea and
                a store of STORE_MNEMONICS (an indexed load)
      plain     each other instruction.
    These family-only instructions are errors:
      - A check of a kind that the probe does not declare with check=KIND.
        In a unit with a flag of HARDENING_FLAGS, a check of the kind trap
        is a second test of a compare or of an edge of a branch.  The rule
        accepts two such checks for each family-only check and branch that
        the probe declares.
      - A branch, when the probe does not declare branch=yes.
      - A call of a callee that the probe does not declare with calls=NAME.
      - A division, and an indexed load.
      - An instruction in a loop of NAME, when the probe does not declare
        branch=yes.  A loop is the instructions on a path from the target of
        a jump "<-" back to that jump.
    An instruction of the two functions with an operand that the reader gives
    as `Opaque` is an error, because its class is not known.
    The two functions must hold the same locked instructions (a lock prefix,
    or xchg with a memory operand).  The family side then does the same atomic
    work.  A probe that declares no check, branch and call must give NAME at
    most the count of instructions of NAME_raw, plus N when it declares
    longer=N.  longer=N gives no other permission: a family-only check,
    branch, call or instruction in a loop stays an error.  The raw side can
    do more work, such as a spill to the stack.  The family side can also do
    the same work with different plain instructions.

Costs
    A probe that declares a difference has a known cost on the hot path.
    When its family side has more instructions than its raw side, the run
    gives a plain line with the two counts and the family-only instructions
    (cost_lines()).  The line is no finding, and it fails nothing.  A run
    with --warnings-dir writes these lines to the numbers file of the rule,
    and `guard warnings` prints them after a test run (assay.core.report,
    the numbers files).  The cost then stays in the output of each test
    run.  The run also prints the counts of each pair, and the disassembly
    of the two functions of a probe with an error.

Wrappers
    The rule compiles one wrapper for each constant-time primitive of
    foundation::core::ct and each unsigned width.  It also compiles one wrapper of the
    eq of a static extent for each length of STATIC_EQ_LENGTHS.  It compiles
    them with the flags of each variant of a kind of build, for each target
    (the targets).  In the disassembly of each wrapper it refuses:
      - a conditional branch (each jcc, jrcxz and loop): its direction shows
        the operand that it tests
      - a call, or a jump to a different function: the rule cannot see the
        code that it gets to
      - div or idiv: their latency changes with the operands
      - a memory operand with an index register: a load that a secret
        indexes shows the index through the cache
      - an operand that the reader gives as `Opaque`: the rule cannot see what
        it reads
    The eq of a dynamic length is no wrapper, because its loop branches on
    the length, which is public.  The taint tests of test/ct cover it.

Flags of the wrappers
    Each build takes the code words of the foundation units, with no word
    that changes with the kind of build (PER_BUILD).  The rule also removes
    the words that no variant holds (DROPPED).  Each variant adds its words
    and its levels:
      debug    DEBUG_FLAGS, at -O1
      release  the words of the release unit that change with the kind of
               build, at -O2 and -O3
      `verify` the release words with the contract semantic enforce and
               with no NDEBUG, at -O3.
    crucible_release_code_target() of cmake/CodeFlags.cmake gives the
    release unit the code of a Release build in each build type.  The preset
    `verify` gives the words of its variant.  The rule removes the level and
    the target from the words of PER_BUILD of the foundation units.  The
    words that stay must be the words of one variant.  A new flag of one kind
    of build then fails the rule in a build of that kind, until a variant has
    it.

Censuses
    A reflection walk in the wrapper unit stops its compile when the
    namespace of the primitives holds a function with no wrapper
    (COVERED_NAMES).  The rule reads the parse tree of each C++ file that
    git holds in include/, src/ and vessel/ (assay.readers.tsast).  It finds
    each name that states the constant-time grade, through role::CtCrypto or
    atom::constant_time.  A namespace alias of fixy::atom resolves.  A file
    with such a name must have its cases in CTCRYPTO_CASES.  The map is
    empty, because no production function states the grade.

Complexity: one or two compiles of the probe unit for each target, and for each pair and target one longest
subsequence, quadratic in its instructions.  Twelve compiles of the wrapper unit, and one load of each parse tree.
"""

import os
import platform
import shlex
import tempfile
from bisect import bisect_left
from collections.abc import Callable, Iterable, Iterator, Mapping, Sequence
from dataclasses import dataclass, field
from enum import StrEnum
from pathlib import Path, PurePosixPath

from assay.core import jobserver, proc
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.guard.engines.elf import runner
from assay.readers import compdb, objdump, tsast

RULE = "codegen-shapes"
# The time limit of one compile of the rule, in seconds.  It judges no compile, and it only bounds a hang, above the wall
# guard of a test of the gate (the hang guard of assay.loop.gate).  In a test, the CPU limit of each process judges a
# compile that runs away (the CPU limit of a test of assay.loop.teststep), so a loaded host does not make the rule fail.
COMPILE_LIMIT_S = proc.BUILD_S
CORE = "core"
CONSTANT_TIME = "constant-time"
PARTS = (CORE, CONSTANT_TIME)
EXPECTED_MACHINE = "x86_64"
FOUNDATION = "foundation"
PROBE_SOURCE = "test/shape/core_shapes.cpp"
PROBE_CMAKE = "test/shape/CMakeLists.txt"
RELEASE_SOURCE = "test/ct/dudect.cpp"
CT_CMAKE = "test/ct/CMakeLists.txt"
CT_HEADER = "include/foundation/core/ConstantTime.h"
# The targets of each compile of the rule, and the words of a compile command that select a target (the targets).
TARGETS = ("x86-64", "x86-64-v3", "x86-64-v4")
TARGET_WORDS = ("-march=", "-mtune=", "-mcpu=")

# ── The constants of the core part ─────────────────────────────────

# The exit function of include/foundation/core/Fatal.h and include/foundation/core/Report.h: each cold function of
# `foundation::core::detail` with a name that starts with report_.
FATAL_PREFIX = "foundation::core::detail::report_"
# The exit of CRUCIBLE_FATAL_INVARIANT of include/foundation/Platform.h, a cold [[noreturn]] function.  Its path is a
# fatal path, as the path of the exit of Fatal.h is.
INVARIANT_EXIT = "foundation::detail::fail_invariant"
RAW_SUFFIX = "_raw"
COLD_SUFFIX = " [clone .cold]"
ANONYMOUS = "(anonymous namespace)::"
# The mark of a local constant, before the number that a compare of two instructions does not read.
LOCAL_CONSTANT = ".LC"
# The prefixes that a compare of two instructions keeps.
KEPT_PREFIXES = frozenset({"lock", "rep", "repz", "repe", "repnz", "repne"})
# The words of a compile command that start a sanitizer.  The compile of the verdict has none of them (the compiles).
SANITIZER_WORDS = ("-fsanitize", "-fno-sanitize")
# The fill of a local with no initializer in the preset ubsan-strict, and the fill of each other preset
# (cmake/CodeFlags.cmake).  The pattern fill is a test instrument, as a sanitizer is: it stores a byte into each byte
# of such a local, also into the spare bytes of a sum, and no later store of the code merges with it.  The compile of
# a verdict and each variant of the wrappers take the zero fill in its place (the compiles).
PATTERN_FILL = "-ftrivial-auto-var-init=pattern"
ZERO_FILL = "-ftrivial-auto-var-init=zero"
# The flags that put a second test and a trap after a compare that gives a value (-fharden-compares), or on each edge
# of a conditional branch (-fharden-conditional-branches) (the verdict).  Each build type other than Debug takes
# -fharden-compares, and no build takes -fharden-conditional-branches (cmake/CodeFlags.cmake).  A word with the prefix
# HARDENING_OFF turns such a flag off.
HARDENING_FLAGS = ("-fharden-compares", "-fharden-conditional-branches")
HARDENING_OFF = "-fno-harden-"
# The sentence of a claim that tells the read of the tag of a plain sum (the oracle of the tag of
# include/foundation/core/Choice.h).
TAG_READ = (
    "The read of the tag has no test: each door of a slot writes the index of an alternative, and the compile "
    "refuses each byte route into a sum.  Only a test build compares the tag with the count"
)
# The number of second tests after one branch: one on each of its two edges.
HARDENING_TESTS = 2
# The kinds of a failure path, the first kind first, each with the prefixes of the names of its callees (the walk).
FAILURE_KINDS: tuple[tuple[str, tuple[str, ...]], ...] = (
    ("fatal", (FATAL_PREFIX, INVARIANT_EXIT)),
    ("contract", ("handle_contract_violation",)),
    ("assertion", ("std::__glibcxx_assert_fail",)),
    ("stack", ("__stack_chk_fail",)),
    ("exit", ("abort", "exit", "_exit", "std::terminate", "__cxa_throw", "__cxa_rethrow", "std::__throw_")),
    ("sanitizer", ("__asan_report_", "__ubsan_handle_")),
)
TRAP = "trap"
CHECK_KINDS = frozenset({*(kind for kind, _ in FAILURE_KINDS), TRAP})
# The callees that do not return.  A call of one ends its path (the walk).
NORETURN_NAMES = frozenset(
    {"abort", "exit", "_exit", "std::terminate", "__cxa_throw", "__cxa_rethrow", "__stack_chk_fail"}
)
NORETURN_PREFIXES = (
    FATAL_PREFIX,
    INVARIANT_EXIT,
    "std::__glibcxx_assert_fail",
    "std::__throw_",
    "__asan_report_",
    "__ubsan_handle_builtin_unreachable",
)
# The end of the name of an UBSan handler that stops the program.
NORETURN_SUFFIX = "_abort"
TRAP_MNEMONICS = frozenset({"ud2", "int3", "hlt"})
DIVISIONS = frozenset({"div", "idiv"})
# The mnemonics that calculate an address and read no memory.
ADDRESS_ONLY = frozenset({"lea"})
# The moves that write their first operand and read no other memory.  With a memory first operand, such a move is a
# store, and an index register in its address is only a form of that address (the verdict).
STORE_MNEMONICS = frozenset(
    {
        "mov",
        "movnti",
        "movd",
        "movq",
        "movss",
        "movsd",
        "movaps",
        "movups",
        "movapd",
        "movupd",
        "movdqa",
        "movdqu",
        "vmovd",
        "vmovq",
        "vmovss",
        "vmovsd",
        "vmovaps",
        "vmovups",
        "vmovapd",
        "vmovupd",
        "vmovdqa",
        "vmovdqu",
        "vmovdqa32",
        "vmovdqa64",
        "vmovdqu8",
        "vmovdqu16",
        "vmovdqu32",
        "vmovdqu64",
    }
)
# The callee of a call or a jump with no symbol: a call in the object, or a jump through a register.
LOCAL_CALLEE = "<local>"
INDIRECT_CALLEE = "<indirect>"
# The distance from the address of a 32-bit relocation of a jump to the end of the jump.
JUMP_FIELD = 4
# The register names of x86-64 that keep their names, because each one has a specified role (the normalization).
FIXED_REGISTERS = frozenset({"rsp", "esp", "sp", "spl", "rbp", "ebp", "bp", "bpl", "rip", "fs", "gs"})
# The base of an address that the normalization gives no displacement.
RIP = "rip"
# The operands of xchg ax,ax, the nop of two bytes that aligns the code.
XCHG_PADDING = (objdump.Register("ax"), objdump.Register("ax"))
# The four legacy registers with a high byte, the two with no high byte, and the vector classes.
HIGH_BYTE_REGISTERS = ("a", "b", "c", "d")
INDEX_REGISTERS = ("si", "di")
VECTOR_CLASSES = (("xmm", "v128"), ("ymm", "v256"), ("zmm", "v512"))
MASK_CLASS = "k"
PROBE_KEYS = frozenset({"check", "branch", "calls", "longer"})
YES = "yes"
LIST_SEPARATOR = ","
# The words of a compile command that do not change the code.  An option of SEPARATE_VALUE takes the next word as
# its value.  The define of the allocator (cmake/HeapDoor.cmake) changes the code of src/foundation/os/Heap.cpp only,
# and no wrapper and no pair compiles that file.  The define of the inline door changes where an owner with a constant
# layout takes its block.  The pairs of a Box read the form with the call, which each build has, and the pairs
# constant_block_take and constant_block_release read the inline form in each build.
SEPARATE_VALUE = frozenset({"-o", "-c", "-MF", "-MT", "-MQ", "-I", "-isystem", "-iquote", "-include", "-x"})
NOT_CODE_WORDS = frozenset({"-MD", "-MMD"})
NOT_CODE_PREFIXES = (
    "-W",
    "-pedantic",
    "-fdiagnostics-",
    "-fno-diagnostics-",
    "-ftemplate-backtrace-limit=",
    "-fconstexpr-ops-limit=",
    "-fplugin=",
    "-fplugin-arg-",
    "-fdebug-prefix-map=",
    "-ffile-prefix-map=",
    "-fmacro-prefix-map=",
    "-fmessage-length=",
    "-g",
    "-I",
    "-isystem",
    "-iquote",
    "-DCRUCIBLE_HEAP_ON_HEARTH=",
    "-DCRUCIBLE_HEAP_DOOR_INLINE=",
)

# ── The constants of the constant-time part ────────────────────────

WIDTHS = (("u8", "std::uint8_t"), ("u16", "std::uint16_t"), ("u32", "std::uint32_t"), ("u64", "std::uint64_t"))
CT_NAMESPACE = "::foundation::core::ct"
# 8 is the tag length of include/fixy/SipHash.h.  12 has bytes after its last word of eight bytes.  16 fills a
# vector of SSE, and 32 fills a vector of AVX.
STATIC_EQ_LENGTHS = (8, 12, 16, 32)
DEBUG_FLAGS = ("-D_GLIBCXX_ASSERTIONS=1", "-D_GLIBCXX_SANITIZE_VECTOR=1")
OBSERVE = "-fcontract-evaluation-semantic=observe"
ENFORCE = "-fcontract-evaluation-semantic=enforce"
NDEBUG = "-DNDEBUG"
# The flags that change with the kind of build.  The rule removes them from the words of the compile database, and
# each variant adds its own flags.
PER_BUILD = (
    "-O",
    "-march=",
    "-mtune=",
    "-mcpu=",
    "-fharden-",
    "-fno-harden-",
    "-fcontract-evaluation-semantic=",
    "-DNDEBUG",
    "-UNDEBUG",
    "-D_GLIBCXX_ASSERTIONS",
    "-D_GLIBCXX_SANITIZE_VECTOR",
)
# The flags of PER_BUILD that the rule replaces with each level of a variant and each target of TARGETS.
SWEPT = ("-O", *TARGET_WORDS)
# The flags that no variant holds: the sanitizers, the profile flags, the analyzer and the macro of the quarantine
# plugin.
DROPPED = (
    "-fsanitize",
    "-fno-sanitize",
    "-fprofile-",
    "-fno-profile-",
    "-fbranch-probabilities",
    "-fauto-profile",
    "-DCRUCIBLE_PGO",
    "-fanalyzer",
    "-DCRUCIBLE_QUARANTINE_ACTIVE",
)
# The functions that the namespace of the primitives can hold.  A new one fails the reflection census until it has a
# wrapper.
COVERED_NAMES = ("mask_from_bit", "select", "eq", "less", "is_zero", "cswap")
# The production files that state the constant-time grade, each with the wrappers of its functions.  A case is the
# name of a wrapper, the flag of a wrapper that takes a pointer, and the C++ definition of an extern "C" function of
# that name.  The map is empty: no production function states the grade.
CTCRYPTO_CASES: dict[str, tuple[tuple[str, bool, str], ...]] = {}
# The files that hold the definition of the role, of the atom or of the rules that read them.  A name there is part
# of a definition or of a self-test, and it gives the grade to no function.
CTCRYPTO_DEFINITION_FILES = frozenset({"include/fixy/Atom.h", "include/fixy/Collision.h", "include/fixy/Role.h"})
CTCRYPTO_ROLE = "CtCrypto"
CTCRYPTO_ATOM = "constant_time"
CTCRYPTO_ATOM_QUALIFIERS = frozenset({"atom", "at"})
CTCRYPTO_ROOTS = ("include/", "src/", "vessel/")
# The leaf nodes of a name in the grammar of the kit that can spell a grade.
NAME_LEAVES = ("identifier", "type_identifier", "namespace_identifier", "field_identifier")
# The nodes of a name above its leaf node, up to the node that holds the full name.
NAME_OWNERS = frozenset({"template_type", "template_function", "template_method"})
# The registers of a memory operand that give no address from a secret.
PUBLIC_REGISTERS = frozenset({"rsp", "rip"})


class CompileFailed(RuntimeError):
    """A compile or a disassembly of the rule fails."""


# ── The probes ─────────────────────────────────────────────────────


@dataclass(frozen=True, slots=True)
class Probe:
    """The declaration of one pair of functions of the probe unit (the verdict).

    `checks` holds the kinds of the failure paths that the family side can add a check into, `branches` lets the
    family side add a branch and work in a loop, and `calls` holds the callees that the family side can add.
    `longer` gives the number of instructions that the family side can add outside its loops, with no check, branch
    or call.
    """

    name: str
    claim: str
    checks: tuple[str, ...] = ()
    branches: bool = False
    calls: tuple[str, ...] = ()
    longer: int = 0

    @property
    def declares_cost(self) -> bool:
        """True when the probe declares a difference that its family side can add."""
        return bool(self.checks or self.branches or self.calls or self.longer)

    @property
    def declares_structure(self) -> bool:
        """True when the probe declares a check, a branch or a call, and the count of its family side has no limit."""
        return bool(self.checks or self.branches or self.calls)


# The function that holds the looks of a receive of a dialog, for the asker of the probe dialog_hear.
DIALOG_LOOKS = (
    "foundation::core::Option<foundation::core::TurnLines<unsigned long, (foundation::core::TurnHalf)1>::value_type> "
    "fixy::concurrent::TurnWire<unsigned long, unsigned long, dialog_probe::DialogOwner>::"
    "hear_<foundation::core::TurnLines<unsigned long, (foundation::core::TurnHalf)1>, "
    "fixy::concurrent::TurnWire<unsigned long, unsigned long, dialog_probe::DialogOwner>::"
    "Position<foundation::core::TurnLines<unsigned long, (foundation::core::TurnHalf)1>, "
    "fixy::concurrent::TurnAskerRole> >"
)

# The declarations.  A probe with no declaration claims that its family operation adds no instruction to its raw
# code.  The claim of a probe with a declaration tells its cost.  When the family side of such a pair is longer, each
# run gives a plain line with the counts of the pair (the costs).
PROBES: tuple[Probe, ...] = (
    Probe("atomic_load", "load_acquire is the acquire load of std::atomic"),
    Probe("atomic_store", "store_release is the release store of std::atomic, with no lock"),
    Probe("atomic_exchange", "exchange_acq_rel is the xchg of std::atomic"),
    Probe("atomic_cas", "cas_acq_rel is the lock cmpxchg of std::atomic"),
    Probe(
        "atomic_cas_pair",
        "cas_acq_rel of a value of two words keeps the value in a register.  std::atomic stores the expected value "
        "on the stack",
    ),
    Probe("atomic_fetch_add", "fetch_add_acq_rel is the lock xadd of std::atomic"),
    Probe("atomic_fetch_sub", "fetch_sub_acq_rel is the neg and lock xadd of std::atomic"),
    Probe("atomic_fetch_or", "fetch_or_acq_rel is the lock cmpxchg loop of std::atomic"),
    Probe("atomic_fetch_and", "fetch_and_acq_rel is the lock cmpxchg loop of std::atomic"),
    Probe(
        "atomic_fetch_max",
        "fetch_max_acq_rel is a lock cmpxchg loop with a branch that does not write when the value stays the same.  "
        "The raw form writes each time, and its loop has a different shape",
        branches=True,
    ),
    Probe(
        "atomic_fetch_min",
        "fetch_min_acq_rel is a lock cmpxchg loop with a branch that does not write when the value stays the same.  "
        "The raw form writes each time, and its loop has a different shape",
        branches=True,
    ),
    Probe("atomic_cas_weak", "cas_weak_acq_rel is the lock cmpxchg of the weak swap of std::atomic"),
    Probe("atomic_fetch_xor", "fetch_xor_acq_rel is the lock cmpxchg loop of std::atomic"),
    Probe("count_fetch_add", "fetch_add_relaxed of a count is the lock xadd of a relaxed std::atomic counter"),
    Probe("count_load", "load_acquire of a count is the load of a relaxed std::atomic counter"),
    Probe("tally_add", "Tally::add is the lock add of a relaxed std::atomic counter"),
    Probe("tally_read", "Tally::read is the load of a relaxed std::atomic counter"),
    Probe(
        "atomic_cas_seq_cst",
        "cas_seq_cst is the lock cmpxchg of the strong swap of std::atomic with seq_cst order and relaxed failure",
    ),
    Probe(
        "count_seed_claim",
        "a seed of a count and its swap of relaxed order are the relaxed load and the weak swap loop of std::atomic",
    ),
    Probe(
        "claim_is_held", "is_held_by_caller is the relaxed load of the holder and its compare with the thread pointer"
    ),
    Probe("claim_try", "try_claim_by_caller is the lock cmpxchg of the free holder to the thread pointer"),
    Probe(
        "wide_monotonic_bump",
        "the bump of a WideMonotonic is the add of one to a plain 64-bit integer, with no compare",
    ),
    Probe(
        "wide_step_publish",
        "the publish of the one writer by a wide step is the add of the step to the copy and the release store of "
        "the copy, with no compare",
    ),
    Probe(
        "cyclic_cursor_read_step",
        "a read and a step of a CyclicCursor are the raw read, the step and the one compare of the wrap, with no test "
        "of the end",
    ),
    Probe("cache_line_load", "the dereference of a CacheLine gives its cell, with no instruction"),
    Probe(
        "sole_load_owned",
        "load_owned is the relaxed load of std::atomic, after one compare of the run-time id of the proof with the id "
        "that the cell keeps, and one branch to a call of the fatal exit",
        checks=("fatal",),
    ),
    Probe(
        "sole_store",
        "store_release of a cell of one writer is the release store of std::atomic, with no lock, after one compare "
        "of the run-time id of the proof with the id that the cell keeps, and one branch to a call of the fatal exit",
        checks=("fatal",),
    ),
    Probe("sole_load", "load_acquire of a cell of one writer is the acquire load of std::atomic"),
    Probe(
        "turn_publish",
        "the publish of a message of a dialog is a store of the item and a release store of its turn for each of the "
        "nine places, with no loop",
    ),
    Probe(
        "turn_own_ahead",
        "the request for the look places of the next message is one prefetchw for each of the eight places",
    ),
    Probe(
        "turn_look",
        "a look at a place is the acquire load of the turn, one compare and the load of the item",
    ),
    Probe("turn_poll", "a poll of a dialog is the acquire load of the turn, one compare and the load of the item"),
    Probe(
        "recall_slot_take",
        "a take of a slot that a second thread can recall is two loads, two stores of the mark of the owner and the "
        "store of the empty slot, with no locked instruction",
    ),
    Probe(
        "recall_slot_put",
        "a put into such a slot is two loads, two stores of the mark of the owner and the store of the value, with no "
        "locked instruction",
    ),
    Probe(
        "recall_gate_own",
        "a use of the state behind a gate is one load and two stores of the mark of the owner around the body",
    ),
    Probe(
        "dialog_send",
        "the send of a side of a dialog is its publish, the request for the lines of the next message and the step of "
        "its own count, with the check of the turn of the side.  The proof of the side costs no instruction",
    ),
    Probe(
        "dialog_hear",
        "a site of a receive of a dialog is the check of the turn of the side and one call.  In place, the looks take "
        "399 instructions at each site.  A side that hears waits for a line, so the call hides in that wait",
        calls=(DIALOG_LOOKS,),
    ),
    Probe(
        "stream_lines_visit",
        "a visit of the lines of a stream in a loop reads each item in its cell, and the address of a line of 192 "
        "bytes is one add with no division",
    ),
    Probe(
        "stream_lines_pop",
        "a pop of whole lines of a stream in a loop is one copy of 192 bytes for each line and the step of the place",
    ),
    Probe(
        "stream_lines_push",
        "a push of whole lines of a stream in a loop is one copy of 192 bytes for each line and the step of the place",
    ),
    Probe(
        "counted_lines_visit",
        "a visit of the lines of a stream with a count in each line is the acquire load of the count, one compare and "
        "the read of each item in its cell, and the address of a line is one add with no mask",
    ),
    Probe(
        "counted_lines_pop",
        "a pop of whole lines with a count in each line is the acquire load of the count, one compare and one copy of "
        "56 bytes, with no mask in the address of a line",
    ),
    Probe(
        "counted_lines_push",
        "a push of whole lines with a count in each line is two copies of 32 bytes, which hold the 56 bytes of a line, "
        "and the release store of the count, with no mask in the address of a line",
    ),
    Probe(
        "word_option_load",
        "load_acquire of a cell of an Option of a value with a word is the acquire load of the word, because the "
        "optimizer removes the check of the niche of the full Option",
    ),
    Probe(
        "word_option_store",
        "store_release of an Option of a value with a word is the release store of the word, because the optimizer "
        "removes the check of the empty word of the full Option",
    ),
    Probe(
        "size_class_some",
        "some of a size class is the byte of the class, because the niche of a class states that no door builds the "
        "byte zero, so the storage of a full Option tests no payload",
    ),
    Probe(
        "size_class_of_bytes",
        "the class of a run-time size is the raw arithmetic of one formula and one compare with the count of the "
        "classes.  No branch separates the small sizes from the others, and the mask of the key and the storage of "
        "the Option add no instruction",
    ),
    Probe(
        "ref_option_load",
        "load_acquire of a cell of an Option of a Ref is the acquire load of the pointer, because the null pointer is "
        "the empty word and the empty value of the niche, and the optimizer removes the test of the empty word",
    ),
    Probe(
        "ref_option_store",
        "store_release of an Option of a Ref is the release store of the pointer, because no Ref holds the null "
        "pointer and the optimizer removes the check of the empty word",
    ),
    Probe(
        "view_sum",
        "a range-for over a View is the loop of a raw pointer, because the optimizer removes the checks of the "
        "cursor.  Outside the loops, the family side compares the end pointer with the start, and the raw side "
        "tests the byte count",
    ),
    Probe(
        "view_loop_opaque",
        "a range-for over a View with an opaque call in its body is the loop of a raw pointer: the cursor stays in "
        "registers, so the loop tests the end one time for each step and keeps no check of a read or a step",
    ),
    Probe(
        "kept_cursor_next",
        "the next element of a kept cursor is one compare of the position with the end, one load and one step",
    ),
    Probe("view_window", "window gives its Option with no test of the niche of the Option"),
    Probe("view_prefix_up_to", "prefix_up_to is one compare and one select of the smaller count, as the raw min"),
    Probe(
        "view_append",
        "the append path is the bounds compare of the window and one memmove.  The copy into the window does no test "
        "of the lengths.  In a Release build, the family side has at most two more register moves than the raw "
        "side.  The memmove takes the place of the memcpy of the raw form, and on x86_64 glibc resolves the two to "
        "one function.  "
        "At -O1, the loop over the Option of the window keeps the test of its niche",
        branches=True,
        calls=("memmove",),
    ),
    Probe(
        "view_fill",
        "fill of bytes is the memset of the raw form.  The memset builtin accepts the null pointer of an empty View "
        "with the count 0, so the fill does no test for an empty View",
    ),
    Probe(
        "class_run_fill",
        "fill of a run of a class with members of different widths is the stores of its words, as the loop of the raw "
        "form.  No element goes through the frame, where a wide load waits for the narrow stores of the members",
    ),
    Probe(
        "view_contains",
        "contains of a View is the hand loop of a raw pointer with one exit at the first equal element, with no call "
        "and no check.  At -O3 for x86-64-v3 and x86-64-v4, the two sides are one vector loop of the compiler with "
        "the same count of instructions.  At -O3 for x86-64 and at -O1, the family side steps a pointer up to the end "
        "pointer, and the raw side steps an index, so the five instructions of each loop have different operands.  "
        "At -O1, the family side computes the end pointer with one more instruction before the loop",
        branches=True,
    ),
    Probe(
        "view_mut_copy_within",
        "copy_within of a ViewMut is the fit test of the two windows and the memmove of the raw form, with no check.  "
        "At -O3, the two sides have the same count of instructions.  At -O1, the family side keeps the four compares "
        "of the fit test as four branches to one exit, and it reads the tag of its Result with one and on each "
        "exit.  The compiler joins two compares of the raw side with two setb and one or, so the family side has two "
        "more branches and three instructions less",
        branches=True,
    ),
    Probe("fixed_array_at", "at of a FixedArray with an Index is the load of the raw subscript, with no bounds test"),
    Probe(
        "heap_array_with_element",
        "with_element of a holder Keyed of a HeapArray adds one compare of the position with the count and one "
        "branch to the fatal exit to the or of the raw subscript, with no call of the arm: the door takes no key",
        checks=("fatal",),
    ),
    Probe(
        "masked_array_with_masked",
        "with_masked of a holder Keyed of a MaskedArray is the or of the raw masked subscript, with no call of the "
        "body and no test of the storage: an empty array has the mask zero, so its read lies in the null page and "
        "faults.  The door takes no key",
    ),
    Probe(
        "heap_array_update",
        "update of a HeapArray adds one compare of the position with the count and one branch to the fatal exit to "
        "the or of the raw subscript, with no call of the body: the copy of the element and its put-back fold into "
        "the or",
        checks=("fatal",),
    ),
    Probe(
        "masked_array_update_masked",
        "update_masked of a MaskedArray is the or of the raw masked subscript, with no call of the body and no test "
        "of the storage: the copy of the element and its put-back fold into the or, and the read of an empty array "
        "lies in the null page and faults",
    ),
    Probe(
        "fixed_array_copy_from",
        "copy_from of two FixedArrays is the two copies of the raw form",
        calls=("memmove",),
    ),
    Probe(
        "keyed_holder_frame_pop",
        "a copy into two FixedArrays through the frame doors of their holders Keyed is the two copies of the raw "
        "form, with no copy of an element into a frame: no door takes a key, the key of a holder is an empty member, "
        "and the doors lend the runs in place.  At -O2 and -O3 the family side stores the pointers of its two source "
        "views on the stack in two more movs",
        longer=2,
    ),
    Probe(
        "keyed_holder_with_element",
        "with_element of a holder Keyed of a FixedArray with an Index is the or of the raw subscript into its "
        "element, with no bounds test and no call of the body: the key of a holder is an empty member",
    ),
    Probe(
        "keyed_holder_frame_copy",
        "a copy between the frames of two holders Keyed is the memcpy of the raw form: the two frames have two "
        "brands, so the alias proof keeps the memcpy.  The test of a run that its view gave up folds away, because "
        "each frame names an array",
    ),
    Probe(
        "keyed_holder_frame_write_each",
        "write_each between the frames of two holders Keyed is the loop of the restrict pointers of the raw form: the "
        "two brands keep the restrict loop.  The test of a run that its view gave up folds away, because each frame "
        "names an array",
    ),
    Probe(
        "keyed_holder_frame_update_each",
        "update_each between the frames of two holders Keyed is the loop of the plain pointers of the raw form: the "
        "door gives write_each a View of its own output, so the loop reads the output at a position before it writes "
        "there",
    ),
    Probe(
        "keyed_holder_heap_frame_copy",
        "a copy into the FixedHeapArray of a holder Keyed through its frame door is the load of the pointer and the "
        "copy of the raw form: the key of a holder is an empty member, and the door lends the run in place",
        calls=("memmove",),
    ),
    Probe("fixed_array_set", "set of a FixedArray at a proven index is one store, with no check"),
    Probe(
        "fixed_array_update",
        "update of one word of an element writes that word alone, with no copy of the other words",
    ),
    Probe(
        "heap_array_copy_window",
        "copy_window of a FixedHeapArray is the two compares of the bound of the window and one memmove",
        branches=True,
        calls=("memmove",),
    ),
    Probe(
        "build_array_words",
        "build_fixed_array writes the array in the object of the result, with no copy",
    ),
    Probe(
        "window_loan_open",
        "the window door of a WindowStack is the window test and the step of the top of the raw stack, with the "
        "assumption on the top kept.  The door ends its window before it returns, so its end has no check.  At -O3 "
        "the two sides are the same.  At -O1 and -O2 the family side tests the fit with a branch where the raw side "
        "takes a cmov, in two more instructions",
        branches=True,
        longer=2,
    ),
    Probe("index_check", "the check of an Index is one compare, and the empty Option is the count of the Index"),
    Probe(
        "index_next_cyclic",
        "next_cyclic of an Index of a power-of-two count is the add and the and of the remainder",
    ),
    Probe(
        "index_next_cyclic_odd",
        "next_cyclic of an Index of another count is one compare and one select, where the remainder of the raw form "
        "takes a multiply",
    ),
    Probe("text_window", "window of a TextView gives its Option with no test of the niche of the Option"),
    Probe(
        "text_is_window_of",
        "is_window_of of two TextViews is the two compares of the address ranges of the raw form, with no branch "
        "and no test of the Option of offset_of.  In a Release build the family side is not longer than the raw "
        "side.  In a Debug build the family side has one more register move",
        longer=1,
    ),
    Probe(
        "text_window_digits",
        "a loop over the window of a TextView is the bounds compare of the window and the loop of a raw pointer, with "
        "no call.  The family side tests an empty window with a compare of two pointers, and the raw side tests the "
        "count.  At -O1, the loop over the Option of the window keeps the test of its niche",
        branches=True,
    ),
    Probe(
        "view_get",
        "get of a View is one compare of the position and one load, with no test of the address of the element: the "
        "door proves the element an object",
    ),
    Probe(
        "view_window_sum",
        "a loop over the window of a View is the bounds compare of the window and the loop of a raw pointer, with no "
        "call.  The family side tests an empty window and the tail of the vector loop with compares of two pointers, "
        "and the raw side tests the counts",
        branches=True,
    ),
    Probe(
        "view_window_fixed",
        "a loop over the window<4> of a View is the bounds compare of the raw form and two loads, with no test of the "
        "niche of the Option.  The family side computes the address of the run with one lea, and the raw side reads "
        "the two elements with two indexed loads",
        longer=1,
    ),
    Probe("view_reverse_sum", "a loop over reverse() of a View is the backward loop of a raw pointer"),
    Probe("view_windows_sum", "a loop over windows<2>() of a View is the loop of a raw pointer over each run"),
    Probe("view_chunks_sum", "a loop over chunks<4>() of a View is the loop of a raw pointer with a step of four"),
    Probe(
        "fixed_list_append",
        "an append into a FixedList is the compare of the count, the store and the step of a raw list, with no call.  "
        "At -O1, is_ok() reads the tag of the Result, and the path of a full list jumps back to the shared tail",
        branches=True,
    ),
    Probe(
        "fixed_list_take_last",
        "take_last of a FixedList is the compare of the count, the step and the load of a raw list, with no call.  "
        "value_or() tests the tag of the Option on a separate compare",
        branches=True,
    ),
    Probe(
        "fixed_array_sum",
        "a loop over a FixedArray is the counted loop of a raw pointer over the elements, with no test of the address "
        "of the array",
    ),
    Probe(
        "heap_array_sum",
        "a loop over a HeapArray is the loop of a raw pointer up to the count, with no test of the pointer and no "
        "check of the count.  Outside the loops, the family side computes the end pointer and compares it with the "
        "start, and the raw side tests the byte count with the flags of its shift.  At x86-64-v3 and x86-64-v4, the "
        "family side then has two more instructions outside the loops: the lea of the end pointer and its compare",
        longer=2,
    ),
    Probe(
        "heap_array_end",
        "the end of a HeapArray of words that the caller gives is the raw take of two words, the zero words in the "
        "source, and the test of the storage with a call of the release door in place of the raw sized release.  The "
        "bytes come from the count with one shift on each side.  The release builds and tests no layout, so the family "
        "side adds no check and no fatal exit",
        calls=("foundation::core::detail::heap_release_storage_",),
    ),
    Probe(
        "paired_storage_mut",
        "with_storage_mut of a pair is the loop of a raw pointer over the storage of the owner, with no move of the "
        "owner, no compare and no call",
    ),
    Probe(
        "fixed_list_sum",
        "a loop over a FixedList is the loop of a raw pointer up to the count, with no test of the address of the list",
    ),
    Probe(
        "fixed_list_drain",
        "drain of a FixedList is the loop of a raw list that reads each element in its slot, with the zero count in "
        "the list, and no element moves into a frame",
    ),
    Probe(
        "fixed_list_map_copies",
        "map_list_copies of a FixedList is the loop of two raw lists up to the count of the source, with no copy of "
        "the source.  In a build that does not unroll the loop, the raw side compares a pointer and the family side "
        "counts its elements in a register of its own, so the loop of the family side has one more add and the code "
        "outside the loop has fewer instructions",
        branches=True,
    ),
    Probe(
        "view_enumerate_sum", "a loop over enumerate() of a View of a fixed extent is the counted loop of a raw pointer"
    ),
    Probe(
        "bit_set_test",
        "test of a BitSet with an Index is the load of the word and the test of the bit of a raw bitmap, with no "
        "bounds test: the type of the index proves the bound",
    ),
    Probe(
        "bit_set_set",
        "set of a BitSet with an Index is the or of the bit into the word of a raw bitmap, with no bounds test",
    ),
    Probe(
        "bit_set_lane_test",
        "test of a BitSet of 16 positions with a key of a scoped enum adds one compare of the key with the count and "
        "one branch to a call of the fatal exit to the shift and the mask of a raw word of 16 bits.  A value of the "
        "enum that no enumerator names can exist, so no type proves the bound",
        checks=("fatal",),
    ),
    Probe(
        "packed_word_get",
        "get of a field of a PackedWord is the shift and the mask of a raw word, with no check: the type of the word "
        "names the place of the field",
    ),
    Probe(
        "packed_word_with",
        "with of a field of a PackedWord is the compare of the value with the width of the field, and the mask and "
        "the or of a raw word, with no call",
    ),
    Probe(
        "heap_bit_set_test",
        "test of a HeapBitSet adds one compare of the id with the count and one branch to a call of the fatal exit to "
        "the load and the test of a raw bitmap.  The count is a run-time value, so no type proves the bound",
        checks=("fatal",),
    ),
    Probe(
        "slot_map_get",
        "get of a SlotMap is the compare of the identity of the key with the identity of the map, the load of the "
        "generation of the slot, its compare with the key, and the load of the value, as the lookup of a raw "
        "generational table with an identity.  The generation of a key is odd and its index is below the used slots "
        "of its map, so neither form tests the low bit or compares the index.  In the default build the family side "
        "has 14 instructions on its returning paths and the raw form has 13, and the instructions that only the "
        "family side has hold one branch.  In a release build each side has 13",
        branches=True,
    ),
    Probe(
        "slot_map_mint",
        "the mint of a SlotMap of eight slots is the take of its block, the take of its identity and the stores of the "
        "fields of its state in the result, as the mint of a raw generational table.  The core builds the state in its "
        "field.  A state in a temporary has at least five more instructions, and the wide loads of its copy wait for "
        "the narrow stores of its fields.  In a release build the family side has 25 instructions and the raw form 24",
        longer=1,
    ),
    Probe(
        "view_zip_fixed_sum",
        "the cursor loop over the zip of two walks of one fixed extent is the counted loop of two raw pointers.  The "
        "cursor compares its position with the end, the same compare as the loop, so the optimizer removes its check",
    ),
    Probe(
        "view_zip_sum",
        "try_zip and fold of two walks of a dynamic extent is the compare of the two counts and the index loop of the "
        "raw form, with no call.  At -O3, GCC puts the blocks of the scalar tail after the vector loop of the family "
        "side in a different order, with one more return, so the targets of its branches are different",
        branches=True,
        longer=1,
    ),
    Probe(
        "walk_map_fold_f32",
        "map and fold of a walk is the loop of the raw form.  The two multiply in lanes and add the products in order, "
        "so the float sum stays left to right",
    ),
    Probe("walk_map_fold_u32", "map and fold of a walk is the vector loop of the raw form"),
    Probe(
        "walk_filter_count_f32",
        "filter and count of a walk is the vector loop of the raw form, a compare of the lanes and a mask.  At "
        "x86-64-v4 the two forms enter the scalar tail through different branches",
        branches=True,
    ),
    Probe(
        "walk_filter_count_u32",
        "filter and count of a walk is the vector loop of the raw form.  At x86-64-v4 the two forms enter the scalar "
        "tail through different branches, and at -O1 the family side has one more register move",
        branches=True,
    ),
    Probe(
        "walk_zip_fold_f32",
        "zip, map and fold of two walks of one fixed extent is the loop of the raw form: the type proves the counts "
        "equal, so the walk has no compare",
    ),
    Probe(
        "walk_try_zip_fold_f32",
        "try_zip, map and fold is the compare of the counts and the loop of the raw form.  At -O1, the match of the "
        "Result of try_zip reads the tag, and the path of two counts that differ jumps to the shared return",
        branches=True,
    ),
    Probe(
        "walk_limit_fold_u64",
        "limit and fold of a walk of a fixed extent is the loop of the raw form, with fewer instructions.  At -O1 the "
        "family side clamps the limit with one cmova and ends the loop on one compare, where the raw form tests the "
        "two bounds in the loop",
        branches=True,
    ),
    Probe(
        "walk_long_chain_u32",
        "a chain of five stages over two walks is the loop of the raw form, with fewer instructions.  At -O1 GCC keeps "
        "the add of the first map and the lea of the second map in the loop, where the raw form merges them into one "
        "lea",
        branches=True,
    ),
    Probe(
        "walk_filter_limit_fold_u32",
        "map, filter, limit and fold is the loop of the raw form, with the stop after the limit.  The family side "
        "enters the loop through a jump to its load, and the raw form falls into it, so the targets of the branches "
        "are different",
        branches=True,
    ),
    Probe(
        "walk_map_any_u32",
        "map and any_of of a walk of a fixed extent is the loop of the raw form, with the stop at the first element "
        "that the test accepts.  The two forms put the exits of the stop in a different order, so the targets of the "
        "branches are different.  At x86-64-v3 and x86-64-v4, in a unit with -fharden-compares, the compare of the "
        "vector exit of the family side takes a second test into a trap.  A walk of a dynamic extent gets the same "
        "shape at x86-64 and x86-64-v3",
        branches=True,
    ),
    Probe(
        "walk_all_u32",
        "all_of of a walk is the loop of the raw form, with the stop at the first element that the test refuses.  The "
        "two forms put the exits of the stop in a different order.  At -O1 all_of gives the negation of the stop "
        "through one shared return, where the raw form returns from the loop",
        branches=True,
    ),
    Probe(
        "walk_flat_map_fold_u32",
        "flat_map and fold of a walk is the loop nest of the raw form.  At -O1 the family side tests an empty run "
        "before its inner loop with a branch, and the raw form tests it with the compare of the inner loop",
        branches=True,
    ),
    Probe(
        "walk_map_fold_cursor_f32",
        "the cursor loop over a map is the vector loop of the raw form.  After the vector loop, the family side tests "
        "the end of the cursor before each element of the scalar tail, where the raw form counts the tail, so it has "
        "three to six more instructions outside the vector loop.  fold of the walk has none of them",
        branches=True,
    ),
    Probe(
        "walk_filter_count_cursor_f32",
        "the cursor loop over a filter is the scalar loop nest of the raw cursor that skips the refused elements in "
        "its step, with a branch on each element: filter(keep).count() gives the vector loop.  At -O1 the step of the "
        "View cursor keeps its check of the end",
        checks=("fatal",),
        branches=True,
    ),
    Probe(
        "branded_columns",
        "a loop over three parallel BrandedViews that a function takes by value is the loop of three raw columns.  "
        "Each read keeps the base pointer of its column in a register, so the loop loads and stores no view on the "
        "stack.  at() states no bound of its index.  An assume that reads the member count_ keeps each view in "
        "memory, and the loop then loads the base pointer of each column from the stack for each element",
    ),
    Probe(
        "owner_take_and_end",
        "a take of an owner on the core, a read of one field, and the end of the owner through a const local are the "
        "loads of the three raw words, the stores of the emptied words, the test of the first word and the release.  "
        "The core moves a state through a local that is not const, so no copy of the state goes to the stack",
    ),
    Probe(
        "aligned_bytes_mint_two",
        "two mints of a block and their ends are the round ups of the raw form, a call of the allocation door in "
        "place of each aligned_alloc, and the test of the storage and a call of the release door in place of each raw "
        "sized release.  The count of a block holds the facts of a layout, so no mint and no end checks it.  The raw "
        "form gives each address to a function that the compiler cannot see, so it keeps its two allocations and its "
        "two releases.  The mint, the constructor of the block and the take of its storage are always inline, so a caller "
        "that keeps a function of two calls out of line, as the -O1 build does, makes no other call",
        branches=True,
        calls=(
            "foundation::core::detail::heap_take_words_",
            "foundation::core::detail::heap_release_storage_",
        ),
    ),
    Probe(
        "aligned_bytes_two_windows",
        "with_mut_windows of two windows of a block is the raw form of two pointer windows: one pass with the compare "
        "of the second window with the end of the first one, the compare of the last end with the block and one mask, "
        "then the store of the body into each window.  Windows that the pass does not prove go to the finder of a "
        "refusal, which is out of line as the raw tests are.  The block moves into the frame "
        "and back, so its two words are read, emptied and written again, and the write back tests the name of the "
        "caller, with a call of the release door when the body put a block there.  The list of the windows and the "
        "list of the views live in the frame, because the doors take them by reference, so the function takes the "
        "canary of the stack protector.  In a unit with -fharden-compares, the compares of the door that give a value "
        "take a second test into a trap",
        checks=("fatal", "stack"),
        branches=True,
        calls=(
            "foundation::core::detail::heap_release_storage_",
            "foundation::detail::find_window_refusal_",
        ),
    ),
    Probe(
        "view_mut_lent_windows",
        "with_mut_windows of a list of windows of the bytes of a ViewMut is the raw form of the pass over the windows, "
        "the array of the pointers and counts of the views, and the loop of the body over it, with the refusals out of "
        "line on each side.  The door copies no list of windows, and drain moves no list of views",
        checks=("fatal", "stack"),
        branches=True,
        calls=("foundation::detail::find_window_refusal_",),
    ),
    Probe(
        "aligned_bytes_two_windows_static",
        "with_mut_windows of a FixedArray of two windows is the raw form of two pointer windows: the pass of the form "
        "of a list at fixed positions, and the store of the body into each window, "
        "with no loop and no canary of the stack protector.  The block moves into the frame and back, as in the "
        "form of a list.  The body reads the first element through get, and the asm "
        "statement of the start hides the pointer of the window, so the Ref of each element takes a test and a "
        "branch to a fatal path.  A window of no element takes a branch of its own, and starts no lifetime.  In a "
        "unit with -fharden-compares, the compares of the door that give a value take a second test into a trap",
        checks=("fatal",),
        branches=True,
        calls=(
            "foundation::core::detail::heap_release_storage_",
            "foundation::detail::find_window_refusal_",
        ),
    ),
    Probe(
        "aligned_bytes_option_is_some",
        "is_some of an Option of a block is the null test of the storage word of the raw block, because the emptied "
        "state of the block is the empty value of the Option, so the Option holds the two words of the block and no "
        "tag",
    ),
    Probe(
        "aligned_bytes_option_move",
        "the move assignment of an Option of a block is the raw move of two words: the source words, the zero words "
        "in the source, the old target words and the new target words, and the test of the old storage with a call "
        "of the release door in place of the raw release.  The Option adds no tag and no lend count",
        calls=("foundation::core::detail::heap_release_storage_",),
    ),
    Probe(
        "aligned_bytes_option_end",
        "the end of an Option of a block that the caller gives is the raw take of two words, the zero words in the "
        "source, and the test of the storage with a call of the release door in place of the raw release",
        calls=("foundation::core::detail::heap_release_storage_",),
    ),
    Probe(
        "box_option_is_some",
        "is_some of an Option of a Box is the null test of the address of the object of the raw Box, because the "
        "emptied state of the Box is the empty value of the Option, so the Option holds the address alone and no tag",
    ),
    Probe(
        "box_option_move",
        "the move assignment of an Option of a Box is the raw move of an address: the address of the source, the "
        "null address in the source, the old address of the target and the new address in the target, the test of "
        "the old address and the raw push of its block, with a call of the cold give after a miss of the bin in place "
        "of the raw door.  The Option adds no tag and no lend count",
        calls=("foundation::core::detail::StorageDoor::give_after_miss_",),
    ),
    Probe(
        "box_option_end",
        "the end of an Option of a Box that the caller gives is the raw take of an address, the null address in the "
        "source, the test of the address and the raw push of its block, with a call of the cold give after a miss of "
        "the bin in place of the raw door",
        calls=("foundation::core::detail::StorageDoor::give_after_miss_",),
    ),
    Probe(
        "box_read",
        "a read through the dereference of a Box is the raw read through a unique_ptr: the object lies in the null "
        "page when the Box holds none, so the read faults there, and the Box tests no address",
    ),
    Probe(
        "immortal_read",
        "A read through an Immortal is the load of the address of its object and the read, with one test and one "
        "branch to a call of the fatal exit",
        checks=("fatal",),
    ),
    Probe(
        "heap_allocate",
        "the allocation of a constant class from the bin of a heap is the raw pop of a stack of words: the load of "
        "head, one compare with empty_end and its branch to the cold refill, the load of the block and the store of "
        "head.  The cold path is a call of the refill of the heap in place of the call of the raw form",
        calls=("foundation::alloc::HeapFront::refill_",),
    ),
    Probe(
        "heap_release",
        "the release of a constant class into the bin of a heap is the raw push of a stack of words: the load of "
        "head, one compare with full_begin and its branch to the cold flush, the store of the block and of head.  "
        "The cold path is a call of the flush of the heap in place of the call of the raw form",
        calls=("foundation::alloc::HeapFront::flush_",),
    ),
    Probe(
        "constant_block_take",
        "the take of a constant layout in the unit of its owner is the raw pop of the bin of the class at the front "
        "that the cell of the thread names, with one compare and one branch to the call of the cold take after a miss.  "
        "The class is a constant, so the unit computes none",
        calls=("foundation::core::detail::StorageDoor::take_after_miss_",),
    ),
    Probe(
        "constant_block_release",
        "the give of the state of an owner with a constant layout is the raw test that the state holds a block, the "
        "raw test of the window, the raw test of the owner of the chunk and the raw push into the bin of the class, "
        "and each other case calls the cold give after a miss",
        calls=("foundation::core::detail::StorageDoor::give_after_miss_",),
    ),
    Probe(
        "arena_make",
        "the make of an object of two words in an arena is the raw bump of an offset: the load of the block and of the "
        "offset, the round up, one compare with the end of the block and its branch to the cold path, the store of the "
        "offset and the two stores of the object.  The right of the place of the storage reaches only the cold path",
        calls=("foundation::core::detail::BumpArenaCore::bump_slow_",),
    ),
    Probe(
        "box_round_trip",
        "a mint of a Box from a source of 64 bytes, a read and the end of the Box are the raw pop, one copy into the "
        "storage, the load and the raw push.  The mint builds the object in its storage, so the frame holds no "
        "temporary, no fill comes before the copy, and no test of null follows the take.  A miss of the bin calls the "
        "cold take or the cold give",
        calls=(
            "foundation::core::detail::StorageDoor::take_after_miss_",
            "foundation::core::detail::StorageDoor::give_after_miss_",
        ),
    ),
    Probe(
        "local_box_round_trip",
        "a mint of a LocalBox from a source of 64 bytes, a read and the end of the box are the raw pop from the bin of "
        "the place, one copy into the storage, the load and the raw push into the bin of the thread.  The end reads no "
        "owner entry and tests no window.  A miss of a bin calls the refill or the flush of the heap",
        calls=("foundation::alloc::HeapFront::refill_", "foundation::alloc::HeapFront::flush_"),
    ),
    Probe(
        "heap_scope_pairs",
        "a loop of pairs in the body of a heap scope is the loop of the fast paths of the heap state of the thread, "
        "with no instruction of the scope or the brand: the scope reads the cell one time and calls the cold claim "
        "only for the sentinel.  The release of a block adds one test of its address and one branch to a call of the "
        "fatal exit in each turn, after the store into the bin, because a moved block holds the address 0 and a word "
        "of a bin proves nothing of its value.  The loop keeps head in a register, as the raw form does",
        checks=("fatal",),
        branches=True,
    ),
    Probe(
        "seat_step_send",
        "a step of a send loop over a Seat is the emplace of the raw form with no test and no clear of a flag: the "
        "send on the payload in place, and the store of the next handle in the same storage",
    ),
    Probe(
        "box_in_hole",
        "mint_box in a Hole is the placement new of the raw form in the storage of the Hole, with no call of the "
        "allocation door.  It adds one test of the storage and one branch to a call of the fatal exit, the clear of "
        "the Hole, and the store of the object pointer into the Box that the call gives back",
        checks=("fatal",),
    ),
    Probe("ref_read", "a read through a Ref is the load of a raw pointer: a Ref has no empty state, so it has no test"),
    Probe(
        "call_ref_call",
        "a call through a CallRef is the call of the raw pair of a pointer to void and a function pointer: the erased "
        "address goes to the thunk in the first register, as the pointer to void does",
    ),
    Probe(
        "option_expect",
        "Option::expect adds one test and one branch to a call of the fatal exit.  The payload is the low word of the "
        "register and the flag is bit 32, as in std::optional, so the test of the flag takes a shift",
        checks=("fatal",),
    ),
    Probe(
        "option_expect_niche",
        "Option::expect of an Option with a niche adds one compare and one branch to a call of the fatal exit",
        checks=("fatal",),
    ),
    Probe(
        "option_match",
        f"the match of an Option is one test of the tag, as the raw form is one test.  {TAG_READ}",
    ),
    Probe(
        "option_loop",
        "a loop over an Option is one test of the tag.  The optimizer removes the check of the cursor, because the "
        f"loop reads the cursor only after a compare with the end.  {TAG_READ}",
    ),
    Probe(
        "option_value_or",
        f"value_or of an Option is one test of the tag, as the raw form is one test.  {TAG_READ}",
    ),
    Probe(
        "option_take",
        "a take of an Option of a word through a reference is one test of the tag, the load of the payload and the "
        "clear of the Option.  The clear writes the empty Option of 16 bytes as two zero words, so each empty Option of "
        "at most 16 bytes has the same bytes, as a compare of the bytes in an Atomic cell needs.  The raw form writes "
        f"the one byte of its flag, so the family side has one more store.  {TAG_READ}",
        longer=1,
    ),
    Probe(
        "option_is_some",
        "is_some of an Option of a word in memory is the load of the low byte of the tag word after the payload and "
        "an and of its low bit.  The tag is 0 or 1, so GCC reads the state as that bit.  The flag of std::optional is "
        f"a bool, so has_value loads its byte with no and.  {TAG_READ}",
        longer=1,
    ),
    Probe(
        "option_niche_equal",
        "the == of two Options of a niche payload whose equal is the identity of its bytes, such as an Id, is one "
        "compare of the words of the two slots, as the raw form is one compare of two words.  Each empty slot holds "
        "the bytes of the empty value of the niche, so no test of the two states is necessary",
    ),
    Probe(
        "option_ok_or",
        f"ok_or of an Option is one test of the tag and one branch, as the raw form is one test and one branch.  "
        f"{TAG_READ}",
    ),
    Probe(
        "option_clear_block",
        "a clear of an Option of a payload of 64 bytes writes only its tag, as the raw form does.  The sum goes "
        "through memory, so its empty marker writes no zero word over the storage",
    ),
    Probe(
        "option_fill_linear",
        "a fill of an empty Option of a linear word is the store of the word and the store of the flag byte, as the "
        "emplace of the raw form is.  It adds the test of the flag and one branch to a call of the fatal exit, because "
        "a fill of a full Option would drop its payload",
        checks=("fatal",),
    ),
    Probe(
        "option_end_linear",
        "expect_none ends an empty Option of a linear word, where the raw form empties the optional with no test.  It "
        "adds one test of the flag and one branch to a call of the fatal exit, because a full Option of a linear "
        "payload must not drop its payload",
        checks=("fatal",),
    ),
    Probe(
        "option_end_owned",
        "the end of an Option of a word that only moves moves the word out and empties the source, as the raw form "
        "does.  It adds the test of the lend count of the source and one branch to a call of the fatal exit, because a "
        "write must not end a payload that a borrow match lends.  At -O3 GCC tests the flag again on each side of the "
        "test of the lend count, so the family side has one branch more than the raw side, which stores the flag "
        "with no test",
        checks=("fatal",),
        branches=True,
    ),
    Probe(
        "option_empty_word",
        "an empty Option of a word comes back in two registers that hold zero, as a raw pair of a size and a flag "
        "word does",
    ),
    Probe(
        "option_word_below",
        "an Option of a word from an inlined function comes back in two registers with no store to the stack, as a "
        "raw pair of a size and a flag word does.  The tag fills the word after the storage, so a copy of the cells "
        "carries no padding byte",
    ),
    Probe(
        "option_sealed_word_below",
        "an Option of a sealed word from an inlined function comes back in two registers with no store to the stack, "
        "as a raw pair of a size and a flag word does.  The seal gives the payload a user-provided assignment, and the "
        "Option keeps the plain slot, because its copy, move and end are those of its bytes",
    ),
    Probe(
        "option_sealed_match",
        "the match of an Option of a sealed word comes in two registers and is one test of the tag word, as the raw "
        f"pair of a size and a flag word is one test.  {TAG_READ}",
    ),
    Probe(
        "option_equal",
        "a compare of two Options of a 4-byte payload compares the two tags, and compares the payloads only when both "
        "hold one, as the compare of two std::optional does.  The tag is the state, so the family side builds no bool "
        "of a state.  At -O1, GCC puts the blocks of the family side in a different order, so the targets of its "
        f"branches are different.  {TAG_READ}",
        branches=True,
    ),
    Probe(
        "option_equal_word",
        "a compare of two Options of a word compares the two tag words, and compares the payloads only when both hold "
        "one, as the compare of two std::optional does.  The tag is the state, so the family side builds no bool of a "
        "state.  At -O1, GCC puts the blocks of the family side in a different order, so the targets of its branches "
        f"are different.  {TAG_READ}",
        branches=True,
    ),
    Probe(
        "option_ref_some",
        "a full Option of a Ref is the address in one register, as the raw address is, after one test of the null "
        "pointer with a branch to a call of the fatal exit.  The niche of Ref states that no door builds the null "
        "pointer, and the niche slot still tests each payload in each build, so a false statement ends the process.  "
        "A caller that states the address with an [[assume]], as get() of a OneOf does, has no test",
        checks=("fatal",),
    ),
    Probe(
        "option_try",
        "CRUCIBLE_TRY of an Option is one test of the tag.  The value takes a second test of the tag in expect, which "
        f"the optimizer removes, because no code writes the operand between the two tests.  {TAG_READ}",
    ),
    Probe(
        "result_try",
        "CRUCIBLE_TRY of a Result is one test of the tag, and the optimizer removes the second test of the tag in "
        f"expect.  {TAG_READ}",
    ),
    Probe(
        "result_try_convert",
        "CRUCIBLE_TRY of a Result whose error converts to the error of the caller is one test of the tag.  The "
        f"conversion of the error is one zero extension of its byte in each form.  {TAG_READ}",
    ),
    Probe(
        "result_expect",
        "Result::expect adds one test and one branch to a call of the fatal exit.  The value is the low word of the "
        "register and the tag is bit 32, as in std::expected, so the test of the tag takes a shift",
        checks=("fatal",),
    ),
    Probe(
        "result_match",
        f"the match of a Result is one test of the tag, as the raw form is one test.  {TAG_READ}",
    ),
    # The combinators of Option and Result.  The raw side of each pair is the hand match that the combinator replaces.
    Probe("option_map", "map of an Option is the code of the rvalue match whose empty arm gives an empty Option"),
    Probe(
        "option_map_niche",
        "map of an Option of an Index is the code of the rvalue match whose empty arm gives an empty Option",
    ),
    Probe(
        "option_map_value_or",
        "map and then value_or of an Option is the code of the rvalue match whose empty arm gives the default",
    ),
    Probe(
        "option_and_then", "and_then of an Option is the code of the rvalue match whose empty arm gives an empty Option"
    ),
    Probe(
        "option_filter",
        "filter of an Option is the check of the tag, one test of the tag, and one test of the payload with a branch to "
        "the return of the empty or the full Option.  The hand match builds the two results with conditional moves, "
        "so the family side has the one branch and fewer instructions",
        branches=True,
    ),
    Probe("option_is_some_and", "is_some_and of an Option is the code of the borrow match whose empty arm gives false"),
    Probe(
        "option_owning_is_some_and",
        "is_some_and of an owning Option of a word that only moves is the test of the tag, a plain step up of the "
        "lend count of the slot with its test of the largest count, the read and a plain step down.  It has no locked "
        "instruction, as the raw match of an optional of the word has none",
        checks=("fatal",),
        branches=True,
    ),
    Probe("option_is_none_or", "is_none_or of an Option is the code of the borrow match whose empty arm gives true"),
    Probe(
        "option_as_ref",
        "a read through as_ref of an Option is the code of the borrow match, with no test of the null pointer of the Ref",
    ),
    Probe("result_map", "map of a Result is the code of the rvalue match whose error arm gives the error"),
    Probe(
        "result_map_err",
        "map_err of a Result is the code of the rvalue match whose value arm gives the value, with two more "
        "instructions.  GCC gives each path of map_err its own return with a constant tag, and it moves the tag of the "
        "source to the hand match in one instruction",
        longer=2,
    ),
    Probe(
        "result_try_map_err",
        "CRUCIBLE_TRY over map_err is the code of the hand test of the error and the return of the converted error",
    ),
    Probe(
        "result_and_then",
        "and_then of a Result is the code of the rvalue match whose error arm gives the converted error",
    ),
    Probe("result_or_else", "or_else of a Result is the code of the rvalue match whose value arm gives the value"),
    Probe("result_is_ok_and", "is_ok_and of a Result is the code of the borrow match whose error arm gives false"),
    Probe("result_is_err_and", "is_err_and of a Result is the code of the borrow match whose value arm gives false"),
    Probe(
        "one_of_match",
        "the match of a OneOf of three alternatives compares the tag with the first two indices and takes the last "
        f"alternative with no compare, as the raw form of a tagged storage word does.  {TAG_READ}",
    ),
    Probe(
        "one_of_which",
        f"which() of a OneOf is the load of its tag, as the raw form is.  The Index needs no check.  {TAG_READ}",
    ),
    Probe(
        "one_of_get",
        "get<T>() of a OneOf compares the tag with the index of T one time, and the read through the Option of the "
        "Ref is the read of the storage when the tag agrees, as the raw form of a tagged storage word does",
    ),
    Probe(
        "switch_unreachable",
        "a switch with fixy::unreachable() adds one bounds compare and one branch to a call of the fatal exit.  At "
        "-O1, std::unreachable stops the process with a trap after the same compare",
        checks=("fatal",),
    ),
    # The EnumMatch family.
    Probe(
        "enum_match_kind",
        "match_enum over the four kinds finds the arm with one compare for each kind but the last, and the last "
        "kind takes each other value, with no fatal exit.  The hand switch reads a table of values, so the family "
        "side has a decision tree in place of the table",
        branches=True,
    ),
    # The Record family.
    Probe("record_return", "a Record of two words returns in two registers, as a struct of the same members does"),
    Probe("record_binding", "a binding of a Record reads each part in place, as a member access of a struct does"),
    Probe("record_equal", "== of a Record compares each part in order, as a hand-written compare of the members does"),
    Probe(
        "record_order",
        "<=> of a Record compares the parts in order and stops at the first part that is not equivalent, as the "
        "defaulted <=> of a struct of the same members does",
    ),
    Probe("record_pass_tokens", "a Record of two empty parts takes one byte, and a pass moves no byte"),
    Probe("protocol_equal", "equal of a class of the Protocol family compares each part, as a hand compare does"),
    Probe(
        "protocol_order",
        "order of a class of the Protocol family stops at the first part that differs, and gives the order of the "
        "last part, as a defaulted <=> does.  At -O1, GCC gives the block of the 16-bit part a je and a jmp where the "
        "defaulted <=> has one jne, so the targets of its branches are different.  At -O2 and -O3 the family side is "
        "shorter",
        branches=True,
    ),
    Probe(
        "protocol_hash",
        "hash of the Protocol family puts the 16 bytes of the image into one block and folds it with one multiply, "
        "as a hand fold of the two words does",
    ),
    Probe("protocol_encode", "encode of the Protocol family writes each part with one store, as memcpy does"),
    Probe(
        "protocol_decode",
        "decode of the Protocol family reads each part with one load and tests the enumeration and the bool, as a "
        "hand reader does.  The order of the tests and of the blocks of the error can differ",
        branches=True,
    ),
    # format of the Protocol family has no probe.  Each append of a text stores a byte at an address with an index
    # register, which this rule refuses with no declaration, and format is no part of a hot path.
    # test_core_protocol checks the text that it writes.
    Probe("protocol_equal_double", "equal of a double compares its bits, as a compare of the bit_cast words does"),
    Probe("fixed_array_order", "<=> of a FixedArray is lexicographic, as <=> of a std::array is"),
    # The typed entries of the memory floor.  An entry of a run-time count calls its own body, and the raw form calls
    # the C symbol.
    Probe(
        "memory_copy_fixed",
        "copy_fixed of a constant count takes its pieces in line, each load before the first store, as the inline "
        "memmove of GCC does",
    ),
    Probe(
        "memory_copy_run",
        "copy_run of two runs apart is one call of its body, with no branch: no compare of the count with the size of "
        "an object and no test of an overlap",
        calls=("foundation::os::detail::copy_apart_by_fact_out_",),
    ),
    Probe(
        "memory_copy_short",
        "copy_short of at most seven elements of 4 bytes is one test for each power of two in the count and one move "
        "for each element, with no call and no loop",
    ),
    Probe(
        "own_lines_run",
        "the take of the lines of a run is a loop with one load, one store and the step to the next line, with no call",
    ),
    Probe(
        "memory_equal_fixed",
        "equal_fixed of a constant count joins the bits that differ in each pair of units and takes one test",
    ),
    Probe("memory_load_word", "load_word is one load"),
    Probe("memory_store_word", "store_word is one store"),
    Probe(
        "byte_word_read",
        "read_word of 7 bytes is a load of 4, of 2 and of 1 byte, which it joins in registers, with no store",
    ),
    Probe("byte_word_write", "the store of the low 7 bytes of a word is a store of 4, of 2 and of 1 byte with no load"),
    Probe(
        "snapshot_try_load",
        "try_load of a snapshot of three words is the loads and the compares of the raw form.  Each word goes from its "
        "register into the storage of the Option, so no buffer of the words stands in the frame",
    ),
    # The Scalar family.
    Probe(
        "scalar_checked_add",
        "checked_add of a value of four bytes is the add and the carry flag of the raw form, and the Option comes back "
        "in one register, as std::optional does",
    ),
    Probe(
        "scalar_checked_add_wide",
        "checked_add of a word is the add and the carry flag of the raw form.  The Option comes back in two registers "
        "with no store on each path, because its tag is a word of eight bytes and the cells hold no padding byte.  "
        "std::optional goes through the stack on each path, so the family side has fewer instructions",
    ),
    Probe(
        "scalar_checked_div",
        "checked_div is the tests of the raw form and one idiv.  The family puts the path of a zero divisor out of line "
        "and gives the Option back in a register, and the raw form puts the other path out of line, so the targets of "
        "the branches are different",
        branches=True,
    ),
    Probe("scalar_wrapping_shl", "wrapping_shl is one shl, because the shl instruction takes its count modulo 64"),
    Probe(
        "scalar_saturating_add",
        "saturating_add is the add and the clamp of std::saturating_add.  The family keeps the exact result on the "
        "fall-through path with no taken jump, and std::saturating_add jumps to it, so the targets of the branches "
        "are different",
        branches=True,
    ),
    Probe(
        "scalar_strict_add",
        "strict_add of a word is the add of the plain form and one test of the carry flag.  The failure path is the "
        "cold report of the operands, and the plain form wraps with no test",
        checks=("fatal",),
    ),
    Probe(
        "scalar_strict_mul",
        "the product of two Strict words is the mul of the plain form and one test of the overflow flag, into the "
        "cold report of the operands.  The plain form wraps with no test",
        checks=("fatal",),
    ),
    Probe(
        "scalar_strict_layout",
        "the bytes of an array at its alignment are the product and the round of the plain form, and one test of the "
        "flag of each, into the cold report of the operands.  The plain form wraps with no test",
        checks=("fatal",),
    ),
    Probe(
        "scalar_midpoint",
        "midpoint of two words is one and, one xor, one shift and one add, with no branch.  std::midpoint rounds "
        "toward its first operand, so it compares the two and multiplies the half difference by the sign",
    ),
    Probe("scalar_widening_mul", "widening_mul is one mul, and the low and the high half come back in rax and rdx"),
    Probe(
        "scalar_divide_wide",
        "divide_wide of 128 bits by 64 bits is the one divq of the raw form and no call of __udivti3.  The family "
        "tests that the high half is below the divisor first, into the cold report of fatal, so the divq never faults",
        checks=("fatal",),
    ),
    Probe("scalar_min_float", "min of two doubles is the one compare and the one select of std::min"),
    Probe(
        "scalar_clamp_bounds",
        "clamp of a Bounds is the two compares and the two cmov of std::clamp, with no branch.  The family tests hi "
        "first, so a NaN gives lo, and at -O3 the order of the registers costs one more mov",
        longer=1,
    ),
    Probe(
        "scalar_compare_mixed",
        "is_lt(compare(a, b)) of a signed and an unsigned value is the sign test and the compare of std::cmp_less at "
        "-O3.  compare tests less first, and each other order is not less, so -O3 removes the test of greater.  At "
        "-O1 GCC keeps that test, with its branches",
        branches=True,
    ),
    Probe("scalar_fits", "fits is the one range compare of std::in_range"),
    Probe("scalar_unsigned_abs", "unsigned_abs is the negation and the select of the raw form"),
    Probe(
        "scalar_narrow_checked",
        "narrow of a word is the one range test of the raw form, and the Option comes back in one register.  The raw "
        "form builds std::optional on the stack, so the family side has fewer instructions.  The two forms put a "
        "different path out of line, so the targets of their branches are different",
        branches=True,
    ),
    Probe(
        "scalar_narrow_float",
        "narrow of a double is the two compares of the range and the cvttsd2si of the raw form, and the Option comes "
        "back in one register.  The raw form builds std::optional on the stack, so the family side has fewer "
        "instructions.  The two forms put a different path out of line, so the targets of their branches are "
        "different",
        branches=True,
    ),
    Probe("scalar_narrow_saturating", "saturating_narrow is the two compares and the two selects of the raw clamp"),
    Probe("scalar_widen", "widen is the zero extension of the raw form, with no check"),
    Probe(
        "scalar_popcount",
        "popcount is the one popcnt of std::popcount for -march=x86-64-v3 and -march=x86-64-v4.  For -march=x86-64, "
        "which has no popcnt, std::popcount calls __popcountdi2 of the support library of GCC, and the family side "
        "counts in line with the SWAR form of foundation/core/Bits.h: shifts, ands, adds and one multiply, with no "
        "call, no branch and no load.  The family side then has 15 more plain instructions than the call",
        longer=15,
    ),
    Probe("scalar_countl_zero", "countl_zero of 0 is the width, as std::countl_zero gives it"),
    Probe("scalar_rotl", "rotl is one rol, because the rol instruction takes its count modulo 64"),
    Probe("scalar_byteswap", "byteswap is the one bswap of std::byteswap"),
    Probe(
        "scalar_bit_ceil",
        "bit_ceil is the range test and the shift of the raw form, and the Option comes back in one register.  The "
        "raw form tests value <= 1 with a branch.  The family form has no such test, because its count of 0 is the "
        "width.  For -march=x86-64, which has no lzcnt, GCC gives that count with a test of zero and a branch, so "
        "the two forms have a different branch.  For -march=x86-64-v3 and -march=x86-64-v4, lzcnt gives the count "
        "with no branch",
        branches=True,
    ),
    Probe("scalar_low_mask", "low_mask is the two range tests and the shift of the raw form"),
    Probe("scalar_bit_cast", "bit_cast of a double to a word is the one movq of std::bit_cast, with no check"),
    Probe(
        "scalar_decode_bool",
        "decode of a bool is the one compare of the byte with 1 of the raw form, and the Option comes back in one "
        "register.  At -O3 the empty Option builds its byte and its tag in two cleared registers and merges them, "
        "where std::optional clears one register, so the family side has three more plain instructions.  The full "
        "Option takes the same merge with no extra instruction.  GCC does not fold the merge of two constant bytes "
        "into one cleared register, and the zero byte of the empty alternative gives each empty Option the same "
        "bytes, so the cost stays",
        longer=3,
    ),
    Probe(
        "scalar_id_decode",
        "decode of an Id gives the word with no compare.  The Option of an Id is the word, and the highest word, "
        "its niche, is the empty Option.  The raw form compares the word with the highest word and builds a tag",
    ),
    Probe("scalar_fp_is_nan", "fp::is_nan is the quiet compare of the value with itself of std::isnan"),
    Probe("scalar_fp_abs", "fp::abs is the one and of the sign mask of std::fabs"),
    Probe(
        "scalar_fp_sqrt",
        "fp::sqrt is a quiet compare with 0, one branch and the sqrtsd of std::sqrt.  The family gives the canonical "
        "NaN from a constant for a negative value or a NaN, and std::sqrt calls the library sqrt for errno, so the "
        "family side has no call and the two branches are different",
        branches=True,
    ),
    Probe(
        "scalar_fp_fma",
        "fp::fma rounds one time, as std::fma does: one vfmadd with an FMA instruction.  The family then tests the "
        "result for a NaN and branches to the canonical NaN, so the two branches are different.  For -march=x86-64 "
        "the family calls its form in pairs of doubles, or inlines it and calls its cold edge, and std::fma calls fma "
        "of libm, so the family side calls a different function and imports no function of libm.  At x86-64, in a "
        "unit with -fharden-compares, the compares of the test of the range of the pairs form take a second test into "
        "a trap",
        calls=(
            "foundation::core::detail::target_sse2::fma_by_pairs_",
            "foundation::core::detail::target_sse2::fma_pairs_edge_",
        ),
        branches=True,
    ),
    Probe("scalar_fp_total_key", "fp::total_key is the shift, the or and the xor of the raw form"),
    Probe("scalar_exchange", "exchange of a word is the load and the store of std::exchange"),
    Probe("scalar_swap", "swap of two words is the two loads and the two stores of std::swap"),
    Probe(
        "scalar_quantity_add",
        "checked_add of two quantities of four bytes is the add and the carry flag of the raw form, and the Option "
        "comes back in one register",
    ),
    Probe(
        "scalar_quantity_to_finer",
        "convert to a finer unit is the one checked multiply by the quotient of the ratios of the raw form",
    ),
    Probe(
        "scalar_quantity_to_coarser",
        "convert to a coarser unit is the division by a constant of the raw form, and it multiplies the quotient back "
        "where the raw form takes the remainder.  Each form has one branch for a count that is not a whole number of "
        "the coarser unit: the family form compares the product of the quotient with the count, and the raw form "
        "compares the product of the inverse with a bound, so the two branches test different compares",
        branches=True,
    ),
    Probe(
        "scalar_quantity_product",
        "checked_mul of two quantities of four bytes is the multiply and the overflow flag of the raw form, the unit "
        "of the product costs no instruction, and the Option comes back in one register",
    ),
    Probe(
        "scalar_quantity_float_quotient",
        "divide of two float quantities is the one division of the raw form and its canonical NaN: the and of the "
        "sign mask, one compare and one select.  The family side first tests the divisor for zero, because C++ "
        "leaves a division by zero undefined, and gives the IEEE quotient of a zero divisor with no division, so it "
        "has one branch that the raw form does not.  In a unit with -fharden-compares, the compare of that branch "
        "takes a second test into a trap.  The unit of the quotient costs no instruction",
        branches=True,
    ),
    Probe(
        "scalar_philox_generate",
        "Philox4x32::generate is the ten rounds of the std::array form, two 64-bit products and four xor operations "
        "in each round, and the at() reads of a FixedArray block are the subscripts of the raw form",
    ),
    Probe("linear_consume", "the ABI passes a Linear in a register, as it passes its value, and consume is a move"),
    Probe(
        "linear_consume_word",
        "a Linear of a word has the size of the word in the Release form, so consume is the move of one register",
    ),
    Probe("linear_assign", "the user-provided move assignment of a Linear is the store of its value"),
    Probe("token_pass", "a token is empty and its move constructor is trivial, so a pass moves no byte"),
    Probe("token_assign", "the user-provided move assignment of a token moves no byte"),
    Probe(
        "contract_pre",
        "CRUCIBLE_PRE evaluates its condition one time.  Its runtime arm is the contract_assert of the raw form, under "
        "the same contract semantic",
    ),
    Probe(
        "contract_post",
        "CRUCIBLE_POST evaluates its condition one time.  It is the contract_assert of the raw form before the "
        "return, under the same contract semantic",
    ),
    Probe(
        "contract_pre_msg",
        "CRUCIBLE_PRE_MSG evaluates its condition one time.  It is the contract_assert of the raw form, and the "
        "compiler folds the message out of the condition, under the same contract semantic",
    ),
)


def probe_of_row(row: rows_grammar.Row) -> Probe:
    """Return the probe of a row "probe NAME KEY=VALUE... | CLAIM" of the plant.txt of a plant (the pairs).

    Raises:
        rows_grammar.RowsError: If the row does not have that shape
    """
    if len(row.words) < 2 or len(row.cells) != 1:
        raise row.error("a probe row is 'probe NAME KEY=VALUE... | CLAIM'")
    values = rows_grammar.fields(row, PROBE_KEYS, 2)

    def names(key: str) -> tuple[str, ...]:
        """Return the names of a list field of the row."""
        return tuple(item for item in values.get(key, "").split(LIST_SEPARATOR) if item)

    checks = names("check")
    if values.get("branch", YES) != YES or not set(checks) <= CHECK_KINDS:
        raise row.error(f"branch has the value {YES}, and each kind of check is one of {sorted(CHECK_KINDS)}")
    longer = values.get("longer")
    if longer is not None and (not longer.isdigit() or int(longer) < 1):
        raise row.error("longer has a positive number of instructions as its value")
    return Probe(row.words[1], row.cells[0], checks, "branch" in values, names("calls"), int(longer or 0))


# ── The disassembly ────────────────────────────────────────────────


def strip_arguments(symbol: str) -> str:
    """Return a demangled function name with no parameter list at its end.

    A name that does not end with ")" stays as it is.  Complexity: linear in the length of the name.
    """
    if not symbol.endswith(")"):
        return symbol
    depth = 0
    for index in range(len(symbol) - 1, -1, -1):
        character = symbol[index]
        if character == ")":
            depth += 1
        elif character == "(":
            depth -= 1
            if depth == 0:
                return symbol[:index]
    return symbol


def relocation_target(symbol: str) -> str:
    """Return the symbol that a relocation names, without its parameter list, such as memmove."""
    if symbol.endswith(COLD_SUFFIX):
        return strip_arguments(symbol[: -len(COLD_SUFFIX)]) + COLD_SUFFIX
    return strip_arguments(symbol)


@dataclass(frozen=True, slots=True)
class Instruction:
    """One instruction of a disassembled function, with its operands and its relocation.

    `operands` holds the record of each operand that assay.readers.objdump gives.  `symbol` is the symbol of the
    relocation as objdump prints it, such as the section symbol .text.unlikely.NAME, `name` is the name that c++filt
    gives for it with no parameter list, and `addend` is the addend of the relocation.
    """

    offset: int
    prefixes: tuple[str, ...]
    mnemonic: str
    operands: tuple[objdump.Operand, ...]
    lines: tuple[str, ...]
    symbol: str | None = None
    name: str | None = None
    addend: int = 0

    @property
    def is_padding(self) -> bool:
        """True when the instruction is a nop that aligns the code."""
        return self.mnemonic.startswith("nop") or (self.mnemonic == "xchg" and self.operands == XCHG_PADDING)

    @property
    def is_locked(self) -> bool:
        """True when the instruction is a locked read-modify-write: a lock prefix, or xchg with a memory operand."""
        return "lock" in self.prefixes or (
            self.mnemonic == "xchg" and any(isinstance(operand, objdump.Memory) for operand in self.operands)
        )

    @property
    def is_indexed_store(self) -> bool:
        """True for a move of STORE_MNEMONICS whose first operand is memory with an index register.

        Such a move writes memory and reads no memory, so the index register only forms the address of the store.
        An instruction that also reads a memory operand, such as an add into memory, is no such store.
        """
        if self.mnemonic not in STORE_MNEMONICS or not self.operands:
            return False
        target, *sources = self.operands
        return (
            isinstance(target, objdump.Memory)
            and target.index is not None
            and not any(isinstance(source, objdump.Memory) for source in sources)
        )

    @property
    def opaque(self) -> tuple[objdump.Opaque, ...]:
        """The operands that the reader gives as `Opaque`, because no different record of the reader reads them."""
        return tuple(operand for operand in self.operands if isinstance(operand, objdump.Opaque))

    @property
    def is_jump(self) -> bool:
        """True when the instruction is a jump, conditional or not, or a loop instruction."""
        return self.mnemonic.startswith(("j", "loop"))

    @property
    def head(self) -> str:
        """The mnemonic with its lock prefix or rep prefix (the normalization)."""
        return " ".join([*(prefix for prefix in self.prefixes if prefix in KEPT_PREFIXES), self.mnemonic])

    @property
    def shown(self) -> str:
        """The instruction line as objdump prints it, with one space between two words."""
        return " ".join(self.lines[0].split()) if self.lines else self.head


@dataclass(frozen=True, slots=True)
class Part:
    """The hot part or the cold part of one function: its section, its symbol and its instructions."""

    section: str
    symbol: str
    instructions: tuple[Instruction, ...] = ()

    def counted(self) -> list[Instruction]:
        """Return the instructions with no nop that aligns the code."""
        return [instruction for instruction in self.instructions if not instruction.is_padding]

    def text(self) -> str:
        """Return the part as objdump prints it."""
        lines = [f"  <{self.symbol}> in {self.section}:"]
        lines += [f"    {line.strip()}" for instruction in self.instructions for line in instruction.lines]
        return "\n".join(lines)


@dataclass(frozen=True, slots=True)
class Code:
    """The code of one function of the probe unit: its hot part and its cold part."""

    name: str
    hot: Part | None = None
    cold: Part | None = None

    def parts(self) -> tuple[Part, ...]:
        """Return the hot part and the cold part that the function has, the hot part first."""
        return tuple(part for part in (self.hot, self.cold) if part is not None)

    def text(self) -> str:
        """Return each part of the function as objdump prints it."""
        parts = [part.text() for part in self.parts()]
        return "\n".join(parts) if parts else "  (no code)"


def function_name(symbol: str, keeps_arguments: bool = False) -> tuple[str, bool]:
    """Return the name of a function from its demangled symbol, and True when the symbol is a cold part.

    The name has no unnamed namespace.  It has the parameter list only when `keeps_arguments` is True.
    """
    is_cold = symbol.endswith(COLD_SUFFIX)
    name = symbol.removesuffix(COLD_SUFFIX) if is_cold else symbol
    if not keeps_arguments:
        name = strip_arguments(name)
    return name.removeprefix(ANONYMOUS), is_cold


def codes_of(functions: Sequence[objdump.Function], keeps_arguments: bool = False) -> dict[str, Code]:
    """Return the code of each function of a disassembly, by its name of function_name().

    The probe functions have no overloads, and the rule keys them by the name with no parameters.  A key with the
    parameter list (`keeps_arguments`) keeps two overloads apart.

    Complexity: linear in the instructions of the disassembly.
    """
    parts: dict[str, dict[bool, Part]] = {}
    for function in functions:
        name, is_cold = function_name(function.name, keeps_arguments)
        instructions = tuple(
            Instruction(
                item.offset,
                item.prefixes,
                item.mnemonic,
                item.operands,
                item.lines,
                None if item.relocation is None else item.relocation.symbol,
                None if item.relocation is None else relocation_target(item.relocation.name),
                0 if item.relocation is None else item.relocation.addend,
            )
            for item in function.instructions
        )
        parts.setdefault(name, {})[is_cold] = Part(function.section, function.name, instructions)
    return {name: Code(name, held.get(False), held.get(True)) for name, held in parts.items()}


# ── The walk ───────────────────────────────────────────────────────

# The position of one instruction of a function: the index of its part, and its index in the part.  The entry of the
# function is the first instruction of its hot part.
Place = tuple[int, int]
ENTRY: Place = (0, 0)


class StepClass(StrEnum):
    """The class of one instruction on a returning path (the verdict)."""

    CHECK = "check"
    BRANCH = "branch"
    CALL = "call"
    DIVISION = "division"
    INDEXED = "indexed"
    PLAIN = "plain"


@dataclass(frozen=True, slots=True)
class Step:
    """One instruction on a returning path, after the normalization.

    `detail` is the kind of the failure path of a check, and the callee of a call.  `head` is the mnemonic with its
    kept prefix, and `shown` is the line that objdump prints.  `is_opaque` is True when the reader gives an operand of
    the instruction as `Opaque`, and the class of the instruction is then not known.
    """

    text: str
    kind: StepClass
    detail: str
    head: str
    is_locked: bool
    is_in_loop: bool
    shown: str
    is_opaque: bool = False


@dataclass(frozen=True, slots=True)
class Flow:
    """The control flow of the parts of one function (the walk).

    `successors` gives the positions that each position can go to, `callees` gives the callee of each call and of
    each jump to a different function, and `returning` holds the positions on a returning path.
    """

    parts: tuple[tuple[Instruction, ...], ...]
    successors: Mapping[Place, tuple[Place, ...]]
    callees: Mapping[Place, str]
    returning: frozenset[Place]


def is_noreturn(callee: str) -> bool:
    """True when a call of the callee ends its path (the walk)."""
    return callee in NORETURN_NAMES or callee.startswith(NORETURN_PREFIXES) or callee.endswith(NORETURN_SUFFIX)


def place_at(offsets: Sequence[int], part: int, offset: int) -> Place | None:
    """Return the position of the first instruction of a part at or after an offset, or None after the last one.

    A jump to a nop that aligns the code then goes to the instruction after the nop.  Complexity: logarithmic in the
    instructions of the part.
    """
    index = bisect_left(offsets, offset)
    return (part, index) if index < len(offsets) else None


def jump_target(
    instruction: Instruction, part: int, sections: Mapping[str, int], offsets: Sequence[Sequence[int]]
) -> tuple[Place | None, bool]:
    """Return the position that a jump goes to in its function, and True when the jump goes out of the function.

    A jump with a relocation names a section of the function or a different symbol.  The address of the relocation is
    the last field of the jump, and the target is then the addend and JUMP_FIELD after the section start.  A jump with
    no relocation names an offset of its own part, or a register.
    """
    if instruction.symbol is not None:
        section = sections.get(instruction.symbol)
        if section is None:
            return None, True
        return place_at(offsets[section], section, instruction.addend + JUMP_FIELD), False
    address = target_address(instruction)
    return (None, True) if address is None else (place_at(offsets[part], part, address), False)


def target_address(instruction: Instruction) -> int | None:
    """Return the address that the first operand of a jump or a call names in its section, or None.

    A jump through a register or a memory operand names no address.
    """
    first = instruction.operands[0] if instruction.operands else None
    return first.address if isinstance(first, objdump.Target) else None


def callee_of(instruction: Instruction) -> str:
    """Return the callee of a call or of a jump out of the function: its name, or a mark with no name."""
    if instruction.name is not None:
        return instruction.name
    return INDIRECT_CALLEE if target_address(instruction) is None else LOCAL_CALLEE


def reachable(edges: Mapping[Place, Sequence[Place]], starts: Iterable[Place]) -> set[Place]:
    """Return each position on a walk of the edges from the starts, the starts too.

    Complexity: linear in the edges.
    """
    found = set(starts)
    pending = list(found)
    while pending:
        for after in edges.get(pending.pop(), ()):
            if after not in found:
                found.add(after)
                pending.append(after)
    return found


def predecessors_of(successors: Mapping[Place, tuple[Place, ...]]) -> dict[Place, list[Place]]:
    """Return the positions that go to each position: the reverse of the edges.  Complexity: linear in the edges."""
    predecessors: dict[Place, list[Place]] = {}
    for place, targets in successors.items():
        for target in targets:
            predecessors.setdefault(target, []).append(place)
    return predecessors


def returning_places(successors: Mapping[Place, tuple[Place, ...]], exits: Iterable[Place]) -> frozenset[Place]:
    """Return each position on a path from the entry of the hot part to an exit (the walk).

    Complexity: linear in the edges.
    """
    entry = [ENTRY] if ENTRY in successors else []
    return frozenset(reachable(predecessors_of(successors), exits) & reachable(successors, entry))


def flow_of(code: Code) -> Flow:
    """Return the control flow of a function (the walk).

    A ret is an exit, and a jump to a different function is an exit too.  A trap and a call that does not return end
    a path.
    Complexity: linear in the instructions of the function.
    """
    owned = code.parts()
    parts = tuple(tuple(part.counted()) for part in owned)
    sections = {part.section: index for index, part in enumerate(owned)}
    offsets = [[instruction.offset for instruction in items] for items in parts]
    successors: dict[Place, tuple[Place, ...]] = {}
    callees: dict[Place, str] = {}
    exits: list[Place] = []
    for part, items in enumerate(parts):
        for index, instruction in enumerate(items):
            place = (part, index)
            following: tuple[Place, ...] = ((part, index + 1),) if index + 1 < len(items) else ()
            mnemonic = instruction.mnemonic
            successors[place] = following
            if mnemonic == "ret" or mnemonic in TRAP_MNEMONICS:
                successors[place] = ()
                if mnemonic == "ret":
                    exits.append(place)
            elif instruction.is_jump:
                target, leaves = jump_target(instruction, part, sections, offsets)
                is_conditional = mnemonic != "jmp"
                if leaves:
                    callees[place] = callee_of(instruction)
                    exits.append(place)
                taken = () if target is None else (target,)
                successors[place] = tuple(dict.fromkeys((*following, *taken))) if is_conditional else taken
            elif mnemonic == "call":
                callee = callee_of(instruction)
                callees[place] = callee
                if is_noreturn(callee) or not following or items[index + 1].mnemonic in TRAP_MNEMONICS:
                    successors[place] = ()
    return Flow(parts, successors, callees, returning_places(successors, exits))


def failure_kind(flow: Flow, start: Place) -> str:
    """Return the kind of the failure path from a position (the walk).

    The kind is the first kind of FAILURE_KINDS that has a callee of the path, or trap.  Complexity: linear in the
    instructions of the path.
    """
    called = {flow.callees[place] for place in reachable(flow.successors, [start]) if place in flow.callees}
    return next((kind for kind, prefixes in FAILURE_KINDS if any(name.startswith(prefixes) for name in called)), TRAP)


# ── The normalization ──────────────────────────────────────────────


# The class of each name of a general register of x86-64 with no specified role (the normalization).
GENERAL_CLASSES = (
    {
        name: width
        for letter in HIGH_BYTE_REGISTERS
        for name, width in (
            (f"r{letter}x", "g64"),
            (f"e{letter}x", "g32"),
            (f"{letter}x", "g16"),
            (f"{letter}l", "g8"),
            (f"{letter}h", "g8"),
        )
    }
    | {
        name: width
        for base in INDEX_REGISTERS
        for name, width in ((f"r{base}", "g64"), (f"e{base}", "g32"), (base, "g16"), (f"{base}l", "g8"))
    }
    | {
        name: width
        for number in range(8, 16)
        for name, width in (
            (f"r{number}", "g64"),
            (f"r{number}d", "g32"),
            (f"r{number}w", "g16"),
            (f"r{number}b", "g8"),
        )
    }
)


def register_class(word: str) -> str:
    """Return the class of a register name, or the word itself when it names no register of a class."""
    general = GENERAL_CLASSES.get(word)
    if general is not None or word in FIXED_REGISTERS:
        return general or word
    for prefix, vector in VECTOR_CLASSES:
        if word.startswith(prefix) and word[len(prefix) :].isdigit():
            return vector
    is_mask = len(word) == 2 and word.startswith(MASK_CLASS) and word[1].isdigit()
    return MASK_CLASS if is_mask else word


def normalized_operand(operand: objdump.Operand) -> str:
    """Return one operand with the class of each register, and with no displacement of rip or of zero.

    The normalization gives the reason of both.
    """
    if isinstance(operand, objdump.Memory):
        keeps_displacement = operand.base != RIP and operand.displacement != 0
        return operand.spelling(register_class, keeps_displacement=keeps_displacement)
    return operand.spelling(register_class)


def normalized_operands(operands: Sequence[objdump.Operand]) -> str:
    """Return the operands of an instruction after the normalization, as objdump divides them."""
    return objdump.OPERAND_SEPARATOR.join(normalized_operand(operand) for operand in operands)


def symbol_text(instruction: Instruction) -> str:
    """Return the symbol of the relocation of an instruction that is no jump and no call (the normalization)."""
    symbol = instruction.symbol
    if symbol is None:
        return ""
    if symbol.startswith(LOCAL_CONSTANT) and symbol[len(LOCAL_CONSTANT) :].isdigit():
        return f" -> {LOCAL_CONSTANT}"
    if symbol.startswith("."):
        return f" -> .{symbol[1:].split('.', 1)[0]}"
    return f" -> {instruction.name or symbol}"


def classified(flow: Flow, place: Place, instruction: Instruction) -> tuple[str, StepClass, str, Place | None]:
    """Return the text and the class of one instruction on a returning path, and its failure kind or its callee.

    The fourth value is the target of a loop edge, or None.

    A conditional jump with a returning edge and a failure edge is a check of the failure path.  A jump into an
    earlier instruction of its own part is the edge of a loop, when a path from that instruction comes back to the
    jump (is_loop_edge()).
    """
    head = instruction.head
    callee = flow.callees.get(place)
    if callee is not None:
        return f"{head} {callee}", StepClass.CALL, callee, None
    if instruction.is_jump:
        targets = flow.successors[place]
        returning = [target for target in targets if target in flow.returning]
        failures = [target for target in targets if target not in flow.returning]
        if failures and returning:
            kind = failure_kind(flow, failures[0])
            return f"{head} !{kind}", StepClass.CHECK, kind, None
        taken = returning[-1] if returning else None
        loop = taken if taken is not None and is_loop_edge(flow, place, taken) else None
        return f"{head} {'->' if loop is None else '<-'}", StepClass.BRANCH, "", loop
    text = f"{head} {normalized_operands(instruction.operands)}".strip() + symbol_text(instruction)
    if instruction.mnemonic in DIVISIONS:
        return text, StepClass.DIVISION, "", None
    if (
        instruction.mnemonic not in ADDRESS_ONLY
        and not instruction.is_indexed_store
        and any(isinstance(operand, objdump.Memory) and operand.index is not None for operand in instruction.operands)
    ):
        return text, StepClass.INDEXED, "", None
    return text, StepClass.PLAIN, "", None


def is_loop_edge(flow: Flow, place: Place, target: Place) -> bool:
    """True when a jump goes to an earlier instruction of its own part, and a path from that target comes back to it.

    A jump back in the sequence of the addresses can also go into code that does not go round, such as an entry block
    that the compiler puts after a tail.  Such a jump is no loop edge.  Complexity: linear in the edges.
    """
    return target[0] == place[0] and target[1] <= place[1] and place in reachable(flow.successors, [target])


def steps_of(code: Code) -> tuple[Step, ...]:
    """Return the instructions of a function on its returning paths, in sequence (the walk, the normalization).

    The instructions of a loop are the instructions on a path from the target of a loop edge back to that edge.
    Complexity: linear in the instructions of the function, and linear in the edges for each loop edge.
    """
    flow = flow_of(code)
    places = [
        (part, index)
        for part, items in enumerate(flow.parts)
        for index in range(len(items))
        if (part, index) in flow.returning
    ]
    position = {place: number for number, place in enumerate(places)}
    predecessors = predecessors_of(flow.successors)
    in_loop: set[int] = set()
    drafts: list[tuple[str, StepClass, str, Instruction]] = []
    for number, place in enumerate(places):
        instruction = flow.parts[place[0]][place[1]]
        text, kind, detail, loop = classified(flow, place, instruction)
        if loop is not None:
            body = reachable(flow.successors, [loop]) & reachable(predecessors, [place])
            in_loop.update(position[item] for item in body if item in position)
        drafts.append((text, kind, detail, instruction))
    return tuple(
        Step(
            text,
            kind,
            detail,
            instruction.head,
            instruction.is_locked,
            number in in_loop,
            instruction.shown,
            bool(instruction.opaque),
        )
        for number, (text, kind, detail, instruction) in enumerate(drafts)
    )


# ── The verdict ────────────────────────────────────────────────────


@dataclass(frozen=True, slots=True)
class Verdict:
    """The verdict of one pair: its problems, the family-only instructions, and the counts of the two sides."""

    problems: tuple[str, ...]
    added: tuple[Step, ...]
    family_count: int
    raw_count: int

    @property
    def is_longer(self) -> bool:
        """True when the family side has more instructions on its returning paths than the raw side."""
        return self.family_count > self.raw_count


def family_only(family: Sequence[Step], raw: Sequence[Step]) -> list[Step]:
    """Return the instructions of the family side that are not in one longest subsequence of the texts (the verdict).

    Of two subsequences of the same length, the rule always takes the same one, and each run then gives the same
    instructions.  Complexity: O(n * m) in the instructions of the two sides.
    """
    rows, columns = len(family), len(raw)
    lengths = [[0] * (columns + 1) for _ in range(rows + 1)]
    for row in range(rows - 1, -1, -1):
        for column in range(columns - 1, -1, -1):
            if family[row].text == raw[column].text:
                lengths[row][column] = lengths[row + 1][column + 1] + 1
            else:
                lengths[row][column] = max(lengths[row + 1][column], lengths[row][column + 1])
    added: list[Step] = []
    row = column = 0
    while row < rows and column < columns:
        if family[row].text == raw[column].text:
            row += 1
            column += 1
        elif lengths[row + 1][column] >= lengths[row][column + 1]:
            added.append(family[row])
            row += 1
        else:
            column += 1
    added.extend(family[row:])
    return added


def hardening_flags_on(flags: Sequence[str]) -> tuple[str, ...]:
    """Return each flag of HARDENING_FLAGS that the last word of the flag, or of its negation, turns on.

    Complexity: linear in the words, times the flags of HARDENING_FLAGS.
    """
    states: dict[str, bool] = {}
    for word in flags:
        for flag in HARDENING_FLAGS:
            if word == flag:
                states[flag] = True
            elif word == HARDENING_OFF + flag.removeprefix("-fharden-"):
                states[flag] = False
    return tuple(flag for flag in HARDENING_FLAGS if states.get(flag, False))


def is_hardened(flags: Sequence[str]) -> bool:
    """True when the last word of a flag of HARDENING_FLAGS, or of its negation, turns that flag on."""
    return bool(hardening_flags_on(flags))


def step_problem(probe: Probe, step: Step) -> str | None:
    """Return the problem of one family-only instruction, or None when the probe declares it (the verdict)."""
    if step.kind is StepClass.CHECK and step.detail not in probe.checks:
        return f"the family side adds a check into a {step.detail} path: {step.shown}"
    if step.kind is StepClass.BRANCH and not probe.branches:
        return f"the family side adds a branch: {step.shown}"
    if step.kind is StepClass.CALL and step.detail not in probe.calls:
        return f"the family side adds a call of {step.detail}: {step.shown}"
    if step.kind is StepClass.DIVISION:
        return f"the family side adds a division: {step.shown}"
    if step.kind is StepClass.INDEXED:
        return f"the family side adds a load with an index register: {step.shown}"
    if step.is_in_loop and not probe.branches:
        return f"the family side adds work to a loop: {step.shown}"
    return None


def verdict(probe: Probe, family: Sequence[Step], raw: Sequence[Step], hardened: bool) -> Verdict:
    """Return the verdict of one pair (the verdict).

    In a unit with a flag of HARDENING_FLAGS, a family-only check into a trap path that the probe does not declare is
    a second test.  The rule accepts HARDENING_TESTS of them for each family-only check and branch that the probe
    declares.
    """
    added = family_only(family, raw)
    problems = [
        f"the reader gives no typed operand of {step.shown}, so the class of the instruction is not known.  Give "
        "assay.readers.objdump the spelling of the operand"
        for step in (*family, *raw)
        if step.is_opaque
    ]
    declared = hardening_tests = 0
    for step in added:
        if hardened and step.kind is StepClass.CHECK and step.detail == TRAP and TRAP not in probe.checks:
            hardening_tests += 1
            continue
        problem = step_problem(probe, step)
        if problem is not None:
            problems.append(problem)
        elif step.kind in (StepClass.CHECK, StepClass.BRANCH):
            declared += 1
    if hardening_tests > HARDENING_TESTS * declared:
        problems.append(
            f"the family side adds {hardening_tests} checks into a trap path, and the hardening of its {declared} "
            f"declared checks and branches gives at most {HARDENING_TESTS * declared}"
        )
    family_locks = sorted({step.head for step in family if step.is_locked})
    raw_locks = sorted({step.head for step in raw if step.is_locked})
    if family_locks != raw_locks:
        problems.append(
            f"the family side holds the locked instructions {family_locks}, and the raw side holds {raw_locks}.  The "
            f"two sides do not do the same atomic work"
        )
    if not probe.declares_structure and len(family) > len(raw) + probe.longer:
        limit = f"declares at most {probe.longer} more" if probe.longer else "declares no cost"
        problems.append(
            f"the family side has {len(family)} instructions on its returning paths, and the raw side has "
            f"{len(raw)}.  The probe {limit}"
        )
    return Verdict(tuple(problems), tuple(added), len(family), len(raw))


def pair_findings(
    functions: Mapping[str, Code], probes: Iterable[Probe], hardened: bool, target: str
) -> tuple[list[check_report.Finding], list[str], dict[str, Verdict]]:
    """Judge each pair of the probe object of one target (the verdict).

    Each finding and each shown disassembly names the target (the targets).

    Returns:
        The errors, the disassembly of each probe with an error, and the verdict of each probe
    """
    found: list[check_report.Finding] = []
    shown: list[str] = []
    verdicts: dict[str, Verdict] = {}
    for probe in probes:
        family = functions.get(probe.name, Code(probe.name))
        raw = functions.get(probe.name + RAW_SUFFIX, Code(probe.name + RAW_SUFFIX))
        result = verdict(probe, steps_of(family), steps_of(raw), hardened)
        verdicts[probe.name] = result
        named = f"probe {probe.name} for -march={target}"
        found += [
            check_report.Finding(
                "error",
                PROBE_SOURCE,
                0,
                RULE,
                f"{named}: {problem}.  The claim: {probe.claim}",
                "shape",
                f"{probe.name} -march={target}",
            )
            for problem in result.problems
        ]
        if result.problems:
            shown.append(f"{named}, the family function:\n{family.text()}\n{named}, the raw function:\n{raw.text()}")
    return found, shown, verdicts


def cost_lines(verdicts: Mapping[str, Verdict], probes: Iterable[Probe], target: str) -> list[str]:
    """Return one plain line for each pair of a target with a declared cost and a longer family side (the costs).

    A pair with a problem has an error, and it has no line.  Complexity: linear in the probes and their family-only
    instructions.
    """
    lines: list[str] = []
    for probe in probes:
        result = verdicts.get(probe.name)
        if result is None or result.problems or not (probe.declares_cost and result.is_longer):
            continue
        added = ", ".join(step.text for step in result.added)
        lines.append(
            f"{RULE}: probe {probe.name} for -march={target}: the family side has {result.family_count} instructions "
            f"on its returning paths, and the raw side has {result.raw_count}.  The family-only instructions are: "
            f"{added}"
        )
    return lines


# ── The flags ──────────────────────────────────────────────────────


def code_flags(words: Sequence[str], source: str) -> list[str]:
    """Return the words of a compile command that change the code, in sequence, with no compiler and no source."""
    flags: list[str] = []
    index = 1
    while index < len(words):
        word = words[index]
        if word in SEPARATE_VALUE:
            index += 2
            continue
        index += 1
        if word == source or word in NOT_CODE_WORDS or word.startswith(NOT_CODE_PREFIXES):
            continue
        flags.append(word)
    return flags


def without_target(flags: Iterable[str]) -> set[str]:
    """Return the code words with no word that starts with TARGET_WORDS, which each compile replaces (the targets)."""
    return {flag for flag in flags if not flag.startswith(TARGET_WORDS)}


def flag_findings(probe_flags: Sequence[str], base_flags: Sequence[Sequence[str]]) -> list[check_report.Finding]:
    """Compare the code words of the probe unit with those of the foundation units (the flags of the pairs)."""
    messages: list[str] = []
    base_sets = [without_target(flags) for flags in base_flags]
    if not base_sets:
        messages.append("the compile database has no unit of the target foundation.  The rule cannot compare the flags")
    for other in base_sets[1:]:
        if other != base_sets[0]:
            messages.append(f"the foundation units do not have the same code flags: {sorted(other ^ base_sets[0])}")
    probe_set = without_target(probe_flags)
    base_set = base_sets[0] if base_sets else probe_set
    messages += [
        f"each foundation unit compiles with {flag}, and the probe unit does not.  Give the probe unit of "
        f"{PROBE_CMAKE} the flags of the foundation library.  Then each build compares the pairs with its own flags"
        for flag in sorted(base_set - probe_set)
    ]
    messages += [
        f"the probe unit compiles with {flag}, and no foundation unit does.  Remove the flag from {PROBE_CMAKE}.  "
        f"Then the pairs compile with the flags of the foundation library"
        for flag in sorted(probe_set - base_set)
    ]
    return [check_report.Finding("error", PROBE_CMAKE, 0, RULE, message, "flags") for message in messages]


# ── The core part ──────────────────────────────────────────────────


def has_sanitizer(entry: compdb.CompileEntry) -> bool:
    """True when the compile command of a row holds a sanitizer word (the compiles)."""
    return any(word.startswith(SANITIZER_WORDS) for word in entry.argv())


def command_words(entry: compdb.CompileEntry, obj: Path, with_sanitizers: bool, target: str | None = None) -> list[str]:
    """Return the compile command of a row with a different object (the compiles).

    The command has no sanitizer word when `with_sanitizers` is False, and the zero fill in place of the pattern fill
    (PATTERN_FILL).  With a target, the command has no word that
    starts with TARGET_WORDS, and it ends with -march=TARGET (the targets).  With no target, the command keeps the
    target of the build.
    """
    words: list[str] = []
    arguments = list(entry.argv())
    index = 0
    while index < len(arguments):
        word = arguments[index]
        index += 1
        if word == "-o" and index < len(arguments):
            words += [word, str(obj)]
            index += 1
        elif target is not None and word.startswith(TARGET_WORDS):
            continue
        elif word == PATTERN_FILL and not with_sanitizers:
            words.append(ZERO_FILL)
        elif with_sanitizers or not word.startswith(SANITIZER_WORDS):
            words.append(word)
    return words if target is None else [*words, f"-march={target}"]


def compiled_functions(
    entry: compdb.CompileEntry, with_sanitizers: bool, target: str | None = None
) -> tuple[objdump.Function, ...]:
    """Compile the unit of a row of the compile database into a scratch object, and return each of its functions.

    command_words() gives the command for the target.  The quarantine plugin writes only the section of the object,
    because the command gives it no report directory.

    Raises:
        CompileFailed: If the compile or the disassembly fails
    """
    with tempfile.TemporaryDirectory(prefix="codegen-shapes-") as scratch:
        obj = Path(scratch) / "core_shapes.o"
        words = command_words(entry, obj, with_sanitizers, target)
        with jobserver.held_slot():
            result = proc.run(proc.Command(words, timeout_s=COMPILE_LIMIT_S, cwd=Path(entry.directory)))
        if result.exit != 0:
            named = "" if target is None else f" for -march={target}"
            raise CompileFailed(f"the compile of {entry.file}{named} fails:\n{result.err[-2000:]}")
        return disassembled(obj)


def compiled_codes(entry: compdb.CompileEntry, with_sanitizers: bool, target: str) -> dict[str, Code]:
    """Compile the unit of a row for a target, and return the code of each function (compiled_functions()).

    Raises:
        CompileFailed: If the compile or the disassembly fails
    """
    return codes_of(compiled_functions(entry, with_sanitizers, target))


def each_at_once[Item, Result](work: Callable[[Item], Result], items: Sequence[Item]) -> list[Result]:
    """Do the work for each item at the same time, one thread for each item, and return the results in sequence."""
    from concurrent.futures import ThreadPoolExecutor

    with ThreadPoolExecutor(max_workers=min(proc.DEFAULT_JOBS, max(1, len(items)))) as pool:
        return list(pool.map(work, items))


def disassembled(obj: Path) -> tuple[objdump.Function, ...]:
    """Return each function of an object.

    Raises:
        CompileFailed: If objdump or c++filt fails
    """
    try:
        return objdump.functions(obj)
    except objdump.ObjdumpError as problem:
        raise CompileFailed(str(problem)) from None


def unit_entry(context: runner.ElfContext, source: str) -> compdb.CompileEntry | None:
    """Return the row of the compile database that compiles a unit of the tree, or None."""
    wanted = os.path.normpath(context.root / source)
    return next((entry for entry in context.entries() if os.path.normpath(entry.file) == wanted), None)


def foundation_entries(context: runner.ElfContext) -> list[compdb.CompileEntry]:
    """Return the rows of the compile database that compile an object of the target foundation, sorted by object."""
    objects = context.objects_of(FOUNDATION)
    return sorted(
        (entry for entry in context.entries() if entry.output in objects), key=lambda entry: entry.output or ""
    )


def planted_probes(context: runner.ElfContext) -> tuple[Probe, ...] | None:
    """Return the probes of the plant.txt of a plant, or None for a build (the pairs).

    Raises:
        runner.BuildError: If a probe row does not have its shape
    """
    if context.planted is None:
        return None
    try:
        return tuple(probe_of_row(row) for row in context.planted.rows if row.words[0] == "probe")
    except rows_grammar.RowsError as problem:
        raise runner.BuildError(str(problem)) from None


def count_lines(
    verdicts: Mapping[str, Verdict], instrumented: Mapping[str, Code] | None, probes: Iterable[Probe], target: str
) -> list[str]:
    """Return one line with the counts of each pair of a target, and the counts with the sanitizer (the costs)."""
    lines: list[str] = []
    for probe in probes:
        result = verdicts[probe.name]
        line = f"{RULE}: probe {probe.name} for -march={target}: family {result.family_count}, raw {result.raw_count}"
        if instrumented is not None:
            family = len(steps_of(instrumented.get(probe.name, Code(probe.name))))
            raw = len(steps_of(instrumented.get(probe.name + RAW_SUFFIX, Code(probe.name + RAW_SUFFIX))))
            line += f".  With the sanitizer: family {family}, raw {raw}"
        lines.append(line)
    return lines


@dataclass(frozen=True, slots=True)
class Examination:
    """The result of one run of the rule (the parts, the costs).

    `found` holds the findings, `shown` the lines that the run prints, and `costs` the plain lines of the pairs with a
    declared cost and a longer family side (cost_lines()).
    """

    found: list[check_report.Finding] = field(default_factory=list)
    shown: list[str] = field(default_factory=list)
    costs: list[str] = field(default_factory=list)


def core_findings(context: runner.ElfContext) -> Examination:
    """Return the findings of the core part, the lines that the run prints and the cost lines (the compiles).

    The costs give the lines.

    Raises:
        runner.BuildError: If the build cannot be read
    """
    probe = unit_entry(context, PROBE_SOURCE)
    if probe is None:
        message = f"the compile database has no compile of {PROBE_SOURCE}.  The rule reads no probe"
        return Examination([check_report.Finding("error", PROBE_CMAKE, 0, RULE, message, "unit")])
    probe_flags = code_flags(probe.argv(), probe.file)
    found = flag_findings(probe_flags, [code_flags(entry.argv(), entry.file) for entry in foundation_entries(context)])
    probes = planted_probes(context) or PROBES
    hardened = is_hardened(probe_flags)
    result = Examination(found)
    for target_result in each_at_once(lambda target: target_findings(probe, probes, hardened, target), TARGETS):
        result.found.extend(target_result.found)
        result.shown.extend(target_result.shown)
        result.costs.extend(target_result.costs)
    return result


def target_findings(probe: compdb.CompileEntry, probes: Sequence[Probe], hardened: bool, target: str) -> Examination:
    """Compile the probe unit for one target, and return the findings, the printed lines and the cost lines.

    The targets, the compiles and the costs give the compiles and the lines.
    """
    kinds = (False, True) if has_sanitizer(probe) and target == TARGETS[0] else (False,)
    try:
        functions, *instrumented = each_at_once(lambda kind: compiled_codes(probe, kind, target), kinds)
    except CompileFailed as problem:
        return Examination(
            [check_report.Finding("error", PROBE_SOURCE, 0, RULE, " ".join(str(problem).split()), "compile")]
        )
    missing = [name for item in probes for name in (item.name, item.name + RAW_SUFFIX) if name not in functions]
    if missing:
        message = (
            f"the probe object for -march={target} holds no function {missing}.  The compiler gave the function a "
            f"different name, or {PROBE_SOURCE} does not hold it"
        )
        return Examination([check_report.Finding("error", PROBE_SOURCE, 0, RULE, message, "missing", target)])
    pairs, shown, verdicts = pair_findings(functions, probes, hardened, target)
    counts = count_lines(verdicts, next(iter(instrumented), None), probes, target)
    return Examination(pairs, [*shown, *counts], cost_lines(verdicts, probes, target))


# ── The wrappers ───────────────────────────────────────────────────


@dataclass(frozen=True, slots=True)
class Variant:
    """The words and the levels that one kind of build adds to the words that each build takes."""

    name: str
    levels: tuple[str, ...]
    flags: tuple[str, ...]


@dataclass(frozen=True, slots=True)
class Plan:
    """The compiler, the words that each build takes, and the variants of the kinds of build."""

    compiler: str
    base: tuple[str, ...]
    variants: tuple[Variant, ...] = field(default_factory=tuple)

    def targets(self) -> Iterator[tuple[str, list[str]]]:
        """Yield the name and the words of each compile: each level of each variant, for each target of TARGETS."""
        for variant in self.variants:
            for level in variant.levels:
                for target in TARGETS:
                    yield (
                        f"{variant.name} -march={target} {level}",
                        [*self.base, *variant.flags, level, f"-march={target}"],
                    )


def split_flags(flags: Iterable[str]) -> tuple[tuple[str, ...], tuple[str, ...]]:
    """Return the words that each build takes, and each word of PER_BUILD with no word of SWEPT, one time each.

    The words that each build takes hold the zero fill in place of the pattern fill (PATTERN_FILL).
    """
    words = [ZERO_FILL if flag == PATTERN_FILL else flag for flag in flags]
    base = tuple(flag for flag in words if not flag.startswith(PER_BUILD + DROPPED))
    per_build = tuple(
        dict.fromkeys(flag for flag in words if flag.startswith(PER_BUILD) and not flag.startswith(SWEPT))
    )
    return base, per_build


def variants_of(release: Sequence[str]) -> tuple[Variant, ...]:
    """Return the variants of the kinds of build from the words of PER_BUILD of the release unit.

    The flags of the wrappers give the variants.
    """
    verify = tuple(ENFORCE if flag == OBSERVE else flag for flag in release if flag != NDEBUG)
    return (
        Variant("debug", ("-O1",), DEBUG_FLAGS),
        Variant("release", ("-O2", "-O3"), tuple(release)),
        Variant("verify", ("-O3",), verify),
    )


def flag_problems(
    bases: Sequence[tuple[str, ...]], per_builds: Sequence[tuple[str, ...]], variants: Sequence[Variant]
) -> list[str]:
    """Return a problem for units that do not agree, and for words of PER_BUILD that no variant has."""
    problems: list[str] = []
    if any(base != bases[0] for base in bases) or any(set(item) != set(per_builds[0]) for item in per_builds):
        problems.append(
            "the foundation units do not have the same code flags.  The rule cannot take one set from them.  "
            "Give each unit of the foundation library the flags of the tree"
        )
    if not any(set(variant.flags) == set(per_builds[0]) for variant in variants):
        kinds = "; ".join(f"{variant.name} {' '.join(variant.flags) or 'with no word'}" for variant in variants)
        problems.append(
            f"the build gives the flags {sorted(per_builds[0])} of PER_BUILD, and no variant has these flags "
            f"and no other ({kinds}).  Give the flag to the variant of the kind of build that takes it.  Then "
            f"the rule compiles the wrappers with the flags of this build"
        )
    return problems


def census_prelude() -> str:
    """Return the reflection census, which is True when a namespace holds only covered functions (the censuses)."""
    covered = ", ".join(f'"{name}"' for name in COVERED_NAMES)
    return "\n".join(
        [
            "#include <meta>",
            "#include <string_view>",
            "namespace ct_disassembly {",
            "consteval bool is_covered(std::string_view name) {",
            f"    constexpr std::string_view covered[] = {{{covered}}};",
            "    for (std::string_view c : covered) if (c == name) return true;",
            "    return false;",
            "}",
            "consteval bool covers_every_primitive(std::meta::info ns) {",
            "    for (std::meta::info m : std::meta::members_of(ns, std::meta::access_context::unchecked())) {",
            "        if (!std::meta::is_function(m) && !std::meta::is_function_template(m)) continue;",
            "        if (!std::meta::has_identifier(m) || !is_covered(std::meta::identifier_of(m))) return false;",
            "    }",
            "    return true;",
            "}",
            "}  // namespace ct_disassembly",
        ]
    )


def wrapper_source(cases: Mapping[str, tuple[tuple[str, bool, str], ...]]) -> tuple[str, dict[str, bool]]:
    """Return the wrapper unit, and for each wrapper True when it takes pointers (the wrappers)."""
    names: dict[str, bool] = {}
    ns = CT_NAMESPACE
    coverage = (
        f'static_assert(ct_disassembly::covers_every_primitive(^^{ns}), "{ns} holds a function that the rule '
        f"{RULE} does not wrap.  Add its wrappers and its name to COVERED_NAMES.  Then the rule reads the compiled "
        f'code of the new primitive.");'
    )
    lines = [
        "#include <foundation/core/ConstantTime.h>",
        "#include <cstddef>",
        "#include <cstdint>",
        census_prelude(),
        coverage,
    ]
    for width, spelled in WIDTHS:
        specifications = (
            ("mask_from_bit", f"{spelled} b", f"return {ns}::mask_from_bit<{spelled}>(b);", spelled),
            ("select", f"{spelled} b, {spelled} x, {spelled} y", f"return {ns}::select<{spelled}>(b, x, y);", spelled),
            ("less", f"{spelled} x, {spelled} y", f"return {ns}::less<{spelled}>(x, y);", spelled),
            ("is_zero", f"{spelled} x", f"return {ns}::is_zero<{spelled}>(x);", spelled),
            ("cswap", f"{spelled} c, {spelled}* x, {spelled}* y", f"{ns}::cswap<{spelled}>(c, *x, *y);", "void"),
        )
        for primitive, parameters, body, result in specifications:
            name = f"ct_fixy_{primitive}_{width}"
            names[name] = "*" in parameters
            lines.append(f'extern "C" {result} {name}({parameters}) noexcept {{ {body} }}')
    for length in STATIC_EQ_LENGTHS:
        # A View of a fixed extent holds one pointer and copies trivially, so it comes in a register as a pointer
        # does, and the wrapper makes no View from a pointer.
        name = f"ct_fixy_eq_static_{length}"
        names[name] = True
        view = f"::foundation::core::View<std::byte const, {length}>"
        lines.append(f'extern "C" bool {name}({view} a, {view} b) noexcept {{ return {ns}::eq(a, b); }}')
    for rel, file_cases in cases.items():
        # A case of a header includes the header here.  A case of a source file includes its own headers.
        if rel.startswith("include/"):
            lines.append(f"#include <{PurePosixPath(rel).relative_to('include')}>")
        for name, takes_pointers, definition in file_cases:
            names[name] = takes_pointers
            lines.append(definition)
    return "\n".join(lines) + "\n", names


def instruction_text(instruction: objdump.Instruction) -> str:
    """Return the mnemonic and the operands of an instruction, and the symbol of its relocation."""
    base = " ".join(part for part in (instruction.mnemonic, instruction.operand_spelling()) if part)
    return base if instruction.relocation is None else f"{base} (relocation {instruction.relocation.symbol})"


def wrapper_problems(name: str, body: Sequence[objdump.Instruction], takes_pointers: bool) -> list[str]:
    """Return each refused instruction of one wrapper (the wrappers).

    A function that takes no pointer has no public address to read.  Each memory operand of a general register then
    reads an address that a secret can make.  A function that takes pointers can read through them, but not with an
    index register.  The rule refuses an operand that the reader gives as `Opaque`, because it cannot see what it reads.
    """
    problems: list[str] = []
    for instruction in body:
        mnemonic = instruction.mnemonic
        text = instruction_text(instruction)
        if mnemonic.startswith("nop"):
            continue
        if any(isinstance(operand, objdump.Opaque) for operand in instruction.operands):
            problems.append(f"an operand that the reader cannot read: {text}")
        if (mnemonic.startswith("j") and mnemonic != "jmp") or mnemonic.startswith("loop"):
            problems.append(f"conditional branch: {text}")
        elif mnemonic == "call":
            problems.append(f"call: {text}")
        elif mnemonic == "jmp" and instruction.relocation is not None and instruction.relocation.symbol != name:
            problems.append(f"jump out of the function: {text}")
        elif mnemonic in ("div", "idiv"):
            problems.append(f"operand-dependent latency: {text}")
        # lea calculates an address and reads no memory.  It is arithmetic.
        if mnemonic == "lea":
            continue
        for memory in instruction.memories:
            if memory.index is not None:
                problems.append(f"indexed load or store: {text}")
            elif set(memory.registers()) - PUBLIC_REGISTERS and not takes_pointers:
                problems.append(f"load or store through a calculated address: {text}")
    return problems


def wrapper_results(plan: Plan, source: Path, expected: Mapping[str, bool], include: Path) -> list[str]:
    """Compile the wrapper unit for each target of the plan, and return each problem with its target and wrapper.

    The compiles of the targets run at the same time, one thread for each.

    Raises:
        CompileFailed: If a compile or objdump fails, or a target gives no code for a wrapper
    """
    targets = list(plan.targets())

    def one_target(index: int) -> list[str]:
        """Compile and read the wrapper unit for one target."""
        target, flags = targets[index]
        obj = source.parent / f"ct_{index}.o"
        command = [
            plan.compiler,
            *flags,
            "-fno-asynchronous-unwind-tables",
            f"-I{include}",
            "-c",
            str(source),
            "-o",
            str(obj),
        ]
        with jobserver.held_slot():
            result = proc.run(proc.Command(command, timeout_s=COMPILE_LIMIT_S))
        if result.exit != 0:
            raise CompileFailed(
                f"the compile of the wrappers fails for {target}: {shlex.join(command)[:300]}: {result.err[-1500:]}"
            )
        functions = {function.symbol: function.instructions for function in disassembled(obj)}
        missing = [name for name in expected if name not in functions]
        if missing:
            raise CompileFailed(f"{target} gives no code for {missing}")
        return [
            f"{target} {name}: {problem}"
            for name, takes_pointers in expected.items()
            for problem in wrapper_problems(name, functions[name], takes_pointers)
        ]

    return [problem for found in each_at_once(one_target, range(len(targets))) for problem in found]


# ── The census of the grade ────────────────────────────────────────


def whole_name(leaf: tsast.Node) -> tsast.Node:
    """Return the full name of a leaf node: its template name, then the name with its namespaces around it.

    A leaf in the template arguments of a name is a name of its own.  The walk then stops at an argument list.
    """
    node = leaf
    while node.parent is not None and (
        node.parent.type == "qualified_identifier" or (node.parent.type in NAME_OWNERS and node.field == "name")
    ):
        node = node.parent
    return node


def states_grade(name: tsast.Node, aliases: Sequence[tsast.NamespaceAlias]) -> bool:
    """Return True when a full name states the constant-time grade through the role or the atom."""
    qualified = tsast.qualified_parts(name)
    if qualified is None:
        return False
    is_global, parts = qualified
    for index, part in enumerate(parts):
        before = parts[:index]
        if part == CTCRYPTO_ROLE:
            return True
        if part == CTCRYPTO_ATOM and before:
            resolved = tsast.resolve_namespace(before, name, list(aliases), is_global=is_global)
            if before[-1] in CTCRYPTO_ATOM_QUALIFIERS or resolved[-1:] == ("atom",):
                return True
    return False


def grade_statements(root: Path) -> tuple[dict[str, list[tuple[int, str]]], list[str]]:
    """Return the names that state the constant-time grade in each file of the roots, and each file with no tree.

    The rule reads the parse tree of each C++ file that git holds in
    CTCRYPTO_ROOTS (the censuses).  Each full name counts one time.
    Complexity: one load of each parse tree, and linear in the leaf nodes of
    names.

    Raises:
        tsast.KitMissing: If the pinned kit is not installed
    """
    files = [
        path
        for path in tsast.tracked_files(root)
        if path.startswith(CTCRYPTO_ROOTS) and tsast.is_in_cpp_scope(path) and path not in CTCRYPTO_DEFINITION_FILES
    ]
    statements: dict[str, list[tuple[int, str]]] = {}
    unreadable: list[str] = []
    for path, tree in zip(files, tsast.parse_files(root, files), strict=True):
        if tree.diagnostic is not None:
            unreadable.append(path)
            continue
        aliases = tsast.namespace_aliases(tree)
        seen: set[int] = set()
        for leaf in tree.find(*NAME_LEAVES):
            if leaf.text not in (CTCRYPTO_ROLE, CTCRYPTO_ATOM):
                continue
            name = whole_name(leaf)
            if name.index in seen or not states_grade(name, aliases):
                continue
            seen.add(name.index)
            statements.setdefault(path, []).append((name.line, tsast.spelled(name)))
    return statements, unreadable


def grade_findings(root: Path, cases: Mapping[str, tuple[tuple[str, bool, str], ...]]) -> list[check_report.Finding]:
    """Return an error for each statement of the grade with no case, each incorrect case and each unparsed file.

    The censuses give the census.  An unparsed file is a file that the kit cannot parse.

    Raises:
        tsast.KitMissing: If the pinned kit is not installed
    """
    statements, unreadable = grade_statements(root)
    found = [
        check_report.Finding(
            "error",
            path,
            line,
            RULE,
            f"a production name states the constant-time grade with {spelled}, and it has no case in CTCRYPTO_CASES",
            "grade",
            spelled,
        )
        for path, lines in statements.items()
        if path not in cases
        for line, spelled in lines
    ]
    found += [
        check_report.Finding(
            "error",
            path,
            0,
            RULE,
            "the tree-sitter kit cannot parse the file.  The census cannot read it",
            "unparsed",
        )
        for path in unreadable
    ]
    for path, file_cases in cases.items():
        if not file_cases:
            found.append(
                check_report.Finding(
                    "error",
                    path,
                    0,
                    RULE,
                    "the case entry of the file holds no wrapper.  It does a check of nothing",
                    "case",
                )
            )
        if path not in statements:
            found.append(
                check_report.Finding(
                    "error", path, 0, RULE, "the case entry names a file that states no constant-time grade", "case"
                )
            )
    return found


def constant_time_findings(context: runner.ElfContext) -> list[check_report.Finding]:
    """Return the findings of the constant-time part (the wrappers).

    Raises:
        runner.BuildError: If the build cannot be read
        runner.NotApplicable: If the pinned kit of the parse trees is not installed
    """
    release = unit_entry(context, RELEASE_SOURCE)
    units = foundation_entries(context)
    if release is None or not units:
        return [
            check_report.Finding(
                "error",
                CT_CMAKE,
                0,
                RULE,
                f"the compile database has no compile of {RELEASE_SOURCE} or of the target foundation.  The rule "
                f"has no flags for the wrappers",
                "unit",
            )
        ]
    splits = [split_flags(code_flags(entry.argv(), entry.file)) for entry in units]
    variants = variants_of(split_flags(code_flags(release.argv(), release.file))[1])
    found = [
        check_report.Finding("error", CT_CMAKE, 0, RULE, problem, "flags")
        for problem in flag_problems([base for base, _ in splits], [item for _, item in splits], variants)
    ]
    plan = Plan(units[0].argv()[0], splits[0][0], variants)
    text, names = wrapper_source(CTCRYPTO_CASES)
    try:
        with tempfile.TemporaryDirectory(prefix="codegen-shapes-ct-") as scratch:
            source = Path(scratch) / "ct_wrappers.cpp"
            source.write_text(text, encoding="utf-8")
            problems = wrapper_results(plan, source, names, context.root / "include")
    except CompileFailed as failed:
        return [*found, check_report.Finding("error", CT_HEADER, 0, RULE, " ".join(str(failed).split()), "compile")]
    found += [check_report.Finding("error", CT_HEADER, 0, RULE, problem, "wrapper") for problem in problems]
    try:
        return [*found, *grade_findings(context.root, CTCRYPTO_CASES)]
    except tsast.KitMissing as problem:
        raise runner.NotApplicable(f"the census of the grade reads the parse trees: {problem}") from None


# ── The rule ───────────────────────────────────────────────────────


def parts_of(context: runner.ElfContext) -> tuple[str, ...]:
    """Return the parts that the rule reads: each part for a build, and the rows "part NAME" of a plant."""
    if context.planted is None:
        return PARTS
    return tuple(
        row.words[1]
        for row in context.planted.rows
        if row.words[0] == "part" and len(row.words) == 2 and row.words[1] in PARTS
    )


def examine(context: runner.ElfContext) -> Examination:
    """Return the findings of each part of the build, the lines that the run prints and the cost lines (the parts).

    The costs give the lines.

    Raises:
        runner.NotApplicable: If the host is not x86_64, or the call gives no build directory
        runner.BuildError: If the build cannot be read
    """
    machine = platform.machine()
    if machine != EXPECTED_MACHINE:
        raise runner.NotApplicable(f"the expectations apply to {EXPECTED_MACHINE}, and this host is {machine}")
    parts = parts_of(context)
    if len(parts) > 1:
        # The context keeps each fact of the build after its first read, so the two parts read none of them twice.
        foundation_entries(context)

    def examine_part(part: str) -> Examination:
        """Return the result of one part."""
        return core_findings(context) if part == CORE else Examination(constant_time_findings(context))

    result = Examination()
    for examined in each_at_once(examine_part, [part for part in PARTS if part in parts]):
        result.found.extend(examined.found)
        result.shown.extend(examined.shown)
        result.costs.extend(examined.costs)
    return result


def findings(context: runner.ElfContext) -> list[check_report.Finding]:
    """Give the findings of each part of the build (the parts)."""
    return examine(context).found


def judge(rule: rule_registry.Rule, context: runner.ElfContext) -> list[check_report.Finding]:
    """Return the findings of the build.  The rule has no ledger, and each finding stays as it is.

    Raises:
        runner.NotApplicable: If the rule does not apply to the build
        runner.BuildError: If the build cannot be read
    """
    return examine(context).found


def run(rule: rule_registry.Rule, context: runner.ElfContext, warnings_dir: Path | None) -> int:
    """Run the rule on the build, write its findings, and print the counts of each pair (the costs).

    The run also prints the disassembly of the two functions of each probe with an error, and the cost lines.  With a
    warnings directory, it writes the cost lines to the numbers file of the rule (assay.core.report, the numbers
    files).

    Returns:
        0 with no error, 1 with an error, SKIPPED when the rule does not apply
    """
    try:
        result = examine(context)
    except runner.NotApplicable as reason:
        check_report.write_line(f"{RULE}: {reason}.  The rule does not apply")
        return runner.SKIPPED
    status = check_report.emit(result.found, RULE, warnings_dir)
    for block in [*result.shown, *result.costs]:
        check_report.write_line(block)
    if warnings_dir is not None:
        check_report.write_numbers(warnings_dir, RULE, result.costs)
    if status == 0:
        check_report.write_line(
            f"{RULE}: the {len(PROBES)} pairs hold with the flags of this build for {len(TARGETS)} targets, the probe "
            f"unit has the flags of the foundation library, and {len(wrapper_source(CTCRYPTO_CASES)[1])} wrappers have "
            f"no refused instruction in {len(TARGETS) * 4} compiles"
        )
    return status
