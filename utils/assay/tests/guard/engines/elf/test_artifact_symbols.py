"""The test of the rule artifact-symbols (assay.guard.engines.elf.artifact_symbols).

Cases
    The cases hold these parts of the rule:
      * The class of a symbol, and the mark of an import
      * The providers of the compiler and of a link line, and the owner of a
        name
      * The shapes of the ledger
      * The throws, the downcasts and the classes of planted archives
      * The hidden imports of planted objects.  Each unit plants the section
        of the quarantine plugin with an asm statement (HIDDEN_FIXTURES)
      * The run and the write of the rule on a planted build directory, also
        for two build kinds that one set of rows judges
      * The memory functions that a linked artifact takes from the C library
        or gives to the process
      * The calls that GCC emits itself and the functions of its support
        library, which get a row of their count: a new member of memcpy in
        an archive that imports it, which raises nothing, a first memcpy in
        an archive with no row and a second member of a helper of the
        support library, which fail, and a different new import of the C
        library, which still fails.
    The compile cases use the compiler that ASSAY_TEST_CXX names.  The
    registration of the test in test/CMakeLists.txt gives the compiler of the
    build.

Planted build directory
    Scratch compiles the units of UNITS, and it makes the archives of the
    libraries planted_tree, foundation, fixy and crucible from them.  It also
    makes a shared library and an archive of LINKED_UNITS in a directory that
    is not the build directory.  It writes a build kind, a reply of the file
    API and a ledger.
    The reply holds the libraries, the compiler, and a program with a link
    line.  A case changes the units of a library, the link line, the kind or
    the ledger, and then it runs or writes the rule.
"""

from collections import Counter
from collections.abc import Callable, Iterable
from functools import partial
from pathlib import Path
from tempfile import TemporaryDirectory

from assay.core import ledger as rule_ledger
from assay.core import proc, testing
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.guard.engines.elf import artifact_symbols, one_set, runner
from assay.readers import cmake, elf, sections
from assay.tests.guard.engines.elf.test_runner import quiet

RULE = artifact_symbols.RULE
REGISTRY_ROWS = (
    "rule artifact-symbols engine=elf scope=builddir ledger=count doc=XII | a planted symbol rule | lower it",
)
HEAD = f"# a planted ledger\nformat {rule_ledger.FORMAT}\nrule {RULE}\n"
# The row that a person writes for the call of atexit of the unit glibc in the library crucible, outside its door.
DOOR_ROW = (
    "@build/libcrucible.a | door-ratchet | 1 | atexit | the planted unit glibc registers an exit hook outside its "
    "door.  A planted slice moves the call\n"
)
START = HEAD + DOOR_ROW
KIND = "planted-kind"
OTHER = "planted-other"
ROWS_K = "configuration k kind k\nconfiguration k tier t\n"
# The head of an asm statement that plants the section of the quarantine plugin, and its end.  Each record of a unit
# is one more .ascii line between them.
SECTION_HEAD = (
    'asm(".pushsection .crucible.quarantine,\\"e\\",%progbits\\n"\n'
    '    ".ascii \\"# crucible-guard 2 stamp=planted\\\\n\\"\\n"\n'
)
SECTION_END = '    ".popsection\\n");\n'
# The units of the cases of the hidden imports, each with the symbols of the records of its section.
HIDDEN_FIXTURES = {
    # A call with a record of its symbol.
    "recorded": (("getenv",), '#include <cstdlib>\nconst char* home_entry() { return std::getenv("HOME"); }\n'),
    # A call with no record.
    "unrecorded": ((), '#include <cstdlib>\nconst char* home_entry() { return std::getenv("HOME"); }\n'),
    # A call in a local function that no section names.
    "dead": (
        (),
        (
            '#include <cstdlib>\n[[gnu::used]] static const char* dead_entry() { return std::getenv("HOME"); }\n'
            "int live_entry(int value) { return value + 1; }\n"
        ),
    ),
    # A call in a function that a record names, and the record connects to the call.
    "reached": (
        ("_Z12helper_entryv",),
        (
            '#include <cstdlib>\n[[gnu::noinline]] const char* helper_entry() { return std::getenv("HOME"); }\n'
            "const char* outer_entry() { return helper_entry(); }\n"
        ),
    ),
    # A typeinfo that only the type table of a catch names, and the calls of the catch with their records.
    "caught": (
        ("__cxa_begin_catch", "__cxa_end_catch"),
        (
            "#include <exception>\nextern int may_fail(int);\nint caught_entry(int value) noexcept {\n    try {\n"
            "        return may_fail(value);\n    } catch (const std::exception&) {\n        return -1;\n    }\n}\n"
        ),
    ),
    # A named variable with an initializer that names a library function: a data table of the tree.
    "table": ((), "#include <cstdlib>\nvoid* home_table[] = {reinterpret_cast<void*>(&std::getenv)};\n"),
    # A section with no named symbol that names a library function: data that the compiler makes.
    "anonymous": ((), 'asm(".pushsection .data.rel.ro.planted,\\"a\\"\\n.quad getenv\\n.popsection\\n");\n'),
}
# The units of the archives of the cases of the artifact.  Each unit gives one archive libUNIT.a.
FIXTURES = {
    # An error path that returns and does not throw.
    "clean": "struct Plain { int value = 0; };\nint clean_entry(int input) noexcept {\n    Plain plain{input};\n"
    "    return plain.value;\n}\n",
    "throws": "int throwing_entry(int input) {\n    if (input < 0) { throw input; }\n    return input;\n}\n",
    # A catch with no throw: the shape of Topology.cpp, which gives no finding.
    "catches": "extern int may_fail(int);\nint catching_entry(int input) noexcept {\n    try {\n"
    "        return may_fail(input);\n    } catch (...) {\n        return -1;\n    }\n}\n",
    "rtti": "struct Base { virtual ~Base() = default; virtual int tag() const { return 0; } };\n"
    "struct Derived final : Base { int tag() const override { return 1; } };\n"
    "int downcast_entry(Base* base) noexcept {\n    auto* derived = dynamic_cast<Derived*>(base);\n"
    "    return derived ? derived->tag() : -1;\n}\n",
    # A throw that a row admits, and a throw in a local function that nothing calls, which no link keeps.
    "admitted": "int admitted_throwing_entry(int input) {\n    if (input < 0) { throw input; }\n    return input;\n}\n"
    "[[gnu::used]] static int dead_throwing_entry(int input) {\n    if (input < 0) { throw input; }\n"
    "    return input;\n}\nint also_clean(int input) noexcept { return input; }\n",
    "polymorphic": "struct Admitted { virtual ~Admitted() = default; virtual int tag() const { return 2; } };\n"
    "int admitted_class_entry() noexcept { Admitted admitted; Admitted* held = &admitted;\n"
    "    return held->tag(); }\nAdmitted* admitted_make() { static Admitted one; return &one; }\n",
    # A class with a vtable in a different object: a reference, and not a definition.
    "references": "#include <new>\nstruct Elsewhere { Elsewhere() = default; virtual int tag() const; };\n"
    "Elsewhere* placed_entry(void* memory) noexcept { return new (memory) Elsewhere; }\n",
    "allocation": "#include <new>\nint allocation_entry(int input) { if (input < 0) { throw std::bad_alloc(); } "
    "return input; }\nint array_entry(int input) { if (input < 0) { throw std::bad_array_new_length(); }"
    " return input; }\n",
    # A function that throws std::bad_alloc and an int: the int throw stays a finding.
    "mixed": "#include <new>\nint mixed_entry(int input) {\n    if (input < 0) { throw std::bad_alloc(); }\n"
    "    if (input > 9) { throw input; }\n    return input;\n}\n",
    # A call of std::string_view::substr, which throws through the helper std::__throw_out_of_range_fmt.
    "helper": "#include <cstddef>\n#include <string_view>\n"
    "std::size_t helper_entry(std::string_view text, std::size_t start) {\n"
    "    return text.substr(start).size();\n}\n",
    # A weak reference to the downcast of the C++ runtime: a weak undefined symbol, and not a strong one.
    "weak_downcast": 'extern "C" [[gnu::weak]] void* __dynamic_cast(const void*, const void*, const void*, long);\n'
    "void* weak_downcast_entry(const void* pointer) noexcept {\n"
    "    return __dynamic_cast ? __dynamic_cast(pointer, nullptr, nullptr, 0) : nullptr;\n}\n",
}
ADMIT_ROWS = (
    "@build/libadmitted.a | throw | admit | admitted_throwing_entry | a planted throw\n"
    "@build/libpolymorphic.a | vtable | admit | Admitted | a planted class\n"
)
# The units of the planted build directory.  base holds a plain function, and threads holds a std::thread call.
# text is a planted std::string use.  guard holds a function-local static with an initializer that can throw.  It
# references the guard functions and __gxx_personality_v0 of the allowlist, and _Unwind_Resume of libgcc.  glibc
# holds calls of functions of glibc.  thrower holds a throw of an int.
UNITS = {
    "base": 'extern "C" int crucible_symbols_extern(int);\n'
    "int plain_entry(int value) { return crucible_symbols_extern(value) + 1; }\n",
    "threads": "#include <thread>\nunsigned thread_entry() noexcept { return std::thread::hardware_concurrency(); }\n",
    "text": "#include <cstddef>\n#include <string>\nstd::size_t text_entry(int count) {\n"
    "    std::string text(static_cast<std::size_t>(count), 'x');\n    return text.size();\n}\n",
    "guard": 'extern "C" int crucible_symbols_seed();\n'
    "int guard_entry() { static const int seeded = crucible_symbols_seed(); return seeded; }\n",
    "glibc": "#include <cstdlib>\n#include <cstring>\n"
    'extern "C" void crucible_symbols_at_exit();\n'
    "void copy_entry(char* to, const char* from, unsigned long size) { std::memcpy(to, from, size); }\n"
    "int exit_entry() { return std::atexit(crucible_symbols_at_exit); }\n",
    "thrower": "int thrower_entry(int input) {\n    if (input < 0) { throw input; }\n    return input;\n}\n",
    # Calls that GCC emits itself on x86_64 and on aarch64: the division and the conversion of a 128-bit integer through
    # __udivti3 and __floatuntidf of the support library, and a compare of memory through memcmp.
    "emitted": "unsigned __int128 divide_entry(unsigned __int128 dividend, unsigned __int128 divisor) {\n"
    "    return dividend / divisor;\n}\n"
    "double convert_entry(unsigned __int128 value) { return static_cast<double>(value); }\n"
    "int compare_entry(const void* left, const void* right, unsigned long size) {\n"
    "    return __builtin_memcmp(left, right, size);\n}\n",
    # A second member with a copy of memory of a size that is not constant: one more member that imports memcpy.
    "copy_twin": "void copy_twin_entry(char* to, const char* from, unsigned long size) {\n"
    "    __builtin_memcpy(to, from, size);\n}\n",
    # A second member with a division of 128 bits: one more member that imports __udivti3 of the support library.
    "divide_twin": "unsigned __int128 divide_twin_entry(unsigned __int128 dividend, unsigned __int128 divisor) {\n"
    "    return dividend / divisor;\n}\n",
    # A call of strlen of glibc, which the list of the calls of the compiler does not hold.
    "strings": "#include <cstring>\nunsigned long length_entry(const char* text) { return std::strlen(text); }\n",
    # The definitions of the names that the other units reference.  The library planted_tree of the root holds them.
    "externs": 'extern "C" int crucible_symbols_extern(int value) { return value; }\n'
    'extern "C" int crucible_symbols_seed() { return 7; }\nextern "C" void crucible_symbols_at_exit() {}\n',
    # The users of a function of a shared library, of an archive of a link line, and of no provider.
    "host_user": 'extern "C" int crucible_host_call(int);\nint host_entry(int value) { return crucible_host_call(value); }\n',
    "static_user": 'extern "C" int crucible_static_call(int);\n'
    "int static_entry(int value) { return crucible_static_call(value); }\n",
    "nowhere": 'extern "C" int crucible_symbols_nowhere(int);\n'
    "int nowhere_entry(int value) { return crucible_symbols_nowhere(value); }\n",
}
# The definitions of the shared library and of the archive of a link line.
LINKED_UNITS = {
    "host_impl": 'extern "C" int crucible_host_call(int value) { return value + 1; }\n',
    "static_impl": 'extern "C" int crucible_static_call(int value) { return value + 2; }\n',
    # A planted library of PyTorch, under the folder of the cache value TORCH_DIR of a case.
    "torch_impl": 'extern "C" int crucible_torch_call(int value) { return value + 3; }\n',
}
# The units of the planted shared libraries of the build.  vessel calls strnlen of glibc and a function of the planted
# library of PyTorch, and fixture calls strnlen in a library of the folder test, which the rule does not read.
SHARED_UNITS = {
    "vessel": '#include <cstring>\nextern "C" int crucible_torch_call(int);\n'
    "unsigned long vessel_entry(const char* text) { return strnlen(text, 64); }\n"
    "int vessel_torch_entry(int value) { return crucible_torch_call(value); }\n",
    "fixture": "#include <cstring>\nunsigned long fixture_entry(const char* text) { return strnlen(text, 8); }\n",
    # A move with a count that only the run knows, which takes memmove of the C library.
    "taker": "void move_entry(char* to, const char* from, unsigned long size) { __builtin_memmove(to, from, size); }\n",
    # A memmove of the library, first with the visibility of each function and then hidden, as the base defines it.
    "giver": 'extern "C" void* memmove(void* to, const void*, unsigned long) noexcept { return to; }\n',
    "holder": 'extern "C" [[gnu::visibility("hidden")]] void* held_move(void*, const void*, unsigned long) noexcept\n'
    '    __asm__("memmove");\n'
    "void* held_move(void* to, const void*, unsigned long) noexcept { return to; }\n"
    "void hold_entry(char* to, const char* from, unsigned long size) { __builtin_memmove(to, from, size); }\n",
}
# The planted ninja: `-t inputs all` prints the file planted-inputs.txt of the build directory, one path for each line.
INPUTS_NINJA = """
import pathlib, sys
build = pathlib.Path(sys.argv[sys.argv.index("-C") + 1])
listed = build / "planted-inputs.txt"
print(listed.read_text(encoding="utf-8") if listed.is_file() else "", end="")
"""


