# cmake/CrucibleBpf.cmake — the compile and the embed of the BPF programs of
# the crucible_perf library.  The module gives one option and one function:
#
#   option       CRUCIBLE_HAVE_BPF       (ON by default, then the result of the discovery)
#   function     crucible_bpf_program(<name> <source> [EXTRA_FLAGS <flag>...])
#
# Each call of crucible_bpf_program(NAME source.bpf.c):
#   1. Compiles `source.bpf.c` with the patched GCC of the BPF target into
#      NAME.bpf.o.
#   2. Writes the embed unit, which embeds the bytes of the object with
#      #embed.  The embed unit defines the function
#          crucible::perf::detail::ObjectBytes <name>_bpf_object() noexcept;
#      which include/crucible/perf/detail/BpfObjects.h declares.  The
#      facade of the program passes its result to the loader.
#   3. Appends the embed unit to the global property
#      CRUCIBLE_BPF_EMBED_SOURCES.  After all crucible_bpf_program()
#      calls finish, the parent CMakeLists pulls that property and
#      adds it to the crucible target's source list.
#
# The discovery runs at the load of the module.  It needs libbpf and the
# BPF compiler.  The programs include the headers of libbpf for BPF code, such
# as bpf_helpers.h, and only the tests that compare with libbpf link it.  `python3 utils/bin/setup gcc PREFIX --target
# bpf-unknown-none` builds the compiler PREFIX/usr/bin/bpf-unknown-none-gcc-16p
# (the cross compiler of utils/assay/setup/gcc.py).  The order of the prefix:
#   1. CRUCIBLE_GCC16_BPF_PREFIX, the install prefix of the BPF compiler
#   2. $HOME/.local/gcc16-patched-bpf-p14, the install of the fourteen
#      patches.
# The patch 0014 of utils/toolchain/gcc/patches maps the file names of the
# BTF line information through -fdebug-prefix-map.  The probe
# cmake/probes/bpf_line_prefix_map.c compiles with the BPF compiler at each
# configure, and the configure stops when the object holds the source root.
# With CRUCIBLE_HAVE_BPF ON, a missing part stops the configure with the
# command that installs it, so no build turns the BPF programs off in silence.
# With CRUCIBLE_HAVE_BPF OFF, as the preset no-bpf and the presets of aarch64
# ask, the module runs no discovery and crucible_bpf_program() becomes a
# no-op.  A consumer puts each call of a facade load, such as
# load_sense_hub(), in an arm of
# `#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF`, and the Senses
# aggregate then attaches nothing.
#
# The module compiles N programs into the production crucible library,
# so Vigil, Cipher and runtime observation can consume them.

# The pool of each BPF compile.
include("${CMAKE_CURRENT_LIST_DIR}/JobPools.cmake")

# CRUCIBLE_HAVE_BPF is the request of the configure: ON builds the BPF
# programs and stops the configure when a part is missing, and OFF builds
# none, as the preset no-bpf asks.  The module never changes the request.
# An earlier form of the module wrote the result of its discovery into the
# entry, with the help text "eBPF substrate available", so a cache can still
# hold an OFF that no one asked for.  Such an entry goes, and the option gives
# ON again.  A value from the command line or from a preset has the help text
# of the command line, and it stays.
get_property(_crucible_bpf_help CACHE CRUCIBLE_HAVE_BPF PROPERTY HELPSTRING)
if (_crucible_bpf_help STREQUAL "eBPF substrate available")
  unset(CRUCIBLE_HAVE_BPF CACHE)
endif()
option(CRUCIBLE_HAVE_BPF
  "Compile + embed eBPF programs into the crucible static library" ON)

