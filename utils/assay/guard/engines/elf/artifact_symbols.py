"""artifact-symbols — a library of the tree throws nothing, has no polymorphic type, and gets no new import.

Two properties
    Each C++ unit compiles with -fno-exceptions and -fno-rtti, other than a
    unit that includes the headers of PyTorch (section V of misc/GUIDE.md).
    A flag reads only the units of the tree, so the artifact is the
    guarantee of the two properties.  The rule
    reads each static library of the root CMakeLists.txt
    (assay.guard.engines.elf.runner, the build), and it refuses:
      throw     a reference to __cxa_throw, to __cxa_rethrow or to a throw
                helper of libstdc++ (the throw helpers) in a live function.
                An error path is std::expected or an abort
      downcast  a reference to __dynamic_cast or __cxa_bad_cast
      vtable    a typeinfo or a vtable that the archive holds: a polymorphic
                type
    A flag reads only the units of the tree.  The rule also finds a throw or
    a downcast that a library header gives in an instance of a template of
    the tree.  An undefined reference is a strong or a weak undefined symbol
    (assay.readers.elf, the symbols).  A weak reference then counts too.

A catch is not a violation
    A catch of a throw of a library, with an abort or a fallback, is the
    documented boundary.  It gives references to __cxa_begin_catch and
    __cxa_end_catch, and the rule does not read those two symbols.

Where a throw stands
    Each relocation names the section that holds it.  The tree compiles with
    -ffunction-sections, and that section names the function of the throw.
    A local function is dead when no code or data section of its object
    references it.  No different object can name a local symbol, and
    --gc-sections removes the function from each link.  A throw in a dead
    function does not count.  A reference to a throw that no relocation
    gives to a function has the kind hidden-throw.

Throws of the allocator
    In C++26, each allocate of libstdc++ holds an inline
    `throw std::bad_alloc()` or `throw std::bad_array_new_length()`.  This is
    the failure of an allocation in the library, which ends the process, as
    section II tells for an exhausted memory.  The type of a throw is the
    last typeinfo that its section references before the call.  A throw
    loads it as the second argument of __cxa_throw.  The rule admits a throw
    of one of the two types.  A rethrow has no type.

Throw helpers
    A member function of a library class can throw through a function of
    libstdc++ in the scope std.  Examples are std::string_view::substr,
    which calls std::__throw_out_of_range_fmt, and std::vector::push_back,
    which calls std::__throw_length_error.  The helper calls __cxa_throw in
    libstdc++.so, and the archive references only the helper.  A throw
    helper is each function of the scope std with a name that starts with
    __throw_ (is_throw_helper).  The rule admits std::__throw_bad_alloc and
    std::__throw_bad_array_new_length, the helpers of the two types above.

    In an archive of the base libraries foundation and fixy
    (BASE_LIBRARIES), each other helper is a throw finding.  Only a row
    throw with its reason admits it.  In each other archive, each live
    reference to such a helper is a finding of the kind helper-throw.  Its
    key is the archive and the mangled name of the helper.  The ledger holds
    the largest count of the references of each key in the builds, and the
    count can only fall.  The migration to the types of the base removes the
    containers and the views of the standard library.

Imports
    Rule R5 of misc/01_10_2026_quarantine.md says that the objects of
    libcrucible.a use only the libstdc++ symbols and the C runtime symbols
    of a short allowlist.  The same rule applies to each binary other
    than the vessel library.  Until the link guard of the S4 gate, the
    ledger holds the imports of each static library of the root.  A library
    then gets no new import.  An import of a library is a name that an
    object of its archive references.  No archive of the root holds that
    name with a section.  The rule finds the owner of each import (the
    providers), and the family of the owner gives the mark of its row (the
    marks).

Providers
    A provider is a file that can give an import.  The first provider of
    this sequence that gives the name is its owner:
      libstdc++  the libstdc++.so of the compiler
      runtime    the files of RUNTIME_FILES in the sequence of a link, and the
                 dynamic loader after libc_nonshared.a.  The loader is the
                 interpreter of libc.so.6
      static     each archive of a link line of the build
                 (assay.guard.engines.elf.runner, the build)
      crt        the start files and the end files of CRT_FILES
      host       each shared library of a link line of the build, such as
                 libbpf.so
      sanitizer  the runtimes of SANITIZER_FILES
    A sanitizer runtime gives many functions of the C library.  It owns a
    name only when no other provider gives the name.  The call
    "COMPILER -print-file-name=FILE" names each file of the compiler.  The
    same call finds the file of a word -lNAME of a link line: libNAME.so,
    else libNAME.a.  A word -l of a library of the runtime (RUNTIME_WORDS)
    adds no provider.  A shared library gives its dynamic symbols, and an
    archive gives the global symbols of its members.

    A name of the linker (LINKER_NAMES, LINKER_PREFIXES), such as
    _GLOBAL_OFFSET_TABLE_, has no owner and no row.  An import that no
    provider gives is an error of the kind unknown-provider, and no row
    admits it.

Names
    The entity of an import is the name of its symbol, with no version.  The
    version of a name of a shared library changes with the C library of the
    host, and not with the code: memcpy has the version GLIBC_2.14 on x86_64
    and GLIBC_2.17 on aarch64.  A version of the dynamic symbols of a shared
    library that nm prints after "@" and not after "@@" is hidden, and a link
    cannot use it.  A name with only such versions is not a name of that
    library.

Marks
    The kind of the finding of an import is its mark:
      `allow`, `ratchet`            libstdc++.  `allow` marks a symbol of
                                    the allowlist of plan section 13.4
                                    (ALLOWLIST) in a library other than
                                    foundation.  Rule R5 gives foundation no
                                    symbol of libstdc++, and each such
                                    import of foundation has the mark
                                    `ratchet`
      `libc-allow`, `libc-ratchet`  runtime.  `libc-allow` marks a symbol of
                                    the allowlist of its library (the
                                    allowlists), and a door call from the
                                    member of its door (the doors)
      `door-ratchet`                runtime: a door call from a member that
                                    is not its door, in each library (the
                                    doors)
      `static-ratchet`              static
      `crt-allow`, `crt-ratchet`    crt.  `crt-allow` marks __dso_handle in
                                    a library with __cxa_atexit in its
                                    allowlist
      `host-ratchet`                host
      `compiler-ratchet`            runtime: a call of the calls of the
                                    compiler (COMPILER_CALLS)
      `support-ratchet`             runtime: a function of the support
                                    library of GCC (SUPPORT_ARCHIVES)
    A static object with a destructor gives __dso_handle to __cxa_atexit.
    An import of a sanitizer runtime gives no row, because only a build with
    that sanitizer has it (NO_ROW).

Allowlists
    The C runtime allowlist of a library (LIBC_ALLOWLISTS) holds __cxa_atexit
    for crucible and each other library of the root, which plan section 13.4
    admits.  The base has no allowlist symbol.  A call of the compiler and a
    function of the support library have marks of their own, and a door call
    has its door.  At the S4 gate, libfixy.a holds no `libc-ratchet` row.

Calls of the compiler
    GCC emits some calls itself (COMPILER_CALLS): memcpy, memmove, memset
    and memcmp of the C library for a copy, a move, a fill and a compare of
    memory, __stack_chk_fail for the stack canary, and __tls_get_addr of
    the dynamic loader for a read of a thread-local cell in the dynamic TLS
    model.  GCC also calls the functions of its support library
    (SUPPORT_ARCHIVES): the counts of bits at a level with no instruction
    for them, such as __popcountdi2 at x86-64 and x86-64-v2, the integer
    arithmetic and the shifts of 128 bits, the float conversions, the
    outline atomics of aarch64, such as __aarch64_cas8_acq at a level with
    no LSE instruction, and the unwinder, such as _Unwind_Resume.  Each such
    import has a row of a count mark (COUNT_MARKS), and the count can only
    fall.  For __tls_get_addr and each function of the support library, the
    count is the count of the members of the archive that import it, because
    each new member is a new dependency.  GCC gives nearly each unit a copy,
    a fill or a stack canary, so for the calls of PRESENCE_CALLS (memcpy,
    memmove, memset, memcmp and __stack_chk_fail) the count is the presence
    of the import in the archive: 1 or 0 (is_member_count()).  A new member
    that imports memcpy in an archive that already imports it raises
    nothing, and a first import of memcpy in an archive with no row is
    refused.  Such a row falls to 0 when the base defines its own copy, fill
    and compare symbols.  The flags of a build decide such a
    call, not the source, so a row can hold in the builds of some levels
    only.  The set holds the largest count of each key over the builds.  The
    import comes from the runtime (the providers).

Lowering probe
    The builds of the gate compile at x86-64-v3 and at the level of the
    host, so no build of the gate shows a call that a door takes only at
    another level, such as __popcountdi2 at x86-64 or an outline atomic of
    aarch64.  The test lowering_probe compiles the probes of test/lowering
    at x86-64, x86-64-v2, x86-64-v3 and x86-64-v4 and for aarch64, and it
    refuses each call that no row of the path @probe/TARGET/UNIT holds
    (test/lowering/check_lowering.py).  Such a row has a count mark and the
    count 1.  The driver writes those rows, and the reduce keeps each of
    them (kept_rows()).
    The rule c-library-call of the quarantine plugin judges a call of one of
    the four functions of the C library that the source spells.

Shared libraries
    The rule also reads each shared library and module of the target all
    whose source is outside UNREAD_FOLDERS (shared_artifacts()): the level
    library, and in a vessel build the vessel library, the dispatch library
    and the module of the replay.  The fixtures of the tests and the tools
    of utils ship in no product.  An import of such a library is an
    undefined name of its dynamic symbols that no shared library of the
    build defines.  A static library of the root that defines the name
    changes nothing, because the loader reads no archive: a library that
    does not link foundation_memory takes memcpy from the C library.  The
    libraries of PyTorch under the
    folder of TORCH_DIR and the libpython of the interpreter of
    CRUCIBLE_PYTHON3 have the family boundary, and their imports get no row:
    the vessel speaks the API of PyTorch and of CPython.  Each other import
    gets the mark of its family with the count 1 (shared_mark()).  A door
    call has the mark libc-ratchet there, because the archives of the base
    judge each door.  A weak import that no provider gives, such as
    __gmon_start__ of a start file, gives no finding, because the loader
    leaves it null.  The row path of such a library is its file name, such
    as @build/libcrucible_level.so.  Only the vessel build makes the vessel
    library, the dispatch library and the module, and the reduce of the
    landing gate reads no vessel build, so the reduce keeps their rows
    (kept_rows()).

Programs
    Under _FORTIFY_SOURCE, a call of std::memcpy into an object of a known
    size reaches __memcpy_chk of the C library.  The hidden symbols of
    foundation_memory do not hold that name, so the body of the C library
    runs in place of the base form.  The rule reads the dynamic symbols of
    each program of the target all, the tests and the benches too, and it
    refuses each checked form of a memory or text function (CHECKED_MEMORY).
    Such a finding has the kind checked-memory, and no row admits it.

Memory functions
    Each program and each shared library of the base holds memcpy, memmove,
    memset and memcmp of foundation_memory as hidden symbols
    (MEMORY_FUNCTIONS).  The C library has functions of these names, so a
    link without that archive gives no error, and the bodies of the C library
    run.  A typed entry that calls a builtin of GCC relies on the symbols of
    the base (foundation/core/MemoryForms.h).  So the rule reads the dynamic
    symbols of each program, shared library and module of the target all, the
    tests and the benches too, and it refuses two things:
      memory-import  the artifact takes one of the names from another file
      memory-export  the artifact gives one of the names to the process.  A
                     library of the process that loads it, such as PyTorch,
                     could then run the function of the base
    No row admits one of the two.  The rule does not read a target of utils,
    which the compiler loads and which holds no code of the base.  It also
    leaves out the library that calls the C library as the reference of
    bench_memory (REFERENCE_LIBRARIES).  The rule reads no other import of a
    program.

Doors
    Decision D12 of the plan keeps some calls of the C library in the base,
    because the C library owns their state.  Each such call has one door: a
    member of the archive of foundation or of fixy (DOOR_CALLS).  The rule
    gives an import of a door call the mark `libc-allow` only when its
    library is the library of the door, and each member that imports it is
    the member of the door.  Each other import of a door call, in each
    library, has the mark `door-ratchet`.  An example is the inline clock
    read of fixy/os/Time.h in an object of crucible.  A read or a write of
    the door src/foundation/os/Intercepted.cpp is a door call only in a
    build kind with the word tsan, because only a build with
    ThreadSanitizer compiles the routes (rule R18).  Its wait4 and _exit
    are door calls only there too.  Its mmap and munmap, which a build with
    ThreadSanitizer or AddressSanitizer compiles, and its fork and
    __errno_location are door calls in each build.  The plan names
    each door call in decision D12.  The change that adds a door adds its
    calls to DOOR_CALLS and to D12.

Hidden imports
    The quarantine plugin writes the records of the library code into the
    section of each object (utils/tools/quarantine/body.cpp, the
    records).  A record call, reference or symbol names a symbol that the
    code of the tree can import.  It also gives the line of its source
    (assay.readers.sections, the symbols of the library code).  The rule
    explains each import of a member of an archive with these records.  The
    records of a member connect it to these names:
      * each symbol of a record of the member
      * each name of a relocation of the type table of an exception
        (EXCEPTION_TABLES): the typeinfo of a catch clause
      * each name of a relocation of a connected section.  A connected name
        that the member holds with a section connects that section.  An
        example is a library function that the unit compiles out of line,
        or a vtable.
    A live section of a member can name an import with a mark.  The import
    has the kind hidden-import when no record of the member connects to it,
    and no row admits it.  A local function that no different section names
    is dead, as where a throw stands tells.  A section with no named symbol
    holds data that the compiler makes, such as a string constant.  The type
    data of a check of UBSan is such data too, and it holds a typeinfo.  The
    references of the two do not count.  The unwind tables and the debug
    sections are no live section.
    The compiler adds some calls and names itself (COMPILER_MADE), such as
    the personality of the unwinder in .eh_frame.  These names and the
    functions of the support library of GCC take no record.  The rule cannot
    give a hidden import a line of the source.  A reference of a data table
    of the tree has no record.  Then the code must name the symbol, or the
    table must go.
    The hidden imports apply to an archive with a section in a member.  A
    member with no section in such an archive is an error.  An archive with
    no section, such as the archive of a plant that compiles with no plugin,
    gets no judgement of its hidden imports.

Class of a symbol
    The messages give the class of a symbol: the first class of this list
    that its mangled name gives (assay.readers.elf, the mangled scope).
      alloc  the global operator new or delete
      abi    a name that starts with __cxa_ or __gxx_, __dynamic_cast, or a
             name in the scope __cxxabiv1
      std    a name in the scope std
      gnu    a name in the scope __gnu_cxx
      c      a name with no mangling, such as __once_proxy
      other  each other mangled name

Ledger
    utils/ledgers/artifact-symbols.txt has the policy count, in format 1 of
    assay.core.ledger.  It holds one set of rows, and the set judges each
    build (assay.guard.engines.elf.one_set, the set):
        @build/LIBRARY | MARK | 1 | IMPORT | -
        @build/LIBRARY | door-ratchet | 1 | IMPORT | REASON
        @build/LIBRARY | compiler-ratchet|support-ratchet | COUNT | IMPORT | REASON
        @build/ARCHIVE | helper-throw | COUNT | HELPER | -
        @build/ARCHIVE | throw | admit | TEXT | REASON
        @build/ARCHIVE | vtable | admit | TEXT | REASON
    MARK is one of MARKS (the marks), and IMPORT is the name of the names.  A
    row door-ratchet has a reason: the code that makes the call outside its
    door, and the slice of the plan that moves the call.  A row of a count
    mark gives the count of the members of the library that import the name,
    or the count 1 for a call of PRESENCE_CALLS (the calls of the compiler),
    and its reason names the family of the name
    and the routine of the base that replaces it.  A person writes that
    reason with `guard write --rule artifact-symbols --row NAME --kind MARK
    --reason TEXT`, after the write of the row.  A row helper-throw
    gives the references of an archive that is not of the base to a throw
    helper (the throw helpers).  The imports change with the
    build, because the inlining, the sanitizers and the macro
    _GLIBCXX_ASSERTIONS change the references.  The set holds the imports of
    each build, and each build is judged against the full set.  LIBRARY and
    ARCHIVE are the file name of the archive.

    A row throw admits a throw in a function of its archive when the
    demangled name of the function holds TEXT.  It also admits the throw
    when the name of the object of the function holds TEXT.  A row vtable
    admits the typeinfo and the vtable of a class when its name
    holds TEXT.  The entity of each such finding is then TEXT.  The inlining
    moves a throw from one function to a different function between a Debug
    build, a Release build and a build with a sanitizer.  TEXT names the
    site in a way that each build shares.  An object name, such as
    Topology.cpp.o, names a site in each build.  A finding that no
    row admits has its full name as its entity.  The rule
    refuses a row of a different kind, and no row can admit a downcast.

Verdict
    assay.core.ledger judges the findings.  A ledger fails only when a count
    is more than its row (the policies of assay.core.ledger).  A finding with
    no row is an error.  A row of an import that goes gives no finding, and a
    row throw or vtable that admits nothing gives no finding too.  A hidden
    import and an import with no provider are errors that no row admits.
    A row gives no output.

    These archives are errors, because the rule read nothing there:
      * An archive that the ELF reader cannot read
      * An archive with no symbol
      * An archive of IMPORTING_LIBRARIES with no undefined reference.

Write
    `guard write --rule artifact-symbols --build-dir DIR` writes the import
    rows and the counts of helper-throw of the build into the set.  A write
    from one build keeps each row (assay.guard.engines.elf.one_set, the
    write).  It gives a row to a new import with the mark `allow`,
    `libc-allow` or `crt-allow`, and it refuses a new import with a ratchet
    mark (RATCHET_MARKS).  It also refuses a count of a count mark or of
    helper-throw above its row.  --raise also writes
    such an import or count.  Use it only for one of RAISE_REASONS, and give
    the reason in the commit.  The write adds no row door-ratchet, throw or
    vtable, also with --raise: a person writes it with its reason.  The reduce of the landing gate
    removes the row of an import or a count that no build of the gate gives,
    and it keeps each row throw and vtable (one_set, the reduce).

Not applicable
    The rule does not apply (exit 77) to these builds:
      * A build with no build-kind.txt
      * A build that has not made each library, or each shared library of
        the target all
      * A build of a generator other than Ninja, whose target all the rule
        cannot read.

Complexity: linear in the symbols and the relocations of the libraries and of the providers, with one run of c++filt.
"""