def planted_rule() -> rule_registry.Rule:
    """Return the rule artifact-symbols of a planted registry."""
    return rule_registry.planted_rules(REGISTRY_ROWS)[RULE]


def errors_of(findings: Iterable[check_report.Finding]) -> list[str]:
    """Return the message of each error."""
    return [item.message for item in findings if item.level == "error"]


def parsed(text: str) -> rule_ledger.Ledger:
    """Read a planted ledger of the rule."""
    return rule_ledger.parse(HEAD + text, "planted.txt", RULE, rule_registry.Policy.COUNT)


def is_refused(text: str) -> bool:
    """Return True when the reader of the ledger refuses a planted ledger, or the rule gives it a row problem."""
    try:
        ledger = parsed(text)
    except rows_grammar.RowsError:
        return True
    return bool(artifact_symbols.row_problems(ledger))


def raised(action: Callable[[], object]) -> str:
    """Return the message of the BuildError that an action raises, or an empty text when it raises none."""
    try:
        action()
    except runner.BuildError as problem:
        return str(problem)
    return ""


def compiled(compiler: str, source: Path, obj: Path) -> None:
    """Compile one planted unit with the flags of the legacy fixtures.

    Raises:
        proc.ToolFailed: If the compile fails
    """
    command = [compiler, "-std=c++17", "-O1", "-ffunction-sections", "-c", str(source), "-o", str(obj)]
    proc.require(proc.run(proc.Command(command, timeout_s=proc.TOOL_S)))


def archived(archive: Path, objects: Iterable[Path]) -> None:
    """Make an archive of the objects again.

    Raises:
        proc.ToolFailed: If ar fails
    """
    archive.unlink(missing_ok=True)
    proc.require(proc.run(proc.Command(["ar", "rcs", str(archive), *map(str, objects)], timeout_s=proc.QUICK_S)))


# ── The functions ──────────────────────────────────────────────────