# Stop the configure when the BPF compiler does not have the patch 0014: the
# line information of the object of the probe must name the probe through
# the map of the source root.  The probe reads no header.  Its object goes in
# CMakeFiles of the build directory, and the function removes it.  Only the
# process of the probe reads it, so the configure names it as its input.
function(_crucible_probe_bpf_line_prefix_map compiler)
  set(probe "${CMAKE_SOURCE_DIR}/cmake/probes/bpf_line_prefix_map.c")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${probe}")
  set(object "${CMAKE_BINARY_DIR}/CMakeFiles/bpf_line_prefix_map.o")
  execute_process(
    COMMAND "${compiler}" -O2 -gbtf -mcpu=v3 "-fdebug-prefix-map=${CMAKE_SOURCE_DIR}=." -c "${probe}" -o "${object}"
    RESULT_VARIABLE exit_code
    ERROR_VARIABLE diagnostics
    OUTPUT_QUIET)
  if (NOT exit_code EQUAL 0)
    message(FATAL_ERROR "crucible: the BPF compiler ${compiler} does not compile the probe ${probe}.  It gave the "
                        "exit status '${exit_code}' and this output:\n${diagnostics}")
  endif()
  file(STRINGS "${object}" names REGEX "bpf_line_prefix_map\\.c")
  file(REMOVE "${object}")
  if (NOT "./cmake/probes/bpf_line_prefix_map.c" IN_LIST names)
    message(FATAL_ERROR "crucible: the BPF compiler ${compiler} does not have the patch 0014 of "
                        "utils/toolchain/gcc/patches.  The object of the probe names it as '${names}', and not as "
                        "'./cmake/probes/bpf_line_prefix_map.c'.  Build the BPF compiler again with `python3 "
                        "utils/bin/setup gcc PREFIX --target bpf-unknown-none`.")
  endif()
endfunction()

if (CRUCIBLE_HAVE_BPF)
  find_package(PkgConfig QUIET)
  if (PkgConfig_FOUND)
    pkg_check_modules(LIBBPF QUIET IMPORTED_TARGET libbpf)
  endif()

  if(DEFINED ENV{CRUCIBLE_GCC16_BPF_PREFIX} AND NOT "$ENV{CRUCIBLE_GCC16_BPF_PREFIX}" STREQUAL "")
    set(_crucible_bpf_prefix "$ENV{CRUCIBLE_GCC16_BPF_PREFIX}")
  else()
    set(_crucible_bpf_prefix "$ENV{HOME}/.local/gcc16-patched-bpf-p14")
  endif()
  set(CRUCIBLE_BPF_COMPILER "${_crucible_bpf_prefix}/usr/bin/bpf-unknown-none-gcc-16p")

  set(_crucible_bpf_missing "")
  if (NOT LIBBPF_FOUND)
    string(APPEND _crucible_bpf_missing "  libbpf: pkg-config finds no libbpf.\n")
  endif()
  if (NOT EXISTS "${CRUCIBLE_BPF_COMPILER}")
    string(APPEND _crucible_bpf_missing
      "  the BPF compiler: ${CRUCIBLE_BPF_COMPILER} is not there.  Build it with `python3 utils/bin/setup gcc "
      "PREFIX --target bpf-unknown-none`, and set CRUCIBLE_GCC16_BPF_PREFIX to PREFIX.\n")
  endif()
  if (NOT _crucible_bpf_missing STREQUAL "")
    message(FATAL_ERROR
      "crucible: CRUCIBLE_HAVE_BPF is ON, and these parts of the BPF programs are missing:\n"
      "${_crucible_bpf_missing}"
      "Install them, or configure with the preset no-bpf (-DCRUCIBLE_HAVE_BPF=OFF) for a build with no BPF "
      "program.")
  endif()
  _crucible_probe_bpf_line_prefix_map("${CRUCIBLE_BPF_COMPILER}")
  message(STATUS "crucible: eBPF substrate ENABLED (libbpf ${LIBBPF_VERSION}, ${CRUCIBLE_BPF_COMPILER})")
endif()