import functools
from collections import Counter
from collections.abc import Callable, Iterable, Mapping, Sequence
from dataclasses import dataclass, field
from pathlib import Path

from assay.core import ledger as rule_ledger
from assay.core import proc
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.guard.engines.elf import one_set, runner
from assay.readers import census as build_census
from assay.readers import elf
from assay.readers import sections as plugin_sections

RULE = "artifact-symbols"
LIBRARY_PREFIX = "@build/"
# The path of a row of the lowering probe of test/lowering/check_lowering.py: @probe/TARGET/UNIT (the lowering probe).
PROBE_PREFIX = "@probe/"
# The libraries that the root must make.  Without them, the rule cannot read the correct set of archives.
REQUIRED_LIBRARIES = ("foundation", "crucible")
# The libraries that reference the runtime in each build.  An archive of one of them with no undefined reference is an
# archive that the rule did not read (the verdict).
IMPORTING_LIBRARIES = ("foundation", "fixy", "crucible")
# The families of the providers, in the sequence of the providers.
LIBSTDCXX = "libstdc++"
RUNTIME = "runtime"
STATIC = "static"
CRT = "crt"
HOST = "host"
SANITIZER = "sanitizer"
# The family of a library of the host program of the vessel: a shared library of PyTorch under the folder of the cache
# value TORCH_ENTRY, and the libpython of the interpreter of the cache value PYTHON_ENTRY (the shared libraries).
BOUNDARY = "boundary"
TORCH_ENTRY = "TORCH_DIR"
PYTHON_ENTRY = "CRUCIBLE_PYTHON3"
# The target types of a shared library and of a module of the code model, and the first folders of the source of
# such a library that the rule does not read: the fixtures of the tests and the tools of utils, which ship in no
# product (the shared libraries).
SHARED_TYPES = frozenset({"SHARED_LIBRARY", runner.MODULE_LIBRARY})
UNREAD_FOLDERS = frozenset({"test", "bench", "utils"})
# The checked forms of the memory and text functions of the C library, which no program imports (the programs).
CHECKED_MEMORY = frozenset(
    f"__{name}_chk"
    for name in (
        *("memcpy", "mempcpy", "memmove", "memset", "explicit_bzero"),
        *("wmemcpy", "wmempcpy", "wmemmove", "wmemset"),
        *("strcpy", "strncpy", "stpcpy", "stpncpy", "strcat", "strncat", "strlcpy", "strlcat"),
    )
)
# The functions that each linked artifact holds in foundation_memory, the folder of the targets that hold no code of the
# base, and the libraries that call the C library as a reference (the memory functions).
MEMORY_FUNCTIONS = frozenset({"memcpy", "memmove", "memset", "memcmp"})
TOOL_FOLDER = "utils"
REFERENCE_LIBRARIES = frozenset({"libbench_memory_glibc.so"})
# The marks of an import (the marks).
ALLOW = "allow"
RATCHET = "ratchet"
LIBC_ALLOW = "libc-allow"
LIBC_RATCHET = "libc-ratchet"
DOOR_RATCHET = "door-ratchet"
STATIC_RATCHET = "static-ratchet"
CRT_ALLOW = "crt-allow"
CRT_RATCHET = "crt-ratchet"
HOST_RATCHET = "host-ratchet"
COMPILER_RATCHET = "compiler-ratchet"
SUPPORT_RATCHET = "support-ratchet"
MARKS = (
    ALLOW,
    RATCHET,
    LIBC_ALLOW,
    LIBC_RATCHET,
    DOOR_RATCHET,
    STATIC_RATCHET,
    CRT_ALLOW,
    CRT_RATCHET,
    HOST_RATCHET,
    COMPILER_RATCHET,
    SUPPORT_RATCHET,
)
# The marks of an import whose row holds a count of the members that import it (the calls of the compiler).
COUNT_MARKS = (COMPILER_RATCHET, SUPPORT_RATCHET)
# The marks of an import that a write refuses with no --raise, and of a count that a write refuses to raise.
RATCHET_MARKS = (RATCHET, LIBC_RATCHET, STATIC_RATCHET, CRT_RATCHET, HOST_RATCHET, *COUNT_MARKS)
# The marks of an import that a write gives a row to.
ALLOW_MARKS = (ALLOW, LIBC_ALLOW, CRT_ALLOW)
# The kind of an import that no provider gives (the providers).  No row admits it.
UNKNOWN_PROVIDER = "unknown-provider"
CHECKED_IMPORT = "checked-memory"
# The kinds of a memory function that an artifact takes from another file, and that it gives to the process (the memory
# functions).  No row admits them.
MEMORY_IMPORT = "memory-import"
MEMORY_EXPORT = "memory-export"
# The kind of an import that no record of the library code explains (the hidden imports).  No row admits it.
HIDDEN_IMPORT = "hidden-import"
# The sections of the type tables of the exceptions.  Their relocations name the typeinfo of each catch clause.
EXCEPTION_TABLES = (".gcc_except_table",)
THROW = "throw"
HIDDEN_THROW = "hidden-throw"
# The kind of a reference to a throw helper in an archive that is not of the base (the throw helpers).
HELPER_THROW = "helper-throw"
# The target names of the libraries of the base, where each throw helper is a throw finding.
BASE_LIBRARIES = ("foundation", "fixy")
DOWNCAST = "downcast"
VTABLE = "vtable"
ADMITTED_KINDS = (THROW, VTABLE)
# The first allowlist of the link guard, from section 13.4 of the plan.
ALLOWLIST = frozenset(
    {"__cxa_guard_acquire", "__cxa_guard_release", "__cxa_guard_abort", "__cxa_atexit", "__gxx_personality_v0"}
)
# The most answers of a compiler about its files that the process keeps.
KEPT_FILES = 256
# The shared library of libstdc++ of the compiler.
LIBSTDCXX_FILE = "libstdc++.so"
# The files of the runtime (the providers), in the sequence of the link that the driver of g++ makes.  True marks a
# shared library, and its dynamic symbols count.  False marks an archive, and the global symbols of its members count.
# libgcc_s.so.1 is the shared library of the support library of GCC.  libc_nonshared.a holds the part of glibc that
# each program links statically, such as atexit.  The driver links libgcc_eh.a only for a static link, and it comes
# last.
RUNTIME_FILES = (
    ("libm.so.6", True),
    ("libgcc_s.so.1", True),
    ("libgcc.a", False),
    ("libatomic.so", True),
    ("libc.so.6", True),
    ("libc_nonshared.a", False),
    ("libgcc_eh.a", False),
)
# The C library.  Its interpreter is the dynamic loader, which comes after libc_nonshared.a.
LIBC_FILE = "libc.so.6"
LOADER_AFTER = "libc_nonshared.a"
# The start files and the end files that the driver links.
CRT_FILES = ("crt1.o", "crti.o", "crtbegin.o", "crtbeginS.o", "crtend.o", "crtendS.o", "crtn.o")
# The runtimes of the sanitizers.  A toolchain with no such runtime gives no provider for it.  libasan_preinit.o
# gives no global name, and it is no provider.
SANITIZER_FILES = (("libasan.so", True), ("libubsan.so", True), ("libtsan.so", True))
# The words -l of a link line that name a library of the runtime.  Such a word adds no provider.
RUNTIME_WORDS = frozenset({"-lc", "-lm", "-lpthread", "-ldl", "-lrt", "-lgcc", "-lgcc_s", "-lstdc++", "-latomic"})
# The names that the linker makes itself, with no provider (the providers).
LINKER_NAMES = frozenset(
    {
        "_GLOBAL_OFFSET_TABLE_",
        "_DYNAMIC",
        "_TLS_MODULE_BASE_",
        "__GNU_EH_FRAME_HDR",
        "__ehdr_start",
        "__executable_start",
        "__bss_start",
        "_edata",
        "edata",
        "_end",
        "end",
        "_etext",
        "__etext",
        "etext",
        "__init_array_start",
        "__init_array_end",
        "__fini_array_start",
        "__fini_array_end",
        "__preinit_array_start",
        "__preinit_array_end",
    }
)
# The prefixes of the names that the linker makes for each section with the name of an identifier.
LINKER_PREFIXES = ("__start_", "__stop_")
# The support library of GCC: the helpers of the arithmetic and the unwinder that GCC calls itself.
SUPPORT_ARCHIVES = ("libgcc.a", "libgcc_eh.a")
# The registration of the destructor of a static object.  __dso_handle of the start files goes with it (the marks).
ATEXIT = "__cxa_atexit"
CRT_ALLOWLIST = frozenset({"__dso_handle"})
# The calls of the C library and of the dynamic loader that GCC emits itself: a copy, a move, a fill and a compare of
# memory, the stack canary, and a read of a thread-local cell (the calls of the compiler).
COMPILER_CALLS = frozenset({"memcpy", "memmove", "memset", "memcmp", "__stack_chk_fail", "__tls_get_addr"})
# The calls of the compiler whose row holds the presence of the import in the artifact, 1 or 0, and not the count of
# its members: GCC gives nearly each unit such a call, so a count of members measures no choice of the author (the
# calls of the compiler).
PRESENCE_CALLS = frozenset({"memcpy", "memmove", "memset", "memcmp", "__stack_chk_fail"})
# The mark of an import that gives no row: an import of a sanitizer runtime, and an import with no provider.
NO_ROW = ""