def class_cases(expect: testing.Expect) -> None:
    """Hold the class and the mark of each kind of symbol (the class of a symbol)."""
    for symbol, wanted in (
        ("_Znwm", "alloc"),
        ("_ZdlPvm", "alloc"),
        ("_ZnwmSt11align_val_t", "alloc"),
        ("__cxa_throw", "abi"),
        ("__gxx_personality_v0", "abi"),
        ("__dynamic_cast", "abi"),
        ("_ZTVN10__cxxabiv120__si_class_type_infoE", "abi"),
        ("_ZSt9terminatev", "std"),
        ("_ZNKSt5ctypeIcE13_M_widen_initEv", "std"),
        ("_ZTISt9bad_alloc", "std"),
        ("_ZTTSt14basic_ifstreamIcSt11char_traitsIcEE", "std"),
        ("_ZNSaIcEC1Ev", "std"),
        ("_ZNSt3_V215system_categoryEv", "std"),
        ("_ZTSSt9bad_alloc", "std"),
        ("_ZN9__gnu_cxx27__verbose_terminate_handlerEv", "gnu"),
        ("__once_proxy", "c"),
        ("_ZN8crucible6detail5entryEv", "other"),
        ("_ZN4stdx1fEv", "other"),
    ):
        expect(f"the class of {symbol} is {wanted}", artifact_symbols.classify(symbol) == wanted)
    expect(
        "the allowlist marks the guard functions and __gxx_personality_v0, and not operator new",
        [
            artifact_symbols.mark_of(name)
            for name in ("__cxa_guard_acquire", "__gxx_personality_v0", "_Znwm", "__cxa_throw")
        ]
        == [artifact_symbols.ALLOW, artifact_symbols.ALLOW, artifact_symbols.RATCHET, artifact_symbols.RATCHET],
    )
    support = frozenset(
        {
            "__udivti3",
            "__popcountdi2",
            "__floatuntidf",
            "__umodti3",
            "__ashlti3",
            "__ashrti3",
            "__lshrti3",
            "__cmpti2",
            "__ucmpti2",
            "__aarch64_cas8_acq",
            "__aarch64_ldadd4_relax",
            "__negti2",
            "_Unwind_Resume",
            "__cpu_indicator_init",
        }
    )
    module = artifact_symbols
    for library, symbol, family, wanted in (
        ("foundation", "memcpy", module.RUNTIME, module.COMPILER_RATCHET),
        ("fixy", "memmove", module.RUNTIME, module.COMPILER_RATCHET),
        ("crucible", "memset", module.RUNTIME, module.COMPILER_RATCHET),
        ("crucible_vigil", "memcmp", module.RUNTIME, module.COMPILER_RATCHET),
        ("foundation", "__udivti3", module.RUNTIME, module.SUPPORT_RATCHET),
        ("crucible_vigil", "__popcountdi2", module.RUNTIME, module.SUPPORT_RATCHET),
        ("crucible", "__floatuntidf", module.RUNTIME, module.SUPPORT_RATCHET),
        ("foundation", "__umodti3", module.RUNTIME, module.SUPPORT_RATCHET),
        ("fixy", "__ashlti3", module.RUNTIME, module.SUPPORT_RATCHET),
        ("fixy", "__ashrti3", module.RUNTIME, module.SUPPORT_RATCHET),
        ("crucible", "__lshrti3", module.RUNTIME, module.SUPPORT_RATCHET),
        ("crucible", "__cmpti2", module.RUNTIME, module.SUPPORT_RATCHET),
        ("crucible_vigil", "__ucmpti2", module.RUNTIME, module.SUPPORT_RATCHET),
        ("fixy", "__aarch64_cas8_acq", module.RUNTIME, module.SUPPORT_RATCHET),
        ("crucible", "__aarch64_ldadd4_relax", module.RUNTIME, module.SUPPORT_RATCHET),
        ("crucible", "__negti2", module.RUNTIME, module.SUPPORT_RATCHET),
        ("crucible", "__umod_planted", module.RUNTIME, module.LIBC_RATCHET),
        ("crucible", "__aarch64_planted", module.RUNTIME, module.LIBC_RATCHET),
        ("crucible", "_Unwind_Resume", module.RUNTIME, module.SUPPORT_RATCHET),
        ("crucible", "__cpu_indicator_init", module.RUNTIME, module.SUPPORT_RATCHET),
        ("foundation", "__stack_chk_fail", module.RUNTIME, module.COMPILER_RATCHET),
        ("crucible", "__tls_get_addr", module.RUNTIME, module.COMPILER_RATCHET),
        ("crucible", "__float_planted", module.RUNTIME, module.LIBC_RATCHET),
        ("crucible", "memchr", module.RUNTIME, module.LIBC_RATCHET),
        ("crucible", "memcpy", module.STATIC, module.STATIC_RATCHET),
        ("foundation", "setenv", module.RUNTIME, module.LIBC_RATCHET),
        ("foundation", "atexit", module.RUNTIME, module.DOOR_RATCHET),
        ("foundation", "getenv", module.RUNTIME, module.LIBC_RATCHET),
        ("foundation", "pthread_create", module.RUNTIME, module.DOOR_RATCHET),
        ("fixy", "pthread_create", module.RUNTIME, module.DOOR_RATCHET),
        ("crucible", "pthread_create", module.RUNTIME, module.DOOR_RATCHET),
        ("fixy", "malloc", module.RUNTIME, module.DOOR_RATCHET),
        ("fixy", "calloc", module.RUNTIME, module.DOOR_RATCHET),
        ("fixy", "dladdr", module.RUNTIME, module.LIBC_RATCHET),
        ("crucible", "__cxa_atexit", module.RUNTIME, module.LIBC_ALLOW),
        ("fixy", "__cxa_atexit", module.RUNTIME, module.LIBC_RATCHET),
        ("crucible_vigil", "__cxa_atexit", module.RUNTIME, module.LIBC_ALLOW),
        ("crucible_vigil", "setenv", module.RUNTIME, module.LIBC_RATCHET),
        ("crucible_vigil", "atexit", module.RUNTIME, module.DOOR_RATCHET),
        ("crucible", "__cxa_guard_acquire", module.LIBSTDCXX, module.ALLOW),
        ("crucible", "_ZSt9terminatev", module.LIBSTDCXX, module.RATCHET),
        ("crucible", "__gxx_personality_v0", module.LIBSTDCXX, module.ALLOW),
        ("foundation", "__gxx_personality_v0", module.LIBSTDCXX, module.RATCHET),
        ("foundation", "__cxa_guard_acquire", module.LIBSTDCXX, module.RATCHET),
        ("crucible_vigil", "__dso_handle", module.CRT, module.CRT_ALLOW),
        ("fixy", "__dso_handle", module.CRT, module.CRT_RATCHET),
        ("crucible", "data_start", module.CRT, module.CRT_RATCHET),
        ("crucible_perf", "bpf_object__open", module.HOST, module.HOST_RATCHET),
        ("crucible", "_ZNSt12__basic_fileIcED1Ev", module.STATIC, module.STATIC_RATCHET),
    ):
        expect(
            f"an import {symbol} of the family {family} in {library} has the mark {wanted}",
            module.mark_for(library, symbol, family, support) == wanted,
        )
    door, routes, other = frozenset({"Fork.cpp.o"}), frozenset({"Intercepted.cpp.o"}), frozenset({"Platform.cpp.o"})
    clock, threads = frozenset({"MonotonicClock.cpp.o"}), frozenset({"RawThread.cpp.o"})
    heap, hooks = frozenset({"Heap.cpp.o"}), frozenset({"ExitHooks.cpp.o"})
    loader = frozenset({"Loader.cpp.o"})
    for library, symbol, members, kind, wanted in (
        ("foundation", "pthread_atfork", door, "x86_64-debug-asan", module.LIBC_ALLOW),
        ("foundation", "abort", frozenset({"Abort.cpp.o"}), "x86_64-release", module.LIBC_RATCHET),
        ("foundation", "malloc", heap, "x86_64-debug-tsan-v3", module.LIBC_ALLOW),
        ("foundation", "malloc", heap, "x86_64-release", module.DOOR_RATCHET),
        ("foundation", "calloc", heap, "x86_64-debug-ubsan-strict-v3", module.DOOR_RATCHET),
        ("foundation", "aligned_alloc", heap, "x86_64-release-v3", module.DOOR_RATCHET),
        ("foundation", "free", heap, "aarch64-debug", module.DOOR_RATCHET),
        ("foundation", "calloc", heap | other, "x86_64-debug-asan", module.DOOR_RATCHET),
        ("foundation", "aligned_alloc", heap, "x86_64-debug-asan", module.LIBC_ALLOW),
        ("foundation", "free", heap | other, "x86_64-debug-asan", module.DOOR_RATCHET),
        ("crucible_vigil", "malloc", frozenset({"Vigil.cpp.o"}), "x86_64-release", module.DOOR_RATCHET),
        ("foundation", "pthread_atfork", door | other, "x86_64-debug-asan", module.DOOR_RATCHET),
        ("foundation", "pthread_atfork", other, "x86_64-release", module.DOOR_RATCHET),
        ("fixy", "pthread_atfork", door, "x86_64-release", module.DOOR_RATCHET),
        ("foundation", "read", routes, "x86_64-debug-tsan", module.LIBC_ALLOW),
        ("foundation", "__errno_location", routes, "aarch64-debug-tsan", module.LIBC_ALLOW),
        ("foundation", "__errno_location", routes, "x86_64-release", module.LIBC_ALLOW),
        ("foundation", "fork", routes, "x86_64-debug-asan", module.LIBC_ALLOW),
        ("foundation", "wait4", routes, "aarch64-debug-tsan", module.LIBC_ALLOW),
        ("foundation", "_exit", routes, "x86_64-debug-tsan", module.LIBC_ALLOW),
        ("foundation", "wait4", routes, "aarch64-debug-asan", module.DOOR_RATCHET),
        ("foundation", "_exit", routes, "x86_64-release", module.DOOR_RATCHET),
        ("foundation", "waitpid", routes, "aarch64-release", module.LIBC_RATCHET),
        ("foundation", "fork", other, "x86_64-release", module.DOOR_RATCHET),
        ("fixy", "fork", routes, "x86_64-release", module.DOOR_RATCHET),
        ("foundation", "write", routes, "x86_64-debug-asan", module.DOOR_RATCHET),
        ("foundation", "read", other, "x86_64-debug-tsan", module.DOOR_RATCHET),
        ("foundation", "read", door, "x86_64-debug-tsan", module.DOOR_RATCHET),
        ("fixy", "clock_gettime", clock, "x86_64-release", module.LIBC_RATCHET),
        ("fixy", "atexit", hooks, "x86_64-debug-asan", module.LIBC_ALLOW),
        ("fixy", "atexit", hooks | frozenset({"Topology.cpp.o"}), "x86_64-release", module.DOOR_RATCHET),
        ("crucible_perf", "atexit", frozenset({"PmuSample.cpp.o"}), "x86_64-debug-asan", module.DOOR_RATCHET),
        ("fixy", "dlopen", loader, "x86_64-debug-asan", module.LIBC_ALLOW),
        ("fixy", "dlerror", loader, "aarch64-release", module.LIBC_ALLOW),
        ("fixy", "dlsym", loader | frozenset({"Topology.cpp.o"}), "x86_64-release", module.DOOR_RATCHET),
        ("crucible", "dlclose", loader, "x86_64-debug-asan", module.DOOR_RATCHET),
        ("fixy", "pthread_create", threads, "x86_64-debug-tsan", module.LIBC_ALLOW),
        ("fixy", "pthread_create", clock, "x86_64-debug-tsan", module.DOOR_RATCHET),
        (
            "crucible_vigil",
            "pthread_create",
            frozenset({"BackgroundThread.cpp.o"}),
            "x86_64-release",
            module.DOOR_RATCHET,
        ),
        ("fixy", "pthread_setname_np", threads, "x86_64-release", module.LIBC_RATCHET),
        ("foundation", "prctl", routes, "x86_64-debug-asan", module.LIBC_ALLOW),
        ("foundation", "prctl", routes, "aarch64-debug-tsan", module.LIBC_ALLOW),
        ("fixy", "prctl", threads, "x86_64-debug-tsan", module.DOOR_RATCHET),
        ("crucible_cipher", "__errno_location", frozenset({"Cipher.cpp.o"}), "x86_64-debug-tsan", module.DOOR_RATCHET),
    ):
        expect(
            f"an import {symbol} of {sorted(members)} in {library} of the kind {kind} has the mark {wanted}",
            module.mark_for(library, symbol, module.RUNTIME, support, members, kind) == wanted,
        )
    expect(
        "each door call has one door, in the library foundation or fixy, and the allowlists of the base hold no door call",
        len(module.DOORS) == len(module.DOOR_CALLS)
        and {call.library for call in module.DOOR_CALLS} == {module.FOUNDATION, module.FIXY}
        and not (module.LIBC_ALLOWLISTS[module.FOUNDATION] | module.LIBC_ALLOWLISTS[module.FIXY]) & set(module.DOORS),
    )
    expect(
        "a message gives the mangled name only when it is not the demangled name",
        module.named("memcpy", "memcpy") == "memcpy"
        and module.named("_ZSt9terminatev", "std::terminate()") == "std::terminate() (_ZSt9terminatev)",
    )
    expect(
        "the names of the linker have no provider",
        module.is_linker_name("_GLOBAL_OFFSET_TABLE_")
        and module.is_linker_name("__start_crucible_probes")
        and not module.is_linker_name("memcpy"),
    )