if (CRUCIBLE_HAVE_BPF)
  # BPF CO-RE headers (libbpf's bpf_helpers.h, vmlinux.h) use
  # __TARGET_ARCH_* to select the per-arch pt_regs layout and syscall
  # conventions.  Hardcoding x86 silently miscompiles on aarch64
  # (register layout differs; argument extraction from pt_regs reads
  # the wrong fields).  An architecture with no such arm stops the
  # configure rather than generate broken bytecode.
  if (CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set(_CRUCIBLE_BPF_ARCH_DEFINE "-D__TARGET_ARCH_x86")
  elseif (CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    set(_CRUCIBLE_BPF_ARCH_DEFINE "-D__TARGET_ARCH_arm64")
  else()
    message(FATAL_ERROR
      "crucible: CRUCIBLE_HAVE_BPF is ON, and the BPF programs have no arm for the processor "
      "${CMAKE_SYSTEM_PROCESSOR}.  Configure with -DCRUCIBLE_HAVE_BPF=OFF.")
  endif()
endif()

# Initialise the global accumulator that each crucible_bpf_program()
# call appends to.  The parent CMakeLists.txt pulls this property
# after all crucible_bpf_program() invocations and feeds it into the
# crucible target's source list.
#
# ─── Ordering footgun (read this before adding a new program) ──────
#
# The accumulator is read once — by the parent CMakeLists.txt at the
# `add_library(crucible_perf STATIC ${_CRUCIBLE_BPF_EMBED_SOURCES})`
# call site.  CMake captures the source list by value at that moment.
# If `crucible_bpf_program(<new_name> ...)` is called after that
# add_library line, the new embed source will be silently dropped
# from the static library — the BPF program will compile cleanly,
# the .o will be embedded, but the userspace loader will get a link
# error for `<new_name>_bpf_object`.
#
# Discipline: all `crucible_bpf_program(...)` calls must appear in
# the root CMakeLists.txt before the `add_library(crucible_perf ...)`
# block.  Adding a new program is a two-line edit at the existing
# call-site cluster, not a separate per-subdirectory wiring.
set_property(GLOBAL PROPERTY CRUCIBLE_BPF_EMBED_SOURCES "")

# crucible_bpf_program(<name> <source> [EXTRA_FLAGS <flag>...])
#
# Compiles <source> (a .bpf.c file path relative to CMAKE_SOURCE_DIR)
# to BPF bytecode and embeds it as a const array.  BPF programs may
# live under any subsystem-owned `include/crucible/*/bpf/` directory;
# the compile command includes both that source directory and the shared
# perf BPF directory so existing common.h/vmlinux.h consumers keep working
# without forcing every networking program into perf/.
#
# Optional EXTRA_FLAGS <flag>... — additional compiler flags to pass at
# BPF compile time.  Used when a BPF program has a build-time switch
# (e.g. SenseHub v2's `-DCRUCIBLE_SENSE_HUB_EXTENDED=1` selecting
# 256-counter / 64-gauge debug hub vs the 128/32 default).  The same
# definitions must also be applied to the userspace facade TU via
# `target_compile_definitions(crucible_perf PRIVATE ...)` — the
# wire-contract `meta` map's `layout_hash` gates a runtime mismatch
# but compile-time agreement is the primary discipline.
#
# The embed unit defines `<name>_bpf_object()`, which gives the bytes of the
# object as an ObjectBytes of include/crucible/perf/detail/BpfObjects.h.  That
# header declares the function of each program, and the facade passes its
# result to the loader of include/crucible/perf/detail/BpfHub.h.
function(crucible_bpf_program name source)
  if (NOT CRUCIBLE_HAVE_BPF)
    return()
  endif()

  cmake_parse_arguments(_CBP "" "" "EXTRA_FLAGS" ${ARGN})

  set(_BPF_COMMON_DIR   "${CMAKE_SOURCE_DIR}/include/crucible/perf/bpf")
  set(_BPF_SRC          "${CMAKE_SOURCE_DIR}/${source}")
  get_filename_component(_BPF_SRC_DIR "${_BPF_SRC}" DIRECTORY)
  set(_BPF_OBJ          "${CMAKE_CURRENT_BINARY_DIR}/${name}.bpf.o")
  set(_BPF_DEPFILE      "${CMAKE_CURRENT_BINARY_DIR}/${name}.bpf.d")
  set(_BPF_EMBED_C      "${CMAKE_CURRENT_BINARY_DIR}/${name}_bpf_bytecode.c")

  # The compile uses the patched GCC of the BPF target (the discovery).
  # -O2: the verifier refuses a large program that has no optimization.
  # -gbtf: the compile writes the BTF of the program, and -mco-re writes the
  # CO-RE relocations of each field read of a record with the attribute
  # preserve_access_index.  The header vmlinux.h gives each kernel record
  # that attribute (`loop derive vmlinux`).  -mcpu=v3: the instruction set
  # v3 needs Linux 5.1, and v4 needs Linux 6.6.  minimum_kernel() of the
  # tree is 5.6, so the compile takes v3.  -std=gnu17: vmlinux.h declares
  # the enumerators false and true, and C23 makes both names keywords.
  #
  # The line information of the BTF names the file of each source line.
  # -fdebug-prefix-map changes the source root in those names to ".", so the
  # same command gives the same object in each checkout.  The BPF compiler
  # applies the map to those names with the patch 0014 of
  # utils/toolchain/gcc/patches (the probe of the discovery).
  #
  # -MD -MF writes the depfile of the compile, and DEPFILE gives that file to
  # the generator.  The depfile names each header that the compile reads,
  # also common.h, vmlinux.h and the libbpf headers.
  # Ninja moves the list into its dependency log, so an edit of a header
  # compiles the object again.  The rule build-graph
  # (utils/assay/guard/engines/buildsys/build_graph.py) holds this for each
  # object that a custom command compiles.  The compile also depends on the
  # driver, so a new install of the BPF compiler compiles each object again.
  #
  # The kernel compiles with -fms-extensions, so vmlinux.h has members such
  # as `struct ns_tree;` that put the fields of a named struct in place.
  # -Werror makes each warning stop the build.
  #
  # The compile is in the Ninja pool of the compiles (cmake/JobPools.cmake).
  # The rule build-graph refuses a custom command that compiles an object and
  # is not in that pool.
  #
  # The compile reads no file that a target of the build writes.  It reads
  # its source and the headers that its depfile names.  So the command takes
  # DEPENDS_EXPLICIT_ONLY.  Without it, the Ninja generator makes the command
  # wait for each library that its target links, also libfoundation.a.  Each
  # object of a target that links crucible waits for these commands.  In an
  # edit build, each such compile then starts after the archive of
  # foundation, approximately 2 s after the start.
  add_custom_command(
    OUTPUT  ${_BPF_OBJ}
    COMMAND ${CRUCIBLE_BPF_COMPILER}
            -std=gnu17
            ${_CRUCIBLE_BPF_ARCH_DEFINE}
            ${_CBP_EXTRA_FLAGS}
            -I${_BPF_SRC_DIR}
            -I${_BPF_COMMON_DIR}
            -O2 -gbtf -mco-re -mcpu=v3
            -fdebug-prefix-map=${CMAKE_SOURCE_DIR}=.
            -fms-extensions
            -Wall -Werror -Wno-unused-function
            -MD -MF ${_BPF_DEPFILE}
            -c ${_BPF_SRC}
            -o ${_BPF_OBJ}
    DEPENDS ${_BPF_SRC} ${CRUCIBLE_BPF_COMPILER}
    DEPENDS_EXPLICIT_ONLY
    DEPFILE ${_BPF_DEPFILE}
    JOB_POOL ${CRUCIBLE_COMPILE_POOL}
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    VERBATIM
    COMMENT "Compiling BPF ${source} → ${name}.bpf.o")

  # The embed unit defines the function <name>_bpf_object that
  # include/crucible/perf/detail/BpfObjects.h declares.  The function gives
  # the bytes of the object as a View.  The bytes are a C array of internal
  # linkage, because #embed gives the size of an array and of no container of
  # the base, so the unit holds them in an opt-out region of the class ABI.
  # The array is constexpr, so the compiler puts it in .rodata and not in
  # writable .data.  The array has the alignment 8, because the instructions
  # of a program are 8-byte words.  #embed gives the bytes of the object, and the dependency file
  # of the compile names the object.  ccache 4.12 hashes no file that #embed
  # names, so a changed object would get a hit on the stale bytes.  The
  # string ccache:disable in the first comment of the unit makes ccache run
  # the compiler with no cache.
  #
  # The configure step writes the unit, and it writes the file again only
  # when its content changes.  The unit keeps the suffix .c, which is its
  # path in the ledger of the rule quarantine, and it compiles as C++.
  # OBJECT_DEPENDS makes its compile wait for the object.
  file(CONFIGURE OUTPUT ${_BPF_EMBED_C} @ONLY CONTENT
"// The embed unit of the BPF object @name@.bpf.o.  cmake/CrucibleBpf.cmake writes it.
// ccache:disable, because ccache hashes no file that #embed names.
#include <crucible/perf/detail/BpfObjects.h>
#include <foundation/Quarantine.h>

namespace crucible::perf::detail {

CRUCIBLE_I_KNOW_WHAT_IM_DOING(\"ABI[embedded-object-bytes]: #embed gives the bytes of a BPF object as a C array of its own size\")

namespace {

alignas(8) constexpr unsigned char object_bytes[] = {
#embed \"@name@.bpf.o\"
};

}  // namespace

ObjectBytes @name@_bpf_object() noexcept {
    return ::fixy::mint_foreign_view(object_bytes, ::fixy::ElementCount{sizeof(object_bytes)});
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible::perf::detail
")
  set_source_files_properties(${_BPF_EMBED_C} PROPERTIES
    LANGUAGE CXX
    OBJECT_DEPENDS ${_BPF_OBJ})

  set_property(GLOBAL APPEND PROPERTY CRUCIBLE_BPF_EMBED_SOURCES
    ${_BPF_EMBED_C})
endfunction()