@dataclass(frozen=True, slots=True)
class DoorCall:
    """One call of the C library that a door of the base keeps (the doors).

    `library` is the target name of the library of the door, and `member` the file name of the member of the door in
    its archive.  The build kind must hold one of the `kind_words`, and an empty tuple stands for each build kind.
    """

    symbol: str
    library: str
    member: str
    kind_words: tuple[str, ...] = ()


# The libraries of the doors, the word of the build kind of a build with ThreadSanitizer, and the words of the builds
# whose allocator is the one of the C library.
FOUNDATION = "foundation"
FIXY = "fixy"
TSAN_WORD = "tsan"
C_ALLOCATOR_WORDS = ("asan", TSAN_WORD)
# The calls of the C library that decision D12 of the plan keeps, each with its door (the doors, rule R5).
#   * In a build with AddressSanitizer or ThreadSanitizer, the allocation door of foundation/core/Heap.h calls malloc,
#     calloc, aligned_alloc and free, because the sanitizer puts its own allocator there.  In each other build the door
#     takes its blocks from the allocator of the base (cmake/HeapDoor.cmake), so its archive imports none of the four.
#   * In a build with ThreadSanitizer, the door src/foundation/os/Intercepted.cpp of rule R18 calls read and write.
#     In a build with ThreadSanitizer or AddressSanitizer, it also calls mmap and munmap (the owner decision of
#     2026-11-14, and the decision of 2026-11-20 for AddressSanitizer): only the interceptors of the two
#     functions reset the shadow of a range, and the system call hooks of the two calls are empty.  The kind words of
#     the two sanitizer builds differ, so the two calls are door calls in each build, and a build with no sanitizer
#     imports neither.
#   * In each build, the same door forks a child process for the child door of foundation/os/ChildProcess.h.  The
#     C library runs the fork hooks and keeps the state of its threads, and the deny row of the starts refuses a raw
#     clone and fork.  The door reads errno through __errno_location after a fork or a route.
#   * In a build with ThreadSanitizer, the same door gives the child door the routes of wait4 and _exit.  The
#     interceptor of wait4 marks a blocking call, so a handler of a signal runs while the wait blocks, and the
#     interceptor of _exit runs the exit steps of the sanitizer.  Each other build issues wait4 and exit_group raw,
#     so a release archive imports neither.
#   * In a build with ThreadSanitizer or AddressSanitizer, the same door gives the thread door the route of
#     prctl(PR_SET_NAME): only the interceptor of prctl keeps the name of a thread for the reports of the
#     sanitizer.  As for mmap and munmap, the call is a door call in each build, and a build with no sanitizer
#     names each thread with a raw prctl and imports no prctl.
#   * The thread door of fixy/os/ThreadTasks.h starts each thread with the attributes of the call, through the raw
#     start and the raw join of fixy/os/RawThread.h, whose member holds the calls.  The C library
#     starts the thread and holds its TLS.  The door joins through pthread_join, which sleeps until the kernel
#     ended the thread.  pthread_join is a cancellation point, so the door turns the cancellation of its caller off
#     for the call with pthread_setcancelstate.  Each thread of the door turns its own cancellation off as its last
#     act, so no late cancel takes the hooks of its end.  The memory helper of
#     fixy/os/MemoryHelper.h joins with pthread_tryjoin_np, which never blocks.  The C library frees the stack of
#     the thread at its join.
#   * The fork door of foundation/os/Fork.h makes the one registration of the base with pthread_atfork, and runs
#     the hooks of its owners at each fork, the fork hook of the thread door among them.  The C library keeps the
#     list of the fork handlers of the process, and runs them under its own lock around fork.
#   * In a build with ThreadSanitizer, the same door gives the signal door of foundation/os/SignalWords.h the routes
#     of sigaction, raise and kill (the owner decision of 2026-12-20).  The runtime of the sanitizer wraps each
#     handler and delivers a signal at a safe point, and its interceptors of raise and kill deliver a signal of the
#     own process at once, so a raw call would break the model of the tool.  Each other build issues the three calls
#     raw, so a release archive imports none of them.
#   * The exit hook door of fixy/os/ExitHooks.h registers a hook for std::exit and std::quick_exit.  The C library
#     keeps the list of the exit hooks.  The base reads no environment, so getenv is no door call: the entry of a
#     program gives each switch as a typed value.
#   * The loader door of fixy/os/Loader.h loads a library, finds its functions, closes it and reads the text of a
#     failed call.  The C library owns the list of the loaded libraries, their constructors and destructors, and the
#     lookup of their names.
DOOR_CALLS = (
    *(
        DoorCall(symbol, FOUNDATION, "ThreadExit.cpp.o")
        for symbol in ("pthread_key_create", "pthread_setspecific", "__cxa_thread_atexit_impl")
    ),
    *(
        DoorCall(symbol, FOUNDATION, "Heap.cpp.o", C_ALLOCATOR_WORDS)
        for symbol in ("malloc", "calloc", "aligned_alloc", "free")
    ),
    DoorCall("read", FOUNDATION, "Intercepted.cpp.o", (TSAN_WORD,)),
    DoorCall("write", FOUNDATION, "Intercepted.cpp.o", (TSAN_WORD,)),
    DoorCall("mmap", FOUNDATION, "Intercepted.cpp.o"),
    DoorCall("munmap", FOUNDATION, "Intercepted.cpp.o"),
    DoorCall("prctl", FOUNDATION, "Intercepted.cpp.o"),
    DoorCall("__errno_location", FOUNDATION, "Intercepted.cpp.o"),
    DoorCall("fork", FOUNDATION, "Intercepted.cpp.o"),
    *(DoorCall(symbol, FOUNDATION, "Intercepted.cpp.o", (TSAN_WORD,)) for symbol in ("wait4", "_exit")),
    *(DoorCall(symbol, FOUNDATION, "Intercepted.cpp.o", (TSAN_WORD,)) for symbol in ("sigaction", "raise", "kill")),
    DoorCall("pthread_atfork", FOUNDATION, "Fork.cpp.o"),
    *(
        DoorCall(symbol, FIXY, "RawThread.cpp.o")
        for symbol in (
            "pthread_create",
            "pthread_join",
            "pthread_setcancelstate",
            "pthread_tryjoin_np",
            "pthread_attr_init",
            "pthread_attr_destroy",
            "pthread_attr_setstacksize",
            "pthread_attr_setguardsize",
            "pthread_attr_setaffinity_np",
            "pthread_attr_setinheritsched",
            "pthread_attr_setschedpolicy",
            "pthread_attr_setschedparam",
        )
    ),
    DoorCall("atexit", FIXY, "ExitHooks.cpp.o"),
    DoorCall("at_quick_exit", FIXY, "ExitHooks.cpp.o"),
    *(DoorCall(symbol, FIXY, "Loader.cpp.o") for symbol in ("dlopen", "dlsym", "dlclose", "dlerror")),
)
# The door of each door call.  A call has one door.
DOORS = {call.symbol: call for call in DOOR_CALLS}
# The C runtime allowlist of each library, by its target name, without the calls of the compiler, the support
# library and the door calls (the allowlists).  Each other library of the root has the allowlist of crucible.
LIBC_ALLOWLISTS: dict[str, frozenset[str]] = {
    FOUNDATION: frozenset(),
    FIXY: frozenset(),
    "crucible": frozenset({ATEXIT}),
}
TREE_ALLOWLIST = LIBC_ALLOWLISTS["crucible"]
# The names that the compiler references itself, also from the unwind tables, with no record of the plugin (the
# hidden imports).
COMPILER_MADE = COMPILER_CALLS | ALLOWLIST | CRT_ALLOWLIST
CLASSES = ("alloc", "abi", "std", "gnu", "c", "other")
ABI_PREFIXES = ("__cxa_", "__gxx_")
ABI_SCOPE = "__cxxabiv1"
GNU_SCOPE = "__gnu_cxx"
THROW_SYMBOLS = ("__cxa_throw", "__cxa_rethrow")
# A throw helper of libstdc++ is a function of the scope std with a name that starts with __throw_ (the throw helpers).
# Its mangled name is the prefix, the length of the name in digits, and the name.
STD_FUNCTION_PREFIX = "_ZSt"
THROW_HELPER_MARK = "__throw_"
DOWNCAST_SYMBOLS = ("__dynamic_cast", "__cxa_bad_cast")
# The typeinfo of std::bad_alloc and of std::bad_array_new_length (the throws of the allocator).
ALLOCATION_FAILURES = frozenset({"_ZTISt9bad_alloc", "_ZTISt20bad_array_new_length"})
# The throw helpers of the same two failures: std::__throw_bad_alloc() and std::__throw_bad_array_new_length().
ALLOCATION_HELPERS = frozenset({"_ZSt17__throw_bad_allocv", "_ZSt28__throw_bad_array_new_lengthv"})
TYPEINFO_MARK = "_ZTI"
FUNCTION_PREFIXES = (".text.unlikely.", ".text.hot.", ".text.startup.", ".text.exit.", ".text.")
# The prefixes of the sections that hold no function: the debug information and the unwind tables.
UNREAD_SECTIONS = (".debug", ".eh_frame")
# The demangled names of a typeinfo and of a vtable, before the name of the class.
CLASS_MARKS = ("typeinfo for ", "vtable for ")
CLASS_DIVIDER = " for "
RAISE_REASONS = (
    "a new toolchain",
    "code that moved from a base header into a base source file",
    "a new build kind or target",
    "a class of symbols that the rule did not read before",
)
# The five shapes of a row (the ledger).
ROW_SHAPE = (
    "a row is "
    f"'@build/LIBRARY | {'|'.join(mark for mark in MARKS if mark != DOOR_RATCHET and mark not in COUNT_MARKS)} | 1 | "
    f"IMPORT | -', '@build/LIBRARY | {DOOR_RATCHET} | 1 | IMPORT | REASON', "
    f"'@build/LIBRARY | {'|'.join(COUNT_MARKS)} | COUNT | IMPORT | REASON', "
    "'@build/ARCHIVE | helper-throw | COUNT | HELPER | -', or '@build/ARCHIVE | throw|vtable | admit | TEXT | REASON'"
)