def provider_cases(expect: testing.Expect) -> None:
    """Hold the providers of the compiler and of a link line, and the owner of each kind of name (the providers)."""
    compiler = runner.plant_compiler()
    expect("ASSAY_TEST_CXX or CRUCIBLE_GCC16_PREFIX names the patched compiler", compiler is not None)
    if compiler is None:
        return
    providers = artifact_symbols.providers_of(compiler, ("-lstdc++exp", "-lm"))
    names = ("memcpy", "atexit", "sqrt", "__udivti3", "_Unwind_Resume", "__dso_handle", "__cxa_guard_acquire")

    def owner(name: str) -> tuple[str, str]:
        """Return the family and the file name of the owner of a name, or empty texts."""
        found = providers.owners.get(name)
        return (found.family, found.label) if found is not None else ("", "")

    owners = {name: owner(name) for name in names}
    expect(
        "the owner of a name is the first provider in the sequence of a link",
        owners
        == {
            "memcpy": (artifact_symbols.RUNTIME, "libc.so.6"),
            "atexit": (artifact_symbols.RUNTIME, "libc_nonshared.a"),
            "sqrt": (artifact_symbols.RUNTIME, "libm.so.6"),
            "__udivti3": (artifact_symbols.RUNTIME, "libgcc_s.so.1"),
            "_Unwind_Resume": (artifact_symbols.RUNTIME, "libgcc_s.so.1"),
            "__dso_handle": (artifact_symbols.CRT, "crtbegin.o"),
            "__cxa_guard_acquire": (artifact_symbols.LIBSTDCXX, owners["__cxa_guard_acquire"][1]),
        },
    )
    expect("the dynamic loader of libc.so.6 owns __tls_get_addr", owner("__tls_get_addr")[1].startswith("ld-linux"))
    expect(
        "the support library holds the helpers and the unwinder, and no function of the C library",
        {"__udivti3", "_Unwind_Resume"} <= providers.support and "memcpy" not in providers.support,
    )
    expect(
        "a sanitizer runtime owns only a name that no other provider defines",
        owner("__asan_report_load8")[0] == artifact_symbols.SANITIZER and owner("malloc")[1] == "libc.so.6",
    )
    expect(
        "a word -l of a link line gives a provider of the family static for an archive, and -lm gives none",
        any(
            item.family == artifact_symbols.STATIC and item.label == "libstdc++exp.a"
            for item in providers.owners.values()
        )
        and not any(
            item.label.startswith("libm.so") and item.family != artifact_symbols.RUNTIME
            for item in providers.owners.values()
        ),
    )
    said = raised(partial(artifact_symbols.runtime_file, compiler, "libc.so"))
    expect("the linker script libc.so is refused", "linker script" in said)
    said = raised(partial(artifact_symbols.runtime_file, compiler, "libno-such-runtime.so.9"))
    expect("a name that the compiler does not find is refused", "names no file" in said)
    said = raised(partial(artifact_symbols.providers_of, compiler, ("-lno_such_planted_library",)))
    expect("a word -l that the compiler does not find is refused", "finds no libno_such_planted_library.so" in said)
    said = raised(partial(artifact_symbols.providers_of, compiler, ("/no/such/planted/libx.so",)))
    expect("a path of a link line that is not a file is refused", "not a file" in said)


def ledger_cases(expect: testing.Expect) -> None:
    """Hold the shapes of the ledger (the ledger): each malformed ledger is refused, and the good one is read."""
    for name, body in (
        ("a row with three cells", "@build/lib.a | ratchet | 1 | _ZSt9terminatev\n"),
        ("a row with an unknown mark", "@build/lib.a | maybe | 1 | _Zx | -\n"),
        ("a row that names no archive of the build directory", "lib.a | ratchet | 1 | _Zx | -\n"),
        ("a symbol row with the count 2", "@build/lib.a | ratchet | 2 | _Zx | -\n"),
        ("a configuration row", f"{ROWS_K}@build/lib.a | ratchet | 1 | _Zx | -\n"),
        ("a row throw with no reason", "@build/lib.a | throw | admit | entry | -\n"),
        ("a row throw with a count", "@build/lib.a | throw | 1 | entry | -\n"),
        ("a symbol row with the value admit", "@build/lib.a | ratchet | admit | _Zx | a reason\n"),
        ("a row of an unknown kind with the value admit", "@build/lib.a | catch | admit | entry | a reason\n"),
        ("a row downcast with the value admit", "@build/lib.a | downcast | admit | __dynamic_cast | a reason\n"),
        ("a count row with the value admit", "@build/lib.a | compiler-ratchet | admit | memcpy | a reason\n"),
        ("a presence row of memcpy with the count 2", "@build/lib.a | compiler-ratchet | 2 | memcpy | -\n"),
        ("a row of the lowering probe with a mark of no count", "@probe/x86-64/bits | libc-ratchet | 1 | strlen | -\n"),
    ):
        expect(f"the ledger refuses {name}", is_refused(body))
    good = (
        "@build/lib.a | allow | 1 | __cxa_guard_acquire | -\n"
        "@build/lib.a | libc-allow | 1 | atexit | -\n@build/lib.a | libc-ratchet | 1 | getenv | -\n"
        "@build/lib.a | compiler-ratchet | 1 | memcpy | the base memory routines replace it\n"
        "@build/lib.a | compiler-ratchet | 3 | __tls_get_addr | -\n"
        "@build/lib.a | support-ratchet | 2 | __udivti3 | -\n"
        "@probe/x86-64/bits | support-ratchet | 1 | __popcountdi2 | a popcount of the base for each level\n"
        "@build/lib.a | helper-throw | 3 | _ZSt20__throw_length_errorPKc | -\n"
        "@build/lib.a | throw | admit | entry | a reason\n@build/lib.a | vtable | admit | Class | a reason\n"
    )
    expect("the ledger reads a good set of rows of each shape", not is_refused(good))


# ── The archives ───────────────────────────────────────────────────


