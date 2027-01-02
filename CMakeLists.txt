cmake_minimum_required(VERSION 3.27)

# The tree configures, builds and tests only with the CMake and the ctest that
# the rows of cmake of utils/pins.txt pin.  A configure with a CMake of another
# version stops here, before CMake tests the compiler.  A CMake with no patch of
# utils/toolchain/cmake/patches/ gives a warning.  A change of the pin table or
# of a patch makes the next build configure again (cmake/CMakePin.cmake).
include(cmake/CMakePin.cmake)
set(CRUCIBLE_CMAKE_PIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/utils/pins.txt")
file(GLOB CRUCIBLE_CMAKE_PATCHES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/utils/toolchain/cmake/patches/*.patch")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CRUCIBLE_CMAKE_PIN_FILE}" ${CRUCIBLE_CMAKE_PATCHES})
crucible_cmake_pin_problem("${CRUCIBLE_CMAKE_PIN_FILE}" "${CMAKE_VERSION}" CRUCIBLE_CMAKE_PIN_PROBLEM)
if(NOT CRUCIBLE_CMAKE_PIN_PROBLEM STREQUAL "")
  message(FATAL_ERROR "${CRUCIBLE_CMAKE_PIN_PROBLEM}")
endif()
crucible_cmake_build_problem("${CRUCIBLE_CMAKE_PATCHES}" "${CMAKE_COMMAND}" CRUCIBLE_CMAKE_BUILD_PROBLEM)
if(NOT CRUCIBLE_CMAKE_BUILD_PROBLEM STREQUAL "")
  message(WARNING "${CRUCIBLE_CMAKE_BUILD_PROBLEM}")
endif()

# The time of the configure.  The deferred call runs after the last line of
# this file, before CMake writes build.ninja.  It writes the start and the end
# of the configure to configure-time.txt, and the time of build.ninja gives
# the end of the generate step (utils/assay/loop/history.py, configure_time).
string(TIMESTAMP CRUCIBLE_CONFIGURE_START "%s.%f" UTC)
function(crucible_write_configure_time)
  string(TIMESTAMP _crucible_configure_end "%s.%f" UTC)
  file(WRITE "${CMAKE_BINARY_DIR}/configure-time.txt" "${CRUCIBLE_CONFIGURE_START} ${_crucible_configure_end}\n")
endfunction()
cmake_language(DEFER CALL crucible_write_configure_time)

# The ccache launcher: cmake/Ccache.cmake.  The second half runs after the
# probe of the compiler, because it hashes the compiler that ccache runs.
include(cmake/Ccache.cmake)
crucible_ccache_before_project()

project(crucible LANGUAGES CXX)

# The CMake file API writes the code model, the cache, the CMake files and the
# toolchains of each configure as JSON in .cmake/api/v1/reply.  Each module of
# utils/assay reads them through assay.readers.cmake, and no module reads
# CMakeCache.txt.  The rule no-ffast-math reads the link line of each target
# from the code model, because the compile database holds no link flag.  The
# command is the reason for the CMake 3.27 minimum.
cmake_file_api(QUERY API_VERSION 1 CODEMODEL 2 CACHE 2 CMAKEFILES 1 TOOLCHAINS 1)

# No compile of the tree tracks the locations of variables for a debugger.
# The pass takes about one fifth of the compile time of a heavy test unit, and
# no tool of the tree reads a variable location.  The line table stays, so the
# reports of the sanitizers still give each file and line.  The flags do not change the machine code.  The call comes before the
# first target, so each target of each directory takes the flags.
add_compile_options(-fno-var-tracking -fno-var-tracking-assignments)

# No unit of the tree throws an exception or reads the type of an object at
# run time, so each C++ unit compiles with no exceptions and no RTTI.  Then
# no unit holds a landing pad, and no library holds a typeinfo or a call of
# the unwinder.  A unit that includes the headers of PyTorch keeps both,
# because PyTorch raises c10::Error through its API: the target
# crucible_torch_headers of vessel/torch/CMakeLists.txt gives -fexceptions and
# -frtti, and the later flag wins.  A test that stands for such a unit gives
# them itself, such as test_core_window_stack_raise, and so does a bench whose
# pinned reference raises (RAISES of crucible_bench_reference of
# bench/CMakeLists.txt).  The test
# vessel_inline_copies refuses an inline copy at that boundary that can unwind
# in two ways.
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions;-fno-rtti>")

# The compiler must have each fix in utils/toolchain/gcc/patches.  A configure
# without cmake/Toolchain-gcc16.cmake takes the compiler that CMake finds,
# for example the stock Fedora GCC 16.2.1 behind /usr/lib64/ccache/c++,
# which lacks the fixes.  So every configure asks for the answer of the probes
# here, and a ccache link is probed through the compiler that ccache runs.  The
# build directory keeps a pass until the compiler or a probe changes.
include(cmake/PatchedGccProbe.cmake)
crucible_real_compiler("${CMAKE_CXX_COMPILER}" CRUCIBLE_REAL_CXX)
crucible_patched_gcc_problem("${CRUCIBLE_REAL_CXX}" CRUCIBLE_GCC_PROBLEM)
if(NOT CRUCIBLE_GCC_PROBLEM STREQUAL "")
  message(FATAL_ERROR "${CRUCIBLE_GCC_PROBLEM}")
endif()

crucible_ccache_after_project()
crucible_relocatable_objects()

# The hardware tier of this host (cmake/HostTier.cmake).  A compiler that does
# not resolve the native target, such as a cross compiler, gives no tier, and
# the configure continues.  The PGO block below stops with the reason.
include(cmake/HostTier.cmake)
crucible_host_tier(_crucible_host_tier CRUCIBLE_HOST_TARGET_HELP CRUCIBLE_HOST_TIER_PROBLEM)
set(CRUCIBLE_HOST_TIER "${_crucible_host_tier}" CACHE INTERNAL
  "The hardware tier of this host, or empty when the compiler does not resolve the native target")

# ═══════════════════════════════════════════════════════════════
# Profile-guided optimization: CRUCIBLE_PGO = off | generate | use
#
# One tree, one profile for each hardware tier, and no flag that names
# the hardware.  The tier is the name the compiler resolves native to
# (x86: znver5, sapphirerapids; aarch64: the -mcpu=native name).  A
# Zen 5 host and a Sapphire Rapids host collect and consume their own
# profile from the same commands.  The profile directory is
#
#     ${CRUCIBLE_PGO_DIR}/gcc-<major>.<minor>/<tier>/
#
# generate  Instruments every target that links crucible_dialect.  A
#           bench writes its counters into the profile directory when
#           it exits.  `loop pgo` (utils/assay/loop/pgo.py) drives this mode
#           from configure to the COLLECTION record.
#
# use       Reads the counters.  The profile must exist for this tier,
#           and its TARGET record must be equal to what this
#           configuration would write, or configuration stops.  A
#           function whose control flow changed after collection stops
#           the build with -Wcoverage-mismatch.  That is the GCC
#           default and it is correct: a build that claims a profile it
#           cannot apply is not a PGO build.  Collect again.
#
#           Every TU carries CRUCIBLE_PGO_PROFILE, the tier, time,
#           commit and tree state of the profile it was built with, and
#           the benches print it.  A binary can say which profile made
#           it.  A new collection changes the stamp, so every TU
#           recompiles against the new counters instead of only the
#           objects something else made stale.
#
#           CRUCIBLE_PGO_STRICT=ON adds the two release conditions: the
#           profile was collected at HEAD, from a clean tree.  A release
#           artifact is built with it, and the profile directory is
#           archived next to the artifact, because the counters are the
#           input that makes the binary what it is.
#
# This block sits at the head of the file because it clears the
# compiler launcher, and a target reads that variable when it is
# created.  ccache with base_dir rewrites the source path to a
# relative form, GCC folds the source path into every function's
# lineno checksum, and the rewrite is not the same when -fprofile-use
# is on the line.  The use build then reports "source locations have
# changed" for functions nobody touched.  Measured on this tree: the
# same compile without the launcher reports none.  A PGO build runs
# the compiler without ccache.  The build launcher of
# cmake/BuildLauncher.cmake still runs in front of the compiler, and it
# gives the compiler its command unchanged.  The flags this block computes are applied
# to crucible_dialect next to its other C++26 options.
#
# The generate build and the use build have different build
# directories.  GCC keys each counter file by the object path, so
# -fprofile-prefix-path strips each build's own root from that path.
# Without it the use build looks for keys the generate build never
# wrote.
#
# -fprofile-update=atomic, because the benches are threaded and a torn
# counter is an incorrect branch probability.  -fprofile-partial-
# training, because the profile comes from the bench suite: a function
# the suite did not run is optimized as usual, not shrunk as cold.
# -Wno-missing-profile for the same reason, because CRUCIBLE_WERROR
# would stop every test TU that has no counters.
#
# crucible_perf links crucible_dialect through foundation, so the profile
# covers it as it covers every other target.
# ═══════════════════════════════════════════════════════════════
set(CRUCIBLE_PGO "off" CACHE STRING "Profile-guided optimization: off, generate or use")
set_property(CACHE CRUCIBLE_PGO PROPERTY STRINGS off generate use)
set(CRUCIBLE_PGO_DIR "${CMAKE_SOURCE_DIR}/pgo" CACHE PATH
  "Root of the profile directories, one for each compiler version and hardware tier")
option(CRUCIBLE_PGO_STRICT
  "With CRUCIBLE_PGO=use: the profile must be collected at HEAD from a clean tree" OFF)
set(_CRUCIBLE_PGO_COMPILE_FLAGS)
set(_CRUCIBLE_PGO_LINK_FLAGS)
set(_CRUCIBLE_PGO_COMPILE_DEFINITIONS)

if(NOT CRUCIBLE_PGO STREQUAL "off")
  if(NOT CRUCIBLE_PGO MATCHES "^(generate|use)$")
    message(FATAL_ERROR "CRUCIBLE_PGO is '${CRUCIBLE_PGO}'. The values are off, generate and use.")
  endif()
  if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    message(FATAL_ERROR "PGO is wired for GCC. The compiler is ${CMAKE_CXX_COMPILER_ID}.")
  endif()
  if(CMAKE_CXX_COMPILER_LAUNCHER)
    message(STATUS "PGO: the compiler launcher (${CMAKE_CXX_COMPILER_LAUNCHER}) is not used for this build")
  endif()
  set(CMAKE_CXX_COMPILER_LAUNCHER "")
  set(CMAKE_C_COMPILER_LAUNCHER "")

  # The tier is the name the compiler gives the silicon of this host.
  if(CRUCIBLE_HOST_TIER STREQUAL "")
    message(FATAL_ERROR "PGO tier detection: ${CRUCIBLE_HOST_TIER_PROBLEM}")
  endif()
  set(_crucible_pgo_tier "${CRUCIBLE_HOST_TIER}")
  # The tier name is for the directory and for the reader.  The pin is
  # the full target option set, which two hosts with the same name but
  # a different feature set do not share.
  string(SHA256 _crucible_pgo_fingerprint "${CRUCIBLE_HOST_TARGET_HELP}")
  string(REGEX MATCH "^[0-9]+\\.[0-9]+" _crucible_pgo_gcc_version "${CMAKE_CXX_COMPILER_VERSION}")
  set(CRUCIBLE_PGO_TIER "${_crucible_pgo_tier}" CACHE INTERNAL "The hardware tier of this host")
  set(CRUCIBLE_PGO_PROFILE_DIR "${CRUCIBLE_PGO_DIR}/gcc-${_crucible_pgo_gcc_version}/${_crucible_pgo_tier}"
    CACHE INTERNAL "The profile directory this configuration writes or reads")

  # TARGET is what the generate configuration writes and what the use
  # configuration must find, byte for byte.
  string(TOUPPER "${CMAKE_BUILD_TYPE}" _crucible_pgo_config)
  string(JOIN "\n" _crucible_pgo_target_record
    "compiler=${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
    "processor=${CMAKE_SYSTEM_PROCESSOR}"
    "tier=${_crucible_pgo_tier}"
    "fingerprint=${_crucible_pgo_fingerprint}"
    "build_type=${CMAKE_BUILD_TYPE}"
    "cxx_flags=${CMAKE_CXX_FLAGS}"
    "cxx_flags_config=${CMAKE_CXX_FLAGS_${_crucible_pgo_config}}")
  string(APPEND _crucible_pgo_target_record "\n")

  if(CRUCIBLE_PGO STREQUAL "generate")
    file(MAKE_DIRECTORY "${CRUCIBLE_PGO_PROFILE_DIR}")
    file(WRITE "${CRUCIBLE_PGO_PROFILE_DIR}/TARGET" "${_crucible_pgo_target_record}")
    set(_CRUCIBLE_PGO_COMPILE_FLAGS
      -fprofile-generate=${CRUCIBLE_PGO_PROFILE_DIR}
      -fprofile-update=atomic
      -fprofile-prefix-path=${CMAKE_BINARY_DIR})
    set(_CRUCIBLE_PGO_LINK_FLAGS
      -fprofile-generate=${CRUCIBLE_PGO_PROFILE_DIR})
    message(STATUS "PGO: generate, tier ${_crucible_pgo_tier}, gcc ${_crucible_pgo_gcc_version}, "
      "profile directory ${CRUCIBLE_PGO_PROFILE_DIR}")
  else()
    if(NOT EXISTS "${CRUCIBLE_PGO_PROFILE_DIR}/TARGET")
      message(FATAL_ERROR "PGO: no profile for tier ${_crucible_pgo_tier} at ${CRUCIBLE_PGO_PROFILE_DIR}. "
        "Run python3 utils/bin/loop pgo on a host of this tier, or set CRUCIBLE_PGO=off.")
    endif()
    file(READ "${CRUCIBLE_PGO_PROFILE_DIR}/TARGET" _crucible_pgo_recorded_target)
    if(NOT _crucible_pgo_recorded_target STREQUAL _crucible_pgo_target_record)
      message(FATAL_ERROR "PGO: the profile at ${CRUCIBLE_PGO_PROFILE_DIR} was collected for a different "
        "target. Recorded:\n${_crucible_pgo_recorded_target}\nThis configuration:\n${_crucible_pgo_target_record}"
        "Run python3 utils/bin/loop pgo again with the flags you build with.")
    endif()
    file(GLOB _crucible_pgo_counter_files "${CRUCIBLE_PGO_PROFILE_DIR}/*.gcda")
    list(LENGTH _crucible_pgo_counter_files _crucible_pgo_counter_count)
    if(_crucible_pgo_counter_count EQUAL 0)
      message(FATAL_ERROR "PGO: ${CRUCIBLE_PGO_PROFILE_DIR} has a TARGET record and no counter files. "
        "The instrumented benches were configured and not run. Run python3 utils/bin/loop pgo.")
    endif()
    # `loop pgo` rewrites COLLECTION on every run, so a
    # build after a collection reconfigures and the stamp below changes.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
      "${CRUCIBLE_PGO_PROFILE_DIR}/TARGET"
      "${CRUCIBLE_PGO_PROFILE_DIR}/COLLECTION")
    set(_crucible_pgo_collected "unrecorded")
    set(_crucible_pgo_commit "unrecorded")
    set(_crucible_pgo_tree "unrecorded")
    if(EXISTS "${CRUCIBLE_PGO_PROFILE_DIR}/COLLECTION")
      file(STRINGS "${CRUCIBLE_PGO_PROFILE_DIR}/COLLECTION" _crucible_pgo_collected REGEX "^collected=")
      file(STRINGS "${CRUCIBLE_PGO_PROFILE_DIR}/COLLECTION" _crucible_pgo_commit REGEX "^commit=")
      file(STRINGS "${CRUCIBLE_PGO_PROFILE_DIR}/COLLECTION" _crucible_pgo_tree REGEX "^tree=")
      string(REGEX REPLACE "^collected=" "" _crucible_pgo_collected "${_crucible_pgo_collected}")
      string(REGEX REPLACE "^commit=" "" _crucible_pgo_commit "${_crucible_pgo_commit}")
      string(REGEX REPLACE "^tree=" "" _crucible_pgo_tree "${_crucible_pgo_tree}")
    endif()
    execute_process(
      COMMAND git -C "${CMAKE_SOURCE_DIR}" rev-parse HEAD
      OUTPUT_VARIABLE _crucible_pgo_head
      OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE _crucible_pgo_head_result
      ERROR_QUIET)
    if(NOT _crucible_pgo_head_result EQUAL 0)
      set(_crucible_pgo_head "unknown")
    endif()
    if(CRUCIBLE_PGO_STRICT)
      if(NOT _crucible_pgo_commit STREQUAL _crucible_pgo_head)
        message(FATAL_ERROR "PGO strict: the profile was collected at ${_crucible_pgo_commit} and HEAD "
          "is ${_crucible_pgo_head}. A release profile is collected at the commit it ships with. "
          "Run python3 utils/bin/loop pgo at HEAD, or configure without CRUCIBLE_PGO_STRICT.")
      endif()
      if(NOT _crucible_pgo_tree STREQUAL "clean")
        message(FATAL_ERROR "PGO strict: the profile was collected from a tree recorded as "
          "'${_crucible_pgo_tree}'. A release profile is collected from a clean tree, so that the "
          "counters describe the commit and nothing else. Commit or discard the changes, then run "
          "python3 utils/bin/loop pgo again.")
      endif()
    elseif(NOT _crucible_pgo_commit STREQUAL _crucible_pgo_head)
      message(WARNING "PGO: the profile was collected at ${_crucible_pgo_commit} and HEAD is "
        "${_crucible_pgo_head}. A function whose control flow changed between the two stops the "
        "build with -Wcoverage-mismatch. Run python3 utils/bin/loop pgo again to collect at HEAD.")
    endif()
    set(_CRUCIBLE_PGO_COMPILE_FLAGS
      -fprofile-use=${CRUCIBLE_PGO_PROFILE_DIR}
      -fprofile-prefix-path=${CMAKE_BINARY_DIR}
      -fprofile-partial-training
      -Wno-missing-profile)
    # The same flags at link time, because LTO applies the profile there.
    # Without LTO the driver ignores them, so the day -flto lands in the
    # release preset, PGO stays applied.
    set(_CRUCIBLE_PGO_LINK_FLAGS
      -fprofile-use=${CRUCIBLE_PGO_PROFILE_DIR}
      -fprofile-prefix-path=${CMAKE_BINARY_DIR}
      -fprofile-partial-training)
    set(_CRUCIBLE_PGO_COMPILE_DEFINITIONS
      "CRUCIBLE_PGO_PROFILE=\"${_crucible_pgo_tier} ${_crucible_pgo_collected} ${_crucible_pgo_commit} ${_crucible_pgo_tree}\"")
    message(STATUS "PGO: use, tier ${_crucible_pgo_tier}, ${_crucible_pgo_counter_count} counter files "
      "collected ${_crucible_pgo_collected} at ${_crucible_pgo_commit} (${_crucible_pgo_tree} tree)")
  endif()
endif()

# The Ninja pools of the compiles and the links, with depths from the host.  A
# target reads the pool of its compiles and of its link when it is created, so
# the file comes before the first target.
include(cmake/JobPools.cmake)

# Each link of the tree runs the pinned mold with the thread count of the rule
# build-graph of utils/registry.txt (cmake/Linker.cmake).  The file puts the
# linker flags into CMAKE_EXE_LINKER_FLAGS, CMAKE_SHARED_LINKER_FLAGS and
# CMAKE_MODULE_LINKER_FLAGS.  A try_compile then gets them too.  The file comes
# before the first target and before check_pie_supported().
include(cmake/Linker.cmake)

# The test launcher records the cost of each test and holds its budget, and
# crucible_script_test() registers a script test behind it.  It also names
# the warnings directory of the checks.  It comes before the first target and
# before the first test.
include(cmake/TestLauncher.cmake)
# The x86-64 level that each test needs, which the test launcher checks before
# the program of the test starts.  It reads each target at the end of the
# configure.
include(cmake/TestLevel.cmake)

# The GCC plugin: CRUCIBLE_QUARANTINE_MODE = REPORT | ERROR.  Each build loads the
# quarantine plugin, which also applies the contract rule.  The file puts its
# flags on the directory, so it comes before the first target.  It gives
# ccache options.
include(utils/tools/quarantine/Quarantine.cmake)

# The build launcher records the cost of each compile and each link, and
# holds the budget of each one.  It comes after each block that sets or
# clears the compiler launcher, and before the first target.
include(cmake/BuildLauncher.cmake)

# The linker writes the map of each link beside its output.  The rule
# artifacts reads the maps.
include(cmake/LinkMap.cmake)

# Each link of the tree gets the run path of the libstdc++ of the toolchain,
# also a target that does not link crucible_dialect, such as a test of
# test/ct.  The toolchain file sets CRUCIBLE_TOOLCHAIN_RUN_PATH on each
# configure (cmake/ToolchainRunPath.cmake), so an edit of the run path reaches
# each build directory with a plain configure.  The option applies to each
# target after this line, so it comes before the first target.  A configure
# with no toolchain file gives no run path.
if(DEFINED CRUCIBLE_TOOLCHAIN_RUN_PATH)
  add_link_options("LINKER:-rpath,${CRUCIBLE_TOOLCHAIN_RUN_PATH}")
endif()

# Each executable of the tree is a position-independent executable (PIE), so
# the loader puts it at a random address on each start.
# CMAKE_POSITION_INDEPENDENT_CODE gives each executable -fPIE and each library
# -fPIC.  CMake gives an executable -pie at its link only when
# check_pie_supported() finds that the link works, so a configure that cannot
# link a PIE stops here.  The variable applies to each target after this line.
include(CheckPIESupported)
check_pie_supported(OUTPUT_VARIABLE _crucible_pie_output LANGUAGES CXX)
if(NOT CMAKE_CXX_LINK_PIE_SUPPORTED)
  message(FATAL_ERROR "The C++ compiler cannot link a position-independent executable, and each executable of the "
                      "tree must be one.  The output of the check:\n${_crucible_pie_output}")
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Each link of the tree gets full RELRO, immediate binding and a stack that
# the processor cannot execute, also a target that does not link
# crucible_dialect, such as a test of test/ct.  The option applies to each
# target after this line.
add_link_options("LINKER:-z,relro" "LINKER:-z,now" "LINKER:-z,noexecstack")

# Ninja starts the compiles of the targets in cmake/compile-first.txt before
# the other compiles of the tests.  The file defers its work to the end
# of this directory, when each target exists.
include(cmake/CompileFirst.cmake)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ── The dialect: one INTERFACE target that carries the compiler ────
#
# Every flag that makes a TU "a Crucible TU" — the C++26 feature flags, the
# warning set, -Werror, hardening, FORTIFY, the release contract policy, the
# linker hardening and the FP floor — lives on this target and
# nowhere else.  `crucible` links it PUBLIC, so every consumer of `crucible`
# inherits it exactly as before.  `foundation` links it too, which is how the
# sibling substrate compiles under the same rules without depending on
# `crucible`.  The flag blocks below are unchanged in content; only the
# target they attach to moved.
add_library(crucible_dialect INTERFACE)

# The weak contract-violation handler and the failure arm of CRUCIBLE_PRE come
# from `foundation`, which crucible links below.  Downstream tests and benches
# need `handle_contract_violation` at link time, because GCC 16 libstdc++
# ships no default.  The weak symbol lets a production binary override it.
add_library(crucible STATIC
  src/cog/NumaNic.cpp
  src/cog/NicConfig.cpp
  src/cog/NicOffloadAudit.cpp
  src/cog/SrIov.cpp
  src/cntp/CongestionControl.cpp
  src/cntp/dataplane/TcEbpf.cpp
  src/cntp/_wip/GpuDirect.cpp
  src/cntp/IncastControl.cpp
  src/cntp/MtlsTransport.cpp
  src/cntp/Pacing.cpp
  src/cntp/_wip/Sharp.cpp
  src/forge/recipes/Network.cpp
  src/mimic/cpu/Kernels.cpp
  src/observe/HdrHistogram.cpp
  src/observe/SdcDetect.cpp
  src/observe/SyntheticProbe.cpp
  src/topology/CongestionTelemetry.cpp
  src/topology/Discovery.cpp
  src/topology/Pingmesh.cpp
  src/topology/Ptp.cpp
  src/topology/Telemetry.cpp
  src/warden/CpuTopology.cpp
  src/RegistrationTables.cpp
)
target_include_directories(crucible PUBLIC include/)
target_link_libraries(crucible PUBLIC crucible_dialect)

# ── The sibling substrate: foundation/ and fixy/ ───────────────────
#
# include/foundation/ (namespace ::foundation) is the algebra and the
# discharge mechanisms; include/fixy/ (namespace ::fixy) is the axis table,
# the atoms, the gate and the OS leaves.  Neither names crucible:: —
# the rules layer-boundary and layer-residual enforce the order foundation <
# fixy < crucible.
#
# `foundation` is a static library.  It owns the weak contract handler and
# the CRUCIBLE_PRE / CRUCIBLE_POST failure arm for every binary that links
# `foundation` or `fixy` without `crucible`.  It also holds the cold bodies of
# foundation headers, so that an includer does not compile them: the probe
# of a tracer and the failure arm of the assertion macros, the diagnostic
# sink, the aborts of a permission pool, the formatter of the Report family
# and the growth of the growable owners.  It also holds the door directory of the base floor,
# src/foundation/os: the raw system call primitive with its start-up check of
# the kernel, the abort door, the sink write of the Report family, the report
# of the fallback rows of the kernel floor that the init door writes one time
# in the process, the file door, the directory door, the door of AddressSanitizer, the auxiliary vector
# door, the guarded memory door, the allocation door, the spin-hint door and the
# cold path of the arena of the Ref family.  It holds the window door of the
# allocator of the base, src/foundation/alloc/Window.cpp, the cold init and
# claim of its root, src/foundation/alloc/Root.cpp, the slab heap,
# src/foundation/alloc/SlabHeap.cpp, the refill and the flush of the bins of a
# heap, src/foundation/alloc/Refill.cpp and Flush.cpp, the give-back of the free
# pages of a heap, src/foundation/alloc/PageStep.cpp, the remote free,
# src/foundation/alloc/Remote.cpp, the spaces of the large blocks,
# src/foundation/alloc/LargeBlocks.cpp, the node stacks of the huge spans,
# src/foundation/alloc/Spans.cpp, and the reservation and the commits of the
# epoch arenas, src/foundation/alloc/EpochArena.cpp.  foundation starts no
# thread.  `fixy` is a static
# library for the same reason: it holds the cold bodies of fixy headers, the
# probe of the machine topology, the door that starts and joins each thread of
# the base, the futex door, the signal door, the exit hook door, the monotonic
# clock door, the affinity door, the scheduling door and the cold code of the
# session watch.
add_library(foundation STATIC
  src/foundation/AlignedBytes.cpp
  src/foundation/ContractHandler.cpp
  src/foundation/DiagRuntime.cpp
  src/foundation/IdBatch.cpp
  src/foundation/Platform.cpp
  src/foundation/ProducerClaim.cpp
  src/foundation/RegionMoves.cpp
  src/foundation/SharedPermission.cpp
  src/foundation/SingletonRoots.cpp
  src/foundation/SlotCell.cpp
  src/foundation/ThreadSlot.cpp
  src/foundation/alloc/AddressBlock.cpp
  src/foundation/alloc/EpochArena.cpp
  src/foundation/alloc/Flush.cpp
  src/foundation/alloc/LargeBlocks.cpp
  src/foundation/alloc/PageStep.cpp
  src/foundation/alloc/Refill.cpp
  src/foundation/alloc/Remote.cpp
  src/foundation/alloc/Root.cpp
  src/foundation/alloc/SlabHeap.cpp
  src/foundation/alloc/SpanCache.cpp
  src/foundation/alloc/Spans.cpp
  src/foundation/alloc/Window.cpp
  src/foundation/core/Grow.cpp
  src/foundation/core/KeptWord.cpp
  src/foundation/core/KeyedHash.cpp
  src/foundation/core/Report.cpp
  src/foundation/core/SharedArena.cpp
  src/foundation/os/Abort.cpp
  src/foundation/os/AbiRecords.cpp
  src/foundation/os/Auxiliary.cpp
  src/foundation/os/BumpArena.cpp
  src/foundation/os/CacheLines.cpp
  src/foundation/os/ChildProcess.cpp
  src/foundation/os/ClaimRegistry.cpp
  src/foundation/os/Directory.cpp
  src/foundation/os/Elf.cpp
  src/foundation/os/Errno.cpp
  src/foundation/os/EventFiles.cpp
  src/foundation/os/File.cpp
  src/foundation/os/Fork.cpp
  src/foundation/os/GuardedRegion.cpp
  src/foundation/os/Heap.cpp
  src/foundation/os/Hypervisor.cpp
  src/foundation/os/Intercepted.cpp
  src/foundation/os/KernelFallbacks.cpp
  src/foundation/os/MemoryReport.cpp
  src/foundation/os/NullPage.cpp
  src/foundation/os/PageSource.cpp
  src/foundation/os/PlaceMark.cpp
  src/foundation/os/Poison.cpp
  src/foundation/os/ProcessBarrier.cpp
  src/foundation/os/ProcessPath.cpp
  src/foundation/os/RangeEnd.cpp
  src/foundation/os/ReportSink.cpp
  src/foundation/os/RootSet.cpp
  src/foundation/os/SpinHint.cpp
  src/foundation/os/Syscall.cpp
  src/foundation/os/ThreadExit.cpp
  src/foundation/os/Vdso.cpp
  src/foundation/os/WaitBudget.cpp
  src/foundation/os/WaitEngine.cpp
  src/foundation/os/WakeWord.cpp
  src/foundation/os/WideAtomic.cpp
)
target_include_directories(foundation PUBLIC include/)
target_link_libraries(foundation PUBLIC crucible_dialect)
# The allocator behind the allocation door of foundation.  The place that puts
# the sanitizers on the targets of the build picks it (crucible_pick_heap_door
# in the section of the sanitizers).
include(cmake/HeapDoor.cmake)
# One object for the process (CRUCIBLE_PROCESS_WIDE of foundation/Platform.h).
# A program exports each symbol with the ABI tag of the marker, so a library
# that the program loads binds to the objects of the program, the root of the
# allocator among them.  B12 is the length of the tag in a mangled name.
#
# Each library that links foundation stays loaded to the end of the process,
# because the objects hold addresses of its code, such as the fork hooks of
# foundation/os/Fork.h.  The symbols of the objects are unique symbols, and
# glibc keeps a library loaded when it binds a unique symbol to the copy of
# that library.  When the program gives the copy, glibc keeps no library for
# it, so the last dlclose would unmap the code, and the next fork would call
# into the unmapped range.  The option nodelete does not depend on the copy.
target_link_options(foundation INTERFACE
  "$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:LINKER:--export-dynamic-symbol=*B12process_wide*>"
  "$<$<OR:$<STREQUAL:$<TARGET_PROPERTY:TYPE>,SHARED_LIBRARY>,$<STREQUAL:$<TARGET_PROPERTY:TYPE>,MODULE_LIBRARY>>:LINKER:-z,nodelete>")

# The C symbols memcpy, memmove, memset and memcmp of the base
# (src/foundation/os/Memory.cpp).  Each program and each shared library that
# links foundation takes the library as a whole archive, so the four hidden
# definitions are a regular object of its link.  A regular object wins over
# glibc and over the interceptors of libasan and libtsan, which the driver
# puts first on the line, where a member of a plain archive would lose to
# them.  The unit compiles with -ffreestanding and
# -fno-tree-loop-distribute-patterns, so GCC turns no loop of a form into a
# call of the symbol that the form implements.  Each function of the unit
# starts a line of 64 bytes, as each string function of glibc does, and each
# symbol with a body has a larger alignment that keeps it in one page.  So the
# cost of a short call does not change with the code that links before it.  A
# static library that links foundation has no link step, so it holds no copy
# of the four symbols.  MemoryChecked.cpp defines the three _chk symbols that a
# fortified call of code outside of the base reaches.
add_library(foundation_memory STATIC src/foundation/os/Memory.cpp src/foundation/os/MemoryChecked.cpp)
target_include_directories(foundation_memory PRIVATE include/)
target_link_libraries(foundation_memory PRIVATE crucible_dialect)
target_compile_options(foundation_memory PRIVATE -ffreestanding -fno-tree-loop-distribute-patterns
                                                 -falign-functions=64)
target_link_libraries(foundation INTERFACE "$<LINK_LIBRARY:WHOLE_ARCHIVE,foundation_memory>")

# The handler sources of foundation: the contract handler, the formatter that
# the handler writes with, the tracer probe that the handler calls with its
# file door, the door of the paths of the process that the file door opens
# through, the root set whose roots the named files of that door open
# beneath, the sink write of the Report family, the report of the fallback
# rows that the init door writes, the abort door, the raw system call
# primitive under them, and the start-up check of the null page that the
# start-up check of the primitive calls.  These sources call only functions
# of the C library, the primitive and the equality of the memory floor, so they
# need no archive of the toolchain.  A target that compiles the base code with its
# own flags, and links no libfoundation.a of the flags of the build, compiles this
# list and src/foundation/os/Memory.cpp with the flags of foundation_memory: the
# timing harness and the taint tests of test/ct, the runtime of the model checker,
# the kernels of test/order_proof, and the level probe of the vessel.
set(CRUCIBLE_HANDLER_SOURCES
  ${CMAKE_SOURCE_DIR}/src/foundation/ContractHandler.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/Platform.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/core/Report.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/Abort.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/File.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/KernelFallbacks.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/NullPage.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/ProcessPath.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/ReportSink.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/RootSet.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/Syscall.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/Intercepted.cpp)

# crucible owns no contract handler of its own.  Every crucible header that
# uses CRUCIBLE_PRE expands to the foundation failure arm, so crucible links
# foundation for it and for `handle_contract_violation`.  crucible_perf links
# foundation as well, so libfoundation.a also follows libcrucible_perf.a on a
# consumer's link line.
target_link_libraries(crucible PUBLIC foundation)

add_library(fixy STATIC
  src/fixy/check/Check.cpp
  src/fixy/check/Digest.cpp
  src/fixy/check/Property.cpp
  src/fixy/concurrent/Dispatch.cpp
  src/fixy/concurrent/ParallelismRule.cpp
  src/fixy/concurrent/SpreadOrder.cpp
  src/fixy/concurrent/StageCpus.cpp
  src/fixy/concurrent/ThreadPlaces.cpp
  src/fixy/concurrent/WorkerPlan.cpp
  src/fixy/concurrent/WorkerPool.cpp
  src/fixy/os/Args.cpp
  src/fixy/os/Bpf.cpp
  src/fixy/os/Btf.cpp
  src/fixy/os/BtfCore.cpp
  src/fixy/os/BtfExt.cpp
  src/fixy/os/Cgroup.cpp
  src/fixy/os/ChunkPurger.cpp
  src/fixy/os/MemoryHelper.cpp
  src/fixy/os/CounterTrap.cpp
  src/fixy/os/CpuPinned.cpp
  src/fixy/os/DirectoryLock.cpp
  src/fixy/os/ExitHooks.cpp
  src/fixy/os/Fd.cpp
  src/fixy/os/FirstThreadBarrier.cpp
  src/fixy/os/FramedLog.cpp
  src/fixy/os/Fs.cpp
  src/fixy/os/Futex.cpp
  src/fixy/os/Io.cpp
  src/fixy/os/Loader.cpp
  src/fixy/os/MachineModel.cpp
  src/fixy/os/Mmap.cpp
  src/fixy/os/MonotonicClock.cpp
  src/fixy/os/NumaCounters.cpp
  src/fixy/os/NumaPlacement.cpp
  src/fixy/os/Pages.cpp
  src/fixy/os/PerfEvent.cpp
  src/fixy/os/ParkedThreads.cpp
  src/fixy/os/Process.cpp
  src/fixy/os/ProcessIdentity.cpp
  src/fixy/os/ProcessUsage.cpp
  src/fixy/os/RangeSnapshot.cpp
  src/fixy/os/RawThread.cpp
  src/fixy/os/Sched.cpp
  src/fixy/os/Signal.cpp
  src/fixy/os/Socket.cpp
  src/fixy/os/SpinBudget.cpp
  src/fixy/os/Stdio.cpp
  src/fixy/os/ThreadBlock.cpp
  src/fixy/os/ThreadMark.cpp
  src/fixy/os/ThreadName.cpp
  src/fixy/os/ThreadTasks.cpp
  src/fixy/os/Time.cpp
  src/fixy/os/HostProfile.cpp
  src/fixy/os/HostReads.cpp
  src/fixy/os/StealOrder.cpp
  src/fixy/os/Topology.cpp
  src/fixy/os/TopologyAnswers.cpp
  src/fixy/os/UnsharedHandle.cpp
  src/fixy/session/Watch.cpp
)
target_include_directories(fixy PUBLIC include/)
target_link_libraries(fixy PUBLIC foundation)
# Each link of fixy takes the start-up hook of the wait facts of the process,
# fixy::time::detail::settle_wait_facts_at_start_ of
# src/fixy/os/SpinBudget.cpp.  A link takes a member of an archive only for a
# name that some object needs, and a wait reads the facts through
# foundation/os/WaitBudget.h, which names no symbol of that member.  The
# option makes the name of the hook a need of each link, so the member comes
# in from libfixy.a, and the hook runs in each program and in each shared
# library that links fixy.  A rename of the hook fails the link.  A module with
# the property CRUCIBLE_HAS_BASE_OF_ITS_LIBRARY reads the facts that the hook of
# its library settled (cmake/HeapDoor.cmake).
target_link_options(fixy INTERFACE
  "$<$<NOT:$<BOOL:$<TARGET_PROPERTY:CRUCIBLE_HAS_BASE_OF_ITS_LIBRARY>>>:LINKER:--require-defined=_ZN4fixy4time6detail27settle_wait_facts_at_start_Ev>")
# The same for the start step of the memory helper of the process,
# fixy::pages::detail::prepare_memory_helper_at_start_ of
# src/fixy/os/MemoryHelper.cpp.  No header of the base names it, because the
# allocator is in the layer below fixy.  So each program that links fixy gives
# free memory back with no call, and a program that links foundation alone has
# no helper.  A target with the property CRUCIBLE_HAS_NO_MEMORY_HELPER has none
# either: each test of the layer foundation, which links fixy for its threads
# and its checks, each test of the model checker, each bench, and the dispatch
# library of the vessel, whose process holds the step of the vessel library.
target_link_options(fixy INTERFACE
  "$<$<NOT:$<OR:$<BOOL:$<TARGET_PROPERTY:CRUCIBLE_HAS_BASE_OF_ITS_LIBRARY>>,$<BOOL:$<TARGET_PROPERTY:CRUCIBLE_HAS_NO_MEMORY_HELPER>>>>:LINKER:--require-defined=_ZN4fixy5pages6detail31prepare_memory_helper_at_start_Ev>")

# The crucible headers call the topology probe of fixy, so crucible links
# fixy, and libfixy.a follows libcrucible.a on a consumer's link line.
target_link_libraries(crucible PUBLIC fixy)

# -Walloc-size-larger-than and libstdc++.
#
# Several libstdc++ helpers have a branch that allocates max_size() + 1
# bytes, which is PTRDIFF_MAX.  `std::string::_M_create` is the one that
# this tree meets most.  At -O1 and above, the optimizer inlines the
# helper and puts the constant into the allocator call.  It cannot prove
# that the branch is dead, so each limit below PTRDIFF_MAX gives a warning
# on a path that never executes.  The translation units that get the
# warning change with the -O level, -march and the profile, so a list of
# them cannot stay correct.
#
# The limit is PTRDIFF_MAX, the GCC default, and the warning is an error.
# A size larger than PTRDIFF_MAX comes from a negative value or from an
# overflow, and no object can be that large.  A size from 1 GiB to
# PTRDIFF_MAX gives no diagnostic.  The arena, HS10 and the saturating
# size arithmetic hold the allocation discipline of the tree.

# C++26-only flags — applied at target level where -std=c++26 is active
# (applying them in CMAKE_CXX_FLAGS would poison CMake's compiler-probe).
#
# -fannotations-on-definition-only (utils/toolchain/gcc/patches/0007-*.patch)
# makes an annotation on a declaration of a class or enumeration that is not
# its definition an error.  Without it, a forward declaration in one unit can
# add an annotation, such as linear or authority, to a type that a header
# defines, and only that unit then sees the annotation.  The flag is here and
# not in the toolchain file, so a configure without the toolchain file also
# gets it, and the probe cmake/probes/annotation_definition.cpp refuses a
# compiler without it.
target_compile_options(crucible_dialect INTERFACE
  -freflection
  -fcontracts
  -fannotations-on-definition-only
)

# CRUCIBLE_CONTRACT_IGNORE_OPTIONS: the one list that takes a translation unit
# off contract checks.  It sets the flag for the language clauses and the
# define for CRUCIBLE_PRE and CRUCIBLE_POST.  The check at the foot of this
# file rejects a scope that has one of the two items without the other.
include(cmake/ContractSemantic.cmake)

# The crucible_fp_strict INTERFACE library defines the floor
# for FP discipline across every consumer of `crucible`.  PUBLIC link
# propagates the strict-IEEE-754 flag pack to every test / bench /
# vessel / tool / example TU.  See cmake/FpStrict.cmake for the
# per-flag rationale.  Deliberate opt-out (bench micro-benchmarks
# that want fast-math for measurement) is review-discoverable: the
# target deliberately does not link `crucible_fp_strict` and the
# author documents the engagement.
include(cmake/FpStrict.cmake)
target_link_libraries(crucible_dialect INTERFACE crucible_fp_strict)

add_executable(crucible_diag_lsp
  utils/tools/lsp_code_action_plugin/crucible_diag_lsp.cpp
)
target_link_libraries(crucible_diag_lsp PRIVATE crucible)

# The cross-build witness for the row-hash fold of foundation/diag/RowHash.h.
# The fold is one fold over the graded shape.  The tool prints each row hash
# as a labeled hex line, and a test diffs the output against
# utils/tools/row_hash_golden.txt.  A regression in display_string_of (the
# upstream of stable_type_id) that depends on the TU context cannot move a
# hash unseen.  Every graded wrapper folds a reflected lattice name, so
# every wrapper is exposed.
#
# It links fixy rather than crucible.  A witness against TU-context
# fragility must not carry a TU context that no production build runs.
add_executable(dump_row_hashes
  utils/tools/dump_row_hashes.cpp
)
target_link_libraries(dump_row_hashes PRIVATE fixy)

# ── eBPF observability substrate (crucible::perf::SenseHub etc.) ────
#
# Promoted from bench/ on 2026-05-03.  When libbpf and the patched GCC
# of the BPF target are available, we compile the kernel-side BPF
# programs under include/crucible/perf/bpf/, embed each as a const
# array, and bundle them with their userspace loaders into a
# `crucible_perf` static library that crucible PUBLICly links.  Every
# consumer of `crucible` then transparently gets the perf subsystem;
# headers like <crucible/perf/SenseHub.h> are always included via
# `target_include_directories(crucible PUBLIC include/)` whether or
# not BPF is available, so callers can depend on the type definitions
# (Snapshot, Idx) unconditionally.
#
# crucible_perf is in each build.  A build with no BPF substrate puts only
# the Senses aggregate (src/perf/Senses.cpp) into it.  Each load of that
# aggregate then attaches nothing, as on a host that refuses each load.  Only
# a build with CRUCIBLE_HAVE_BPF=1 defines the facades and their loads, such
# as load_sense_hub.  Put each direct call of a facade in an arm of
# `#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF`.
#
# Add a new program: write include/crucible/perf/bpf/<name>.bpf.c
# (kernel side) + include/crucible/perf/<Name>.h + src/perf/<Name>.cpp
# (userspace), then call crucible_bpf_program(<name> ...) and append
# the .cpp to the crucible_perf source list below.
include(${CMAKE_SOURCE_DIR}/cmake/CrucibleBpf.cmake)

# The global ids of the thread that loads a facade: a syscall program that
# attaches to nothing.  Each load runs it one time, because its programs compare
# global ids (include/crucible/perf/detail/GlobalTask.h).
crucible_bpf_program(caller_ids       include/crucible/perf/bpf/caller_ids.bpf.c)

crucible_bpf_program(sense_hub        include/crucible/perf/bpf/sense_hub.bpf.c)
crucible_bpf_program(sched_switch     include/crucible/perf/bpf/sched_switch.bpf.c)
crucible_bpf_program(pmu_sample       include/crucible/perf/bpf/pmu_sample.bpf.c)
crucible_bpf_program(lock_contention  include/crucible/perf/bpf/lock_contention.bpf.c)
crucible_bpf_program(syscall_latency  include/crucible/perf/bpf/syscall_latency.bpf.c)

# ─── BTF-typed tracepoint variants (shipped 2026-05-04) ───────────────
#
# tp_btf/sched_switch + tp_btf/sys_enter + tp_btf/sys_exit programs.
# Wire-equivalent to their legacy `tracepoint/...` siblings: same
# `TimelineSchedEvent` / `TimelineSyscallEvent` 32-byte struct layouts,
# same `BPF_F_MMAPABLE` ring-buffer publishing discipline, same
# `our_tids` / `target_tgid` filter shape.  Differences:
#
#   • SEC("tp_btf/...") instead of SEC("tracepoint/...").  ~30% lower
#     per-event cost (skip tracepoint format-string parse).  Requires
#     CONFIG_DEBUG_INFO_BTF=y AND kernel ≥ 5.5.
#
#   • The cost-discipline fixes of the first audit carry forward
#     (2026-05-04): BPF_MAP_TYPE_LRU_HASH (not HASH) for in-flight
#     maps, single bpf_ktime_get_ns() per event, and the ring ticket
#     of include/crucible/perf/bpf/ring_ticket.h in the commit word of
#     each record.  Same as SchedSwitch and SyscallLatency.
#
# Userspace facades: include/crucible/perf/SchedTpBtf.h and
# SyscallTpBtf.h (mirror SchedSwitch.h and SyscallLatency.h surfaces).
crucible_bpf_program(sched_tp_btf     include/crucible/perf/bpf/sched_tp_btf.bpf.c)
crucible_bpf_program(syscall_tp_btf   include/crucible/perf/bpf/syscall_tp_btf.bpf.c)

# The steal clock of the host for each CPU of a list: a syscall program that
# reads the per-CPU steal_time record of a KVM guest.  It attaches to
# nothing, and its facade runs it with BPF_PROG_TEST_RUN.  Facade:
# include/crucible/perf/StealClock.h.
crucible_bpf_program(steal_clock      include/crucible/perf/bpf/steal_clock.bpf.c)

# ─── The BPF stubs of continuous monitoring ──────────────────────────
#
# Each program of this list is a stub that the verifier can load.  It returns
# at once and reads no packet.  It keeps the section name, the map layout and
# the embed name of one hook of continuous monitoring, and the policy of the
# hook grows in that frame.  A program stays in the bpf/ directory of the
# subsystem that owns the hook:
#   - cntp/dataplane/bpf/ and cntp/bpf/: the TC, XDP, sk_msg and sockops
#     hooks of the transport
#   - cntp/_wip/bpf/: the samples of the congestion control of the transport
#   - warden/bpf/: the socket life cycle of the warden
#   - canopy/bpf/, topology/bpf/, observe/bpf/ and cog/bpf/: the samples of
#     the mesh, the topology, the observation and the NIC.
# A stub has no facade.  No unit calls the function of its embed unit, so a
# link takes no byte of the object into a binary.
crucible_bpf_program(cntp_dp_tc_ingress_classify
  include/crucible/cntp/dataplane/bpf/dp_tc_ingress_classify.bpf.c)
crucible_bpf_program(cntp_dp_tc_egress_classify
  include/crucible/cntp/dataplane/bpf/dp_tc_egress_classify.bpf.c)
crucible_bpf_program(cntp_dp_pacing_budget
  include/crucible/cntp/dataplane/bpf/dp_pacing_budget.bpf.c)
crucible_bpf_program(cntp_dp_queue_backlog
  include/crucible/cntp/dataplane/bpf/dp_queue_backlog.bpf.c)
crucible_bpf_program(cntp_dp_fq_budget
  include/crucible/cntp/dataplane/bpf/dp_fq_budget.bpf.c)

crucible_bpf_program(cntp_xdp_flow_filter
  include/crucible/cntp/bpf/xdp_flow_filter.bpf.c)
crucible_bpf_program(cntp_tc_egress_mark
  include/crucible/cntp/bpf/tc_egress_mark.bpf.c)
crucible_bpf_program(cntp_sk_msg_credit_gate
  include/crucible/cntp/bpf/sk_msg_credit_gate.bpf.c)
crucible_bpf_program(cntp_sock_ops_telemetry
  include/crucible/cntp/bpf/sock_ops_telemetry.bpf.c)
crucible_bpf_program(cntp_ecn_ce_mark_sample
  include/crucible/cntp/bpf/ecn_ce_mark_sample.bpf.c)

crucible_bpf_program(cntp_wip_fq_pacing_sample
  include/crucible/cntp/_wip/bpf/fq_pacing_sample.bpf.c)
crucible_bpf_program(cntp_wip_bbr_model_sample
  include/crucible/cntp/_wip/bpf/bbr_model_sample.bpf.c)
crucible_bpf_program(cntp_wip_ack_clock_sample
  include/crucible/cntp/_wip/bpf/ack_clock_sample.bpf.c)
crucible_bpf_program(cntp_wip_loss_recovery_sample
  include/crucible/cntp/_wip/bpf/loss_recovery_sample.bpf.c)

crucible_bpf_program(warden_socket_lifecycle
  include/crucible/warden/bpf/wd_socket_lifecycle.bpf.c)

crucible_bpf_program(canopy_gossip_xdp_tx
  include/crucible/canopy/bpf/gossip_xdp_tx.bpf.c)
crucible_bpf_program(canopy_peer_liveness_probe
  include/crucible/canopy/bpf/peer_liveness_probe.bpf.c)
crucible_bpf_program(canopy_gossip_fanout_sample
  include/crucible/canopy/bpf/gossip_fanout_sample.bpf.c)

crucible_bpf_program(topology_xdp_rx_timestamp_probe
  include/crucible/topology/bpf/xdp_rx_timestamp_probe.bpf.c)
crucible_bpf_program(topology_napi_pressure_probe
  include/crucible/topology/bpf/napi_pressure_probe.bpf.c)
crucible_bpf_program(topology_qdisc_backlog_probe
  include/crucible/topology/bpf/qdisc_backlog_probe.bpf.c)
crucible_bpf_program(topology_lldp_rx_sample
  include/crucible/topology/bpf/lldp_rx_sample.bpf.c)

crucible_bpf_program(observe_tcp_flow_sample
  include/crucible/observe/bpf/tcp_flow_sample.bpf.c)
crucible_bpf_program(observe_packet_loss_sample
  include/crucible/observe/bpf/packet_loss_sample.bpf.c)
crucible_bpf_program(observe_ecn_sample
  include/crucible/observe/bpf/ecn_sample.bpf.c)

crucible_bpf_program(cog_nic_cog_probe
  include/crucible/cog/bpf/nic_cog_probe.bpf.c)
crucible_bpf_program(cog_offload_cap_probe
  include/crucible/cog/bpf/offload_cap_probe.bpf.c)

# ─── SenseHub v2 — opt-in dual-tier hub (basic 128 + extended 256) ───
#
# v2 ships the architectural surface (counters/gauges segregation,
# meta-versioned wire contract, /proc gauge poller) alongside v1.  v1
# remains the active production loader during the transition; v2's
# load() impl will land in subsequent PRs as the v1-handler-carry-
# forward + extended-handler bodies fill in.  See:
#   include/crucible/perf/bpf/sense_hub_v2.bpf.c
#   include/crucible/perf/SenseHubV2.h
#   include/crucible/perf/ProcGauges.h
#
# CRUCIBLE_SENSE_HUB_V2  (default OFF)   — compile v2 BPF + userspace
#                                          stub .cpp; doesn't replace v1
# CRUCIBLE_SENSE_HUB_EXTENDED (default OFF) — flip v2 to 256/64 debug
#                                             hub at compile time.
#                                             Has no effect unless
#                                             CRUCIBLE_SENSE_HUB_V2=ON.
option(CRUCIBLE_SENSE_HUB_V2
  "Compile SenseHub v2 (counters+gauges segregated, meta-versioned).
   Default OFF — v1 remains the active production loader." OFF)
option(CRUCIBLE_SENSE_HUB_EXTENDED
  "Use 256-counter / 64-gauge SenseHub v2 'debug hub' instead of
   128/32 default.  Requires CRUCIBLE_SENSE_HUB_V2=ON." OFF)

if (CRUCIBLE_SENSE_HUB_V2)
  if (CRUCIBLE_SENSE_HUB_EXTENDED)
    set(_CRUCIBLE_SENSE_HUB_V2_FLAGS "-DCRUCIBLE_SENSE_HUB_EXTENDED=1")
    target_compile_definitions(crucible PUBLIC CRUCIBLE_SENSE_HUB_EXTENDED=1)
  else()
    set(_CRUCIBLE_SENSE_HUB_V2_FLAGS "")
  endif()
  crucible_bpf_program(sense_hub_v2
    include/crucible/perf/bpf/sense_hub_v2.bpf.c
    EXTRA_FLAGS ${_CRUCIBLE_SENSE_HUB_V2_FLAGS})
endif()

if (CRUCIBLE_HAVE_BPF)
  get_property(_CRUCIBLE_BPF_EMBED_SOURCES
    GLOBAL PROPERTY CRUCIBLE_BPF_EMBED_SOURCES)
  set(_CRUCIBLE_PERF_SOURCES
    src/perf/SenseHub.cpp
    src/perf/SenseHubStart.cpp
    src/perf/SchedSwitch.cpp
    src/perf/PmuSample.cpp
    src/perf/LockContention.cpp
    src/perf/SyscallLatency.cpp
    src/perf/SchedTpBtf.cpp
    src/perf/SyscallTpBtf.cpp
    src/perf/StealClock.cpp
    src/perf/BpfModel.cpp
    src/perf/BpfLoad.cpp
    src/perf/Senses.cpp)
  if (CRUCIBLE_SENSE_HUB_V2)
    list(APPEND _CRUCIBLE_PERF_SOURCES
      src/perf/SenseHubV2.cpp
      src/perf/ProcGauges.cpp)
  endif()
  add_library(crucible_perf STATIC
    ${_CRUCIBLE_PERF_SOURCES}
    ${_CRUCIBLE_BPF_EMBED_SOURCES})
  target_include_directories(crucible_perf PUBLIC include/)
  # crucible_perf links fixy, fixy links foundation, and foundation links
  # crucible_dialect, so the perf sources compile under the dialect of every
  # other target: the warning set, -Werror, the hardening flags, the FP floor
  # and the contract semantic of the build.  The link also puts libfixy.a
  # and libfoundation.a after libcrucible_perf.a on every consumer's link
  # line.  So the map door of fixy/os/OwnedMmap.h, in libfixy.a, and the
  # contract handler that the perf contract clauses call resolve.  The
  # embed units of the BPF objects (cmake/CrucibleBpf.cmake) compile with
  # the same warning set.
  target_link_libraries(crucible_perf PUBLIC fixy)
  if (CRUCIBLE_SENSE_HUB_V2 AND CRUCIBLE_SENSE_HUB_EXTENDED)
    target_compile_definitions(crucible_perf PRIVATE CRUCIBLE_SENSE_HUB_EXTENDED=1)
  endif()
  target_compile_definitions(crucible PUBLIC CRUCIBLE_HAVE_BPF=1)

  # The rule quarantine (utils/assay/guard/engines/plugin/quarantine.py)
  # counts only the code that a counted configuration compiles, and no
  # configuration of its ledger turns on CRUCIBLE_SENSE_HUB_V2.  These two
  # object libraries compile the SenseHub v2 sources in each build: one with
  # CRUCIBLE_SENSE_HUB_EXTENDED and one without it.  So the rule counts
  # each preprocessor arm of the two sources and of their headers, and each
  # build does a compile check of the code.  No target links them.
  foreach(_census sense_hub_v2_census sense_hub_v2_extended_census)
    add_library(crucible_${_census} OBJECT src/perf/SenseHubV2.cpp src/perf/ProcGauges.cpp)
    target_include_directories(crucible_${_census} PRIVATE include/)
    target_link_libraries(crucible_${_census} PRIVATE foundation)
  endforeach()
  target_compile_definitions(crucible_sense_hub_v2_extended_census PRIVATE CRUCIBLE_SENSE_HUB_EXTENDED=1)
else()
  # A build with no BPF substrate compiles no facade.  crucible_perf then
  # holds only the Senses aggregate, which attaches nothing.
  add_library(crucible_perf STATIC src/perf/Senses.cpp)
  target_include_directories(crucible_perf PUBLIC include/)
  target_link_libraries(crucible_perf PUBLIC fixy)
  target_compile_definitions(crucible PUBLIC CRUCIBLE_HAVE_BPF=0)
endif()
# src/perf/Senses.cpp compiles with the definitions that crucible gives its
# consumers.  Senses.h reads CRUCIBLE_HAVE_BPF.  The unit and each consumer
# then see the same layout of a Senses.  The other units of crucible_perf read
# no definition that only crucible gives, and the embed units hold only the
# bytes of a BPF object.  Their compile commands stay as they are.
set_property(SOURCE src/perf/Senses.cpp APPEND PROPERTY
  COMPILE_DEFINITIONS $<TARGET_PROPERTY:crucible,INTERFACE_COMPILE_DEFINITIONS>)
# PUBLIC link so symbols transit to the final binary; consumers
# that include <crucible/perf/Senses.h> get the aggregate at link time
# without an extra `target_link_libraries` call.
target_link_libraries(crucible PUBLIC crucible_perf)

# ── The Vigil runtime: src/Vigil.cpp, src/HeldRegions.cpp, src/BackgroundThread*.cpp, src/TraceGraph.cpp ──
#
# The cold bodies of crucible/Vigil.h, crucible/HeldRegions.h,
# crucible/RegionCache.h, crucible/CrucibleContext.h,
# crucible/BackgroundThread.h and crucible/TraceGraph.h: the construction of a
# Vigil, the leases of its foreground, the switch of region of its context, the
# background pipeline, the trace graph build and the memory plan.  A translation
# unit that includes these headers then compiles no part of the pipeline.
# The pipeline, the trace graph build and the memory plan are three units,
# so each compiles beside the others and stays below the limit of one
# compile of the rule step-cost.  The dispatch library of the vessel needs
# only the marks of a forward, the opaque op and the wide op of a recorder,
# the runs of wide ops, the switch of region, the list of the external reads
# and the list of the data slots, so src/VigilForwards.cpp,
# src/VigilRecorder.cpp, src/OpRecords.cpp, src/CrucibleContext.cpp and
# src/VigilDataSlots.cpp hold no other body.
#
# These bodies are a library of their own, and libcrucible.a does not hold
# them.  The pipeline starts its threads through std::jthread, and the
# constructor opens the store through std::string and std::filesystem.
# Those instantiations define the virtual table of std::thread::_State_impl.
# The rule artifact-symbols (`guard check --rule artifact-symbols`) reads
# this library too.  It admits the throw of a failed allocation, and
# utils/ledgers/artifact-symbols.txt admits the virtual table with its
# reason.
#
# The bodies compile with the definitions that crucible gives its
# consumers, so each header reads the same macros in both places.  The
# pipeline reads the cache clusters of fixy/os/Topology.h, whose probe
# is in libfixy.a, so this library links fixy, and fixy links foundation.
add_library(crucible_vigil STATIC
  src/BackgroundThread.cpp
  src/BackgroundThreadEqualIteration.cpp
  src/BackgroundThreadMemoryPlan.cpp
  src/BackgroundThreadPurge.cpp
  src/BackgroundThreadTraceBuild.cpp
  src/CrucibleContext.cpp
  src/ExternalStorages.cpp
  src/HeldRegions.cpp
  src/IterationHistory.cpp
  src/MetaLog.cpp
  src/OpRecords.cpp
  src/PendingOps.cpp
  src/PlanCells.cpp
  src/ResultStorages.cpp
  src/TraceGraph.cpp
  src/TraceRing.cpp
  src/Vigil.cpp
  src/VigilDataSlots.cpp
  src/VigilForwards.cpp
  src/VigilMint.cpp
  src/VigilRecorder.cpp)
target_include_directories(crucible_vigil PUBLIC include/)
target_compile_definitions(crucible_vigil PRIVATE $<TARGET_PROPERTY:crucible,INTERFACE_COMPILE_DEFINITIONS>)
target_link_libraries(crucible_vigil PUBLIC fixy crucible_perf)
target_link_libraries(crucible PUBLIC crucible_vigil)

# ── The Cipher store: src/Cipher.cpp, src/CipherGroup.cpp, src/PlanLoad.cpp ──
#
# The members of crucible/Cipher.h that read or write files, and the members
# that encode a region or a session-event batch.  A translation unit that
# includes Cipher.h then parses no stream, no region serializer and no
# federation protocol.  The commit of many regions is a unit of its own, which
# shares the names and the files of an object through src/CipherObjects.h.
#
# The load of a region proves the lives of its memory plan, so the judgments
# of a plan (crucible/PlanLoad.h) are in this library.  The packing of the
# Vigil runtime shares their parts through src/PlanLives.h.
#
# The store is a library of its own, as the Vigil runtime above is.  Its
# streams, std::filesystem and its resident cache hold the throws of a failed
# allocation, which the rule artifact-symbols reads in each static library
# and admits.  The Vigil runtime opens the store, so it links
# this library.  The store writes its files through the file door of
# fixy/os/Fs.h, whose system calls are in libfixy.a, so it links fixy.
add_library(crucible_cipher STATIC src/Cipher.cpp src/CipherGroup.cpp src/PlanLoad.cpp)
target_include_directories(crucible_cipher PUBLIC include/)
target_compile_definitions(crucible_cipher PRIVATE $<TARGET_PROPERTY:crucible,INTERFACE_COMPILE_DEFINITIONS>)
target_link_libraries(crucible_cipher PUBLIC fixy)
target_link_libraries(crucible_vigil PUBLIC crucible_cipher)
target_link_libraries(crucible PUBLIC crucible_cipher)

# No target links libstdc++exp.a, the archive of the parts of libstdc++ 16
# that libstdc++.so does not have: the contract runtime, and parts of
# <print>, <debugging>, <stacktrace> and <text_encoding>.  On 2026-10-09 no
# link of the Debug, Release, TSan, UBSan-strict or bench build took a member
# of it.  Each binary gets its contract handler from
# src/foundation/ContractHandler.cpp in libfoundation.a.  A use of a name
# that only the archive defines then fails its link.

# No target sets -fno-ipa-modref.  A benchmark got wrong code from the
# inline asm `"+m,r"` of its do_not_optimize helper.  The flag removed
# the symptom from a small reproducer, but not from the benchmark.  GCC
# PR124958 found the defect in that asm, not in GCC.  do_not_optimize in
# bench/bench_harness.h is an empty [[gnu::noipa]] function with no
# inline asm, so no flag is necessary.

# ╔═══════════════════════════════════════════════════════════════════╗
# ║  Crucible hardening — 300+ compiler/linker/sanitizer flags       ║
# ║                                                                   ║
# ║  GCC 16:   200+ individual warnings + contracts + reflection     ║
# ║            (only supported compiler — see misc/GUIDE.md, §I)      ║
# ║  +         sanitizers, linker hardening, FORTIFY, library checks ║
# ║                                                                   ║
# ║  "Every nanosecond matters. Every byte is accounted for.         ║
# ║   Every type is strong. Every pointer is checked."               ║
# ╚═══════════════════════════════════════════════════════════════════╝

# A configure with no preset also makes each warning an error.  Only a preset
# turns the option off, and the rule no-warning-off refuses such a preset
# unless its ledger admits it.
option(CRUCIBLE_WERROR "Treat warnings as errors" ON)
option(CRUCIBLE_ANALYZER
  "Enable GCC -fanalyzer for crucible and all targets that consume it (slow, opt-in)" OFF)

if(CRUCIBLE_ANALYZER)
  if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    message(FATAL_ERROR "CRUCIBLE_ANALYZER requires GCC because -fanalyzer is GCC-only")
  endif()
  message(STATUS "CRUCIBLE_ANALYZER=ON — GCC -fanalyzer enabled for crucible consumers")
endif()

# ── Sanitizer and verify builds (test presets only) ────────────────
#
# CRUCIBLE_SANITIZE (the default preset) puts ASan on every target of a
# Debug build, and UBSan on the test executables and the static libraries.
# CRUCIBLE_TSAN (the tsan preset) puts ThreadSanitizer on every target of a
# Debug build.  A shared library built under ASan or ThreadSanitizer loads
# only after the runtime, so the Python vessel loads the libraries of the
# release preset.
#
# CRUCIBLE_UBSAN_STRICT removes -fno-strict-overflow and puts the full
# UBSan set on every target.  -fno-strict-overflow defines signed overflow
# as wrapping.  In the other presets, the signed-integer-overflow check of
# UBSan cannot find an overflow.  This preset finds each wrapping signed
# add, and each report from it is a real defect.
#
# CRUCIBLE_VERIFY builds Release code with the contract families armed.
# The P2900 clauses, CRUCIBLE_PRE and CRUCIBLE_POST operate under
# `enforce`.  The preset also removes NDEBUG.  The build shows how the
# optimizer changes a checked program.
option(CRUCIBLE_SANITIZE
  "Put ASan on every target and UBSan on the tests and the static libraries in a Debug build" ON)
option(CRUCIBLE_TSAN
  "Put ThreadSanitizer on every target in a Debug build (not with CRUCIBLE_SANITIZE)" OFF)
option(CRUCIBLE_UBSAN_STRICT
  "Put the full UBSan set on every target, with signed overflow undefined (test preset)" OFF)
option(CRUCIBLE_VERIFY
  "Release code generation with the contract families armed (test preset)" OFF)
if(CRUCIBLE_TSAN AND CRUCIBLE_SANITIZE)
  message(FATAL_ERROR "CRUCIBLE_TSAN and CRUCIBLE_SANITIZE are separate presets: ThreadSanitizer cannot share a process with ASan")
endif()
if(CRUCIBLE_UBSAN_STRICT AND (CRUCIBLE_SANITIZE OR CRUCIBLE_TSAN))
  message(FATAL_ERROR "CRUCIBLE_UBSAN_STRICT is its own preset: set CRUCIBLE_SANITIZE and CRUCIBLE_TSAN to OFF")
endif()
if(CRUCIBLE_UBSAN_STRICT AND CRUCIBLE_ANALYZER)
  message(FATAL_ERROR "CRUCIBLE_UBSAN_STRICT and CRUCIBLE_ANALYZER are separate presets")
endif()

# The scope of the differential harness of the memory forms
# (test/foundation/memory_harness.h): split, the scope of each run of the
# suite, or whole, each size and each distance.  Two presets of the nightly
# take whole: no-bpf, whose AddressSanitizer checks each access of a form, and
# release-v4, whose forms take the masked arms of AVX-512BW.
set(CRUCIBLE_MEMORY_HARNESS "split" CACHE STRING "The scope of the harness of the memory forms: split or whole")
if(NOT CRUCIBLE_MEMORY_HARNESS MATCHES "^(split|whole)$")
  message(FATAL_ERROR "CRUCIBLE_MEMORY_HARNESS is ${CRUCIBLE_MEMORY_HARNESS}: give split or whole")
endif()

# The scope of the store on a disk whose syncs fail (test/test_cipher_lost_sync.cpp):
# short, some seeds of the random calls, or long, many seeds.  The preset no-bpf of
# the nightly takes long.
set(CRUCIBLE_DISK_MODEL "short" CACHE STRING "The scope of the store on a disk whose syncs fail: short or long")
if(NOT CRUCIBLE_DISK_MODEL MATCHES "^(short|long)$")
  message(FATAL_ERROR "CRUCIBLE_DISK_MODEL is ${CRUCIBLE_DISK_MODEL}: give short or long")
endif()

# The pointer pair checks of AddressSanitizer.  Each place that puts
# -fsanitize=address on a unit also gives it these flags: crucible_dialect
# below, the fuzz harnesses (test/fuzz/CMakeLists.txt) and the debug set of
# the flag matrix (test/layer/CMakeLists.txt).  The language defines the order
# and the difference of two addresses only in one array.  With the flags,
# each order compare and each subtraction of two addresses first calls the
# runtime, and the runtime ends the process with a report of an invalid
# pointer pair when the two addresses are in two objects.  The call reads the
# run-time option detect_invalid_pointer_pairs, and with no option it reports
# nothing.  The hook of src/foundation/os/Heap.cpp gives the option to each
# program that links an archive of the base (the link option of
# crucible_dialect below), the test launcher puts it at the end of
# ASAN_OPTIONS of each test (utils/assay/loop/teststep.py, the environment),
# and the fuzz runner gives it to each harness (utils/assay/loop/fuzz.py).
# The flags need -fsanitize=address, and they add no library to a link.  Each
# flag is a word of its own, so a reader of the word -fsanitize=address still
# finds that word.
#
# Limit of the checks.  The runtime knows the blocks of its allocator, the
# variables of a stack and the globals.  Two objects in one block, such as
# two objects of one arena block, and two objects in a map of the page
# source, give no report.  So a run with no report is no proof that each pair
# is in one object.
#
# False report.  For two addresses at most 2048 bytes apart, the runtime reads
# each poisoned byte between them as the edge of an object.  An owner that
# poisons its spare slots thus gets a report for a defined subtraction in one
# block.  The owners of the base count such slots through slots_between_ of
# foundation/core/Heap.h, which subtracts the addresses as numbers.
# std::vector poisons its spare capacity too, because each build with
# AddressSanitizer defines _GLIBCXX_SANITIZE_VECTOR.  A report whose first
# frame is in stl_vector.h or vector.tcc, with the two addresses in one block
# of operator new, is that false report, and no defect of the caller.  The
# operations that read the capacity give it: an insert of a range, a resize
# inside the capacity, reserve and capacity.  Write the code with push_back,
# or with a container of the base, which is the form for new code in each
# case.
set(CRUCIBLE_POINTER_PAIR_FLAGS -fsanitize=pointer-compare -fsanitize=pointer-subtract)

# ── The x86-64 level of a build ────────────────────────────────────
#
# CRUCIBLE_X86_LEVEL names the x86-64 level of a build: v1, v2, v3 or v4
# (the x86 levels of foundation/os/X86Level.h).  The last -march word of
# CMAKE_CXX_FLAGS gives the level: -march=x86-64 for v1, because GCC refuses
# the word x86-64-v1, and -march=x86-64-v2, -v3 and -v4 for the others.  GCC
# uses the last -march word, so that word must give the level, or the
# configure stops.  CMAKE_CXX_FLAGS of a level build holds no other -m word
# than -march and -mtune.  Thus the flags give each feature of the level and
# no feature above it, and the build is exact.
#
# The build kind ends with the word of the level (cmake/BuildLauncher.cmake),
# such as x86_64-release-v3.  Thus a build at a level gets a configuration of
# its own in the gate and in the ledger rows.
#
# Floor
#   The floor of an x86_64 build is x86-64-v3.  An x86_64 build with an
#   empty CRUCIBLE_X86_LEVEL and with no -march word in CMAKE_CXX_FLAGS
#   gets the level v3, and the configure puts -march=x86-64-v3 at the end of
#   CMAKE_CXX_FLAGS.  The preset default and each preset that inherits it
#   build at the floor, such as tsan, ubsan-strict and bench-fuzz.  Their
#   kinds then end with -v3, such as x86_64-debug-asan-v3.  The floor is no
#   value of the cache.  A preset puts its values into the cache only at
#   the first configure of its build directory.  So a build directory of an
#   earlier configure also moves to the floor, such as a build of the gate.
#   The floor is a rule of this file and not a value of the preset default,
#   because that preset also configures an aarch64 host.
#   An empty value with a -march word, such as -march=native, gives no level,
#   and such a build has no word in its kind.  A build for a processor other
#   than x86_64 has no level.  The shipped levels are v1 to v4, the presets
#   release-v1 to release-v4.
set(CRUCIBLE_X86_LEVEL "" CACHE STRING
  "The x86-64 level that the last -march word of CMAKE_CXX_FLAGS gives: v1, v2, v3 or v4.  Empty gives the floor v3 to an x86_64 build with no -march word")
set_property(CACHE CRUCIBLE_X86_LEVEL PROPERTY STRINGS "" v1 v2 v3 v4)
string(REGEX MATCH "(^| )-march=" _crucible_has_march "${CMAKE_CXX_FLAGS}")
if(CRUCIBLE_X86_LEVEL STREQUAL "" AND NOT _crucible_has_march AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  set(CRUCIBLE_X86_LEVEL v3)
  string(STRIP "${CMAKE_CXX_FLAGS} -march=x86-64-v3" CMAKE_CXX_FLAGS)
  message(STATUS "x86-64 level: v3, the floor of the tree, so CMAKE_CXX_FLAGS ends with -march=x86-64-v3")
endif()
if(NOT CRUCIBLE_X86_LEVEL STREQUAL "")
  if(NOT CRUCIBLE_X86_LEVEL MATCHES "^v[1234]$")
    message(FATAL_ERROR "CRUCIBLE_X86_LEVEL is '${CRUCIBLE_X86_LEVEL}'. The values are empty, v1, v2, v3 and v4.")
  endif()
  if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    message(FATAL_ERROR "CRUCIBLE_X86_LEVEL is '${CRUCIBLE_X86_LEVEL}', and the target processor is "
                        "'${CMAKE_SYSTEM_PROCESSOR}'. Give a level only to an x86_64 build.")
  endif()
  if(CRUCIBLE_X86_LEVEL STREQUAL "v1")
    set(_crucible_level_march "-march=x86-64")
  else()
    set(_crucible_level_march "-march=x86-64-${CRUCIBLE_X86_LEVEL}")
  endif()
  string(REGEX MATCHALL "-march=[^ ]+" _crucible_march_words "${CMAKE_CXX_FLAGS}")
  set(_crucible_last_march "")
  if(_crucible_march_words)
    list(GET _crucible_march_words -1 _crucible_last_march)
  endif()
  if(NOT _crucible_last_march STREQUAL _crucible_level_march)
    message(FATAL_ERROR "CRUCIBLE_X86_LEVEL is '${CRUCIBLE_X86_LEVEL}', and the last -march word of CMAKE_CXX_FLAGS "
                        "('${CMAKE_CXX_FLAGS}') is '${_crucible_last_march}'. Put ${_crucible_level_march} "
                        "last in CMAKE_CXX_FLAGS, or give the level that the flags give.")
  endif()
  string(REGEX MATCHALL "(^| )-m[^ ]+" _crucible_m_words "${CMAKE_CXX_FLAGS}")
  foreach(_crucible_m_word IN LISTS _crucible_m_words)
    string(STRIP "${_crucible_m_word}" _crucible_m_word)
    if(NOT _crucible_m_word MATCHES "^-m(arch|tune)=")
      message(FATAL_ERROR "CRUCIBLE_X86_LEVEL is '${CRUCIBLE_X86_LEVEL}', and CMAKE_CXX_FLAGS ('${CMAKE_CXX_FLAGS}') "
                          "holds the word '${_crucible_m_word}'. A level build takes the features of its -march word "
                          "only, so remove the word, or give the build no level.")
    endif()
  endforeach()
endif()

# ── The floor of aarch64 ───────────────────────────────────────────
#
# The floor of an aarch64 build is Armv8.1-A, which brings the LSE atomics.
# Each HPC host that the tree targets has LSE: Neoverse N1 and each later
# Neoverse core, and Grace.  An aarch64 build with no -march word and no
# -mcpu word in CMAKE_CXX_FLAGS gets CRUCIBLE_AARCH64_FLOOR_MARCH at the end
# of CMAKE_CXX_FLAGS, such as each build of the presets syntax-aarch64 and
# aarch64.  A build with such a word keeps it, such as -march=native of the
# preset release on an aarch64 host.  foundation/Platform.h refuses each
# aarch64 target with no LSE, so a word below the floor stops the compile.
# Each aarch64 unit also compiles each atomic in line (243 of
# cmake/CodeFlags.cmake).  The floor does not apply to an x86_64 build.
set(CRUCIBLE_AARCH64_FLOOR_MARCH -march=armv8.1-a)
string(REGEX MATCH "(^| )-m(arch|cpu)=" _crucible_has_aarch64_level "${CMAKE_CXX_FLAGS}")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64" AND NOT _crucible_has_aarch64_level)
  string(STRIP "${CMAKE_CXX_FLAGS} ${CRUCIBLE_AARCH64_FLOOR_MARCH}" CMAKE_CXX_FLAGS)
  message(STATUS "aarch64 floor: Armv8.1-A with LSE, so CMAKE_CXX_FLAGS ends with ${CRUCIBLE_AARCH64_FLOOR_MARCH}")
endif()

# ── Asm dump (gitignored, opt-in) ──────────────────────────────────
#
# When -DCRUCIBLE_DUMP_ASM=ON, post-build steps for every test +
# bench target run `objdump -d -M intel` on the linked binary and
# drop the .s file (plus copy of the primary source) under
# build/asm-dump/.  The build/ dir is .gitignore'd; this is a dev-
# time inspection tool for compiler output / asm-comparison work
# (e.g., verifying typed wrapper compiles to identical machine code
# as bare).
#
# Usage:
#   cmake --preset default -DCRUCIBLE_DUMP_ASM=ON
#   cmake --build --preset default
#   ls build/asm-dump/   # one .s + one .cpp per test/bench target
#
# Each .s file contains the full Intel-syntax disassembly of the
# linked binary, with all kept symbols.  No build links with LTO, so
# the code of each function is the code of its object file.
# Default OFF — every objdump invocation adds 100s of ms; opt-in for
# asm-comparison.
option(CRUCIBLE_DUMP_ASM
    "Dump objdump output of every test/bench to build/asm-dump/" OFF)

if(CRUCIBLE_DUMP_ASM)
    set(CRUCIBLE_ASM_DUMP_DIR "${CMAKE_BINARY_DIR}/asm-dump")
    file(MAKE_DIRECTORY "${CRUCIBLE_ASM_DUMP_DIR}")
    message(STATUS "CRUCIBLE_DUMP_ASM=ON — asm dumps will be written to ${CRUCIBLE_ASM_DUMP_DIR}")
endif()

# Helper called by crucible_test / crucible_bench.  No-op when
# CRUCIBLE_DUMP_ASM is OFF.  Emits two files into CRUCIBLE_ASM_DUMP_DIR:
#   ${target}.s   — Intel-syntax disassembly of the linked binary.
#   ${target}.cpp — copy of the primary source for side-by-side review.
function(crucible_dump_asm target)
    if(CRUCIBLE_DUMP_ASM)
        # Resolve source absolute path NOW so the post-build copy
        # doesn't need to interpret a generator expression against
        # the build dir's CWD.
        get_target_property(_srcs ${target} SOURCES)
        list(GET _srcs 0 _primary_src)
        if(NOT IS_ABSOLUTE "${_primary_src}")
            set(_primary_src "${CMAKE_CURRENT_SOURCE_DIR}/${_primary_src}")
        endif()

        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E echo "─── asm dump: ${target} ───────────────────"
            COMMAND objdump -d --no-show-raw-insn -M intel
                    $<TARGET_FILE:${target}>
                    > "${CRUCIBLE_ASM_DUMP_DIR}/${target}.s"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${_primary_src}"
                    "${CRUCIBLE_ASM_DUMP_DIR}/${target}.cpp"
            BYPRODUCTS
                "${CRUCIBLE_ASM_DUMP_DIR}/${target}.s"
                "${CRUCIBLE_ASM_DUMP_DIR}/${target}.cpp"
            COMMENT "Dumping asm for ${target} → ${CRUCIBLE_ASM_DUMP_DIR}/${target}.s"
            VERBATIM)
    endif()
endfunction()

# ═══════════════════════════════════════════════════════════════
# Section 0: Debug optimization override
#
# -O1 over -Og or -O0:
#   * inlining is enabled (`-finline-functions`).  This is load-
#     bearing for the safety-wrapper substrate — Linear / Refined /
#     Tagged / Stale / Graded only collapse to zero cost when their
#     accessor templates inline.  At -Og only `-finline-functions-
#     called-once` is on, leaving the wrappers as real function
#     calls; runtime tests that exercise wrapper-heavy paths run
#     2-5× slower for the same compile cost.
#   * compile time is within a few percent of -Og — the project's
#     bottleneck is template instantiation in the C++ frontend, not
#     codegen, so the optimization-level dial barely moves it.
#   * sanitizers (ASan, UBSan, TSan) and contracts (P2900R14) are
#     unaffected by -O level.
#   * _FORTIFY_SOURCE=3 still fires at -O1 (it requires any -O>=1).
# ═══════════════════════════════════════════════════════════════
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(CMAKE_CXX_FLAGS_DEBUG "-g -O1" CACHE STRING "" FORCE)
endif()

# The code generation flags of the dialect have one definition, in
# cmake/CodeFlags.cmake.  The sections below apply its lists, and the
# constant-time tests of test/ct apply the same lists.
include(cmake/CodeFlags.cmake)

# The lowering probe of test/lowering compiles its aarch64 target with the
# floor word and the atomic flags of an aarch64 build.  The cache of each
# build holds the words, also the cache of an x86_64 build.
set(CRUCIBLE_AARCH64_FLOOR_FLAGS ${CRUCIBLE_AARCH64_FLOOR_MARCH} ${CRUCIBLE_AARCH64_ATOMIC_FLAGS}
    CACHE INTERNAL "The floor word and the atomic flags of an aarch64 build, for test/lowering/check_lowering.py")

# ═══════════════════════════════════════════════════════════════
# Section 1: Common flags — GCC 16
#            53 warning flags + the code flags of each build
# ═══════════════════════════════════════════════════════════════
# The warning flags of this section and -Werror are the INTERFACE library
# crucible_warnings, which crucible_dialect links.  A target that cannot
# link crucible_dialect, such as a constant-time test of test/ct that takes
# no sanitizer flag, links crucible_warnings.  So each unit of the tree turns
# on the warnings that carry a fact for the C++ surface (-Wattributes, the
# conversion family and the dangling family) and makes them errors.  The
# rule no-warning-off of the build engine refuses a unit of the tree that
# does not.
add_library(crucible_warnings INTERFACE)
target_link_libraries(crucible_dialect INTERFACE crucible_warnings)
target_compile_options(crucible_warnings INTERFACE
  # ── 1.1  Baseline (3) ──────────────────────────────────────
  -Wall                                #   1
  -Wextra                              #   2
  -Wpedantic                           #   3

  # ── 1.2  Type conversion safety (10) ───────────────────────
  -Wconversion                         #   4  implicit narrowing/widening
  -Wsign-conversion                    #   5  signed ↔ unsigned implicit
  -Wdouble-promotion                   #   6  float → double implicit
  -Wfloat-conversion                   #   7  float ↔ int implicit
  -Wfloat-equal                        #   8  == on floats
  -Wsign-compare                       #   9  signed vs unsigned compare
  -Wsign-promo                         #  10  unsigned→signed overload
  -Wold-style-cast                     #  11  C-style cast
  -Wcast-align                         #  12  alignment-increasing cast
  -Wcast-qual                          #  13  cast discards const

  # ── 1.3  Enum safety (6) ───────────────────────────────────
  # -Wswitch-enum asks each switch on an enumeration to name each
  # enumerator, also when the switch has a default arm.  Thus a new
  # enumerator needs a decision at each switch on its enumeration, and no
  # default arm takes it with no review.  The default arm stays for a value
  # that names no enumerator (-Wswitch-default).
  -Wswitch-enum                        #  14  an enumerator with no case
  -Wswitch-default                     #  15  no default in switch
  -Wimplicit-fallthrough               #  16  missing [[fallthrough]]
  -Wenum-conversion                    #  17  enum type conversion
  -Wenum-compare                       #  18  comparing different enums
  -Wdeprecated-enum-enum-conversion    #  19  arithmetic on enums

  # ── 1.4  Null / pointer (3) ────────────────────────────────
  -Wnull-dereference                   #  20  null deref paths
  -Wzero-as-null-pointer-constant      #  21  0 instead of nullptr
  -Wpointer-arith                      #  22  void/func ptr arith

  # ── 1.5  Initialization (2) ────────────────────────────────
  -Wuninitialized                      #  23  use before init
  -Wshadow                             #  24  shadowed variables

  # ── 1.6  Format strings (2) ────────────────────────────────
  -Wformat=2                           #  25  security + type checks
  -Wformat-signedness                  #  26  sign mismatch in format

  # ── 1.7  Unused / redundant (5) ────────────────────────────
  -Wundef                              #  27  #if on undefined macro
  -Wunused                             #  28  unused anything
  -Wunused-macros                      #  29  unused #define
  -Wredundant-decls                    #  30  redundant declarations
  -Wmissing-declarations               #  31  no prior declaration

  # ── 1.8  Class / OOP (6) ───────────────────────────────────
  -Wnon-virtual-dtor                   #  32  no virtual dtor
  -Wdelete-non-virtual-dtor            #  33  delete via base
  -Woverloaded-virtual                 #  34  hides base virtual
  -Wsuggest-override                   #  35  missing override
  -Wdeprecated-copy                    #  36  deprecated copy op
  -Wdeprecated-copy-dtor              #  37  deprecated copy + dtor

  # ── 1.9  Miscellaneous (16) ────────────────────────────────
  -Wmismatched-tags                    #  38  struct/class mismatch
  -Wchar-subscripts                    #  39  char as array index
  -Wreturn-type                        #  40  missing return value
  -Wstrict-aliasing=2                  #  41  aliasing violations
  -Wtype-limits                        #  42  comparison always t/f
  -Wvla                                #  43  variable-length arrays
  -Wextra-semi                         #  44  redundant semicolons
  -Wself-move                          #  45  move-to-self
  -Wstack-protector                    #  46  stack protector fail
  -Wdeprecated                         #  47  deprecated features
  -Wmissing-include-dirs               #  48  -I dir doesn't exist
  -Wwrite-strings                      #  49  string literal → char*
  -Wpacked                             #  50  packed struct issues
  -fdiagnostics-show-option            #  65  show -W flag in diagnostic
)
target_compile_options(crucible_dialect INTERFACE
  # ── 1.10  Hardening — all builds ───────────────────────────
  ${CRUCIBLE_CODE_FLAGS}               #  53-64, 194, 195, 198, 203, 229, 243  cmake/CodeFlags.cmake
)

if(CRUCIBLE_WERROR)
  # Each target that consumes the dialect or crucible_warnings gets -Werror:
  # the library, the tests, the benches, the tools and the constant-time
  # tests.  No target has an exception.
  target_compile_options(crucible_warnings INTERFACE -Werror)
endif()

# ═══════════════════════════════════════════════════════════════
# Section 2: GCC 16 — maximum paranoia
#            220+ individual warning / hardening flags
# ═══════════════════════════════════════════════════════════════
# The operation limit of one constant evaluation is
# CRUCIBLE_CONSTEXPR_OPS_LIMIT, the GCC default, and flag 201 below applies
# it to each translation unit and, through the compile database, to each
# negative fixture.  The session oracle reads the value from the line of
# the set() below (utils/assay/oracle/probe.py), so keep that line in its
# shape.  An evaluation of more operations stops the compile.  A
# translation unit that needs more takes a source-file COMPILE_OPTIONS
# property -fconstexpr-ops-limit=N beside this comment, with its reason.  A
# source property comes last on the compile line, so its limit wins.  No unit
# takes such a property.
include(cmake/Guards.cmake)
include(cmake/NegativeFixtures.cmake)
set(CRUCIBLE_CONSTEXPR_OPS_LIMIT 33554432)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  target_compile_options(crucible_dialect INTERFACE
    # ── 3.1  Type conversion (7) ─────────────────────────────
    # -Wconversion-extra (Fortran-only), -Wenum-int-mismatch (C-only),
    # -Wabsolute-value (C-only), -Woverride-init (C-only),
    # -Wunterminated-string-initialization (C-only) dropped — GCC emits
    # "valid for C/ObjC but not for C++" for each on every TU.
    -Warith-conversion                  # 104  arith conversion lossy
    -Wlogical-op                        # 107  suspicious logical ops
    -Wduplicated-cond                   # 108  duplicate if/else cond
    -Wduplicated-branches               # 109  identical branches
    -Wbool-compare                      # 110  bool vs int compare
    -Wbool-operation                    # 111  suspicious bool op
    -Wuseless-cast                      # 112  cast to same type

    # ── 3.2  Initialization (2) ──────────────────────────────
    -Wmaybe-uninitialized               # 113  might-be-uninit
    -Wtrivial-auto-var-init             # 114  auto-init var warnings

    # ── 3.3  Bounds / overflow (8) ───────────────────────────
    -Warray-bounds=2                    # 115  aggressive OOB
    -Wshift-overflow=2                  # 116  shift overflow
    -Wstringop-overflow=4               # 117  stringop overflow
    -Wstrict-overflow=2                 # 118  signed overflow opt
    -Wformat-overflow=2                 # 119  sprintf overflow
    -Wformat-truncation=2               # 120  snprintf truncation
    -Wzero-length-bounds                # 121  zero-length array OOB
    -Wstringop-overread                 # 122  read past end of array

    # ── 3.4  Memory / class (7) ──────────────────────────────
    -Wclass-memaccess                   # 123  memcpy non-trivial
    -Wplacement-new=2                   # 124  placement-new into small
    -Walloc-zero                        # 125  alloc(0) usage
    -Walloca                            # 126  alloca usage
    -Wdangling-reference                # 127  dangling reference
    -Wuse-after-free=3                  # 128  use-after-free (aggressive)
    -Wmismatched-new-delete             # 129  new[]/delete mismatch

    # ── 3.5  Stack (3) ───────────────────────────────────────
    -Wstack-usage=524288                # 130  func stack > 512KB (bg thread has 2MB)
    -Wtrampolines                       # 131  trampoline generation
    -Walloca-larger-than=4096           # 132  large alloca

    # ── 3.6  Pointer / address (6) ───────────────────────────
    -Waddress                           # 133  suspicious address use
    -Waddress-of-packed-member          # 134  unaligned member addr
    -Wpointer-compare                   # 135  ptr == "string"
    -Wreturn-local-addr                 # 136  return addr of local
    -Wsizeof-pointer-div                # 137  sizeof(ptr)/sizeof(*ptr)
    -Wsizeof-pointer-memaccess          # 138  sizeof(ptr) in memcpy

    # ── 3.7  Format (2) ─────────────────────────────────────
    -Wformat-nonliteral                 # 139  non-literal format str
    -Wformat-security                   # 140  format as argument

    # ── 3.8  String / sizeof (5) ─────────────────────────────
    -Wstring-compare                    # 141  suspicious strcmp
    -Wstringop-truncation               # 142  strncpy truncation
    -Wsizeof-array-argument             # 143  sizeof on array param
    -Wsizeof-array-div                  # 144  sizeof(arr)/sizeof(T)
    -Wrestrict                          # 145  restrict violation

    # ── 3.9  Class / OOP extras (10) ─────────────────────────
    -Wredundant-tags                    # 146  redundant struct/class
    -Wredundant-move                    # 147  unnecessary std::move
    -Wpessimizing-move                  # 148  std::move prevents RVO
    -Wvirtual-move-assign               # 149  virtual base move
    -Wregister                          # 150  register storage class
    -Wvolatile                          # 151  deprecated volatile
    -Wrange-loop-construct              # 152  range-for improvements
    -Wvexing-parse                      # 153  most-vexing-parse
    -Wtemplate-id-cdtor                 # 154  template-id in ctor/dtor

    # ── 3.10  Attributes / suggestions (7) ───────────────────
    # No build takes -Wsuggest-attribute=cold.  GCC suggests the cold
    # attribute for a function when each path of the function reaches a
    # cold call.  GCC reads those paths after the inlining and the static
    # prediction of the target, and a profile changes them too.  The same
    # source gave the warning on main() of test/test_pool_allocator.cpp in
    # the aarch64 Release build and none on x86_64.  A warning that
    # depends on the target cannot be an error, because no host builds
    # each target.  Each other suggestion below stays an error.
    # Review rule: a function that a hot caller calls on its normal path
    # has no cold attribute.  GCC compiles a caller that reaches a cold
    # call on each path as an unlikely function, for size.
    -Wattribute-alias=2                 # 156  alias type mismatch
    -Wsuggest-attribute=noreturn        # 157  suggest [[noreturn]]
    -Wsuggest-attribute=format          # 158  suggest format attr
    -Wsuggest-attribute=malloc          # 160  suggest malloc attr
    -Wsuggest-attribute=returns_nonnull # 161  suggest returns_nonnull
    -Wsuggest-final-types               # 162  suggest final class
    -Wsuggest-final-methods             # 163  suggest final method

    # ── 3.11  Miscellaneous GCC (22) ─────────────────────────
    -Wnoexcept                          # 164  noexcept-expr false
    -Wsubobject-linkage                 # 165  subobject linkage
    -Wsized-deallocation                # 166  no sized dealloc
    -Wstrict-null-sentinel              # 167  NULL as sentinel
    -Warray-compare                     # 168  array == array
    -Warray-parameter=2                 # 169  array param mismatch
    -Wvla-parameter                     # 170  VLA param mismatch
    -Wcatch-value=3                     # 171  catch by value
    -Wextra-semi                        # 172  extra semicolons (gcc)
    -Wshift-count-negative              # 173  negative shift count
    -Wshift-count-overflow              # 174  shift count ≥ width
    -Wshift-negative-value              # 175  shift of negative val
    -Wsequence-point                    # 178  undefined eval order
    -Wvarargs                           # 179  va_arg problems
    -Wattributes                        # 180  attribute warnings
    -Wattribute-warning                 # 181  user attribute warn
    -Wbuiltin-declaration-mismatch      # 182  wrong builtin decl
    -Wbuiltin-macro-redefined           # 183  redefine __LINE__ etc
    -Wmisleading-indentation            # 184  misleading indent
    -Wunused-but-set-parameter          # 185  param set but unused
    -Wunused-but-set-variable           # 186  var set but unused
    -Wunused-const-variable=2           # 187  unused static const

    # ── 3.12  Overflow / safety (5) ──────────────────────────
    # The limit is PTRDIFF_MAX, the GCC default.  The block on this flag
    # before the hardening flags tells why a lower limit gives warnings.
    -Walloc-size-larger-than=9223372036854775807 # 188  alloc > PTRDIFF_MAX
    -Wstrict-flex-arrays                # 189  flex array discipline
    -Wpacked-not-aligned                # 191  packed+aligned conflict
    # -Wabi-tag dropped: Cipher owns std::string which carries the cxx11
    # ABI tag transitively; the warning appears on every accessor that
    # returns string&, adding no signal.  Real ABI breaks show up as link
    # errors anyway.  -Wabi=0 is retained for all compat warnings.
    -Wabi=0                             # 193  all ABI compat warnings
    # foundation::simd uses over-wide [[gnu::vector_size]] vectors (e.g. the
    # logical 64-byte i64x8) that GCC lowers to the target's native width.
    # Returning/passing such a vector by value when the TU's -march is
    # narrower than the vector triggers -Wpsabi ("vector ABI changed").
    # This is benign: every TU in one binary is compiled with the same
    # flags, so the ABI is internally consistent (libstdc++'s own <simd>
    # relies on the identical suppression).  Without this, the no-march
    # default/tsan/analyzer presets fail on the 64-byte select() return.
    -Wno-psabi                          # 193b portable wide-vector facade

    # ── 3.13  GCC hardening flags ────────────────────────────
    # 194, 195, 198, 203 and 243 are in CRUCIBLE_CODE_FLAGS (section 1.10).
    # A Debug build does not take CRUCIBLE_RELEASE_CODE_FLAGS (196, and the
    # trap checks of 196b).  No build takes 197.  cmake/CodeFlags.cmake tells
    # why.
    "$<$<NOT:$<CONFIG:Debug>>:${CRUCIBLE_RELEASE_CODE_FLAGS}>"  # 196  cmake/CodeFlags.cmake
    "$<$<NOT:$<CONFIG:Debug>>:${CRUCIBLE_RELEASE_TRAP_FLAGS}>"  # 196b cmake/CodeFlags.cmake
    -fdiagnostics-color=always          # 199  colored output
    -ftemplate-backtrace-limit=0        # 200  full template errors
    -fconstexpr-ops-limit=${CRUCIBLE_CONSTEXPR_OPS_LIMIT}  # 201  the operation limit of section 2
    -Wvolatile                          # 204  deprecated volatile use
    -Wvla-larger-than=0                 # 205  reject all VLAs

    # ── 3.14  Source integrity / C++ template tripwires (20) ─────
    -Wbidi-chars=any                    # 206  reject bidi-control source spoofing
    -Wnormalized=nfkc                   # 207  Unicode identifiers normalize safely
    -Winvalid-utf8                      # 208  malformed UTF-8 in source
    -Wdate-time                         # 209  nondeterministic __DATE__/__TIME__
    -Wmissing-requires                  # 210  likely missing requires keyword
    -Wmissing-template-keyword          # 211  dependent template call ambiguity
    -Wcomma-subscript                   # 212  deprecated comma in subscript
    -Wdeprecated-enum-float-conversion  # 213  enum/float arithmetic drift
    -Wconversion-null                   # 214  NULL converted to non-pointer
    -Wdefaulted-function-deleted        # 215  defaulted function is deleted
    -Wdelete-incomplete                 # 216  delete incomplete type
    -Winit-list-lifetime                # 217  initializer_list lifetime hazards
    -Winfinite-recursion                # 218  provable infinite recursion
    -Winvalid-constexpr                 # 219  invalid constexpr path
    -Wreorder                           # 220  ctor init order differs from members
    -Wdangling-pointer=2                # 221  dangling pointer dataflow
    -Waligned-new=all                   # 222  overaligned allocation mismatch
    -Wmismatched-dealloc                # 223  malloc/free family mismatch
    -Wmaybe-musttail-local-addr         # 224  musttail with local address hazard
    -Wconditionally-supported           # 225  conditionally-supported C++ construct
  )

  # ── 3.15  Library hardening — libstdc++ ────────────────────
  target_compile_definitions(crucible_dialect INTERFACE
    $<$<CONFIG:Debug>:
      _GLIBCXX_ASSERTIONS=1             # 226  vector[]/string[] bounds
      _GLIBCXX_SANITIZE_VECTOR=1        # 227  vector realloc poison
    >
  )

  # ── 3.16  GCC static analyzer (opt-in, slow) ─────────────────
  #
  # Applied PUBLICly to `crucible` so the header-heavy runtime is
  # analyzed through real consumers: tests, Vessel, examples, fuzzers,
  # tools, and benches when those trees are enabled.  The analyzer
  # preset disables sanitizers and benches by default; use it as a
  # diagnostic pass, not as the normal fast edit/build loop.
  #
  # -fdiagnostics-add-output=sarif writes each diagnostic of a compile
  # into a SARIF file beside its object, in addition to the text output:
  # the object NAME.cpp.o gives NAME.cpp.cpp.sarif.  The rule analyzer
  # of utils/registry.txt counts the findings of those files.  The
  # preset compiles with no ccache, because a ccache hit gives back the
  # text of the warnings and no SARIF file.
  if(CRUCIBLE_ANALYZER)
    set(CRUCIBLE_ANALYZER_FLAGS
      -fanalyzer
      -fdiagnostics-add-output=sarif
      -Wanalyzer-double-free
      -Wanalyzer-double-fclose
      -Wanalyzer-free-of-non-heap
      -Wanalyzer-null-dereference
      -Wanalyzer-possible-null-dereference
      -Wanalyzer-null-argument
      -Wanalyzer-possible-null-argument
      -Wanalyzer-use-after-free
      -Wanalyzer-malloc-leak
      -Wanalyzer-file-leak
      -Wanalyzer-fd-leak
      -Wanalyzer-fd-use-after-close
      -Wanalyzer-fd-double-close
      -Wanalyzer-fd-access-mode-mismatch
      -Wanalyzer-fd-type-mismatch
      -Wanalyzer-fd-phase-mismatch
      -Wanalyzer-fd-use-without-check
      -Wanalyzer-tainted-array-index
      -Wanalyzer-tainted-allocation-size
      -Wanalyzer-tainted-divisor
      -Wanalyzer-tainted-offset
      -Wanalyzer-tainted-size
      -Wanalyzer-tainted-assertion
      -Wanalyzer-shift-count-negative
      -Wanalyzer-shift-count-overflow
      -Wanalyzer-deref-before-check
      -Wanalyzer-undefined-behavior-ptrdiff
      -Wanalyzer-infinite-loop
      -Wanalyzer-infinite-recursion
      -Wanalyzer-va-arg-type-mismatch
      -Wanalyzer-va-list-exhausted
      -Wanalyzer-va-list-leak
      -Wanalyzer-va-list-use-after-va-end
      -Wanalyzer-out-of-bounds
      -Wanalyzer-overlapping-buffers
      -Wanalyzer-exposure-through-output-file
      -Wanalyzer-exposure-through-uninit-copy
      -Wanalyzer-write-to-const
      -Wanalyzer-write-to-string-literal
      -Wanalyzer-use-of-uninitialized-value
      -Wanalyzer-use-of-pointer-in-stale-stack-frame
      -Wanalyzer-mismatching-deallocation
      -Wanalyzer-allocation-size
      -Wanalyzer-stale-setjmp-buffer
      -Wanalyzer-jump-through-null
      -Wanalyzer-putenv-of-auto-var
      -Wanalyzer-throw-of-unexpected-type
      -Wanalyzer-unsafe-call-within-signal-handler
      -Wanalyzer-imprecise-fp-arithmetic
      -Wanalyzer-undefined-behavior-strtok
    )
    target_compile_options(crucible_dialect INTERFACE ${CRUCIBLE_ANALYZER_FLAGS})
  endif()
endif()

# ═══════════════════════════════════════════════════════════════
# Section 4: FORTIFY_SOURCE + defines — both compilers
# ═══════════════════════════════════════════════════════════════
target_compile_definitions(crucible_dialect INTERFACE
  ${CRUCIBLE_CODE_DEFINITIONS}          # 228  cmake/CodeFlags.cmake
)

# The CRUCIBLE_PGO block at the head of this file computes these.  Both
# lists are empty when CRUCIBLE_PGO is off.  They come after the warning
# set above, because GCC takes the last of -Wfoo and -Wno-foo, and the
# use flags switch one of those warnings off.
if(_CRUCIBLE_PGO_COMPILE_FLAGS)
  target_compile_options(crucible_dialect INTERFACE ${_CRUCIBLE_PGO_COMPILE_FLAGS})
endif()
if(_CRUCIBLE_PGO_LINK_FLAGS)
  target_link_options(crucible_dialect INTERFACE ${_CRUCIBLE_PGO_LINK_FLAGS})
endif()
if(_CRUCIBLE_PGO_COMPILE_DEFINITIONS)
  target_compile_definitions(crucible_dialect INTERFACE ${_CRUCIBLE_PGO_COMPILE_DEFINITIONS})
endif()

# ═══════════════════════════════════════════════════════════════
# Section 5: The fill of automatic variables
#
# Each build takes the fill of a local with no initializer (229, P2795R5)
# from CRUCIBLE_CODE_FLAGS of cmake/CodeFlags.cmake, so this section has no
# flag of its own.  The fill is zero in each preset other than ubsan-strict,
# which takes the pattern fill, so that a test sees a read of such a local.
# ═══════════════════════════════════════════════════════════════

# ═══════════════════════════════════════════════════════════════
# Section 6: Release-only — contract policy
#
# Release evaluates every P2900 clause and reports a violation through
# `handle_contract_violation`.  Read the "Read this" paragraph below
# for what happens next, which is not what the flag's name implies.  A
# translation unit leaves this policy only by appearing in
# CRUCIBLE_CONTRACT_IGNORE_TUS, applied in Section 6b at the foot of
# this file.
#
# This inverts the previous default.  Until 2026-09-14 this block set
# `=ignore` PUBLIC for the whole of Release, under a comment that read
# "Boundary TUs that want enforcement flip this."  No translation unit
# ever flipped it, and no `#pragma GCC contract_evaluation_semantic`
# exists anywhere in include/ or src/, so every P2900 clause in the
# library was dead in the build we ship — on 2026-09-14 that was 179
# of them, 145 `pre` + 5 `post` + 29 `contract_assert`, counted over
# include/ and src/ with comment lines dropped.  Re-derive rather than
# trust that figure; it moves with every commit.  What does not move
# is the shape of the problem: an opt-in list that nobody opts into is
# not a policy.  An opt-out list is auditable, because it is short and
# each entry has to carry its justification at the point of exemption.
#
# `observe` costs one predicate evaluation and one not-taken branch per
# guarded call.  Every source file in the `crucible` static library is
# cold — cntp, topology, observe, cog — and none of them
# instantiate the recording chain, so that branch lands where nobody is
# counting nanoseconds.
#
# Read this before assuming "log and continue".  P2900 says `observe`
# evaluates, reports, and resumes.  This project's handler does not
# resume: `handle_contract_violation` in src/foundation/ContractHandler.cpp is
# `[[gnu::weak, noreturn]]` and ends in `std::abort()`.  So a Release
# binary under this flag checks and dies, which is stronger than the
# word "observe" suggests and is the behaviour this build now ships.
# Making Release genuinely continue means giving that handler a
# returning definition — it is weak, so a program can override it —
# and that is a deliberate decision about production failure policy,
# not a side effect to make here.
#
# The body-level CRUCIBLE_PRE / CRUCIBLE_POST family
# (include/foundation/contracts/{Pre,Post}.h) obeys this flag too.  Its
# runtime arm is a language contract clause, so a precondition does its
# check in a Release library as it does in Debug.  NDEBUG has no effect
# on that family.  A translation unit leaves it only through
# CRUCIBLE_CONTRACT_IGNORE_OPTIONS, which sets the flag and the define
# that the family reads.
#
# Two caveats this flag does not cover, recorded here so the next
# reader does not mistake the scope:
#
#   1. CRUCIBLE_FATAL_INVARIANT checks in every mode, under NDEBUG and
#      under each contract semantic, and this flag does not change it.
#   2. Test executables compile with `-UNDEBUG` (see test/CMakeLists.txt),
#      so a check that a header keys on NDEBUG is armed in a Release test
#      binary and is not armed in a Release library or vessel binary.  The
#      check macros of the base have no such key.
# ═══════════════════════════════════════════════════════════════
#
# A consumer with the property CRUCIBLE_CONTRACT_IGNORE gets no semantic
# flag from this block.  crucible_contract_ignore_target() of
# cmake/ContractSemantic.cmake sets the property and gives the target the
# ignore flag.  This flag is a usage requirement, and CMake puts it after the
# options of the consumer.  GCC uses the last flag, so without the property
# the ignore flag of the consumer has no effect.
if(CMAKE_BUILD_TYPE MATCHES "Release")
  if(CRUCIBLE_VERIFY)
    set(_crucible_release_contract_semantic enforce)
  else()
    set(_crucible_release_contract_semantic observe)
  endif()
  target_compile_options(crucible_dialect INTERFACE
    "$<$<NOT:$<BOOL:$<TARGET_PROPERTY:${CRUCIBLE_CONTRACT_IGNORE_PROPERTY}>>>:-fcontract-evaluation-semantic=${_crucible_release_contract_semantic}>"
  )
endif()

# ── Sanitizers on every target that links crucible_dialect ───────
#
# This block puts the flags on crucible_dialect.  The checks then apply to
# the static libraries as well as to the tests.  A library that is not
# instrumented hides its overflows from ASan and its races from
# ThreadSanitizer.
#
# The default preset puts UBSan on the test executables (the crucible_test
# factory) and on the static libraries.  A body in a source file of a library
# then takes the same checks as a body in a header, which a test compiles.
# The units compile with no RTTI, so UBSan has no check of a dynamic type, and
# an instrumented library defines no typeinfo.  A link of such a library needs
# the runtime of UBSan, so each link of the preset takes the flags.  The strict
# preset puts the full UBSan set on every target.  The -fsanitize=undefined
# set of GCC does not include float-cast-overflow, float-divide-by-zero and
# bounds-strict, and the strict preset names them.  test/shape/CMakeLists.txt
# gives CRUCIBLE_LIBRARY_CHECKS to the probe of the core families, which takes
# the flags of the foundation library.
set(_crucible_sanitizers "")
set(_crucible_pointer_pair_flags "")
set(CRUCIBLE_LIBRARY_CHECKS "")
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_SANITIZE)
  set(_crucible_sanitizers address)
  set(_crucible_pointer_pair_flags ${CRUCIBLE_POINTER_PAIR_FLAGS})
  set(CRUCIBLE_LIBRARY_CHECKS -fsanitize=undefined,bounds-strict)
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_TSAN)
  set(_crucible_sanitizers thread)
elseif(CRUCIBLE_UBSAN_STRICT)
  set(_crucible_sanitizers
    undefined,float-cast-overflow,float-divide-by-zero,bounds-strict)
endif()
# Under ThreadSanitizer, -Wno-tsan stops the warning on each call of
# std::atomic_thread_fence.  GCC cannot instrument a fence, so the warning
# says that ThreadSanitizer does not model it.  It names no defect.  Each
# fence of the tree is necessary for the memory model, so no site can
# remove the warning.
# A build with a sanitizer is a test build, and each of its units arms the
# consume tracker of fixy::Linear (fixy/Qtt.h) as a test oracle of the rule
# must-consume.  The tracker adds state to a Linear, so a Release build keeps it
# off: a Linear there has the size of its value and a trivial move.  One build
# gives each unit the same key, and the ABI tag of the tracked class turns a
# mix of two builds into an undefined reference.
#
# On x86_64 GCC can expand the copy or the clear of a large struct into rep
# movs or rep stos, with no call.  GCC checks the range first under
# ThreadSanitizer, but the instruction calls no memory symbol, so it takes no
# check of the symbols (MemoryProfile of foundation/core/MemoryForms.h).  The
# strategy libcall makes each such site a call of the symbol.  A memcpy and a
# memset of the source stay calls in a build with a sanitizer (the patch 0017
# of utils/toolchain/gcc/patches).  The test sanitizer_string_instructions
# refuses an object with such an instruction.
if(_crucible_sanitizers)
  set(_crucible_string_flags "")
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set(_crucible_string_flags -mstringop-strategy=libcall)
  endif()
  target_compile_definitions(crucible_dialect INTERFACE CRUCIBLE_QTT_TRACK_CONSUME=1)
  target_compile_options(crucible_dialect INTERFACE
    -fsanitize=${_crucible_sanitizers}
    ${_crucible_string_flags}
    ${_crucible_pointer_pair_flags}
    $<$<NOT:$<BOOL:${CRUCIBLE_TSAN}>>:-fno-sanitize-recover=all>
    $<$<BOOL:${CRUCIBLE_TSAN}>:-Wno-tsan>
    -fno-omit-frame-pointer)
  target_link_options(crucible_dialect INTERFACE
    -fsanitize=${_crucible_sanitizers})
endif()
if(CRUCIBLE_LIBRARY_CHECKS)
  target_compile_options(crucible_dialect INTERFACE
    "$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,STATIC_LIBRARY>:${CRUCIBLE_LIBRARY_CHECKS}>")
  target_link_options(crucible_dialect INTERFACE ${CRUCIBLE_LIBRARY_CHECKS})
endif()
# The allocator behind the allocation door of foundation: the allocator of the
# base, or the one of the sanitizer in a build with AddressSanitizer or
# ThreadSanitizer (cmake/HeapDoor.cmake).
crucible_pick_heap_door("${_crucible_sanitizers}")
# Each executable of a build with AddressSanitizer links the hook
# __asan_default_options of src/foundation/os/Heap.cpp.  A link takes a member
# of an archive only for a name that some object needs, and a program that
# takes no storage from the heap door needs no name of that member.  The
# option makes the name of the hook a need of each link, so the member comes
# in from libfoundation.a, and its strong definition wins over the weak one of
# the runtime.  Each program then has the default options of the hook in a
# run with no environment: allocator_may_return_null and the pointer pair
# checks.  A program that links no archive of the base keeps the definition
# of the runtime, and its link does not fail.  A shared library gets no such
# need, because the runtime reads the hook of the executable.  A build with
# ThreadSanitizer does the same with the hook __tsan_default_options of that
# file, so each program has allocator_may_return_null and halt_on_error in a
# run with no environment: the first race ends it.
if(_crucible_pointer_pair_flags)
  target_link_options(crucible_dialect INTERFACE
    "$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:LINKER:--undefined=__asan_default_options>")
elseif(_crucible_sanitizers STREQUAL "thread")
  target_link_options(crucible_dialect INTERFACE
    "$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:LINKER:--undefined=__tsan_default_options>")
endif()

# ═══════════════════════════════════════════════════════════════
# Section 7: Linker hardening — both compilers
#
# Separate code, build-id for debuginfo, and more.  Each link of the
# tree gets full RELRO, immediate binding and a no-exec stack from the
# add_link_options() call before the first target.
# ═══════════════════════════════════════════════════════════════
target_link_options(crucible_dialect INTERFACE
  "LINKER:-z,separate-code"            # 235  separate code from data
  "LINKER:--as-needed"                 # 236  only link needed libs
  "LINKER:--no-copy-dt-needed-entries" # 237  no transitive deps
  "LINKER:--hash-style=gnu"            # 238  GNU hash (faster lookup)
  "LINKER:--build-id=sha1"             # 239  SHA-1 build ID
  "LINKER:-z,pack-relative-relocs"     # 240  compact relocations
  "LINKER:-z,nodump"                   # 241  DF_1_NODUMP: dldump(3) must not dump the object.  A core dump does not change
  "LINKER:--gc-sections"               # 242  garbage-collect sections
)
# No undefined symbols, for each link but a CPython extension module (the
# replay module of the vessel), which takes the symbols of CPython from the
# interpreter that imports it.
target_link_options(crucible_dialect INTERFACE
  "$<$<NOT:$<STREQUAL:$<TARGET_PROPERTY:TYPE>,MODULE_LIBRARY>>:LINKER:-z,defs>")

# Each compile option that every unit gets goes into the compile rule, so CMake
# does not repeat it for each target.  Each such option stands before this call.
include(cmake/SharedFlags.cmake)
crucible_share_flags()

# Vessel adapter (shared library for Python/ctypes)
add_subdirectory(vessel/torch)

# The cells of the allocator in the Release build at x86-64-v3, whose values have rows in the ledgers alloc-memory and
# alloc-work.  bench/CMakeLists.txt compiles each bench for the processor of the host.  This target takes only the
# flags of the preset, so each host gives the same program.  CRUCIBLE_BENCH stays off, because that option gives the
# build a different name of its configuration.  `loop cells` finds the program in the directory bench of the build.
# The target stands before the tests, because test/CMakeLists.txt registers the test of the record only for a build
# that has the target.
if(NOT CRUCIBLE_BENCH AND NOT CRUCIBLE_SYNTAX_ONLY AND CMAKE_BUILD_TYPE STREQUAL "Release"
   AND CRUCIBLE_X86_LEVEL STREQUAL "v3")
  add_executable(bench_alloc_cells bench/bench_alloc_cells.cpp bench/bench_alloc_cells_turns.cpp
                 bench/bench_alloc_cells_programs.cpp bench/bench_alloc_cells_writers.cpp)
  target_link_libraries(bench_alloc_cells PRIVATE crucible)
  set_target_properties(bench_alloc_cells PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bench"
    CRUCIBLE_HAS_NO_MEMORY_HELPER TRUE)

  # The benches that a landing compares with the ones of main, each with the count of its cores.  They stand here for
  # the same reasons as the cells.
  include(cmake/SpeedPrograms.cmake)
  crucible_speed_program(bench_alloc_fast_paths 1)
  # The starts of long blocks that live together.  No time of a take shows them.
  crucible_speed_program(bench_alloc_arrays 1)
  crucible_speed_program(bench_channel_forms 1)
  crucible_speed_program(bench_trace_ring 1)
  crucible_speed_program(bench_replay_engine 1)
  crucible_speed_program(bench_iteration_detector 1)
  crucible_speed_program(bench_meta_log 1)
  crucible_speed_program(bench_swiss_table 1)
  crucible_speed_program(bench_record_leaf 6 CRUCIBLE_RECORD_LEAF_TIER="" CRUCIBLE_RECORD_LEAF_BASELINE="/no-baseline")
  crucible_speed_program(bench_worker_pool 9)
  # The bench fails when the pipeline loses one op of its first two programs.
  crucible_speed_program(bench_pipeline_load 6 CRUCIBLE_LOAD_LADDER=0)
  # With six cores, the program stands in the L3 group of the stages.
  crucible_speed_program(bench_record_pace 6 CRUCIBLE_PACE_BESIDE_MAIN=1)
  crucible_speed_program(bench_merge_pair 2)
  crucible_speed_program(bench_merge_many 8)
  crucible_write_speed_programs()
endif()

# Tests — built for Debug and Release. Release catches codegen,
# optimizer, and NDEBUG-only drift; tests that need assert() must use
# explicit checks instead.
enable_testing()
add_subdirectory(test)

# Examples — worked production-shape demonstrations of substrate
# concepts (Phase 0 P0-5 ships examples/fn/* for the Fn<...>
# aggregator).  Built alongside tests because they double as
# regression smoke tests for the substrate's public surface; opt-out
# via -DCRUCIBLE_EXAMPLES=OFF for minimal builds.
option(CRUCIBLE_EXAMPLES "Build worked examples of substrate concepts" ON)
if(CRUCIBLE_EXAMPLES)
  add_subdirectory(examples)
endif()

# Benchmarks (opt-in: only built if -DCRUCIBLE_BENCH=ON)
option(CRUCIBLE_BENCH "Build benchmark executables" OFF)
if(CRUCIBLE_BENCH)
  add_subdirectory(bench)
endif()

# ═══════════════════════════════════════════════════════════════
# Section 6b: Release contract policy — the opt-out list
#
# Section 6 put Release on `observe`.  This block is the complete set
# of translation units that opt back out to `ignore`, and it is the
# only place in the tree that may do so.  Adding a line here means
# claiming that a measured cost justifies giving up enforcement in
# that file; the claim belongs in a comment beside the line.
#
# Mechanism: source-file COMPILE_OPTIONS, set to the whole of
# CRUCIBLE_CONTRACT_IGNORE_OPTIONS.  The list also sets the define that
# CRUCIBLE_PRE and CRUCIBLE_POST read, because GCC gives no macro for
# the semantic.  CMake emits the compile line as
#
#   CMAKE_CXX_FLAGS  CMAKE_CXX_FLAGS_<CONFIG>  <target options>  <source options>
#
# so a source-level flag is last on the line, and GCC 16.2.1 takes the
# last `-fcontract-evaluation-semantic` it sees (verified: `ignore`
# then `observe` fires the handler, `observe` then `ignore` does not).
#
# The alternatives were rejected.  A per-file `#pragma GCC
# contract_evaluation_semantic` (what CLAUDE.md used to describe) is
# useless here because the recording chain is header-only: the pragma
# would have to be replicated into every TU that includes the header,
# and there is no header to put it in that would not also silence the
# cold callers.  An INTERFACE target carrying the flag is fragile,
# because INTERFACE_COMPILE_OPTIONS from several linked libraries are
# ordered by link order rather than by intent, and the winner of a
# last-wins flag would then depend on an ordering nobody states.
#
# There is deliberately no `src/` entry.  Not one file in the
# `crucible` static library instantiates TraceRing, MetaLog, Vigil,
# Arena, PoolAllocator, or ReplayEngine — checked by grep over src/,
# which returns zero hits for all six.  The recording chain lives in
# headers whose only consumers today are bench/ and test/, plus the
# vessel adapter.  When a production hot TU does land (vessel dispatch
# is the expected first one), it goes in the list below with its
# measurement.
#
# The entries are the six bench TUs that time the recording chain, one
# per named component.  A benchmark exists to report the per-op cost of
# the primitive it names, so it has to compile the primitive the way the
# hot path would compile it; an enforcement branch inside the timed loop
# would make the number describe the benchmark instead of the primitive.
# Benches that merely include these headers without timing them
# (bench_phases, bench_merkle_dag, bench_cipher, bench_serialize,
# bench_content_hash, bench_region_cache, bench_concurrent_queues,
# bench_metalog_session) are not listed, and stay on `observe`.
#
# PROVISIONAL, and the measurement says to keep it short.
#
# Measured 2026-09-14 on Arena::alloc_array_nonzero, which carries
# `pre(decide::positive(n))` and is the bump path bench_arena times.
# 15 trials x 2e6 allocations, pinned to isolated core 88/89, the two
# variants interleaved:
#
#   n a compile-time constant: p50 1.737 ns (ignore) vs 1.733 ns
#     (observe).  No cost at all — GCC folds the predicate away.
#   n opaque to the optimizer: p50 2.089 ns (ignore) vs 3.212 ns
#     (observe), so roughly +1.1 ns, but min-to-min is only +0.08 ns.
#
# The box was shared at the time (load average ~89) and the `ignore`
# samples spread 47% p10-to-p90, well past the 5% bar the code guide
# sets for a usable number, so treat the magnitude as unknown between
# about +0.1 and +1.1 ns per guarded call.  The ordering held at every
# quantile, which is the only part of this worth relying on.
#
# ── The quiet-box number, and the two entries it retires ───────────
#
# The paragraph above asked for a real number before shrinking this
# list.  Measured on an isolated core with the bench partition active,
# 10 runs per variant interleaved, one object per semantic linked
# against the same library, pinned g++-16p:
#
#   dispatch_op [COMPILED, cyclic]      3.94 -> 4.64 ns  (+0.70, +17.8%)
#   dispatch_op [COMPILED, MATCH only]  4.33 -> 5.30 ns  (+0.97, +22.4%)
#   CrucibleContext::advance (8 ops)    3.40 -> 5.30 ns  (+1.90, +55.9%)
#
# Run-to-run p50 spread stayed at or below 3.8% on all six arms, inside
# the 5% bar.  Two arms of the same run are void and are not quoted:
# dispatch_op [RECORDING] spread 8.2% and 13.5%, and is_compiled()
# under observe at 5.5%.
#
# So a guarded dispatch_op call costs +0.70 to +0.97 ns, which narrows
# the band above rather than contradicting it.  The two entries that
# timed those paths are therefore REMOVED: a benchmark whose figure sits
# 15-22% below what production runs is not reporting the primitive, and
# the exemption was the only thing making the two disagree.  The vessel
# adapter compiles with `observe` — verified from its own compile line in
# a Release build with CRUCIBLE_BENCH=OFF, where this whole block is
# inert — so the bench and the adapter now share one semantic.
#
# The three that remain are unmeasured on a quiet box.  Each leaves this
# list when it has its own number, not before.
#
# bench/ declares zero `add_test`, so there is no committed per-op
# latency in the tree to compare against.  bench/baselines/znver5/record_leaf.json
# predates this change and its dispatch figures were taken under
# `ignore`; they are not comparable to a production path and re-taking
# them waits on the recording-path rewrite now in flight.  Shrink this
# list, do not grow it.
# ═══════════════════════════════════════════════════════════════
# The CRUCIBLE_BENCH guard is not a policy choice.  `DIRECTORY bench`
# is an error when bench/ was never added, and bench/ is added only
# under that option.  One consequence is worth stating plainly: with
# the plain `release` preset (CRUCIBLE_BENCH=OFF) this block does
# nothing, so every TU in that build evaluates its contracts.  The
# exceptions are the three test targets that call
# crucible_contract_ignore_target() of cmake/ContractSemantic.cmake, in
# test/CMakeLists.txt and test/foundation/CMakeLists.txt.
if(CMAKE_BUILD_TYPE MATCHES "Release" AND CRUCIBLE_BENCH)
  set(CRUCIBLE_CONTRACT_IGNORE_TUS
    ${CMAKE_CURRENT_SOURCE_DIR}/bench/bench_trace_ring.cpp     # TraceRing push/pop
    ${CMAKE_CURRENT_SOURCE_DIR}/bench/bench_meta_log.cpp       # MetaLog append
    ${CMAKE_CURRENT_SOURCE_DIR}/bench/bench_pool_allocator.cpp # PoolAllocator slot lookup
  )
  set_source_files_properties(
    ${CRUCIBLE_CONTRACT_IGNORE_TUS}
    DIRECTORY bench
    PROPERTIES COMPILE_OPTIONS "${CRUCIBLE_CONTRACT_IGNORE_OPTIONS}")
endif()

# The flag and the define of CRUCIBLE_CONTRACT_IGNORE_OPTIONS must go
# together in each scope.  This call comes after the last target, so it
# sees each one.  The self-test proves that the rule rejects each split
# form.
crucible_check_contract_ignore_pairs()
crucible_script_test(NAME contract_ignore_pairs_self_test
  COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/ContractSemanticSelfTest.cmake)
set_tests_properties(contract_ignore_pairs_self_test PROPERTIES LABELS "ci_guard")

# Apart from the library foundation, only a library of test/ puts its
# allocation door on the allocator of the base (cmake/HeapDoor.cmake).
crucible_check_heap_door_targets()
crucible_script_test(NAME heap_door_targets_self_test
  COMMAND ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/cmake/HeapDoorSelfTest.cmake)
set_tests_properties(heap_door_targets_self_test PROPERTIES LABELS "ci_guard")