@dataclass(frozen=True, slots=True)
class Reference:
    """One reference to a throw: live or dead, the symbol, the member, the thrown typeinfo, and the function."""

    is_live: bool
    symbol: str
    member: str
    thrown: str
    function: str


@dataclass(frozen=True, slots=True)
class Artifact:
    """The read of one static library: its name, its symbol count, its undefined names, its throws and its classes.

    `undefined` gives the members that reference each undefined name.  `defined` holds the member and the name of
    each symbol that the archive holds with a section.  `exported` holds each such name that is not local, which a
    reference of a different object can use.  `hidden` gives the members that reference each undefined name with no
    record that connects to it.  `sectioned` counts the members with a section of the plugin, and `sectionless`
    names each member with none (the hidden imports).
    """

    name: str
    symbols: int
    undefined: Mapping[str, frozenset[str]]
    references: tuple[Reference, ...]
    defined: tuple[tuple[str, str], ...]
    exported: frozenset[str] = frozenset()
    hidden: Mapping[str, frozenset[str]] = field(default_factory=dict)
    sectioned: int = 0
    sectionless: tuple[str, ...] = ()


@dataclass(frozen=True, slots=True)
class Provider:
    """One file that can give an import: its file name, its family, and the names that it gives (the providers)."""

    label: str
    family: str
    names: frozenset[str]


@dataclass(frozen=True, slots=True)
class Providers:
    """The providers of a build (the providers).

    `owners` gives each name its owner.  `support` holds each function of the support library of GCC.
    """

    owners: Mapping[str, Provider]
    support: frozenset[str]


# ── The classes and the marks ──────────────────────────────────────


def classify(symbol: str) -> str:
    """Return the class of a symbol (the class of a symbol)."""
    scope = elf.outer_scope(symbol)
    if elf.global_operator(symbol):
        return "alloc"
    if symbol.startswith(ABI_PREFIXES) or symbol == DOWNCAST_SYMBOLS[0] or scope == ABI_SCOPE:
        return "abi"
    if scope == elf.STD_SCOPE:
        return "std"
    if scope == GNU_SCOPE:
        return "gnu"
    return "other" if symbol.startswith(elf.MANGLED_MARK) else "c"


def mark_of(symbol: str) -> str:
    """Return the mark `allow` for a symbol of the allowlist of plan section 13.4, else the mark `ratchet`."""
    return ALLOW if symbol in ALLOWLIST else RATCHET


def libc_allowlist(library: str) -> frozenset[str]:
    """Return the C runtime allowlist of a library by its target name (the allowlists)."""
    return LIBC_ALLOWLISTS.get(library, TREE_ALLOWLIST)


def is_door_call(library: str, symbol: str, members: frozenset[str], kind: str) -> bool:
    """Return True for an import of a door call from the member of its door, in a build kind of the call (the doors).

    `library` is the target name of the importing library, `members` names the members that import the symbol, and
    `kind` is the build kind.
    """
    call = DOORS.get(symbol)
    if call is None or library != call.library or not members:
        return False
    return all(member == call.member for member in members) and (
        not call.kind_words or not set(call.kind_words).isdisjoint(kind.split("-"))
    )


def mark_for(
    library: str,
    symbol: str,
    family: str,
    support: frozenset[str],
    members: frozenset[str] = frozenset(),
    kind: str = "",
) -> str:
    """Return the mark of an import of a library from a provider of a family (the marks).

    `library` is the target name of the library, and `support` holds the functions of the support library of GCC.
    `members` names the members that import the symbol, and `kind` is the build kind, for the door calls (the doors).
    The family is not sanitizer, because such an import has no row.  A call of the calls of the compiler gets the mark
    `compiler-ratchet`, and a function of the support library the mark `support-ratchet` (the calls of the compiler).
    """
    if family == LIBSTDCXX:
        return RATCHET if library == FOUNDATION else mark_of(symbol)
    if family == RUNTIME:
        if symbol in COMPILER_CALLS:
            return COMPILER_RATCHET
        if symbol in support:
            return SUPPORT_RATCHET
        if symbol in DOORS:
            return LIBC_ALLOW if is_door_call(library, symbol, members, kind) else DOOR_RATCHET
        return LIBC_ALLOW if symbol in libc_allowlist(library) else LIBC_RATCHET
    if family == CRT:
        return CRT_ALLOW if symbol in CRT_ALLOWLIST and ATEXIT in libc_allowlist(library) else CRT_RATCHET
    return STATIC_RATCHET if family == STATIC else HOST_RATCHET


def is_linker_name(symbol: str) -> bool:
    """Return True for a name that the linker makes itself (the providers)."""
    return symbol in LINKER_NAMES or symbol.startswith(LINKER_PREFIXES)


# ── The ledger ─────────────────────────────────────────────────────


def is_row(key: rule_ledger.Key, entry: rule_ledger.Entry) -> bool:
    """Return True for a row with a shape of the ledger: an import, a throw helper, or a row throw or vtable.

    A row door-ratchet has a reason.  A row of the lowering probe has a count mark (the lowering probe).
    """
    is_symbol = (key.kind in MARKS or key.kind == HELPER_THROW) and entry.value != rule_ledger.ADMIT_VALUE
    is_admit = key.kind in ADMITTED_KINDS and entry.value == rule_ledger.ADMIT_VALUE
    has_reason = key.kind != DOOR_RATCHET or bool(entry.reason)
    is_probe = key.path.startswith(PROBE_PREFIX) and key.kind in COUNT_MARKS and entry.value != rule_ledger.ADMIT_VALUE
    is_shaped = key.path.startswith(LIBRARY_PREFIX) and (is_symbol or is_admit) and has_reason
    return bool(key.entity) and (is_shaped or is_probe)


def is_member_count(mark: str, symbol: str) -> bool:
    """Return True for an import whose row holds the count of the members that import it (the calls of the compiler).

    A row of a count mark holds that count, apart from a call of PRESENCE_CALLS, whose row holds its presence.
    """
    return mark in COUNT_MARKS and symbol not in PRESENCE_CALLS