def artifact_cases(expect: testing.Expect) -> None:
    """Plant a throw, a downcast and their look-alikes in archives, and hold the verdict of each (the two properties)."""
    compiler = runner.plant_compiler()
    expect("ASSAY_TEST_CXX or CRUCIBLE_GCC16_PREFIX names the patched compiler", compiler is not None)
    if compiler is None:
        return
    rule = planted_rule()
    with TemporaryDirectory(prefix="artifact-symbols-") as scratch_text:
        scratch = Path(scratch_text)
        for unit, source in FIXTURES.items():
            (scratch / f"{unit}.cpp").write_text(source, encoding="utf-8")
            compiled(compiler, scratch / f"{unit}.cpp", scratch / f"{unit}.o")
            archived(scratch / f"lib{unit}.a", [scratch / f"{unit}.o"])
        artifacts = {f"lib{unit}.a": artifact_symbols.read_artifact(scratch / f"lib{unit}.a") for unit in FIXTURES}
        wanted = {reference.function for artifact in artifacts.values() for reference in artifact.references}
        wanted |= {reference.symbol for artifact in artifacts.values() for reference in artifact.references}
        wanted |= {symbol for artifact in artifacts.values() for _, symbol in artifact.defined}
        ordered = sorted(wanted)
        names = dict(zip(ordered, elf.demangle(ordered), strict=True))
        ledger = parsed(ADMIT_ROWS)
        rows = list(ledger.admits())
        counted: Counter[str] = Counter()

        def found(unit: str, keys: list[rule_ledger.Key] = rows, is_base: bool = True) -> list[check_report.Finding]:
            """Return the findings of the archive of one unit, as an archive of the base or of a different library."""
            archive = f"lib{unit}.a"
            base = frozenset({archive}) if is_base else frozenset()
            return artifact_symbols.class_findings({archive: artifacts[archive]}, names, keys, counted, base)

        def kinds(unit: str) -> list[str]:
            """Return the kind of each finding of the archive of one unit."""
            return sorted(item.kind for item in found(unit))

        expect("a clean archive gives no finding", found("clean") == [])
        throws = found("throws")
        expect(
            "a throw gives a finding at __cxa_throw in its function",
            [item.kind for item in throws] == [artifact_symbols.THROW]
            and "__cxa_throw in throws.o, in throwing_entry(int)." in throws[0].message,
        )
        expect("a catch with no throw is the documented boundary, and it gives no finding", found("catches") == [])
        expect(
            "a downcast and a polymorphic type give findings",
            artifact_symbols.DOWNCAST in kinds("rtti") and artifact_symbols.VTABLE in kinds("rtti"),
        )
        admitted = found("admitted")
        expect(
            "a throw that a row admits has the TEXT of the row as its entity, and a dead local function gives none",
            [item.entity for item in admitted] == ["admitted_throwing_entry"],
        )
        polymorphic = found("polymorphic")
        expect(
            "the typeinfo and the vtable of a class that a row admits have the TEXT of the row as their entity",
            polymorphic != [] and {item.entity for item in polymorphic} == {"Admitted"},
        )
        judged = rule_ledger.compare(rule, ledger, [*admitted, *polymorphic])
        expect("the rows admit the throw and the class", errors_of(judged) == [])
        expect("a reference to a vtable of a different object gives no finding", found("references") == [])
        before = counted["allocation"]
        expect(
            "a throw of std::bad_alloc or std::bad_array_new_length gives no finding, and the run counts it",
            found("allocation") == [] and counted["allocation"] >= before + 2,
        )
        mixed = found("mixed")
        expect(
            "a throw of an int beside a throw of std::bad_alloc gives a finding",
            len(mixed) == 1 and "__cxa_throw in mixed.o, in mixed_entry(int)." in mixed[0].message,
        )
        weak = found("weak_downcast")
        expect(
            "a weak reference to the downcast gives a finding",
            [(item.kind, item.entity) for item in weak] == [(artifact_symbols.DOWNCAST, "__dynamic_cast")],
        )
        helper_symbol = "_ZSt24__throw_out_of_range_fmtPKcz"
        in_base = found("helper")
        expect(
            "a throw helper in an archive of the base is a throw finding in its function",
            [item.kind for item in in_base] == [artifact_symbols.THROW]
            and "std::__throw_out_of_range_fmt(char const*, ...) in helper.o, in helper_entry(" in in_base[0].message,
        )
        expect("a throw helper in a different archive gives no throw finding", found("helper", is_base=False) == [])
        helper_archive = {"libhelper.a": artifacts["libhelper.a"]}
        outside = artifact_symbols.helper_findings(helper_archive, frozenset(), names)
        expect(
            "a throw helper in a different archive is a finding helper-throw with the key of its archive and helper",
            [(item.path, item.kind, item.entity) for item in outside]
            == [("@build/libhelper.a", artifact_symbols.HELPER_THROW, helper_symbol)],
        )
        expect(
            "an archive of the base gives no finding helper-throw",
            artifact_symbols.helper_findings(helper_archive, frozenset({"libhelper.a"}), names) == [],
        )
        expect(
            "the mangled names of the throw helpers and of the throws are recognized",
            artifact_symbols.is_throw_helper(helper_symbol)
            and artifact_symbols.is_throw_helper("_ZSt20__throw_length_errorPKc")
            and not artifact_symbols.is_throw_helper("_ZSt4swapIiEvRT_S1_")
            and not artifact_symbols.is_throw_helper("_ZSt__throw_x")
            and artifact_symbols.is_throw("__cxa_rethrow"),
        )
        (scratch / "libjunk.a").write_text("not an archive\n", encoding="utf-8")
        said = raised(partial(artifact_symbols.read_artifact, scratch / "libjunk.a"))
        expect("an archive that the ELF reader cannot read is refused", "cannot read" in said)
        broken = elf.make_file(
            [elf.Planted(".symtab", bytes(elf.SYMBOL_SIZE), elf.SHT_SYMTAB, link=99, entry_size=elf.SYMBOL_SIZE)]
        )
        (scratch / "libbroken.a").write_bytes(elf.make_archive([("broken.o", broken)]))
        said = raised(partial(artifact_symbols.read_artifact, scratch / "libbroken.a"))
        expect("an archive with a symbol table that the ELF reader cannot read is refused", "cannot read" in said)
        stale = parsed(
            ADMIT_ROWS + "@build/libclean.a | throw | admit | no_such_function | a row that admits nothing\n"
        )
        stale_rows = list(stale.admits())
        judged = rule_ledger.compare(
            rule,
            stale,
            [*found("admitted", stale_rows), *found("polymorphic", stale_rows), *found("clean", stale_rows)],
        )
        expect("a row that admits nothing gives no finding", errors_of(judged) == [])
        other = found("throws", stale_rows)
        expect(
            "a row of one archive does not admit a throw in a different archive",
            errors_of(rule_ledger.compare(rule, stale, other)) != [] and other[0].entity == "throwing_entry(int)",
        )


def hidden_cases(expect: testing.Expect) -> None:
    """Plant the records of the library code in objects, and hold the names that each object hides (the hidden imports).

    The undefined name getenv is hidden only when a live section of a function or a named variable names it.  No
    record of the object then connects to it.
    """
    compiler = runner.plant_compiler()
    expect("ASSAY_TEST_CXX or CRUCIBLE_GCC16_PREFIX names the patched compiler", compiler is not None)
    if compiler is None:
        return
    hidden: dict[str, set[str]] = {}
    with TemporaryDirectory(prefix="artifact-symbols-hidden-") as scratch_text:
        scratch = Path(scratch_text)
        for unit, (symbols, source) in HIDDEN_FIXTURES.items():
            records = "".join(
                f'    ".ascii \\"library-records symbol {unit}.cpp:1:1 {name}\\\\n\\"\\n"\n' for name in symbols
            )
            (scratch / f"{unit}.cpp").write_text(f"{SECTION_HEAD}{records}{SECTION_END}{source}", encoding="utf-8")
            compiled(compiler, scratch / f"{unit}.cpp", scratch / f"{unit}.o")
            (member,) = elf.members(scratch / f"{unit}.o")
            section = sections.of_member(member)
            expect(f"the unit {unit} holds the planted section", section is not None)
            if section is not None:
                relocations = member.relocations(artifact_symbols.UNREAD_SECTIONS)
                hidden[unit] = artifact_symbols.hidden_names(member, relocations, section.symbols())
    is_hidden = {unit: "getenv" in names for unit, names in hidden.items() if unit != "caught"}
    expect(
        "a record explains a call, a dead function and data that the compiler makes hide nothing, and a call with no "
        "record and a data table of the tree hide getenv",
        is_hidden
        == {
            "recorded": False,
            "unrecorded": True,
            "dead": False,
            "reached": False,
            "table": True,
            "anonymous": False,
        },
    )
    caught = hidden.get("caught", {"(no unit)"})
    expect(
        "the type table of a catch connects to its typeinfo, and the records connect to the calls of the catch",
        not caught & {"_ZTISt9exception", "__cxa_begin_catch", "__cxa_end_catch"},
    )


# ── The planted build directory ────────────────────────────────────


class Scratch:
    """A planted build directory with the archives of three libraries, a build kind, a reply and a ledger.

    The planted build directory tells what the directory holds.
    """

    def __init__(self, root: Path, compiler: str, rule: rule_registry.Rule) -> None:
        """Compile the units, and make the archives of the libraries foundation, fixy and crucible."""
        self.root = root
        self.compiler = compiler
        self.rule = rule
        self.build = root / "build"
        self.objects = root / "objects"
        self.build.mkdir(parents=True)
        self.objects.mkdir()
        self.ledger = rule_ledger.ledger_path(RULE, root)
        self.ledger.parent.mkdir(parents=True)
        self.ledger.write_text(START, encoding="utf-8")
        self.extra: dict[str, str | tuple[str, str]] = {}
        self.missing: list[str] = []
        self.links: list[str] = []
        for unit, source in UNITS.items():
            (self.objects / f"{unit}.cpp").write_text(source, encoding="utf-8")
            compiled(compiler, self.objects / f"{unit}.cpp", self.objects / f"{unit}.o")
        for unit, source in LINKED_UNITS.items():
            (self.objects / f"{unit}.cpp").write_text(source, encoding="utf-8")
        self.host = root / "linked" / "libplantedhost.so"
        self.static = root / "linked" / "libplantedstatic.a"
        self.torch = root / "torch" / "libplantedtorch.so"
        self.host.parent.mkdir()
        self.torch.parent.mkdir()
        command = [compiler, "-shared", "-fPIC", str(self.objects / "host_impl.cpp"), "-o", str(self.host)]
        proc.require(proc.run(proc.Command(command, timeout_s=proc.TOOL_S)))
        command = [compiler, "-shared", "-fPIC", str(self.objects / "torch_impl.cpp"), "-o", str(self.torch)]
        proc.require(proc.run(proc.Command(command, timeout_s=proc.TOOL_S)))
        compiled(compiler, self.objects / "static_impl.cpp", self.objects / "static_impl.o")
        archived(self.static, [self.objects / "static_impl.o"])
        self.ninja = testing.planted_program(self.objects, "ninja", INPUTS_NINJA)
        # The shared libraries of the build: the file name of each, with the first folders of its source.
        self.shared: dict[str, str] = {}
        self.units: dict[str, list[str]] = {}
        self.set_kind(KIND)
        self.archive("planted_tree", ["externs"])
        self.archive("foundation", ["base", "threads"])
        self.archive("fixy", ["base"])
        self.archive("crucible", ["glibc", "base"])

    def set_kind(self, kind: str) -> None:
        """Write the build kind of the build directory."""
        (self.build / "build-kind.txt").write_text(f"{kind}\n", encoding="utf-8")

    def archive(self, name: str, units: list[str]) -> None:
        """Make the archive of one library again from its units, and write the reply."""
        archived(self.build / f"lib{name}.a", [self.objects / f"{unit}.o" for unit in units])
        self.units[name] = units
        self.plant()

    def shared_library(self, unit: str, folder: str) -> str:
        """Link one unit of SHARED_UNITS as a shared library of the build, beside the planted library of PyTorch.

        `folder` is the source folder of its target.  Returns the file name of the library.
        """
        name = f"libplanted_{unit}.so"
        (self.objects / f"{unit}_shared.cpp").write_text(SHARED_UNITS[unit], encoding="utf-8")
        command = [
            self.compiler,
            "-shared",
            "-fPIC",
            str(self.objects / f"{unit}_shared.cpp"),
            str(self.torch),
            "-o",
            str(self.build / name),
        ]
        proc.require(proc.run(proc.Command(command, timeout_s=proc.TOOL_S)))
        self.shared[name] = folder
        self.plant()
        return name

    def plant(self) -> None:
        """Write the reply of the file API, and the inputs of the target all for the planted ninja.

        The cache names the compiler and the planted ninja, and the reply has a target for each library.
        """
        cache: dict[str, str | tuple[str, str]] = {
            "CMAKE_BUILD_TYPE": ("STRING", "Debug"),
            "CMAKE_CXX_FLAGS": ("STRING", ""),
            "CMAKE_CXX_COMPILER": ("FILEPATH", self.compiler),
            "CMAKE_GENERATOR": ("INTERNAL", "Ninja"),
            "CMAKE_MAKE_PROGRAM": ("FILEPATH", self.ninja),
            **self.extra,
        }
        targets: list[dict[str, object]] = [
            {
                "name": name,
                "type": runner.STATIC_LIBRARY,
                "artifacts": [{"path": f"lib{name}.a"}],
                "paths": {"source": "."},
            }
            for name in [*self.units, *self.missing]
        ]
        targets += [
            {
                "name": name.removesuffix(".so"),
                "type": "SHARED_LIBRARY",
                "artifacts": [{"path": name}],
                "paths": {"source": folder},
            }
            for name, folder in self.shared.items()
        ]
        listed = "".join(f"{self.build / name}\n" for name in self.shared)
        (self.build / "planted-inputs.txt").write_text(listed, encoding="utf-8")
        fragments = [{"fragment": item, "role": runner.LIBRARY_ROLE} for item in ["libcrucible.a", *self.links]]
        targets.append(
            {
                "name": "planted_program",
                "type": "EXECUTABLE",
                "artifacts": [{"path": "planted_program"}],
                "paths": {"source": "."},
                "link": {"commandFragments": fragments},
            }
        )
        cmake.plant(self.build, cache=cache, targets=targets, source=str(self.root), build=str(self.build))

    def run(self) -> tuple[int, list[check_report.Finding], str]:
        """Run the rule on the build directory, and return the status, the findings and the written text."""
        status, text = quiet(lambda: artifact_symbols.run(self.rule, runner.ElfContext(self.root, self.build), None))
        return status, [item for item in map(check_report.parse_line, text.splitlines()) if item], text

    def run_rule(self) -> tuple[int, str]:
        """Run the rule through the runner of the engine, and return the status and the written text."""
        return quiet(lambda: runner.run_rule(self.rule, runner.ElfContext(self.root, self.build), None))

    def write(self, mode: rule_ledger.WriteMode = rule_ledger.WriteMode.LOWER) -> tuple[int, str]:
        """Write the ledger from the build directory, and return the status and the written text."""
        request = runner.WriteRequest(self.root, self.build, mode)
        return quiet(lambda: artifact_symbols.write(self.rule, request))

    def ledger_text(self) -> str:
        """Return the text of the ledger."""
        return self.ledger.read_text(encoding="utf-8")

    def rows(self) -> rule_ledger.Ledger:
        """Read the ledger."""
        return rule_ledger.read(self.rule, self.root)


def keys_of(ledger: rule_ledger.Ledger) -> dict[str, dict[str, int]]:
    """Return the symbols of each library of the set, with their counts."""
    found: dict[str, dict[str, int]] = {}
    for key, count in ledger.expected().items():
        found.setdefault(key.path, {})[key.entity] = count
    return found


def first_write_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold the first write, an equal build, a new use, a symbol that goes and a new allowlist symbol."""
    status, _ = scratch.write()
    expect("a write refuses the first ratchet symbols without --raise", status == 1 and scratch.ledger_text() == START)
    status, _ = scratch.write(rule_ledger.WriteMode.RAISE)
    written = scratch.rows()
    threads = [entity for entity in keys_of(written).get("@build/libfoundation.a", {}) if "hardware" in entity]
    expect(
        "a write with --raise writes one set with no configuration row, and a ratchet row of the class std",
        status == 0
        and len(threads) == 1
        and artifact_symbols.classify(threads[0]) == "std"
        and "configuration" not in scratch.ledger_text(),
    )
    crucible_rows = {key.entity: key.kind for key in written.expected() if key.path == "@build/libcrucible.a"}
    expect(
        "memcpy of glibc, a call that GCC emits itself, gets a row compiler-ratchet with the count of its one member, "
        "and atexit of libc_nonshared.a, a door call outside its door, gets the mark door-ratchet with no version, "
        "and the row of the person keeps its reason",
        crucible_rows == {"atexit": artifact_symbols.DOOR_RATCHET, "memcpy": artifact_symbols.COMPILER_RATCHET}
        and "@build/libcrucible.a | compiler-ratchet | 1 | memcpy |" in scratch.ledger_text()
        and DOOR_ROW in scratch.ledger_text(),
    )
    expect(
        "a reference to a name that a different library of the root defines gives no row",
        "crucible_symbols_extern" not in scratch.ledger_text() and "libplanted_tree.a" not in scratch.ledger_text(),
    )
    status, found, _ = scratch.run()
    expect(
        "an equal build passes with no finding: a row that keeps symbols gives no warning", status == 0 and found == []
    )
    scratch.archive("foundation", ["base", "threads", "text"])
    status, found, _ = scratch.run()
    expect(
        "a planted std::string use adds ratchet symbols, and the rule fails and names the member",
        status == 1
        and errors_of(found) != []
        and all("text.o" in message for message in errors_of(found))
        and any("A change can only remove" in message for message in errors_of(found)),
    )
    status, text = scratch.write()
    expect("a write refuses the planted symbols", status == 1 and "not written" in text)
    scratch.archive("foundation", ["base", "threads"])
    expect("the build with no plant passes again", scratch.run()[0] == 0)
    scratch.archive("foundation", ["base"])
    status, found, _ = scratch.run()
    expect(
        "a symbol that goes passes, and its row stays",
        status == 0 and errors_of(found) == [] and "hardware_concurrency" in scratch.ledger_text(),
    )
    status, _ = scratch.write()
    expect(
        "a write keeps the row of std::thread, because a different build can give it",
        status == 0 and scratch.run()[0] == 0 and "hardware_concurrency" in scratch.ledger_text(),
    )
    scratch.archive("foundation", ["base", "threads"])
    # Rule R5 gives foundation no allowlist symbol of libstdc++.  The allowlist plant goes to fixy.
    scratch.archive("fixy", ["base", "guard"])
    status, found, _ = scratch.run()
    guard_errors = [message for message in errors_of(found) if "__cxa_guard" in message]
    expect(
        "a new allowlist symbol fails until a write, and the message names the allowlist",
        status == 1 and guard_errors != [] and all("allowlist" in message for message in guard_errors),
    )
    status, text = scratch.write()
    expect(
        "a write refuses the first row of the unwinder of the support library without --raise",
        status == 1 and "support-ratchet _Unwind_Resume" in text,
    )
    status, _ = scratch.write(rule_ledger.WriteMode.RAISE)
    guard_rows = {key.entity: key.kind for key in scratch.rows().expected() if key.path == "@build/libfixy.a"}
    expect(
        "a write with --raise writes the allowlist symbols with the mark allow, and support-ratchet for the unwinder",
        status == 0
        and [guard_rows.get(name) for name in ("__cxa_guard_acquire", "__gxx_personality_v0", "_Unwind_Resume")]
        == [artifact_symbols.ALLOW, artifact_symbols.ALLOW, artifact_symbols.SUPPORT_RATCHET],
    )
    expect("after a write the build with the guard passes", scratch.run()[0] == 0)


def ledger_row_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold a row with an incorrect mark, and a row of a library that the build does not make."""
    good = scratch.ledger_text()
    scratch.ledger.write_text(
        good.replace(
            "libfixy.a | allow | 1 | __cxa_guard_acquire |",
            "libfixy.a | ratchet | 1 | __cxa_guard_acquire |",
        ),
        encoding="utf-8",
    )
    status, found, _ = scratch.run()
    guard_errors = [message for message in errors_of(found) if "__cxa_guard_acquire" in message]
    expect(
        "a row with an incorrect mark admits nothing, and the import with its own mark is an error",
        status == 1
        and guard_errors != []
        and all("allowlist" in message and "findings of allow" in message for message in guard_errors),
    )
    scratch.ledger.write_text(good + "@build/libgone.a | ratchet | 1 | _ZSt9terminatev | -\n", encoding="utf-8")
    status, found, _ = scratch.run()
    written, _ = scratch.write()
    expect(
        "a row of a library that the build does not make passes, and a write keeps it",
        status == 0 and errors_of(found) == [] and written == 0 and "libgone.a" in scratch.ledger_text(),
    )
    scratch.ledger.write_text(good, encoding="utf-8")