def row_problems(ledger: rule_ledger.Ledger) -> list[check_report.Finding]:
    """Return an error for each row that does not have a shape of the ledger.

    A row of an import has the count 1, apart from a row of the count of the members of an import (is_member_count()).
    """
    return one_set.ledger_problems(
        RULE,
        ledger,
        is_row,
        ROW_SHAPE,
        lambda key: key.kind != HELPER_THROW and not is_member_count(key.kind, key.entity),
    )


def admitting_text(rows: Sequence[rule_ledger.Key], path: str, kind: str, subject: str) -> str | None:
    """Return the TEXT of the first row of a path and a kind that the subject holds, or None (the ledger)."""
    return next((key.entity for key in rows if key.path == path and key.kind == kind and key.entity in subject), None)


# ── The artifact ───────────────────────────────────────────────────


def is_throw_helper(symbol: str) -> bool:
    """Return True for the mangled name of a throw helper of libstdc++, such as _ZSt20__throw_length_errorPKc."""
    if not symbol.startswith(STD_FUNCTION_PREFIX):
        return False
    rest = symbol[len(STD_FUNCTION_PREFIX) :]
    digits = len(rest) - len(rest.lstrip("0123456789"))
    return digits > 0 and rest[digits:].startswith(THROW_HELPER_MARK)


def is_throw(symbol: str) -> bool:
    """Return True for a symbol that throws: __cxa_throw, __cxa_rethrow or a throw helper of libstdc++."""
    return symbol in THROW_SYMBOLS or is_throw_helper(symbol)


def member_references(member: elf.Member, relocations: Sequence[elf.Relocation]) -> list[tuple[bool, str, str, str]]:
    """Return each reference of one member to a throw or a throw helper, as where a throw stands tells.

    `relocations` are the relocations of the member that are not in UNREAD_SECTIONS.  Each item is True when the
    function is live, the symbol, the typeinfo that a throw throws or "-", and the function or the section that
    holds the reference.  Complexity: linear in the relocations and the symbols.

    Raises:
        elf.ElfError: If a table of the member is not fully in the file
    """
    local_functions = {
        symbol.name for symbol in member.symbols() if symbol.is_function and symbol.is_local and symbol.name
    }
    referenced: set[str] = set()
    hits: list[tuple[str, str, str]] = []
    section_index, typeinfo = -1, "-"
    for relocation in relocations:
        if relocation.section_index != section_index:
            section_index, typeinfo = relocation.section_index, "-"
        target = relocation.symbol
        referenced.add(target)
        if target.startswith(TYPEINFO_MARK):
            typeinfo = target
        if is_throw(target):
            hits.append((target, relocation.section, typeinfo if target == THROW_SYMBOLS[0] else "-"))
    found: list[tuple[bool, str, str, str]] = []
    for symbol, hit_section, thrown in hits:
        function = next(
            (hit_section[len(prefix) :] for prefix in FUNCTION_PREFIXES if hit_section.startswith(prefix)), ""
        )
        is_dead = function in local_functions and function not in referenced and hit_section not in referenced
        found.append((not is_dead, symbol, thrown, function or f"(section {hit_section})"))
    return found


def hidden_names(member: elf.Member, relocations: Sequence[elf.Relocation], seeds: Iterable[str]) -> set[str]:
    """Return each undefined name of one member that a live section names and that no record connects to.

    The hidden imports give the names that `seeds`, the symbols of the records of the member, connect to.
    `relocations` are the relocations of the member that are not in UNREAD_SECTIONS.  A relocation names a symbol of
    a section by the name of the section.  A local function that no relocation of a different section names is dead,
    as where a throw stands tells.  A section with no named symbol holds data that the compiler makes.  The
    references of the two do not count.  Complexity: linear in the relocations and the symbols of the member.

    Raises:
        elf.ElfError: If a table of the member is not fully in the file
    """
    sections = member.sections()
    symbols = member.symbols()
    places = {section.name: section.index for section in sections}
    places.update((symbol.name, symbol.section) for symbol in symbols if symbol.is_defined)
    owned = {symbol.section for symbol in symbols if symbol.is_defined}
    targets: dict[int, set[str]] = {}
    named: set[int] = set()
    for relocation in relocations:
        targets.setdefault(relocation.section_index, set()).add(relocation.symbol)
        place = places.get(relocation.symbol)
        if place is not None and place != relocation.section_index:
            named.add(place)
    dead = {symbol.section for symbol in symbols if symbol.is_function and symbol.is_local} - named
    reached = set(seeds)
    for section in sections:
        if section.name.startswith(EXCEPTION_TABLES):
            reached |= targets.get(section.index, set())
    pending = list(reached)
    visited: set[int] = set()
    while pending:
        index = places.get(pending.pop())
        if index is None or index in visited:
            continue
        visited.add(index)
        for target in targets.get(index, ()):
            if target not in reached:
                reached.add(target)
                pending.append(target)
    live = {name for index, names in targets.items() if index in owned - dead for name in names}
    return {symbol.name for symbol in symbols if symbol.is_undefined and symbol.name in live - reached}


def read_artifact(path: Path) -> Artifact:
    """Read the symbols, the throws and the hidden imports of one static library.  The names stay mangled.

    Raises:
        runner.BuildError: If the ELF reader cannot read the archive or the section of a member, or reads no symbol
            from the archive
    """
    try:
        members = elf.members(path)
        named = 0
        undefined: dict[str, set[str]] = {}
        defined: list[tuple[str, str]] = []
        references: list[Reference] = []
        exported: set[str] = set()
        hidden: dict[str, set[str]] = {}
        sectionless: list[str] = []
        for member in members:
            relocations = member.relocations(UNREAD_SECTIONS)
            for symbol in member.symbols():
                named += bool(symbol.name)
                if symbol.is_undefined:
                    undefined.setdefault(symbol.name, set()).add(member.name)
                elif symbol.is_defined:
                    defined.append((member.name, symbol.name))
                    if not symbol.is_local:
                        exported.add(symbol.name)
            references += [
                Reference(live, symbol, member.name, thrown, function)
                for live, symbol, thrown, function in member_references(member, relocations)
            ]
            section = plugin_sections.of_member(member)
            if section is None:
                sectionless.append(member.name)
                continue
            for name in hidden_names(member, relocations, section.symbols()):
                hidden.setdefault(name, set()).add(member.name)
    except (OSError, elf.ElfError, plugin_sections.SectionError) as problem:
        raise runner.BuildError(
            f"the ELF reader cannot read {path}, and the rule read nothing there: {problem}"
        ) from None
    if not named:
        raise runner.BuildError(
            f"the ELF reader read no symbol from {path}.  An archive with no symbol gives nothing to match, and it is "
            f"not an archive that throws nothing"
        )
    return Artifact(
        path.name,
        named,
        {name: frozenset(items) for name, items in undefined.items()},
        tuple(references),
        tuple(defined),
        frozenset(exported),
        {name: frozenset(items) for name, items in hidden.items()},
        len(members) - len(sectionless),
        tuple(sectionless),
    )


@functools.lru_cache(maxsize=KEPT_FILES)
def found_file(compiler: str, name: str) -> Path | None:
    """Return the file that "COMPILER -print-file-name=NAME" names, or None when the compiler finds no such file.

    The process keeps the answer, because a compiler does not move during a run of the rule.

    Raises:
        runner.BuildError: If the compiler does not run
    """
    try:
        done = proc.require(proc.run(proc.Command([compiler, f"-print-file-name={name}"], timeout_s=proc.QUICK_S)))
    except proc.ToolFailed as problem:
        raise runner.BuildError(f"{compiler} does not name its {name}: {problem}") from None
    path = Path(done.out.strip())
    return path.resolve() if path.is_absolute() and path.is_file() else None


def is_archive(path: Path, shown: str) -> bool:
    """Return True for an archive, and False for an ELF file.

    Raises:
        runner.BuildError: If the file is not an archive and not an ELF file, such as the linker script libc.so
    """
    with path.open("rb") as handle:
        magic = handle.read(len(elf.ARCHIVE_MAGIC))
    if magic.startswith(elf.MAGIC):
        return False
    if magic == elf.ARCHIVE_MAGIC:
        return True
    raise runner.BuildError(
        f"{shown} gives {path}, which is not an ELF file or an archive.  The rule reads no linker script"
    )


def runtime_file(compiler: str, name: str) -> Path:
    """Return the ELF file or the archive of the runtime of the compiler that "COMPILER -print-file-name=NAME" names.

    Raises:
        runner.BuildError: If the compiler does not run, or it names no ELF file or archive.  A linker script, such as
            libc.so, is no such file
    """
    path = found_file(compiler, name)
    if path is None:
        raise runner.BuildError(
            f"{compiler} -print-file-name={name} names no file.  The rule reads the runtime of the compiler of the build"
        )
    is_archive(path, f"{compiler} -print-file-name={name}")
    return path


def read_provider(path: Path, is_shared: bool, family: str) -> Provider:
    """Read one provider: each global name with a section of the file (the names).

    A shared library gives its dynamic symbols, and a name with only hidden
    versions is no name of the library.  An archive or an object gives the
    symbols of each member.  A start file or an end file, such as crtn.o,
    can give no global name.  Complexity: linear in the symbols of the file.

    Raises:
        runner.BuildError: If the ELF reader cannot read the file, or reads no such name from a file that must give one
    """
    names: set[str] = set()
    try:
        if is_shared:
            with elf.mapped(path) as library:
                names.update(
                    symbol.name
                    for symbol in library.dynamic_symbols()
                    if symbol.is_defined and not symbol.is_local and not symbol.is_hidden_version
                )
        else:
            for member in elf.members(path):
                names.update(symbol.name for symbol in member.symbols() if symbol.is_defined and not symbol.is_local)
    except (OSError, elf.ElfError) as problem:
        raise runner.BuildError(f"the symbols of {path} cannot be read: {problem}") from None
    if not names and family != CRT:
        raise runner.BuildError(
            f"the ELF reader reads no global name with a section from {path}, and the rule has no provider to compare "
            f"with"
        )
    return Provider(path.name, family, frozenset(names))


def link_file(compiler: str, word: str) -> Path:
    """Return the file of one library of a link line: a word -lNAME or an absolute path (the providers).

    The compiler finds libNAME.so, else libNAME.a, for a word -lNAME.

    Raises:
        runner.BuildError: If the compiler finds no file for the word, or the path is not a file
    """
    if not word.startswith(runner.LIBRARY_FLAG):
        given = Path(word)
        if not given.is_file():
            raise runner.BuildError(f"the link line names the library {word}, which is not a file")
        return given
    name = word.removeprefix(runner.LIBRARY_FLAG)
    path = found_file(compiler, f"lib{name}.so") or found_file(compiler, f"lib{name}.a")
    if path is None:
        raise runner.BuildError(
            f"{compiler} finds no lib{name}.so and no lib{name}.a for the word {word} of a link line"
        )
    return path