def set_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold two build kinds that one set judges, and the write of each."""
    good = scratch.ledger_text()

    def build_of(kind: str, units: list[str]) -> None:
        """Set the kind of the build directory, and make the archives of foundation and fixy again.

        The unit guard goes to fixy, because rule R5 gives foundation no allowlist symbol of libstdc++.
        """
        scratch.set_kind(kind)
        scratch.archive("foundation", [unit for unit in units if unit != "guard"])
        scratch.archive("fixy", ["base", *(unit for unit in units if unit == "guard")])

    build_of(OTHER, ["base", "guard", "text"])
    status, found, _ = scratch.run()
    expect(
        "a different kind is judged against the same set, and fails on a symbol that the set does not hold",
        status == 1 and errors_of(found) != [] and all("text.o" in message for message in errors_of(found)),
    )
    status, _ = scratch.write()
    expect(
        "a write refuses the new ratchet symbols of the different kind, and writes nothing",
        status == 1 and scratch.ledger_text() == good,
    )
    build_of(OTHER, ["base"])
    status, found, _ = scratch.run()
    expect("a different kind with fewer symbols passes", status == 0 and errors_of(found) == [])
    status, _ = scratch.write()
    expect(
        "a write of the different kind keeps each row that only the first kind gives",
        status == 0 and scratch.ledger_text() == good,
    )
    build_of(OTHER, ["base", "threads", "guard", "text"])
    status, _ = scratch.write(rule_ledger.WriteMode.RAISE)
    build_of(KIND, ["base", "threads", "guard"])
    status_kind, found, _ = scratch.run()
    expect(
        "a write with --raise of the different kind adds its rows, and the first kind still passes",
        status == 0 and status_kind == 0 and errors_of(found) == [] and "basic_string" in scratch.ledger_text(),
    )
    scratch.ledger.write_text(good, encoding="utf-8")


def unapplied_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold the builds that do not apply, a build of the UBSan-strict preset, a root with no crucible, and the mode admit."""
    scratch.missing = ["unbuilt"]
    scratch.plant()
    status, _, text = scratch.run()
    expect("a library that the build has not made does not apply", status == runner.SKIPPED and "libunbuilt.a" in text)
    scratch.missing = []
    scratch.extra = {"CRUCIBLE_UBSAN_STRICT": ("BOOL", "ON")}
    scratch.plant()
    status, _, _ = scratch.run()
    expect("a build of the UBSan-strict preset is judged as each other build", status == 0)
    scratch.extra = {}
    saved = dict(scratch.units)
    scratch.units = {name: units for name, units in saved.items() if name != "crucible"}
    scratch.plant()
    status, text = scratch.run_rule()
    expect(
        "a root with no library crucible is an error of the build",
        status == 1 and "no static library crucible" in text,
    )
    scratch.units = saved
    scratch.plant()
    status, text = scratch.write(rule_ledger.WriteMode.ADMIT)
    expect("the mode admit does not apply to the write", status == one_set.USAGE_STATUS and "reason" in text)


def admit_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold the rows throw: a row that admits a throw, a row that admits nothing, and their write."""
    good = scratch.ledger_text()
    scratch.archive("fixy", ["base", "guard", "thrower"])
    scratch.write(rule_ledger.WriteMode.RAISE)
    admitted = "@build/libfixy.a | throw | admit | thrower_entry | a planted throw\n"
    stale = "@build/libfixy.a | throw | admit | no_such_function | a planted row that admits nothing\n"
    scratch.ledger.write_text(scratch.ledger_text() + admitted + stale, encoding="utf-8")
    status, found, _ = scratch.run()
    expect(
        "a row throw admits its throw, and a row throw that admits nothing gives no finding",
        status == 0 and errors_of(found) == [],
    )
    status, _ = scratch.write()
    written = scratch.ledger_text()
    expect(
        "a write keeps a row throw that admits a throw and a row that admits nothing, each with its reason",
        status == 0 and admitted in written and stale in written and scratch.run()[0] == 0,
    )
    scratch.archive("fixy", ["base", "guard"])
    status, found, _ = scratch.run()
    written_status, _ = scratch.write()
    expect(
        "a row throw of a throw that goes passes, and a write keeps it",
        status == 0 and errors_of(found) == [] and written_status == 0 and admitted in scratch.ledger_text(),
    )
    scratch.ledger.write_text(good, encoding="utf-8")


def link_line_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold an import with no provider, an import of a shared library and of an archive of a link line."""
    good = scratch.ledger_text()

    def kinds() -> dict[str, str]:
        """Return the kind of each error of the build by its entity."""
        context = runner.ElfContext(scratch.root, scratch.build)
        return {item.entity: item.kind for item in artifact_symbols.findings(context) if item.level == "error"}

    scratch.archive("crucible", ["glibc", "base", "nowhere"])
    status, _, _ = scratch.run()
    expect(
        "an import that no provider defines is an error of the kind unknown-provider",
        status == 1 and kinds().get("crucible_symbols_nowhere") == artifact_symbols.UNKNOWN_PROVIDER,
    )
    status, _ = scratch.write(rule_ledger.WriteMode.RAISE)
    expect(
        "a write with --raise writes no row for an import with no provider, and the run still fails",
        status == 0 and "crucible_symbols_nowhere" not in scratch.ledger_text() and scratch.run()[0] == 1,
    )
    scratch.archive("crucible", ["glibc", "base", "host_user", "static_user"])
    found = kinds()
    expect(
        "an import of a library that no link line names has no provider",
        [found.get(name) for name in ("crucible_host_call", "crucible_static_call")]
        == [artifact_symbols.UNKNOWN_PROVIDER] * 2,
    )
    scratch.links = [str(scratch.host), str(scratch.static), "-Wl,-rpath,/planted/run"]
    scratch.plant()
    found = kinds()
    expect(
        "the shared library of a link line gives a host-ratchet import, and its archive a static-ratchet import",
        found.get("crucible_host_call") == artifact_symbols.HOST_RATCHET
        and found.get("crucible_static_call") == artifact_symbols.STATIC_RATCHET,
    )
    status, text = scratch.write()
    expect("a write refuses a new host or static import without --raise", status == 1 and "not written" in text)
    status, _ = scratch.write(rule_ledger.WriteMode.RAISE)
    expect(
        "after a write with --raise the build with the link line passes",
        status == 0 and "| host-ratchet | 1 | crucible_host_call |" in scratch.ledger_text() and scratch.run()[0] == 0,
    )
    scratch.links = []
    scratch.ledger.write_text(good, encoding="utf-8")
    scratch.archive("crucible", ["glibc", "base"])


def door_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold a door call outside its door: with no row, in a write with --raise, and with a row that has no reason."""
    good = scratch.ledger_text()
    scratch.ledger.write_text(good.replace(DOOR_ROW, ""), encoding="utf-8")
    stripped = scratch.ledger_text()
    status, found, _ = scratch.run()
    expect(
        "a door call outside its door with no row is an error that names the member of the door",
        status == 1 and any("ExitHooks.cpp.o of libfixy.a" in message for message in errors_of(found)),
    )
    status, text = scratch.write(rule_ledger.WriteMode.RAISE)
    expect(
        "a write refuses a door call outside its door with no row, also with --raise",
        status == 1 and "only a person writes" in text and scratch.ledger_text() == stripped,
    )
    no_reason = DOOR_ROW.split(" | atexit | ")[0] + " | atexit | -\n"
    scratch.ledger.write_text(good.replace(DOOR_ROW, no_reason), encoding="utf-8")
    status, found, _ = scratch.run()
    expect(
        "a row door-ratchet with no reason is an error of the ledger",
        status == 1
        and any(f"{artifact_symbols.DOOR_RATCHET} | 1 | IMPORT | REASON" in message for message in errors_of(found)),
    )
    scratch.ledger.write_text(good, encoding="utf-8")


def emitted_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold the calls that GCC emits itself and the helpers of the support library: each gets a row of its count.

    A new member that imports memcpy in an archive that already imports it raises nothing, a first import of memcpy
    in an archive with no row fails, a second member of a helper of the support library fails, and a different new
    import of the C library still fails.
    """
    good = scratch.ledger_text()
    emitted = ("__udivti3", "__floatuntidf", "memcmp")
    scratch.archive("crucible", ["glibc", "base", "emitted"])
    imported = artifact_symbols.read_artifact(scratch.build / "libcrucible.a").undefined
    expect(
        "the planted unit imports the two helpers of the support library and memcmp, so the next cases see them",
        all(name in imported for name in emitted),
    )
    context = runner.ElfContext(scratch.root, scratch.build)
    kinds = {item.entity: item.kind for item in artifact_symbols.findings(context) if item.level == "error"}
    expect(
        "a planted helper of libgcc and a planted call of the compiler with no row are errors of their count marks",
        scratch.run()[0] == 1
        and [kinds.get(name) for name in emitted]
        == [artifact_symbols.SUPPORT_RATCHET, artifact_symbols.SUPPORT_RATCHET, artifact_symbols.COMPILER_RATCHET],
    )
    status, text = scratch.write()
    expect("a write refuses a new row of a count mark without --raise", status == 1 and "not written" in text)
    status, _ = scratch.write(rule_ledger.WriteMode.RAISE)
    expect(
        "a write with --raise gives each helper and memcmp a row of the count of its one member, and the build passes",
        status == 0
        and "@build/libcrucible.a | support-ratchet | 1 | __udivti3 |" in scratch.ledger_text()
        and "@build/libcrucible.a | compiler-ratchet | 1 | memcmp |" in scratch.ledger_text()
        and scratch.run()[0] == 0,
    )
    held = scratch.ledger_text()
    scratch.archive("crucible", ["glibc", "base", "emitted", "copy_twin"])
    status, found, _ = scratch.run()
    expect(
        "a new member that imports memcpy in an archive that already imports it raises nothing: the row holds the "
        "presence of the import",
        status == 0 and errors_of(found) == [],
    )
    scratch.archive("fixy", ["base", "guard", "copy_twin"])
    status, found, _ = scratch.run()
    first_errors = [message for message in errors_of(found) if "libfixy.a" in message and "memcpy" in message]
    expect(
        "a first import of memcpy in an archive with no row is refused",
        status == 1 and first_errors != [] and errors_of(found) == first_errors,
    )
    scratch.archive("fixy", ["base", "guard"])
    scratch.archive("crucible", ["glibc", "base", "emitted", "divide_twin"])
    status, found, _ = scratch.run()
    twin_errors = [message for message in errors_of(found) if "divide_twin" in message]
    expect(
        "a second member that imports __udivti3 of the support library raises its count above the row, and the rule "
        "fails and names it",
        status == 1 and twin_errors != [] and all("__udivti3" in message for message in twin_errors),
    )
    status, text = scratch.write()
    expect(
        "a write refuses the risen count of __udivti3 without --raise",
        status == 1 and "has 2 of support-ratchet __udivti3, and the ledger holds 1" in text,
    )
    scratch.ledger.write_text(held, encoding="utf-8")
    scratch.archive("crucible", ["glibc", "base", "emitted", "strings"])
    status, found, _ = scratch.run()
    strlen_errors = [message for message in errors_of(found) if "strlen" in message]
    expect(
        "a new import of the C library that the list does not hold still fails: strlen in crucible",
        status == 1 and strlen_errors != [] and errors_of(found) == strlen_errors,
    )
    status, text = scratch.write()
    expect("a write refuses strlen without --raise", status == 1 and "not written" in text)
    scratch.ledger.write_text(good, encoding="utf-8")
    scratch.archive("crucible", ["glibc", "base"])


def shared_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold the imports of the shared libraries of the build: a planted import of the vessel gets a row.

    The import of a planted library of PyTorch gets no row with the cache value TORCH_DIR, and a library of the
    folder test is not read.
    """
    good = scratch.ledger_text()
    vessel = scratch.shared_library("vessel", "vessel/torch")
    scratch.links = [str(scratch.torch)]
    scratch.plant()
    context = runner.ElfContext(scratch.root, scratch.build)
    kinds = {
        item.entity: item.kind
        for item in artifact_symbols.findings(context)
        if item.level == "error" and item.path == f"@build/{vessel}"
    }
    expect(
        f"a planted vessel library gives a row libc-ratchet to strnlen, a host-ratchet to the planted library of "
        f"PyTorch with no TORCH_DIR, and no finding to a weak name of a start file: {kinds}",
        kinds.get("strnlen") == artifact_symbols.LIBC_RATCHET
        and kinds.get("crucible_torch_call") == artifact_symbols.HOST_RATCHET
        and "__gmon_start__" not in kinds,
    )
    scratch.extra = {"TORCH_DIR": ("PATH", str(scratch.torch.parent))}
    scratch.plant()
    context = runner.ElfContext(scratch.root, scratch.build)
    kinds = {item.entity: item.kind for item in artifact_symbols.findings(context) if item.level == "error"}
    expect(
        "with TORCH_DIR, the import of the planted library of PyTorch gets no row, and strnlen still fails",
        kinds.get("strnlen") == artifact_symbols.LIBC_RATCHET and "crucible_torch_call" not in kinds,
    )
    status, text = scratch.write()
    expect(
        "a write refuses the new libc-ratchet import of the vessel without --raise",
        status == 1 and "not written" in text,
    )
    status, _ = scratch.write(rule_ledger.WriteMode.RAISE)
    expect(
        "a write with --raise gives strnlen of the vessel library a row, and the build passes",
        status == 0
        and f"@build/{vessel} | libc-ratchet | 1 | strnlen |" in scratch.ledger_text()
        and scratch.run()[0] == 0,
    )
    fixture = scratch.shared_library("fixture", "test/fixtures")
    expect(
        "a shared library of the folder test is not read, so its strnlen gives no finding",
        scratch.run()[0] == 0 and f"@build/{fixture}" not in scratch.run()[2],
    )
    scratch.shared = {}
    scratch.links = []
    scratch.extra = {}
    scratch.plant()
    scratch.ledger.write_text(good, encoding="utf-8")


def memory_cases(expect: testing.Expect, scratch: Scratch) -> None:
    """Hold the memory functions of each linked artifact: the ones that it takes and the ones that it gives.

    An artifact of the folder test counts too, and one of the folder utils does not.
    """

    def found_of(unit: str, folder: str) -> list[tuple[str, str]]:
        """Return the kind and the entity of each memory finding of one planted library."""
        name = scratch.shared_library(unit, folder)
        context = runner.ElfContext(scratch.root, scratch.build)
        found = [
            (item.kind, item.entity)
            for item in artifact_symbols.linked_findings(context)[2]
            if item.path == f"@build/{name}"
        ]
        scratch.shared = {}
        scratch.plant()
        return found

    scratch.links = [str(scratch.torch)]
    taken = [(artifact_symbols.MEMORY_IMPORT, "memmove")]
    expect(
        "a library of the folder test that takes memmove from the C library gives a memory-import",
        found_of("taker", "test/fixtures") == taken,
    )
    expect("a library of the folder bench gives it too", found_of("taker", "bench") == taken)
    expect("a tool of utils that takes memmove gives no finding", found_of("taker", "utils/tools") == [])
    expect(
        "a library that exports memmove gives a memory-export",
        found_of("giver", "vessel/torch") == [(artifact_symbols.MEMORY_EXPORT, "memmove")],
    )
    expect("a library with a hidden memmove of its own gives no finding", found_of("holder", "vessel/torch") == [])
    scratch.shared_library("taker", "test/fixtures")
    status, _, text = scratch.run()
    expect(
        "the rule fails on a memory-import, and no row can admit it",
        status == 1
        and "takes memmove from another file" in text
        and "with 1 memory functions outside of the base" in text,
    )
    scratch.shared = {}
    scratch.links = []
    scratch.plant()


def build_cases(expect: testing.Expect) -> None:
    """Run each case of the planted build directory, in sequence."""
    compiler = runner.plant_compiler()
    if compiler is None:
        expect("ASSAY_TEST_CXX or CRUCIBLE_GCC16_PREFIX names the patched compiler", False)
        return
    with TemporaryDirectory(prefix="artifact-symbols-build-") as scratch_text:
        scratch = Scratch(Path(scratch_text) / "tree", compiler, planted_rule())
        first_write_cases(expect, scratch)
        ledger_row_cases(expect, scratch)
        set_cases(expect, scratch)
        unapplied_cases(expect, scratch)
        admit_cases(expect, scratch)
        link_line_cases(expect, scratch)
        door_cases(expect, scratch)
        emitted_cases(expect, scratch)
        shared_cases(expect, scratch)
        memory_cases(expect, scratch)


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (class_cases, provider_cases, ledger_cases, artifact_cases, hidden_cases, build_cases),
    )