def interpreter_libraries(compiler: str, interpreter: Path) -> list[Path]:
    """Return the libpython of the interpreter of Python: each library of its DT_NEEDED entries named libpython.

    The compiler finds the file of each name, as the loader finds it in the system folders.  An interpreter with its
    library linked statically names none, and its own dynamic symbols then give the names.

    Raises:
        runner.BuildError: If the interpreter cannot be read, or the compiler finds no file of a libpython that it names
    """
    try:
        with elf.mapped(interpreter) as program:
            needed = [entry.text for entry in program.dynamic() if entry.tag == elf.DT_NEEDED]
    except (OSError, elf.ElfError) as problem:
        raise runner.BuildError(f"the interpreter {interpreter} of {PYTHON_ENTRY} cannot be read: {problem}") from None
    found: list[Path] = []
    for name in needed:
        if not name.startswith("libpython"):
            continue
        path = found_file(compiler, name)
        if path is None:
            raise runner.BuildError(f"{compiler} finds no file of {name}, which the interpreter {interpreter} needs")
        found.append(path)
    return found


def provider_files(
    compiler: str, links: Sequence[str], torch: Path | None = None, interpreter: Path | None = None
) -> list[tuple[Path, bool, str]]:
    """Return each file of a provider, with its shared flag and its family, in the sequence of the providers.

    A shared library of a link line under the folder `torch` has the family boundary, and so has the libpython of
    `interpreter`, or the interpreter itself when it needs no libpython (the shared libraries).

    Raises:
        runner.BuildError: If a file of the compiler cannot be found, or libc.so.6 names no dynamic loader
    """
    files = [(runtime_file(compiler, LIBSTDCXX_FILE), True, LIBSTDCXX)]
    runtime = {name: runtime_file(compiler, name) for name, _ in RUNTIME_FILES}
    for name, is_shared in RUNTIME_FILES:
        files.append((runtime[name], is_shared, RUNTIME))
        if name == LOADER_AFTER:
            libc = runtime[LIBC_FILE]
            try:
                loader = elf.interpreter(libc)
            except (OSError, elf.ElfError) as problem:
                raise runner.BuildError(f"the interpreter of {libc} cannot be read: {problem}") from None
            if loader is None or not Path(loader).is_absolute() or not Path(loader).is_file():
                raise runner.BuildError(
                    f"{libc} names no dynamic loader that is a file ({loader!r}).  The rule reads the loader for "
                    f"__tls_get_addr"
                )
            files.append((Path(loader), True, RUNTIME))
    linked = [link_file(compiler, word) for word in links if word not in RUNTIME_WORDS]
    archives = {path: is_archive(path, f"the link line of the build names {path}") for path in linked}
    files += [(path, False, STATIC) for path in linked if archives[path]]
    crt = [found_file(compiler, name) for name in CRT_FILES]
    files += [(path, False, CRT) for path in crt if path is not None]
    for library in linked:
        if not archives[library]:
            is_torch = torch is not None and library.resolve().is_relative_to(torch.resolve())
            files.append((library, True, BOUNDARY if is_torch else HOST))
    if interpreter is not None:
        python = interpreter_libraries(compiler, interpreter)
        files += [(library, True, BOUNDARY) for library in python or [interpreter.resolve()]]
    for name, is_shared in SANITIZER_FILES:
        path = found_file(compiler, name)
        if path is not None:
            files.append((path, is_shared, SANITIZER))
    return files


def providers_of(
    compiler: str, links: Sequence[str], torch: Path | None = None, interpreter: Path | None = None
) -> Providers:
    """Read the providers of a build: the runtime of the compiler, the libraries of the link lines and the boundary.

    `links` gives each library of a link line (runner.ElfContext.link_libraries).  `torch` and `interpreter` give the
    boundary of the vessel, or None (the shared libraries).  A provider of the family sanitizer owns a name only when
    no other provider gives it.  Complexity: linear in the symbols of the files.

    Raises:
        runner.BuildError: If a file cannot be found or read
    """
    owners: dict[str, Provider] = {}
    support: set[str] = set()
    sanitizers: list[Provider] = []
    for path, is_shared, family in provider_files(compiler, links, torch, interpreter):
        provider = read_provider(path, is_shared, family)
        if family == SANITIZER:
            sanitizers.append(provider)
            continue
        for name in provider.names:
            owners.setdefault(name, provider)
        if path.name in SUPPORT_ARCHIVES:
            support |= provider.names
    for provider in sanitizers:
        for name in provider.names:
            owners.setdefault(name, provider)
    return Providers(owners, frozenset(support))


def read_libraries(context: runner.ElfContext) -> tuple[dict[str, Artifact], Mapping[str, str], frozenset[str]]:
    """Read each static library of the root, and give the target name of each archive.

    The third item holds the archives of the base libraries (BASE_LIBRARIES).

    Raises:
        runner.NotApplicable: If the build has not made each library
        runner.BuildError: If the root makes no library foundation or crucible, or an archive cannot be read
    """
    libraries = context.libraries()
    absent = [name for name in REQUIRED_LIBRARIES if name not in libraries]
    if absent:
        raise runner.BuildError(
            f"the root makes no static library {', '.join(absent)}.  The rule then reads an incorrect set of "
            f"artifacts.  Make the libraries of the tree in the root CMakeLists.txt"
        )
    unbuilt = sorted(build_census.shown(path, context.root) for path in libraries.values() if not path.is_file())
    if unbuilt:
        raise runner.NotApplicable(f"the build has not made {', '.join(unbuilt)}.  Build the target all")
    artifacts = {path.name: read_artifact(path) for path in libraries.values()}
    targets = {path.name: name for name, path in libraries.items()}
    importing = [libraries[name].name for name in IMPORTING_LIBRARIES if name in libraries]
    empty = sorted(archive for archive in importing if not artifacts[archive].undefined)
    if empty:
        raise runner.BuildError(
            f"the ELF reader reads no undefined reference from {', '.join(empty)}, and the rule read nothing there.  "
            f"An archive that calls nothing is not an archive that uses no runtime symbol"
        )
    base_archives = frozenset(libraries[name].name for name in BASE_LIBRARIES if name in libraries)
    return artifacts, targets, base_archives


# ── The shared libraries ───────────────────────────────────────────


@dataclass(frozen=True, slots=True)
class SharedLibrary:
    """One shared library or module of the build (the shared libraries).

    `name` is its file name.  `imports` gives each undefined name of its dynamic symbols, True for a weak one, and
    `exported` holds each name that it defines in its dynamic symbols.
    """

    name: str
    imports: Mapping[str, bool]
    exported: frozenset[str]


def read_shared(path: Path) -> SharedLibrary:
    """Read the dynamic symbols of one shared library or module.  The names stay mangled, with no version.

    Raises:
        runner.BuildError: If the ELF reader cannot read the file
    """
    imports: dict[str, bool] = {}
    exported: set[str] = set()
    try:
        with elf.mapped(path) as library:
            for symbol in library.dynamic_symbols():
                if not symbol.name:
                    continue
                if symbol.is_undefined:
                    imports[symbol.name] = imports.get(symbol.name, True) and symbol.is_weak
                elif symbol.is_defined and not symbol.is_local:
                    exported.add(symbol.name)
    except (OSError, elf.ElfError) as problem:
        raise runner.BuildError(
            f"the ELF reader cannot read {path}, and the rule read nothing there: {problem}"
        ) from None
    return SharedLibrary(path.name, imports, frozenset(exported))


def shared_artifacts(context: runner.ElfContext) -> list[runner.LinkedArtifact]:
    """Return each shared library and module of the target all whose source is outside UNREAD_FOLDERS.

    Raises:
        runner.NotApplicable: If the generator of the build is not Ninja, or the build has not made such a library
        runner.BuildError: If the code model or the inputs of all cannot be read
    """
    found = [
        item
        for item in context.linked_artifacts()
        if item.target_type in SHARED_TYPES and item.directory not in UNREAD_FOLDERS
    ]
    unbuilt = sorted(item.path.name for item in found if not item.path.is_file())
    if unbuilt:
        raise runner.NotApplicable(f"the build has not made {', '.join(unbuilt)}.  Build the target all")
    return found


def checked_findings(program: SharedLibrary) -> list[check_report.Finding]:
    """Return one finding for each checked form of a memory or text function that a program imports (the programs)."""
    return [
        finding(
            f"{LIBRARY_PREFIX}{program.name}",
            CHECKED_IMPORT,
            symbol,
            f"the program {program.name} imports {symbol}, the checked form of the C library that _FORTIFY_SOURCE "
            f"puts in place of a memory call with a known size of its object.  The body of the C library runs then, "
            f"and not the hidden symbol of src/foundation/os/Memory.cpp.  Call the typed door of the base, or "
            f"compile a pinned reference with -U_FORTIFY_SOURCE",
        )
        for symbol in sorted(CHECKED_MEMORY.intersection(program.imports))
    ]


def memory_findings(image: SharedLibrary) -> list[check_report.Finding]:
    """Return one finding for each memory function that an artifact imports or exports (the memory functions)."""
    if image.name in REFERENCE_LIBRARIES:
        return []
    path = f"{LIBRARY_PREFIX}{image.name}"
    taken = [
        finding(
            path,
            MEMORY_IMPORT,
            symbol,
            f"{image.name} takes {symbol} from another file, so the body of the C library runs and not the hidden "
            f"symbol of src/foundation/os/Memory.cpp.  Link the target with foundation.  A target that compiles the "
            f"sources of the base with its own flags compiles that file too, with the flags of foundation_memory",
        )
        for symbol in sorted(MEMORY_FUNCTIONS.intersection(image.imports))
    ]
    given = [
        finding(
            path,
            MEMORY_EXPORT,
            symbol,
            f"{image.name} exports {symbol}, so another library of the process can run the function of the base in "
            f"place of its own.  Keep the hidden visibility of src/foundation/os/Memory.cpp, and define no function of "
            f"this name in a different file",
        )
        for symbol in sorted(MEMORY_FUNCTIONS.intersection(image.exported))
    ]
    return [*taken, *given]


def linked_findings(context: runner.ElfContext) -> tuple[int, int, list[check_report.Finding]]:
    """Return the count of the programs and of the linked artifacts that the build made, and the findings of each one.

    The artifacts of the tests and of the benches count too, and those of TOOL_FOLDER do not (the programs, the
    memory functions).  A build of some targets, such as the vessel build of the gate, makes no other artifact of the
    target all, so the rule reads only the artifacts that the build made.  Complexity: linear in the dynamic symbols
    of the artifacts.

    Raises:
        runner.NotApplicable: If the generator of the build is not Ninja
        runner.BuildError: If the code model, the inputs of all or an artifact cannot be read
    """
    made = [item for item in context.linked_artifacts() if item.path.is_file() and item.directory != TOOL_FOLDER]
    found: list[check_report.Finding] = []
    for item in made:
        image = read_shared(item.path)
        if item.is_executable:
            found += checked_findings(image)
        found += memory_findings(image)
    return sum(item.is_executable for item in made), len(made), found


def made_libraries(root: Path, build: Path) -> frozenset[str]:
    """Return the row path of each shared library and module that a build makes, or none for a build of no Ninja."""
    try:
        artifacts = shared_artifacts(runner.ElfContext(root, build))
    except runner.NotApplicable:
        return frozenset()
    return frozenset(f"{LIBRARY_PREFIX}{item.path.name}" for item in artifacts)


def kept_rows(request: runner.WriteRequest) -> Callable[[rule_ledger.Key], bool] | None:
    """Return the test of a row that no build of a reduce gives: a row of the probe or of an unread shared library.

    An unread shared library is one that a known build makes and no build of the reduce makes.  No build gives a row
    of the lowering probe, and its driver writes those rows (the lowering probe).  Only the vessel build makes the
    vessel library, the dispatch library and the module of the replay, and the reduce of the landing gate reads no
    vessel build.  A reduce keeps each such row at its value (WritePolicy.kept_rows of assay.guard.engines.elf.one_set).
    A person removes a row of a shared library with a write from a vessel build.

    Raises:
        runner.BuildError: If the code model or the inputs of all of a build cannot be read
    """
    read = {build.resolve() for build in request.builds}
    unknown = [build for build in request.known_builds if build.resolve() not in read]
    made = frozenset().union(*(made_libraries(request.root, build) for build in request.builds))
    kept = frozenset().union(*(made_libraries(request.root, build) for build in unknown)) - made
    return lambda row: row.path.startswith(PROBE_PREFIX) or row.path in kept


def shared_mark(symbol: str, family: str, support: frozenset[str]) -> str:
    """Return the mark of an import of a shared library from a provider of a family (the shared libraries).

    An import of the boundary or of a sanitizer runtime gets NO_ROW.  The rule does not judge a door call in a shared
    library, because the archives of the base judge each door, so a door call has the mark `libc-ratchet` there.
    """
    if family in (BOUNDARY, SANITIZER):
        return NO_ROW
    if family == LIBSTDCXX:
        return mark_of(symbol)
    if family == RUNTIME:
        if symbol in COMPILER_CALLS:
            return COMPILER_RATCHET
        if symbol in support:
            return SUPPORT_RATCHET
        return LIBC_ALLOW if symbol in TREE_ALLOWLIST else LIBC_RATCHET
    if family == CRT:
        return CRT_ALLOW if symbol in CRT_ALLOWLIST else CRT_RATCHET
    return STATIC_RATCHET if family == STATIC else HOST_RATCHET


def shared_findings(
    libraries: Sequence[SharedLibrary], loaded: frozenset[str], providers: Providers, names: Mapping[str, str]
) -> tuple[list[check_report.Finding], list[check_report.Finding]]:
    """Return the findings of the imports of each shared library, and the findings of the imports with no provider.

    `loaded` holds each name that a shared library of the build defines, which is no import.  A name that only a
    static library of the root defines is an import: the loader reads no archive, so it takes the name of the C
    library or of another library of the process.  A weak import that no provider gives, such as __gmon_start__ of a
    start file, gives no finding, because the loader leaves it null (the shared libraries).  Complexity: linear in the
    imports.
    """
    found: list[check_report.Finding] = []
    unknown: list[check_report.Finding] = []
    for library in libraries:
        path = f"{LIBRARY_PREFIX}{library.name}"
        for symbol, is_weak in sorted(library.imports.items()):
            if symbol in loaded or is_linker_name(symbol):
                continue
            provider = providers.owners.get(symbol)
            if provider is None:
                if not is_weak:
                    said = (
                        f"{library.name} imports {symbol}, and no provider of the build gives it: no library of the "
                        f"root or of the build, no file of the runtime of the compiler, no library of a link line, no "
                        f"library of PyTorch and no libpython.  Put the library that holds it on the link line, or "
                        f"remove the reference"
                    )
                    unknown.append(finding(path, UNKNOWN_PROVIDER, symbol, said))
                continue
            mark = shared_mark(symbol, provider.family, providers.support)
            if not mark:
                continue
            shown = named(symbol, names.get(symbol, symbol))
            said = (
                f"{library.name} imports the {provider.family} symbol {shown} of {provider.label}, outside PyTorch, "
                f"Python and the tree.  A change can only remove such an import (rule R5): call a door of the base"
            )
            found.append(finding(path, mark, symbol, said))
    return found, unknown


# ── The findings ───────────────────────────────────────────────────


def finding(path: str, kind: str, entity: str, message: str) -> check_report.Finding:
    """Return one error of the rule, with the key of its row."""
    return check_report.Finding("error", path, 0, RULE, message, kind, entity)


def class_findings(
    artifacts: Mapping[str, Artifact],
    names: Mapping[str, str],
    rows: Sequence[rule_ledger.Key],
    counted: Counter[str],
    base_archives: frozenset[str],
) -> list[check_report.Finding]:
    """Return the findings of the throws, the downcasts and the classes of the libraries (the two properties).

    `names` gives the demangled name of each name, and `rows` the keys of the rows throw and vtable in the sequence of
    their lines.  `counted` gets the count of the throws of the allocator.  A throw helper is a throw finding only in
    an archive of `base_archives`, and helper_findings() gives it in each other archive.
    """
    found: list[check_report.Finding] = []
    for archive in sorted(artifacts):
        artifact = artifacts[archive]
        path = f"{LIBRARY_PREFIX}{archive}"
        attributed = {reference.symbol for reference in artifact.references}
        for reference in artifact.references:
            if not reference.is_live:
                continue
            if reference.thrown in ALLOCATION_FAILURES or reference.symbol in ALLOCATION_HELPERS:
                counted["allocation"] += 1
                continue
            if is_throw_helper(reference.symbol) and archive not in base_archives:
                continue
            function = names[reference.function]
            thrower = names.get(reference.symbol, reference.symbol)
            found.append(
                finding(
                    path,
                    THROW,
                    admitting_text(rows, path, THROW, f"{reference.member} {function}") or function,
                    f"{archive} references {thrower} in {reference.member}, in {function}.  Something in this "
                    f"artifact throws.  An error path in this tree is std::expected or an abort, never a throw.  A "
                    f"throw that a library header makes and the tree cannot remove takes a row with its reason",
                )
            )
        for symbol in sorted(name for name in artifact.undefined if is_throw(name)):
            if symbol not in attributed:
                found.append(
                    finding(
                        path,
                        HIDDEN_THROW,
                        symbol,
                        f"{archive} references {symbol}, and no relocation names the function that holds it",
                    )
                )
        for symbol in DOWNCAST_SYMBOLS:
            if symbol in artifact.undefined:
                found.append(
                    finding(
                        path,
                        DOWNCAST,
                        symbol,
                        f"{archive} references {symbol}.  A runtime downcast got into the artifact.  This tree has no "
                        f"virtual and no dynamic_cast: dispatch is a kind enum plus static_cast",
                    )
                )
        for member, symbol in artifact.defined:
            text = names[symbol]
            # A space before the name keeps the test of the line of nm --demangle, which also finds a construction
            # vtable.
            if not any(f" {mark}" in f" {text}" for mark in CLASS_MARKS):
                continue
            subject = text.partition(CLASS_DIVIDER)[2]
            found.append(
                finding(
                    path,
                    VTABLE,
                    admitting_text(rows, path, VTABLE, subject) or subject,
                    f"{archive} holds {text} in {member}.  A polymorphic type got into the artifact.  Dispatch is a "
                    f"kind enum plus static_cast, and each virtual of the tree is in a planning document.  A class of "
                    f"a library that the tree uses by design takes a row with its reason",
                )
            )
    return found


def helper_findings(
    artifacts: Mapping[str, Artifact], base_archives: frozenset[str], names: Mapping[str, str]
) -> list[check_report.Finding]:
    """Return one finding for each live reference to a throw helper in an archive that is not of the base.

    The allocation helpers give no finding.  Each finding has the key of its archive and helper.  The ledger then
    counts the references of each archive and helper (the throw helpers).  Complexity: linear in the references.
    """
    found: list[check_report.Finding] = []
    for archive in sorted(set(artifacts) - base_archives):
        for reference in artifacts[archive].references:
            if not reference.is_live or not is_throw_helper(reference.symbol):
                continue
            if reference.symbol in ALLOCATION_HELPERS:
                continue
            found.append(
                finding(
                    f"{LIBRARY_PREFIX}{archive}",
                    HELPER_THROW,
                    reference.symbol,
                    f"{archive} references the throw helper {names.get(reference.symbol, reference.symbol)} in "
                    f"{reference.member}, in {names[reference.function]}.  A container or a view of the standard "
                    f"library throws there.  The count of each archive and helper can only fall: use a type of fixy "
                    f"or foundation",
                )
            )
    return found


def named(symbol: str, shown: str) -> str:
    """Return the demangled name of a symbol for a message, with the mangled name when the two are different."""
    return shown if shown == symbol else f"{shown} ({symbol})"


def import_message(
    archive: str, library: str, symbol: str, provider: Provider, mark: str, shown: str, used: str
) -> str:
    """Return the message of one import of a library (the marks).

    `library` is the target name of the archive, `mark` the mark of the import, `shown` its demangled name, and `used`
    names the members that reference it.
    """
    if mark == ALLOW:
        return f"{archive} uses {named(symbol, shown)} in {used}, a symbol of the allowlist of plan section 13.4"
    if mark == RATCHET:
        return (
            f"{archive} uses the libstdc++ symbol {named(symbol, shown)} in {used}, of the class {classify(symbol)}.  "
            f"A change can only remove a libstdc++ use (rule R5): use a type of fixy or foundation"
        )
    if mark in (LIBC_ALLOW, CRT_ALLOW):
        return f"{archive} uses {symbol} of {provider.label} in {used}, a symbol of the allowlist of {library}"
    if mark in COUNT_MARKS:
        source = "a call that GCC emits itself" if mark == COMPILER_RATCHET else "a function of the support library"
        if symbol in PRESENCE_CALLS:
            return (
                f"{archive} imports {symbol} of {provider.label} in {used}, {source}.  The row holds the presence of "
                f"the import in the archive, and it can only go: give the base its own {symbol}"
            )
        return (
            f"{archive} imports {symbol} of {provider.label} in {used}, {source}.  The count of the members of each "
            f"archive that import it can only fall: move the code to a routine of the base"
        )
    if mark == DOOR_RATCHET:
        door = DOORS[symbol]
        build = f" in a build kind with the word {' or '.join(door.kind_words)}" if door.kind_words else ""
        return (
            f"{archive} uses {symbol} of {provider.label} in {used}.  Decision D12 keeps that call in the C library "
            f"only in its door, the member {door.member} of lib{door.library}.a{build} (THE DOORS, rule R5).  Call "
            f"the door.  A person writes each row {DOOR_RATCHET} with its reason: the code of the call and the slice "
            f"of the plan that moves it"
        )
    return (
        f"{archive} uses the {provider.family} symbol {symbol} of {provider.label} in {used}.  A change can only "
        f"remove such a use (rule R5): call a door of fixy/os, or use a type of fixy or foundation"
    )


@dataclass(frozen=True, slots=True)
class Import:
    """One import of a static library: the archive, the name, the members that reference it, its owner and its mark.

    `provider` is None for a name that no provider gives.  `mark` is NO_ROW for such a name, for a name of a sanitizer
    runtime and for a call of the calls of the compiler, which have no row (the marks).
    """

    archive: str
    symbol: str
    members: frozenset[str]
    provider: Provider | None
    mark: str


def imports_of(
    artifacts: Mapping[str, Artifact], targets: Mapping[str, str], providers: Providers, kind: str = ""
) -> list[Import]:
    """Return each import of each archive of `targets`, with its owner and its mark (the providers, the marks).

    `targets` gives the target name of each archive, and `kind` is the build kind.  A name that an archive of
    `artifacts` exports is no import.  Complexity: linear in the undefined names of the archives.
    """
    tree = frozenset().union(*(artifact.exported for artifact in artifacts.values()))
    found: list[Import] = []
    for archive in sorted(targets):
        for symbol, members in sorted(artifacts[archive].undefined.items()):
            if symbol in tree or is_linker_name(symbol):
                continue
            provider = providers.owners.get(symbol)
            if provider is None or provider.family == SANITIZER:
                found.append(Import(archive, symbol, members, provider, NO_ROW))
                continue
            mark = mark_for(targets[archive], symbol, provider.family, providers.support, members, kind)
            found.append(Import(archive, symbol, members, provider, mark))
    return found


def import_findings(
    imports: Sequence[Import], targets: Mapping[str, str], names: Mapping[str, str], build_shown: str
) -> tuple[list[check_report.Finding], list[check_report.Finding]]:
    """Return the findings of the imports of each library, and the findings of the imports with no provider.

    `imports` are the imports of imports_of(), and `targets` gives the target name of each archive.  An import of a
    sanitizer runtime gives no finding (the marks).  An import whose row holds the count of its members
    (is_member_count()) gives one finding for each member that imports it, so the ledger counts the members.  Each
    other import gives one finding, so its row holds its presence (the calls of the compiler).  Complexity: linear in
    the imports and their members.
    """
    write = f"Write the ledger again: `python3 utils/bin/guard write --rule {RULE} --build-dir {build_shown}`"
    found: list[check_report.Finding] = []
    unknown: list[check_report.Finding] = []
    for item in imports:
        path = f"{LIBRARY_PREFIX}{item.archive}"
        used = build_census.names_text(item.members)
        if item.provider is None:
            said = (
                f"{item.archive} references {item.symbol} in {used}, and no provider of the build gives it: no "
                f"library of the root, no file of the runtime of the compiler and no library of a link line.  Put the "
                f"library that holds it on the link line, or remove the reference"
            )
            unknown.append(finding(path, UNKNOWN_PROVIDER, item.symbol, said))
            continue
        if not item.mark:
            continue
        if is_member_count(item.mark, item.symbol):
            for member in sorted(item.members):
                said = import_message(
                    item.archive,
                    targets[item.archive],
                    item.symbol,
                    item.provider,
                    item.mark,
                    names[item.symbol],
                    member,
                )
                found.append(finding(path, item.mark, item.symbol, said))
            continue
        said = import_message(
            item.archive, targets[item.archive], item.symbol, item.provider, item.mark, names[item.symbol], used
        )
        if item.mark in ALLOW_MARKS:
            said = f"{said}.  {write}"
        found.append(finding(path, item.mark, item.symbol, said))
    return found, unknown


def hidden_findings(
    artifacts: Mapping[str, Artifact], imports: Sequence[Import], support: frozenset[str], names: Mapping[str, str]
) -> list[check_report.Finding]:
    """Return an error for each hidden import and for each member with no section in an archive with sections.

    The hidden imports give the rule.  An import with no mark, of a sanitizer runtime or with no provider, gives no
    such finding.  Complexity: linear in the imports and the members.
    """
    found: list[check_report.Finding] = []
    for archive in sorted(artifacts):
        artifact = artifacts[archive]
        if artifact.sectioned and artifact.sectionless:
            found.append(
                check_report.Finding(
                    "error",
                    f"{LIBRARY_PREFIX}{archive}",
                    0,
                    RULE,
                    f"{archive} has {artifact.sectioned} members with the section of the quarantine plugin, and no "
                    f"such section in {build_census.names_text(artifact.sectionless)}.  The rule cannot explain the "
                    f"imports of such a member: compile it again with the plugin",
                )
            )
    for item in imports:
        artifact = artifacts[item.archive]
        if not item.mark or not artifact.sectioned or item.symbol in COMPILER_MADE or item.symbol in support:
            continue
        members = artifact.hidden.get(item.symbol, frozenset()) & item.members
        if members:
            found.append(
                finding(
                    f"{LIBRARY_PREFIX}{item.archive}",
                    HIDDEN_IMPORT,
                    item.symbol,
                    f"{item.archive} imports {named(item.symbol, names.get(item.symbol, item.symbol))} in "
                    f"{build_census.names_text(members)}, and no record of the library code of the member connects "
                    f"to it.  The rule cannot give the import a line of the source.  A data table of the tree that "
                    f"names the symbol has no record: name the symbol in code, or remove the table.  `objdump -dr` of "
                    f"the member shows the reference",
                )
            )
    return found


def symbol_classes(symbols: Sequence[check_report.Finding]) -> str:
    """Return the count of each mark of the imports of each library, and the classes of its libstdc++ ratchet symbols."""
    texts: list[str] = []
    for path in sorted({item.path for item in symbols}):
        marks = Counter(item.kind for item in symbols if item.path == path)
        classes = Counter(classify(item.entity) for item in symbols if item.path == path and item.kind == RATCHET)
        shown = ", ".join(f"{name} {classes[name]}" for name in CLASSES if classes[name]) or "none"
        counted = ", ".join(f"{marks[mark]} {mark}" for mark in MARKS if marks[mark] and mark != RATCHET)
        texts.append(
            f"{path.removeprefix(LIBRARY_PREFIX)} {marks[RATCHET]} ratchet ({shown})"
            + (f", {counted}" if counted else "")
        )
    return "; ".join(texts) or "none"


def examine(rule: rule_registry.Rule, context: runner.ElfContext) -> one_set.Inspection:
    """Read the libraries of the build, and judge their findings against the set of the ledger (the verdict).

    Raises:
        runner.NotApplicable: If the rule does not apply to the build (not applicable)
        runner.BuildError: If the build cannot be read
    """
    # A build with no build kind does not apply, also when its ledger cannot be read (not applicable).
    context.kind()
    ledger = one_set.read_ledger(rule, context.root)
    if isinstance(ledger, one_set.Inspection):
        return ledger
    artifacts, targets, base_archives = read_libraries(context)
    linked = shared_artifacts(context)
    shared = [read_shared(item.path) for item in linked]
    torch_text, python_text = context.cache_value(TORCH_ENTRY), context.cache_value(PYTHON_ENTRY)
    has_module = any(item.target_type == runner.MODULE_LIBRARY for item in linked)
    providers = providers_of(
        context.compiler(),
        context.link_libraries(),
        Path(torch_text) if torch_text else None,
        Path(python_text) if python_text and has_module else None,
    )
    wanted = {reference.function for artifact in artifacts.values() for reference in artifact.references}
    wanted |= {reference.symbol for artifact in artifacts.values() for reference in artifact.references}
    wanted |= {symbol for artifact in artifacts.values() for _, symbol in artifact.defined}
    wanted |= {symbol for artifact in artifacts.values() for symbol in artifact.undefined}
    wanted |= {symbol for library in shared for symbol in library.imports}
    ordered = sorted(wanted)
    try:
        names = dict(zip(ordered, elf.demangle(ordered), strict=True))
    except elf.ElfError as problem:
        raise runner.BuildError(str(problem)) from None
    admit_rows = [key for key, _ in sorted(ledger.admits().items(), key=lambda item: item[1].line)]
    counted: Counter[str] = Counter()
    classes = class_findings(artifacts, names, admit_rows, counted, base_archives)
    listed = imports_of(artifacts, targets, providers, context.kind())
    imports, unknown = import_findings(listed, targets, names, context.build_shown())
    hidden = hidden_findings(artifacts, listed, providers.support, names)
    helpers = helper_findings(artifacts, base_archives, names)
    loaded = frozenset().union(*(item.exported for item in shared))
    shared_imports, shared_unknown = shared_findings(shared, loaded, providers, names)
    programs, made, linked_calls = linked_findings(context)
    checked = sum(item.kind == CHECKED_IMPORT for item in linked_calls)
    symbols = [*imports, *helpers, *shared_imports]
    verdict = rule_ledger.compare(rule, ledger, [*classes, *symbols])
    summary = (
        f"{RULE}: {len(artifacts)} libraries ({sum(item.symbols for item in artifacts.values())} symbols, "
        f"{counted['allocation']} throws of the allocator, {len(helpers)} references to throw helpers outside the "
        f"base), {len(imports)} imports: {symbol_classes(imports)}, {len(hidden)} hidden imports, {len(shared)} shared "
        f"libraries with {len(shared_imports)} imports outside PyTorch, Python and the tree, judged against the set of "
        f"the ledger, {programs} programs with {checked} checked memory calls, {made} linked artifacts with "
        f"{len(linked_calls) - checked} memory functions outside of the base"
    )
    return one_set.Inspection(
        (*row_problems(ledger), *unknown, *shared_unknown, *hidden, *linked_calls, *verdict),
        ledger,
        Counter(rule_ledger.key_of(item) for item in symbols),
        summary,
    )


def findings(context: runner.ElfContext) -> list[check_report.Finding]:
    """Give the findings of the libraries of the build, judged against the ledger in the tree of the context."""
    return list(examine(rule_ledger.rule_of(RULE), context).findings)


# ── The run and the write ──────────────────────────────────────────


def judge(rule: rule_registry.Rule, context: runner.ElfContext) -> list[check_report.Finding]:
    """Return the findings of the build judged against the ledger in the tree of the context (the verdict).

    Raises:
        runner.NotApplicable: If the rule does not apply to the build
        runner.BuildError: If the build cannot be read
    """
    return list(examine(rule, context).findings)


def run(rule: rule_registry.Rule, context: runner.ElfContext, warnings_dir: Path | None) -> int:
    """Run the rule on the build, and write its findings and its summary (assay.guard.engines.elf.one_set).

    Returns:
        0 with no error, 1 with an error, SKIPPED when the rule does not apply
    """
    return one_set.run_inspection(RULE, lambda: examine(rule, context), warnings_dir)


# The rows that a write refuses with no --raise: a new import with a ratchet mark and a risen count of a throw helper.
# Then the reasons for --raise, and the rows door-ratchet that only a person writes (the write).
WRITE_POLICY = one_set.WritePolicy(
    row_problems,
    (*RATCHET_MARKS, HELPER_THROW),
    RAISE_REASONS,
    f"a person writes each row throw or vtable of {RULE} with its reason",
    "rows of imports and throw helpers",
    (DOOR_RATCHET,),
    "its reason: the code that makes the call outside its door, and the slice of the plan that moves the call",
    kept_rows=kept_rows,
)
# The write of the import rows of the build into the set (the write, assay.guard.engines.elf.one_set).
write = one_set.writer(examine, WRITE_POLICY)
