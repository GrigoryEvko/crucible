# ═══════════════════════════════════════════════════════════════
# Test targets — inherit 200+ warning/hardening flags from the
# crucible INTERFACE library, plus sanitizers below.
# ═══════════════════════════════════════════════════════════════

# cmake/TestLauncher.cmake sets CRUCIBLE_CHECK_WARNINGS_DIR, the directory where
# a compile-time check writes the warnings that do not fail it
# (utils/assay/core/report.py).  Give it to each such check as --warnings-dir.

# ═══════════════════════════════════════════════════════════════
# SECTION 8: Sanitizers
#
# The root CMakeLists.txt declares CRUCIBLE_SANITIZE, CRUCIBLE_TSAN and
# CRUCIBLE_UBSAN_STRICT, and it puts ASan, ThreadSanitizer or the strict
# UBSan set on every target through crucible_dialect.  It also puts UBSan on
# the static libraries of the default preset.  The factories below add UBSan
# to the test executables of that preset, and nothing more.
#
# AxMemSafe:  ASan detects buffer overflow, use-after-free,
#             double-free, stack-use-after-scope, heap-use-after-free
# AxLeakFree: LeakSan (integrated into ASan on Linux) detects
#             memory leaks at process exit
# AxInitSafe: ASan's use-after-scope catches scoped variable misuse
#
# The lists below hold only the checks that the compiler of the tree has and
# that a build turns on.  GCC has no check of an unsigned wrap, of an implicit
# conversion or of nullability: the sets integer, implicit-conversion,
# nullability and local-bounds are sets of Clang, and GCC refuses their names.
#
# -fsanitize=address, on every target of the default preset.  Each name is
# the name of the report of the runtime:
#   heap-buffer-overflow     a read or a write past a block of the heap
#   stack-buffer-overflow    a read or a write past a variable of a stack
#   global-buffer-overflow   a read or a write past a global
#   heap-use-after-free      a use of a block after its release
#   stack-use-after-scope    a use of a variable after the end of its scope
#   stack-use-after-return   a use of a variable after the return of its
#                            function
#   double-free              a second release of a block
#   alloc-dealloc-mismatch   a release in a different form than the
#                            allocation, such as new[] with delete
#   use-after-poison         a use of bytes that an owner poisoned
#                            (foundation/os/Poison.h)
#   a leak                   a block with no reference at the end of the
#                            process (LeakSanitizer, a part of ASan on Linux)
#
# -fsanitize=pointer-compare and -fsanitize=pointer-subtract, with ASan (the
# pointer pair checks of the root CMakeLists.txt):
#   invalid-pointer-pair     an order compare or a subtraction of two
#                            addresses in two objects
# The runtime does this check only with the option
# detect_invalid_pointer_pairs, which the hook of src/foundation/os/Heap.cpp
# and the test launcher give.  It sees only the blocks of its allocator, the
# variables of a stack and the globals.  A report whose first frame is in
# stl_vector.h or vector.tcc, with the two addresses in one block, is a false
# report: the vector poisons its spare capacity, and the runtime reads poison
# between two near addresses as the edge of an object.  Such a report names
# no defect of the caller.  Write the code with push_back or with a container
# of the base (the root CMakeLists.txt gives the rule and the door of the
# base owners).
#
# -fsanitize=undefined,bounds-strict, on the test executables of the default
# preset (the factories below) and on its static libraries (the root
# CMakeLists.txt).  The set undefined of GCC holds these checks:
#   alignment                  a use of an address below the alignment of
#                              its type
#   bool, enum                 a load of a value that the type does not hold
#   bounds, bounds-strict      an index past an array, also past a flexible
#                              array member
#   builtin                    a zero argument of a count builtin
#   integer-divide-by-zero     an integer division by zero
#   nonnull-attribute          a null argument of a nonnull parameter
#   null                       a use of a null pointer
#   object-size                a use past the known size of an object
#   pointer-overflow           an address computation that wraps
#   return                     the end of a value function with no return
#   returns-nonnull-attribute  a null result of a returns_nonnull function
#   shift                      a shift count outside the bits of the type
#   signed-integer-overflow    a signed overflow.  Under -fno-strict-overflow,
#                              which each preset other than ubsan-strict
#                              takes, it reads only the division and the
#                              remainder
#   unreachable                a call that reaches __builtin_unreachable
#   vla-bound                  a bound of a variable length array that is
#                              not positive
#   vptr                       a use of an object through a wrong dynamic type.
#                              A unit with no RTTI has no such check
#
# The preset ubsan-strict puts the set undefined, bounds-strict and these
# two checks, which the set undefined of GCC does not hold, on every target:
#   float-cast-overflow        a cast of a float to an integer type that does
#                              not hold its value
#   float-divide-by-zero       a float division by zero
#
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND CRUCIBLE_SANITIZE)
  set(CRUCIBLE_SAN_COMPILE_FLAGS
    -fsanitize=undefined,bounds-strict
    -fno-sanitize-recover=all         # abort on first violation
  )
  set(CRUCIBLE_SAN_LINK_FLAGS
    -fsanitize=undefined,bounds-strict
  )
endif()

# Registers the tests of the program of a target with the label, or with no label
# for an empty one.  Each further argument names a part of the program
# (test/test_part.h), and CTest runs each part as the test ${name}_PART, beside
# the others.  With no part, the one test has the name of the program.
function(crucible_register_test name label)
  set(_tests "")
  foreach(_part IN LISTS ARGN)
    crucible_part_test(${name}_${_part} ${name} ${_part})
    list(APPEND _tests ${name}_${_part})
  endforeach()
  if(NOT ARGN)
    add_test(NAME ${name} COMMAND ${name})
    set(_tests ${name})
  endif()
  if(label)
    set_tests_properties(${_tests} PROPERTIES LABELS "${label}")
  endif()

  # A race report of ThreadSanitizer ends the test.  The tree has no
  # suppression file: each race is a defect to repair at its cause.
  if(CRUCIBLE_TSAN)
    set_tests_properties(${_tests} PROPERTIES ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1")
  endif()
endfunction()

# ── Test target factory ──────────────────────────────────────
# crucible_test(<name> [<source>...] [PARTS <part>...])
function(crucible_test name)
  cmake_parse_arguments(PARSE_ARGV 1 _test "" "" "PARTS")
  if(_test_UNPARSED_ARGUMENTS)
    set(CRUCIBLE_TEST_SOURCES ${_test_UNPARSED_ARGUMENTS})
  else()
    set(CRUCIBLE_TEST_SOURCES ${name}.cpp)
  endif()

  add_executable(${name} ${CRUCIBLE_TEST_SOURCES})
  target_link_libraries(${name} PRIVATE crucible)

  # A source of a test can include the other files of the test by name.  One
  # unit then holds them all, and it compiles the headers and the bodies of
  # the product one time (misc/GUIDE.md section XV, rule 6).  In such a unit,
  # an include of an earlier file can hide a missing include of a later one.
  # A parse build links nothing, so it also gives each such file a unit of its
  # own, and a missing include is an error there.
  if(CRUCIBLE_SYNTAX_ONLY)
    foreach(source IN LISTS CRUCIBLE_TEST_SOURCES)
      file(STRINGS "${source}" part_includes REGEX "^#include \"[^/\"]+\\.cpp\"$")
      if(part_includes)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
      endif()
      foreach(part_include IN LISTS part_includes)
        string(REGEX REPLACE "^#include \"(.+)\"$" "\\1" part "${part_include}")
        target_sources(${name} PRIVATE "${part}")
      endforeach()
    endforeach()
  endif()

  # Test binaries keep each check in Release too.  CMake's Release
  # defaults inject -DNDEBUG, which turns off each check that NDEBUG
  # controls, such as the assert of a standard header.  The test TU
  # itself stays in the checked mode, while the linked libraries keep
  # the selected build type.
  target_compile_options(${name} PRIVATE -UNDEBUG)

  # UBSan on the test executable.  ASan and ThreadSanitizer come from
  # crucible_dialect on every target.
  if(CRUCIBLE_SAN_COMPILE_FLAGS)
    target_compile_options(${name} PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
    target_link_options(${name} PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
  endif()

  crucible_register_test(${name} "" ${_test_PARTS})

  # Asm dump (gitignored, opt-in via -DCRUCIBLE_DUMP_ASM=ON).
  crucible_dump_asm(${name})
endfunction()

# ── The output of the test harness ───────────────────────────────────
#
# The Check family of fixy/check/Check.h gives the assert macro and the pass
# line of the tests.  The probes of test/harness/ show what they write.
# probe_report ends by SIGABRT on purpose.  For that reason, ctest runs no
# probe as a test of its own:
# test/harness/check_output.py runs the probes and reads their outputs.
# probe_diag writes the records and the lines of the diagnostic emitter.  In a
# cross build, the script runs each probe through the emulator of the probe
# target, as ctest runs a test of an executable target (cmake/TestLauncher.cmake).
foreach(_harness_probe probe_report probe_diag)
  add_executable(harness_${_harness_probe} harness/${_harness_probe}.cpp)
  target_link_libraries(harness_${_harness_probe} PRIVATE foundation)
  target_compile_options(harness_${_harness_probe} PRIVATE -UNDEBUG)
  if(CRUCIBLE_SAN_COMPILE_FLAGS)
    target_compile_options(harness_${_harness_probe} PRIVATE ${CRUCIBLE_SAN_COMPILE_FLAGS})
    target_link_options(harness_${_harness_probe} PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
  endif()
endforeach()
set(_harness_emulator "")
if(CMAKE_CROSSCOMPILING)
  set(_harness_emulator "$<TARGET_PROPERTY:harness_probe_report,CROSSCOMPILING_EMULATOR>")
endif()
crucible_script_test(NAME harness_output
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/harness/check_output.py
          $<TARGET_FILE:harness_probe_report> $<TARGET_FILE:harness_probe_diag> ${_harness_emulator}
  COMMAND_EXPAND_LISTS)

# ── The lowering probe of the base ───────────────────────────────────
#
# The builds of the gate compile at x86-64-v3 and at the level of the host.
# test/lowering/check_lowering.py compiles the probes of test/lowering, which
# call the doors of the base headers, at x86-64, x86-64-v2, x86-64-v3 and
# x86-64-v4 and with the cross compiler of aarch64.  It refuses each call of a
# probe that no row @probe/TARGET/UNIT of utils/ledgers/artifact-symbols.txt
# holds, such as __popcountdi2 at x86-64.  A host with no cross compiler of
# aarch64 fails, and the message names the setup command.  A cross build has
# no compiler of the host levels, so it gives no test.
if(NOT CMAKE_CROSSCOMPILING)
  crucible_script_test(NAME lowering_probe
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/lowering/check_lowering.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})
  set_tests_properties(lowering_probe PROPERTIES TIMEOUT 600)
  # The self-test of the probe: the count of bits at x86-64 calls
  # __popcountdi2, and the probe refuses that call with no row.
  crucible_script_test(NAME lowering_probe_self_test
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/lowering/check_lowering.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}
            --self-test)
  # COMPILES of the script: each of the two runs at most eight compilers at the same time.
  set_tests_properties(lowering_probe lowering_probe_self_test PROPERTIES PROCESSORS 8)
endif()

# ── The start steps of the process ───────────────────────────────────
#
# test/start_order/check_start_order.py reads the start functions of
# libfoundation.a, libfoundation_memory.a, libfixy.a and libcrucible.a.  Each one sits in the section of the
# priority that its step of include/foundation/StartOrder.h states, and no
# start function sits in the section of no priority, where GCC puts a start
# function whose attribute stands on a later declaration.  The self-test
# compiles that form, and the check must refuse it.
crucible_script_test(NAME start_order_sections
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/start_order/check_start_order.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})
crucible_script_test(NAME start_order_sections_self_test
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/start_order/check_start_order.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR}
          --self-test)

# ── The inline copies of the vessel boundary ─────────────────────────
#
# test/vessel_boundary/check_inline_copies.py refuses an inline function that
# a vessel object and an archive of the base both hold, when its copies can
# unwind in two ways.  The preset vessel runs the check (vessel_inline_copies
# below).  The self-test compiles a probe with and with no exceptions, and the
# check must refuse a cleanup and a copy of libstdc++ and accept a noexcept
# copy.
crucible_script_test(NAME vessel_inline_copies_self_test
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/vessel_boundary/check_inline_copies.py ${CMAKE_BINARY_DIR}
          ${CMAKE_SOURCE_DIR} --self-test)

# ── The timed windows of the bench harness ───────────────────────────
#
# The harness times a loop of calls of the body of a row.  A body that reads
# a value that does not change, with no input sink, loses its work: the
# optimizer reads the value one time before the loop, and the loop holds only
# its counter (the sink of bench/bench_harness.h).  The probe
# bench_windows/probe_windows.cpp holds such a body and the same body with
# its input sink.  The test reads the object of the probe with
# bench_windows/check_windows.py, which must accept the first body and refuse
# the second (the probe).  Three more rows come after a print: the two rows of
# the harness must be in hot code, and the control that reads the clock in its
# own function must be in cold code (the placement).  The probe is the control of the
# scan of the windows of each bench, which only a bench preset builds
# (bench/CMakeLists.txt).
# The test needs the code of a Release build of x86-64 with no profile
# counters and no UBSan, such as the presets release and release-v3 of the
# gate.  CRUCIBLE_SANITIZE and CRUCIBLE_TSAN change only a Debug build.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64" AND CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT CRUCIBLE_UBSAN_STRICT
   AND NOT CRUCIBLE_PGO STREQUAL "generate")
  add_library(bench_window_probe OBJECT bench_windows/probe_windows.cpp)
  target_include_directories(bench_window_probe PRIVATE ${CMAKE_SOURCE_DIR}/bench)
  target_link_libraries(bench_window_probe PRIVATE crucible)
  # The flags of the timed loops of crucible_bench() of bench/CMakeLists.txt,
  # with the target of the preset.
  target_compile_options(bench_window_probe PRIVATE -O3 -fno-omit-frame-pointer -falign-loops=64)
  crucible_script_test(NAME bench_window_probe
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/bench_windows/check_windows.py probe ${CMAKE_SOURCE_DIR}
            $<TARGET_OBJECTS:bench_window_probe>)
  set_tests_properties(bench_window_probe PROPERTIES SKIP_RETURN_CODE 77)
endif()

# The compile ceilings of the heavy compile-time gates of the base.  Each probe
# of test/compile_cost/ runs one gate on a fixed input, and the check compiles
# it with the flags of a test of the session layer and the quarantine plugin.
# A probe whose count of compiler instructions is more than twice the count in
# the probe fails, such as a gate that loses its cache.  The probes hold their
# counts, so the check has no ledger.  A host with no exact instruction counter
# gives a skip (test/compile_cost/check_ceilings.py).  The check runs at most 8
# compiles at one time (JOBS), and ctest counts each of them.  PROCESSORS does
# not reach the jobserver of `loop test`: a test takes one slot with each
# value, and its program takes a slot for each further process with
# held_slot() or each_forked() of assay.core.jobserver.
crucible_script_test(NAME compile_ceilings
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/compile_cost/check_ceilings.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})
set_tests_properties(compile_ceilings PROPERTIES SKIP_RETURN_CODE 77 PROCESSORS 8)

# The search of the operations of a probe, with planted counts and no compile.
crucible_script_test(NAME compile_ceilings_search
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/compile_cost/check_ceilings.py --selftest)

# The compile cost of one call of the member frame door with_mut of a
# FixedArray.  The check compiles test/compile_cost/door_cost_with_mut.cpp
# with the flags of the check of foundation/core/Scan.h.  In a build with the
# address sanitizer, a door that costs more than 1.10 times the loop on the
# array fails, through the raw loop on a C array as the floor.  In a tsan or
# optimized build, a door above its measure with a margin of 10 % fails.  A
# build of another kind and a host with no exact instruction counter give a
# skip (the ceilings of test/compile_cost/check_door_cost.py).
crucible_script_test(NAME compile_door_cost
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/compile_cost/check_door_cost.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})
set_tests_properties(compile_door_cost PROPERTIES SKIP_RETURN_CODE 77 PROCESSORS 7)

# The kind that compile_door_cost gives to the compile words of each preset, so
# a new flag of a preset does not make the check skip its ceilings.
crucible_script_test(NAME compile_door_cost_kinds
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/compile_cost/check_door_cost.py --selftest)

# A regression test for the constant-evaluator defect that the patch
# series in utils/toolchain/gcc fixes: memchr, strchr, strrchr and strstr from
# an offset pointer.  A compiler without the fix cannot compile it.
crucible_test(test_gcc_memchr_fold)

# A public function that reaches a cold call on each path only after the
# inlining of the build.  The build has no -Wsuggest-attribute=cold, so
# -Werror lets this file compile.
crucible_test(test_cold_suggestion_off)

crucible_test(test_fp_strict_floor)  # the crucible_fp_strict floor reaches a crucible consumer: compile definition and runtime witness
crucible_test(test_philox_box_muller_polynomial)  # Philox::box_muller_polynomial_det runtime witness and tier
crucible_test(test_welford_variance)  # bench_harness Welford-on-double variance — type-shape + ill-conditioned stability witness
target_include_directories(test_welford_variance SYSTEM PRIVATE
  ${CMAKE_SOURCE_DIR}/bench)
crucible_test(test_fence_lowering)  # mimic/Fence.h — lower_fence<Strength,Scope,Arch>() consteval lowering table (V401/V402 gated) + fence_mnemonic
crucible_test(test_hardening_syscall_atoms) # warden/Hardening.h: the syscall atoms of the apply path, their ordinals and the rows they lift to
crucible_test(test_perf_syscall_atoms) # perf/*.h: the gate row of each of the seven hub mints covers the rows of the calls its load makes
crucible_test(test_hardware_axis_pins)  # the hot headers pin their compile-time hardware constructs as fixy atoms
crucible_test(test_hdr_histogram)
# The histogram with one shard for each recording thread: the merge after
# 8 and 64 threads, a merge while threads record, and the interval of two merges.
crucible_test(test_sharded_hdr_histogram)
crucible_test(test_synthetic_probe)

crucible_test(test_simd)

crucible_test(test_types)
crucible_test(test_kernel_cache_key)
crucible_test(test_cost_model)
crucible_test(test_call_site_table)
crucible_test(test_swiss_table)
# The AVX2 arm of crucible/SwissTable.h.  The default build is x86-64-v3, so
# test_swiss_table runs the AVX2 arm there too.  The shipped levels are v1 to
# v4: a build at v1 or v2 selects the SSE2 arm, and -march=native on an
# AVX-512 host selects the AVX-512 arm.  This binary needs a host of
# x86-64-v3 or higher.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  crucible_test(test_swiss_table_avx2 test_swiss_table.cpp)
  target_compile_options(test_swiss_table_avx2 PRIVATE -mavx2 -mno-avx512f)
endif()
# Two units of one program, built for the two shipped levels x86-64-v3 and
# x86-64-v4, keep their own body of each function of SwissTable.h,
# PhiloxSimd.h, cntp/Fec.h and cntp/Fountain.h whose source reads the vector
# width (the target namespace of foundation/Platform.h).  The flags name x86
# targets, so the test exists only on x86_64.  The unit of the baseline level
# comes first on the link line, so the link keeps its copy of each other
# shared body.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  crucible_test(test_crucible_target_units test_crucible_target_units.cpp crucible_target_unit_baseline.cpp
                crucible_target_unit_wide.cpp)
  # Each of the two units evaluates the tables of cntp/Fec.h, so it takes the
  # operation limit of the two Fec tests below, with the same reason.
  set_source_files_properties(crucible_target_unit_baseline.cpp PROPERTIES COMPILE_OPTIONS
                              "-march=x86-64-v3;-fconstexpr-ops-limit=67108864")
  set_source_files_properties(crucible_target_unit_wide.cpp PROPERTIES COMPILE_OPTIONS
                              "-march=x86-64-v4;-fconstexpr-ops-limit=67108864")
endif()
crucible_test(test_meta_log)
# The memory of the metadata log, in a unit of its own, so the two compiles of
# the log tests run side by side.  A provisioner that never runs fails the test
# at the time limit.
crucible_test(test_meta_log_provision)
set_tests_properties(test_meta_log_provision PROPERTIES TIMEOUT 120)
# The rows of the buffers of the metadata log on random walks with a fixed
# seed, and beside a second thread.
crucible_test(test_log_rows)
crucible_test(test_cntp_backpressure)
crucible_test(test_cntp_connection_pool)
crucible_test(test_cntp_congestion_control)
# qemu user mode gives TCP_CONGESTION the four bytes of an int, so a longer
# name reaches the kernel cut, and the kernel answers enoent.  The test
# accepts that answer only under the emulator.
crucible_test_reads_emulator(test_cntp_congestion_control)
crucible_test(test_cntp_incast_control)
crucible_test(test_cntp_mtls_transport)
crucible_test(test_cntp_mtls_key_zeroize)
crucible_test(test_cntp_path_swap)
crucible_test(test_cntp_pacing)
# qemu user mode has no SO_MAX_PACING_RATE, and the test accepts its
# refusal only under the emulator.
crucible_test_reads_emulator(test_cntp_pacing)
crucible_test(test_cntp_roce_config)
crucible_test(test_cntp_integrity)
# The two tests run the kernels of cntp/Fec.h that the flags of the build
# select: the AVX2 kernels under -march=native on an AVX2 host, the NEON
# kernels on aarch64, and the scalar kernels otherwise.
crucible_test(test_cntp_fec)
crucible_test(test_cntp_fountain)
# The two units evaluate the GF(256) tables of cntp/Fec.h.  The tables loop
# over IndexRange, also through the consteval arm of FixedArray::copy_from,
# and each step of a cursor is one constant-evaluation call more since the
# places of a cursor hold its end test (foundation/core/Cursor.h).  The
# evaluation then takes about 36.4 million operations, above the default
# CRUCIBLE_CONSTEXPR_OPS_LIMIT, so these two units, and no other, take a
# higher limit (the owner decision of 2026-11-15: a correct change raises
# the limit).
set_source_files_properties(test_cntp_fec.cpp test_cntp_fountain.cpp PROPERTIES COMPILE_OPTIONS
                            "-fconstexpr-ops-limit=67108864")
crucible_test(test_cntp_gossip_multicast)
crucible_test(test_trace_graph)
crucible_test(test_trace_loader)
# The recorded trace of the tree in the first format, which bench_phases reads
# by default.  The test loads it whole, beneath the root of its directory.
# The test writes its images under its binary directory, by its absolute path.
target_compile_definitions(test_trace_loader PRIVATE
  CRUCIBLE_TEST_DATA_DIRECTORY="${CMAKE_SOURCE_DIR}/test/data"
  CRUCIBLE_TEST_FIRST_FORMAT_TRACE="${CMAKE_SOURCE_DIR}/test/data/minigpt_cpu.crtrace"
  CRUCIBLE_TEST_WORK_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}")
crucible_test(test_schema_table)
# A fork beside a write of a registration table: the fork waits for the writer.
crucible_test(test_registration_table_fork)
crucible_test(test_iteration_detector)
crucible_test(test_iteration_detector_window)
crucible_test(test_iteration_history)
crucible_test(test_iteration_stretch)
crucible_test(test_pending_ops)
crucible_test(test_rows_in_flight)
crucible_test(test_vigil_unrepeated_prefix)
crucible_test(test_vigil_idle_wait)
# The values of the detector that the Vigil gives, read while the pipeline
# runs.  The tsan preset reports a read of the detector itself as a race.
crucible_test(test_vigil_detector_snapshot)
crucible_test(test_background_thread_refused_ops)
crucible_test(test_background_thread_refused_works)
crucible_test(test_background_thread_start_stop)
crucible_test(test_background_thread_long_forward)
# The gate of the region callback holds the build stage while the program records.
crucible_test(test_background_thread_held_build)
crucible_test(test_background_thread_drain_rest)
crucible_test(test_background_thread_waiting_regions)
# Each published region is the region that a build of its iteration alone gives.
crucible_test(test_background_thread_equal_iterations)
# A read of the newest region finds it beside each publication, and so does a child of a fork
# that came inside a give.
crucible_test(test_publication_slot)
# The publish stage takes the commit markers between two steps of a packing, and it
# commits them after the publish of the region in hand.
crucible_test(test_commit_markers)
# A steady loop of records wakes no drain, and a record after a park of the
# drain pays one wake, which the drain counts.
crucible_test(test_background_thread_record_wakes)
# The publish stage takes each step of a carried generation of the purge with
# no park between two of them.
crucible_test(test_background_thread_purge_steps)
# The checks of the handles of a BackgroundThread hold under the ignore
# semantic, where a CRUCIBLE_PRE is only an assumption.
crucible_test(test_background_thread_handles)
crucible_test(test_background_thread_handles_ignore test_background_thread_handles.cpp)
crucible_contract_ignore_target(test_background_thread_handles_ignore)
crucible_test(test_background_thread_flush)
# A flush that waits with no end fails the test at the time limit.
set_tests_properties(test_background_thread_flush PROPERTIES TIMEOUT 120)
# Each door of the foreground in a child of a fork, where no stage runs.
crucible_test(test_background_thread_fork)
# The build stage copies the records of a work before the publish stage
# releases them.  The run writes the metadata log two times.  Under the tsan
# preset, a release before the copy races the write of the producer into a
# copied slot and stops the test.
crucible_test(test_background_thread_copy_before_release)
# The ops with the most ports, and the trace with the most ops, that a source names.
crucible_test(test_background_thread_widest_ops)
# The detect stage lets go of ops before their records fill the metadata log.
crucible_test(test_background_thread_held_records)
# The program waits at a full buffer of the recording.  A wait that misses its wake
# fails the test at the time limit.
crucible_test(test_record_pause)
set_tests_properties(test_record_pause PROPERTIES TIMEOUT 120)
# A Vigil that permits no pause leaves out whole iterations while its buffers have no
# room for one.
crucible_test(test_vigil_left_out_iterations PARTS last_forward first_forwards other_cases)
# The system calls of a first and of a later create on the thread of the program.
crucible_test(test_vigil_create_calls)
# The detect stage pairs each tail of the log with its op, and a tail out of
# order ends the process.
crucible_test(test_background_thread_scalar_tails)
crucible_test(test_vigil_record_count)
# The marks of the front end go to the next op that reaches the Vigil, one time.
crucible_test(test_vigil_entry_marks)
# The start of a Vigil loads the host facts that its pipeline reads.
crucible_test(test_vigil_loads_host_facts)
# A program ends its Vigil while the pipeline thread registers the process for the barrier.
crucible_test(test_vigil_stop_in_registration)
# A host that refuses the memory of a Vigil.  The wrappers of the test stand before
# the take of the heap that can refuse, its second request, and the two reserves of
# pages.
crucible_test(test_vigil_refused_memory)
foreach(_door
    _ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
    _ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
    _ZN10foundation2os18reserve_read_writeENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE
    _ZN10foundation2os7reserveENS_4core8QuantityINS1_4unit4ByteEmEENS0_16ReserveAlignmentE)
  target_link_options(test_vigil_refused_memory PRIVATE "-Wl,--wrap=${_door}")
endforeach()
# A host that refuses memory to a stage of the pipeline: the build stage and the publish
# stage in the first test, and the drain stage and the detect stage in the second one.
# The third one runs the parts that hold the recorded ops, with no pipeline.
# The fourth one holds the build stage in a request and refuses none.
# The wrappers of test/refused_stages.h stand before the two takes of the heap that can
# refuse, the plain one and the one with huge pages, before their second request, and
# before the commit of reserved pages.  The first test also packs a region with the
# private headers of the planner.
crucible_test(test_stage_refused_memory)
crucible_test(test_intake_refused_memory)
crucible_test(test_refused_held_ops)
crucible_test(test_background_thread_pages_at_full_channel)
foreach(_door
    _ZN10foundation4core6detail20heap_try_take_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
    _ZN10foundation4core6detail25heap_try_take_huge_words_ENS1_12RawDoorWords5BytesENS2_9AlignmentENS2_10WrittenNowENS0_5BlockE
    _ZN10foundation4core6detail15heap_ask_again_ENS1_12RawDoorWords5BytesENS2_9AlignmentE
    _ZN10foundation2os11Reservation6commitERKNS0_13ReservedRangeE)
  target_link_options(test_stage_refused_memory PRIVATE "-Wl,--wrap=${_door}")
  target_link_options(test_intake_refused_memory PRIVATE "-Wl,--wrap=${_door}")
  target_link_options(test_refused_held_ops PRIVATE "-Wl,--wrap=${_door}")
  target_link_options(test_background_thread_pages_at_full_channel PRIVATE "-Wl,--wrap=${_door}")
endforeach()
# The records of an op with more tensors than a frame.
crucible_test(test_wide_op_records)
crucible_test(test_region_hash_wiring)
crucible_test(test_build_address_reuse)
crucible_test(test_op_record_stack)
crucible_test(test_record_into)
crucible_test(test_trace_ring)
crucible_test(test_merkle_dag)
crucible_test(test_merkle_links)
crucible_test(test_merkle_loop)
crucible_test(test_memory_plan)
crucible_test(test_plan_packing)
crucible_test(test_plan_blocks)
# The tops of a plan beside one word for each op, and the layouts of a round with
# the count of their sweeps.  Both read the private headers of the planner.
crucible_test(test_plan_tops)
crucible_test(test_plan_layouts PARTS sparse_rounds dense_rounds other_cases)
# The slots of the recorded trace of the tree, planned beside the plain form.
crucible_test(test_plan_recorded)
target_compile_definitions(test_plan_recorded PRIVATE
  CRUCIBLE_TEST_DATA_DIRECTORY="${CMAKE_SOURCE_DIR}/test/data"
  CRUCIBLE_TEST_FIRST_FORMAT_TRACE="${CMAKE_SOURCE_DIR}/test/data/minigpt_cpu.crtrace")
# The kernels of the CPU reference backend against the oracles of
# test/exact_sum.h and test/product_rig.h.  On x86_64 the units of the levels
# x86-64-v3 and x86-64-v4 compute the digests of the kernels with their own
# bodies.  The build compiles the units of a level only when the level of the
# build is a different level: the units of the test take the level of the
# build, so the units of that level would compile the same bodies again.  The
# kernel scale_product_of_difference has a unit of its own for each target,
# because its walk has the most machine code (mimic_cpu_kernel_forms.h).  The
# units of the test come first on the link line, so the link keeps their copy
# of each shared body.
set(_kernel_units test_mimic_cpu_kernels.cpp mimic_cpu_kernel_unit_scaled.cpp)
set(_kernel_has_v3_unit 0)
set(_kernel_has_v4_unit 0)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  foreach(_kernel_level v3 v4)
    if(NOT "${CRUCIBLE_X86_LEVEL}" STREQUAL "${_kernel_level}")
      set(_kernel_has_${_kernel_level}_unit 1)
      set(_kernel_level_units mimic_cpu_kernel_unit_${_kernel_level}.cpp
                              mimic_cpu_kernel_unit_${_kernel_level}_scaled.cpp)
      list(APPEND _kernel_units ${_kernel_level_units})
      set_source_files_properties(${_kernel_level_units} PROPERTIES COMPILE_OPTIONS -march=x86-64-${_kernel_level})
    endif()
  endforeach()
endif()
crucible_test(test_mimic_cpu_kernels ${_kernel_units})
target_compile_definitions(test_mimic_cpu_kernels PRIVATE CRUCIBLE_TEST_HAS_V3_UNIT=${_kernel_has_v3_unit}
                                                          CRUCIBLE_TEST_HAS_V4_UNIT=${_kernel_has_v4_unit})
# The DetSafe gate misc/GUIDE.md §XIII names first.  Labelled so it can be run
# on its own against a build whose codegen changed — a profile-guided build
# is the case that motivated it — and so that the reason a red line matters
# is attached to the test rather than remembered.  Exit codes, no assertion
# macro, for the same reason test_serialize_release_gate uses them.  It prints
# the digest line of its outputs (the label output_digest of `loop evidence
# levels`).
crucible_test(test_bit_exact_replay_invariant)
set_tests_properties(test_bit_exact_replay_invariant PROPERTIES
  LABELS "determinism;axiom-detsafe;output_digest")
# The same test with the heap pads of the first three rounds of the runner of
# repetitions.  Each pad moves the blocks of each size class by its own count
# of slots (src/fixy/check/Digest.cpp), and the test holds the same committed
# hashes.  So an address of the heap in an output fails one of the runs.
foreach(_heap_pad IN ITEMS 656 1312 1968)
  crucible_part_test(test_bit_exact_replay_invariant_pad_${_heap_pad}
    test_bit_exact_replay_invariant --crucible-heap-pad=${_heap_pad})
  set_tests_properties(test_bit_exact_replay_invariant_pad_${_heap_pad} PROPERTIES
    LABELS "determinism;axiom-detsafe")
endforeach()
# The two serialize tests carry the checkpoint_format_stability gate of
# misc/GUIDE.md §XIII.  Measured 2026-09-20: no TrainingCheckpoint type exists
# in the code, so the DAG wire format that serialize_region writes is the
# only checkpoint format there is.  test_serialize pins the byte count and
# a golden hash in source, which is the cross-process leg of the gate, and
# test_serialize_release_gate pins the field offsets under NDEBUG.  The
# cross-backend leg waits behind the same wall as cross_vendor_step_invariant:
# a second backend.
crucible_test(test_serialize)
# Release-mode (NDEBUG) witness: malformed wire bytes are rejected
# by Serialize.h's hard read_gated branch even when the precondition of the
# Refined door collapses to [[assume]].  Uses exit codes, not assert() (a no-op under NDEBUG).
crucible_test(test_serialize_release_gate)
# The reason of a load for one fault in each field of the fixed part of an op.
crucible_test(test_serialize_op_faults)
set_tests_properties(test_serialize test_serialize_release_gate PROPERTIES
  LABELS "determinism;axiom-detsafe")
crucible_test(test_cipher test_cipher.cpp test_cipher_ticks.cpp)
crucible_test(test_cipher_session_log)
crucible_test(test_cipher_session_gaps)
crucible_test(test_cipher_cut_store)
crucible_test(test_transaction)
# The identity checks and the claim check of a draft hold under the ignore
# semantic, where a CRUCIBLE_PRE is only an assumption.
crucible_test(test_transaction_ignore test_transaction.cpp)
crucible_contract_ignore_target(test_transaction_ignore)
# The executable has its own clock_gettime, so a case can make a clock read fail.
crucible_test(test_clock_failed_read)
crucible_test(test_transaction_owner)
# Each group of tests is a source file of its own, and each of the two units
# includes some of them by name.  Each unit then compiles the Vigil one time.
# One unit of them all compiles for too long.
crucible_test(test_vigil test_vigil.cpp test_vigil_depth_divergence_metadata.cpp)
crucible_test(test_ckernel)
# Each process-wide object, written in one shared library and read in
# another.  The test loads the two libraries with dlopen and RTLD_LOCAL, as
# crucible_native.py loads the two vessel libraries.
foreach(_process_wide_library process_wide_writer process_wide_reader)
  add_library(test_${_process_wide_library} SHARED ${_process_wide_library}.cpp process_wide_objects.cpp)
  target_link_libraries(test_${_process_wide_library} PRIVATE crucible)
endforeach()
# The run-time witness of the rule static-tls.  The initial-exec block of the
# control holds the limit of the rule, and the control loads after
# the writer and the reader.  The block of the plant has 64 times that size.
# glibc 2.43 keeps 1664 bytes of static TLS free for dlopen with the default
# tunables, so dlopen refuses the plant.  The test clears GLIBC_TUNABLES, so
# a tunable cannot make more static TLS free.  The two libraries take only the
# flags of the tree and no library of the base, so the block is their one
# thread-local variable.
crucible_rule_limit(static-tls _static_tls_limit)
math(EXPR _static_tls_plant_bytes "${_static_tls_limit} * 64")
add_library(test_static_tls_control SHARED static_tls_block.cpp)
target_compile_definitions(test_static_tls_control PRIVATE STATIC_TLS_BLOCK_BYTES=${_static_tls_limit})
add_library(test_static_tls_plant SHARED static_tls_block.cpp)
target_compile_definitions(test_static_tls_plant PRIVATE STATIC_TLS_BLOCK_BYTES=${_static_tls_plant_bytes})
foreach(_static_tls_library test_static_tls_control test_static_tls_plant)
  target_link_libraries(${_static_tls_library} PRIVATE crucible_dialect)
endforeach()
# The program links the archive of the base and the same entry points, so the
# cases also show that it shares each object with the libraries that it loads
# (the export of the tag of CRUCIBLE_PROCESS_WIDE in CMakeLists.txt).
crucible_test(test_process_wide_across_libraries test_process_wide_across_libraries.cpp process_wide_objects.cpp)
add_dependencies(test_process_wide_across_libraries test_process_wide_writer test_process_wide_reader
  test_static_tls_control test_static_tls_plant)
target_compile_definitions(test_process_wide_across_libraries PRIVATE
  PROCESS_WIDE_WRITER_PATH="$<TARGET_FILE:test_process_wide_writer>"
  PROCESS_WIDE_READER_PATH="$<TARGET_FILE:test_process_wide_reader>"
  STATIC_TLS_CONTROL_PATH="$<TARGET_FILE:test_static_tls_control>"
  STATIC_TLS_PLANT_PATH="$<TARGET_FILE:test_static_tls_plant>")
set_tests_properties(test_process_wide_across_libraries PROPERTIES ENVIRONMENT_MODIFICATION "GLIBC_TUNABLES=unset:")
crucible_test(test_reflect)
crucible_test(test_pool_allocator)
crucible_test(test_replay_engine)
crucible_test(test_external_storages)
crucible_test(test_result_storages)
crucible_test(test_vigil_storage_switch)
crucible_test(test_crucible_context)
crucible_test(test_crucible_context_migration)
crucible_test(test_region_switch)
# The reset of a trace ring refuses the ends of two rings, under the contract
# semantic of the preset and under the ignore semantic.
crucible_test(test_reset_of_two_ends)
crucible_test(test_reset_of_two_ends_ignore test_reset_of_two_ends.cpp)
crucible_contract_ignore_target(test_reset_of_two_ends_ignore)
# Lazy::get, the denominator bound of FractionalLattice and the release of the
# claim of a Vigil refuse a violation under the ignore semantic.
crucible_test(test_fatal_invariants_under_ignore)
crucible_contract_ignore_target(test_fatal_invariants_under_ignore)
# The message forms of a contract in a function of the namespace crucible
# report the message, and the rule layer-boundary gives the unit no finding.
crucible_test(test_contract_message)
# Each group of tests is a source file of its own, and test_vigil_dispatch.cpp
# includes each of them by name.  One unit then compiles the Vigil one time.  The
# group with the full rings is a program of its own, because its wrapper of the
# build of a graph holds the build stage.  A build with another signature fails the
# link.
crucible_test(test_vigil_dispatch)
crucible_test(test_vigil_dispatch_tails)
crucible_test(test_vigil_computes)
target_link_options(test_vigil_dispatch_tails PRIVATE
  "-Wl,--wrap=_ZN8crucible17build_trace_graphEN10foundation4core5AllocERNS0_5alloc5EpochINS3_7EpochOfINS_12TraceScratch5ArenaEEEEENS3_9EpochSlotINS_10TraceGraphES8_EENS_15TraceGraphShapeENS1_4ViewIKNS_4EdgeELm18446744073709551615EEE")
# The run of each model test is in several source files: the op packets,
# the compiled replay, and the run up to the memory plan with main.  The file
# with main includes the others by name.
crucible_test(test_mlp_trace)
crucible_test(test_resnet)
crucible_test(test_vit)
crucible_test(test_compute)
# Each of the two units includes files of the test by name.  One unit of them
# all compiles for too long.
crucible_test(test_compute_vit test_compute_vit.cpp test_compute_vit_attention_and_head.cpp)
# test_end_to_end.cpp includes the other files of the test by name.
crucible_test(test_end_to_end)
crucible_test(test_philox)
crucible_test(test_philox_golden)
crucible_test(test_philox_simd)
crucible_test(test_philox_det)
crucible_test(test_pool_allocator_alloc_class)
crucible_test(test_cipher_wait)
crucible_test(test_cipher_publish_tier)
crucible_test(test_cipher_tier_promotion)
crucible_test(test_cipher_durable)
crucible_test(test_cipher_root)
crucible_test(test_cipher_sync_dirs)
# The commit of many regions in one call: the store that it gives, each place where it stops, and a stop of
# the owner before each system call of it.  A part is the count of the regions of the call.
crucible_test(test_cipher_commit_regions)
# The store makes groups with a ring of io_uring, and the farm refuses the setup of a ring.  The store there
# commits one region at a time, so it makes no group that the test can compare.
crucible_near_target(test_cipher_commit_regions)
crucible_test(test_cipher_cut_commit PARTS 1 2 63 64)
# A store on a model of a disk that keeps only what a sync covered.  CRUCIBLE_DISK_MODEL gives the count of
# the seeds of its random calls.
set(_lost_sync_parts losses opens even_seeds odd_seeds)
crucible_test(test_cipher_lost_sync test_cipher_lost_sync.cpp state_tree.cpp PARTS ${_lost_sync_parts})
if(CRUCIBLE_DISK_MODEL STREQUAL "long")
  target_compile_definitions(test_cipher_lost_sync PRIVATE CRUCIBLE_DISK_MODEL_SEEDS=64)
else()
  target_compile_definitions(test_cipher_lost_sync PRIVATE CRUCIBLE_DISK_MODEL_SEEDS=8)
endif()
# The handler of the model allocates.  It runs only for a trapped call of the
# store, where the thread holds no lock of the allocator.  ThreadSanitizer
# reports each allocation in a handler, so this test turns off that report.
# Each race still ends the test.
if(CRUCIBLE_TSAN)
  list(TRANSFORM _lost_sync_parts PREPEND test_cipher_lost_sync_ OUTPUT_VARIABLE _lost_sync_tests)
  set_tests_properties(${_lost_sync_tests} PROPERTIES ENVIRONMENT
    "TSAN_OPTIONS=halt_on_error=1:report_signal_unsafe=0")
endif()
crucible_test(test_kernel_cache_levels)
# One claim of a slot of the kernel cache gives its one writer.  Two threads
# insert one content hash at the same time, and the tsan preset runs them.
crucible_test(test_kernel_cache_claims)
crucible_test(test_trace_ring_hot_path)
crucible_test(test_cipher_commit_lifetime)
crucible_test(test_chase_lev_deque)

# test_atomic_reads_per_turn counts the calls that a loop of reads runs,
# through the entry hook of -finstrument-functions.  A read of a cell that
# another thread writes must run on each turn.  -O2 and -fno-inline keep
# each read a call that the optimizer can move, in each preset.  A sanitizer
# and the counters of a profile-generate build put their own code into the
# loop, and that code keeps a pure read in place.  So the unit takes no
# sanitizer and no profile counter.  The source options come after the
# options of the build, and the compiler uses the last.
crucible_test(test_atomic_reads_per_turn)
set_property(SOURCE test_atomic_reads_per_turn.cpp APPEND PROPERTY COMPILE_OPTIONS
  -O2 -fno-inline -finstrument-functions -fno-sanitize=all -fno-profile-arcs -fno-profile-values)
# The libraries of the program have the sanitizer of the preset, and their
# marks CRUCIBLE_INLINE then force nothing.  The unit states that it links such
# objects, so it takes the same form of the mark (foundation/Platform.h).
if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND (CRUCIBLE_SANITIZE OR CRUCIBLE_TSAN))
  set_property(SOURCE test_atomic_reads_per_turn.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    CRUCIBLE_LINKS_SANITIZED_OBJECTS)
endif()

# Every configure refuses a compiler that does not have each fix in
# utils/toolchain/gcc/patches.  This test runs the probes on the compiler of the
# build, which must pass, and on stub compilers, which must each get the
# result that their behaviour calls for.  It resolves a ccache link to the
# compiler that ccache runs, and it configures the tree with a compiler that
# lacks a fix, which must stop.  No flag of a configuration changes the test,
# so it has the label one_run (assay.loop.affected, the one run of a test).
crucible_script_test(NAME patched_gcc_probe_self_test
  COMMAND ${CMAKE_COMMAND} -DCXX=${CRUCIBLE_REAL_CXX}
          -DWORK=${CMAKE_CURRENT_BINARY_DIR}/patched_gcc_probe_self_test
          -DSOURCE=${CMAKE_SOURCE_DIR}
          -P ${CMAKE_SOURCE_DIR}/cmake/probes/self_test.cmake)
set_tests_properties(patched_gcc_probe_self_test PROPERTIES LABELS "ci_guard;one_run")

# The tree configures, builds and tests only with the CMake and the ctest that
# the rows of cmake of utils/pins.txt pin.  The rule tool-pins (its test
# guard_tool_pins, from the block of the engine build below) holds each row of
# the pin table to its holder.  It rejects a ctest of another version that
# runs the tests, and a cmake, a ctest or a C++ compiler of another version in
# CMakeCache.txt.  The configure self-test plants each kind of pin against
# cmake/CMakePin.cmake, and a configure of a scratch project with a pin of
# another version must stop.  The test of the pin table plants each kind of
# pin row, and it makes sure that each master refuses a Python older than the
# pin python.  The test of the module of the rule reads the pin of CMake, the
# programs of a build and the walk to the ctest of a run, and it runs the
# check of a scratch build under the ctest of this build.  The test of the
# install plants each kind of install against utils/assay/setup/install.py,
# and it installs a planted tool with no network.  The test of the compiler
# setup plants the inputs of the key that CI gives its cache of the compiler.
crucible_script_test(NAME cmake_pin_configure_self_test
  COMMAND ${CMAKE_COMMAND} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cmake_pin_configure_self_test
          -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM} -P ${CMAKE_SOURCE_DIR}/cmake/CMakePinSelfTest.cmake)
crucible_script_test(NAME assay_core_test_pins
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.core.test_pins)
crucible_script_test(NAME assay_setup_test_pins
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.setup.test_pins)
crucible_script_test(NAME assay_setup_test_install
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.setup.test_install)
crucible_script_test(NAME assay_setup_test_gcc
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.setup.test_gcc)
crucible_script_test(NAME assay_setup_test_sail_x86
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.setup.test_sail_x86)
set_tests_properties(cmake_pin_configure_self_test assay_core_test_pins assay_setup_test_pins
  assay_setup_test_install assay_setup_test_gcc assay_setup_test_sail_x86 PROPERTIES LABELS "ci_guard")
set_tests_properties(assay_setup_test_pins PROPERTIES
  ENVIRONMENT "ASSAY_TEST_CMAKE=${CMAKE_COMMAND};ASSAY_TEST_CTEST=${CMAKE_CTEST_COMMAND};ASSAY_TEST_NINJA=${CMAKE_MAKE_PROGRAM}")

# The test of cmake/ConditionalFiles.cmake, which finds the headers with a
# preprocessor conditional for test/layer/CMakeLists.txt.  It builds a scratch
# project, and an edit that adds a conditional to a file must configure that
# project again in the next build.  No flag of a configuration changes the test.
crucible_script_test(NAME conditional_files_self_test
  COMMAND ${CMAKE_COMMAND} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/conditional_files_self_test
          -DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM} -P ${CMAKE_SOURCE_DIR}/cmake/ConditionalFilesSelfTest.cmake)
set_tests_properties(conditional_files_self_test PROPERTIES LABELS "ci_guard;one_run")

# The tests of cmake/Ccache.cmake.  Each one configures a small project.  The
# launcher case tries CRUCIBLE_USE_CCACHE=OFF with ccache in the environment
# and in -D, a launcher that is not ccache, and the ccache that PATH holds.
# The two relocation cases build one object with the plugin options of the
# tree, which name the source root and the build root.  A ccache hit from a
# different build root must give the object of a compile in the build root,
# and no object can name its build root, with ccache or without it.  Each
# relocation case takes a copy of the plugin of this build.  The wrapper case
# configures with the toolchain file and a compiler wrapper, and its build
# must load the plugin that the configure builds.  The symlink case builds
# through a symlink to the source root, and each text of __FILE__ must be a
# path from the source root.  The compiler and the plugin are the same in each
# configuration, and no case takes a flag of a configuration.
foreach(ccache_case launcher relocation plain_relocation symlink wrapper)
  crucible_script_test(NAME ccache_${ccache_case}_self_test
    COMMAND ${CMAKE_COMMAND} -DCXX=${CRUCIBLE_REAL_CXX} -DCASE=${ccache_case}
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/ccache_${ccache_case}_self_test
            -DPLUGIN_DIR=${CMAKE_BINARY_DIR}/quarantine
            -P ${CMAKE_SOURCE_DIR}/cmake/CcacheSelfTest.cmake)
  set_tests_properties(ccache_${ccache_case}_self_test PROPERTIES LABELS "ci_guard;one_run")
endforeach()

# The test of the stamps of the plugin through the cache.  It builds a small
# project with a rule table of its own, and it changes one row of each kind.
# Only the units that can use the row compile again, and each other unit hits,
# also from a copy of the project at a different path.  The test takes a copy
# of the plugin of this build.
# Each of the four groups of cases is a test of its own (the parts of
# assay.core.testing).
foreach(_stamp_part RANGE 3)
  crucible_script_test(NAME assay_loop_test_stamp_cache_${_stamp_part}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.loop.test_stamp_cache --part ${_stamp_part}/4)
  set_tests_properties(assay_loop_test_stamp_cache_${_stamp_part} PROPERTIES LABELS "ci_guard;meta"
    ENVIRONMENT "ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX};ASSAY_TEST_BUILD_DIR=${CMAKE_BINARY_DIR};ASSAY_TEST_CMAKE=${CMAKE_COMMAND};ASSAY_TEST_NINJA=${CMAKE_MAKE_PROGRAM}")
endforeach()

# The witness rows.  Each type that attests to a fact that it cannot see,
# such as a pin, a mapping, a descriptor, a permission or a context, has a
# witness row in utils/rule-table.txt with the expression of a forger, and
# test/fixy/CMakeLists.txt registers one written fixture for each row.  The
# rule witness-roster of the quarantine plugin refuses a class of
# include/fixy or include/foundation with a door shape and no row: a mint_
# friend, a passkey, a static factory, or a named friend or a friend type
# beside a closed constructor (the test guard_plugin).
# The fixtures of the witness rows.  The rule derived-files (the test
# guard_derived_files) fails when a fixture or the manifest is not what
# `loop derive witness-fixtures --write` writes from the rows.  The test of
# the writer compiles a planted fixture over a public constructor and over a
# private one with the compiler of this build, and it makes sure that ctest
# registers each fixture on disk.
crucible_script_test(NAME assay_loop_derive_test_witness_fixtures
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.loop.derive.test_witness_fixtures)
set_tests_properties(assay_loop_derive_test_witness_fixtures PROPERTIES
  LABELS "ci_guard"
  ENVIRONMENT "ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX};ASSAY_TEST_BUILD_DIR=${CMAKE_BINARY_DIR}")
# include/crucible/perf/bpf/vmlinux.h is what `loop derive vmlinux --write`
# writes from it: each record holds the attribute of CO-RE for the BPF target
# of GCC, and the header holds no clang pragma and no kfunc prototype.  The
# test also holds the write on a planted dump.
crucible_script_test(NAME assay_loop_derive_test_vmlinux
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.loop.derive.test_vmlinux)
set_tests_properties(assay_loop_derive_test_vmlinux PROPERTIES LABELS "ci_guard")
# utils/assay/core/cache.py gives each cache its limit, its eviction turn and
# a sample of its size.  The self-test proves that a sample gives the size,
# that a cache over its limit gets its turn at the next sample, and that an
# eviction leaves the cache under its limit.
crucible_script_test(NAME cache_dir_self_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest core.cache)
set_tests_properties(cache_dir_self_test PROPERTIES
    LABELS "ci_guard")
# Differential tests of the session relations against the projection
# oracle of Tirore, Bengtson and Carbone (ITP 2023).  The rule session-oracle
# (its test guard_session_oracle, from the block of the engine build below)
# emits the tests of test/session_oracle/ from golden.csv again and compares
# them with the committed files.  It needs no oracle and no compiler.  The
# group oracle of `guard selftest` (utils/assay/tests/oracle/) compiles the
# emitted tests, then a copy with one wrong row planted in each test, which
# must fail on that row.  It also tests the sources of the oracle and each
# rule of the store of compiled units on scratch units.  The oracle itself
# runs only when a person regenerates golden.csv.
#
# The group has SESSION_ORACLE_SELF_TEST_PARTS disjoint parts, and each part
# is one test.  The parts of utils/assay/tests/oracle/__init__.py gives the
# work of each part.  Part 0 checks the emitter, part 1 runs the cases of the
# store, and part 2 the cases of the spelled roots.  Each other part builds
# its share of the units of the emitted tests, one unit in each part in turn.
# The seven wire programs are the largest units: six clean programs and one
# planted program.  Each of the seven unit parts then gets one.  The store of
# utils/assay/oracle/unit_store.py keeps the result of each unit, and a part
# builds only the units with inputs that changed.  On 2026-10-09, with three
# parts, the parts took up to 5.6 s with each result from the store, and up
# to 9.1 s with no stored result.  With ten parts, they took up to 3.3 s and
# 5.0 s.  With no stored result, a part with a wire program takes about 0.6 s
# to start, 3.3 s for the longest compile of the program, and 0.5 s for the
# link and the run.
# PROCESSORS 8 lets CTest run the parts together.
set(SESSION_ORACLE_SELF_TEST_PARTS 10)
math(EXPR session_oracle_last_part "${SESSION_ORACLE_SELF_TEST_PARTS} - 1")
foreach(part RANGE ${session_oracle_last_part})
  crucible_script_test(NAME selftest_oracle_${part}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest oracle
            --part ${part}/${SESSION_ORACLE_SELF_TEST_PARTS})
  # A program unit links the archives of this build (the link of a program of
  # utils/assay/oracle/runner.py).
  set_tests_properties(selftest_oracle_${part} PROPERTIES
    LABELS "ci_guard;session_oracle"
    ENVIRONMENT "ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX};ASSAY_TEST_BUILD_DIR=${CMAKE_BINARY_DIR}"
    PROCESSORS 8)
endforeach()

# The mint inventory reads the mint records of the quarantine plugin in the
# objects of this build.  The rule derived-files (the test guard_derived_files)
# fails when misc/mint-inventory.md is not what `loop derive mint-inventory
# --write` writes, and the rule mint of the engine plugin (the test
# guard_plugin) holds the HS14 floor.  The test of the module,
# assay_loop_derive_test_mint_inventory, plants a census and a fixture
# directory.  The same rule compares utils/tools/row_hash_golden.txt, the
# cross-build witness of the row-hash fold, with the output of the program
# dump_row_hashes of this build on x86_64 (`loop derive row-hashes`).
crucible_test(test_calibrate)
crucible_test(test_cog_identity)
crucible_test(test_target_caps)
crucible_test(test_opcode_latency_table)
crucible_test(test_numa_nic)
crucible_test(test_nic_config)
crucible_test(test_nic_offload_audit)
crucible_test(test_sriov)
crucible_test(test_cntp_gpu_direct)
crucible_test(test_cntp_sharp)
crucible_test(test_cntp_tcam)
crucible_test(test_stub_discipline)
crucible_test(test_quarantine)
# The roster test reads each permission tag of include/ by reflection.  It
# includes each header that declares a permission row, or a parent tag that
# gives a row.  `loop derive header-lists --write` reads the parse trees,
# and it writes these headers into the fragment permission-row-headers.cmake
# as CRUCIBLE_PERMISSION_ROW_HEADERS.  The rule derived-files (the test
# guard_derived_files) fails when the fragment and the tree disagree.
include("${CMAKE_CURRENT_SOURCE_DIR}/permission-row-headers.cmake")
set(_permission_row_includes "")
foreach(_candidate IN LISTS CRUCIBLE_PERMISSION_ROW_HEADERS)
  string(APPEND _permission_row_includes "#include <${_candidate}>\n")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/permission_row/permission_row_headers.h"
     CONTENT "#pragma once\n@_permission_row_includes@" @ONLY)
crucible_test(test_permission_row_roster)
target_include_directories(test_permission_row_roster PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/permission_row")
# The roster test of the product borrows reads each class of the namespace
# crucible by reflection, and it compares each class that holds a borrow with
# its roster.  It includes product_headers.h, which test/layer/CMakeLists.txt
# writes with each crucible header that compiles alone.
crucible_test(test_product_borrow_roster)
target_include_directories(test_product_borrow_roster PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/layer/product_headers")
crucible_test(test_fits_cog)
crucible_test(test_cog_mimic)
# Writes the files of one CPU of a planted sysfs tree under ROOT: the id of
# its package, its core id and an L3 of 32 MB that the CPUs of SHARED share.
# A test reads such a tree through Topology::probe_tree.
function(crucible_planted_sysfs_cpu root cpu package core shared)
  set(cpu_dir "${root}/devices/system/cpu/cpu${cpu}")
  file(CONFIGURE OUTPUT "${cpu_dir}/cache/index3/level" CONTENT "3\n")
  file(CONFIGURE OUTPUT "${cpu_dir}/cache/index3/type" CONTENT "Unified\n")
  file(CONFIGURE OUTPUT "${cpu_dir}/cache/index3/size" CONTENT "32768K\n")
  file(CONFIGURE OUTPUT "${cpu_dir}/cache/index3/shared_cpu_list" CONTENT "${shared}\n")
  file(CONFIGURE OUTPUT "${cpu_dir}/topology/core_id" CONTENT "${core}\n")
  file(CONFIGURE OUTPUT "${cpu_dir}/topology/physical_package_id" CONTENT "${package}\n")
endfunction()
# A sysfs tree of two sockets that are not the same, with the package ids 0
# and 2.  The package 0 has cpu0 to cpu3: two cores with two threads each, an
# L3 for each core and the NUMA nodes 0 and 1.  The package 2 has cpu4 and
# cpu5: two cores that number from 0 again, one L3 and the node 3.  The
# Topology test (test/fixy) reads the tree.
set(CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT "${CMAKE_CURRENT_BINARY_DIR}/sysfs_two_packages")
crucible_planted_sysfs_cpu("${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}" 0 0 0 "0,2")
crucible_planted_sysfs_cpu("${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}" 1 0 1 "1,3")
crucible_planted_sysfs_cpu("${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}" 2 0 0 "0,2")
crucible_planted_sysfs_cpu("${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}" 3 0 1 "1,3")
crucible_planted_sysfs_cpu("${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}" 4 2 0 "4-5")
crucible_planted_sysfs_cpu("${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}" 5 2 1 "4-5")
# The two threads of each core of the package 0 are SMT siblings, and CPU 3 is
# isolated.
foreach(_sibling_pair "0;0,2" "2;0,2" "1;1,3" "3;1,3" "4;4" "5;5")
  list(GET _sibling_pair 0 _sibling_cpu)
  list(GET _sibling_pair 1 _sibling_list)
  file(CONFIGURE OUTPUT "${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}/devices/system/cpu/cpu${_sibling_cpu}/topology/thread_siblings_list"
       CONTENT "${_sibling_list}\n")
endforeach()
file(CONFIGURE OUTPUT "${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}/devices/system/cpu/isolated" CONTENT "3\n")
file(CONFIGURE OUTPUT "${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}/devices/system/node/node0/cpulist" CONTENT "0-1\n")
file(CONFIGURE OUTPUT "${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}/devices/system/node/node1/cpulist" CONTENT "2-3\n")
file(CONFIGURE OUTPUT "${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}/devices/system/node/node3/cpulist" CONTENT "4-5\n")
crucible_test(test_topology_discovery)
crucible_test(test_proc_text)
crucible_test(test_topology_graph)
crucible_test(test_topology_health)
crucible_test(test_topology_pingmesh)
crucible_test(test_topology_ptp)
# qemu user mode has no SO_TIMESTAMPING, and the test accepts its refusal
# only under the emulator.
crucible_test_reads_emulator(test_topology_ptp)
crucible_test(test_topology_telemetry)
crucible_test(test_congestion_telemetry)
# qemu user mode has no SO_MAX_PACING_RATE, and it answers TCP_INFO with the
# four bytes of an int.  The test skips its live socket case only under the
# emulator.
crucible_test_reads_emulator(test_congestion_telemetry)
crucible_test(test_asymmetric_failure)
crucible_test(test_computation_cache)
crucible_test(test_computation_cache_integration)
crucible_test(test_computation_cache_invalidation)
crucible_test(test_federation_protocol)
crucible_test(test_federation_session)
crucible_test(test_cipher_record_event)
# The first file includes the files of the drain loop and of the publish stage
# by name.  The files of the metadata log and of the sweep are units of their
# own, because one unit of them all compiles for too long.
crucible_test(test_background_thread_run_in_row test_background_thread_run_in_row.cpp
  test_background_thread_run_in_row_meta.cpp test_background_thread_run_in_row_sweep.cpp)
crucible_test(test_computation_cache_federation)

crucible_test(test_vessel_api_typed)
# The pointer and count pairs of the C entries, through libcrucible_vessel.so
# as a ctypes caller reaches it.  Each pair gives a value or the refusal of
# its entry, and the process lives.
crucible_test(test_vessel_c_entries)
target_link_libraries(test_vessel_c_entries PRIVATE crucible_vessel)
# The test exports a trace into the build directory.
crucible_near_target(test_vessel_c_entries)
# The export takes an absolute path, so the test writes its file under the
# binary directory by its absolute path.
target_compile_definitions(test_vessel_c_entries PRIVATE
  CRUCIBLE_EXPORT_DIRECTORY="${CMAKE_CURRENT_BINARY_DIR}"
  CRUCIBLE_EXPORT_FILE="${CMAKE_CURRENT_BINARY_DIR}/crtrace-c-entries.bin")
# A host that refuses one of the five threads of a create.  The program defines
# pthread_create, so each start of libcrucible_vessel.so goes through it.
crucible_test(test_vessel_start_refusals)
target_link_libraries(test_vessel_start_refusals PRIVATE crucible_vessel)
# The memory policy of the recording thread from the create of a Vigil to its end.
crucible_test(test_vessel_memory_policy)
target_link_libraries(test_vessel_memory_policy PRIVATE crucible_vessel)
crucible_test(test_vessel_entry_slots)
# The order of the steps of the open and the close of a session of a Vigil,
# on steps that fail at each step in turn: a failed open leaves no live Vigil,
# no attached allocator and no TLS state.
crucible_test(test_vessel_session_steps)
# The positions of the tensors of a call by their storage, against a search
# through each tensor, on random calls with shared storages.
crucible_test(test_vessel_storage_positions)
# The copy of a region that a replay reads, against the region: each record and
# scalar of each kind of op, and the bytes of the copy.
crucible_test(test_vessel_copied_region)
# The bits of the packed words of the record path: the generation of a
# storage, the words of a recipe and of a numerics policy, the word of a
# tensor, the placement word of the overflow digest, the header of the guard
# word and the flags of a ring entry, each against a literal.
crucible_test(test_record_packed_words)
# The words of the descriptors of many small views: two views with different
# lanes have two words.
crucible_test(test_tensor_words)
# The guard words of a fixed list of ops.  A changed word needs a new
# GUARD_WORD_VERSION, which the versions of the store and of the trace file
# follow.
crucible_test(test_guard_word_version)
# Each field of an op, of a tensor and of a scalar of a tail against the lists of
# the content hash: a field of a list moves no hash, and each other one does.
crucible_test(test_content_hash_fields)
# The table of the handles of the Vigils of the vessel: each status of a
# handle, on a table of two slots, and the end of a Vigil against the claims
# and the reads of a second thread.
crucible_test(test_vigil_handles)
# The type facts of the proof of the GIL of the vessel, and its mint in a
# process with no interpreter, where the weak symbol of the interpreter is
# null.
crucible_test(test_gil_held)
# The rows of the traced forwards of the vessel, with the steps of other code
# between the steps of one trace.
crucible_test(test_trace_book)
crucible_test(test_storage_nbytes_simd)
# The strided view of a tensor over the run of its slot: a dense matrix, a
# transpose, a broadcast row and a scalar, and each refusal of the door.
crucible_test(test_tensor_meta_strided)
crucible_test(test_tensor_meta_synthetic_address)
# Each route from bytes to a TensorMeta refuses a size or a stride past the
# bound of a TensorDim, and a slot reads back the lane that it wrote.
crucible_test(test_tensor_dim_bound)
# The vector check of the lanes of decode_tensor_shape agrees with the scalar
# predicate of the claims, at each level that the build compiles.
crucible_test(test_tensor_shape_decode)
# The trap checks of a build other than Debug (cmake/CodeFlags.cmake, 196b)
# end a child with a trap for a division by zero, the minimum by -1, a shift
# by the width and a float cast past the range.  A Debug build of the tests
# reports the same checks through UBSan, so only a build other than Debug
# holds the test.
if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
  crucible_test(test_release_traps)
endif()
crucible_test(test_trace_ring_pop_batch)
# A class of five keyed holders, in the form of the trace batch of the drain
# stage, moves in a Box through a parked Box channel between two stages.
crucible_test(test_trace_batch_channel)
# Each group of tests that drives a Vigil is a source file of its own, and
# test_region_cache.cpp includes each of them by name.
crucible_test(test_region_cache)
crucible_test(test_held_regions)
crucible_test(test_numerical_recipe)
crucible_test(test_recipe_pool)
crucible_test(test_recipe_registry)
crucible_test(test_recipe_integration)
crucible_test(test_recipe_coverage)
crucible_test(test_recipe_registry_tier)
crucible_test(test_recipe_registry_spec)
crucible_test(test_network_recipe)
crucible_test(test_ir001_comm)
crucible_test(test_forge_comm_phase)
crucible_test(test_mimic_network_backend)
crucible_test(test_mimic_semaphore)

# bench harness unit tests — include bench/ for bench_harness.h.
# Snapshot lives in <crucible/perf/SenseHub.h>, and the standard
# `crucible` include path reaches it.  The bench-local include below
# carries only bench_harness.h itself.  The test checks the statistical
# primitives, Snapshot::operator- and the affinity that a Run sets on the
# calling thread.  Each short Run::measure loads the BPF sense hub when
# the crucible target defines CRUCIBLE_HAVE_BPF, and a host without the
# capabilities only prints a warning.
crucible_test(test_bench_harness)
# A failed CRUCIBLE_BENCH_CHECK aborts under NDEBUG, which each preset that
# builds the benches defines.  The target defines NDEBUG on the command line,
# after the -UNDEBUG of crucible_test, so each header of the unit sees it.
crucible_test(test_bench_check)
target_include_directories(test_bench_check PRIVATE ${CMAKE_SOURCE_DIR}/bench)
target_compile_options(test_bench_check PRIVATE -DNDEBUG)
# Exercises the crucible::warden module — bounds-enforcement policy rails
# (SCHED_FIFO/RR priority clamp, mlock, CPU-pin helpers). Header-only,
# no special capabilities required at test time (the smoke checks the
# policy arithmetic / guard object semantics, not live scheduler calls).
# Each policy of the test reports no skipped knob.
crucible_test(test_warden_policy)
# The choice of a CPU reads the NUMA node from a topology of the planted tree
# of two sockets above.  The tree of cpu0 and cpu1024 names a CPU past the
# capacity of an AffinityMask, and the probe refuses it.
set(_past_capacity_root "${CMAKE_CURRENT_BINARY_DIR}/sysfs_cpu_past_capacity")
crucible_planted_sysfs_cpu("${_past_capacity_root}" 0 0 0 "0")
crucible_planted_sysfs_cpu("${_past_capacity_root}" 1024 0 1 "1024")
# The trees of node254, the first number that no NumaNodeId holds, and of
# node1023, the largest node number of the kernel.  The probe refuses each.
foreach(_past_node 254 1023)
  set(_past_node_root "${CMAKE_CURRENT_BINARY_DIR}/sysfs_node${_past_node}")
  crucible_planted_sysfs_cpu("${_past_node_root}" 0 0 0 "0-1")
  crucible_planted_sysfs_cpu("${_past_node_root}" 1 0 1 "0-1")
  file(CONFIGURE OUTPUT "${_past_node_root}/devices/system/node/node0/cpulist" CONTENT "0\n")
  file(CONFIGURE OUTPUT "${_past_node_root}/devices/system/node/node${_past_node}/cpulist" CONTENT "1\n")
endforeach()
target_compile_definitions(test_warden_policy PRIVATE TWO_PACKAGE_SYSFS_ROOT="${CRUCIBLE_TWO_PACKAGE_SYSFS_ROOT}"
                                                      PAST_CAPACITY_SYSFS_ROOT="${_past_capacity_root}"
                                                      NODE254_SYSFS_ROOT="${CMAKE_CURRENT_BINARY_DIR}/sysfs_node254"
                                                      NODE1023_SYSFS_ROOT="${CMAKE_CURRENT_BINARY_DIR}/sysfs_node1023")
# qemu user mode refuses the THP knob with einval, and the warden test accepts
# that refusal only under the emulator.
crucible_test_reads_emulator(test_warden_policy)
# The hot region registry: past the old cap of 256 regions from many threads,
# the refusal of a full table, the keys, and walks that race registrations.
crucible_test(test_warden_registry)
# Each affinity change outside fixy/os goes through the recording door, so
# an older pin proof stops being in force.
crucible_test(test_pin_event_door)
crucible_test(test_cntp_dataplane_tc_ebpf)
crucible_test(test_cntp_dataplane_xdp)

# crucible::perf::SenseHub sentinel TU.
# Verifies the observability substrate compiles + links
# through the standard `crucible` PUBLIC include path and that the
# Idx fence-post ordinals haven't drifted.  When CRUCIBLE_HAVE_BPF=1
# the test also loads the hub.  A process with the BPF capabilities
# then compares the switch counts of the loading thread with the counts
# of the kernel over a preemption in user mode, a preemption in kernel
# mode and a sleep.  A process without them prints one skip line.
crucible_test(test_perf_sense_hub_smoke)
crucible_test(test_perf_sense_hub_v2_layout)
if(CRUCIBLE_SENSE_HUB_V2 AND CRUCIBLE_SENSE_HUB_EXTENDED)
  target_compile_definitions(test_perf_sense_hub_v2_layout PRIVATE
    CRUCIBLE_EXPECT_SENSE_HUB_EXTENDED=1)
endif()
crucible_test(test_perf_sched_switch_smoke)
crucible_test(test_perf_pmu_sample_smoke)
crucible_test(test_perf_lock_contention_smoke)
crucible_test(test_perf_syscall_latency_smoke)
crucible_test(test_perf_senses_smoke)
crucible_test(test_perf_sched_tp_btf_smoke)
crucible_test(test_perf_syscall_tp_btf_smoke)
# perf::StealClock reads the steal of the host for each CPU of a list.  It
# loads only on an x86 KVM guest whose host shares steal time, and the test
# skips on any other host.
crucible_test(test_perf_steal_clock_smoke)
# Each embed unit of crucible_perf holds an ELF object of the BPF machine.  A
# build with no BPF substrate writes no embed unit, so only a build with
# CRUCIBLE_HAVE_BPF registers the test.  The test loads no program.
if(CRUCIBLE_HAVE_BPF)
  crucible_test(test_perf_bpf_objects)
  # The BTF of each stub object agrees with the userspace mirror of each
  # record that it shares, by name, offset and size of each member.
  crucible_test(test_bpf_mirror_btf)
  # The model of each object: the uses of its maps and the reads of damaged
  # copies, the refusal of each altered copy, and the compare of the maps, the
  # programs and the type records with what libbpf reads from the same bytes.
  # An open of libbpf calls no kernel, so no test here needs a capability.
  crucible_test(test_bpf_model)
  crucible_test(test_bpf_model_refusals)
  crucible_test(test_bpf_model_against_libbpf)
  # The prepare of each program for the fixed type records of a kernel: the
  # instructions, the records of the functions and of the lines, and the text of
  # each refusal.  The test calls no kernel.
  crucible_test(test_bpf_load_prepare)
  # Each program of a perf ring writes a slot through its commit word, and no
  # program reads an element that it deleted.  The test reads the instructions
  # of each object.
  crucible_test(test_bpf_ring_writers)
  # Each CO-RE relocation of each perf object resolves against the type
  # records of the running kernel, and its instruction takes the offset of the
  # kernel.  The test reads /sys/kernel/btf/vmlinux and loads no program, so
  # it needs no capability.  A host with no such file, or with one that the
  # process cannot open, skips the test (test/skipped_test.h).
  crucible_test(test_bpf_core_offsets)
  set_tests_properties(test_bpf_core_offsets PROPERTIES SKIP_RETURN_CODE 77)
  # Each of these relocations gives its known answer against a fixed set of
  # type records.  The test reads no kernel file, so it runs on each host.
  crucible_test(test_bpf_core_known_answers)
  # The instruction that the CO-RE resolver patches at each relocation is the
  # one that libbpf gives.  The prepare of libbpf creates the maps of an
  # object, so the test has the label bpf of the smoke tests below.
  crucible_test(test_bpf_core_against_libbpf)
  set_property(TEST test_bpf_core_against_libbpf APPEND PROPERTY LABELS bpf)
  set_property(TEST test_bpf_core_against_libbpf PROPERTY SKIP_RETURN_CODE 77)
  # Only these two tests link libbpf, their oracle.
  foreach(_libbpf_test test_bpf_model_against_libbpf test_bpf_core_against_libbpf)
    target_link_libraries(${_libbpf_test} PRIVATE PkgConfig::LIBBPF)
  endforeach()
  # The verifier of the running kernel accepts each object of the gate, with
  # no attach.  One run loads the objects of one kind of rights, so a skip of
  # the network objects hides no trace object.  The run with no argument
  # loads the trace objects.  The runs have the label bpf of the smoke tests
  # below.
  crucible_test(test_bpf_load)
  # Each sense that watches a process counts the known events of its own process,
  # and it counts none of a child.
  crucible_test(test_bpf_watched_process)
  # The sense hub counts each system call of its lists in each form of its programs,
  # no refused call, and each call that began before the load.
  crucible_test(test_bpf_hub_calls)
  # The start and the end of the sense hub on a thread give the hub of a load, and
  # they leave no program.
  crucible_test(test_bpf_hub_handles)
  # The range of each sense of the system calls holds a storm of events on one CPU,
  # where the kernel skips many runs of its programs.
  crucible_test(test_bpf_ring_ranges)
  set(_bpf_load_tests test_bpf_load test_bpf_watched_process test_bpf_hub_calls test_bpf_hub_handles
    test_bpf_ring_ranges)
  foreach(_bpf_rights network steal_time)
    crucible_part_test(test_bpf_load_${_bpf_rights} test_bpf_load ${_bpf_rights})
    list(APPEND _bpf_load_tests test_bpf_load_${_bpf_rights})
  endforeach()
  set_property(TEST ${_bpf_load_tests} APPEND PROPERTY LABELS bpf)
  set_property(TEST ${_bpf_load_tests} PROPERTY SKIP_RETURN_CODE 77)
endif()
# warden::DeadlineWatchdog compares the preemptions of the recording thread,
# which the kernel counts, with the miss budget of the Policy.  The test needs
# no capability: it plants the counts, and it judges the verdicts with an oracle.
crucible_test(test_warden_deadline_watchdog_smoke)
# warden::PreemptionCounter reads the preemptions of the recording thread from /proc.
# The test plants the counts and the ids of a thread in a folder of its own.
crucible_test(test_warden_preemption_counter)
# perf::WorkloadProfiler reads the SenseHub counters between calls and
# demotes a parallel ParallelismRule decision under scheduler stress.
# The smoke test checks that the profiler is move-only, passes the
# structural decision through with no Senses, skips the telemetry read
# for an L1-resident budget, clears its diagnostics on reset, never
# promotes, and dispatches a ProfiledDecision to the right arm.
crucible_test(test_perf_workload_profiler_smoke)
# Vigil ↔ DeadlineWatchdog wiring: verifies the
# bg-thread-write / fg-thread-read atomic counter publication path
# does not block the main thread, and that disabled/enabled Config
# behave correctly across a region transition.
crucible_test(test_vigil_deadline_watchdog)
target_include_directories(test_bench_harness PRIVATE ${CMAKE_SOURCE_DIR}/bench)
# The tests of the label bpf load BPF programs.  The gate runs them with no
# capabilities.  `loop nightly` runs them again through the launcher
# /usr/local/bin/crucible-caps (utils/assay/loop/caps.py), which gives each
# test CAP_BPF, CAP_PERFMON and CAP_DAC_READ_SEARCH.  A process that cannot
# load ends with the exit code of a skip (test/skipped_test.h), so the gate
# names the test as skipped and does not count a pass.
set(_bpf_smoke_tests
    test_perf_sense_hub_smoke test_perf_sched_switch_smoke test_perf_pmu_sample_smoke
    test_perf_lock_contention_smoke test_perf_syscall_latency_smoke test_perf_senses_smoke
    test_perf_sched_tp_btf_smoke test_perf_syscall_tp_btf_smoke test_perf_steal_clock_smoke
    test_perf_workload_profiler_smoke)
set_property(TEST ${_bpf_smoke_tests} APPEND PROPERTY LABELS bpf)
set_property(TEST ${_bpf_smoke_tests} PROPERTY SKIP_RETURN_CODE 77)
# A failed load is the common case in a restricted sandbox, and its
# diagnostic would mislead there.  So each load of the nine smoke tests
# takes the options kQuietLoad of crucible/perf/LoadOptions.h.

# MetaLogSession.h — the typed-session facade over the production MetaLog
# TensorMeta side channel.  Covers the permissioned endpoints, a session
# round trip, and the handle that a session gives back at End.  The second
# target builds the file with the ignore semantic, where each attack must
# still end the process: the mint of a run outside the live window of the
# log gives no run, and the expect of copy_at ends the process.
crucible_test(test_metalog_session)
crucible_test(test_metalog_session_ignore test_metalog_session.cpp)
crucible_contract_ignore_target(test_metalog_session_ignore)

# SingletonInitGraph.h: the registry of runtime singletons and the gate
# that refuses a cycle in their lazy-initialization graph.
crucible_test(test_singleton_init_graph)

crucible_test(test_observe_metrics_swmr)
crucible_test(test_observe_health)
crucible_test(test_observe_sdc_detect)

# Registration against the seal on the schema and kernel tables.  Writers
# register through a view minted before the seal, and a reader reads the
# sealed table with no lock.  Under the tsan preset, a write after the seal
# races the reader and stops the test.
crucible_test(test_registration_seal_race
  tsan/test_registration_seal_race.cpp)

# ── Negative-compile fixtures of the runtime ────────────────────────
#
# A fixture lives in test/<subject>_neg/.  The subject is the part of the
# runtime that the fixture checks: a directory of include/crucible
# (cntp_neg, cog_neg), or a family of its top-level headers
# (trace_neg, vigil_neg, dag_neg).  A registration names the fixture by its
# file name only.  The harness finds the one subject directory that holds
# the file, and the name of that directory is the ctest label.  A fixture
# that moves to a different subject keeps its registration.
#
# The target of a fixture is not part of the default build.  The driver
# replays the compile command of the target from compile_commands.json into
# an isolated object path.  The fixtures then run in parallel with no nested
# Ninja writer on the shared build tree.  The test passes only when the
# diagnostics of the compiler match each regex.  A fixture that compiles
# fails.  This gate is stronger than WILL_FAIL.
#
# The driver matches each regex against the lines of the SARIF log of the
# compile, which hold no source line.  A regex then cannot match the source
# text that the compiler quotes back.  The driver also reports how many lines
# of the fixture give an error.  Set
# CRUCIBLE_NEG_STRICT_SINGLE_ERROR=1 in the environment to make a fixture
# that fails for more than one reason a failure.
#
# ── The two-regex floor ──────────────────────────────────────────────
#
# The driver requires EVERY regex that it gets.  Two regexes are an AND.
# The first says that a rejection occurred, and the second says that the
# rejection occurred to the item under test.  One regex cannot say both,
# because a regex matches through its weakest alternative, and the weakest
# alternative of `SomeConcept|constraints.*not satisfied` is text that each
# failed concept check gives.  A fixture gated on `is private within this
# context` alone passes when any member of any class in the TU is touched
# from outside.  Each registration passes two or more regexes, and the
# harness refuses a registration with fewer.
#
# Write the generic half as `.*`-joined fragments of the wording, never as
# one exact phrase.  GCC says `associated constraints are not satisfied` in
# some rejections and `constraints not satisfied` in others, and neither is
# a substring of the other.  An alternation that lists one of them stops
# matching when the rejection path of a gate changes, while each fixture
# still rejects correctly, and the ctest summary for that looks the same as
# a real regression.  `constraints.*not satisfied` covers the two spellings.
#
# The specific half is the opposite discipline: it must be the exact token
# that the compile output of the fixture carries.  Take it from the
# diagnostic, not from the name of the fixture or its comment.
#
# A token from an identifier that the fixture uses is not sufficient.  The
# fixture can fail because it cannot find that identifier, and the output
# then contains the token.
#
# ── The refusal of a reflection ──────────────────────────────────────
#
# refuse_at_compile_time of foundation/reflect/Refusal.h gives two errors:
# its message, "constexpr message: TEXT [NAME]", and the stop that ends the
# constant evaluation, as a throw ended it.  The driver refuses an error
# that no regex matches.  So a fixture that passes through the door gives
# the regex of its message and this one regex of the stop.  Copy the line
# "${CRUCIBLE_REFUSAL_STOP_REGEX}" into the registration.  The variable
# reaches each folder of fixtures that this file adds.
set(CRUCIBLE_REFUSAL_STOP_REGEX
    "foundation/reflect/Refusal\\.h:[0-9]+:[0-9]+: error: .__builtin_unreachable\\(\\). is not a constant expression")
#
# One glob finds the source of each fixture, and the variable of its name
# holds its path.  A name with two files gets a list of two, and its
# registration refuses it.  On 2026-10-18, a glob for each of the 697
# registrations made each configure 0.75 s longer.  With CONFIGURE_DEPENDS,
# each build looks for a new or a removed file and then configures again.  So
# the build of a change with an unregistered fixture stops at the check of
# the registrations below.
file(GLOB _crucible_neg_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_SOURCE_DIR}/*_neg/*.cpp")
foreach(_crucible_neg_source IN LISTS _crucible_neg_sources)
  get_filename_component(_crucible_neg_name "${_crucible_neg_source}" NAME_WLE)
  list(APPEND _crucible_neg_source_${_crucible_neg_name} "${_crucible_neg_source}")
endforeach()
function(crucible_neg_compile_test name)
  set(sources ${_crucible_neg_source_${name}})
  list(LENGTH sources source_count)
  if(NOT source_count EQUAL 1)
    message(FATAL_ERROR
      "crucible_neg_compile_test(${name}): ${source_count} files named ${name}.cpp are under "
      "test/*_neg/, and a registration must find exactly one.  Put the fixture in the directory of "
      "its subject, or give two fixtures different names.")
  endif()
  list(GET sources 0 source)
  get_filename_component(subject_dir "${source}" DIRECTORY)
  get_filename_component(subject "${subject_dir}" NAME)
  math(EXPR written "${ARGC} - 1")
  crucible_add_fixture(${name} "${source}" ${written} ${ARGN})
  set_tests_properties(${name} PROPERTIES LABELS "${subject}")
  set_property(DIRECTORY APPEND PROPERTY CRUCIBLE_NEG_REGISTERED_SOURCES "${source}")
endfunction()
crucible_fixture_template(fixture_template_crucible crucible)
set(CRUCIBLE_FIXTURE_TEMPLATE fixture_template_crucible)

# The driver keeps the result of each fixture compile in a store, and it uses
# a stored result only while each input of the compile is the same.  The test
# compiles small fixtures in temporary trees, each with a store of its own.  It
# changes a header, adds a header earlier in the search list, beside a fixture
# and at an earlier path of a name with `..`, adds a file that a __has_include
# probe names and the header that a fatal error misses, puts a shared object of
# cc1plus on LD_LIBRARY_PATH, changes the compiler during a compile, compiles
# with a host language that has a GCC catalog, and damages and changes an
# entry.  It also gives the driver a budget table and ledgers of its own, and
# checks the warning, the error and the ledger rows of the CPU budget and of
# the instruction budget of a compile, the record of the inputs of each run, the
# kept command of a fixture, the earlier result that the undo of an edit uses,
# the memos of the answers of the compiler driver, of the hashes of the
# dependencies and of the budget, and the use of a result in a second work tree
# with the same files, with a different header and with a header that names
# the root of the second tree.  It plants a fixture with an error that no regex
# matches, with and without a ledger row.  It also compares the test record of
# the driver with the record of the test launcher for the same fixture.  It
# takes the quarantine plugin and
# its flags from the compile database of this build, and it plants fixtures
# that the plugin checks.  An error of the plugin that is no finding must fail
# a fixture, and an error of a finding must not.  The record of a fixture must
# hold the census of the plugin, from a compile and from the store, and the
# census must show the region macros.  The census of a fixture that compiles
# must come from the section of its object.  A compile that writes no SARIF
# log must fail its fixture.  A compile that ends in an internal compiler
# error must fail its fixture, and the store must keep no result of it.  The
# compile must run with the CPU limit of a compile of the build, and a compile
# whose compiler a signal stopped must fail its fixture with no stored result.
# Each check waits about one second for
# the files of its tree to age, and the checks run as
# FIXTURE_STORE_SELF_TEST_PARTS parts at the same time.  Part K runs each check
# whose position modulo the count of parts is K, and the count of parts is the
# count of checks, so each part runs one check.  Exit 3 reports a skip when
# the compiler cannot run, or when the host cannot give the condition of each
# check of the part, for example an instruction counter.
set(FIXTURE_STORE_SELF_TEST_PARTS 40)
math(EXPR fixture_store_last_part "${FIXTURE_STORE_SELF_TEST_PARTS} - 1")
foreach(part RANGE ${fixture_store_last_part})
  crucible_script_test(NAME fixture_store_self_test_${part}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.loop.test_fixture --cxx ${CRUCIBLE_REAL_CXX}
            --build-dir ${CMAKE_BINARY_DIR} --part ${part}/${FIXTURE_STORE_SELF_TEST_PARTS})
  set_tests_properties(fixture_store_self_test_${part} PROPERTIES
    LABELS "ci_guard"
    SKIP_RETURN_CODE 3)
endforeach()

# ─── DeadlineWatchdog::observe negative fixtures (HS14) ──────────────
#   The Bg/Init/Test gate keeps a hot-foreground replay-bound thread
#   from polling the warden watchdog.  Internally the watchdog now
#   reads CLOCK_BOOTTIME (NOT CLOCK_MONOTONIC) so a host suspend
#   doesn't freeze the window.  Two distinct-mismatch-class fixtures:
#   HotFgCtx (row-content) and a bare `int` (ctx-type).
# A body of run_joined uses no object of one owner thread through a reference
# from another thread: a producer claim and a Vigil.
crucible_neg_compile_test(neg_thread_run_joined_captures_a_producer_claim
  "static assertion failed: run_joined: the body captures .first. \\(field [_a-z]+, type \\{anonymous\\}::ClaimBrand&\\)"
  "its type is not Sendable")
crucible_neg_compile_test(neg_thread_run_joined_captures_a_vigil
  "static assertion failed: run_joined: the body captures .vigil. \\(field [_a-z]+, type crucible::Vigil&\\)"
  "its type is not Sendable")
crucible_neg_compile_test(neg_deadline_watchdog_hot_ctx
  "no matching function for call to .crucible::warden::DeadlineWatchdog::observe\\(const fixy::HotFgCtx&, const crucible::warden::RecordingClaimCell&\\)."
    "required for the satisfaction of .CtxFitsDeadlineWatchdog<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
crucible_neg_compile_test(neg_deadline_watchdog_non_ctx
  "no matching function for call to .crucible::warden::DeadlineWatchdog::observe\\(int, const crucible::warden::RecordingClaimCell&\\)."
    "required for the satisfaction of .IsCtx<Ctx>. .with Ctx = int.")
# The watchdog reads the claim in the cell of the recorder, two times in a look.
crucible_neg_compile_test(neg_recording_claim_cell_copied
  "use of deleted function .crucible::warden::RecordingClaimCell::RecordingClaimCell\\(const crucible::warden::RecordingClaimCell&\\)."
  "a copy of the cell keeps an old claim, and it misses the release of the recorder")
crucible_neg_compile_test(neg_recording_claim_cell_from_a_claim
  "neg_recording_claim_cell_from_a_claim\\.cpp:8:[0-9]+: error: no matching function for call to .crucible::warden::RecordingClaimCell::RecordingClaimCell\\("
  "candidate expects 0 arguments, 1 provided")

# ─── RdtscPinned witness negative fixtures (mint discipline) ─────────
#   RdtscPinned is the bench-local move-only proof that the
#   measurement thread was pinned to a single core via
#   BenchHarness::pin_().  Two distinct mismatch classes prove the
#   forge-resistance:
#     (1) no public default ctor (custom-ctor suppression)
#     (2) private nested mint_tag (friend-only access)
#   Both fixtures live in bench_neg/ and include <bench_harness.h>.  Their
#   compile template has bench/ on its path.
crucible_fixture_template(fixture_template_bench crucible)
target_include_directories(fixture_template_bench SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/bench)
set(CRUCIBLE_FIXTURE_TEMPLATE fixture_template_bench)
crucible_neg_compile_test(neg_bench_rdtsc_pinned_default_ctor
  "no matching function for call to .bench::RdtscPinned::RdtscPinned\\(\\)."
    "candidate 2: .constexpr bench::RdtscPinned::RdtscPinned\\([^)]*Option<[^)]*CpuIndex[^)]*, mint_tag\\).")
crucible_neg_compile_test(neg_bench_rdtsc_pinned_mint_tag_access
  "is private within this context"
    ".struct bench::RdtscPinned::mint_tag. is private within this context")
set(CRUCIBLE_FIXTURE_TEMPLATE fixture_template_crucible)

# The federation publish boundary gates on ArgsCanonicallyOrdered, which
# makes CanonicallyOrdered load-bearing: a non-canonical Args stack
# (Tagged<Stale<int>>) is rejected at federation_key, not silently mapped to
# a divergent cache slot.
crucible_neg_compile_test(neg_federation_key_noncanonical_args
  "no matching function for call to .federation_key<target, foundation::effects::Row<>, InvertedStack>\\(const crucible::cipher::federation::FederationHashKey&\\)."
    "required for the satisfaction of .ArgsCanonicallyOrdered<Args ...>. .with Args = .fixy::Tagged<fixy::Stale<int>, fixy::tags::source::FromUser>..")

# The consistency gates of lower_fence in mimic/Fence.h.  Four fixtures
# cover the distinct failure classes that the consteval lowering table
# refuses: three cross-trunk scopes (X86×accel, Arm×accel, Gpu×ARM) and one
# device-or-wider scope guarded below AcqRel.
crucible_neg_compile_test(neg_fence_x86_accel_scope
    "static assertion failed: cross-trunk fence"
    ".crucible::mimic::fence_arch_scope_consistent\\(crucible::mimic::FenceArch::X86, foundation::algebra::lattices::MemoryScope::Cta\\). evaluates to false")
crucible_neg_compile_test(neg_fence_arm_accel_scope
    "static assertion failed: cross-trunk fence"
    ".crucible::mimic::fence_arch_scope_consistent\\(crucible::mimic::FenceArch::Arm, foundation::algebra::lattices::MemoryScope::Gpu\\). evaluates to false")
crucible_neg_compile_test(neg_fence_gpu_arm_scope
    "static assertion failed: cross-trunk fence"
    ".crucible::mimic::fence_arch_scope_consistent\\(crucible::mimic::FenceArch::Gpu, foundation::algebra::lattices::MemoryScope::Inner\\). evaluates to false")
crucible_neg_compile_test(neg_fence_gpu_weak_strength
    "static assertion failed: device-or-wider GPU scope \\(Gpu / System\\) requires BarrierStrength >= AcqRel"
    "crucible::mimic::fence_strength_meets_scope\\(foundation::algebra::lattices::BarrierStrength::ReleaseStore, foundation::algebra::lattices::MemoryScope::Gpu\\)\\). evaluates to false")

# The Box-Muller transform of Philox, refused at a gate above its tier.
# The source is the polynomial path (PhiloxRng) and the gate demands
# Pure, which pins the polynomial path exactly at PhiloxRng.  The
# fixture pins the refused gate, the tier it demands and the source band.
crucible_neg_compile_test(neg_philox_box_muller_polynomial_det_wrong_tier_consume
    "constraints.*not satisfied"
    "requires_pure_tier<.*At<foundation::algebra::lattices::DetSafeTier::PhiloxRng>")

# dispatch_workload_decision has two gates, and each fixture reaches
# one.  hot_fg passes a well-formed ProfiledDecision under the hot
# foreground context, whose empty row lacks Bg.  raw_decision passes a
# context the gate admits with a decision written by hand, which the
# parameter type refuses.
crucible_neg_compile_test(neg_workload_decision_dispatch_hot_fg
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Bg>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsWorkloadDecisionDispatch<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
crucible_neg_compile_test(neg_workload_decision_dispatch_raw_decision
    "no matching function for call to .dispatch_workload_decision\\(const fixy::BgDrainCtx&, const fixy::concurrent::ParallelismDecision&,"
    "cannot convert .raw_decision. \\(type .const fixy::concurrent::ParallelismDecision.\\) to type .const crucible::perf::ProfiledDecision&.")

# ─── The carrier width of the effect row lattice ────────────────────
#
# The lattice carries a row as a uint64_t bitmask.  The check file of
# foundation/effects/Row.h bounds the Effect enum at 64 atoms, and the
# check file of foundation/effects/Effect.h pins its underlying type to
# uint8_t.  Neither assertion can fire from a
# fixture.  Each fixture puts the same form of assertion on a test
# universe: 65 atoms, and an atom with a uint16_t underlying type.  The
# fixtures check the form of the two assertions, not the live code.
crucible_neg_compile_test(neg_effect_row_cardinality_over_carrier
    "static assertion failed: .EffectRowCarrier_Overflow."
    "the comparison reduces to .\\(65 <= 64\\).")
crucible_neg_compile_test(neg_effect_row_atom_underlying_widened
    "static assertion failed: .EffectRowCarrier_Underlying."
    ".short unsigned int. is not the same as .unsigned char.")

# ─── cog/CogIdentity.h soundness gates ─────────────────────────────
#
# Two HS14 fixtures locking the dual gates on CogIdentity:
# * zero-uuid rejection — content_hash's pre clause refuses
#   default-constructed (uuid.is_zero() true) CogIdentity at
#   precondition contract evaluation.  Witnesses the data-invariant
#   gate that prevents KernelCache slot aliasing across uninitialized
#   Cogs.
# * non-compute kind rejection — IsComputeKind<K> concept refuses
#   non-compute CogKind atoms (NicPort, NvSwitch, ...) at template
#   substitution time.  Witnesses the concept gate that prevents
#   future per-Cog Mimic factories from accepting non-compute Cogs
#   as compute targets.
crucible_neg_compile_test(neg_cog_identity_content_hash_zero_uuid
    "non-constant condition for static assertion"
    "in .constexpr. expansion of .crucible::cog::content_hash\\(ZERO_UUID_FIXTURE\\)."
    "cog/CogIdentity.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
crucible_neg_compile_test(neg_cog_identity_compute_kind_rejects_nic
    "no matching function for call to .kernel_count_for<crucible::cog::CogKind::NicPort>\\(\\)."
    "required for the satisfaction of .IsComputeKind<K>. \\[with K = crucible::cog::CogKind::NicPort\\]")

# ─── cog/TargetCaps.h soundness gates (HS14) ───────────────────────
#
# Two fixtures, two distinct mismatch classes:
# * neg_target_caps_caps_for_rejects_psu_rail — CONCEPT gate.  HasCaps
#   refuses non-substrate CogKind atoms (PsuRail / BmcSensor /
#   aggregates) at template substitution time.  Witnesses the gate
#   that prevents future mint_cog_mimic / FitsCog / OpcodeLatencyTable
#   factories from binding to non-schedulable Cogs.
# * neg_target_caps_warp_size_not_power_of_two — DATA-INVARIANT gate.
#   PowerOfTwoLane Refined refuses non-power-of-two construction at
#   the precondition contract.  Witnesses the gate that prevents
#   GpuTargetCaps::warp_size = 33 from corrupting downstream occupancy
#   / wave-efficiency math.
crucible_neg_compile_test(neg_target_caps_caps_for_rejects_psu_rail
    "no matching function for call to .lookup_caps<crucible::cog::CogKind::PsuRail>\\(\\)."
    "required for the satisfaction of .HasCaps<K>. \\[with K = crucible::cog::CogKind::PsuRail\\]")
crucible_neg_compile_test(neg_target_caps_warp_size_not_power_of_two
    "__builtin_trap\\(\\).* is not a constant expression"
    "mint_refined<(fixy::)?refined_algebra::AllOf<(fixy::)?IsPowerOfTwo\\(\\), (fixy::)?BoundedAbove<128>\\(\\)>\\(\\), short unsigned int>\\(33\\)")

# cog/OffloadTarget.h, the one check that a Cog can carry an offload.
#   * neg_offload_target_feature_of_other_schema: a feature names a bit of
#     the schema of its own enum.
#   * neg_offload_target_no_kind: an offload names a kind of Cog.
crucible_neg_compile_test(neg_offload_target_feature_of_other_schema
    "no matching function for call to .validate_offload_target<crucible::cog::GpuFeature::GpuDirectRdma, crucible::cog::CogKind::NvSwitch>\\("
    "required for the satisfaction of .AdvertisesFeatureOf<Caps, Feature>. \\[with Caps = crucible::cog::NvSwitchTargetCaps")
crucible_neg_compile_test(neg_offload_target_no_kind
    "no matching function for call to .validate_offload_target<crucible::cog::SwitchFeature::AdaptiveRouting>\\("
    "the expression .sizeof \\.\\.\\. \\(\\(Kinds \\.\\.\\.\\)\\) > 0 \\[with Kinds = \\{\\}\\]. evaluated to .false.")

# ─── OpcodeLatencyTable HS14 fixtures ─────────────────────────────
#
# Two fixtures, distinct mismatch classes:
#   * Concept gate (HasOpcodeTable<K>) — refuses non-substrate Cogs
#     (PsuRail) at template substitution.  It mirrors the HasCaps
#     concept gate; double-rejection on HasCaps + opcodes_for-defined.
#   * Data-invariant gate (OrderedLatencyQuantiles) — the checked mint
#     refuses a p50/p99/p999 triple out of order.  The second pattern
#     names the predicate type and the refused triple, so only this
#     refusal matches.
crucible_neg_compile_test(neg_opcode_latency_rejects_psu_rail
    "no matching function for call to .lookup_opcodes<crucible::cog::CogKind::PsuRail>\\(\\)."
    "required for the satisfaction of .HasOpcodeTable<K>. \\[with K = crucible::cog::CogKind::PsuRail\\]")
crucible_neg_compile_test(neg_opcode_latency_quantiles_misordered
    "__builtin_trap\\(\\).* is not a constant expression"
    "mint_refined<crucible::cog::AreQuantilesOrdered\\(\\), crucible::cog::LatencyQuantiles>\\(crucible::cog::LatencyQuantiles\\{99, 50, 30\\}\\)")

# ─── cog/FitsCog.h soundness gates (HS14) ─────────────────────────
#
# Two fixtures, two distinct mismatch classes:
# * neg_fits_cog_oversubscribed — QUANTITY gate.  FitsCog refuses a
#   Row whose declared demand exceeds the substrate's compile-time
#   per-axis ceiling.  Witness: 999 SMs > 320 (max GPU SM count any
#   shipped silicon has).  Distinct class: numeric exceedance on a
#   SUBSTRATE-EXPOSED axis.  Without this gate, oversubscribed
#   schedules silently degrade in the runtime scheduler or fail late
#   inside vendor backends.
# * neg_fits_cog_non_substrate — SUBSTRATE-VALIDITY gate.
#   HasCogCapacity refuses non-substrate CogKind atoms (PsuRail /
#   BmcSensor / aggregates) at template substitution.  Distinct
#   class: structural binding failure ("this Cog has no budget axes
#   at all").  Without this gate, future mint_cog_mimic factories
#   would silently bind to PsuRail and produce no-op stubs that
#   drop scheduled work.
crucible_neg_compile_test(neg_fits_cog_oversubscribed
    "no matching function for call to .schedule_kernel<OversubscribedSmRow, crucible::cog::CogKind::Gpu>\\(\\)."
    "the expression .row_fits_cog_v<Row, K> \\[with Row = foundation::effects::ConcurrentRow<foundation::effects::resource::SmBudget<999> >. K = crucible::cog::CogKind::Gpu\\]. evaluated to .false.")
crucible_neg_compile_test(neg_fits_cog_non_substrate
    "no matching function for call to .schedule_kernel<TrivialRow, crucible::cog::CogKind::PsuRail>\\(\\)."
    "required for the satisfaction of .HasCogCapacity<K>. \\[with K = crucible::cog::CogKind::PsuRail\\]")

# cog/NicOffloadAudit.h, the read-only NIC offload audit.
#   * neg_nic_offload_audit_rejects_gpu: the audit refuses a kind other
#     than a NIC port in its constraint.
#   * neg_nic_offload_audit_raw_required_offloads: a raw integer mask does
#     not convert to the typed offload set.
crucible_neg_compile_test(neg_nic_offload_audit_rejects_gpu
    "no matching function for call to .audit_nic_offloads<crucible::cog::CogKind::Gpu>"
    "required for the satisfaction of .NicOffloadAuditableCog<K>. \\[with K = crucible::cog::CogKind::Gpu\\]")
crucible_neg_compile_test(neg_nic_offload_audit_raw_required_offloads
    "could not convert .1. from .unsigned int."
    "to .foundation::core::Bits<crucible::cog::NicFeature>.")

# cog/NumaNic.h, the read-only NUMA placement check of a NIC.
#   * neg_numa_nic_rejects_gpu: the check refuses a kind other than a NIC
#     port in its constraint.
#   * neg_numa_nic_raw_node: a raw integer does not convert to a NUMA
#     node id.
crucible_neg_compile_test(neg_numa_nic_rejects_gpu
    "no matching function for call to .verify_numa_pinning<crucible::cog::CogKind::Gpu>"
    "required for the satisfaction of .NumaNicAuditableCog<K>. \\[with K = crucible::cog::CogKind::Gpu\\]")
crucible_neg_compile_test(neg_numa_nic_raw_node
    "could not convert .0. from .unsigned int."
    "to .crucible::cog::NumaNodeId.")

# warden/Quarantine.h, the quarantine policy of the Cogs.  Each fixture
# pins the call or the class that is refused and the gate that refuses it.
#   * mint_bg_ctx, mint_hot_fg_ctx: only a context that owns Init mints a
#     policy.
#   * direct_construct: the constructor is private, so the mint is the one
#     door.
#   * record_fg_ctx, record_init_ctx: only a context that owns Bg records a
#     health, failure or probe fact.
#   * override_bg_ctx, override_hot_fg_ctx: only a context that owns Init
#     or Test forces a state.
#   * override_missing_permission: a forced state needs the operator token.
#   * zero_slots, zero_events: a policy has Cog slots and event slots.
crucible_neg_compile_test(neg_quarantine_mint_bg_ctx
    "no matching function for call to .mint_quarantine_policy<2>\\(fixy::BgDrainCtx\\)."
    "required for the satisfaction of .CtxFitsQuarantineMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >.")
crucible_neg_compile_test(neg_quarantine_mint_hot_fg_ctx
    "no matching function for call to .mint_quarantine_policy<2>\\(const fixy::HotFgCtx&\\)."
    "required for the satisfaction of .CtxFitsQuarantineMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
crucible_neg_compile_test(neg_quarantine_direct_construct
    ".constexpr crucible::warden::QuarantinePolicy<MaxCogs, MaxEvents>::QuarantinePolicy\\(crucible::warden::QuarantineConfig\\) \\[with long unsigned int MaxCogs = 2. long unsigned int MaxEvents = 8\\]. is private within this context"
    "declared private here")
crucible_neg_compile_test(neg_quarantine_record_fg_ctx
    "no matching function for call to .crucible::warden::QuarantinePolicy<2[^>]*>::on_health_event\\(const fixy::HotFgCtx&, crucible::cog::CogIdentity&, const fixy::Stale<crucible::topology::HealthSnapshot>&, int\\)."
    "required for the satisfaction of .CtxFitsQuarantineRecord<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
crucible_neg_compile_test(neg_quarantine_record_init_ctx
    "no matching function for call to .crucible::warden::QuarantinePolicy<2[^>]*>::record_recovery_probe\\(const fixy::ColdInitCtx&, crucible::cog::CogIdentity&, crucible::observe::ProbeOutcome&, int\\)."
    "required for the satisfaction of .CtxFitsQuarantineRecord<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >.")
crucible_neg_compile_test(neg_quarantine_override_bg_ctx
    "no matching function for call to .crucible::warden::QuarantinePolicy<2[^>]*>::operator_override\\(fixy::BgDrainCtx, "
    "required for the satisfaction of .CtxFitsQuarantineOverride<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >.")
crucible_neg_compile_test(neg_quarantine_override_hot_fg_ctx
    "no matching function for call to .crucible::warden::QuarantinePolicy<2[^>]*>::operator_override\\(const fixy::HotFgCtx&, "
    "required for the satisfaction of .CtxFitsQuarantineOverride<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
crucible_neg_compile_test(neg_quarantine_override_missing_permission
    "no matching function for call to .crucible::warden::QuarantinePolicy<2[^>]*>::operator_override\\(const fixy::ColdInitCtx&, crucible::cog::CogIdentity&, crucible::warden::QuarantineState, int, int\\)."
    "candidate expects 6 arguments, 5 provided")
crucible_neg_compile_test(neg_quarantine_operator_authority_no_ctx
    "static assertion failed: mint_permission_root<Tag>\\(\\) without a Ctx is only valid for permission_row<Tag> == Row<>"
    "In instantiation of .constexpr foundation::permissions::Permission<Tag, typename foundation::brand::undeducible_brand<[A-Za-z_][A-Za-z0-9_]*>::type> foundation::permissions::mint_permission_root\\(const Args& \\.\\.\\.\\) .with Tag = crucible::warden::quarantine_tag::OperatorOverride. Args = \\{\\}")
crucible_neg_compile_test(neg_quarantine_operator_authority_bg_ctx
    "no matching function for call to .mint_permission_root<crucible::warden::quarantine_tag::OperatorOverride>\\(const fixy::BgDrainCtx&\\)."
    "required for the satisfaction of .PermissionRootArgs<Tag, Args \\.\\.\\.>. .with Tag = crucible::warden::quarantine_tag::OperatorOverride. Args = \\{foundation::effects::Ctx<foundation::effects::Bg, ")
crucible_neg_compile_test(neg_quarantine_zero_slots
    "template constraint failure for .template<long unsigned int MaxCogs, long unsigned int MaxEvents>  requires  QuarantineCapacity<MaxCogs, MaxEvents> class crucible::warden::QuarantinePolicy."
    "the expression .MaxCogs > 0 \\[with MaxCogs = 0\\]. evaluated to .false.")
crucible_neg_compile_test(neg_quarantine_zero_events
    "template constraint failure for .template<long unsigned int MaxCogs, long unsigned int MaxEvents>  requires  QuarantineCapacity<MaxCogs, MaxEvents> class crucible::warden::QuarantinePolicy."
    "the expression .MaxEvents > 0 \\[with MaxEvents = 0\\]. evaluated to .false.")

# ─── §XXI Universal Mint Pattern for warden/ hubs ─────────────────
# Three mints (mint_hardening / mint_hot_region_registry_handle /
# mint_deadline_watchdog) each ship two HS14 neg-compile fixtures
# proving the CtxFits* concept gates fire on missing Init.
crucible_neg_compile_test(neg_hardening_mint_bg_ctx
    "no matching function for call to .mint_hardening\\(const fixy::BgDrainCtx&, const crucible::warden::TopologyRef&, crucible::warden::Policy&\\)."
    "required for the satisfaction of .CtxOwnsCapability<CtxT, foundation::effects::Effect::Init>. .with CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >.")
crucible_neg_compile_test(neg_hardening_mint_hot_fg_ctx
    "no matching function for call to .mint_hardening\\(const fixy::HotFgCtx&, const crucible::warden::TopologyRef&, crucible::warden::Policy&\\)."
    "required for the satisfaction of .CtxOwnsCapability<CtxT, foundation::effects::Effect::Init>. .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
# The cold init context owns Init but no Block, and the choice of the hot
# CPU reads sysfs.
crucible_neg_compile_test(neg_hardening_mint_cold_init_ctx
    "required for the satisfaction of .CtxAdmitsFs<CtxT>."
    "required for the satisfaction of .CtxFitsHardeningMint<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_hot_region_registry_mint_bg_ctx
    "constraint|constraints.*not satisfied"
    "CtxFitsHotRegionRegistryMint")
crucible_neg_compile_test(neg_hot_region_registry_mint_hot_fg_ctx
    "constraint|constraints.*not satisfied"
    "CtxFitsHotRegionRegistryMint")
crucible_neg_compile_test(neg_hot_region_registry_handle_direct_ctor
    "HotRegionRegistryHandle::HotRegionRegistryHandle\\(\\). is private within this context"
    "declared private here")
# Only a context of a test names a planted folder of threads, and a counter takes no bare
# path.  So no product reads a count that the kernel did not write.
crucible_neg_compile_test(neg_thread_folder_planted_by_product
    "no matching function for call to .crucible::warden::ThreadFolder::planted\\(const fixy::InitLoadCtx&, "
    "required for the satisfaction of .CtxFitsPlantedThreads<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_preemption_counter_opens_bare_path
    "no matching function for call to .crucible::warden::PreemptionCounter::open\\(const fixy::InitLoadCtx&, "
    "to type .const crucible::warden::ThreadFolder&.")
crucible_neg_compile_test(neg_deadline_watchdog_mint_bg_ctx
    "no matching function for call to .mint_deadline_watchdog\\(fixy::BgLoadCtx, crucible::warden::PreemptionCounter, crucible::warden::Policy&\\)."
    "required for the satisfaction of .CtxFitsDeadlineWatchdogMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_deadline_watchdog_mint_hot_fg_ctx
    "no matching function for call to .mint_deadline_watchdog\\(const fixy::HotFgCtx&, crucible::warden::PreemptionCounter, crucible::warden::Policy&\\)."
    "required for the satisfaction of .CtxFitsDeadlineWatchdogMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")

# ─── §XXI Universal Mint Pattern for perf/ hubs ───────────────────
# Each perf hub mint has at least two negative fixtures, and each fixture
# shows one context that the context gate of the mint rejects.
#
# The gate of each BPF hub mint demands a row that holds Alloc, IO and
# Block, because the load calls bpf(BPF_PROG_LOAD) and waits on the
# kernel verifier.  Each BPF hub has four fixtures: a background drain
# context, a hot foreground context, a cold init context and a
# background compile context.  Each fixture pins the gate, the row that
# the gate demands and the row of the context that it rejects.
crucible_neg_compile_test(neg_sense_hub_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSenseHubMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_sense_hub_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSenseHubMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
crucible_neg_compile_test(neg_sense_hub_v2_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSenseHubV2Mint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_sense_hub_v2_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSenseHubV2Mint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")

# The six other BPF hubs (LockContention, PmuSample, SchedSwitch,
# SchedTpBtf, SyscallLatency and SyscallTpBtf) have the same gate as the
# SenseHub mint.  WorkloadProfiler borrows a hub that is already loaded,
# and its gate is a different one.
crucible_neg_compile_test(neg_lock_contention_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsLockContentionMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_lock_contention_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsLockContentionMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
crucible_neg_compile_test(neg_pmu_sample_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsPmuSampleMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_pmu_sample_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsPmuSampleMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
crucible_neg_compile_test(neg_sched_switch_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSchedSwitchMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_sched_switch_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSchedSwitchMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
crucible_neg_compile_test(neg_sched_tp_btf_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSchedTpBtfMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_sched_tp_btf_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSchedTpBtfMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
crucible_neg_compile_test(neg_steal_clock_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsStealClockMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_steal_clock_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsStealClockMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
crucible_neg_compile_test(neg_syscall_latency_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSyscallLatencyMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_syscall_latency_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSyscallLatencyMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
crucible_neg_compile_test(neg_syscall_tp_btf_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSyscallTpBtfMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_syscall_tp_btf_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSyscallTpBtfMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
crucible_neg_compile_test(neg_workload_profiler_mint_bg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Init>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsWorkloadProfilerMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_workload_profiler_mint_hot_fg_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Init>. R2 = foundation::effects::Row<>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsWorkloadProfilerMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg,")
# The two constructors are private: a profiler comes only from its
# mint, and a ProfiledDecision only from a profiler.  The decision is
# not trivially copyable either, so std::bit_cast cannot forge one.
crucible_neg_compile_test(neg_workload_profiler_constructor_private
    "is private within this context"
    ".constexpr crucible::perf::WorkloadProfiler::WorkloadProfiler\\(crucible::perf::WorkloadProfilerConfig\\). is private")
crucible_neg_compile_test(neg_workload_profiler_decision_constructor_private
    "is private within this context"
    ".constexpr crucible::perf::ProfiledDecision::ProfiledDecision\\(fixy::concurrent::ParallelismDecision\\). is private")
crucible_neg_compile_test(neg_workload_profiler_decision_bit_cast
    "the expression .is_trivially_copyable_v<_To> .with _To = crucible::perf::ProfiledDecision.. evaluated to .false."
    ".crucible::perf::ProfiledDecision. is not trivially copyable")

# The second pair of fixtures for each BPF hub mint:
#
#   * _cold_init_ctx: ColdInitCtx claims Alloc and IO and no Block.  It
#     holds the startup capability, and the gate rejects it on the row.
#   * _bg_compile_ctx: BgCompileCtx holds the background capability and
#     claims Row<Bg, Alloc, IO>, so it fails on Block alone.  With the
#     fixture above, it shows that the gate reads the wait and not the
#     capability source.
#
# Each gate is its own concept over its own <hub>_required_row alias, so
# a pair for the family as a whole would leave the other gates with no
# witness.
crucible_neg_compile_test(neg_lock_contention_mint_cold_init_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsLockContentionMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_lock_contention_mint_bg_compile_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsLockContentionMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_pmu_sample_mint_cold_init_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsPmuSampleMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_pmu_sample_mint_bg_compile_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsPmuSampleMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_sched_switch_mint_cold_init_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSchedSwitchMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_sched_switch_mint_bg_compile_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSchedSwitchMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_sched_tp_btf_mint_cold_init_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSchedTpBtfMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_sched_tp_btf_mint_bg_compile_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSchedTpBtfMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_sense_hub_mint_cold_init_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSenseHubMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_sense_hub_mint_bg_compile_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSenseHubMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_syscall_latency_mint_cold_init_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSyscallLatencyMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_syscall_latency_mint_bg_compile_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSyscallLatencyMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_syscall_tp_btf_mint_cold_init_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSyscallTpBtfMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_syscall_tp_btf_mint_bg_compile_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSyscallTpBtfMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_sense_hub_v2_mint_cold_init_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSenseHubV2Mint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init,")
crucible_neg_compile_test(neg_sense_hub_v2_mint_bg_compile_ctx
    "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) .with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block>. R2 = foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO>.. evaluated to .false."
    "required for the satisfaction of .CtxFitsSenseHubV2Mint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")

# 3 strengthening fixtures: SECOND mismatch class per mint = non-IsCtx.
# CtxFitsXMint = IsCtx<Ctx> ∧ CtxOwnsCapability<Ctx, Init>; fixtures
# above exercise the row half (different Init-less Ctx shapes);
# fixtures below exercise the IsCtx half via raw struct rejection.
crucible_neg_compile_test(neg_hardening_mint_not_a_ctx
    "constraint|constraints.*not satisfied"
    "CtxFitsHardeningMint")
crucible_neg_compile_test(neg_hot_region_registry_mint_not_a_ctx
    "constraint|constraints.*not satisfied"
    "CtxFitsHotRegionRegistryMint")
crucible_neg_compile_test(neg_deadline_watchdog_mint_not_a_ctx
    "no matching function for call to .mint_deadline_watchdog\\(NotACtx, crucible::warden::PreemptionCounter, crucible::warden::Policy&\\)."
    "required for the satisfaction of .IsCtx<Ctx>. .with Ctx = NotACtx.")
# The source of a watchdog is a PreemptionCounter, so a raw null pointer is no
# source.
crucible_neg_compile_test(neg_deadline_watchdog_mint_raw_pointer_source
    "no matching function for call to .mint_deadline_watchdog\\(fixy::ColdInitCtx, std::nullptr_t, crucible::warden::Policy&\\)."
    "cannot convert .nullptr. .type .std::nullptr_t.. to type .crucible::warden::PreemptionCounter.")

# cntp/dataplane/Xdp.h.  Each fixture reaches one gate:
#   * neg_xdp_raw_program_spec: the admission of a NIC takes a declared
#     program, not a raw spec.
#   * neg_xdp_mint_bg_ctx: only a context that owns Init mints a plan.
#   * neg_xdp_mint_not_a_ctx: a bare struct is not a context.
#   * neg_xdp_map_non_pod_value: a map value is trivially copyable.
#   * neg_xdp_map_oversized_value: a map element fits the 16-bit width field.
#   * neg_xdp_map_key_without_equality: a map image finds a key by its
#     equality, not by an accident of its bytes.
#   * neg_xdp_program_foreign_tag: a spec under the public source tag is no
#     declared program.
#   * neg_xdp_program_key_outside_mint: only the door of mint_xdp_program
#     writes the key of the tag of a program.
#   * neg_bpf_map_spec_foreign_tag: a map spec under the public source tag is
#     no declared map spec.
#   * neg_bpf_map_spec_key_outside_mint: only the door of mint_bpf_map_spec
#     writes the key of the tag of a map spec.
crucible_neg_compile_test(neg_bpf_map_spec_foreign_tag
    "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::BpfMap>. to non-scalar type"
    "Tagged<\\[\\.\\.\\.\\],crucible::cntp::dataplane::declared::BpfMap>. requested")
crucible_neg_compile_test(neg_bpf_map_spec_key_outside_mint
    ".constexpr crucible::cntp::dataplane::detail::BpfMapKey::BpfMapKey\\(\\). is private within this context"
    "declared private here")
crucible_neg_compile_test(neg_xdp_program_foreign_tag
    "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::Xdp>. to non-scalar type"
    "Tagged<\\[\\.\\.\\.\\],crucible::cntp::dataplane::declared::XdpProgram>. requested")
crucible_neg_compile_test(neg_xdp_program_key_outside_mint
    ".constexpr crucible::cntp::dataplane::detail::XdpProgramKey::XdpProgramKey\\(\\). is private within this context"
    "declared private here")
crucible_neg_compile_test(neg_xdp_raw_program_spec
    "invalid initialization of reference of type .const crucible::cntp::dataplane::DeclaredXdpProgram&."
    "from expression of type .const crucible::cntp::dataplane::XdpProgramSpec.")
crucible_neg_compile_test(neg_xdp_mint_bg_ctx
    "no matching function for call to .mint_xdp_program\\(fixy::BgDrainCtx&"
    "required for the satisfaction of .CtxOwnsCapability<Ctx, foundation::effects::Effect::Init>.")
crucible_neg_compile_test(neg_xdp_mint_not_a_ctx
    "no matching function for call to .mint_xdp_program\\(NotACtx"
    "required for the satisfaction of .IsCtx<Ctx>. .with Ctx = NotACtx.")
crucible_neg_compile_test(neg_xdp_map_non_pod_value
    "no matching function for call to .mint_bpf_map_spec<Key, CountedValue>"
    "required for the satisfaction of .BpfScalar<T>. .with T = CountedValue.")
crucible_neg_compile_test(neg_xdp_map_oversized_value
    "no matching function for call to .mint_bpf_map_spec<Key, WideValue>"
    "requires \\(BpfMapElement<Key>\\) && \\(BpfMapElement<Value>\\)")
crucible_neg_compile_test(neg_xdp_map_key_without_equality
    "template constraint failure for .template<class Key, class Value, unsigned int MaxEntries, crucible::cntp::dataplane::BpfMapKind Kind>"
    "required for the satisfaction of .BpfKey<Key>. .with Key = Key.")

# cntp/dataplane/TcEbpf.h.  Each fixture reaches one gate:
#   * neg_tc_ebpf_raw_program_spec: the admission of a NIC takes a declared
#     plan.
#   * neg_tc_ebpf_mint_bg_ctx: only an Init-row context mints a plan.
#   * neg_tc_ebpf_mint_raw_ifindex: a plan takes an admitted index.
#   * neg_tc_ebpf_raw_flow_class: a map value is a declared flow class.
#   * neg_tc_ebpf_flow_class_raw_dscp and neg_tc_ebpf_flow_class_raw_classid:
#     a flow class takes admitted fields.
#   * neg_tc_ebpf_zero_flow_map: a map holds at least one flow.
#   * neg_tc_ebpf_foreign_tag: a spec under the public source tag is no
#     declared program.
#   * neg_tc_ebpf_key_outside_mint: only the door of the two mints writes the
#     key of the tag of a program or a flow class.
crucible_neg_compile_test(neg_tc_ebpf_raw_program_spec
    "invalid initialization of reference of type .const crucible::cntp::dataplane::DeclaredTcProgram&."
    "from expression of type .const crucible::cntp::dataplane::TcProgramSpec.")
crucible_neg_compile_test(neg_tc_ebpf_mint_bg_ctx
    "no matching function for call to .mint_tc_program\\(fixy::BgDrainCtx&, "
    "required for the satisfaction of .CtxFitsTcMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, ")
crucible_neg_compile_test(neg_tc_ebpf_mint_raw_ifindex
    "no matching function for call to .mint_tc_program\\(fixy::ColdInitCtx&, const crucible::cntp::NicInterfaceName&, uint32_t, "
    "cannot convert .11. \\(type .uint32_t. \\{aka .unsigned int.\\}\\) to type .crucible::cntp::dataplane::TcIfIndex.")
crucible_neg_compile_test(neg_tc_ebpf_raw_flow_class
    "cannot convert .const crucible::cntp::dataplane::TcFlowClass. to .const crucible::cntp::dataplane::DeclaredTcFlowClass&."
    "fixy::Tagged<crucible::cntp::dataplane::TcFlowClass, crucible::cntp::dataplane::declared::TcEbpf>")
crucible_neg_compile_test(neg_tc_ebpf_foreign_tag
    "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::TcEbpf>. to non-scalar type"
    "Tagged<\\[\\.\\.\\.\\],crucible::cntp::dataplane::declared::TcEbpf>. requested")
crucible_neg_compile_test(neg_tc_ebpf_key_outside_mint
    ".constexpr crucible::cntp::dataplane::detail::TcEbpfKey::TcEbpfKey\\(\\). is private within this context"
    "declared private here")
crucible_neg_compile_test(neg_tc_ebpf_flow_class_raw_dscp
    "could not convert .46. from .uint8_t. \\{aka .unsigned char.\\} to .crucible::cntp::dataplane::TcDscp."
    "fixy::Refinement<fixy::InRange<0, 63>\\(\\), unsigned char, false>")
crucible_neg_compile_test(neg_tc_ebpf_flow_class_raw_classid
    "could not convert .65537. from .uint32_t. \\{aka .unsigned int.\\} to .crucible::cntp::dataplane::TcClassId."
    "fixy::Refinement<fixy::IsPositive\\(\\), unsigned int, false>")
crucible_neg_compile_test(neg_tc_ebpf_zero_flow_map
    "template constraint failure for .template<unsigned int MaxFlows>  requires  MaxFlows > 0 class crucible::cntp::dataplane::TcFlowClassMap."
    "In substitution of .template<unsigned int MaxFlows>  requires  MaxFlows > 0 class crucible::cntp::dataplane::TcFlowClassMap .with unsigned int MaxFlows = 0..")

# mimic::CogMimic comes only from mint_cog_mimic.  Each fixture reaches
# one gate:
#
#   * non_substrate: CtxFitsCogMimic refuses a kind that is not a Mimic
#     substrate, such as a power rail.
#   * ctx_row_missing and mint_hot_fg_ctx: the mint refuses a context
#     that owns neither Init nor Bg.
#   * aggregate_build, private_constructor and default_construct: no
#     constructor that a caller can reach binds an identity.
#   * bit_cast: the class is not trivially copyable, so no CogMimic is
#     built from bytes.
#   * temporary_identity: the mint refuses an identity that is a
#     temporary, which the CogMimic would outlive.
crucible_neg_compile_test(neg_cog_mimic_non_substrate
    "no matching function for call to .allocate_cog_mimic_slot<crucible::cog::CogKind::PsuRail, fixy::ColdInitCtx>\\(\\)."
    "required for the satisfaction of .IsMimicSubstrate<K>. \\[with K = crucible::cog::CogKind::PsuRail\\]")
crucible_neg_compile_test(neg_cog_mimic_ctx_row_missing
    "no matching function for call to .mint_cog_mimic<crucible::cog::CogKind::Gpu>\\(const fixy::TestRunnerCtx&,"
    "required for the satisfaction of .CtxFitsCogMimic<Ctx, K>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test,")
crucible_neg_compile_test(neg_cog_mimic_mint_hot_fg_ctx
    "no matching function for call to .mint_cog_mimic<crucible::cog::CogKind::Gpu>\\(const fixy::HotFgCtx&,"
    "required for the satisfaction of .CtxFitsCogMimic<Ctx, K>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >. K = crucible::cog::CogKind::Gpu\\]")
crucible_neg_compile_test(neg_cog_mimic_aggregate_build
    "no matching function for call to .crucible::mimic::CogMimic<crucible::cog::CogKind::Gpu>::CogMimic\\(<brace-enclosed initializer list>\\)."
    "no known conversion for argument 1 from .crucible::cog::CogIdentity\\*. to .crucible::cog::KindedIdentity<crucible::cog::CogKind::Gpu>.")
crucible_neg_compile_test(neg_cog_mimic_private_constructor
    "is private within this context"
    ".constexpr crucible::mimic::CogMimic<K>::CogMimic\\(crucible::cog::KindedIdentity<K>, CalibratedCaps, OpcodeTable\\) \\[with crucible::cog::CogKind K = crucible::cog::CogKind::Gpu.")
crucible_neg_compile_test(neg_cog_mimic_default_construct
    "use of deleted function .crucible::mimic::CogMimic<K>::CogMimic\\(\\) \\[with crucible::cog::CogKind K = crucible::cog::CogKind::Gpu\\]."
    "a CogMimic binds a calibrated identity. take one from mint_cog_mimic")
crucible_neg_compile_test(neg_cog_mimic_bit_cast
    "the expression .is_trivially_copyable_v<_To> \\[with _To = crucible::mimic::CogMimic<crucible::cog::CogKind::Gpu>\\]. evaluated to .false."
    ".crucible::mimic::CogMimic<crucible::cog::CogKind::Gpu>. is not trivially copyable")
crucible_neg_compile_test(neg_kinded_identity_private_constructor
    ".constexpr crucible::cog::KindedIdentity<K>::KindedIdentity\\(foundation::core::Ref<const crucible::cog::CogIdentity>\\) \\[with crucible::cog::CogKind K = crucible::cog::CogKind::Gpu\\]. is private within this context"
    "declared private here")
crucible_neg_compile_test(neg_cog_mimic_temporary_identity
    "use of deleted function .static void crucible::cog::KindedIdentity<K>::check\\(const crucible::cog::CogIdentity&&\\)"
    "the kinded identity borrows its identity, so a temporary dangles at the end of the full expression. bind the identity to a name first")

# ─── topology::TopologyGraph ──────────────────────────────────────────
#
#   * neg_topology_graph_non_ctx_first_arg — an int in the context slot is
#     refused by the IsCtx constraint, not deep inside the frame door.
#   * neg_topology_graph_test_ctx_refused — a test context carries no Init
#     row, so it cannot open the frame door of the graph.
#   * neg_topology_edges_incident_on_named_view_mut — edges_incident_on
#     takes the ViewMut of a frame by value, so a call with the named ViewMut
#     would copy the one writer of the run.
#   * neg_topology_graph_body_returns_view — a body of with_graph whose
#     result holds a View of the graph binds to the twin of the result.
#   * neg_topology_graph_body_stores_view — a body of with_graph that
#     writes a View of the graph into its caller binds to the store twin.
crucible_neg_compile_test(neg_topology_graph_non_ctx_first_arg
    "no matching function for call to .crucible::topology::DiscoverySnapshot<1, 1>::with_graph\\(int,"
    "IsCtx<Ctx>. \\[with Ctx = int\\]")
crucible_neg_compile_test(neg_topology_graph_test_ctx_refused
    "no matching function for call to .crucible::topology::DiscoverySnapshot<1, 1>::with_graph\\(const fixy::TestRunnerCtx&,"
    "CtxFitsTopologyGraph<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test")
crucible_neg_compile_test(neg_topology_edges_incident_on_named_view_mut
    "use of deleted function .foundation::core::ViewMut<T, Brand, Extent>::ViewMut\\(const foundation::core::ViewMut<T, Brand, Extent>&\\) \\[with T = crucible::topology::EdgeId.*\\].: a ViewMut is the one writer of its run: a copy would be a second writer"
    "initializing argument 2 of .constexpr std::size_t crucible::topology::TopologyGraph::edges_incident_on\\(crucible::topology::NamedNodeId, foundation::core::ViewMut<crucible::topology::EdgeId, Brand, Extent>\\) const")
crucible_neg_compile_test(neg_topology_edge_by_id_raw_id
    "cannot convert .crucible::topology::EdgeId. to .crucible::topology::NamedEdgeId."
    "initializing argument 1 of .constexpr foundation::core::Option<crucible::topology::TopologyEdge> crucible::topology::TopologyGraph::edge_by_id\\(crucible::topology::NamedEdgeId\\) const.")
crucible_neg_compile_test(neg_topology_named_node_of_none
    "no matching function for call to .mint_refined_constant<crucible::topology::named_id, crucible::topology::NodeId::none\\(\\)>\\(\\)."
    "required for the satisfaction of .AdmittedConstant<Pred, Value>. \\[with Pred = crucible::topology::IsNamedId\\{\\}. Value = crucible::topology::NodeId\\{4294967295\\}\\]")
crucible_neg_compile_test(neg_topology_graph_body_returns_view
    "use of deleted function .void crucible::topology::DiscoverySnapshot<MaxNodes, MaxEdges>::with_graph\\(const Ctx&, Body&&\\) const"
    "the result of a body of with_graph leaves the frame of the graph, so it holds no view and no reference")
crucible_neg_compile_test(neg_topology_graph_body_stores_view
    "use of deleted function .void crucible::topology::DiscoverySnapshot<MaxNodes, MaxEdges>::with_graph\\(const Ctx&, Body&&\\) const"
    "a body of a frame door stores no borrow outside the frame")

# ─── topology::Discovery ──────────────────────────────────────────────
#
#   * neg_topology_discovery_mint_test_ctx — a snapshot is built only from
#     an initialisation context; a test context is refused.
#   * neg_topology_discovery_direct_construct — the snapshot's constructor
#     is private, so the mint is the only door.
#   * neg_topology_discovery_raw_lspci_text — a parser takes only text
#     tagged as External, never a raw string.
#   * neg_topology_discovery_zero_nodes — a snapshot needs at least one node
#     slot and one edge slot.
#   * neg_topology_discovery_snapshot_copy and
#     neg_topology_discovery_snapshot_returned — a snapshot never copies or
#     moves, because it holds each of its tables in place.
crucible_neg_compile_test(neg_topology_discovery_mint_test_ctx
    "no matching function for call to .mint_discovery_snapshot<1, 1>.fixy::TestRunnerCtx&"
    "CtxFitsDiscoveryInit<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test")
crucible_neg_compile_test(neg_topology_discovery_direct_construct
    "is private within this context"
    "DiscoverySnapshot<MaxNodes, MaxEdges>::DiscoverySnapshot\\(\\)")
crucible_neg_compile_test(neg_topology_discovery_raw_lspci_text
    "could not convert .\\(const char\\*\\)\"Slot:.* from .const char\\*. to .crucible::topology::ExternalDiscoveryText."
    "fixy::Tagged<foundation::core::TextView, fixy::tags::source::External>")
crucible_neg_compile_test(neg_topology_discovery_zero_nodes
    "no matching function for call to .mint_discovery_snapshot<0, 1>.fixy::ColdInitCtx&"
    "required for the satisfaction of .DiscoveryShape<MaxNodes, MaxEdges>. \\[with MaxNodes = 0; MaxEdges = 1\\]")
crucible_neg_compile_test(neg_topology_discovery_snapshot_copy
    "a snapshot holds its tables in place, so a copy copies each byte: pass the snapshot by reference"
    "neg_topology_discovery_snapshot_copy\\.cpp:[0-9]+:[0-9]+: error:")
crucible_neg_compile_test(neg_topology_discovery_snapshot_returned
    "a snapshot holds its tables in place, so a move copies each byte: keep the snapshot where the mint puts it"
    "neg_topology_discovery_snapshot_returned\\.cpp:[0-9]+:[0-9]+: error:")

# ─── topology::Health ─────────────────────────────────────────────────
#
#   * neg_topology_health_mint_bg_ctx — only Init-row contexts mint the
#     bounded health substrate; Bg may update supplied facts but may not
#     create the policy carrier.
#   * neg_topology_health_direct_construct — the scorer's constructor is
#     private, so the mint is the only door.
#   * neg_topology_health_update_fg_ctx — hot foreground contexts cannot
#     mutate heartbeat/thermal/ECC/drop/wear state.
#   * neg_topology_health_raw_score — quarantine thresholds consume the
#     HealthScore strong type, not raw integers.
crucible_neg_compile_test(neg_topology_health_mint_bg_ctx
    "no matching function for call to .mint_topology_health<fixy::BgDrainCtx, 2>"
    "CtxFitsHealthMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg")
crucible_neg_compile_test(neg_topology_health_direct_construct
    "is private within this context"
    "CompositeHealthScorer<MaxPeers, Window, MaxEvents>::CompositeHealthScorer\\(crucible::topology::HealthPolicy\\)")
crucible_neg_compile_test(neg_topology_health_update_fg_ctx
    "no matching function for call to .crucible::topology::CompositeHealthScorer<2, 32, 8>::update_thermal"
    "CtxFitsHealthUpdate<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_topology_health_raw_score
    "could not convert .0. from .int. to .crucible::topology::HealthScore."
    "HealthScore")

# ─── topology::Telemetry ──────────────────────────────────────────────
#
#   * neg_topology_telemetry_mint_bg_ctx, _mint_hot_fg_ctx: the history
#     mint refuses a context whose row holds no Init.
#   * neg_topology_telemetry_record_fg_ctx, _record_init_ctx: a record
#     refuses a context whose row holds no Bg.
#   * neg_topology_telemetry_read_fg_ctx, _read_test_ctx: a read refuses a
#     context that owns neither Init nor Bg, because the history has no
#     lock.
#   * neg_topology_telemetry_window_overflow: a window that the uint16_t
#     indices cannot hold stops at a static assertion.
#   * neg_topology_telemetry_history_direct_construct,
#     _snapshot_direct_construct: each is reached only through its mint.
#   * neg_topology_telemetry_raw_netdev_text: the parser takes text under
#     the External tag, not a raw string.
#   * neg_topology_telemetry_snapshot_raw_netdev, _snapshot_raw_tcp: the
#     snapshot mint takes tagged samples, not raw ones.
crucible_neg_compile_test(neg_topology_telemetry_mint_bg_ctx
    "no matching function for call to .mint_nic_telemetry_history<4>\\(fixy::BgDrainCtx\\)."
    "required for the satisfaction of .CtxFitsNicTelemetryMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_topology_telemetry_mint_hot_fg_ctx
    "no matching function for call to .mint_nic_telemetry_history<4>\\(const fixy::HotFgCtx&\\)."
    "required for the satisfaction of .CtxFitsNicTelemetryMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_topology_telemetry_record_fg_ctx
    "no matching function for call to .crucible::topology::NicTelemetryHistory<2>::record\\(const fixy::HotFgCtx&, const crucible::topology::NicTelemetrySnapshot&\\)."
    "required for the satisfaction of .CtxFitsNicTelemetryRecord<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_topology_telemetry_record_init_ctx
    "no matching function for call to .crucible::topology::NicTelemetryHistory<2>::record\\(fixy::ColdInitCtx&, const crucible::topology::NicTelemetrySnapshot&\\)."
    "required for the satisfaction of .CtxFitsNicTelemetryRecord<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >\\]")
crucible_neg_compile_test(neg_topology_telemetry_read_fg_ctx
    "no matching function for call to .crucible::topology::NicTelemetryHistory<2>::current_snapshot\\(const fixy::HotFgCtx&\\)."
    "required for the satisfaction of .CtxFitsNicTelemetryRead<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_topology_telemetry_read_test_ctx
    "no matching function for call to .crucible::topology::NicTelemetryHistory<2>::current_snapshot\\(fixy::TestRunnerCtx&\\)."
    "required for the satisfaction of .CtxFitsNicTelemetryRead<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div> >\\]")
crucible_neg_compile_test(neg_topology_telemetry_window_overflow
    "static assertion failed: NicTelemetryHistory stores bounded history indices in uint16_t"
    "In instantiation of .class crucible::topology::NicTelemetryHistory<65536>.")
crucible_neg_compile_test(neg_topology_telemetry_history_direct_construct
    ".constexpr crucible::topology::NicTelemetryHistory<Window>::NicTelemetryHistory\\(\\) \\[with long unsigned int Window = 4\\]. is private within this context"
    "topology/Telemetry.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_topology_telemetry_snapshot_direct_construct
    "no matching function for call to .crucible::topology::NicTelemetrySnapshot::NicTelemetrySnapshot\\(\\)."
    "candidate 1: .constexpr crucible::topology::NicTelemetrySnapshot::NicTelemetrySnapshot\\(crucible::cog::Uuid, ")
crucible_neg_compile_test(neg_topology_telemetry_raw_netdev_text
    "could not convert .\\(const char\\*\\).rx_bytes: 1.012.. from .const char\\*."
    "to .crucible::topology::ExternalTelemetryText. \\{aka .fixy::Tagged<foundation::core::TextView, fixy::tags::source::External>.\\}")
crucible_neg_compile_test(neg_topology_telemetry_snapshot_raw_netdev
    "could not convert .crucible::topology::NetdevCounters\\{0, 0, 0, 0, 0, 0, 0, 0, 0, 0\\}. from .crucible::topology::NetdevCounters."
    "to .crucible::topology::DeclaredNetdevCounters. \\{aka .fixy::Tagged<crucible::topology::NetdevCounters, fixy::tags::source::KernelTelemetry>.\\}")
crucible_neg_compile_test(neg_topology_telemetry_snapshot_raw_tcp
    "could not convert .raw. from .const crucible::topology::CongestionSample."
    "to .crucible::topology::TcpInfoSnapshot. \\{aka .fixy::Tagged<crucible::topology::CongestionSample, fixy::tags::source::TcpInfo>.\\}")

# ─── topology::AsymmetricFailure ──────────────────────────────────────
#
#   * neg_asymmetric_failure_mint_bg_ctx — only Init-row contexts mint
#     the bounded detector.
#   * neg_asymmetric_failure_direct_construct — the detector's constructor
#     is private, so the mint is the only door.
#   * neg_asymmetric_failure_record_fg_ctx — hot foreground contexts
#     cannot mutate probe/witness state.
#   * neg_asymmetric_failure_zero_window — a detector must carry a
#     non-empty bounded probe window.
crucible_neg_compile_test(neg_asymmetric_failure_mint_bg_ctx
    "no matching function for call to .mint_asymmetric_failure_detector<fixy::BgDrainCtx, 2>"
    "CtxFitsAsymmetricFailureMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg")
crucible_neg_compile_test(neg_asymmetric_failure_direct_construct
    "is private within this context"
    "AsymmetricFailureDetector<MaxPeers, Window, MaxWitnesses>::AsymmetricFailureDetector\\(crucible::topology::AsymmetricFailurePolicy\\)")
crucible_neg_compile_test(neg_asymmetric_failure_record_fg_ctx
    "no matching function for call to .crucible::topology::AsymmetricFailureDetector<2, 8, 8>::record_outbound"
    "CtxFitsAsymmetricFailureRecord<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_asymmetric_failure_zero_window
    "static assertion failed: AsymmetricFailureDetector requires a non-empty probe window"
    "non-empty probe window")

# ─── topology::Pingmesh ───────────────────────────────────────────────
#
#   * neg_pingmesh_mint_bg_ctx — only an Init-row context mints the
#     all-pairs carrier.
#   * neg_pingmesh_direct_construct — the constructor is private, so the
#     mint is the only door.
#   * neg_pingmesh_enable_pair_bg_ctx — enabling a pair writes the mask
#     that recording reads, so it takes an Init-row context.
#   * neg_pingmesh_record_fg_ctx — the foreground context cannot change
#     the latency histograms.
#   * neg_pingmesh_raw_measurement — a raw probe outcome has no Pingmesh
#     source tag, so it cannot be recorded.
#   * neg_pingmesh_zero_peer_capacity — all-pairs storage needs at least
#     two peers.
crucible_neg_compile_test(neg_pingmesh_mint_bg_ctx
    "no matching function for call to .mint_pingmesh<fixy::BgDrainCtx, 2>\\(fixy::BgDrainCtx\\)"
    "CtxFitsPingmeshMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg")
crucible_neg_compile_test(neg_pingmesh_direct_construct
    "is private within this context"
    "Pingmesh<MaxPeers, Significant, MaxLatencyNs>::Pingmesh\\(crucible::topology::PingmeshConfig\\)")
crucible_neg_compile_test(neg_pingmesh_enable_pair_bg_ctx
    "no matching function for call to .crucible::topology::Pingmesh<2[^>]*>::enable_pair\\(fixy::BgDrainCtx, crucible::cog::Uuid, crucible::cog::Uuid\\)"
    "CtxFitsPingmeshMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg")
crucible_neg_compile_test(neg_pingmesh_record_fg_ctx
    "no matching function for call to .crucible::topology::Pingmesh<2[^>]*>::record_measurement\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::Fg"
    "CtxFitsPingmeshRecord<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_pingmesh_raw_measurement
    "no matching function for call to .crucible::topology::Pingmesh<2[^>]*>::record_measurement\\(fixy::BgDrainCtx, crucible::topology::PingmeshMeasurement&\\)"
    "cannot convert .raw. \\(type .crucible::topology::PingmeshMeasurement.\\) to type .const crucible::topology::DeclaredPingmeshMeasurement&.")
crucible_neg_compile_test(neg_pingmesh_zero_peer_capacity
    "static assertion failed: Pingmesh<MaxPeers> requires at least two peers"
    "In instantiation of .class crucible::topology::Pingmesh<1, 2, 60000000000>.")

# ─── topology::Ptp ────────────────────────────────────────────────────
#
#   * neg_ptp_mint_bg_ctx — only an Init-row context mints a PTP handle.
#   * neg_ptp_handle_direct_construct — the handle's constructor is
#     private, so the mint is the only door.
#   * neg_ptp_record_fg_ctx — the foreground context cannot record into a
#     handle.
#   * neg_ptp_raw_fd — a raw int does not convert to the reader of the
#     clock of a handle.
#   * neg_ptp_raw_timestamp — a raw nanosecond count is not a PTP
#     timestamp.
#   * neg_ptp_open_raw_device_index — a raw int does not name /dev/ptpN.
#   * neg_ptp_open_ctx_lacks_block — opening /dev/ptpN needs a context
#     that admits IO and Block.
#   * neg_ptp_enable_raw_socket — a raw socket fd cannot program
#     timestamping.
#   * neg_ptp_raw_daemon_report_status — a status comes only from an
#     admitted daemon report.
#   * neg_ptp_daemon_report_fg_ctx — the foreground context cannot admit a
#     daemon report.
#   * neg_ptp_foreign_tag — a status under the public source tag is no status
#     of a daemon report.
#   * neg_ptp_key_outside_mint — only the door of the derivations of a report
#     writes the key of the tag of a status.
crucible_neg_compile_test(neg_ptp_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::Ptp>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::topology::declared::Ptp>. requested")
crucible_neg_compile_test(neg_ptp_key_outside_mint
  ".constexpr crucible::topology::detail::PtpKey::PtpKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_ptp_mint_bg_ctx
    "no matching function for call to .mint_ptp_handle\\(fixy::BgDrainCtx&,"
    "required for the satisfaction of .CtxFitsPtpMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_ptp_handle_direct_construct
    "is private within this context"
    "crucible::topology::PtpHandle::PtpHandle\\(crucible::cog::CogIdentity, crucible::topology::PtpClockReader, const crucible::topology::PtpStatus&\\)")
crucible_neg_compile_test(neg_ptp_record_fg_ctx
    "no matching function for call to .crucible::topology::PtpHandle::record_timestamp\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >&"
    "required for the satisfaction of .CtxFitsPtpRecord<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_ptp_raw_fd
    "no matching function for call to .mint_ptp_handle\\(fixy::ColdInitCtx&, crucible::cog::CogIdentity&, int\\)"
    "cannot convert .3. \\(type .int.\\) to type .crucible::topology::PtpClockReader.")
crucible_neg_compile_test(neg_ptp_raw_timestamp
    "could not convert .42. from .unsigned int. to .crucible::topology::PtpTimestampNs."
    "fixy::Tagged<long unsigned int, fixy::tags::source::Ptp>")
crucible_neg_compile_test(neg_ptp_open_raw_device_index
    "no matching function for call to .open_ptp_clock\\(foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet> >&, const foundation::os::RootSetRef&, int\\)"
    "cannot convert .0. \\(type .int.\\) to type .crucible::topology::PtpDeviceIndex.")
crucible_neg_compile_test(neg_ptp_open_ctx_lacks_block
    "no matching function for call to .open_ptp_clock\\(fixy::BgDrainCtx&,"
    "required for the satisfaction of .CtxFitsPtpClockReaderMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_ptp_enable_raw_socket
    "no matching function for call to .enable_socket_timestamping\\(const IoBlockCtx&, int\\)"
    "cannot convert .3. \\(type .int.\\) to type .crucible::cntp::SocketFd.")
crucible_neg_compile_test(neg_ptp_raw_daemon_report_status
    "invalid initialization of reference of type .const crucible::topology::DeclaredPtpDaemonReport&. .aka .const fixy::Tagged<crucible::topology::PtpDaemonReport, fixy::tags::source::Ptp>&.. from expression of type .crucible::topology::PtpDaemonReport."
    "in passing argument 1 of .constexpr crucible::topology::DeclaredPtpStatus crucible::topology::ptp_status_from_daemon_report")
crucible_neg_compile_test(neg_ptp_daemon_report_fg_ctx
    "no matching function for call to .admit_ptp_daemon_report\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >&"
    "required for the satisfaction of .CtxFitsPtpRecord<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")

# Each perf program load, and the Senses aggregate over the seven of
# them, takes the startup load context as its first parameter.  A load
# that probes a tracepoint also takes a set of roots.  The options of the
# load come last, and only they have a default.  A background load context
# also claims Block, but no conversion makes it a startup load context.
# The two fixtures of each load pin these two refusals.
crucible_neg_compile_test(neg_perf_sense_hub_load_wrong_cap
    "invalid initialization of reference of type .const fixy::InitLoadCtx&.*from expression of type .const fixy::BgLoadCtx."
    "in passing argument 1 of .foundation::core::Option<crucible::perf::SenseHub> crucible::perf::load_sense_hub\\(const fixy::InitLoadCtx&, const foundation::os::RootSetRef&, const LoadOptions&\\).")
crucible_neg_compile_test(neg_perf_sense_hub_load_no_cap
    "too few arguments to function"
    ".foundation::core::Option<crucible::perf::SenseHub> crucible::perf::load_sense_hub\\(const fixy::InitLoadCtx&, const foundation::os::RootSetRef&, const LoadOptions&\\).")
# A read of the live counters of the hub takes the tag of Nondet.
crucible_neg_compile_test(neg_perf_sense_hub_read_without_nondet_tag
    "no matching function for call to .crucible::perf::SenseHub::read\\(\\) const."
    "candidate expects 1 argument, 0 provided")
# The difference of two snapshots reads each field, and only a counter has a growth.
crucible_neg_compile_test(neg_perf_growth_of_a_field_that_is_no_counter
    "non-constant condition for static assertion"
    "error: .__builtin_unreachable\\(\\). is not a constant expression"
    "the field SnapshotOfAThread::reader has the type .*GlobalThreadId, and the rule has no call with no throw that takes two values")
# Each handle of a hub on a thread ends at a named door.
crucible_neg_compile_test(neg_perf_starting_sense_hub_dropped
    "a linear sum can end with a payload that no consumer took"
    "started \\(foundation::core::Option<crucible::perf::StartingSenseHub>\\)")
crucible_neg_compile_test(neg_perf_ending_sense_hub_dropped
    "a linear sum can end with a payload that no consumer took"
    "ending \\(foundation::core::Option<crucible::perf::EndingSenseHub>\\)")

crucible_neg_compile_test(neg_perf_sched_switch_load_wrong_cap
    "invalid initialization of reference of type .const fixy::InitLoadCtx&.*from expression of type .const fixy::BgLoadCtx."
    "in passing argument 1 of .foundation::core::Option<crucible::perf::SchedSwitch> crucible::perf::load_sched_switch\\(const fixy::InitLoadCtx&, const foundation::os::RootSetRef&, const LoadOptions&\\).")
crucible_neg_compile_test(neg_perf_sched_switch_load_no_cap
    "too few arguments to function"
    ".foundation::core::Option<crucible::perf::SchedSwitch> crucible::perf::load_sched_switch\\(const fixy::InitLoadCtx&, const foundation::os::RootSetRef&, const LoadOptions&\\).")

crucible_neg_compile_test(neg_perf_pmu_sample_load_wrong_cap
    "invalid initialization of reference of type .const fixy::InitLoadCtx&.*from expression of type .const fixy::BgLoadCtx."
    "in passing argument 1 of .foundation::core::Option<crucible::perf::PmuSample> crucible::perf::load_pmu_sample\\(const fixy::InitLoadCtx&, const LoadOptions&\\).")
crucible_neg_compile_test(neg_perf_pmu_sample_load_no_cap
    "too few arguments to function"
    ".foundation::core::Option<crucible::perf::PmuSample> crucible::perf::load_pmu_sample\\(const fixy::InitLoadCtx&, const LoadOptions&\\).")

crucible_neg_compile_test(neg_perf_lock_contention_load_wrong_cap
    "invalid initialization of reference of type .const fixy::InitLoadCtx&.*from expression of type .const fixy::BgLoadCtx."
    "in passing argument 1 of .foundation::core::Option<crucible::perf::LockContention> crucible::perf::load_lock_contention\\(const fixy::InitLoadCtx&, const foundation::os::RootSetRef&, const LoadOptions&\\).")
crucible_neg_compile_test(neg_perf_lock_contention_load_no_cap
    "too few arguments to function"
    ".foundation::core::Option<crucible::perf::LockContention> crucible::perf::load_lock_contention\\(const fixy::InitLoadCtx&, const foundation::os::RootSetRef&, const LoadOptions&\\).")

crucible_neg_compile_test(neg_perf_syscall_latency_load_wrong_cap
    "invalid initialization of reference of type .const fixy::InitLoadCtx&.*from expression of type .const fixy::BgLoadCtx."
    "in passing argument 1 of .foundation::core::Option<crucible::perf::SyscallLatency> crucible::perf::load_syscall_latency\\(const fixy::InitLoadCtx&, const foundation::os::RootSetRef&, const LoadOptions&\\).")
crucible_neg_compile_test(neg_perf_syscall_latency_load_no_cap
    "too few arguments to function"
    ".foundation::core::Option<crucible::perf::SyscallLatency> crucible::perf::load_syscall_latency\\(const fixy::InitLoadCtx&, const foundation::os::RootSetRef&, const LoadOptions&\\).")

crucible_neg_compile_test(neg_perf_senses_load_wrong_cap
    "cannot convert .const fixy::BgLoadCtx. .aka .const foundation::effects::Ctx<foundation::effects::Bg,"
    "initializing argument 1 of .static crucible::perf::Senses crucible::perf::Senses::load_all\\(const fixy::InitLoadCtx&, const foundation::os::RootSetRef&, const crucible::perf::LoadOptions&\\).")
crucible_neg_compile_test(neg_perf_senses_load_no_cap
    "no matching function for call to .crucible::perf::Senses::load_all\\(\\)."
    "candidate expects 3 arguments, 0 provided")
crucible_neg_compile_test(neg_perf_sched_tp_btf_load_wrong_cap
    "invalid initialization of reference of type .const fixy::InitLoadCtx&.*from expression of type .const fixy::BgLoadCtx."
    "in passing argument 1 of .foundation::core::Option<crucible::perf::SchedTpBtf> crucible::perf::load_sched_tp_btf\\(const fixy::InitLoadCtx&, const LoadOptions&\\).")
crucible_neg_compile_test(neg_perf_sched_tp_btf_load_no_cap
    "too few arguments to function"
    ".foundation::core::Option<crucible::perf::SchedTpBtf> crucible::perf::load_sched_tp_btf\\(const fixy::InitLoadCtx&, const LoadOptions&\\).")
crucible_neg_compile_test(neg_perf_syscall_tp_btf_load_wrong_cap
    "invalid initialization of reference of type .const fixy::InitLoadCtx&.*from expression of type .const fixy::BgLoadCtx."
    "in passing argument 1 of .foundation::core::Option<crucible::perf::SyscallTpBtf> crucible::perf::load_syscall_tp_btf\\(const fixy::InitLoadCtx&, const LoadOptions&\\).")
crucible_neg_compile_test(neg_perf_syscall_tp_btf_load_no_cap
    "too few arguments to function"
    ".foundation::core::Option<crucible::perf::SyscallTpBtf> crucible::perf::load_syscall_tp_btf\\(const fixy::InitLoadCtx&, const LoadOptions&\\).")

# The constructor of warden::DeadlineWatchdog is private, and
# mint_deadline_watchdog is its one route.  One fixture builds a
# watchdog with the constructor, and one calls the mint with no context.
crucible_neg_compile_test(neg_warden_deadline_watchdog_constructor_private
    "is private within this context"
    ".crucible::warden::DeadlineWatchdog::DeadlineWatchdog\\(crucible::warden::PreemptionCounter, const crucible::warden::Policy&\\). is private")
crucible_neg_compile_test(neg_warden_deadline_watchdog_mint_no_ctx
    "no matching function for call to .mint_deadline_watchdog\\(std::nullptr_t, crucible::warden::Policy&\\)."
    "candidate expects 3 arguments, 2 provided")

# ─── Pattern stability classification ───────────────────────────────
#
# Each crucible_neg_compile_test below pairs a deliberately-broken
# .cpp with a regex matched against the build's diagnostic output.
# The regex falls into one of two stability classes:
#
#   FRAMEWORK-CONTROLLED — the matched text is a literal substring
#       of a `static_assert(..., "crucible::session::diagnostic [...]
#       message")` (or a `= delete("reason")`) in the framework's
#       own source.  Stable across GCC versions because we own the
#       string.  These tests survive toolchain bumps.
#
#   GCC-WRAPPER-TEXT — the matched text comes from the compiler's
#       own diagnostic phrasing ("is private within this context",
#       "no matching function for call to ...").  These tests are
#       at risk of breaking when GCC rephrases the diagnostic.  Each
#       such test is annotated with [GCC-text] in its comment header
#       and the rationale for not converting it.
#
# Most patterns below are FRAMEWORK-CONTROLLED.  The GCC-WRAPPER-TEXT
# patterns are neg_schema_register_with_sealed_view,
# neg_ckernel_register_with_sealed_view and neg_cipher_wrong_tag.  Each
# is an overload-set rejection in production code, and each has an
# annotated comment below.

# ElementBytes::value_ wraps Refined<bounded_above<16>, uint8_t>.  A
# construction of ElementBytes{17} in a constant expression reaches the
# precondition of the constructor, whose trap is not a constant expression.
# The bound holds at the storage type, and it does not depend on a source
# dtype enum that is well formed.
crucible_neg_compile_test(neg_element_bytes_above_max
  "foundation/contracts/Pre\\.h:[0-9]+:[0-9]+: error: .__builtin_trap\\(\\). is not a constant expression"
  "crucible/Types\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")

# IterationDetector::Period is the fixy Refined<in_range<K, MAX_PERIOD>,
# uint32_t>, and mint_refined<kPeriodBound> is its one door.  A length out
# of the range fails the precondition of the door in a constant evaluation.
# Two fixtures, one for each end of the range:
#   * _above_max: MAX_PERIOD + 1, a square that the largest ring of the
#     history cannot hold.
#   * _below_k: K - 1, a period shorter than the window.
# Each pins the door, the predicate and the refused value.
crucible_neg_compile_test(neg_iter_det_period_above_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<InRange<5, 262141>\\(\\), unsigned int>\\(\\(\\(\\(unsigned int\\)crucible::IterationDetector::MAX_PERIOD\\) \\+ 1\\)\\)")
crucible_neg_compile_test(neg_iter_det_period_below_k
  "__builtin_trap.*is not a constant expression"
  "mint_refined<InRange<5, 262141>\\(\\), unsigned int>\\(\\(\\(\\(unsigned int\\)crucible::IterationDetector::K\\) - 1\\)\\)")

# CallSiteTable::Lineno is fixy::NonNegative<int32_t>, and the checked
# mint is its only door.  The two fixtures give the mint -1, the largest
# refused value, and the smallest int32_t.  The second regex names the
# mint, its predicate and the refused value.
crucible_neg_compile_test(neg_call_site_lineno_negative
  "__builtin_trap.*is not a constant expression"
  "mint_refined<IsNonNegative\\(\\), int>\\(-1\\)")
crucible_neg_compile_test(neg_call_site_lineno_int_min
  "__builtin_trap.*is not a constant expression"
  "mint_refined<IsNonNegative\\(\\), int>\\(\\(\\(int\\)foundation::core::min_of<int>\\)\\)")

# CallSiteTable::Entry stores its filename and funcname as InternedName,
# a fixy::Tagged<fixy::GrowText, source::Interned>.  The table keeps one copy
# for each hash and runs no sanitizer, so a stored name claims neither the
# tag of its caller nor Sanitized.  Three fixtures:
#   * _filename_raw_string: an Entry cannot hold a raw text, since the
#     constructor of Tagged is private and mint_tagged is its door.
#   * _filename_external_passback: a stored name does not convert to an
#     External name.
#   * _interned_name_to_sanitized: no retag edge leaves Interned, so a
#     stored name, which can hold External bytes, never becomes Sanitized.
crucible_neg_compile_test(neg_call_site_filename_raw_string
  "could not convert .* from .foundation::core::HeapText. .*to .crucible::CallSiteTable::InternedName. \\{aka .fixy::Tagged<foundation::core::HeapTextOf<foundation::core::Alloc>, fixy::tags::source::Interned>.\\}"
  "fixy/Tagged.h:[0-9]+:[0-9]+: note: explicit conversion function was not considered")
crucible_neg_compile_test(neg_call_site_filename_external_passback
  "invalid initialization of reference of type .const ExternalName&. .*from expression of type .const crucible::CallSiteTable::InternedName."
  "in passing argument 1 of .void wants_external_only\\(const ExternalName&\\).")
crucible_neg_compile_test(neg_call_site_interned_name_to_sanitized
  "no matching function for call to .fixy::Tagged<foundation::core::HeapTextOf<foundation::core::Alloc>, fixy::tags::source::Interned>::retag<fixy::tags::source::Sanitized>\\(\\)."
  "required for the satisfaction of .RetagAllowed<From, To>. \\[with From = fixy::tags::source::Interned; To = fixy::tags::source::Sanitized\\]")

# IterationDetector::SignatureLen is the fixy BoundedMonotonic<uint32_t,
# K = 5>.  Its constructor, reached only through mint_bounded_monotonic,
# checks that the initial value is at most K, and a value above K fails
# that precondition in a constant evaluation.  Two fixtures:
#   * _above_k     — boundary edge (6 = K+1), catches off-by-one drift
#     in the bound.
#   * _uint32_max  — wide miss (UINT32_MAX), catches a regression that
#     replaces BoundedMonotonic with plain Monotonic and loses the bound.
# Each pins the door, the refused value and the precondition of the
# constructor.
crucible_neg_compile_test(neg_iter_det_signature_len_above_k
  "__builtin_trap.*is not a constant expression"
  "fixy::mint_bounded_monotonic<unsigned int, 5>\\(6\\)"
  "BoundedMonotonic<unsigned int, 5>::within_bound_")
crucible_neg_compile_test(neg_iter_det_signature_len_uint32_max
  "__builtin_trap.*is not a constant expression"
  "fixy::mint_bounded_monotonic<unsigned int, 5>\\(4294967295\\)"
  "BoundedMonotonic<unsigned int, 5>::within_bound_")

# IterationDetector::OpsSinceBoundary is the fixy Monotonic<uint32_t>.
# advance(smaller) and bump() at numeric_limits::max() fail the two
# mutation preconditions (monotonicity and overflow) in a constant
# evaluation.  Two fixtures:
#   * _regression — boundary edge (advance(5) from 10), catches a
#     monotonicity predicate that weakens.
#   * _overflow   — wide miss (bump() at UINT32_MAX), catches a bump()
#     that loses its != max() check and wraps to 0.
# Each pins the mutation that failed and the value it was given.
crucible_neg_compile_test(neg_iter_det_ops_since_boundary_regression
  "__builtin_trap.*is not a constant expression"
  "Monotonic<unsigned int(, foundation::core::Ascending)?>::advance\\(5\\)")
crucible_neg_compile_test(neg_iter_det_ops_since_boundary_overflow
  "__builtin_trap.*is not a constant expression"
  "Monotonic<unsigned int(, foundation::core::Ascending)?>::bump\\(\\)")

# The iter_det_state::{Building, Steady} tags and their view_ok overloads
# give the detector's phase a type, so a caller can carry a witness of it.
# Two fixtures, distinct mismatch classes:
#   * _view_steady_on_building — the empty answer of ::fixy::mint_view
#     on a Building detector at constant evaluation.
#     Catches a Steady overload that admits a signature shorter than K,
#     or a caller that mints the view before the detector left Building.
#   * _view_in_field — the structural audit no_scoped_view_field_check
#     on a class that holds a ScopedView<IterationDetector, Steady> as a
#     member.  Catches a container shape the recursive unwrap misses, or
#     a refactor that adds a cached view field.
crucible_neg_compile_test(neg_iter_det_view_steady_on_building
  "call to non-.constexpr. function .void foundation::core::fatal\\("
  "expansion of .fixy::mint_view<crucible::iter_det_state::Steady, crucible::IterationDetector>\\(detector\\).*expect\\(")
crucible_neg_compile_test(neg_iter_det_view_in_field
  "static assertion failed: Type contains a fixy::ScopedView<> in some field"
  "contains_scoped_view<OffendingContainer>\\(\\)")

# RegionNode::VariantCounter is the fixy Monotonic<uint32_t>: the active
# variant moves from 0 to some non-zero id and only forward after that.
# Two fixtures, the same shape as the detector's counter above:
#   * _regression — boundary edge (current = 10, advance(5)).  Catches a
#     monotonicity predicate that weakens and admits a downgrade.
#   * _overflow   — wide miss (bump() at UINT32_MAX).  Catches a bump()
#     that loses its != max() check and wraps to 0, which would claim
#     that no variant is selected.
# Each pins the mutation that failed and the value it was given.
crucible_neg_compile_test(neg_merkle_dag_variant_id_regression
  "__builtin_trap.*is not a constant expression"
  "Monotonic<unsigned int(, foundation::core::Ascending)?>::advance\\(5\\)")
crucible_neg_compile_test(neg_merkle_dag_variant_id_overflow
  "__builtin_trap.*is not a constant expression"
  "Monotonic<unsigned int(, foundation::core::Ascending)?>::bump\\(\\)")

# A consumer that keeps the global CKernelTable takes the Ref with the brand of
# static storage.  A raw pointer and the Ref of a local table do not convert to it.
crucible_neg_compile_test(neg_ckernel_singleton_raw_pointer
  "could not convert .& crucible::global_ckernel_table. from .crucible::CKernelTable\\*. to .ProcessTable."
  ".aka .foundation::core::Ref<crucible::CKernelTable, foundation::core::StaticStorageBrand>..")
crucible_neg_compile_test(neg_ckernel_singleton_local_table
  "could not convert .local. from .Ref<\\[\\.\\.\\.\\],foundation::core::<lambda\\(\\)>>."
  "to .Ref<\\[\\.\\.\\.\\],foundation::core::StaticStorageBrand>.")
# The readers keep the address of the published table, so
# publish_static_ckernel_table takes the reflection of a table that lives as long as
# the process.  A temporary table has no reflection, and a local table ends.
crucible_neg_compile_test(neg_publish_static_ckernel_table_temporary
  "no matching function for call to .publish_static_ckernel_table<crucible::StaticCKernelTable"
  "from .crucible::StaticCKernelTable. to .std::meta::info.")
crucible_neg_compile_test(neg_publish_static_ckernel_table_local
  "ref_of_static: an object of a function is not in place for the whole process"
  ".const crucible::StaticCKernelTable local. declared here")

# SchemaTable::lookup() returns an Option of
# LookupName = Tagged<CText, source::Interned>.
#   * neg_schema_table_lookup_raw_const_char: the typed text does not
#     convert to a raw const char*.  Only foreign_c_str in an ABI region
#     gives its address.
#   * neg_schema_table_lookup_cross_tag: interned table output does not pass
#     as source::External.
crucible_neg_compile_test(neg_schema_table_lookup_raw_const_char
  "cannot convert .foundation::core::Option<fixy::Tagged<foundation::core::CText, fixy::tags::source::Interned> >. to .const char\\*. in initialization"
  "neg_schema_table_lookup_raw_const_char.cpp:19")
crucible_neg_compile_test(neg_schema_table_lookup_cross_tag
  "conversion from .Option<Tagged<\\[\\.\\.\\.\\],fixy::tags::source::Interned>>. to non-scalar type .Option<Tagged<\\[\\.\\.\\.\\],fixy::tags::source::External>>. requested"
  "neg_schema_table_lookup_cross_tag.cpp:23")

# The schema table admits a name only when its type satisfies
# SchemaNameSource: a Sanitized name (sanitize_schema_name checked it) or an
# internal name (it crossed no boundary).  The writer door register_name has
# one overload for each of the two types.
#   * neg_schema_register_external_name: a trace-file name that the loader
#     did not check is refused at register_name, which has no overload for it.
#   * neg_schema_register_abi_boundary_name: a C ABI name that the entry did
#     not check is refused at register_schema_name.
#   * neg_schema_register_retagged_name: product code that retags a FromUser
#     name to Sanitized, with no check, is refused at register_schema_name.
#     An External name takes no retag at all (neg_tagged_external_*).
#   * neg_schema_sanitized_name_from_test: a test outside the friends of the
#     Sanitized name cannot build one from a retag.
crucible_neg_compile_test(neg_schema_register_external_name
  "neg_schema_register_external_name.cpp:29:31: error: no matching function for call to .crucible::SchemaTableOf<512, [0-9]+>::register_name"
  "no known conversion for argument 3 from .const fixy::Tagged<foundation::core::TextView, fixy::tags::source::External>. to .const crucible::SanitizedSchemaName&.")
crucible_neg_compile_test(neg_schema_register_abi_boundary_name
  "neg_schema_register_abi_boundary_name.cpp:23:42: error: no matching function for call to .register_schema_name"
  "required for the satisfaction of .SchemaNameSource<NameType>. \\[with NameType = fixy::Tagged<foundation::core::TextView, fixy::tags::source::ABIBoundary>\\]")
crucible_neg_compile_test(neg_schema_register_retagged_name
  "neg_schema_register_retagged_name.cpp:25:32: error: no matching function for call to .register_schema_name"
  "required for the satisfaction of .SchemaNameSource<NameType>. \\[with NameType = fixy::Tagged<foundation::core::TextView, fixy::tags::source::Sanitized>\\]")
crucible_neg_compile_test(neg_schema_sanitized_name_from_test
  "is private within this context"
  "neg_schema_sanitized_name_from_test.cpp:21:54: error: .constexpr crucible::SanitizedSchemaName::SanitizedSchemaName\\(crucible::SchemaHash, Checked\\)")
# The test door of a Sanitized name takes a context that owns Test.  A call
# with no context and a call with a foreground context do not compile.
crucible_neg_compile_test(neg_schema_planted_name_without_context
  "no matching function for call to .mint_planted_schema_name\\(crucible::SchemaHash, foundation::core::TextView\\)."
  "candidate expects 3 arguments, 2 provided")
crucible_neg_compile_test(neg_schema_planted_name_context_not_test
  "no matching function for call to .mint_planted_schema_name\\("
  "required for the satisfaction of .CtxPlantsSchemaName<Ctx>.")

# The ring storage of TransactionLog<N> is fixy::CyclicBuffer<Transaction,
# N>, and two gates hold the positive power-of-two capacity:
#   * _non_power_of_two (N = 7): the class-body static_assert and the
#     requires-clause of CyclicBuffer both refuse it.  A masked cursor over
#     a non-power-of-two ring aliases two logical positions onto one slot.
#   * _zero_capacity (N = 0): the power-of-two static_assert admits it,
#     because `0 & (0u - 1u)` is 0.  The minimum-size static_assert and
#     `requires (N > 0 ...)` of CyclicBuffer refuse it, and the fixture
#     pins the two refusals.
# The bound of the fill counter lives inside CyclicBuffer.
# A claim in a full ring keeps the slots of the active transaction and the
# rollback target.  The class body also refuses a ring of less than 4
# slots.  The power-of-two gate admits N = 1 and N = 2, and only the
# minimum-size static_assert refuses them.
crucible_neg_compile_test(neg_transaction_log_non_power_of_two
  "Transaction.h:[0-9]+:[0-9]+: error: static assertion failed: N must be a power of 2"
  "the expression .\\(N & N - 1\\) == 0 \\[with N = 7\\]. evaluated to .false.")
crucible_neg_compile_test(neg_transaction_log_zero_capacity
  "Transaction.h:[0-9]+:[0-9]+: error: template constraint failure for .template<class T, long unsigned int N, class HolderBrand>  requires \\(IsBrand<HolderBrand>\\) && \\(N > 0"
  "the expression .N > 0 \\[with N = 0\\]. evaluated to .false."
  "Transaction.h:[0-9]+:[0-9]+: error: static assertion failed: N must be at least 4"
  "Transaction.h:[0-9]+:[0-9]+: error: template constraint failure for .template<class T, long unsigned int N>  requires \\(OwnedElement<T>\\) && \\(IndexCount<N>\\)"
  "Transaction.h:[0-9]+:[0-9]+: error: template constraint failure for .template<long unsigned int Count>  requires  IndexCount<Count> class foundation::core::Index.")
crucible_neg_compile_test(neg_transaction_log_capacity_one
  "Transaction.h:[0-9]+:[0-9]+: error: static assertion failed: N must be at least 4: a claim keeps the slots of the active transaction and the rollback target"
  "the comparison reduces to .\\(1 >= 4\\).")
crucible_neg_compile_test(neg_transaction_log_capacity_two
  "Transaction.h:[0-9]+:[0-9]+: error: static assertion failed: N must be at least 4: a claim keeps the slots of the active transaction and the rollback target"
  "the comparison reduces to .\\(2 >= 4\\).")

# TransactionLog::commit takes the key of the region in the store that owns
# it.  A raw RegionNode* and a key of a store of a different domain both fail
# at the commit boundary.
crucible_neg_compile_test(neg_transaction_region_raw_pointer
  "neg_transaction_region_raw_pointer.cpp:[0-9]+:[0-9]+: error: cannot convert .crucible::RegionNode\\*. to .foundation::core::Id<FixtureRegions, long unsigned int>."
  "initializing argument 3 of .foundation::core::Result<crucible::CommittedTx<N, HolderBrand>, crucible::TxRefusal> crucible::TransactionLog<N, Owner, RegionKey, HolderBrand>::commit")
crucible_neg_compile_test(neg_transaction_region_key_of_other_store
  "neg_transaction_region_key_of_other_store.cpp:[0-9]+:[0-9]+: error: cannot convert .SlotKey<OtherRegions,"
  "initializing argument 3 of .foundation::core::Result<crucible::CommittedTx<N, HolderBrand>, crucible::TxRefusal> crucible::TransactionLog<N, Owner, RegionKey, HolderBrand>::commit")
# begin_tx takes the step of a transaction as a StepId, so a raw integer of
# another kind cannot stand for the step.
crucible_neg_compile_test(neg_transaction_begin_raw_step
  "error: cannot convert .const uint64_t. .aka .const long unsigned int.. to .fixy::session::StepId."
  "initializing argument 2 of .crucible::TransactionLog<N, Owner, RegionKey, HolderBrand>::Draft crucible::TransactionLog<N, Owner, RegionKey, HolderBrand>::begin_tx\\(const Owner&, fixy::session::StepId\\)")
# A draft does not move, so a move out of a reference gives no second draft
# of one claim.
crucible_neg_compile_test(neg_transaction_draft_moves_out_of_a_reference
  "use of deleted function .crucible::TxDraft<N, Brand>::TxDraft\\(crucible::TxDraft<N, Brand>&&\\)"
  "a draft is the one writer of its transaction: it stays where begin_tx built it, and commit or abandon takes it by reference")
# A CommittedTx of a held log holds the brand of its log, so a CommittedTx
# of a second log reaches no door of the first.
crucible_neg_compile_test(neg_transaction_committed_of_another_log
  "error: cannot convert .CommittedTx<\\[\\.\\.\\.\\],foundation::core::<lambda\\(\\)>>. to .CommittedTx<\\[\\.\\.\\.\\],foundation::core::<lambda\\(\\)>>."
  "initializing argument 2 of .foundation::core::Result<foundation::core::Option<crucible::CommittedTx<N, HolderBrand> >, crucible::TxRefusal> crucible::TransactionLog<N, Owner, RegionKey, HolderBrand>::activate\\(const Owner&, Committed\\)")
# A held log holds its own key, and its read doors refuse a body that reaches
# the log, so no code of the body claims the slot that it reads.
crucible_neg_compile_test(neg_transaction_held_read_reaches_its_log
  "use of deleted function .void crucible::TransactionLog<N, Owner, RegionKey, HolderBrand>::with_draft\\(const Owner&, const Draft&, Body&&\\) const"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")

# Transaction::step_id is fixy::Monotonic<uint64_t>.
#   * neg_transaction_step_id_assign_from_raw: Monotonic has no assignment
#     from uint64_t, so a raw write does not compile.
#   * neg_transaction_step_id_advance_retrograde: an advance to a smaller
#     value breaks the precondition of advance in a constant evaluation.
crucible_neg_compile_test(neg_transaction_step_id_assign_from_raw
  "neg_transaction_step_id_assign_from_raw.cpp:19:29: error: no match for .operator=."
  "\\(operand types are .fixy::Monotonic<long unsigned int(, foundation::core::Ascending)?>. and .uint64_t.")
crucible_neg_compile_test(neg_transaction_step_id_advance_retrograde
  "in .constexpr. expansion of .tx.crucible::Transaction::step_id.fixy::Monotonic<long unsigned int(, foundation::core::Ascending)?>::advance\\(50\\)."
  "error: .__builtin_trap\\(\\). is not a constant expression")

# The transaction log has one owner.  Each member takes the owner proof,
# a call with no proof does not compile, and a proof that could travel to
# a second thread is refused as an owner.  The publish-stage proof is
# built by the background thread alone, and neither bit_cast nor the
# checked lifetime start can make one from bytes.
crucible_neg_compile_test(neg_transaction_log_rollback_without_owner
  "neg_transaction_log_rollback_without_owner.cpp:[0-9]+:[0-9]+: error: no matching function for call to .crucible::TransactionLog<16, Owner, foundation::core::Id<FixtureRegions, long unsigned int> >::rollback\\(\\)."
  "candidate expects 1 argument, 0 provided")
crucible_neg_compile_test(neg_transaction_log_copyable_owner
  "neg_transaction_log_copyable_owner.cpp:[0-9]+:[0-9]+: error: template constraint failure for .template<unsigned int N, class Owner, class RegionKey, class HolderBrand>  requires \\(OwnerProof<Owner>\\) && \\(TxRegionKey<RegionKey>\\) && \\(IsBrand<HolderBrand>\\) class crucible::TransactionLog."
  "the expression .!\\(is_copy_constructible_v<P>\\) \\[with P = CopyableOwner\\]. evaluated to .false.")
crucible_neg_compile_test(neg_publish_stage_built_outside
  "is private within this context"
  ".crucible::BackgroundThread::StageProof<Tag>::StageProof\\(\\) \\[with Tag = crucible::BackgroundThread::PublishTag\\]. is private within this context")
# A stage waits for the room of the rows in flight only when its tag names that room.
crucible_neg_compile_test(neg_rows_wait_of_another_stage
  "no matching function for call to .crucible::RowsInFlight<neg_rows_wait_of_another_stage_types::Taker, neg_rows_wait_of_another_stage_types::Giver, crucible::RegionRowLimit>::wait_for_room\\("
  "required for the satisfaction of .CtxWaitsOn<Ctx, Limit>.")
# The consumer side of the trace ring opens only with the proof of the drain
# stage, and the consumer side of the metadata log only with the proof of the
# publish stage.  No code outside the background thread builds the proof of
# the drain stage, and the proof of one stage opens no side of the other.
crucible_neg_compile_test(neg_drain_stage_built_outside
  "is private within this context"
  ".crucible::BackgroundThread::StageProof<Tag>::StageProof\\(\\) \\[with Tag = crucible::BackgroundThread::DrainTag\\]. is private within this context")
crucible_neg_compile_test(neg_ring_side_with_the_publish_proof
  "cannot convert .stage. \\(type .const crucible::BackgroundThread::PublishStage. \\{aka .const crucible::BackgroundThread::StageProof<crucible::BackgroundThread::PublishTag>.\\}\\)"
  "to type .const crucible::BackgroundThread::StageProof<crucible::BackgroundThread::DrainTag>&.")
crucible_neg_compile_test(neg_log_side_with_the_drain_proof
  "cannot convert .stage. \\(type .const crucible::BackgroundThread::DrainStage. \\{aka .const crucible::BackgroundThread::StageProof<crucible::BackgroundThread::DrainTag>.\\}\\)"
  "to type .const crucible::BackgroundThread::StageProof<crucible::BackgroundThread::PublishTag>&.")
# The state of the detect stage and of the build stage opens only with the
# proof of its own stage: a write with no proof, or with the proof of a
# different stage, does not compile.
crucible_neg_compile_test(neg_detect_state_written_with_no_proof
  "is private within this context"
  "neg_detect_state_written_with_no_proof\\.cpp:21:[0-9]+: error:")
crucible_neg_compile_test(neg_build_state_with_the_detect_proof
  "cannot convert .const crucible::BackgroundThread::DetectStage. \\{aka .const crucible::BackgroundThread::StageProof<crucible::BackgroundThread::DetectTag>.\\}"
  "to .const crucible::BackgroundThread::StageProof<crucible::BackgroundThread::BuildTag>&.")
# The ops of a built region point into the runs of its parcel, so no code
# outside the background thread assigns the parcel, which would free the runs
# that the ops name.
crucible_neg_compile_test(neg_built_region_buffer_assignment
  "crucible::BuiltRegion::parcel_. is private within this context"
  "neg_built_region_buffer_assignment\\.cpp:14:[0-9]+: error:")
# The publish stage releases the records of a region that waits for it, so no
# message to that stage names a place of the metadata log.
crucible_neg_compile_test(neg_published_message_with_a_view_of_the_log
  "static assertion failed"
  "neg_published_message_with_a_view_of_the_log\\.cpp:20:[0-9]+: error:")
# The publish takes a planned region with no test of its packing, so only the
# last step of a packing makes one, and the figures stay beside their own slots.
crucible_neg_compile_test(neg_planned_region_from_the_parts_of_a_build
  "crucible::PlannedRegion::PlannedRegion\\(crucible::BuiltRegion::Parts&&, .*\\). is private within this context"
  "neg_planned_region_from_the_parts_of_a_build\\.cpp:14:[0-9]+: error:")
crucible_neg_compile_test(neg_planned_region_with_the_figures_of_another
  "crucible::PlannedRegion::PlannedRegion\\(crucible::BuiltRegion::Parts&&, .*\\). is private within this context"
  "neg_planned_region_with_the_figures_of_another\\.cpp:19:[0-9]+: error:")
crucible_neg_compile_test(neg_publish_job_captures_this
  "static assertion failed: run_on_publish_stage: the body captures .this. \\(field __this, type \\{anonymous\\}::Owner\\*\\)"
  "Capture the parts that the body uses, not the whole object")
# A job of the publish stage and a body of the trace build store no borrow
# outside the call, as a body of a frame door does: a capture by reference of
# an Option of a View is refused.
crucible_neg_compile_test(neg_publish_job_keeps_a_view
  "static assertion failed: run_on_publish_stage: .*a body of a frame door stores no borrow outside the frame"
  "StoresNoBorrowOutside of foundation/core/CaptureStore.h")
crucible_neg_compile_test(neg_trace_build_body_keeps_a_view
  "static assertion failed: with_trace_build_state: .*a body of a frame door stores no borrow outside the frame"
  "StoresNoBorrowOutside of foundation/core/CaptureStore.h")
# A build of a trace outside the pipeline writes the state of the trace build
# of the build stage, so only a Stopped handle lends that state in a frame.  No
# reference to the state leaves the frame, and no body of the frame reaches a
# BackgroundThread.
crucible_neg_compile_test(neg_background_thread_trace_build_through_a_shared_reference
  "const struct crucible::BackgroundThread. has no member named .with_trace_build_state."
  "neg_background_thread_trace_build_through_a_shared_reference\\.cpp:14:[0-9]+: error:")
crucible_neg_compile_test(neg_trace_build_state_leaves_as_the_value
  "static assertion failed: with_trace_build_state: the value of the body reaches the state of the trace build"
  "Give the region or a plain value")
crucible_neg_compile_test(neg_trace_build_state_leaves_through_a_capture
  "static assertion failed: with_trace_build_state: a capture of the body reaches the state of the trace build"
  "Capture the parts that the body uses")
crucible_neg_compile_test(neg_trace_build_frame_starts_the_pipeline
  "static assertion failed: with_trace_build_state: a capture of the body reaches the state of the trace build"
  "Capture the parts that the body uses")
# The bytes of the build scratch belong to a run of the pipeline, so only a
# Stopped handle reads them.  A job writes the region store with no pipeline
# too, so a read of the store takes the publish-stage proof.
crucible_neg_compile_test(neg_background_thread_build_scratch_of_a_running_pipeline
  "const class crucible::BackgroundThread::Running<.anonymous.::Scope>. has no member named .build_scratch_retained_bytes."
  "neg_background_thread_build_scratch_of_a_running_pipeline\\.cpp:15:[0-9]+: error:")
crucible_neg_compile_test(neg_background_thread_region_bytes_with_a_stopped_handle
  "cannot convert .const crucible::BackgroundThread::Stopped<.anonymous.::Scope>. to .const crucible::BackgroundThread::PublishStage&."
  "initializing argument 1 of")
# The proof of the one writer of a counter of a stage comes only from the
# token of that stage, so code with no token makes no proof, and the proof of
# one stage writes no counter of another stage.
crucible_neg_compile_test(neg_background_thread_stage_proof_without_a_token
  "foundation::SoleWriterProof<Owner, Role>::SoleWriterProof\\(\\) .with Owner = crucible::BackgroundThread::StageProof<crucible::BackgroundThread::PublishTag>.* is private within this context"
  "neg_background_thread_stage_proof_without_a_token\\.cpp:[0-9]+:[0-9]+: error:")
crucible_neg_compile_test(neg_background_thread_stage_proof_of_another_stage
  "no matching function for call to .*advance_sole_writer_by_proof_from\\(foundation::SoleWriterProof<crucible::BackgroundThread::StageProof<crucible::BackgroundThread::PublishTag>, .anonymous.::Role>, uint64_t, uint64_t\\)"
  "neg_background_thread_stage_proof_of_another_stage\\.cpp:[0-9]+:[0-9]+: error:")
# A BackgroundThread stands in a frame or in a holder, so its constructor takes
# their key.  The handle of the frame does not leave it: the door refuses it as
# the result, and no object of static storage holds it.  The door owns its body.
crucible_neg_compile_test(neg_background_thread_without_a_frame
  "no matching function for call to .crucible::BackgroundThread::BackgroundThread\\("
  "candidate expects 7 arguments, 6 provided")
crucible_neg_compile_test(neg_background_thread_key_built_outside_the_door
  "crucible::BackgroundThreadKey::BackgroundThreadKey\\(\\). is private within this context"
  "neg_background_thread_key_built_outside_the_door\\.cpp:10:[0-9]+: error:")
crucible_neg_compile_test(neg_background_thread_handle_as_the_result
  "no matching function for call to .with_background_thread\\("
  "required for the satisfaction of .FrameResult<foundation::linear::once_result_t<Body, Handles \\.\\.\\.>, Scope>.")
crucible_neg_compile_test(neg_background_thread_handle_in_static_storage
  "an object of static or thread storage duration holds a value of a scope brand, so the value outlives the call of its mint: .anonymous namespace.::kept_handle: kept"
  "neg_background_thread_handle_in_static_storage\\.cpp:19:[0-9]+: error:"
  "holds a borrow that names no object of static storage"
  "holds a value of a class that states .thread_bound.")
# The end of a started background thread joins the pipeline, which uses its owner
# until then.  So no member of the owner stands after it.
crucible_neg_compile_test(neg_end_order_background_thread_before_a_member
  "static assertion failed: end order: the end of a member runs code and can use a later member of the class"
  "static assertion failed: .anonymous.::Owner::thread"
  "static assertion failed: .anonymous.::Owner::observed"
  "neg_end_order_background_thread_before_a_member\\.cpp:[0-9]+:[0-9]+: error: static assertion failed")
crucible_neg_compile_test(neg_background_thread_frame_named_body
  "use of deleted function .void crucible::with_background_thread\\("
  "with_background_thread owns its body and calls it one time")
# A start takes the Stopped handle and gives a Running handle, which has no
# start.
crucible_neg_compile_test(neg_background_thread_start_of_a_running_pipeline
  "class crucible::BackgroundThread::Running<.anonymous.::Scope>.. has no member named .start."
  "neg_background_thread_start_of_a_running_pipeline\\.cpp:21:[0-9]+: error:")
# A handle stays on its thread, and no body, job or continuation of it captures
# it.  The holder of the Vigil is not Shareable.  A rearm of the stop signal is
# a door of the Stopped handle alone.
crucible_neg_compile_test(neg_background_thread_two_bodies_set_numerics
  "static assertion failed: run_joined: the body captures .stopped. \\(field __stopped, type crucible::BackgroundThread::Stopped<.anonymous.::Scope>&\\)"
  "a write through this reference that is not const races")
crucible_neg_compile_test(neg_background_thread_handle_read_in_a_second_body
  "static assertion failed: run_joined: the body captures .stopped. \\(field __stopped, type const crucible::BackgroundThread::Stopped<.anonymous.::Scope>&\\)"
  "Two threads read it at the same time, and its type is not Shareable")
crucible_neg_compile_test(neg_background_thread_handle_moved_into_a_body
  "static assertion failed: run_joined: the body captures .held. \\(field __held, type crucible::BackgroundThread::Stopped<.anonymous.::Scope>\\)"
  "The value moves to another thread, and its type is not Sendable")
crucible_neg_compile_test(neg_background_thread_handle_through_a_call_ref
  "use of deleted function .foundation::core::CallRef<"
  "a CallRef erases the type of its callable, so the rule brand-escape cannot read a scope brand behind it")
crucible_neg_compile_test(neg_background_thread_handle_beside_its_run
  "static assertion failed: run_in_row_beside: a capture of the continuation reaches a BackgroundThread"
  "The continuation gets the thread that it shares with the run")
crucible_neg_compile_test(neg_background_thread_job_in_a_job
  "static assertion failed: run_on_publish_stage: the body captures .running. \\(field __running, type crucible::BackgroundThread::Running<.anonymous.::Scope>&\\)"
  "its type is not Sendable")
crucible_neg_compile_test(neg_background_thread_rearm_through_a_shared_reference
  "const struct crucible::BackgroundThread. has no member named .rearm_stop."
  "neg_background_thread_rearm_through_a_shared_reference\\.cpp:13:[0-9]+: error:")
crucible_neg_compile_test(neg_started_background_thread_in_a_second_body
  "static assertion failed: run_joined: the body captures .started. \\(field __started, type crucible::StartedBackgroundThread&\\)"
  "a write through this reference that is not const races")
crucible_neg_compile_test(neg_started_background_thread_read_in_a_second_body
  "static assertion failed: run_joined: the body captures .started. \\(field __started, type const crucible::StartedBackgroundThread&\\)"
  "Two threads read it at the same time, and its type is not Shareable")
crucible_neg_compile_test(neg_started_background_thread_outside_the_vigil
  "crucible::StartedBackgroundThread::StartedBackgroundThread\\(.* is private within this context"
  "neg_started_background_thread_outside_the_vigil\\.cpp:25:[0-9]+: error:")
# A link of a region leaves a job of the publish stage only through keep_region,
# which keeps the region in the store.  A read in the job takes with_region,
# whose body gives no link out.
crucible_neg_compile_test(neg_background_thread_job_gives_a_region_link
  "has no member named .region_of."
  "neg_background_thread_job_gives_a_region_link\\.cpp:21:[0-9]+: error:")
crucible_neg_compile_test(neg_background_thread_region_body_gives_its_region
  "use of deleted function"
  "a body of with_region reads the region in the call")
# A caller of the table of leases or of a replay context reads a region only in
# the body that lends it, so no link of the region outlives its lease.
crucible_neg_compile_test(neg_held_regions_link_kept_past_its_lease
  "crucible::HeldRegions::region_of\\(.* is private within this context"
  "neg_held_regions_link_kept_past_its_lease\\.cpp:16:[0-9]+: error:")
crucible_neg_compile_test(neg_crucible_context_region_kept_past_its_lease
  "has no member named .active_region."
  "neg_crucible_context_region_kept_past_its_lease\\.cpp:17:[0-9]+: error:")
# The store gate of a body of with_region refuses a body that captures the table
# by a mutable reference, so no body ends the lease of the region that it reads.
crucible_neg_compile_test(neg_held_regions_body_ends_its_own_lease
  "use of deleted function"
  "a body of with_region reads the region in the call")
# The sweep releases a region when the count of its push left the uncompiled
# queue, so only a push gives the count, and no code copies it.
crucible_neg_compile_test(neg_queued_region_built_outside_push
  "crucible::QueuedRegion::QueuedRegion\\(crucible::DagRef<crucible::RegionNode>, uint64_t\\). is private within this context"
  "neg_queued_region_built_outside_push\\.cpp:18:[0-9]+: error:")
crucible_neg_compile_test(neg_queued_region_copied
  "use of deleted function .crucible::QueuedRegion::QueuedRegion\\(const crucible::QueuedRegion&\\)"
  "one push gives one QueuedRegion")
# A BackgroundThread takes its two sides in its constructor, so start takes no
# side, and no start after stop names another ring or log.
crucible_neg_compile_test(neg_background_thread_start_takes_no_sides
  "no matching function for call to .crucible::BackgroundThread::Stopped<.anonymous.::Scope>::start\\("
  "candidate expects 2 arguments, 3 provided")
# Only a context that owns Test fixes the budget of the spin of the drain, so
# no product code shortens or lengthens it.
crucible_neg_compile_test(neg_background_thread_drain_budget_without_test
  "no matching function for call to .crucible::BackgroundThread::Stopped<.anonymous.::Scope>::fix_drain_budget\\(fixy::InitLoadCtx"
  "requires +CtxOwnsCapability<Ctx, foundation::effects::Effect::Test>")
# The rest of the drain has the same rule.
crucible_neg_compile_test(neg_background_thread_drain_rest_without_test
  "no matching function for call to .crucible::BackgroundThread::Stopped<.anonymous.::Scope>::fix_drain_rest\\(fixy::InitLoadCtx"
  "requires +CtxOwnsCapability<Ctx, foundation::effects::Effect::Test>")
# Fixed columns of the ops of a trace hold the one key of their frames.  A body of
# the fill door that reaches the batch does not compile, so no body opens a second
# fill of the columns.
crucible_neg_compile_test(neg_trace_batch_frame_without_key
  "neg_trace_batch_frame_without_key\\.cpp:21:[0-9]+: error: use of deleted function .void foundation::core::FixedColumns<N, Ts>::fill_tail\\(Body&&\\) &"
  "a body of a door of a keyed holder reaches the holder or an object that holds it")
# A job reaches the publish stage only through its view, so the door refuses a
# capture that reaches the BackgroundThread, such as a Ref of it.
crucible_neg_compile_test(neg_publish_job_captures_a_ref_of_the_background_thread
  "static assertion failed: run_on_publish_stage: a capture of the job reaches a BackgroundThread"
  "Capture no BackgroundThread: the PublishStageView of the job gives the doors of the publish stage")
crucible_neg_compile_test(neg_publish_stage_forged_by_bit_cast
  "no matching function for call to .bit_cast<crucible::BackgroundThread::PublishStage>\\(char\\)."
  ".crucible::BackgroundThread::StageProof<crucible::BackgroundThread::PublishTag>. is not trivially copyable")
crucible_neg_compile_test(neg_publish_stage_forged_by_lifetime_start
  "no matching function for call to .start_as_array<Stage>\\(unsigned char \\[1\\], int\\)."
  "required for the satisfaction of .ImplicitLifetimeThroughout<T>. .with T = crucible::BackgroundThread::StageProof<crucible::BackgroundThread::PublishTag>.")

# Each node lives in a DAG arena: only a DAG arena builds one, and no node copies
# out of its arena.  So the DagArena brand of a node is sound.
crucible_neg_compile_test(neg_dag_node_on_the_stack
  "no matching function for call to .crucible::RegionNode::RegionNode\\(<brace-enclosed initializer list>\\)."
  "neg_dag_node_on_the_stack.cpp:[0-9]+:[0-9]+: error")
crucible_neg_compile_test(neg_dag_node_copied_out_of_its_arena
  "use of deleted function .crucible::TraceNode::TraceNode\\(const crucible::TraceNode&\\)."
  "a node lives in its DAG arena: link the node, do not copy it")
crucible_neg_compile_test(neg_dag_node_kind_written
  "neg_dag_node_kind_written\\.cpp:[0-9]+:[0-9]+: error"
  "assignment of read-only member .crucible::TraceNode::kind.")
crucible_neg_compile_test(neg_dag_node_mint_of_a_plan
  "no matching function for call to .mint_dag_node<crucible::MemoryPlan>"
  "required for the satisfaction of .DagNodeType<Node>. \\[with Node = crucible::MemoryPlan\\]")
crucible_neg_compile_test(neg_dag_node_mint_in_another_family
  "no matching function for call to .mint_dag_node<crucible::RegionNode>.*foundation::core::ArenaFrame<.anonymous.::OtherFamily, "
  "mismatched types .crucible::DagArena. and .\\{anonymous\\}::OtherFamily.")
# A link of a node is a slot of a frame: only a store of one frame fills it,
# so no family link and no node of another frame takes it.
crucible_neg_compile_test(neg_dag_link_assigned_outside_a_frame
  "neg_dag_link_assigned_outside_a_frame\\.cpp:[0-9]+:[0-9]+: error: no match for .operator=."
  "operand types are .crucible::NodeLink. \\{aka .foundation::core::FrameLink<crucible::TraceNode, crucible::DagArena>.\\} and .foundation::core::Option<foundation::core::Ref<crucible::TraceNode, crucible::DagArena> >.")
crucible_neg_compile_test(neg_dag_run_assigned_outside_a_frame
  "neg_dag_run_assigned_outside_a_frame\\.cpp:[0-9]+:[0-9]+: error: no match for .operator=."
  "operand types are .crucible::DagRunSlot<const crucible::TraceEntry>. \\{aka .foundation::core::FrameRunSlot<const crucible::TraceEntry, crucible::DagArena>.\\} and .foundation::core::ArenaRun<crucible::TraceEntry, crucible::DagArena>.")
crucible_neg_compile_test(neg_dag_op_arrays_set_on_a_plain_op
  "neg_dag_op_arrays_set_on_a_plain_op\\.cpp:[0-9]+:[0-9]+: error: no matching function for call to .crucible::TraceEntry::set_scalar_args"
  "required for the satisfaction of .FrameHolder<Holder, crucible::DagArena, Fresh>. \\[with Holder = crucible::TraceEntry; ")
# A code that reads each array of an op names each of them, and a code that fills each of
# them shows it with the objects of its stores.
crucible_neg_compile_test(neg_dag_runs_bound_without_one
  "neg_dag_runs_bound_without_one\\.cpp:[0-9]+:[0-9]+: error: only 7 names provided for structured binding"
  "decomposes into 8 elements")
# The content hash of a region answers for each field of an op by its name.
crucible_neg_compile_test(neg_dag_content_hash_new_field_of_an_op
  "neg_dag_content_hash_new_field_of_an_op\\.cpp:[0-9]+:[0-9]+: error: non-constant condition for static assertion"
  "the field WiderOp::rounding_mode has no partner")
crucible_neg_compile_test(neg_dag_op_with_no_store_of_its_tail
  "static assertion failed: no store filled the run of the set at this index"
  "the comparison reduces to .\\(6 == 8\\).")
crucible_neg_compile_test(neg_dag_plan_assigned_outside_a_frame
  "neg_dag_plan_assigned_outside_a_frame\\.cpp:[0-9]+:[0-9]+: error: no match for .operator=."
  "operand types are .crucible::PlanSlot. \\{aka .foundation::core::FrameLink<const crucible::MemoryPlan, crucible::DagArena>.\\} and .foundation::core::Option<foundation::core::Ref<const crucible::MemoryPlan, crucible::DagArena> >.")
crucible_neg_compile_test(neg_dag_link_stored_across_frames
  "neg_dag_link_stored_across_frames\\.cpp:[0-9]+:[0-9]+: error: no matching function for call to .foundation::core::ArenaFrame<crucible::DagArena, foundation::core::<lambda\\(\\)> >::store"
  "mismatched types .foundation::core::<lambda\\(\\)>. and .foundation::core::<lambda\\(\\)>.")

# A slot of the kernel cache gives its one writer only with the claim that won
# the slot.
crucible_neg_compile_test(neg_kernel_slot_writer_without_claim
  "class crucible::KernelCache::KernelCacheSlot. has no member named .writer."
  "neg_kernel_slot_writer_without_claim.cpp:[0-9]+:[0-9]+: error")
crucible_neg_compile_test(neg_kernel_slot_writer_forged
  "WriterHandle::WriterHandle\\(crucible::KernelCache::KernelCacheSlot&\\). is private within this context"
  "neg_kernel_slot_writer_forged.cpp:[0-9]+:[0-9]+: error")
crucible_neg_compile_test(neg_kernel_slot_writer_copied
  "use of deleted function .crucible::KernelCache::KernelCacheSlot::WriterHandle::WriterHandle\\(const crucible::KernelCache::KernelCacheSlot::WriterHandle&\\)."
  "a WriterHandle is the one writer of its slot")

# A region owns a share of the arena of its kernel, and a kernel that a lookup lent
# ends with the cache.
crucible_neg_compile_test(neg_region_publishes_a_kernel_ref
  "neg_region_publishes_a_kernel_ref\\.cpp:[0-9]+:[0-9]+: error: cannot convert .crucible::KernelRef. "
  "to .foundation::core::ArenaKept<const crucible::CompiledKernel, crucible::KernelArena>.")
crucible_neg_compile_test(neg_kernel_ref_after_its_cache
  "neg_kernel_ref_after_its_cache\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of cache in late"
  "after the end of the scope of cache")

# The target of an arm is a link, and a link has no operator->.  A walk
# reads the target through a match, a loop over the link, or
# resolved_target().
crucible_neg_compile_test(neg_branch_arm_target_raw_read
  "error: base operand of .->. has non-pointer type"
  "non-pointer type .foundation::core::Option<foundation::core::Ref<const crucible::TraceNode")
crucible_neg_compile_test(neg_published_region_writes_through_an_arm
  "invalid initialization of reference of type .crucible::DagRef<crucible::TraceNode>&. \\{aka .const foundation::core::Ref<crucible::TraceNode, crucible::DagArena>&.\\} from expression of type .foundation::core::Ref<const crucible::TraceNode"
  "neg_published_region_writes_through_an_arm.cpp:[0-9]+:[0-9]+: error")
crucible_neg_compile_test(neg_published_region_writes_through_a_loop_body
  "invalid initialization of reference of type .crucible::DagRef<crucible::TraceNode>&. \\{aka .const foundation::core::Ref<crucible::TraceNode, crucible::DagArena>&.\\} from expression of type .foundation::core::Ref<const crucible::TraceNode"
  "neg_published_region_writes_through_a_loop_body.cpp:[0-9]+:[0-9]+: error")
# The record of a published region names a const region, so a reader of the
# record on another thread cannot write the region.
crucible_neg_compile_test(neg_published_region_write_through_the_record
  "passing .const crucible::ContentHash. as .this. argument discards qualifiers"
  "neg_published_region_write_through_the_record.cpp:[0-9]+:[0-9]+: error")

# CDAG_VERSION is a fixy::Tagged<uint32_t, source::FormatVersion>.
# Disk-read header versions enter as source::External and are compared
# with the in-process format constant before the wire body is trusted.
# The two fixtures pin both escape directions.
#
#   * neg_cdag_version_raw_uint32.cpp — read-side raw extraction
#     rejected; byte writers must spell `.value()` at the boundary.
#   * neg_cdag_version_external_cross_tag.cpp — cross-tag assignment
#     rejected; source::FormatVersion cannot masquerade as
#     source::External.
crucible_neg_compile_test(neg_cdag_version_raw_uint32
  "cannot convert .const crucible::CdagFormatVersion. \\{aka .const fixy::Tagged<unsigned int, fixy::tags::source::FormatVersion>.\\} to .uint32_t."
  "neg_cdag_version_raw_uint32.cpp:20")
crucible_neg_compile_test(neg_cdag_version_external_cross_tag
  "conversion from .Tagged<\\[...\\],fixy::tags::source::FormatVersion>. to non-scalar type .Tagged<\\[...\\],fixy::tags::source::External>. requested"
  "neg_cdag_version_external_cross_tag.cpp:25")

# deserialize_region returns a Result of a LoadedRegionNode, a region
# under the earned source::Loaded tag, reached on the Replayed to
# Loaded edge after the fold of the operations matches the recorded
# content hash.  The two fixtures pin the two escape directions.
#
#   * neg_deserialize_region_raw_region_ptr.cpp — the result converts
#     to no raw RegionNode*.
#   * neg_deserialize_region_cross_tag.cpp — Loaded provenance cannot
#     pass as source::External.
crucible_neg_compile_test(neg_deserialize_region_raw_region_ptr
  "cannot convert .fixy::Tagged<foundation::core::Ref<crucible::RegionNode, crucible::DagArena>, fixy::tags::source::Loaded>. to .crucible::RegionNode\\*. in initialization"
  "neg_deserialize_region_raw_region_ptr.cpp:24")
crucible_neg_compile_test(neg_deserialize_region_cross_tag
  "conversion from .Tagged<\\[...\\],fixy::tags::source::Loaded>. to non-scalar type .Tagged<\\[...\\],fixy::tags::source::External>. requested"
  "neg_deserialize_region_cross_tag.cpp:28")
# The fields of an op and the fields of its record on disk pair by name, so an
# edit of one of the two that forgets the other names the field.
crucible_neg_compile_test(neg_serialize_new_field_of_an_op
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field WiderOp::is_view_op has no partner")
crucible_neg_compile_test(neg_serialize_new_field_of_an_op_record
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field WiderRecord::num_attributes has no partner")
crucible_neg_compile_test(neg_serialize_new_field_of_a_region
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field WiderRegion::retry_count has no partner")
crucible_neg_compile_test(neg_serialize_new_field_of_a_plan
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field WiderPlan::huge_page_bytes has no partner")
# The writer of an image holds the ViewMut of a frame, so its type names the
# brand of the frame, and a body that returns it binds to the refused twin of
# the frame door.
crucible_neg_compile_test(neg_serialize_writer_leaves_its_frame
  "use of deleted function .void foundation::core::Keyed<Owner, Brand>::with_mut\\(Body&&\\) &"
  "the result of a frame door leaves the frame, so it holds no reference and no address, and it names no brand of the frame")

# kSchemaNameLenRange is the typed gate of a .crtrace schema-name
# length, in_range<1, 65535>.  load_trace takes each length only through
# its mint.  The name goes into a text of SCHEMA_NAME_MAX characters, the
# most that the 16-bit length holds, so a length outside [1, 65535] is
# either an empty-name entry in the global schema table (lower) or an
# overflow of that text (upper).  Two fixtures:
#   * neg_schema_name_len_below_min.cpp: the lower edge, 0.  It catches a
#     range that widens to in_range<0, 65535>.
#   * neg_schema_name_len_above_max.cpp: a length past 16 bits, 65536.  It
#     catches a gate that no longer runs its predicate.
crucible_neg_compile_test(neg_schema_name_len_below_min
  "__builtin_trap.*is not a constant expression"
  "mint_refined<InRange<1, 65535>\\(\\), short unsigned int>\\(0\\)")
crucible_neg_compile_test(neg_schema_name_len_above_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<InRange<1, 65535>\\(\\), unsigned int>\\(65536\\)")

# The three counts of a .crtrace file each have a typed gate:
# kTraceNumOpsBound (MAX_OPS = 1 << 22), kTraceNumMetasBound
# (MAX_METAS = 1 << 24) and kTraceNumNamesBound (TRACE_NAMES_MAX, the
# names of the two schema tables that the writer writes).  load_trace
# takes each count only through the mint of its gate.  Without the
# gates a corrupted header could request multi-GB allocations, or the
# check of the name table could walk names that no writer wrote.  Each
# gate has two fixtures: a boundary edge
# (cap + 1) that catches a bound that widens by one, and a wide miss
# (UINT32_MAX) that catches a gate that no longer runs its predicate.
crucible_neg_compile_test(neg_trace_num_ops_above_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<4194304>\\(\\), unsigned int>\\(\\(\\(\\(uint32_t\\)crucible::MAX_OPS\\) \\+ 1\\)\\)")
crucible_neg_compile_test(neg_trace_num_ops_uint32_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<4194304>\\(\\), unsigned int>\\(4294967295\\)")
crucible_neg_compile_test(neg_trace_num_metas_above_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<16777216>\\(\\), unsigned int>\\(\\(\\(\\(uint32_t\\)crucible::MAX_METAS\\) \\+ 1\\)\\)")
crucible_neg_compile_test(neg_trace_num_metas_uint32_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<16777216>\\(\\), unsigned int>\\(4294967295\\)")
# A static of a const Ref of the consumer side of a trace ring: the const of a
# Ref is shallow, so the static reaches the keyed side (loan-key-static), it
# holds a borrow with no brand of static storage (static-borrow), its
# initializer stores a borrow of a parameter (stored-borrow), and the side holds
# a class of one owner thread through a type argument (thread-bound-static).
crucible_neg_compile_test(neg_trace_ring_side_in_static_const_ref
  "an object of static or thread storage duration holds a borrow that names no object of static storage: .*by_const_ref"
  "an object with static storage duration holds a value of a class that states .thread_bound. or .no_static_storage., so each thread reaches it: .*by_const_ref"
  "an object with static or thread storage duration reaches a loan key, a keyed owner or an owner of the base through a path that is not const, so a body with no capture reaches it: .*by_const_ref"
  "this function stores a borrow of the parameter side into the static by_const_ref, and the borrowed object can end before the object that keeps the borrow")
crucible_neg_compile_test(neg_trace_num_names_above_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<66048>\\(\\), unsigned int>\\(\\(\\(\\(uint32_t\\)crucible::TRACE_NAMES_MAX\\) \\+ 1\\)\\)")
crucible_neg_compile_test(neg_trace_num_names_uint32_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<66048>\\(\\), unsigned int>\\(4294967295\\)")

# The counts of a TraceGraph are const, and build_trace_graph gives them when
# it makes the graph.  The fixtures refuse the two writes of a count after
# the build: an assignment of one count, and an assignment of a whole graph.
crucible_neg_compile_test(neg_trace_graph_num_ops_assign_raw
  "assignment of read-only member .crucible::TraceGraph::num_ops."
  "neg_trace_graph_num_ops_assign_raw.cpp:13")
crucible_neg_compile_test(neg_trace_graph_assign_over_built
  "use of deleted function .crucible::TraceGraph& crucible::TraceGraph::operator=\\(crucible::TraceGraph&\\)."
  "non-static const member .const uint(32|64)_t crucible::TraceGraph::(num_ops|num_edges|num_slots|max_meta_end).")

# ─── ValidMetaAppendCount negative-compile fixtures ──────────────────
#
# The count that MetaLog::try_append takes has a Refined bound at
# kMostMetaRunRecords (1 << 17 = 131,072 records), the largest run
# of one append.  A larger count is no run of an append.  The alias
# ValidMetaAppendCount holds the bound in its type.  mint_refined is its
# one checked door, and in a constant evaluation a count above the bound
# makes the check trap.
#
# Each fixture mints through the predicate and the value type of the
# alias itself, and each regex names the value that the mint refused:
#   * neg_metalog_append_count_above_max is the boundary edge
#     (kMostMetaRunRecords + 1).  It fails if the bound widens by one or more.
#   * neg_metalog_append_count_uint32_max is the wide miss (UINT32_MAX).
#     It fails if the bound is removed.
crucible_neg_compile_test(neg_metalog_append_count_above_max
    "in .constexpr. expansion of .fixy::mint_refined<BoundedAbove<131072>\\(\\), unsigned int>\\(\\(\\(\\(unsigned int\\)crucible::kMostMetaRunRecords\\) \\+ 1\\)\\)."
    "__builtin_trap\\(\\). is not a constant expression"
    "in expansion of macro .CRUCIBLE_PRE.")
crucible_neg_compile_test(neg_metalog_append_count_uint32_max
    "in .constexpr. expansion of .fixy::mint_refined<BoundedAbove<131072>\\(\\), unsigned int>\\(4294967295\\)."
    "__builtin_trap\\(\\). is not a constant expression"
    "in expansion of macro .CRUCIBLE_PRE.")

# ─── ndim Refined<bounded_above<8>> typed gate ────────────────────
#
# TensorMeta::ndim is structurally bounded by the inline sizes[8] /
# strides[8] arrays — values past 8 cannot be expressed without
# overrunning the inline storage.  A corrupt or adversarial Cipher
# payload can deliver a byte in [9, 255] to the deserialize boundary in
# Serialize.h::read_meta().  Without a gate there, the byte reaches
# compute_storage_nbytes, where the precondition meta.ndim <= 8
# terminates the program under enforce semantics, or where
# `[[assume]]` causes UB under ignore on hot-path TUs.
#
# ValidNDim is ::fixy::Refined<::fixy::bounded_above<kMaxTensorNDim>,
# uint8_t>.  Its checked mint refuses any byte past 8: CRUCIBLE_PRE traps
# in constant evaluation, and read_meta substitutes a valid byte and
# fails the read at run time.
#
# Two fixtures per HS14 mandate:
#   * neg_tensor_meta_ndim_above_max — boundary edge (kMaxTensorNDim+1
#     = 9) catches drift where the bound widens by any K ≥ 1, silently
#     admitting an ndim that overruns sizes[8] / strides[8].
#   * neg_tensor_meta_ndim_uint8_max — wide miss (UINT8_MAX = 0xFF)
#     catches "drop the bound entirely" regression where ValidNDim
#     degenerates from Refined<bounded_above<8>> into a plain uint8_t
#     typedef.
#
# Defense-in-depth: TraceLoader.h:321 `if (metas[i].ndim > 8)
# [[unlikely]] return nullptr` runtime guard is retained.  ValidNDim
# catches the byte at deserialize entry; the loader guard catches it
# at iteration entry.  Both layers must agree.
crucible_neg_compile_test(neg_tensor_meta_ndim_above_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<8>\\(\\), unsigned char>\\(.*crucible::kMaxTensorNDim.*\\+ 1")
crucible_neg_compile_test(neg_tensor_meta_ndim_uint8_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<8>\\(\\), unsigned char>\\(255\\)")

# The strided view of a tensor takes only an element type with a dtype: a
# bool of the plan can hold a byte other than 0 and 1, and a struct of the
# bits of a dtype is no element of it.  The unique view takes the ViewMut of
# a frame by value, so a const ViewMut, which would copy the one writer of
# the run, gives no unique view.
crucible_neg_compile_test(neg_tensor_meta_strided_bool_element
  "no matching function for call to .strided_view_of\\(const crucible::TensorMeta&, std::remove_reference<foundation::core::ViewMut<bool, main\\(\\)::<lambda\\(\\)>, 4>&>::type\\)."
  "required for the satisfaction of .TensorElement<T>. \\[with T = bool\\]")
crucible_neg_compile_test(neg_tensor_meta_strided_dtype_without_type
  "no matching function for call to .strided_view_of\\(const crucible::TensorMeta&, std::remove_reference<foundation::core::ViewMut<.anonymous.::FloatPair, main\\(\\)::<lambda\\(\\)>, 4>&>::type\\)."
  "required for the satisfaction of .TensorElement<T>. \\[with T = <unnamed>::FloatPair\\]")
crucible_neg_compile_test(neg_tensor_meta_strided_const_view_mut
  "use of deleted function .foundation::core::ViewMut<T, Brand, Extent>::ViewMut\\(const foundation::core::ViewMut<T, Brand, Extent>&\\) \\[with T = float.*\\].: a ViewMut is the one writer of its run: a copy would be a second writer"
  "initializing argument 2 of .foundation::core::Result<foundation::core::StridedViewMut<T, 18446744073709551615, Brand>, crucible::TensorViewRefusal> crucible::strided_view_of\\(const TensorMeta&, foundation::core::ViewMut<T, Brand, Extent>\\)")

# The one index of the host in crucible::TensorDevice.  The constructor gives
# each index of the host as -1, and the two members are private, so no other
# road builds a second index of the host.  The two fixtures are the two roads
# that skip the constructor in the source: an initializer list of the members
# and a write of a member.  The check file of crucible/Types.h shows the
# refusal of decode, of the bit copy of the base and of a lifetime start.
crucible_neg_compile_test(neg_tensor_device_designated_host_zero
  "designated initializers cannot be used with a non-aggregate type"
  "crucible::TensorDevice")
crucible_neg_compile_test(neg_tensor_device_index_write
  "is private within this context"
  "crucible::TensorDevice::index_")

# A constant refined to be zero, fixy::Refined<is_zero, uint64_t>, holds a
# field that must be zero in an image, so an edit that feeds a live value in
# does not compile, where it would otherwise break DetSafe bit-stable
# replay.  Two fixtures:
#   * neg_serialize_is_zero_nonzero_construct — boundary edge (v == 1)
#     catches a predicate relaxed to admit every non-negative value.
#   * neg_serialize_is_zero_uint64_max — wide miss (UINT64_MAX)
#     catches a refinement that no longer runs its predicate, so that
#     a uint64_t-encoded process-local address could reach the on-disk
#     bytes.
crucible_neg_compile_test(neg_serialize_is_zero_nonzero_construct
  "__builtin_trap.*is not a constant expression"
  "mint_refined<IsZero\\(\\), long unsigned int>\\(1\\)")
crucible_neg_compile_test(neg_serialize_is_zero_uint64_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<IsZero\\(\\), long unsigned int>\\(18446744073709551615\\)")

# TensorMeta sizes/strides lanes
# write through TensorDim = Refined<bounded_above<INT64_MAX / 16>,
# int64_t> while keeping the raw 64-byte lane blocks for SIMD loads.
crucible_neg_compile_test(neg_tensor_meta_dim_raw_assignment
  "no match for .operator=. .operand types are .crucible::TensorDimArray::ConstSlot. and .int.."
  "candidate 1: .void crucible::TensorDimArray::ConstSlot::operator=\\(const crucible::TensorDimArray::ConstSlot&\\). \\(deleted\\)")
crucible_neg_compile_test(neg_tensor_meta_dim_above_max
  "foundation/contracts/Pre\\.h:[0-9]+:[0-9]+: error: .__builtin_trap\\(\\). is not a constant expression"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")

# Each lane of a TensorDimArray holds a TensorDim, so the conversion of a
# slot does not check the bound.  Four fixtures close each road to a lane
# that holds no TensorDim:
#   * neg_tensor_dim_const_slot_from_ref: only the subscript of the block
#     makes a slot.
#   * neg_tensor_dim_lane_write: no subscript writes a lane, so a lane past
#     the rank of a descriptor keeps its zero.
#   * neg_tensor_dim_array_protocol_decode and neg_tensor_dim_array_bit_cast:
#     no byte door of the Protocol or the Scalar family makes a block.
crucible_neg_compile_test(neg_tensor_dim_const_slot_from_ref
  "error: .constexpr crucible::TensorDimArray::ConstSlot::ConstSlot\\(foundation::core::Ref<const long int>\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tensor_dim_lane_write
  "no match for .operator=. .operand types are .crucible::TensorDimArray::ConstSlot. and .crucible::TensorDim."
  "candidate 1: .void crucible::TensorDimArray::ConstSlot::operator=\\(const crucible::TensorDimArray::ConstSlot&\\). \\(deleted\\)")
crucible_neg_compile_test(neg_tensor_dim_array_protocol_decode
  "no matching function for call to .decode<crucible::TensorDimArray>\\(foundation::core::View<const std::byte, 64>\\)."
  "the expression .decodes_at\\(.*\\(\\^\\^ T\\) \\[with T = crucible::TensorDimArray\\]. evaluated to .false.")
crucible_neg_compile_test(neg_tensor_dim_array_bit_cast
  "no matching function for call to .bit_cast<crucible::TensorDimArray>\\(const foundation::core::FixedArray<long int, 8>&\\)."
  "the expression .is_plain_at\\(.*\\(\\^\\^ T\\) \\[with T = crucible::TensorDimArray\\]. evaluated to .false.")
# A write of one Slot from another copies the lane.  A ConstSlot names a lane
# of a const block, so its copy assignment is deleted: the implicit one wrote
# no lane and gave no error.
crucible_neg_compile_test(neg_tensor_dim_const_slot_write
  "error: use of deleted function .void crucible::TensorDimArray::ConstSlot::operator=\\(const crucible::TensorDimArray::ConstSlot&\\)."
  "a ConstSlot reads a lane of a block, and no write of a lane goes through it")

# The rank and the lanes of a descriptor agree: each lane past the rank holds
# zero.  TensorMeta::set_shape writes the three together from a TensorShape,
# TensorMeta::fill_shape writes them from the lanes of a front end, and each
# other road to one of them is shut.  The copy constructor and the
# copy assignment of TensorDimArray and of TensorRank are private, so no
# designated or brace initializer and no assignment takes a part of another
# descriptor, and no door makes a rank from a byte.
crucible_neg_compile_test(neg_tensor_meta_designated_sizes
  "error: .constexpr crucible::TensorDimArray::TensorDimArray\\(const crucible::TensorDimArray&\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tensor_meta_designated_strides
  "error: .constexpr crucible::TensorDimArray::TensorDimArray\\(const crucible::TensorDimArray&\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tensor_meta_positional_sizes
  "error: .constexpr crucible::TensorDimArray::TensorDimArray\\(const crucible::TensorDimArray&\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tensor_meta_designated_ndim_copy
  "error: .constexpr crucible::TensorRank::TensorRank\\(const crucible::TensorRank&\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tensor_meta_designated_ndim_byte
  "error: could not convert .2. from .int. to .crucible::TensorRank."
  "neg_tensor_meta_designated_ndim_byte\\.cpp:[0-9]+:[0-9]+: error")
crucible_neg_compile_test(neg_tensor_meta_ndim_from_valid_rank
  "error: .constexpr crucible::TensorRank::TensorRank\\(crucible::ValidNDim\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tensor_meta_sizes_assign
  "error: .constexpr crucible::TensorDimArray& crucible::TensorDimArray::operator=\\(const crucible::TensorDimArray&\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tensor_meta_strides_assign
  "error: .constexpr crucible::TensorDimArray& crucible::TensorDimArray::operator=\\(const crucible::TensorDimArray&\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tensor_meta_ndim_assign
  "error: .constexpr crucible::TensorRank& crucible::TensorRank::operator=\\(const crucible::TensorRank&\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")

# mint_tensor_shape is the one door that makes a TensorShape.  Its
# constraint takes the sizes and the strides in their own types, in that
# order, and the constructor of a shape from lanes with no check is private.
crucible_neg_compile_test(neg_tensor_shape_lanes_swapped
  "no matching function for call to .mint_tensor_shape\\(crucible::TensorStrides, crucible::TensorSizes\\)."
  "required for the satisfaction of .TensorShapeLanes<Sizes, Strides>. \\[with Sizes = crucible::TensorStrides; Strides = crucible::TensorSizes\\]")
crucible_neg_compile_test(neg_tensor_shape_raw_views
  "no matching function for call to .mint_tensor_shape\\(const foundation::core::View<const fixy::Refinement<"
  "required for the satisfaction of .TensorShapeLanes<Sizes, Strides>. \\[with Sizes = foundation::core::View<")
crucible_neg_compile_test(neg_tensor_shape_construct
  "error: .constexpr crucible::TensorShape::TensorShape\\(crucible::TensorSizes, crucible::TensorStrides\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")
# The conversions of a descriptor at the border of the process pair their fields by
# name, so a field that one side forgets stops the build.
crucible_neg_compile_test(neg_tensor_fields_new_field_of_a_descriptor
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field WiderMeta::is_sparse has no partner")
crucible_neg_compile_test(neg_trace_record_new_field_of_a_descriptor
  "non-constant condition for static assertion"
  "error: .__builtin_unreachable\\(\\). is not a constant expression"
  "the field WiderFields::is_sparse has no partner")
# The loader of a trace binds each field of an op record.
crucible_neg_compile_test(neg_trace_op_record_new_field
  "error: only 14 names provided for structured binding"
  "note: while .const foundation::core::Record<.*StaticIndex<14>.*>. decomposes into 15 elements")
# decode_tensor_shape is the door of the fields of a writer outside the
# process.  The constructor of a shape from such fields and the write of a
# whole block take what the door checked, so each is private.
crucible_neg_compile_test(neg_tensor_shape_from_unchecked_fields
  "error: .crucible::TensorShape::TensorShape\\(const crucible::UncheckedTensorMeta&\\). is private within this context"
  "crucible/TensorFields\\.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tensor_dim_array_set_lanes
  "error: .constexpr void crucible::TensorDimArray::set_lanes_\\(const foundation::core::FixedArray<long int, 8>&\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")

# TensorMeta::set_flags is the one writer of the flags, and it writes zero
# in each reserved bit.  No assignment takes a byte, and the constructor of
# the flags from a byte is private.
crucible_neg_compile_test(neg_tensor_meta_flags_byte_write
  "no match for .operator=. .operand types are .crucible::TensorFlags. and .uint8_t."
  "neg_tensor_meta_flags_byte_write\\.cpp:[0-9]+:[0-9]+: error")
crucible_neg_compile_test(neg_tensor_flags_from_byte
  "error: .constexpr crucible::TensorFlags::TensorFlags\\(uint8_t\\). is private within this context"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: declared private here")

# TensorMeta::data_ptr holds an Option of the key of an address
# (TensorDataKey), which only external_data_ptr gives from a pointer of the
# front end, and whose address only the members of TensorMeta re-mint.  Two
# fixtures cover the field write:
#   * neg_tensor_meta_data_ptr_raw_pointer: a raw void* does not assign to
#     the field.
#   * neg_tensor_meta_data_ptr_cross_tag: the key of another owner does not
#     pass as the key of a descriptor.
crucible_neg_compile_test(neg_tensor_meta_data_ptr_raw_pointer
  "no match for .operator=. .operand types are .foundation::core::Option<foundation::core::ForeignAddressKey<crucible::TensorMeta> >."
  "and .void\\*.")
crucible_neg_compile_test(neg_tensor_meta_data_ptr_cross_tag
  "no match for .operator=. .operand types are .foundation::core::Option<foundation::core::ForeignAddressKey<crucible::TensorMeta> >."
  "and .const foundation::core::Option<foundation::core::ForeignAddressKey<.anonymous.::OtherOwner> >.")

# The external tag of a descriptor names it by reference, so the door
# refuses a temporary descriptor.
crucible_neg_compile_test(neg_tensor_meta_external_of_temporary
  "use of deleted function .void crucible::external_tensor_meta\\(const TensorMeta&&\\)."
  "the tag names its descriptor by reference, and a temporary descriptor ends at the end of the full expression")

# No byte door makes a descriptor: the bit cast of the Scalar family and the
# decode of the Protocol family refuse it, because the descriptor and the key
# of its address carry no_start_over_bytes.
crucible_neg_compile_test(neg_tensor_meta_bit_cast
  "no matching function for call to .bit_cast<crucible::TensorMeta>\\(const foundation::core::FixedArray<std::byte, 176>&\\)."
  "is_plain_at.*with T = crucible::TensorMeta.* evaluated to .false.")
crucible_neg_compile_test(neg_tensor_meta_protocol_decode
  "no matching function for call to .decode<crucible::TensorMeta>\\(foundation::core::View<const std::byte, 156>\\)."
  "neg_tensor_meta_protocol_decode\\.cpp:[0-9]+:[0-9]+: error")

# mint_synthetic_data_ptr gives the key of a synthetic address of a test or a
# bench.  Three fixtures cover its gates:
#   * neg_tensor_meta_synthetic_address_zero: the zero address breaks the
#     precondition of the mint in a constant evaluation.
#   * neg_tensor_meta_synthetic_address_other_enum: an enumeration of another
#     type with the same base type is no SyntheticAddress.
#   * neg_tensor_meta_synthetic_address_raw_integer: a raw integer is no
#     SyntheticAddress.
crucible_neg_compile_test(neg_tensor_meta_synthetic_address_zero
  "foundation/contracts/Pre\\.h:[0-9]+:[0-9]+: error: .__builtin_trap\\(\\). is not a constant expression"
  "crucible/TensorMeta\\.h:[0-9]+:[0-9]+: note: in expansion of macro .CRUCIBLE_PRE.")
crucible_neg_compile_test(neg_tensor_meta_synthetic_address_other_enum
  "no matching function for call to .mint_synthetic_data_ptr\\(.anonymous.::OtherAddress\\)."
  "is_same_v<Address, crucible::SyntheticAddress> .with Address = <unnamed>::OtherAddress.. evaluated to .false.")
crucible_neg_compile_test(neg_tensor_meta_synthetic_address_raw_integer
  "no matching function for call to .mint_synthetic_data_ptr\\(uint64_t\\)."
  "is_same_v<Address, crucible::SyntheticAddress> .with Address = long unsigned int.. evaluated to .false.")

# TensorMeta::grad_fn_hash stores
# GradFnHash = Tagged<uint64_t, hash_family::FamilyB>.  Two HS14
# fixtures cover the Family-B gate's two field-write directions:
#   * neg_tensor_meta_grad_fn_hash_raw_uint64 — raw uint64_t cannot
#     assign directly to the explicit Tagged field.
#   * neg_tensor_meta_grad_fn_hash_cross_family — Family-A persistent
#     hashes cannot pass as process-local Family-B hashes.
crucible_neg_compile_test(neg_tensor_meta_grad_fn_hash_raw_uint64
  "no match for .operator=. .operand types are .crucible::GradFnHash."
  ".aka .fixy::Tagged<long unsigned int, crucible::hash_family::FamilyB>.. and .long long unsigned int..")
crucible_neg_compile_test(neg_tensor_meta_grad_fn_hash_cross_family
  "no match for .operator=. .operand types are .crucible::GradFnHash."
  "no known conversion for argument 1 from .fixy::Tagged<long unsigned int, crucible::hash_family::FamilyA>. to .const fixy::Tagged<long unsigned int, crucible::hash_family::FamilyB>&.")

# dim_hash_*_det returns the fixy DetSafe<Pure, Tagged<uint64_t,
# hash_family::FamilyB>>.  Two fixtures cover both fences:
#   * neg_dim_hash_raw_uint64 — raw uint64_t cannot enter the typed
#     deterministic Family-B carrier.
#   * neg_dim_hash_cross_family — Family-A values cannot substitute
#     for process-local Family-B dim hashes.
crucible_neg_compile_test(neg_dim_hash_raw_uint64
  "could not convert .raw. from .const uint64_t."
  "to .crucible::DimHashDet.")
# The write lease of a run of TensorMeta takes no run of bytes, so no byte
# image starts a TensorMeta, whose lifetime only a constructor starts.
crucible_neg_compile_test(neg_meta_lease_takes_bytes
  "use of deleted function .*put_run"
  "a lease of T takes only a run of T")
crucible_neg_compile_test(neg_dim_hash_cross_family
  "could not convert .persistent. from .Graded<\\[...\\],\\[...\\],Tagged<\\[...\\],crucible::hash_family::FamilyA>,\\[...\\]>."
  "to .Graded<\\[...\\],\\[...\\],Tagged<\\[...\\],crucible::hash_family::FamilyB>,\\[...\\]>.")

# observe/HdrHistogram.h keeps the recording boundary typed and the merge
# geometry exact:
#   * neg_hdr_histogram_record_raw_uint64 — raw external samples cannot
#     bypass fixy::Refined<in_range<0, MaxValue>, uint64_t>.
#   * neg_hdr_histogram_merge_cross_config — histograms with different
#     significant-digit layouts cannot be merged.
crucible_neg_compile_test(neg_hdr_histogram_record_raw_uint64
  "cannot convert .uint64_t. .aka .long unsigned int.. to .crucible::observe::HdrHistogram<2, 1000000>::value_type."
  ".aka .fixy::Refinement<fixy::InRange<0, 1000000>\\(\\), long unsigned int, false>.")
crucible_neg_compile_test(neg_hdr_histogram_merge_cross_config
  "cannot convert .crucible::observe::HdrHistogram<3, 1000000>. to .const crucible::observe::HdrHistogram<2, 1000000>&."
  "initializing argument 1 of .void crucible::observe::HdrHistogram<Significant, MaxValue>::merge_from")

# observe/SyntheticProbe.h keeps synthetic-probe publication on the
# background row and transport registration typed:
#   * neg_synthetic_probe_record_fg_ctx — HotFgCtx cannot record probe
#     outcomes because it does not admit Row<Bg>.
#   * neg_synthetic_probe_raw_kind_mask — raw integer masks cannot
#     substitute for fixy::Bits<TransportProbeKind>.
#   * neg_synthetic_probe_mint_hot_ctx — the foreground context cannot mint
#     a runner, because it claims no Init.
#   * neg_synthetic_probe_mint_bg_ctx — a background context cannot mint a
#     runner, because it owns no Init.
crucible_neg_compile_test(neg_synthetic_probe_record_fg_ctx
  "no matching function for call to .record_gate<fixy::HotFgCtx>\\(\\)."
  "required for the satisfaction of .CtxAdmits<Ctx, foundation::effects::Row<foundation::effects::Effect::Bg> >. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
crucible_neg_compile_test(neg_synthetic_probe_raw_kind_mask
  "cannot convert .unsigned int. to .foundation::core::Bits<crucible::observe::TransportProbeKind>."
  "initializing argument 2 of .bool crucible::observe::SyntheticProbeRunner<MaxPeers>::register_peer")
crucible_neg_compile_test(neg_synthetic_probe_mint_hot_ctx
  "no matching function for call to .mint_synthetic_probes<1>\\(const fixy::HotFgCtx&\\)."
  "required for the satisfaction of .CtxFitsSyntheticProbeMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
crucible_neg_compile_test(neg_synthetic_probe_mint_bg_ctx
  "no matching function for call to .mint_synthetic_probes<1>\\(fixy::BgLoadCtx&\\)."
  "required for the satisfaction of .CtxFitsSyntheticProbeMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div> >.")

# observe/SdcDetect.h keeps redundant-compute evidence typed:
#   * neg_sdc_detect_mint_bg_ctx — only Init-row contexts mint detectors.
#   * neg_sdc_detect_run_hot_ctx — hot foreground contexts cannot mutate
#     bounded SDC event state.
#   * neg_sdc_detect_raw_result_as_verified — raw results cannot stand in
#     for tags::source::SdcVerified values.
#   * neg_sdc_detect_cross_tag_result — external provenance cannot stand
#     in for tags::source::SdcVerified values.
#   * neg_sdc_detect_sampling_rate_above_max — ppm rates above 100% cannot
#     cross the SdcConfig boundary.
#   * neg_sdc_detect_direct_construct — a detector is built only through
#     mint_sdc_detector, so its constructor is private.
#   * neg_sdc_detect_padded_result — a result with a padding byte has no
#     bitwise compare, because no replica writes its padding.
crucible_neg_compile_test(neg_sdc_detect_mint_bg_ctx
  "constraint|constraints.*not satisfied"
    "CtxFitsSdcMint")
crucible_neg_compile_test(neg_sdc_detect_run_hot_ctx
  "constraint|constraints.*not satisfied"
    "CtxFitsSdcRun")
crucible_neg_compile_test(neg_sdc_detect_raw_result_as_verified
  "could not convert .42. from .uint64_t. .aka .long unsigned int.. to .crucible::observe::SdcVerified<long unsigned int>."
  ".aka .fixy::Tagged<long unsigned int, fixy::tags::source::SdcVerified>.")
crucible_neg_compile_test(neg_sdc_detect_cross_tag_result
  "could not convert .raw. from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::External>."
  "to .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::SdcVerified>.")
crucible_neg_compile_test(neg_sdc_detect_sampling_rate_above_max
  "__builtin_trap.*is not a constant expression"
  "mint_refined<InRange<1, 1000000>\\(\\), unsigned int>\\(1000001\\)")
crucible_neg_compile_test(neg_sdc_detect_direct_construct
  "is private within this context"
  "SdcDetector<MaxCogs, MaxEvents>::SdcDetector\\(crucible::observe::SdcConfig\\)")
crucible_neg_compile_test(neg_sdc_detect_padded_result
  "constraint|constraints.*not satisfied"
    "SdcComparableResult")

# The writer end of a set of observation sinks is the one writer of each
# cell, so a copy of the writer end does not compile.
crucible_neg_compile_test(neg_observe_sinks_writer_copied
  "use of deleted function .crucible::observe::ObservationSinks<Count>::Writer::Writer\\(const crucible::observe::ObservationSinks<Count>::Writer&\\)"
  "the writer end of a set of observation sinks is its one writer")

# The three frame doors of the runtime metrics channel, one fixture each:
# the writer door refuses the permission of the reader role, and the
# two reader doors refuse a call without a metrics channel.
crucible_neg_compile_test(neg_observe_mint_metrics_writer_reader_permission
  "no matching function for call to .with_metrics_writer\\(Channel&, std::remove_reference<foundation::permissions::Permission<crucible::observe::RuntimeMetricsReaderTag"
  "mismatched types .crucible::observe::RuntimeMetricsWriterTag. and .crucible::observe::RuntimeMetricsReaderTag.")
crucible_neg_compile_test(neg_observe_mint_keeper_metrics_reader_without_channel
  "no matching function for call to .with_keeper_metrics_reader\\(const fixy::TestRunnerCtx&, main\\(\\)::<lambda\\(auto:[0-9]+\\)>\\)."
  "candidate expects 3 arguments, 2 provided")
crucible_neg_compile_test(neg_observe_mint_canopy_metrics_reader_int_channel
  "no matching function for call to .with_canopy_metrics_reader\\(const fixy::TestRunnerCtx&, int&"
  "mismatched types .crucible::observe::RuntimeMetricsChannel<ReaderBrand, WriterBrand>. and .int.")
# The lend of a reader share reads the schedule, so each reader door refuses
# a context that holds no Nondet.
crucible_neg_compile_test(neg_observe_mint_keeper_metrics_reader_ctx_without_nondet
  "no matching function for call to .with_keeper_metrics_reader\\(const fixy::HotFgCtx&"
  "satisfaction of .CtxFitsMetricsReaderDoor<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "CtxOwnsCapability<CtxT, foundation::effects::Effect::Nondet>")
crucible_neg_compile_test(neg_observe_mint_canopy_metrics_reader_ctx_without_nondet
  "no matching function for call to .with_canopy_metrics_reader\\(const fixy::HotFgCtx&"
  "satisfaction of .CtxFitsMetricsReaderDoor<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "CtxOwnsCapability<CtxT, foundation::effects::Effect::Nondet>")

# cntp/CongestionControl.h per-socket TCP CC selection.
#   * neg_congestion_control_raw_algorithm_apply: raw enum values cannot
#     drive TCP_CONGESTION; callers must use a tagged DeclaredCcChoice.
#   * neg_congestion_control_dctcp_cross_dc: DCTCP is lossless-fabric only.
#   * neg_congestion_control_custom_missing_name: custom CC modules must
#     provide a constexpr kernel congestion-control name.
#   * neg_congestion_control_custom_invalid_name: that name must also be
#     a valid kernel name, which has no uppercase letter.
#   * neg_congestion_control_foreign_tag: a selection under the public source
#     tag is no declared choice.
#   * neg_congestion_control_key_outside_mint: only a mint of a choice writes
#     the key of its tag.
#   * neg_congestion_control_literal_name_breaks_rule: kernel_cc_name checks
#     a literal at compile time.
crucible_neg_compile_test(neg_congestion_control_literal_name_breaks_rule
  "call to non-.constexpr. function .void crucible::cntp::detail::kernel_cc_name_of_the_build_breaks_the_name_rule\\(\\)."
  "kernel_cc_name")
crucible_neg_compile_test(neg_congestion_control_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::CcAlgorithm>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::declared::CcChoice>. requested")
crucible_neg_compile_test(neg_congestion_control_key_outside_mint
  ".constexpr crucible::cntp::detail::CcChoiceKey::CcChoiceKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_congestion_control_raw_algorithm_apply
  "no matching function for call to .set_cc_for_socket\\(fixy::InitLoadCtx&, crucible::cntp::SocketFd&, crucible::cntp::CcAlgorithm\\)."
  "cannot convert .crucible::cntp::CcAlgorithm::Cubic. \\(type .crucible::cntp::CcAlgorithm.\\) to type .crucible::cntp::DeclaredCcChoice.")
crucible_neg_compile_test(neg_congestion_control_dctcp_cross_dc
  "no matching function for call to .mint_cc_choice<crucible::cntp::CcAlgorithm::Dctcp, crucible::cntp::LinkClass::CrossDatacenter>\\(\\)."
  "required for the satisfaction of .CcCompatible<Algorithm, Link>. .with Algorithm = crucible::cntp::CcAlgorithm::Dctcp. Link = crucible::cntp::LinkClass::CrossDatacenter.")
crucible_neg_compile_test(neg_congestion_control_custom_missing_name
  "no matching function for call to .mint_custom_cc_choice<MissingName, crucible::cntp::LinkClass::PublicInternet>\\(\\)."
  "the required expression .Module::congestion_control_name\\(\\). is invalid")
crucible_neg_compile_test(neg_congestion_control_custom_invalid_name
  "no matching function for call to .mint_custom_cc_choice<UppercaseName, crucible::cntp::LinkClass::PublicInternet>\\(\\)."
  "nested requirement .crucible::cntp::KernelCcName::from\\(Module::congestion_control_name\\(\\)\\).is_ok\\(\\). is not satisfied")

# The socket option gate of cntp/CongestionControl.h.  A socket option
# call takes the socket lock, so the gate asks for IO and Block.
#   * neg_socket_option_cold_init_ctx: a context with IO and no Block.
#   * neg_socket_option_bg_drain_ctx: a context with neither.
crucible_neg_compile_test(neg_socket_option_cold_init_ctx
  "no matching function for call to .set_cc_for_socket\\(fixy::ColdInitCtx&, "
  "required for the satisfaction of .CtxFitsSocketOption<CtxT>. \\[with CtxT = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >\\]")
crucible_neg_compile_test(neg_socket_option_bg_drain_ctx
  "no matching function for call to .set_socket_pacing_rate\\(fixy::BgDrainCtx&, "
  "required for the satisfaction of .CtxFitsSocketOption<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")

# cog/Calibrate.h, the per-Cog calibration schema.
#   * neg_calibrate_psu_rail: only a kind with caps and an opcode table
#     calibrates.
#   * neg_calibrate_zero_latency_quantile and
#     neg_calibrate_misordered_latency_quantile: each conjunct of the
#     calibration predicate refuses its own half of a bad triple.
#   * neg_calibrate_nonpositive_throughput: a throughput is a finite
#     positive rate.
#   * neg_calibrate_hot_fg_ctx: calibration is Init or Bg work, never the
#     hot foreground.
# A refused checked mint reports the mint call with its predicate and its
# refused value, so each refinement fixture pins all three.
crucible_neg_compile_test(neg_calibrate_psu_rail
  "constraints.*not satisfied"
    "CalibratableCogKind")
crucible_neg_compile_test(neg_calibrate_zero_latency_quantile
    "__builtin_trap\\(\\).* is not a constant expression"
    "mint_refined<(fixy::)?refined_algebra::AllOf<crucible::cog::AreQuantilesOrdered\\(\\), crucible::cog::IsMedianPositive\\(\\)>\\(\\), crucible::cog::LatencyQuantiles>\\(crucible::cog::LatencyQuantiles\\{0, 1, 2\\}\\)")
crucible_neg_compile_test(neg_calibrate_misordered_latency_quantile
    "__builtin_trap\\(\\).* is not a constant expression"
    "mint_refined<(fixy::)?refined_algebra::AllOf<crucible::cog::AreQuantilesOrdered\\(\\), crucible::cog::IsMedianPositive\\(\\)>\\(\\), crucible::cog::LatencyQuantiles>\\(crucible::cog::LatencyQuantiles\\{90, 50, 70\\}\\)")
crucible_neg_compile_test(neg_calibrate_nonpositive_throughput
    "__builtin_trap\\(\\).* is not a constant expression"
    "mint_refined<(fixy::)?refined_algebra::AllOf<(fixy::)?IsPositive\\(\\), (fixy::)?BoundedAbove<1.0e\\+30>\\(\\)>\\(\\), double>\\(0.0\\)")
crucible_neg_compile_test(neg_calibrate_hot_fg_ctx
  "constraints.*not satisfied"
    "CtxFitsCalibration")

# cog/NicConfig.h, the admission of NIC configuration intent.
#   * neg_nic_config_raw_apply: a raw plan does not convert to the
#     declared configuration that a privileged apply takes.
#   * neg_nic_config_ring_not_power_of_two: the checked mint of a ring
#     size stops the constant evaluation at 1000.
#   * neg_nic_config_mint_bg_ctx, neg_nic_config_mint_hot_fg_ctx: the
#     mint refuses a context whose row holds no Init.
#   * neg_nic_config_foreign_tag: a configuration under the public source
#     tag is no declared configuration.
#   * neg_nic_config_key_outside_mint: only the door of the mints writes the
#     key of the tag of a configuration.
crucible_neg_compile_test(neg_nic_config_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::NicConfig>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cog::nic::declared::NicConfig>. requested")
crucible_neg_compile_test(neg_nic_config_key_outside_mint
  ".constexpr crucible::cog::nic::detail::NicConfigKey::NicConfigKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_nic_config_raw_apply
    "could not convert .raw. from .crucible::cog::nic::NicConfigPlan."
    "to .crucible::cog::nic::DeclaredNicConfig. \\{aka .fixy::Tagged<crucible::cog::nic::NicConfigPlan, crucible::cog::nic::declared::NicConfig>.\\}")
crucible_neg_compile_test(neg_nic_config_ring_not_power_of_two
    "__builtin_trap\\(\\).* is not a constant expression"
    "fixy::mint_refined<refined_algebra::AllOf<IsPowerOfTwo\\(\\), InRange<256, 8192>\\(\\)>\\(\\), short unsigned int>\\(1000\\)")
crucible_neg_compile_test(neg_nic_config_mint_bg_ctx
    "no matching function for call to .mint_nic_config\\(fixy::BgDrainCtx"
    "required for the satisfaction of .CtxFitsNicConfigMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_nic_config_mint_hot_fg_ctx
    "no matching function for call to .mint_nic_config\\(const fixy::HotFgCtx&"
    "required for the satisfaction of .CtxFitsNicConfigMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")

# cog/SrIov.h, the admission of a partition into virtual functions.
#   * neg_sriov_raw_plan_enable: a raw plan does not convert to the
#     declared plan that enable takes.
#   * neg_sriov_const_view_enable: enable writes the run that its caller
#     lends as the one writer, so a View of const handles is refused.
#   * neg_sriov_zero_vfs: the checked mint of a count stops the constant
#     evaluation at zero, the disabled state.
#   * neg_sriov_multicast_mac: the checked mint of an address stops the
#     constant evaluation at a multicast address.
#   * neg_sriov_mint_bg_ctx, neg_sriov_mint_hot_fg_ctx: the mint refuses
#     a context whose row holds no Init.
#   * neg_sriov_vf_handle_forged: a handle is built only from a declared
#     plan, so its constructor from a parent and an index is private.
#   * neg_sriov_foreign_tag: a plan under the public source tag is no
#     declared plan.
#   * neg_sriov_key_outside_mint: only the door of the mint writes the key of
#     the tag of a plan.
crucible_neg_compile_test(neg_sriov_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::SrIov>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cog::sriov::declared::SrIov>. requested")
crucible_neg_compile_test(neg_sriov_key_outside_mint
  ".constexpr crucible::cog::sriov::detail::SrIovKey::SrIovKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_sriov_raw_plan_enable
    "no matching function for call to .enable\\(crucible::cog::sriov::SrIovPlan&, HandleRun&\\)"
    "cannot convert .plan. \\(type .crucible::cog::sriov::SrIovPlan.\\) to type .crucible::cog::sriov::DeclaredSrIovPlan.")
crucible_neg_compile_test(neg_sriov_const_view_enable
    "no matching function for call to .enable\\(crucible::cog::sriov::DeclaredSrIovPlan&, foundation::core::View<const crucible::cog::sriov::VfHandle"
    "ViewMut<crucible::cog::sriov::VfHandle, Brand, Extent>")
crucible_neg_compile_test(neg_sriov_zero_vfs
    "__builtin_trap\\(\\).* is not a constant expression"
    "fixy::mint_refined<InRange<1, 4096>\\(\\), short unsigned int>\\(0\\)")
crucible_neg_compile_test(neg_sriov_multicast_mac
    "__builtin_trap\\(\\).* is not a constant expression"
    "fixy::mint_refined<crucible::cog::sriov::IsAssignableVfMac\\(\\), crucible::cog::sriov::MacAddress>\\(crucible::cog::sriov::MacAddress\\{foundation::core::FixedArray<unsigned char, 6>.*\\{1, 0, 0, 0, 0, 1\\}")
crucible_neg_compile_test(neg_sriov_mint_bg_ctx
    "no matching function for call to .mint_sriov_plan\\(fixy::BgDrainCtx"
    "required for the satisfaction of .CtxFitsSrIovMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_sriov_mint_hot_fg_ctx
    "no matching function for call to .mint_sriov_plan\\(const fixy::HotFgCtx&"
    "required for the satisfaction of .CtxFitsSrIovMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_sriov_vf_handle_forged
    ".constexpr crucible::cog::sriov::VfHandle::VfHandle\\(crucible::cog::CogIdentity, crucible::cog::sriov::VfIndex\\). is private within this context"
    "cog/SrIov.h:[0-9]+:[0-9]+: note: declared private here")

# cntp/Pacing.h fq/qdisc verification + SO_MAX_PACING_RATE.
#   * neg_pacing_bbr_pfifo_config: BBR pacing config admits only fq/fq_codel.
#   * neg_pacing_bbr_noqueue_config: an interface with no queue cannot pace.
#   * neg_pacing_raw_rate: socket pacing requires admitted positive rate.
#   * neg_pacing_raw_config_ensure: fq verification requires tagged qdisc config.
#   * neg_pacing_foreign_tag: a config under the public source tag is no
#     declared qdisc config.
#   * neg_pacing_key_outside_mint: only the door of the mint writes the key of
#     the tag of a config.
crucible_neg_compile_test(neg_pacing_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::QdiscConfig>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::declared::Pacing>. requested")
crucible_neg_compile_test(neg_pacing_key_outside_mint
  ".constexpr crucible::cntp::detail::QdiscKey::QdiscKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_pacing_bbr_pfifo_config
  "no matching function for call to .mint_bbr_qdisc_config<crucible::cntp::Qdisc::Pfifo>\\(crucible::cntp::NicInterfaceName&\\)."
  "required for the satisfaction of .BbrCompatibleQdisc<Required>. .with Required = crucible::cntp::Qdisc::Pfifo.")
crucible_neg_compile_test(neg_pacing_bbr_noqueue_config
  "no matching function for call to .mint_bbr_qdisc_config<crucible::cntp::Qdisc::Noqueue>\\(crucible::cntp::NicInterfaceName&\\)."
  "required for the satisfaction of .BbrCompatibleQdisc<Required>. .with Required = crucible::cntp::Qdisc::Noqueue.")
crucible_neg_compile_test(neg_pacing_raw_rate
  "no matching function for call to .set_socket_pacing_rate\\(fixy::TestRunnerCtx&, crucible::cntp::SocketFd&, long long unsigned int\\)."
  "cannot convert .1000000. \\(type .long long unsigned int.\\) to type .crucible::cntp::PositivePacingRate.")
crucible_neg_compile_test(neg_pacing_raw_config_ensure
  "no matching function for call to .ensure_fq_active\\(fixy::TestRunnerCtx&, crucible::cntp::QdiscConfig&\\)."
  "cannot convert .raw. \\(type .crucible::cntp::QdiscConfig.\\) to type .crucible::cntp::DeclaredQdiscConfig.")

# cntp/PathSwap.h: the application-level move of a flow to a new path.
#   * neg_path_swap_raw_plan_begin: a swap starts only from a tagged plan.
#   * neg_path_swap_plan_raw_path_id: the plan mint takes admitted path ids.
#   * neg_path_swap_plan_direct: the plan mint is the only door to a plan.
#   * neg_path_swap_plan_swapped_paths: the plan mint takes the old path and
#     the new path in two roles, so the two cannot swap.
#   * neg_path_swap_transition_swapped_states: the step check takes the state
#     that a step leaves and the state that it enters in two roles.
#   * neg_path_swap_raw_now: a door of the swapper takes the time of the call
#     as a count of nanoseconds, not as a raw integer.
#   * neg_path_swap_mint_bg_ctx: the swapper mint needs a context that owns Init.
#   * neg_path_swapper_direct: the swapper mint is the only door to a swapper.
#   * neg_path_swap_commit_fg_ctx, neg_path_swap_begin_init_ctx: a transition
#     needs a context that owns Bg.
#   * neg_path_swap_begin_drain_ctx: a transition waits on the gate of the
#     swapper, so it needs a context that owns Block.
#   * neg_path_swap_plan_read_hot_ctx: a read of the plan waits on the same
#     gate, so it needs a context that owns Block.
#   * neg_path_swap_commit_non_session_resource,
#     neg_path_swap_commit_pointer_resource: the new resource is a
#     SessionResource.
#   * neg_path_swap_commit_result_dropped: the Result of a commit holds the
#     new handle or the handle of the old path, so no caller drops it.
#   * neg_path_swap_event_at_raw_index: the read of an event takes its
#     sequence number, not a raw slot index.
#   * neg_path_swap_event_flow_from_path: an event holds its flow as a flow
#     id, so a path id cannot stand for it.
crucible_neg_compile_test(neg_path_swap_raw_plan_begin
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::begin_swap.fixy::BgLoadCtx&, crucible::cntp::PathSwapPlan&, crucible::cntp::SwapNanoseconds.."
  "cannot convert .raw. .type .crucible::cntp::PathSwapPlan.. to type .const crucible::cntp::DeclaredPathSwapPlan&.")
crucible_neg_compile_test(neg_path_swap_plan_raw_path_id
  "invalid initialization of reference of type .const crucible::cntp::OldPathId&."
  "from expression of type .uint64_t. .aka .long unsigned int..")
crucible_neg_compile_test(neg_path_swap_plan_direct
  ".constexpr crucible::cntp::PathSwapPlan::PathSwapPlan.crucible::cntp::PositiveFlowId, const crucible::cntp::OldPathId&, const crucible::cntp::NewPathId&, crucible::cntp::PositiveSwapTimeout.. is private within this context"
  "PathSwap.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_path_swap_plan_swapped_paths
  "invalid initialization of reference of type .const crucible::cntp::OldPathId&."
  "from expression of type .const crucible::cntp::NewPathId.")
crucible_neg_compile_test(neg_path_swap_transition_swapped_states
  "invalid initialization of reference of type .const crucible::cntp::SwapFromState&."
  "from expression of type .const crucible::cntp::SwapToState.")
crucible_neg_compile_test(neg_path_swap_raw_now
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::receiver_accepts_bidir.fixy::BgLoadCtx&, const uint64_t&.."
  "cannot convert .now_us. .type .const uint64_t. .aka .const long unsigned int... to type .crucible::cntp::SwapNanoseconds.")
crucible_neg_compile_test(neg_path_swap_event_at_raw_index
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::event_at.fixy::BgLoadCtx&, const uint64_t&.."
  "cannot convert .slot. .type .const uint64_t. .aka .const long unsigned int... to type .crucible::cntp::SwapSequence.")
crucible_neg_compile_test(neg_path_swap_event_flow_from_path
  "could not convert .path. from .Refinement<.*crucible::cntp::SwapPathKind"
  "to .Refinement<.*crucible::cntp::SwapFlowKind")
crucible_neg_compile_test(neg_path_swap_mint_bg_ctx
  "no matching function for call to .mint_path_swapper.fixy::BgDrainCtx&.."
  "required for the satisfaction of .CtxFitsPathSwapMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >.")
crucible_neg_compile_test(neg_path_swapper_direct
  ".constexpr crucible::cntp::PathSwapper<MaxEvents>::PathSwapper.. .with long unsigned int MaxEvents = 8.. is private within this context"
  "PathSwap.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_path_swap_commit_fg_ctx
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::commit_sender.fixy::HotFgCtx&"
  "required for the satisfaction of .CtxFitsPathSwapTransition<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
crucible_neg_compile_test(neg_path_swap_begin_init_ctx
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::begin_swap.fixy::ColdInitCtx&"
  "required for the satisfaction of .CtxFitsPathSwapTransition<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >.")
crucible_neg_compile_test(neg_path_swap_begin_drain_ctx
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::begin_swap.fixy::BgDrainCtx&"
  "required for the satisfaction of .CtxMayBlock<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >.")
crucible_neg_compile_test(neg_path_swap_plan_read_hot_ctx
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::plan.fixy::HotFgCtx&."
  "required for the satisfaction of .CtxFitsPathSwapRead<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
crucible_neg_compile_test(neg_path_swap_commit_non_session_resource
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::commit_sender.fixy::BgLoadCtx&"
  "required for the satisfaction of .PathSwapSessionResource<NewResource>. .with NewResource = Wire&.")
crucible_neg_compile_test(neg_path_swap_commit_pointer_resource
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::commit_sender.fixy::BgLoadCtx&"
  "required for the satisfaction of .PathSwapSessionResource<NewResource>. .with NewResource = PointerWire.")
crucible_neg_compile_test(neg_path_swap_commit_old_path_owes_its_close
  "no matching function for call to .crucible::cntp::PathSwapper<[^>]*>::commit_sender.fixy::BgLoadCtx&"
  "EndsWithNoConsumer<OldResource>")
crucible_neg_compile_test(neg_path_swap_commit_result_dropped
  "the code discards a temporary linear sum, so its payload can drop"
  "main: temporary .foundation::core::Result<fixy::session::SessionHandle<fixy::session::Send<int, fixy::session::End>, Wire.*crucible::cntp::SwapRefused<")

# ─── topology::CongestionTelemetry and its worker ────────────────────
#
#   * neg_congestion_telemetry_raw_fd_harvest — a live harvest takes an
#     admitted SocketFd, not a raw int.
#   * neg_congestion_telemetry_raw_state_aggregate — aggregation takes
#     samples tagged as coming from TCP_INFO, not raw CongestionSample.
#   * neg_congestion_telemetry_worker_fg_record — recording is background
#     work, so the foreground hot-path context is refused.
#   * neg_congestion_telemetry_worker_poll_bg_drain_ctx — a poll reads
#     sockets, so a drain context with no IO fails the socket option half.
#   * neg_congestion_telemetry_worker_poll_init_load_ctx — a poll is
#     background work, so a startup context fails the background half.
#   * neg_congestion_telemetry_worker_mint_bg_ctx — only an Init-row
#     context mints the worker.
#   * neg_congestion_telemetry_worker_mint_non_ctx — an int in the context
#     slot is refused by the IsCtx constraint.
#   * neg_congestion_telemetry_worker_direct_construct — the worker's
#     constructor is private, so the mint is the only door.
crucible_neg_compile_test(neg_congestion_telemetry_raw_fd_harvest
  "no matching function for call to .harvest_socket\\(fixy::TestRunnerCtx&, int\\)."
  "cannot convert .3. \\(type .int.\\) to type .crucible::cntp::SocketFd.")
crucible_neg_compile_test(neg_congestion_telemetry_raw_state_aggregate
  "could not convert .foundation::core::RunReadVerbs<foundation::core::FixedArray<crucible::topology::CongestionSample, 1>, .*>::view\\(samples\\)."
  "to .View<const fixy::Tagged<crucible::topology::CongestionSample, fixy::tags::source::TcpInfo>,")
crucible_neg_compile_test(neg_congestion_telemetry_worker_fg_record
  "no matching function for call to .crucible::topology::CongestionTelemetryWorker<1, 1>::record_link\\(const foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >&"
  "required for the satisfaction of .CtxFitsCongestionTelemetryHarvest<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_congestion_telemetry_worker_poll_bg_drain_ctx
  "no matching function for call to .crucible::topology::CongestionTelemetryWorker<1, 1>::poll_link\\(fixy::BgDrainCtx&, "
  "required for the satisfaction of .CtxFitsSocketOption<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]"
  "required for the satisfaction of .CtxFitsCongestionTelemetryPoll<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, ")
crucible_neg_compile_test(neg_congestion_telemetry_worker_poll_init_load_ctx
  "no matching function for call to .crucible::topology::CongestionTelemetryWorker<1, 1>::poll_link\\(fixy::InitLoadCtx&, "
  "required for the satisfaction of .CtxFitsCongestionTelemetryHarvest<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init, "
  "required for the satisfaction of .CtxFitsCongestionTelemetryPoll<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init, ")
crucible_neg_compile_test(neg_congestion_telemetry_worker_mint_bg_ctx
  "no matching function for call to .mint_congestion_telemetry_worker<1, 1>\\(fixy::BgDrainCtx&\\)"
  "required for the satisfaction of .CtxFitsCongestionTelemetryStart<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_congestion_telemetry_worker_mint_non_ctx
  "no matching function for call to .mint_congestion_telemetry_worker<1, 1>\\(int\\)"
  "required for the satisfaction of .IsCtx<Ctx>. \\[with Ctx = int\\]")
crucible_neg_compile_test(neg_congestion_telemetry_worker_direct_construct
  "is private within this context"
  "CongestionTelemetryWorker<MaxLinks, MaxFlows>::CongestionTelemetryWorker\\(\\) \\[with long unsigned int MaxLinks = 1; long unsigned int MaxFlows = 1\\]")

# cntp/IncastControl.h incast mitigation substrate.
#   * neg_incast_raw_fd_configure: socket tuning requires admitted SocketFd.
#   * neg_incast_raw_config_configure: socket tuning requires tagged config.
#   * neg_incast_credit_fg_ctx: credit mutation is Bg-row work.
#   * neg_incast_foreign_tag: a config under the public source tag is no
#     declared config.
#   * neg_incast_key_outside_mint: only the door of the mints of a config
#     writes the key of its tag.
#   * neg_incast_dctcp_cross_datacenter: the DCTCP preset refuses a link
#     across datacenters.
#   * neg_incast_dctcp_public_internet: the DCTCP preset refuses a public
#     link.
#   * neg_incast_config_raw_cc_selection: a config takes a checked choice of
#     congestion control, not a selection built by hand.
#   * neg_incast_config_raw_zero_rto: a config takes a refined timeout, not a
#     raw zero.
crucible_neg_compile_test(neg_incast_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::IncastConfig>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::declared::Incast>. requested")
crucible_neg_compile_test(neg_incast_key_outside_mint
  ".constexpr crucible::cntp::detail::IncastKey::IncastKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_incast_raw_fd_configure
  "no matching function for call to .crucible::cntp::IncastController<1>::configure_socket\\(fixy::InitLoadCtx&, int,"
  "cannot convert .3. \\(type .int.\\) to type .crucible::cntp::SocketFd.")
crucible_neg_compile_test(neg_incast_raw_config_configure
  "no matching function for call to .crucible::cntp::IncastController<1>::configure_socket\\(fixy::InitLoadCtx&, crucible::cntp::SocketFd&, crucible::cntp::IncastConfig\\)."
  "\\(type .crucible::cntp::IncastConfig.\\) to type .crucible::cntp::DeclaredIncastConfig.")
crucible_neg_compile_test(neg_incast_credit_fg_ctx
  "constraints.*not satisfied"
    "CtxFitsIncastCredit|Bg")
crucible_neg_compile_test(neg_incast_dctcp_cross_datacenter
  "no matching function for call to .mint_dctcp_incast_config<crucible::cntp::LinkClass::CrossDatacenter>\\(\\)."
  "required for the satisfaction of .CcCompatible<crucible::cntp::CcAlgorithm::Dctcp, Link>. \\[with Link = crucible::cntp::LinkClass::CrossDatacenter\\]")
crucible_neg_compile_test(neg_incast_dctcp_public_internet
  "no matching function for call to .mint_dctcp_incast_config<crucible::cntp::LinkClass::PublicInternet>\\(\\)."
  "required for the satisfaction of .CcCompatible<crucible::cntp::CcAlgorithm::Dctcp, Link>. \\[with Link = crucible::cntp::LinkClass::PublicInternet\\]")
crucible_neg_compile_test(neg_incast_config_raw_cc_selection
  "could not convert .foundation::core::some<const crucible::cntp::CcSelection&>\\(selection\\). from .Option<crucible::cntp::CcSelection>."
  "to .Option<fixy::Tagged<crucible::cntp::CcSelection, crucible::cntp::declared::CcChoice>>.")
crucible_neg_compile_test(neg_incast_config_raw_zero_rto
  "could not convert .0. from .unsigned int. to .crucible::cntp::PositiveRtoMinUsec."
  "fixy::Refinement<fixy::IsPositive\\(\\), unsigned int, false>")

# cntp/RoceConfig.h.  Each fixture names the call that fails and the
# reason, so a fixture that fails for another reason does not pass.
#   * neg_roce_zero_pfc_mask: a config selects at least one PFC priority.
#   * neg_roce_dscp_above_max: a DSCP is a 6-bit value.
#   * neg_roce_raw_config_apply: the apply path takes a config from the mint.
#   * neg_roce_config_wrong_source: a config of another source is refused.
#   * neg_roce_foreign_tag: a config under the public source tag, with PFC
#     off, is no declared config.
#   * neg_roce_key_outside_mint: only the door of the mint writes the key of
#     the tag of a config.
#   * neg_roce_pause_counters_without_block: the counter read needs Block.
#   * neg_roce_pause_counters_hot_ctx: the hot context reads no counter.
crucible_neg_compile_test(neg_roce_zero_pfc_mask
  "no matching function for call to .mint_roce_config<0, 26>\\(crucible::cntp::NicInterfaceName&\\)."
  "required for the satisfaction of .ValidPfcPriorityMask<PfcPriorities>. \\[with PfcPriorities = 0\\]")
crucible_neg_compile_test(neg_roce_dscp_above_max
  "no matching function for call to .mint_roce_config<8, 64>\\(crucible::cntp::NicInterfaceName&\\)."
  "required for the satisfaction of .ValidRoceDscp<Dscp>. \\[with Dscp = 64\\]")
crucible_neg_compile_test(neg_roce_raw_config_apply
  "invalid initialization of reference of type .const crucible::cntp::DeclaredRoceConfig&. .* from expression of type .crucible::cntp::RoceConfig."
  "in passing argument 1 of .constexpr foundation::core::Result<foundation::core::Unit, crucible::cntp::RoceError> crucible::cntp::apply_roce_config\\(const DeclaredRoceConfig&\\).")
crucible_neg_compile_test(neg_roce_config_wrong_source
  "invalid initialization of reference of type .const crucible::cntp::DeclaredRoceConfig&. .* from expression of type .fixy::Tagged<crucible::cntp::RoceConfig, fixy::tags::source::External>."
  "in passing argument 1 of .constexpr foundation::core::Result<foundation::core::Unit, crucible::cntp::RoceError> crucible::cntp::apply_roce_config\\(const DeclaredRoceConfig&\\).")
crucible_neg_compile_test(neg_roce_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::RoceConfig>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::declared::Roce>. requested")
crucible_neg_compile_test(neg_roce_key_outside_mint
  ".constexpr crucible::cntp::detail::RoceKey::RoceKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_roce_pause_counters_without_block
  "no matching function for call to .query_pfc_pause_counters\\(fixy::ColdInitCtx&, crucible::cntp::NicInterfaceName&\\)."
  "required for the satisfaction of .CtxFitsFileMint<Ctx, fixy::atom::fs::mode<fixy::fs::open_mode::ReadOnly> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >\\]")
crucible_neg_compile_test(neg_roce_pause_counters_hot_ctx
  "no matching function for call to .query_pfc_pause_counters\\(foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >, crucible::cntp::NicInterfaceName&\\)."
  "required for the satisfaction of .CtxFitsFileMint<Ctx, fixy::atom::fs::mode<fixy::fs::open_mode::ReadOnly> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")

# cntp/_wip/GpuDirect.h, the GPUDirect RDMA and Storage scaffold.  Each
# fixture names the call that fails and the reason.
#   * neg_gpu_direct_null_address: a GPU virtual address is not null.
#   * neg_gpu_direct_zero_bytes: a region or a transfer covers a byte.
#   * neg_gpu_direct_raw_plan_register: a registration takes a declared
#     plan.
#   * neg_gpu_direct_mint_bg_ctx, neg_gpu_direct_mint_hot_ctx: a region
#     plan is minted at initialization.
#   * neg_gpu_direct_storage_bg_ctx, neg_gpu_direct_storage_hot_ctx: a
#     storage plan is minted at initialization.
#   * neg_gpu_direct_register_is_a_stub: no driver registers a region, and
#     each call of the registration sees its CRUCIBLE_STUB deprecation.
#   * neg_gpu_direct_foreign_tag: a plan under the public source tag is no
#     declared plan.
#   * neg_gpu_direct_key_outside_mint: only the door of the two mints of a
#     plan writes the key of its tag.
crucible_neg_compile_test(neg_gpu_direct_null_address
  "in .constexpr. expansion of .fixy::mint_refined<IsNonZero\\(\\), long unsigned int>\\(0\\)."
  "__builtin_trap\\(\\). is not a constant expression")
crucible_neg_compile_test(neg_gpu_direct_zero_bytes
  "in .constexpr. expansion of .fixy::mint_refined<IsPositive\\(\\), foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int> >\\(foundation::core::Quantity<foundation::core::unit::Byte, long unsigned int>\\(0\\)\\)."
  "__builtin_trap\\(\\). is not a constant expression")
crucible_neg_compile_test(neg_gpu_direct_raw_plan_register
  "could not convert .plan. from .const crucible::cntp::_wip::gpu_direct::GpuDirectMrPlan. to .crucible::cntp::_wip::gpu_direct::DeclaredGpuDirectMrPlan."
  "aka .fixy::Tagged<crucible::cntp::_wip::gpu_direct::GpuDirectMrPlan, crucible::cntp::_wip::gpu_direct::declared::GpuDirect>.")
crucible_neg_compile_test(neg_gpu_direct_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],crucible::cntp::_wip::gpu_direct::wip_source::GpuDirect>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::_wip::gpu_direct::declared::GpuDirect>. requested")
crucible_neg_compile_test(neg_gpu_direct_key_outside_mint
  ".constexpr crucible::cntp::_wip::gpu_direct::detail::GpuDirectKey::GpuDirectKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_gpu_direct_mint_bg_ctx
  "no matching function for call to .mint_gpu_direct_mr_plan\\(fixy::BgDrainCtx&, crucible::cog::CogIdentity&, crucible::cog::GpuTargetCaps&, "
  "required for the satisfaction of .CtxFitsGpuDirectMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_gpu_direct_mint_hot_ctx
  "no matching function for call to .mint_gpu_direct_mr_plan\\(const fixy::HotFgCtx&, crucible::cog::CogIdentity&, crucible::cog::GpuTargetCaps&, "
  "required for the satisfaction of .CtxFitsGpuDirectMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_gpu_direct_storage_bg_ctx
  "no matching function for call to .mint_gpu_direct_storage_plan\\(fixy::BgDrainCtx&, crucible::cog::CogIdentity&, crucible::cog::GpuTargetCaps&, "
  "required for the satisfaction of .CtxFitsGpuDirectMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_gpu_direct_storage_hot_ctx
  "no matching function for call to .mint_gpu_direct_storage_plan\\(const fixy::HotFgCtx&, crucible::cog::CogIdentity&, crucible::cog::GpuTargetCaps&, "
  "required for the satisfaction of .CtxFitsGpuDirectMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_gpu_direct_register_is_a_stub
  "crucible::cntp::_wip::gpu_direct::register_gpu_memory\\(DeclaredGpuDirectMrPlan\\). is deprecated: CRUCIBLE_STUB: no driver registers the region"
  "\\[-Werror=deprecated-declarations\\]")

# cntp/_wip/Sharp.h, the in-network reduction scaffold.  Each fixture names
# the call that fails and the reason.
#   * neg_sharp_zero_participants: a fabric plan has a participant.
#   * neg_sharp_raw_plan_dispatch: a dispatch takes a declared plan.
#   * neg_sharp_foreign_tag: a dispatch under the public source tag is no
#     declared dispatch.
#   * neg_sharp_key_outside_mint: only the door of the mints of SHARP writes
#     the key of its tag.
#   * neg_sharp_strict_recipe_concept, neg_sharp_non_commutative_recipe:
#     the recipe laws refuse a recipe with a fixed order and one that does
#     not commute.
#   * neg_sharp_mint_bg_ctx, neg_sharp_mint_hot_ctx: a fabric plan is
#     minted at initialization.
#   * neg_sharp_context_bg_ctx, neg_sharp_context_hot_ctx: a SHARP context
#     is minted at initialization.
#   * neg_sharp_dispatch_init_ctx, neg_sharp_dispatch_hot_ctx: an
#     all-reduce is background work.
#   * neg_sharp_dispatch_is_a_stub: no switch reduces, and each call of the
#     free dispatch sees its CRUCIBLE_STUB deprecation.
crucible_neg_compile_test(neg_sharp_zero_participants
  "in .constexpr. expansion of .fixy::mint_refined<IsPositive\\(\\), short unsigned int>\\(0\\)."
  "__builtin_trap\\(\\). is not a constant expression")
crucible_neg_compile_test(neg_sharp_raw_plan_dispatch
  "no matching function for call to .dispatch_sharp_allreduce\\(foundation::core::View<const float, 1>, .*const crucible::cntp::_wip::sharp::SharpFabricPlan&\\)."
  "cannot convert .plan. \\(type .const crucible::cntp::_wip::sharp::SharpFabricPlan.\\) to type .crucible::cntp::_wip::sharp::DeclaredSharpFabricPlan. \\{aka .fixy::Tagged<crucible::cntp::_wip::sharp::SharpFabricPlan, crucible::cntp::_wip::sharp::declared::Sharp>.\\}")
crucible_neg_compile_test(neg_sharp_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],crucible::cntp::_wip::sharp::wip_source::Sharp>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::_wip::sharp::declared::Sharp>. requested")
crucible_neg_compile_test(neg_sharp_key_outside_mint
  ".constexpr crucible::cntp::_wip::sharp::detail::SharpKey::SharpKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_sharp_strict_recipe_concept
  "no matching function for call to .sharp_recipe_laws<StrictRecipe>\\(\\)."
  "the expression .\\(Recipe::determinism\\) != crucible::ReductionDeterminism::BITEXACT_STRICT \\[with Recipe = StrictRecipe\\]. evaluated to .false.")
crucible_neg_compile_test(neg_sharp_non_commutative_recipe
  "no matching function for call to .sharp_recipe_laws<NonCommutativeRecipe>\\(\\)."
  "the expression .Recipe::commutative \\[with Recipe = NonCommutativeRecipe\\]. evaluated to .false.")
crucible_neg_compile_test(neg_sharp_mint_bg_ctx
  "no matching function for call to .mint_sharp_fabric_plan\\(fixy::BgDrainCtx&, crucible::cog::CogIdentity&, crucible::cog::NvSwitchTargetCaps&, "
  "required for the satisfaction of .CtxFitsSharpMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_sharp_mint_hot_ctx
  "no matching function for call to .mint_sharp_fabric_plan\\(const fixy::HotFgCtx&, crucible::cog::CogIdentity&, crucible::cog::NvSwitchTargetCaps&, "
  "required for the satisfaction of .CtxFitsSharpMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_sharp_context_bg_ctx
  "no matching function for call to .mint_sharp_context\\(fixy::BgDrainCtx&, fixy::Tagged<crucible::cntp::_wip::sharp::SharpFabricPlan, crucible::cntp::_wip::sharp::declared::Sharp>&\\)."
  "required for the satisfaction of .CtxFitsSharpMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_sharp_context_hot_ctx
  "no matching function for call to .mint_sharp_context\\(const fixy::HotFgCtx&, fixy::Tagged<crucible::cntp::_wip::sharp::SharpFabricPlan, crucible::cntp::_wip::sharp::declared::Sharp>&\\)."
  "required for the satisfaction of .CtxFitsSharpMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_sharp_dispatch_init_ctx
  "no matching function for call to .crucible::cntp::_wip::sharp::SharpReducer::allreduce_via_sharp\\(fixy::ColdInitCtx&, "
  "required for the satisfaction of .CtxFitsSharpDispatch<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >\\]")
crucible_neg_compile_test(neg_sharp_dispatch_hot_ctx
  "no matching function for call to .crucible::cntp::_wip::sharp::SharpReducer::allreduce_via_sharp\\(const fixy::HotFgCtx&, "
  "required for the satisfaction of .CtxFitsSharpDispatch<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_sharp_dispatch_is_a_stub
  "crucible::cntp::_wip::sharp::dispatch_sharp_allreduce\\(foundation::core::View<const float>, foundation::core::ViewMut<float, Brand, Extent>, const crucible::NumericalRecipe&, SharpRecipeLaws, DeclaredSharpFabricPlan\\) \\[with Brand = .*\\]. is deprecated: CRUCIBLE_STUB: no switch reduces"
  "\\[-Werror=deprecated-declarations\\]")

# cntp/Tcam.h, the hardware ACL and flow-rule substrate.
#   * neg_tcam_zero_entry_count: a table capacity is at least one entry.
#   * neg_tcam_static_table_zero: the in-process table holds a slot.
#   * neg_tcam_table_plan_default: a table plan comes only from its mint.
#   * neg_tcam_raw_rule_add: add_rule takes a declared rule.
#   * neg_tcam_rule_foreign_tag: a rule under the public source tag is no
#     declared rule.
#   * neg_tcam_rule_key_outside_mint: only the door of declare_tcam_rule
#     writes the key of the tag of a rule.
#   * neg_tcam_rule_handle_copy: an installed rule handle is linear.
#   * neg_tcam_rule_handle_forge / neg_tcam_rule_handle_mint_linear: only
#     the rule table builds a rule handle.
#   * neg_tcam_mint_bg_ctx / neg_tcam_mint_gpu_caps: the mint gate asks for
#     the initialization row and for a target that carries a TCAM.
crucible_neg_compile_test(neg_tcam_zero_entry_count
  "in .constexpr. expansion of .fixy::mint_refined<InRange<1, 65536>\\(\\), unsigned int>\\(0\\)."
  ".__builtin_trap\\(\\). is not a constant expression")
crucible_neg_compile_test(neg_tcam_static_table_zero
  "template constraint failure for .template<unsigned int MaxRules, class Generation>  requires \\(UnsignedInteger<Generation>\\) && \\(TcamTableShape<MaxRules>\\) class crucible::cntp::tcam::TcamRules."
  "required for the satisfaction of .TcamTableShape<MaxRules>. .with MaxRules = 0.")
crucible_neg_compile_test(neg_tcam_table_plan_default
  "no matching function for call to .fixy::Tagged<crucible::cntp::tcam::TcamTablePlan, fixy::tags::source::TcamTable>::Tagged\\(<brace-enclosed initializer list>\\)."
  "required for the satisfaction of .default_initializable<T>. .with T = crucible::cntp::tcam::TcamTablePlan."
  "no matching function for call to .crucible::cntp::tcam::TcamTablePlan::TcamTablePlan\\(\\).")
crucible_neg_compile_test(neg_tcam_raw_rule_add
  "cannot convert .crucible::cntp::tcam::TcamFlowRule. to .crucible::cntp::tcam::DeclaredTcamFlowRule."
  "initializing argument 1 of .constexpr foundation::core::Result<fixy::Qtt<foundation::algebra::lattices::QttGrade\\{1, 1\\}, crucible::cntp::tcam::TcamRuleHandle>, crucible::cntp::tcam::TcamError> crucible::cntp::tcam::TcamRules<MaxRules, Generation>::add_rule\\(")
crucible_neg_compile_test(neg_tcam_rule_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::TcamFlowRule>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::tcam::declared::TcamRule>. requested")
crucible_neg_compile_test(neg_tcam_rule_key_outside_mint
  ".constexpr crucible::cntp::tcam::detail::TcamRuleKey::TcamRuleKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_tcam_rule_handle_copy
  "use of deleted function .fixy::Qtt<Grade, T>::Qtt\\(const fixy::Qtt<Grade, T>&\\) .with auto Grade = foundation::algebra::lattices::QttGrade\\{1, 1\\}. T = crucible::cntp::tcam::TcamRuleHandle.."
  "Linear<T> and Affine<T> are move-only. use std::move or drop\\(\\)")
crucible_neg_compile_test(neg_tcam_rule_handle_forge
  "error: .constexpr crucible::cntp::tcam::TcamRuleHandle::TcamRuleHandle\\(foundation::core::Identity, crucible::cog::Uuid, crucible::cntp::tcam::TcamRuleId, uint64_t, uint64_t\\). is private within this context"
  "include/crucible/cntp/Tcam.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_tcam_rule_handle_mint_linear
  "no matching function for call to .mint_linear<crucible::cntp::tcam::TcamRuleHandle>\\(foundation::core::Identity, crucible::cog::Uuid, fixy::Refinement<fixy::IsNonZero\\(\\), long unsigned int, false>, uint32_t, uint32_t\\)."
  ".crucible::cntp::tcam::TcamRuleHandle. is not constructible from .foundation::core::Identity, crucible::cog::Uuid, fixy::Refinement<fixy::IsNonZero\\(\\), long unsigned int, false>, unsigned int, unsigned int., because"
  "TcamRuleHandle::TcamRuleHandle\\(foundation::core::Identity, crucible::cog::Uuid, crucible::cntp::tcam::TcamRuleId, uint64_t, uint64_t\\). is private within this context")
crucible_neg_compile_test(neg_tcam_mint_bg_ctx
  "no matching function for call to .mint_tcam_table\\(fixy::BgDrainCtx&, crucible::cog::CogIdentity&, crucible::cog::NicPortTargetCaps&, "
  "required for the satisfaction of .CtxAdmits<Ctx, foundation::effects::Row<foundation::effects::Effect::Init> >. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, "
  "required for the satisfaction of .CtxFitsTcamMint<Ctx, Caps>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, ")
crucible_neg_compile_test(neg_tcam_mint_gpu_caps
  "no matching function for call to .mint_tcam_table\\(fixy::ColdInitCtx&, crucible::cog::CogIdentity&, crucible::cog::GpuTargetCaps, "
  "required for the satisfaction of .TcamTargetCaps<Caps>. .with Caps = crucible::cog::GpuTargetCaps."
  "required for the satisfaction of .CtxFitsTcamMint<Ctx, Caps>. .with Ctx = foundation::effects::Ctx<foundation::effects::Init, ")

# cntp/MtlsTransport.h mutual-TLS federation policy substrate.
#   * neg_mtls_tls12_config: TLS 1.2 cannot mint a declared mTLS config.
#   * neg_mtls_legacy_cipher_config: RSA/3DES cannot enter the cipher set.
#   * neg_mtls_raw_config_connect: runtime connect requires tagged policy.
#   * neg_mtls_foreign_tag: a fingerprint under the public source tag is no
#     checked fingerprint.
#   * neg_mtls_key_outside_mint: only the door of the mints of mTLS writes
#     the key of its tag.
crucible_neg_compile_test(neg_mtls_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::Mtls>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::declared::Mtls>. requested")
crucible_neg_compile_test(neg_mtls_key_outside_mint
  ".constexpr crucible::cntp::detail::MtlsKey::MtlsKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_mtls_tls12_config
  "no matching function for call to .mint_mtls_config<crucible::cntp::TlsVersion::V12>"
  "required for the satisfaction of .SupportedMtlsVersion<MinVersion>. .with MinVersion = crucible::cntp::TlsVersion::V12.")
crucible_neg_compile_test(neg_mtls_legacy_cipher_config
  "no matching function for call to .mint_mtls_config<crucible::cntp::TlsVersion::V13, crucible::cntp::MtlsCipherSuite::LegacyRsa3desSha,"
  "required for the satisfaction of .ApprovedMtlsCipherSuite<Primary>. .with Primary = crucible::cntp::MtlsCipherSuite::LegacyRsa3desSha.")
crucible_neg_compile_test(neg_mtls_raw_config_connect
  "invalid initialization of reference of type .const crucible::cntp::DeclaredMtlsConfig&."
  ".aka .const fixy::Tagged<crucible::cntp::MtlsConfig, crucible::cntp::declared::Mtls>&.. from expression of type .crucible::cntp::MtlsConfig.")

# cntp/Backpressure.h and cntp/BackpressureRuntime.h.  Each fixture names
# the call that fails and the reason, so a fixture that fails for another
# reason does not pass.
#   * neg_backpressure_raw_admission_decision: a decision crosses a
#     boundary only through a controller.
#   * neg_backpressure_foreign_tag: a decision under the public source tag
#     is no declared decision.
#   * neg_backpressure_key_outside_controller: only a controller writes the
#     key of the tag of a decision.
#   * neg_backpressure_invalid_resource_kind: a pressure names a resource
#     from the catalog.
#   * neg_backpressure_pressure_kind_past_catalog: a pressure does not name
#     the kind one past the catalog.
#   * neg_backpressure_limit_kind_unset_byte: a limit names a resource from
#     the catalog.
#   * neg_backpressure_limit_kind_past_catalog: a limit does not name the
#     kind one past the catalog.
#   * neg_backpressure_raw_pressure_kind: no constructor names the resource
#     around the mint.
#   * neg_backpressure_hot_ctx_credit: the hot context cannot start a flow.
#   * neg_backpressure_start_without_block: the start gate is a block.
#   * neg_backpressure_controller_bg_mint: a controller is built at
#     initialization.
#   * neg_backpressure_controller_hot_accept: the hot context cannot ask
#     for an admission.
crucible_neg_compile_test(neg_backpressure_raw_admission_decision
  "conversion from .const crucible::cntp::AdmissionDecision. to non-scalar type .crucible::cntp::DeclaredAdmissionDecision."
  "fixy::Tagged<crucible::cntp::AdmissionDecision, crucible::cntp::declared::Admission>")
crucible_neg_compile_test(neg_backpressure_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::AdmissionDecision>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::declared::Admission>. requested")
crucible_neg_compile_test(neg_backpressure_key_outside_controller
  ".constexpr crucible::cntp::detail::AdmissionKey::AdmissionKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_backpressure_invalid_resource_kind
  "no matching function for call to .mint_resource_pressure<bogus>\\(int\\)."
  "required for the satisfaction of .IsResourceKind<Kind>. \\[with Kind = \\(foundation::effects::ResourceKind\\)255\\]")
crucible_neg_compile_test(neg_backpressure_pressure_kind_past_catalog
  "no matching function for call to .mint_resource_pressure<past_catalog>\\(unsigned int\\)."
  "required for the satisfaction of .IsResourceKind<Kind>. \\[with Kind = \\(foundation::effects::ResourceKind\\)23\\]")
crucible_neg_compile_test(neg_backpressure_limit_kind_unset_byte
  "no matching function for call to .mint_resource_limit<unset>\\(unsigned int\\)."
  "required for the satisfaction of .IsResourceKind<Kind>. \\[with Kind = \\(foundation::effects::ResourceKind\\)255\\]")
crucible_neg_compile_test(neg_backpressure_limit_kind_past_catalog
  "no matching function for call to .mint_resource_limit<past_catalog>\\(unsigned int\\)."
  "required for the satisfaction of .IsResourceKind<Kind>. \\[with Kind = \\(foundation::effects::ResourceKind\\)23\\]")
crucible_neg_compile_test(neg_backpressure_raw_pressure_kind
  "crucible::cntp::ResourcePressure::ResourcePressure\\(foundation::effects::ResourceKind, crucible::cntp::ResourcePressurePpm\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_backpressure_hot_ctx_credit
  "no matching function for call to .crucible::cntp::CreditFlowControl<1>::start_flow\\(foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "required for the satisfaction of .CtxFitsBackpressureRuntime<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_backpressure_start_without_block
  "no matching function for call to .crucible::cntp::CreditFlowControl<1>::start_flow\\(fixy::BgDrainCtx&"
  "required for the satisfaction of .CtxMayBlock<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_backpressure_controller_bg_mint
  "no matching function for call to .mint_admission_controller<2, 2>\\(fixy::BgLoadCtx&\\)."
  "required for the satisfaction of .CtxFitsBackpressureMint<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div> >\\]")
crucible_neg_compile_test(neg_backpressure_controller_hot_accept
  "no matching function for call to .crucible::cntp::AdmissionController<2, 2>::try_accept_connection\\(foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "required for the satisfaction of .CtxFitsBackpressureRuntime<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")

# cntp/ConnectionPool.h and cntp/ConnectionPoolRuntime.h: the pool of
# established connections.
#   * neg_connection_pool_raw_event: a pool event carries the keyed tag of a
#     pool.
#   * neg_connection_pool_event_foreign_tag: an event under the public source
#     tag is no declared event.
#   * neg_connection_pool_event_key_outside_pool: only a pool writes the key
#     of the tag of an event.
#   * neg_connection_pool_invalid_transport: the connection mint takes an
#     enumerated transport class.
#   * neg_connection_direct: the connection mint is the only door.
#   * neg_connection_pool_mint_bg_ctx: the pool mint needs a context that owns
#     Init.
#   * neg_connection_pool_direct: the pool mint is the only door.
#   * neg_connection_pool_hot_ctx_lease, neg_connection_pool_drain_ctx_lease:
#     a lease needs a context that owns Bg or Test, and Block for the gate.
#   * neg_connection_pool_lease_rewrite: a lease cannot rewrite its connection.
#   * neg_connection_pool_lease_storing_body, neg_connection_pool_lease_borrow_result:
#     a lease lives only in the frame of with_lease, so a body that stores or
#     gives a borrow of the connection is refused.
crucible_neg_compile_test(neg_connection_pool_raw_event
  "could not convert .raw. from .crucible::cntp::PoolEvent. to .crucible::cntp::DeclaredPoolEvent. .aka .fixy::Tagged<crucible::cntp::PoolEvent, crucible::cntp::declared::Pool>.."
  "Tagged.h:[0-9]+:[0-9]+: note: explicit conversion function was not considered")
crucible_neg_compile_test(neg_connection_pool_event_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::ConnectionPool>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::cntp::declared::Pool>. requested")
crucible_neg_compile_test(neg_connection_pool_event_key_outside_pool
  ".constexpr crucible::cntp::detail::PoolEventKey::PoolEventKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_connection_pool_invalid_transport
  "no matching function for call to .mint_connection<.crucible::cntp::TransportClass.255>"
  "required for the satisfaction of .PoolTransportClass<T>. .with T = .crucible::cntp::TransportClass.255.")
crucible_neg_compile_test(neg_connection_direct
  "no matching function for call to .mint_linear<crucible::cntp::Connection<crucible::cntp::TransportClass::Tcp> >"
  ".constexpr crucible::cntp::Connection<T>::Connection.crucible::cntp::SocketFd, crucible::cog::Uuid, crucible::cntp::PositiveConnectionId. .with crucible::cntp::TransportClass T = crucible::cntp::TransportClass::Tcp.* is private within this context")
crucible_neg_compile_test(neg_connection_pool_mint_bg_ctx
  "no matching function for call to .mint_connection_pool<crucible::cntp::TransportClass::Tcp, 1, 1>.fixy::BgLoadCtx&.."
  "required for the satisfaction of .CtxFitsConnectionPoolMint<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div> >.")
crucible_neg_compile_test(neg_connection_pool_direct
  ".constexpr crucible::cntp::ConnectionPool<T, MaxRemotes, MaxPerRemote, MaxEvents>::ConnectionPool.crucible::cntp::PoolConfig. .with crucible::cntp::TransportClass T = crucible::cntp::TransportClass::Tcp.* is private within this context"
  "ConnectionPoolRuntime.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_connection_pool_hot_ctx_lease
  "no matching function for call to .crucible::cntp::ConnectionPool<crucible::cntp::TransportClass::Tcp, 1, 1[^>]*>::with_lease.fixy::HotFgCtx&"
  "required for the satisfaction of .CtxFitsConnectionPoolRuntime<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.")
crucible_neg_compile_test(neg_connection_pool_drain_ctx_lease
  "no matching function for call to .crucible::cntp::ConnectionPool<crucible::cntp::TransportClass::Tcp, 1, 1[^>]*>::with_lease.fixy::BgDrainCtx&"
  "required for the satisfaction of .CtxMayBlock<Ctx>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >.")
crucible_neg_compile_test(neg_connection_pool_lease_rewrite
  "passing .const crucible::cntp::Connection<crucible::cntp::TransportClass::Tcp>. as .this. argument discards qualifiers"
  "in call to .constexpr crucible::cntp::Connection<crucible::cntp::TransportClass::Tcp>& crucible::cntp::Connection<crucible::cntp::TransportClass::Tcp>::operator=.const crucible::cntp::Connection<crucible::cntp::TransportClass::Tcp>&..")
crucible_neg_compile_test(neg_connection_pool_lease_storing_body
  "use of deleted function .void crucible::cntp::ConnectionPool<T, MaxRemotes, MaxPerRemote, MaxEvents>::with_lease"
  "a body of a frame door stores no borrow outside the frame: capture a View or a Ref by value or by a const reference")
crucible_neg_compile_test(neg_connection_pool_lease_borrow_result
  "use of deleted function .void crucible::cntp::ConnectionPool<T, MaxRemotes, MaxPerRemote, MaxEvents>::with_lease"
  "the result of a body of a lease leaves the lease, so it holds no reference and no address: give a plain value")

# cntp/Integrity.h end-to-end xxHash64 verification.
#   * neg_integrity_raw_payload_as_verified: raw bytes cannot satisfy the
#     IntegrityVerified provenance lane.
#   * neg_integrity_cross_tag_verified: External is not IntegrityVerified.
#   * neg_integrity_raw_hash_field: hash field requires refined non-zero
#     IntegrityHash admission.
#   * neg_integrity_non_contiguous_wrap: payloads must be byte-contiguous.
crucible_neg_compile_test(neg_integrity_raw_payload_as_verified
  "could not convert .payload. from .Payload. .aka .foundation::core::FixedArray<std::byte, 8>.."
  "to .crucible::cntp::IntegrityVerifiedPayload<foundation::core::FixedArray<std::byte, 8> >.")
crucible_neg_compile_test(neg_integrity_cross_tag_verified
  "could not convert .std::move<fixy::Tagged<.*fixy::tags::source::External>&>\\(external\\). from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::External>."
  "to .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::IntegrityVerified>.")
crucible_neg_compile_test(neg_integrity_raw_hash_field
  "could not convert .1. from .int. to .crucible::cntp::IntegrityHash."
  ".aka .fixy::Refinement<fixy::IsNonZero\\(\\), long unsigned int, false>.")
crucible_neg_compile_test(neg_integrity_non_contiguous_wrap
  "no matching function for call to .wrap\\(NotWireBytes\\)."
  "required for the satisfaction of .ByteContiguousPayload<Payload>. .with Payload = NotWireBytes.")

# cntp/GossipMulticast.h, the XDP multicast plan of the gossip of the mesh.
#   * neg_gossip_multicast_mint_bg_ctx: only a context that owns Init mints a
#     plan.
#   * neg_gossip_multicast_raw_plan: the XDP program comes from a declared
#     plan, not from a raw spec.
#   * neg_gossip_multicast_raw_topic: a neighbor joins a declared topic, not
#     a raw topic key.
#   * neg_gossip_multicast_zero_neighbors: the shape of the plan refuses a
#     list of zero neighbors.
#   * neg_gossip_multicast_foreign_tag: a topic key under the public source
#     tag is no declared topic.
#   * neg_gossip_multicast_key_outside_mint: only a mint of the header writes
#     the key of its tag.
crucible_neg_compile_test(neg_gossip_multicast_foreign_tag
    "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::GossipMulticast>. to non-scalar type"
    "Tagged<\\[\\.\\.\\.\\],crucible::cntp::declared::GossipMulticast>. requested")
crucible_neg_compile_test(neg_gossip_multicast_key_outside_mint
    ".constexpr crucible::cntp::detail::GossipMulticastKey::GossipMulticastKey\\(\\). is private within this context"
    "declared private here")
crucible_neg_compile_test(neg_gossip_multicast_mint_bg_ctx
    "no matching function for call to .mint_gossip_multicast_plan<4, 4>\\(fixy::BgDrainCtx&"
    "required for the satisfaction of .CtxFitsGossipMulticastMint<Ctx, MaxTopics, MaxNeighbors>. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_gossip_multicast_raw_plan
    "invalid initialization of reference of type .const crucible::cntp::DeclaredGossipMulticastPlan&."
    "from expression of type .const crucible::cntp::GossipMulticastSpec.")
crucible_neg_compile_test(neg_gossip_multicast_raw_topic
    "cannot convert .const crucible::cntp::GossipTopicKey. to .const crucible::cntp::DeclaredGossipTopic&."
    "fixy::Tagged<crucible::cntp::GossipTopicKey, crucible::cntp::declared::GossipMulticast>")
crucible_neg_compile_test(neg_gossip_multicast_zero_neighbors
    "no matching function for call to .mint_gossip_multicast_plan<4, 0>"
    "required for the satisfaction of .GossipNeighborShape<MaxNeighbors>. .with MaxNeighbors = 0.")

# cntp/Fec.h GF(256) systematic Reed-Solomon primitive.
#   * neg_fec_zero_k / neg_fec_zero_m: shard counts must be positive.
#   * neg_fec_shape_over_256: GF(2^8) limits K+M to 256 coordinates.
#   * neg_fec_mint_test_context: the mint is Init-only.
#   * neg_fec_encode_non_contiguous_owned: owned FEC input must be a
#     Linear byte-contiguous buffer.
#   The codec is in the target namespace of foundation/Platform.h, so each
#   text that names it accepts each target name.
crucible_neg_compile_test(neg_fec_zero_k
  "template constraint failure for .template<unsigned char K, unsigned char M>  requires  ReedSolomonShape<K, M> class crucible::cntp::target_[a-z0-9]+::ReedSolomon."
  "the expression .K > 0 .with K = 0.. evaluated to .false.")
crucible_neg_compile_test(neg_fec_zero_m
  "template constraint failure for .template<unsigned char K, unsigned char M>  requires  ReedSolomonShape<K, M> class crucible::cntp::target_[a-z0-9]+::ReedSolomon."
  "the expression .M > 0 .with M = 0.. evaluated to .false.")
crucible_neg_compile_test(neg_fec_shape_over_256
  "template constraint failure for .template<unsigned char K, unsigned char M>  requires  ReedSolomonShape<K, M> class crucible::cntp::target_[a-z0-9]+::ReedSolomon."
  "the expression .static_cast<unsigned int>\\(K\\) \\+ static_cast<unsigned int>\\(M\\) <= 256 .with K = 255. M = 2.. evaluated to .false.")
crucible_neg_compile_test(neg_fec_mint_test_context
  "could not convert|no matching function|cannot convert"
    "effects::Test|effects::Init")
crucible_neg_compile_test(neg_fec_encode_non_contiguous_owned
  "no matching function for call to .crucible::cntp::target_[a-z0-9]+::ReedSolomon<4, 2>::encode_owned"
  "required for the satisfaction of .ByteContiguousBuffer<Input>. .with Input = NotWireBytes.")

# cntp/Fountain.h, the deterministic LT fountain codec.
#   * neg_fountain_zero_symbols / neg_fountain_zero_symbol_bytes: each
#     shape dimension of a codec is positive.
#   * neg_fountain_mint_test_context / neg_fountain_decoder_mint_bg_ctx:
#     the mint gate asks for the initialization row.
#   * neg_fountain_encoder_mint_zero_symbols /
#     neg_fountain_decoder_mint_short_equations: the mint gate also holds
#     the shape.
#   * neg_fountain_raw_seed: a repair choice takes a DetSafe Philox key.
#   * neg_fountain_encode_non_contiguous_owned: an owned payload is a
#     Linear byte-contiguous buffer.
#   The codecs are in the target namespace of foundation/Platform.h, so each
#   text that names a codec accepts each target name.
crucible_neg_compile_test(neg_fountain_zero_symbols
  "template constraint failure for .template<long unsigned int SourceSymbols, long unsigned int SymbolBytes, class Algorithm>  requires \\(FountainShape<SourceSymbols, SymbolBytes, SourceSymbols>\\) && \\(FountainAlgorithm<Algorithm>\\) class crucible::cntp::target_[a-z0-9]+::FountainEncoder."
  "required for the satisfaction of .FountainShape<SourceSymbols, SymbolBytes, SourceSymbols>. .with SourceSymbols = 0. SymbolBytes = 16.")
crucible_neg_compile_test(neg_fountain_zero_symbol_bytes
  "template constraint failure for .template<long unsigned int SourceSymbols, long unsigned int SymbolBytes, class Algorithm>  requires \\(FountainShape<SourceSymbols, SymbolBytes, SourceSymbols>\\) && \\(FountainAlgorithm<Algorithm>\\) class crucible::cntp::target_[a-z0-9]+::FountainEncoder."
  "required for the satisfaction of .FountainShape<SourceSymbols, SymbolBytes, SourceSymbols>. .with SourceSymbols = 4. SymbolBytes = 0.")
crucible_neg_compile_test(neg_fountain_mint_test_context
  "no matching function for call to .mint_fountain_encoder<4, 16>\\(fixy::TestRunnerCtx&\\)."
  "required for the satisfaction of .CtxAdmits<Ctx, foundation::effects::Row<foundation::effects::Effect::Init> >. .with Ctx = foundation::effects::Ctx<foundation::effects::Test, "
  "required for the satisfaction of .CtxFitsFountainMint<Ctx, SourceSymbols, SymbolBytes, SourceSymbols, Algorithm>. ")
crucible_neg_compile_test(neg_fountain_encoder_mint_zero_symbols
  "no matching function for call to .mint_fountain_encoder<0, 16>\\(fixy::ColdInitCtx&\\)."
  "required for the satisfaction of .FountainShape<SourceSymbols, SymbolBytes, MaxEquations>. .with SourceSymbols = 0. SymbolBytes = 16. MaxEquations = 0."
  "required for the satisfaction of .CtxFitsFountainMint<Ctx, SourceSymbols, SymbolBytes, SourceSymbols, Algorithm>. ")
crucible_neg_compile_test(neg_fountain_decoder_mint_bg_ctx
  "no matching function for call to .mint_fountain_decoder<8, 16>\\(fixy::BgDrainCtx&\\)."
  "required for the satisfaction of .CtxAdmits<Ctx, foundation::effects::Row<foundation::effects::Effect::Init> >. .with Ctx = foundation::effects::Ctx<foundation::effects::Bg, "
  "required for the satisfaction of .CtxFitsFountainMint<Ctx, SourceSymbols, SymbolBytes, MaxEquations, Algorithm>. ")
crucible_neg_compile_test(neg_fountain_decoder_mint_short_equations
  "no matching function for call to .mint_fountain_decoder<8, 16, 7>\\(fixy::ColdInitCtx&\\)."
  "required for the satisfaction of .FountainShape<SourceSymbols, SymbolBytes, MaxEquations>. .with SourceSymbols = 8. SymbolBytes = 16. MaxEquations = 7."
  "required for the satisfaction of .CtxFitsFountainMint<Ctx, SourceSymbols, SymbolBytes, MaxEquations, Algorithm>. ")
crucible_neg_compile_test(neg_fountain_raw_seed
  "cannot convert .long long unsigned int. to .crucible::cntp::FountainSeed."
  "initializing argument 2 of .foundation::core::Result<foundation::core::Unit, crucible::cntp::FountainError> crucible::cntp::target_[a-z0-9]+::FountainEncoder<SourceSymbols, SymbolBytes, Algorithm>::start_encoding\\(foundation::core::View<const std::byte>, crucible::cntp::FountainSeed\\)")
crucible_neg_compile_test(neg_fountain_encode_non_contiguous_owned
  "no matching function for call to .crucible::cntp::target_[a-z0-9]+::FountainEncoder<4, 16, crucible::cntp::LtFountain>::encode_owned\\("
  "required for the satisfaction of .ByteContiguousBuffer<Input>. .with Input = NotWireBytes.")

# compute_storage_nbytes* accepts
# ExternalTensorMeta = Tagged<const TensorMeta&, source::External>.
# Two HS14 fixtures cover the provenance gate's two directions:
#   * neg_storage_nbytes_raw_tensor_meta — raw TensorMeta cannot bind
#     implicitly to the explicit Tagged boundary.
#   * neg_storage_nbytes_cross_tag — Tagged<const TensorMeta&,
#     source::Sanitized> cannot pass as source::External.
crucible_neg_compile_test(neg_storage_nbytes_raw_tensor_meta
  "could not convert .meta. from .crucible::TensorMeta. to .crucible::ExternalTensorMeta."
  ".aka .fixy::Tagged<const crucible::TensorMeta&, fixy::tags::source::External>.")
crucible_neg_compile_test(neg_storage_nbytes_cross_tag
  "could not convert .sanitized. from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::Sanitized>."
  "to .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::External>.")

# The deterministic storage-byte
# projections return DetSafe<Pure, Saturated<uint64_t>>.  Raw
# Saturated slots and differently pinned DetSafe slots cannot consume
# the result without an explicit unwrap / retag decision.
crucible_neg_compile_test(neg_storage_nbytes_det_raw_saturated
  "conversion from .fixy::DetSafe<foundation::algebra::lattices::DetSafeTier::Pure, foundation::core::Saturated<long unsigned int> >."
  "to non-scalar type .foundation::core::Saturated<long unsigned int>. requested")
crucible_neg_compile_test(neg_storage_nbytes_det_cross_tier
  "conversion from .Graded<\\[\\.\\.\\.\\],At<foundation::algebra::lattices::DetSafeTier::Pure>,\\[\\.\\.\\.\\],\\[\\.\\.\\.\\]>."
  "to non-scalar type .Graded<\\[\\.\\.\\.\\],At<foundation::algebra::lattices::DetSafeTier::MonotonicClockRead>,\\[\\.\\.\\.\\],\\[\\.\\.\\.\\]>. requested")

# ─── Non-zero head invariant ──────────────────────────────────────
#
# ValidCipherHead is fixy::Refined<fixy::non_zero, ContentHash>.
# ContentHash{0} is the structural sentinel for "no commit yet".  A head
# at zero corrupts the log invariant (a step with hash 0 looks the same
# as "before the first commit"), breaks the binary search of
# hash_at_step(), and loses the federation round-trip key for that step.
#
# Two fixtures (HS14) build a ValidCipherHead from a zero hash, and
# mint_refined refuses each one at compile time:
#   * neg_cipher_head_zero_literal: the explicit literal
#     ContentHash{uint64_t{0}}
#   * neg_cipher_head_default_construct: a default-constructed
#     ContentHash{}, which a caller gets when it does not set a local.
#
# The two failure modes have the same bytes (raw == 0) and different
# causes in the source, so each one has its fixture.
#
# The precondition of Cipher::record_event checks the same invariant at
# run time.  A caller that passes a bare ContentHash, and not a
# ValidCipherHead, meets that check.
crucible_neg_compile_test(neg_cipher_head_zero_literal
  "__builtin_trap... is not a constant expression"
  "in .constexpr. expansion of .fixy::mint_refined<IsNonZero.., crucible::ContentHash>.crucible::ContentHash.0..")
crucible_neg_compile_test(neg_cipher_head_default_construct
  "__builtin_trap... is not a constant expression"
  "in .constexpr. expansion of .fixy::mint_refined<IsNonZero.., crucible::ContentHash>.empty..")

# ─── ValidMerkleRoot neg-compile tests ──────────────────────────────
#
# ValidMerkleRoot is the fixy Refined<non_zero, MerkleHash> and gates the
# parameter to Tx::commit (defense-in-depth alongside the
# computed_merkle_hash() accessor).  MerkleHash{0} is the
# structural sentinel for "subtree never built" — committing it
# would (1) corrupt tx_log's step-by-merkle invariant (a fresh
# Transaction's merkle_root field is also MerkleHash{}), (2) collide
# with TERMINAL leaves in dag_diff equality short-circuits, and (3)
# propagate as a no-op replay key into federation round-trip flows.
#
# Two fixtures, distinct mismatch classes:
#   * neg_merkle_root_zero_literal — explicit-literal mismatch
#     (= MerkleHash{uint64_t{0}}).  Catches drift where a caller
#     hand-spells a zero MerkleHash literal.
#   * neg_merkle_root_default_construct — NSDMI-default wide miss
#     (= MerkleHash{}).  Catches the realistic mode: a freshly
#     allocated RegionNode whose merkle_hash is default-zero and
#     hasn't yet been populated by recompute_merkle.
#
# Defense-in-depth: the runtime precondition is_non_zero(merkle_root)
# inside Tx::commit is retained — ValidMerkleRoot catches the value
# at the call site at compile-time via the typed alias path; the
# precondition catches it at runtime if a caller bypasses the typed
# path.
crucible_neg_compile_test(neg_merkle_root_zero_literal
  "__builtin_trap.*is not a constant expression"
  "mint_refined<IsNonZero\\(\\), crucible::MerkleHash>\\(crucible::MerkleHash\\(0\\)\\)")
crucible_neg_compile_test(neg_merkle_root_default_construct
  "__builtin_trap.*is not a constant expression"
  "mint_refined<IsNonZero\\(\\), crucible::MerkleHash>\\(crucible::MerkleHash\\(\\)\\)")

# ─── ValidContentHash neg-compile tests ─────────────────────────────
#
# ValidContentHash is the fixy Refined<non_zero, ContentHash>, declared
# in MerkleDag.h beside ValidMerkleRoot.  ContentHash{0} is the
# structural sentinel for "this region was never folded by
# compute_content_hash" — empty regions legitimately carry it
# (make_region with num_ops==0), but it is never a valid
# cache-publish / federation / merkle-fold key.  Three accessors
# now route through the typed alias instead of inline spellings of
# Refined<non_zero, ContentHash>:
#   * RegionNode::computed_content_hash (MerkleDag.h)
#   * LoopNode::computed_body_content_hash (MerkleDag.h)
#   * TraceGraph::computed_content_hash (TraceGraph.h)
#
# Two fixtures, mirroring the ValidMerkleRoot pair (the predicate
# non_zero is the same; only the strong-hash family differs):
#   * neg_content_hash_zero_literal — explicit-literal mismatch
#     (= ContentHash{uint64_t{0}}).  Catches caller-typed-zero drift.
#   * neg_content_hash_default_construct — NSDMI-default wide miss
#     (= ContentHash{}).  Catches the realistic mode: a freshly
#     allocated RegionNode / TraceGraph whose content_hash field is
#     default-zero and hasn't yet been populated by the streaming
#     fold.
#
# Defense-in-depth: each accessor's CRUCIBLE_PRE(decide::is_non_zero(...))
# runtime gate is retained.  ValidContentHash catches the value at
# the construction call; the precondition catches it at the accessor
# body's entry.  Both layers must reject for the type-level
# invariant and the runtime path to disagree.
crucible_neg_compile_test(neg_content_hash_zero_literal
  "__builtin_trap.*is not a constant expression"
  "mint_refined<IsNonZero\\(\\), crucible::ContentHash>\\(crucible::ContentHash\\(0\\)\\)")
crucible_neg_compile_test(neg_content_hash_default_construct
  "__builtin_trap.*is not a constant expression"
  "mint_refined<IsNonZero\\(\\), crucible::ContentHash>\\(crucible::ContentHash\\(\\)\\)")

# A fold of a content hash takes a FoldableRecipeHash or a FoldableNumericsHash
# (crucible/NumericalRecipe.h), which only compute_recipe_hash and
# compute_numerics_hash make.  A recipe that no door hashed and a bare hash of
# the numerics do not reach a fold, so a fold never folds zero or the marker.
crucible_neg_compile_test(neg_content_hash_fold_of_an_unhashed_recipe
  "no matching function for call to .compute_content_hash\\(.*const crucible::NumericalRecipe&\\)"
  "neg_content_hash_fold_of_an_unhashed_recipe\\.cpp:17:[0-9]+: error:")
crucible_neg_compile_test(neg_content_hash_fold_of_a_bare_numerics_hash
  "no matching function for call to .compute_content_hash\\(.*crucible::NumericsHash\\)"
  "neg_content_hash_fold_of_a_bare_numerics_hash\\.cpp:15:[0-9]+: error:")

# The live slot of TransactionLog is
# fixy::Tagged<Option<Ref<Transaction>>, source::Ring>: a Ref into the inline
# slots of the ring, valid for the life of the log.
#   * neg_active_tx_ptr_raw_assignment: an untagged slot does not convert,
#     because the constructor from the value is private.
#   * neg_active_tx_ptr_cross_source_assignment: a slot under the Arena tag
#     does not convert, because no retag edge joins the two tags.
crucible_neg_compile_test(neg_active_tx_ptr_raw_assignment
  "neg_active_tx_ptr_raw_assignment.cpp:29:26: error: conversion from .const TxLink. .aka .const foundation::core::Option<foundation::core::Ref<crucible::FakeTransaction> >.. to non-scalar type"
  "\\{aka .fixy::Tagged<foundation::core::Option<foundation::core::Ref<crucible::FakeTransaction> >, fixy::tags::source::Ring>.\\} requested")
crucible_neg_compile_test(neg_active_tx_ptr_cross_source_assignment
  "neg_active_tx_ptr_cross_source_assignment.cpp:29:20: error: conversion from"
  ".Tagged<\\[\\.\\.\\.\\],fixy::tags::source::Arena>. to non-scalar type .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::Ring>. requested")

# A region under the tag source::Vigil is a
# `fixy::Tagged<Option<Ref<const RegionNode>>, tags::source::Vigil>`: a region
# that the background worker of the Vigil published.  One fixture per mismatch
# class:
#   * neg_active_region_ptr_raw_assignment: an untagged region cannot take
#     the tag, because only mint_tagged writes a provenance (bypass).
#   * neg_active_region_ptr_cross_source_assignment: a region tagged Arena
#     cannot become one tagged Vigil, because no retag edge joins the two
#     sources (laundering).
crucible_neg_compile_test(neg_active_region_ptr_raw_assignment
  "conversion from .const RegionLink. .aka .const foundation::core::Option<foundation::core::Ref<const crucible::FakeRegionNode> >.. to non-scalar type .ActiveRegionLink."
  "fixy::Tagged<foundation::core::Option<foundation::core::Ref<const crucible::FakeRegionNode> >, fixy::tags::source::Vigil>")
crucible_neg_compile_test(neg_active_region_ptr_cross_source_assignment
  "conversion from .Tagged<\\[...\\],fixy::tags::source::Arena>. to non-scalar type .Tagged<\\[...\\],fixy::tags::source::Vigil>. requested"
  "neg_active_region_ptr_cross_source_assignment.cpp:37")

# BackgroundThread::device_capability holds a DeviceCapability,
# fixy::Tagged<uint64_t, tags::source::Meridian>.  The tag says that the
# startup calibration pass measured the value on real silicon.
#   * neg_device_capability_raw_assignment: a raw uint64_t does not
#     convert, because the constructor from the value is explicit and
#     private (bypass).
#   * neg_device_capability_cross_source_assignment: a value under
#     tags::source::Calibrated does not convert, because no retag edge
#     joins the two tags (laundering).
crucible_neg_compile_test(neg_device_capability_raw_assignment
  "neg_device_capability_raw_assignment.cpp:23:18: error: no match for .operator=. \\(operand types are .crucible::BackgroundThread::DeviceCapability. \\{aka .fixy::Tagged<long unsigned int, fixy::tags::source::Meridian>.\\} and .uint64_t."
  "no known conversion for argument 1 from .uint64_t. \\{aka .long unsigned int.\\} to .const fixy::Tagged<long unsigned int, fixy::tags::source::Meridian>&.")
crucible_neg_compile_test(neg_device_capability_cross_source_assignment
  "neg_device_capability_cross_source_assignment.cpp:25:18: error: no match for .operator=. \\(operand types are .crucible::BackgroundThread::DeviceCapability. \\{aka .fixy::Tagged<long unsigned int, fixy::tags::source::Meridian>.\\} and .fixy::Tagged<long unsigned int, fixy::tags::source::Calibrated>.\\)"
  "no known conversion for argument 1 from .fixy::Tagged<long unsigned int, fixy::tags::source::Calibrated>. to .const fixy::Tagged<long unsigned int, fixy::tags::source::Meridian>&.")

# A pointer to the ops of a region under the tag source::RegionOps.
#   * neg_region_ops_ptr_raw_assignment: a raw pointer does not convert,
#     because the constructor from the value is private.
#   * neg_region_ops_ptr_cross_source_assignment: a pointer under the Arena
#     tag does not convert, because no retag edge joins the two tags.
crucible_neg_compile_test(neg_region_ops_ptr_raw_assignment
  "neg_region_ops_ptr_raw_assignment.cpp:31:20: error: conversion from .const crucible::FakeTraceEntry\\*. to non-scalar type"
  "\\{aka .fixy::Tagged<const crucible::FakeTraceEntry\\*, fixy::tags::source::RegionOps>.\\} requested")
crucible_neg_compile_test(neg_region_ops_ptr_cross_source_assignment
  "neg_region_ops_ptr_cross_source_assignment.cpp:28:26: error: conversion from"
  ".Tagged<\\[\\.\\.\\.\\],fixy::tags::source::Arena>. to non-scalar type .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::RegionOps>. requested")

# ─── CostModel refinements and context gate ──────────────────────────
#
# ValidRegsPerThread, ValidWarpSize and ValidUtilization are fixy::Refined
# over named predicates, and the checked mint is the only door to each.
# Two fixtures pin each predicate.  The first regex says that the
# precondition of the mint failed.  The second names the mint, its
# predicate and the refused value.
#   * regs_per_thread: 256, one above the ceiling of 255, and 65535, the
#     largest uint16_t.  validate_config also compares the count with the
#     ceiling of the part, which can be below 255.
#   * warp_size: 33, not a power of two, and 256, a power of two above the
#     ceiling of 128.
#   * utilization: 1.5 and -0.5, one on each side of [0, 1].  The formulas
#     keep the ratio in range, so the mint never fires on a valid input.
crucible_neg_compile_test(neg_costmodel_regs_per_thread_overflow
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<255>\\(\\), short unsigned int>\\(256\\)")
crucible_neg_compile_test(neg_costmodel_regs_per_thread_max_uint16
  "__builtin_trap.*is not a constant expression"
  "mint_refined<BoundedAbove<255>\\(\\), short unsigned int>\\(\\(\\(short unsigned int\\)foundation::core::max_of<short unsigned int>\\)\\)")
crucible_neg_compile_test(neg_costmodel_warp_size_not_power_of_two
  "__builtin_trap.*is not a constant expression"
  "mint_refined<refined_algebra::AllOf<IsPowerOfTwo\\(\\), BoundedAbove<128>\\(\\)>\\(\\), short unsigned int>\\(33\\)")
crucible_neg_compile_test(neg_costmodel_warp_size_too_large
  "__builtin_trap.*is not a constant expression"
  "mint_refined<refined_algebra::AllOf<IsPowerOfTwo\\(\\), BoundedAbove<128>\\(\\)>\\(\\), short unsigned int>\\(256\\)")
crucible_neg_compile_test(neg_costmodel_utilization_above_one
  "__builtin_trap.*is not a constant expression"
  "mint_refined<InRange<0.0f, 1.0e\\+0f>\\(\\), float>\\(1.5e\\+0f\\)")
crucible_neg_compile_test(neg_costmodel_utilization_negative
  "__builtin_trap.*is not a constant expression"
  "mint_refined<InRange<0.0f, 1.0e\\+0f>\\(\\), float>\\(-5.0e-1f\\)")

# The evaluators are pure arithmetic over values the caller owns, and
# CtxFitsCostModel admits only a context whose row is empty.  Each fixture
# calls one evaluator with a context that claims one effect.  The first
# regex names the refused call and the context.  The second says that the
# gate failed, and the third names the refused row.
crucible_neg_compile_test(neg_costmodel_wave_efficiency_io_row
  "no matching function for call to .wave_efficiency\\(const foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::IO> >&"
  "required for the satisfaction of .CtxFitsCostModel<Ctx>."
  "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) \\[with R1 = foundation::effects::Row<foundation::effects::Effect::IO>. R2 = foundation::effects::Row<>\\]. evaluated to .false.")
crucible_neg_compile_test(neg_costmodel_sm_occupancy_alloc_row
  "no matching function for call to .sm_occupancy\\(const foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Alloc> >&"
  "required for the satisfaction of .CtxFitsCostModel<Ctx>."
  "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) \\[with R1 = foundation::effects::Row<foundation::effects::Effect::Alloc>. R2 = foundation::effects::Row<>\\]. evaluated to .false.")
crucible_neg_compile_test(neg_costmodel_evaluate_cost_bg_row
  "no matching function for call to .evaluate_cost\\(const foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >&"
  "required for the satisfaction of .CtxFitsCostModel<Ctx>."
  "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) \\[with R1 = foundation::effects::Row<foundation::effects::Effect::Bg>. R2 = foundation::effects::Row<>\\]. evaluated to .false.")
crucible_neg_compile_test(neg_costmodel_fusion_benefit_block_row
  "no matching function for call to .compute_fusion_benefit\\(const foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Block> >&"
  "required for the satisfaction of .CtxFitsCostModel<Ctx>."
  "is_subrow\\(.*\\(\\^\\^ R1, \\^\\^ R2\\) \\[with R1 = foundation::effects::Row<foundation::effects::Effect::Block>. R2 = foundation::effects::Row<>\\]. evaluated to .false.")

# BackgroundThread::RegionReadyCall is a CallRef of a noexcept signature,
# because the callback runs on the publish stage in the middle of a
# publication.  The first fixture shows that a function that is not
# noexcept does not fit the CallRef.  The second shows that RegionReadyCall
# is not the CallRef of the signature without noexcept.
set(BG_CALLBACK_PARAMS "const foundation::effects::Ctx<foundation::effects::ctx_cap::OnThread<foundation::effects::Bg, fixy::concurrent::stage_thread<crucible::MakeRegionStage> >, foundation::effects::Row<[^>]*> >&, const crucible::BackgroundThread::StageProof<crucible::BackgroundThread::PublishTag>&, const crucible::BackgroundThread::PublishedRegion&")
crucible_neg_compile_test(neg_background_thread_callback_throwing_fnptr_rejected
  "no matching function for call to .foundation::core::CallRef<void\\(${BG_CALLBACK_PARAMS}\\) noexcept>::of<.anonymous.::throwing_callback>\\(\\)."
  "..anonymous.::throwing_callback\\(.*\\). is not .noexcept.")
# The context of the publish stage names its thread, so a region callback
# cannot take the bare background source out of it.
crucible_neg_compile_test(neg_make_region_ctx_gives_no_bare_bg
  "invalid initialization of reference of type .const foundation::effects::Bg&. from expression of type .const foundation::effects::ctx_cap::OnThread<foundation::effects::Bg, fixy::concurrent::stage_thread<crucible::MakeRegionStage> >."
  "neg_make_region_ctx_gives_no_bare_bg.cpp:21:[0-9]+: error")
crucible_neg_compile_test(neg_background_thread_callback_type_identity_drift
  "static assertion failed: RegionReadyCall carries noexcept, so it is not the CallRef of the plain signature"
  ".class foundation::core::CallRef<void\\(${BG_CALLBACK_PARAMS}\\) noexcept>. is not the same as .class foundation::core::CallRef<void\\(${BG_CALLBACK_PARAMS}\\)>.")

# Transaction::event_order is a place in the order of the events of its log.
# The place only grows, so no code assigns it.
crucible_neg_compile_test(neg_transaction_event_order_assign
  "neg_transaction_event_order_assign.cpp:[0-9]+:[0-9]+: error: use of deleted function"
  "Monotonic")

# ─── hash_family_of HS14 negative-compile fixtures ────────────────
#   - neg_types_hash_family_unspecialized  (incomplete primary template)
#   - neg_types_hash_family_cross_lane     (Family-A hash ≠ IsFamilyB)
crucible_neg_compile_test(neg_types_hash_family_unspecialized
  "invalid use of incomplete type .struct crucible::hash_family_of<int>."
  "using crucible::hash_family_of_t = typename crucible::hash_family_of::family .with HashT = int.")
crucible_neg_compile_test(neg_types_hash_family_cross_lane
  "static assertion failed"
  "the expression .is_same_v<typename crucible::hash_family_of<[A-Za-z_][A-Za-z0-9_]*>::family, crucible::hash_family::FamilyB> .with HashT = crucible::ContentHash.. evaluated to .false.")

# A forward declaration before the header of a type marks the type in that
# unit only.  -fannotations-on-definition-only (the seventh GCC patch) makes
# its annotation an error, so no unit can mark a type of a header linear or
# give it the annotation authority.
crucible_neg_compile_test(neg_types_forward_declaration_marks_linear
  "annotation on a declaration of .* that is not its definition"
  "annotation on a declaration of .crucible::OpDepth. that is not its definition")
crucible_neg_compile_test(neg_types_forward_declaration_marks_authority
  "annotation on a declaration of .* that is not its definition"
  "annotation on a declaration of .crucible::StorageGeneration. that is not its definition")

# A template parameter of an undeclared type stops the compile on the error of
# the compiler.  The quarantine plugin reads the parameter list of each class
# template, and an internal error of the plugin fails the fixture.
crucible_neg_compile_test(neg_types_broken_template_parameter
  "has not been declared"
  ".UndeclaredKind. has not been declared")

# ─── Philox op_key DetSafe gate neg-compiles (2 fixtures) ───────────
#
# The raw per-op key derivation API is not public.  Production callers
# must route through op_key_det(), carrying DetSafe<Pure> provenance
# until the boundary that explicitly unwraps the key bytes.  One fixture
# names the raw function, the other takes the band as a bare uint64_t.
crucible_neg_compile_test(neg_philox_raw_op_key
  "is not a member of"
  ".op_key. is not a member of .crucible::Philox.")
crucible_neg_compile_test(neg_philox_op_key_det_raw_uint64
  "cannot convert"
  "cannot convert .crucible::Philox::DetSafePureKey.*to .uint64_t.")

# ─── OpaqueLifetime production-call-site neg-compile ──────────────
#
# Load-bearing rejection at the persistence boundary: an
# OpaqueLifetime<PER_REQUEST, T> value rejected by Cipher::
# commit_per_fleet, whose requires-clause demands satisfies<PER_FLEET>.
# Captures the inferlet cross-request leak bug class (PdaState /
# user state declared PER_REQUEST silently flowed to fleet-durable
# cold storage).
crucible_neg_compile_test(neg_opaque_lifetime_per_request_at_per_fleet_fence
  "no matching function for call to .crucible::Cipher::commit_per_fleet."
  "the expression .satisfies_v<W, Scope> .with W = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::DurabilityLattice::At<foundation::algebra::lattices::Lifetime::PER_REQUEST>, foundation::core::Ref<const crucible::RegionNode, crucible::DagArena>, fixy::BandDoor>. Scope = foundation::algebra::lattices::Lifetime::PER_FLEET.. evaluated to .false.")

# The rest of the lifetime to tier refusals.  A request-scoped region
# does not reach the warm tier, which survives a restart, and a
# program-scoped region does not reach the fleet-wide cold tier.  A bare
# pointer and a band of another lattice state no scope, so they reach no
# commit entry point.
crucible_neg_compile_test(neg_opaque_lifetime_per_request_at_per_program_fence
  "no matching function for call to .crucible::Cipher::commit_per_program."
  "the expression .satisfies_v<W, Scope> .with W = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::DurabilityLattice::At<foundation::algebra::lattices::Lifetime::PER_REQUEST>, foundation::core::Ref<const crucible::RegionNode, crucible::DagArena>, fixy::BandDoor>. Scope = foundation::algebra::lattices::Lifetime::PER_PROGRAM.. evaluated to .false.")
crucible_neg_compile_test(neg_opaque_lifetime_per_program_at_per_fleet_fence
  "no matching function for call to .crucible::Cipher::commit_per_fleet."
  "the expression .satisfies_v<W, Scope> .with W = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::DurabilityLattice::At<foundation::algebra::lattices::Lifetime::PER_PROGRAM>, foundation::core::Ref<const crucible::RegionNode, crucible::DagArena>, fixy::BandDoor>. Scope = foundation::algebra::lattices::Lifetime::PER_FLEET.. evaluated to .false.")
crucible_neg_compile_test(neg_cipher_commit_per_request_bare_pointer
  "no matching function for call to .crucible::Cipher::commit_per_request."
  "the expression .is_band_of_v<foundation::algebra::lattices::DurabilityLattice, W> .with W = const crucible::RegionNode... evaluated to .false.")
crucible_neg_compile_test(neg_cipher_commit_per_request_wrong_band
  "no matching function for call to .crucible::Cipher::commit_per_request."
  "the expression .is_band_of_v<foundation::algebra::lattices::DurabilityLattice, W> .with W = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::CipherTierLattice::At<foundation::algebra::lattices::CipherTierTag::Hot>, foundation::core::Ref<const crucible::RegionNode, crucible::DagArena>, fixy::BandDoor>.. evaluated to .false.")
crucible_neg_compile_test(neg_cipher_commit_per_program_bare_pointer
  "no matching function for call to .crucible::Cipher::commit_per_program."
  "the expression .is_band_of_v<foundation::algebra::lattices::DurabilityLattice, W> .with W = const crucible::RegionNode... evaluated to .false.")

# Cipher::content_addressed takes a Ref of the region, so a null pointer
# reaches no payload through it.  The empty payload has its own door.
crucible_neg_compile_test(neg_cipher_content_addressed_null
  "cannot convert .std::nullptr_t. to .foundation::core::Ref<const crucible::RegionNode, crucible::DagArena>."
  "initializing argument 1 of .static crucible::Cipher::ContentAddressedRegionPayload crucible::Cipher::content_addressed.foundation::core::Ref<const crucible::RegionNode, crucible::DagArena>..")

# A NumericalTier below BITEXACT must not reach a consumer that requires
# BITEXACT.  The three fixtures refuse a gap of six tiers (RELAXED), one
# tier (ULP_FP64) and three tiers (ULP_FP16), so the refusal is
# structural along the whole lattice.  The first regex names the tier of
# the value, and the second names the gate of the consumer.
crucible_neg_compile_test(neg_recipe_registry_relaxed_at_bitexact_fence
  "no matching function for call to .bitexact_fence_consumer\\(.*ToleranceLattice::At<foundation::algebra::lattices::Tolerance::RELAXED>, int, fixy::BandDoor>"
  "requires +satisfies_v<W, foundation::algebra::lattices::Tolerance::BITEXACT>")
crucible_neg_compile_test(neg_recipe_registry_fp64_at_bitexact_fence
  "no matching function for call to .bitexact_fence_consumer\\(.*ToleranceLattice::At<foundation::algebra::lattices::Tolerance::ULP_FP64>, int, fixy::BandDoor>"
  "requires +satisfies_v<W, foundation::algebra::lattices::Tolerance::BITEXACT>")
crucible_neg_compile_test(neg_recipe_registry_fp16_at_bitexact_fence
  "no matching function for call to .bitexact_fence_consumer\\(.*ToleranceLattice::At<foundation::algebra::lattices::Tolerance::ULP_FP16>, int, fixy::BandDoor>"
  "requires +satisfies_v<W, foundation::algebra::lattices::Tolerance::BITEXACT>")

# by_name_pinned takes a Tolerance.  A RecipeFamily enumerator in its
# place must fail at the template parameter.  Admission on the two axes
# uses by_name_spec and then fixy::admits.
crucible_neg_compile_test(neg_recipe_registry_pinned_with_family_template_arg
  "no matching function for call to .crucible::RecipeRegistry::by_name_pinned<foundation::algebra::lattices::RecipeFamily::Kahan>"
  "could not convert .foundation::algebra::lattices::RecipeFamily::Kahan. from .foundation::algebra::lattices::RecipeFamily. to .foundation::algebra::lattices::Tolerance.")

# The RecipeSpec of by_name_spec and the NumericalTier of by_name_pinned
# are different types.  The Result of one does not convert to the
# Result of the other, in each direction.
crucible_neg_compile_test(neg_recipe_registry_spec_assigned_to_pinned_expected
  "conversion from .Result<Graded<\\[\\.\\.\\.\\],foundation::algebra::lattices::ProductLattice<foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::ToleranceLattice>, foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::RecipeFamilyLattice> >"
  "to non-scalar type .Result<Graded<\\[\\.\\.\\.\\],foundation::algebra::lattices::ToleranceLattice::At<foundation::algebra::lattices::Tolerance::BITEXACT>")
crucible_neg_compile_test(neg_recipe_registry_pinned_assigned_to_spec_expected
  "conversion from .Result<Graded<\\[\\.\\.\\.\\],foundation::algebra::lattices::ToleranceLattice::At<foundation::algebra::lattices::Tolerance::BITEXACT>"
  "to non-scalar type .Result<Graded<\\[\\.\\.\\.\\],foundation::algebra::lattices::ProductLattice<foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::ToleranceLattice>, foundation::algebra::lattices::DualLattice<foundation::algebra::lattices::RecipeFamilyLattice> >")

# The lookups of the registry are pure projections.  by_name, by_hash,
# entries, the pinned lookups and the spec lookups each refuse a caller
# row that is not empty.  The first regex names the lookup and the row,
# and the second names the Subrow gate that refused the row.
crucible_neg_compile_test(neg_recipe_registry_by_name_io_row
  "no matching function for call to .crucible::RecipeRegistry::by_name\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO> >"
  "Subrow<foundation::effects::row_type_of_t<CtxT>, foundation::effects::Row<> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO> >\\]")
crucible_neg_compile_test(neg_recipe_registry_by_hash_init_row
  "no matching function for call to .crucible::RecipeRegistry::by_hash\\(foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init> >"
  "Subrow<foundation::effects::row_type_of_t<CtxT>, foundation::effects::Row<> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init> >\\]")
crucible_neg_compile_test(neg_recipe_registry_entries_bg_row
  "no matching function for call to .crucible::RecipeRegistry::entries\\(foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >"
  "Subrow<foundation::effects::row_type_of_t<CtxT>, foundation::effects::Row<> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >\\]")
crucible_neg_compile_test(neg_recipe_registry_pinned_alloc_row
  "no matching function for call to .crucible::RecipeRegistry::by_name_pinned<foundation::algebra::lattices::Tolerance::BITEXACT>\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Alloc> >"
  "Subrow<foundation::effects::row_type_of_t<CtxT>, foundation::effects::Row<> >. \\[with .*Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_recipe_registry_spec_block_row
  "no matching function for call to .crucible::RecipeRegistry::by_name_spec\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Block> >"
  "Subrow<foundation::effects::row_type_of_t<CtxT>, foundation::effects::Row<> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Block> >\\]")
# A read with no context, which a gate with a default row admitted.
crucible_neg_compile_test(neg_recipe_registry_by_name_no_context
  "no matching function for call to .crucible::RecipeRegistry::by_name\\("
  "IsCtx")

# entries() gives a View tagged source::JsonRegistry.  A raw View and a
# View with a different tag must not reach a consumer of the entries.
crucible_neg_compile_test(neg_recipe_registry_entries_raw_span
  "could not convert .raw. from .const foundation::core::View<const crucible::RecipeRegistry::Entry, 8>. to .crucible::RecipeRegistry::Entries."
  "fixy::Tagged<foundation::core::View<const crucible::RecipeRegistry::Entry, 8>, fixy::tags::source::JsonRegistry>")
crucible_neg_compile_test(neg_recipe_registry_entries_cross_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::External>."
  "to non-scalar type .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::JsonRegistry>. requested")

# Entry::scalar_values of TraceRing is fixy::FixedArray<int64_t, 5>.  Two
# fixtures hold its two gates:
#   * neg_tracering_scalar_values_at_oob: at() refuses the constant index 5,
#     which converts to no Index<5>.
#   * neg_tracering_scalar_values_list_wrong_arity: the list constructor
#     refuses six values for five slots.
crucible_neg_compile_test(neg_tracering_scalar_values_at_oob
  "no matching function for call to .foundation::core::FixedArray<long int, 5>::at\\(foundation::core::StaticIndex<5>\\)."
  "no known conversion for argument 1 from .foundation::core::StaticIndex<5>. to .foundation::core::Index<5>.")
crucible_neg_compile_test(neg_tracering_scalar_values_list_wrong_arity
  "no matching function for call to .foundation::core::FixedArray<long int, 5>::FixedArray\\(<brace-enclosed initializer list>\\)."
  "candidate expects 5 arguments, 6 provided")

# The stop of a park of the ring is a part of the park, so a stop that can keep a View has a
# refused twin whose reason begins with the cure.
crucible_neg_compile_test(neg_tracering_park_consumer_stop_holds_a_view
  "use of deleted function .static void crucible::TraceRing::park_consumer\\("
  "give the stop a name and pass it as std::as_const\\(stop\\)")

# The reservation of a slot of TraceRing is private to the append doors of the
# ring, so each room test and its commit stay in one door.  Two fixtures hold
# the two gates:
#   * neg_tracering_reservation_named: a caller names the type Reservation.
#   * neg_tracering_try_reserve_called: a caller calls try_reserve_.
crucible_neg_compile_test(neg_tracering_reservation_named
  ".class crucible::TraceRing::Reservation. is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_tracering_try_reserve_called
  ".static foundation::core::Option<crucible::TraceRing::Reservation> crucible::TraceRing::try_reserve_\\(Producer&\\). is private within this context"
  "declared private here")

# The ring takes only what passed the trust ladder.
#   * neg_tracering_try_record_raw_entry: the record door gets a raw entry.
#   * neg_tracering_try_append_raw_entry: the append door gets a raw entry.
crucible_neg_compile_test(neg_tracering_try_record_raw_entry
  "invalid initialization of reference of type .const crucible::ValidatedOp&. from expression of type .const crucible::TraceRing::Entry."
  "in passing argument 3 of .crucible::RecordAnswer crucible::try_record\\(TraceRing::Producer&, MetaLog::Producer&, const ValidatedOp&")
crucible_neg_compile_test(neg_tracering_try_append_raw_entry
  "use of deleted function .static void crucible::TraceRing::try_append\\(Producer&, const Entry&"
  "the ring takes only an entry that passed the trust ladder")

# BitMask stores a refined mask.  The numeric ceiling
# ((1 << kGroupWidth) - 1) bounds the mask, not kGroupWidth itself: a
# valid mask of width 16 can be 0xF0F0.  The two fixtures pin the edge
# one above the ceiling and a wide miss.  The first regex says that the
# precondition of the checked mint failed.  The second names the mint and
# its ceiling predicate.  The third names the BitMask constructor and the
# refused value.  On AVX512BW the width is 64 and no value is out of
# range, so each fixture fails there on its own static_assert.
crucible_neg_compile_test(neg_swiss_bitmask_one_past_group_mask
  "__builtin_trap.*is not a constant expression|requires a group width below 64"
  "fixy::mint_refined<BoundedAbove<[0-9]+>\\(\\), long unsigned int>\\(raw_mask\\)|requires a group width below 64"
  "BitMask::BitMask\\(.*kGroupMaskCeiling\\) \\+ 1\\)\\)|requires a group width below 64")
crucible_neg_compile_test(neg_swiss_bitmask_wide_miss
  "__builtin_trap.*is not a constant expression|requires a group width below 64"
  "fixy::mint_refined<BoundedAbove<[0-9]+>\\(\\), long unsigned int>\\(raw_mask\\)|requires a group width below 64"
  "BitMask::BitMask\\(\\(\\(long unsigned int\\)foundation::core::max_of<long unsigned int>\\)\\)|requires a group width below 64")

# kGroupWidth is a fixy::PowerOfTwo of the domain GroupWidthTag, and its
# constructor takes only a constant with one bit.  The two fixtures give it
# zero and a value that is not a power of two.  The second regex names the
# type, its domain and the refused value.
crucible_neg_compile_test(neg_swiss_group_width_zero
  "call to non-.constexpr. function .void foundation::core::detail::a_power_of_two_holds_one_bit\\(\\)."
  "PowerOfTwo<crucible::detail::GroupWidthTag, long unsigned int>::PowerOfTwo\\(0\\)")
crucible_neg_compile_test(neg_swiss_group_width_not_power_of_two
  "call to non-.constexpr. function .void foundation::core::detail::a_power_of_two_holds_one_bit\\(\\)."
  "PowerOfTwo<crucible::detail::GroupWidthTag, long unsigned int>::PowerOfTwo\\(48\\)")

# RecipePool::capacity_ is a PowerOfTwo of the domain RecipeCapacityTag,
# and size_ is a Monotonic<uint32_t>.  The fixtures pin two absences: no
# capacity that is not a power of two, and no assignment of a raw integer
# to the size.  The first regex says that the gate refused.  The second
# names the door, the domain or the type, so the refusal is the one under
# test.
crucible_neg_compile_test(neg_recipe_pool_capacity_not_power_of_two
  "call to non-.constexpr. function .void foundation::core::detail::a_power_of_two_holds_one_bit\\(\\)."
  "PowerOfTwo<crucible::RecipeCapacityTag, unsigned int>::PowerOfTwo\\(12\\)")
crucible_neg_compile_test(neg_recipe_pool_size_assign_raw
  "no match for .operator=."
  "crucible::RecipePool::Size.*fixy::Monotonic<unsigned int")

# The RecipePool constructor takes a Ref<BumpArena<RecipeArena>, Brand> of a
# fresh brand.  A raw pointer to the arena and a Ref of a different type must
# fail at the constructor.
crucible_neg_compile_test(neg_recipe_pool_arena_raw_pointer
  "no matching function for call to .crucible::RecipePool::RecipePool"
  "mismatched types .foundation::core::Ref<foundation::core::BumpArena<crucible::RecipeArena>, Brand>. and .foundation::core::BumpArena<crucible::RecipeArena>\\*.")
crucible_neg_compile_test(neg_recipe_pool_arena_wrong_borrow
  "no matching function for call to .crucible::RecipePool::RecipePool"
  "mismatched types .foundation::core::BumpArena<crucible::RecipeArena>. and .OtherArena.")

# A RecipePool is built in the initialization phase.  The constructor
# defaults to Row<Init>, and a pure row, a row with only Alloc and a row
# with only Bg each fail the Subrow gate.
crucible_neg_compile_test(neg_recipe_pool_ctor_pure_row
  "constraints.*not satisfied"
  "Subrow<foundation::effects::Row<foundation::effects::Effect::Init>, CallerRow>. \\[with CallerRow = foundation::effects::Row<>\\]")
crucible_neg_compile_test(neg_recipe_pool_ctor_alloc_only_row
  "constraints.*not satisfied"
  "Subrow<foundation::effects::Row<foundation::effects::Effect::Init>, CallerRow>. \\[with CallerRow = foundation::effects::Row<foundation::effects::Effect::Alloc>\\]")
crucible_neg_compile_test(neg_recipe_pool_ctor_bg_only_row
  "constraints.*not satisfied"
  "Subrow<foundation::effects::Row<foundation::effects::Effect::Init>, CallerRow>. \\[with CallerRow = foundation::effects::Row<foundation::effects::Effect::Bg>\\]")

# The initial capacity of a RecipePool is a type whose count the compiler
# checks: at least 8, and a power of two.
crucible_neg_compile_test(neg_recipe_pool_initial_capacity_below_eight
  "static assertion failed: the initial capacity of a RecipePool is at least 8"
  "InitialCapacity<4>")
crucible_neg_compile_test(neg_recipe_pool_initial_capacity_not_power_of_two
  "static assertion failed: the initial capacity of a RecipePool is a power of two"
  "InitialCapacity<24>")

# The RecipeRegistry constructor takes a branded Ref<RecipePool, Brand>.  A
# raw RecipePool* and a Ref of a different type must fail at the
# constructor.
crucible_neg_compile_test(neg_recipe_registry_pool_raw_pointer
  "no matching function for call to .crucible::RecipeRegistry::RecipeRegistry"
  "mismatched types .foundation::core::Ref<crucible::RecipePool, [A-Za-z]+>. and .crucible::RecipePool\\*.")
crucible_neg_compile_test(neg_recipe_registry_pool_wrong_borrow
  "no matching function for call to .crucible::RecipeRegistry::RecipeRegistry"
  "mismatched types .crucible::RecipePool. and .foundation::core::BumpArena<crucible::RecipeArena>.")

# forge/recipes/Network.h network-kernel recipe constraints.
#   * neg_network_recipe_strict_sharp: BITEXACT_STRICT cannot enter SHARP.
#   * neg_network_recipe_non_commutative_sharp: SHARP requires commutativity.
#   * neg_network_recipe_bitexact_lossy: BITEXACT tiers reject lossy Top-K.
#   * neg_network_recipe_recursive_non_power2: recursive halving-doubling
#                                             requires power-of-two peers.
#   * neg_network_recipe_raw_constraints: consumers require registry provenance.
#   * neg_network_recipe_foreign_tag: constraints under the public source tag
#     are no constraints of a recipe.
#   * neg_network_recipe_key_outside_mint: only the door of query_constraints
#     writes the key of the tag of constraints.
crucible_neg_compile_test(neg_network_recipe_foreign_tag
  "conversion from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::NetworkRecipeRegistry>. to non-scalar type"
  "Tagged<\\[\\.\\.\\.\\],crucible::forge::recipes::declared::NetworkRecipe>. requested")
crucible_neg_compile_test(neg_network_recipe_key_outside_mint
  ".constexpr crucible::forge::recipes::detail::NetworkRecipeKey::NetworkRecipeKey\\(\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_network_recipe_strict_sharp
  "no matching function for call to .accepts_network_recipe<StrictRecipe, crucible::forge::recipes::SharpAlgorithm>\\(\\)."
  "required for the satisfaction of .NetworkRecipeEligible<R, A>. .with R = StrictRecipe. A = crucible::forge::recipes::SharpAlgorithm.")
crucible_neg_compile_test(neg_network_recipe_non_commutative_sharp
  "no matching function for call to .accepts_network_recipe<NonCommutativeRecipe, crucible::forge::recipes::SharpAlgorithm>\\(\\)."
  "required for the satisfaction of .NetworkRecipeEligible<R, A>. .with R = NonCommutativeRecipe. A = crucible::forge::recipes::SharpAlgorithm.")
crucible_neg_compile_test(neg_network_recipe_bitexact_lossy
  "no matching function for call to .accepts_network_recipe<TensorCoreRecipe, crucible::forge::recipes::TopKCompressedAlgorithm>\\(\\)."
  "required for the satisfaction of .NetworkRecipeEligible<R, A>. .with R = TensorCoreRecipe. A = crucible::forge::recipes::TopKCompressedAlgorithm.")
crucible_neg_compile_test(neg_network_recipe_recursive_non_power2
  "no matching function for call to .accepts_network_recipe<OddParticipantRecipe, crucible::forge::recipes::RecursiveHalvingDoublingAlgorithm>\\(\\)."
  "required for the satisfaction of .NetworkRecipeEligible<R, A>. .with R = OddParticipantRecipe. A = crucible::forge::recipes::RecursiveHalvingDoublingAlgorithm.")
crucible_neg_compile_test(neg_network_recipe_raw_constraints
  "could not convert .raw. from .crucible::forge::recipes::NetworkRecipeConstraints."
  "to .crucible::forge::recipes::DeclaredNetworkRecipeConstraints. .aka .fixy::Tagged<crucible::forge::recipes::NetworkRecipeConstraints")

# forge/Ir001/Comm.h comm-through-IR substrate.
#   * neg_ir001_comm_raw_node: Forge visitors require source::Ir001 provenance.
#   * neg_ir001_comm_send_as_collective: point-to-point ops are not collectives.
#   * neg_ir001_comm_zero_participants: participant counts are positive.
crucible_neg_compile_test(neg_ir001_comm_raw_node
  "could not convert .raw. from .crucible::forge::ir001::AllReduceOp."
  "to .crucible::forge::ir001::DeclaredIr001Node<")
crucible_neg_compile_test(neg_ir001_comm_send_as_collective
  "no matching function for call to .accepts_collective_kind<crucible::forge::ir001::Ir001OpKind::SendAsync>\\(\\)."
  "required for the satisfaction of .Ir001CollectiveKind<Kind>. .with Kind = crucible::forge::ir001::Ir001OpKind::SendAsync.")
crucible_neg_compile_test(neg_ir001_comm_zero_participants
  "__builtin_trap.*is not a constant expression"
  "mint_refined<InRange<1, 4096>\\(\\), short unsigned int>\\(0\\)")

# forge/_wip/Phases/Comm.h, the vendor-neutral comm phase sketch.
#   * neg_forge_comm_phase_raw_compute: fusion admission requires source::Ir001.
#   * neg_forge_comm_phase_send_as_collective: ReduceOnRecv requires collective
#     communication, not point-to-point Send.
#   * neg_forge_comm_phase_oversubscribed: combined resource row must FitCog.
#   * neg_forge_comm_phase_strict_compress: BITEXACT_STRICT rejects lossy
#     compression at the compile-time recipe gate.
#   * neg_forge_comm_phase_unknown_pattern: a pattern with no shape row has
#     no shape, so no gate admits it.
#   * neg_forge_comm_phase_wrong_lane: a decision of the FUSE phase does not
#     pass where a later phase is demanded.
crucible_neg_compile_test(neg_forge_comm_phase_raw_compute
  "no matching function for call to .admit_comm_fusion<crucible::forge::_wip::phases::comm::CommFusionPattern::SendFromEpilogue, crucible::cog::CogKind::Gpu>\\(ComputeNode&,"
  ".crucible::forge::ir001::Ir001Node<crucible::forge::ir001::Ir001OpKind::Gemm, .*. is not derived from .fixy::Tagged<ComputeNode, fixy::tags::source::Ir001>.")
crucible_neg_compile_test(neg_forge_comm_phase_send_as_collective
  "static assertion failed"
  "the expression .\\(pattern_accepts_kind_pair<Pattern, ComputeNode::kind, CommNode::kind>\\)\\(\\) .with Pattern = crucible::forge::_wip::phases::comm::CommFusionPattern::ReduceOnRecv. ComputeNode = crucible::forge::ir001::Ir001Node<crucible::forge::ir001::Ir001OpKind::RecvAsync")
crucible_neg_compile_test(neg_forge_comm_phase_oversubscribed
  "static assertion failed"
  "the expression .row_fits_cog_v<Row, K> .with Row = foundation::effects::ConcurrentRow<foundation::effects::resource::SmBudget<999>, foundation::effects::resource::NvlinkBandwidth<1> >. K = crucible::cog::CogKind::Gpu.. evaluated to .false.")
crucible_neg_compile_test(neg_forge_comm_phase_strict_compress
  "no matching function for call to .accepts_compress_before_send<StrictRecipe>\\(\\)."
  "required for the satisfaction of .CommFusionRecipeAllowed<Recipe, crucible::forge::_wip::phases::comm::CommFusionPattern::CompressBeforeSend>. .with Recipe = StrictRecipe.")
crucible_neg_compile_test(neg_forge_comm_phase_unknown_pattern
  "non-constant condition for static assertion"
  "call to non-.constexpr. function .void foundation::core::unreachable\\(Site\\)."
  "in .constexpr. expansion of .crucible::forge::_wip::phases::comm::comm_fusion_shape\\(\\(\\(crucible::forge::_wip::phases::comm::CommFusionPattern\\)kUnlistedPattern\\)\\).")
crucible_neg_compile_test(neg_forge_comm_phase_wrong_lane
  "could not convert .fused. from .Tagged<\\[\\.\\.\\.\\],ForgePhase<'D'>>."
  "to .Tagged<\\[\\.\\.\\.\\],ForgePhase<'F'>>.")

# mimic/_wip/network/Backend.h per-vendor backend sketch.
#   * neg_mimic_network_backend_raw_node: backend planning requires admitted
#     source::Ir001 nodes, not raw comm descriptors.
#   * neg_mimic_network_backend_compute_node: backend planning accepts only
#     network-visible point-to-point or collective IR001 nodes.
#   * neg_mimic_network_backend_cross_vendor: backend artifacts are source-tagged
#     per vendor and cannot cross vendor launch boundaries.
#   * neg_mimic_network_backend_wrong_cog: vendor/cog compatibility is a
#     compile-time gate.
crucible_neg_compile_test(neg_mimic_network_backend_raw_node
  "no matching function for call to .plan_network_kernel<crucible::mimic::_wip::network::NetworkBackendVendor::Cpu>\\("
  ".crucible::forge::ir001::Ir001Node<crucible::forge::ir001::Ir001OpKind::AllReduce, crucible::forge::ir001::CollectiveAttrs, foundation::effects::Row<> >. is not derived from .fixy::Tagged<Node, fixy::tags::source::Ir001>.")
crucible_neg_compile_test(neg_mimic_network_backend_compute_node
  "static assertion failed"
  "the expression .ir001_network_kernel_kind_v<Node::kind> .with Node = crucible::forge::ir001::Ir001Node<crucible::forge::ir001::Ir001OpKind::Gemm,")
crucible_neg_compile_test(neg_mimic_network_backend_cross_vendor
  "could not convert .am. from .Tagged<\\[\\.\\.\\.\\],crucible::mimic::_wip::network::wip_source::AmNetwork>."
  "to .Tagged<\\[\\.\\.\\.\\],crucible::mimic::_wip::network::wip_source::NvNetwork>.")
crucible_neg_compile_test(neg_mimic_network_backend_wrong_cog
  "static assertion failed"
  "the expression .\\(backend_accepts_cog_kind<Vendor, Kind>\\)\\(\\) .with Vendor = crucible::mimic::_wip::network::NetworkBackendVendor::Mellanox. Kind = crucible::cog::CogKind::Gpu.. evaluated to .false.")

# mimic/Semaphore.h: mint_device_semaphore is the one door to a descriptor.
#   * neg_mimic_semaphore_backend_none, _backend_portable: SemaphoreBackend
#     refuses a backend that names no one device, in the mint and in the
#     class.
#   * neg_mimic_semaphore_temporary_counter: the mint refuses a temporary
#     counter, because the descriptor borrows it.
#   * neg_mimic_semaphore_forged, _default_construct: no constructor of the
#     descriptor goes around the mint.
crucible_neg_compile_test(neg_mimic_semaphore_backend_none
  "no matching function for call to .mint_device_semaphore<foundation::algebra::lattices::VendorBackend::None>\\(crucible::mimic::SemaphoreCounter&, int\\)."
  "the expression .Backend != foundation::algebra::lattices::FlatLattice<foundation::algebra::lattices::VendorBackend, foundation::algebra::lattices::VendorBackend::None, foundation::algebra::lattices::VendorBackend::Portable>::bottom\\(\\)\\(\\) \\[with Backend = foundation::algebra::lattices::VendorBackend::None\\]. evaluated to .false.")
crucible_neg_compile_test(neg_mimic_semaphore_backend_portable
  "template constraint failure for .template<foundation::algebra::lattices::VendorBackend Backend>  requires  SemaphoreBackend<Backend> class crucible::mimic::DeviceSemaphore."
  "the expression .Backend != foundation::algebra::lattices::FlatLattice<foundation::algebra::lattices::VendorBackend, foundation::algebra::lattices::VendorBackend::None, foundation::algebra::lattices::VendorBackend::Portable>::top\\(\\)\\(\\) \\[with Backend = foundation::algebra::lattices::VendorBackend::Portable\\]. evaluated to .false.")
crucible_neg_compile_test(neg_mimic_semaphore_temporary_counter
  "use of deleted function .constexpr crucible::mimic::DeviceSemaphore<Backend> crucible::mimic::mint_device_semaphore\\(SemaphoreCounter&&, uint64_t\\) \\[with foundation::algebra::lattices::VendorBackend Backend = foundation::algebra::lattices::VendorBackend::CPU. SemaphoreCounter = foundation::core::Atomic<long unsigned int>. uint64_t = long unsigned int\\]."
  ".: The DeviceSemaphore borrows its counter, so a temporary counter dangles at the end of the full expression. Bind the counter to a name first.")
crucible_neg_compile_test(neg_mimic_semaphore_forged
  ".constexpr crucible::mimic::DeviceSemaphore<Backend>::DeviceSemaphore\\(crucible::mimic::SemaphoreCounter&, uint64_t\\) \\[with foundation::algebra::lattices::VendorBackend Backend = foundation::algebra::lattices::VendorBackend::CPU. crucible::mimic::SemaphoreCounter = foundation::core::Atomic<long unsigned int>. uint64_t = long unsigned int\\]. is private within this context"
  "mimic/Semaphore.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_mimic_semaphore_default_construct
  "use of deleted function .crucible::mimic::DeviceSemaphore<Backend>::DeviceSemaphore\\(\\) \\[with foundation::algebra::lattices::VendorBackend Backend = foundation::algebra::lattices::VendorBackend::CPU\\]."
  ".: A DeviceSemaphore borrows a counter. Take one from mint_device_semaphore.")

# A replay engine keeps a View of the column of its pool, so only the context
# that owns the two builds an engine and binds it to a pool.  The test door of a
# context gives its engine, and no code binds that engine to another pool.
crucible_neg_compile_test(neg_replay_engine_built_alone
  "crucible::ReplayEngine::ReplayEngine\\(\\). is private within this context"
  "neg_replay_engine_built_alone\\.cpp:10:")
crucible_neg_compile_test(neg_replay_engine_bound_outside_its_context
  "void crucible::ReplayEngine::init_\\(const crucible::HeldRegions&, const crucible::HeldRegions::Holder&, const crucible::PoolAllocator&\\). is private within this context"
  "neg_replay_engine_bound_outside_its_context\\.cpp:16:")

# Production-call-site fence: a hot-path consumer that requires the
# Pool allocation class refuses a Heap band.  This is the rejection that
# carries the no-malloc-on-hot-path rule at the slot_ptr_pinned to
# consumer boundary.  Without it, jemalloc allocations (50-200 ns
# setup) could flow into hot-path sites budgeted at a few ns per call.
crucible_neg_compile_test(neg_alloc_class_heap_at_pool_fence
  "no matching function for call to .hot_path_slot_consumer"
  "the expression .satisfies_v<Slot, foundation::algebra::lattices::AllocClassTag::Pool> \\[with Slot = foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::AllocClassLattice::At<foundation::algebra::lattices::AllocClassTag::Heap>, int\\*, fixy::BandDoor>\\]. evaluated to .false.")

# ─── IsCacheableFunction concept rejection ────────────────────────
# `auto FnPtr` accepts ANY structural NTTP — without the concept
# fence the dispatcher cache would silently produce nonsense slots
# for integral constants, data-pointers, or member-function
# pointers.  Three orthogonal rejection classes mirror the three
# wrong-shape NTTP categories the production API guards against.
crucible_neg_compile_test(neg_computation_cache_integral_nttp
  "no matching function for call to .lookup_computation_cache<42, int>\\(\\)."
  "the expression .is_pointer_v<decltype\\(FnPtr\\)> .with FnPtr = 42.. evaluated to .false.")
crucible_neg_compile_test(neg_computation_cache_data_ptr_nttp
  "no matching function for call to .insert_computation_cache<\\(& data_global\\)>\\(foundation::core::Ref<crucible::cipher::CompiledBody, "
  "the expression .is_function_v<typename std::remove_pointer<decltype\\([A-Za-z]+\\)>::type> .with FnPtr = &data_global.. evaluated to .false.")
crucible_neg_compile_test(neg_computation_cache_member_fn_nttp
  "no matching function for call to .lookup_computation_cache<&Receiver::member_fn, int>\\(\\)."
  ".void \\(Receiver::\\*\\)\\(int\\) noexcept. is not a pointer")
# Sister rejection — member-DATA pointers (vs member-fn pointers
# above).  With it, the fixtures cover all four NTTP categories that
# the cache cannot key on.
crucible_neg_compile_test(neg_computation_cache_member_data_ptr_nttp
  "no matching function for call to .lookup_computation_cache<&Receiver::data_field>\\(\\)."
  ".int Receiver::\\*. is not a pointer")
# IsEffectRow concept fence — the row-aware cache API rejects a Row
# parameter that is not an effects::Row<...>.
crucible_neg_compile_test(neg_computation_cache_in_row_non_row_param
  "no matching function for call to .lookup_computation_cache_in_row<cacheable_fn, int, double>\\(\\)."
  "required for the satisfaction of .IsEffectRow<Row>. .with Row = int.")
# Cross-constraint coverage — the IsCacheableFunction conjunct on the
# row-aware path.  The `_in_row` template carries TWO
# constraints (`IsCacheableFunction<FnPtr> && IsEffectRow<Row>`); the
# row-blind neg fixtures cover the IsCacheableFunction half on the
# row-blind path and `neg_computation_cache_in_row_non_row_param` covers
# the IsEffectRow half on the row-aware path — this fixture closes
# the matrix on the row-aware × IsCacheableFunction cell.
crucible_neg_compile_test(neg_computation_cache_in_row_non_function_nttp
  "no matching function for call to .lookup_computation_cache_in_row<42, foundation::effects::Row<>, int>\\(\\)."
  "required for the satisfaction of .IsCacheableFunction<FnPtr>. .with FnPtr = 42.")
# The content key folds the printed name of the function and of each
# argument type, so it refuses a closure's static invoker and a closure
# argument type: either prints a name that depends on the translation
# unit.
crucible_neg_compile_test(neg_computation_cache_closure_invoker
  "computation_cache_key: the function, its signature or an argument type has no stable identity"
  "required for the satisfaction of .HasStableFunctionIdentity<FnPtr>. .with FnPtr = &closure_key::")
crucible_neg_compile_test(neg_computation_cache_closure_argument
  "computation_cache_key: the function, its signature or an argument type has no stable identity"
  "HasStableKeyIdentity")
# The gate of the key reads the identity of the function through a
# concept, so a translation unit cannot put a verdict of a stable identity
# in front of the walk for the static invoker of a closure.
crucible_neg_compile_test(neg_computation_cache_forged_function_identity
  "neg_computation_cache_forged_function_identity\\.cpp:[0-9]+:[0-9]+: error: expected initializer before .<. token"
  "computation_cache_key: the function, its signature or an argument type has no stable identity"
  "required for the satisfaction of .HasStableFunctionIdentity<FnPtr>. .with FnPtr = &closure_key::")
# A slot of the cache lives as long as the process, so an insert takes only
# the Ref of a body of static storage.  The Ref of a local body carries a
# different brand, and the insert of it does not compile.
crucible_neg_compile_test(neg_computation_cache_insert_of_a_local_body
  "no matching function for call to .insert_computation_cache<neg_computation_cache_insert_of_a_local_body_functions::cacheable_fn, int>\\(foundation::core::Ref<crucible::cipher::CompiledBody, "
  "to type .crucible::cipher::StaticBodyRef. .aka .foundation::core::Ref<crucible::cipher::CompiledBody, foundation::core::StaticStorageBrand>.")

# Every Cipher operation that reaches the store takes a context whose row
# admits IO and Block: open, mint_open_view, record_event and
# persist_session_events.  Each fixture below refuses one context, and
# the second regex names the context the gate refused.  The four
# record_event rows hold each atom of the gate on its own: IO alone,
# Block alone, Alloc alone, and the background drain row, whose Bg atom
# implies neither IO nor Block.
crucible_neg_compile_test(neg_cipher_record_event_pure_row
  "no matching function for call to .crucible::Cipher::record_event."
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >")
crucible_neg_compile_test(neg_cipher_record_event_io_only
  "no matching function for call to .crucible::Cipher::record_event."
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO> >")
crucible_neg_compile_test(neg_cipher_record_event_block_only
  "no matching function for call to .crucible::Cipher::record_event."
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Block> >")
crucible_neg_compile_test(neg_cipher_record_event_alloc_only
  "no matching function for call to .crucible::Cipher::record_event."
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Alloc> >")
crucible_neg_compile_test(neg_cipher_record_event_bg_only
  "no matching function for call to .crucible::Cipher::record_event."
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc> >")
# record_event and hash_at_step take the step as a step id, so a raw
# integer of another kind cannot stand for it.
crucible_neg_compile_test(neg_cipher_record_event_raw_step
  "no matching function for call to .crucible::Cipher::record_event.const fixy::TestRunnerCtx&, const fixy::ScopedView<crucible::Cipher, crucible::cipher_state::Open>&, const crucible::StoredObject&, const uint64_t&.."
  "cannot convert .commit_order. .type .const uint64_t. .aka .const long unsigned int... to type .fixy::session::StepId.")
# A commit takes an object that a store wrote, and only the store and the mint of
# a test make one.
crucible_neg_compile_test(neg_cipher_record_event_of_a_hash
  "no matching function for call to .crucible::Cipher::record_event."
  "to type .crucible::StoredObject.")
crucible_neg_compile_test(neg_cipher_test_stored_object_bg_ctx
  "no matching function for call to .crucible::Cipher::mint_test_stored_object."
  "CtxFitsTestStoredObject<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_cipher_test_stored_object_narrowed_ctx
  "no matching function for call to .crucible::Cipher::mint_test_stored_object."
  "CtxFitsTestStoredObject<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Test,")
crucible_neg_compile_test(neg_cipher_hash_at_step_raw_step
  "neg_cipher_hash_at_step_raw_step.cpp:[0-9]+:[0-9]+: error: cannot convert .const uint64_t. .aka .const long unsigned int.. to .fixy::session::StepId."
  "aka .foundation::core::Id<fixy::session::StepKind, long unsigned int>.")
crucible_neg_compile_test(neg_cipher_open_view_hot_fg_ctx
  "no matching function for call to .crucible::Cipher::mint_open_view.foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >. const."
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >")
crucible_neg_compile_test(neg_cipher_open_view_init_ctx
  "no matching function for call to .crucible::Cipher::mint_open_view.fixy::ColdInitCtx. const."
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >")
crucible_neg_compile_test(neg_cipher_open_ctx_without_block
  "no matching function for call to .crucible::Cipher::open.const fixy::ColdInitCtx&, "
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >")
crucible_neg_compile_test(neg_cipher_open_non_context
  "no matching function for call to .crucible::Cipher::open.foundation::effects::Test, "
  "the expression .is_ctx\\(.* .with T = foundation::effects::Test.. evaluated to .false.")
crucible_neg_compile_test(neg_cipher_persist_session_events_fg_ctx
  "no matching function for call to .crucible::Cipher::persist_session_events."
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >")
crucible_neg_compile_test(neg_cipher_persist_session_events_raw_view
  "use of deleted function .void crucible::Cipher::persist_session_events"
  "Cipher_Takes_Only_A_Persisted_Log")
crucible_neg_compile_test(neg_cipher_persist_session_events_compile_ctx
  "no matching function for call to .crucible::Cipher::persist_session_events."
  "required for the satisfaction of .CtxFitsCipherPersistence<CtxT>. .with CtxT = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >")

# ─── Federation-bridge concept-fence parity ───────────────────────
# The federation primitives carry the SAME `IsCacheableFunction<FnPtr>
# && IsEffectRow<Row>` constraint pair as the `*_in_row` family.  The
# `*_in_row` path has its own fence-rejection witnesses
# (neg_computation_cache_in_row_non_row_param +
# neg_computation_cache_in_row_non_function_nttp).  These two fixtures
# extend the matrix to the federation surface, so a regression in the
# bridge does not silently pass non-Row / non-Fn args through to a
# row-blind federation key.
crucible_neg_compile_test(neg_computation_cache_federation_non_row
  "no matching function for call to .federation_key<cacheable_fn, int, double>\\(const crucible::cipher::federation::FederationHashKey&\\)."
  "required for the satisfaction of .IsEffectRow<Row>. .with Row = int.")
crucible_neg_compile_test(neg_computation_cache_federation_non_fn
  "no matching function for call to .federation_key<42, foundation::effects::Row<>, int>\\(const crucible::cipher::federation::FederationHashKey&\\)."
  "required for the satisfaction of .IsCacheableFunction<FnPtr>. .with FnPtr = 42.")
crucible_neg_compile_test(neg_computation_cache_federation_unnumbered_function
  "\\[Identity_Not_Numbered\\]: the function void neg_computation_cache_federation_unnumbered_function_types::unnumbered\\(int\\) of the family a federated identity declares no number"
  "no matching function for call to .numbered_identity_image<"
  "no matching function for call to .foundation::core::View<const std::byte>::View"
  "${CRUCIBLE_REFUSAL_STOP_REGEX}")
crucible_neg_compile_test(neg_computation_cache_federation_without_local_permission
  "no matching function for call to .serialize_computation_cache_federation_entry<neg_payload, foundation::effects::Row<>, int>\\("
  "serialize_computation_cache_federation_entry\\(LocalCipherPermission<Brand>&, const FederationHashKey&, foundation::core::ViewMut<std::byte, OutBrand, OutExtent>")
# serialize_federation_entry takes the ViewMut of a frame by value, so a call
# with the named ViewMut of a body copies it, and the copy is deleted.
crucible_neg_compile_test(neg_federation_entry_copies_a_named_view_mut
  "use of deleted function .foundation::core::ViewMut<T, Brand, Extent>::ViewMut\\(const foundation::core::ViewMut<T, Brand, Extent>&\\)"
  "initializing argument 1 of .* crucible::cipher::federation::serialize_federation_entry\\(foundation::core::ViewMut<std::byte, Brand, Extent>")

# ─── The row gates of MetaLog and TraceRing ─────────────────────────
# MetaLog::try_append_pure, TraceRing::try_append_pure and
# TraceRing::drain_pure take the context of the caller first, and each
# requires IsPure of the row of that context.  Each family has one
# fixture for each of the six atoms (Alloc, IO, Block, Bg, Init and
# Test), one for a row of two atoms, one for the widest row of a
# background context, and one for a call with no context, which a gate
# with a default row admitted.  If a gate widens to admit one atom or
# one combination of atoms, the fixture for it compiles.  Each regex
# names the context that the gate refused.
crucible_neg_compile_test(neg_metalog_try_append_pure_io
  "no matching function for call to .crucible::MetaLog::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO> >\\]")
crucible_neg_compile_test(neg_metalog_try_append_pure_bg
  "no matching function for call to .crucible::MetaLog::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >\\]")
crucible_neg_compile_test(neg_metalog_try_append_pure_alloc
  "no matching function for call to .crucible::MetaLog::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Alloc> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_metalog_try_append_pure_block
  "no matching function for call to .crucible::MetaLog::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Block> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Block> >\\]")
crucible_neg_compile_test(neg_metalog_try_append_pure_init
  "no matching function for call to .crucible::MetaLog::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init> >\\]")
crucible_neg_compile_test(neg_metalog_try_append_pure_test
  "no matching function for call to .crucible::MetaLog::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test> >\\]")
crucible_neg_compile_test(neg_metalog_try_append_pure_io_block
  "no matching function for call to .crucible::MetaLog::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block> >\\]")
crucible_neg_compile_test(neg_metalog_try_append_pure_full_row
  "no matching function for call to .crucible::MetaLog::try_append_pure\\("
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div> >\\]")
crucible_neg_compile_test(neg_metalog_try_append_pure_no_context
  "no matching function for call to .crucible::MetaLog::try_append_pure\\("
  "IsCtx")

crucible_neg_compile_test(neg_tracering_try_append_pure_io
  "no matching function for call to .crucible::TraceRing::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO> >\\]")
crucible_neg_compile_test(neg_tracering_try_append_pure_bg
  "no matching function for call to .crucible::TraceRing::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >\\]")
crucible_neg_compile_test(neg_tracering_try_append_pure_alloc
  "no matching function for call to .crucible::TraceRing::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Alloc> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_tracering_try_append_pure_block
  "no matching function for call to .crucible::TraceRing::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Block> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Block> >\\]")
crucible_neg_compile_test(neg_tracering_try_append_pure_init
  "no matching function for call to .crucible::TraceRing::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init> >\\]")
crucible_neg_compile_test(neg_tracering_try_append_pure_test
  "no matching function for call to .crucible::TraceRing::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test> >\\]")
crucible_neg_compile_test(neg_tracering_try_append_pure_io_block
  "no matching function for call to .crucible::TraceRing::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block> >\\]")
crucible_neg_compile_test(neg_tracering_try_append_pure_full_row
  "no matching function for call to .crucible::TraceRing::try_append_pure\\("
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div> >\\]")
crucible_neg_compile_test(neg_tracering_try_append_pure_no_context
  "no matching function for call to .crucible::TraceRing::try_append_pure\\("
  "IsCtx")

crucible_neg_compile_test(neg_tracering_drain_pure_io
  "no matching function for call to .crucible::TraceRing::drain_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO> >\\]")
crucible_neg_compile_test(neg_tracering_drain_pure_bg
  "no matching function for call to .crucible::TraceRing::drain_pure\\(foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >\\]")
crucible_neg_compile_test(neg_tracering_drain_pure_alloc
  "no matching function for call to .crucible::TraceRing::drain_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Alloc> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Alloc> >\\]")
crucible_neg_compile_test(neg_tracering_drain_pure_block
  "no matching function for call to .crucible::TraceRing::drain_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Block> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Block> >\\]")
crucible_neg_compile_test(neg_tracering_drain_pure_init
  "no matching function for call to .crucible::TraceRing::drain_pure\\(foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init> >\\]")
crucible_neg_compile_test(neg_tracering_drain_pure_test
  "no matching function for call to .crucible::TraceRing::drain_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test> >\\]")
crucible_neg_compile_test(neg_tracering_drain_pure_io_block
  "no matching function for call to .crucible::TraceRing::drain_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block> >"
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::IO, foundation::effects::Effect::Block> >\\]")
crucible_neg_compile_test(neg_tracering_drain_pure_full_row
  "no matching function for call to .crucible::TraceRing::drain_pure\\("
  "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div> >\\]")
crucible_neg_compile_test(neg_tracering_drain_pure_no_context
  "no matching function for call to .crucible::TraceRing::drain_pure\\("
  "IsCtx")

# The reset of a ring or a log moves each counter back, so it takes the pair
# of the two ends of one ring or one log, which only a pair door lends to one
# thread.  A producer that holds only its own end gives no pair, so a reset
# while a second thread holds the consumer end does not compile.
crucible_neg_compile_test(neg_tracering_reset_with_the_producer_end
  "cannot convert .crucible::TraceRing::Producer. .aka .fixy::concurrent::SpscEnd<crucible::TraceRing, fixy::concurrent::SpscSide::producer>.. to .crucible::TraceRing::EndPair&."
  "neg_tracering_reset_with_the_producer_end\\.cpp:18:[0-9]+: error: cannot convert")
crucible_neg_compile_test(neg_metalog_reset_with_the_producer_end
  "cannot convert .crucible::MetaLog::Producer. .aka .fixy::concurrent::SpscEnd<crucible::MetaLog, fixy::concurrent::SpscSide::producer>.. to .crucible::MetaLog::EndPair&."
  "neg_metalog_reset_with_the_producer_end\\.cpp:17:[0-9]+: error: cannot convert")
# Two frames of two logs, one in the other, give the ends of two owners, and
# the reset takes only a pair, which a pair door builds from one split.
crucible_neg_compile_test(neg_metalog_nested_frames_of_two_logs
  "neg_metalog_nested_frames_of_two_logs\\.cpp:23:[0-9]+: error: no matching function for call to .crucible::MetaLog::reset\\(crucible::MetaLog::Producer&, crucible::MetaLog::Consumer&\\)."
  "candidate expects 1 argument, 2 provided")
# Two frames of two rings, one in the other, give the ends of two owners, and
# the reset takes only a pair, which a pair door builds from one split.  The
# door of two held sides of two holders of one class gives no pair either.
crucible_neg_compile_test(neg_tracering_nested_frames_of_two_rings
  "neg_tracering_nested_frames_of_two_rings\\.cpp:28:[0-9]+: error: no matching function for call to .crucible::TraceRing::reset\\(crucible::TraceRing::Producer&, crucible::TraceRing::Consumer&\\)."
  "candidate expects 1 argument, 2 provided")
crucible_neg_compile_test(neg_tracering_reset_of_two_rings
  "neg_tracering_reset_of_two_rings\\.cpp:60:[0-9]+: error: no matching function for call to .crucible::TraceRing::reset\\(crucible::TraceRing::Producer&, crucible::TraceRing::Consumer&\\)."
  "candidate expects 1 argument, 2 provided")

# Each pure gate also reads the source of the context (CtxHasPureSource).
# A context that narrowed its row to the empty row with in_row keeps the
# source of a test runner, an init step or a background stage, and each
# fixture passes such a context.  If a gate reads only the row again, the
# fixture compiles.
crucible_neg_compile_test(neg_tracering_try_append_pure_narrowed_test
  "no matching function for call to .crucible::TraceRing::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<> >"
  "satisfaction of .CtxHasPureSource<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_tracering_drain_pure_narrowed_bg
  "no matching function for call to .crucible::TraceRing::drain_pure\\(foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<> >"
  "satisfaction of .CtxHasPureSource<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_metalog_try_append_pure_narrowed_init
  "no matching function for call to .crucible::MetaLog::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<> >"
  "satisfaction of .CtxHasPureSource<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<> >\\]")

# Vigil::dispatch_op_pure takes crucible::VigilFgCtx, the context of the
# Vigil's producer claim.  Each fixture passes another context, or none.
# The first regex pins the refused context or call, and the second pins the
# parameter that refuses it.
set(VIGIL_PURE_TO "to .const crucible::VigilFgCtx&.")
set(VIGIL_PURE_PARAM
  "initializing argument 1 of .crucible::DispatchResult crucible::Vigil::dispatch_op_pure\\(const crucible::VigilFgCtx&, ")
set(VIGIL_PURE_ROW_TAIL "foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div> >")
crucible_neg_compile_test(neg_vigil_dispatch_op_pure_unbranded_ctx
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >. ${VIGIL_PURE_TO}"
  "${VIGIL_PURE_PARAM}")
crucible_neg_compile_test(neg_vigil_dispatch_op_pure_other_brand
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Stranger>, foundation::effects::Row<> >. ${VIGIL_PURE_TO}"
  "${VIGIL_PURE_PARAM}")
crucible_neg_compile_test(neg_vigil_dispatch_op_pure_bg_ctx
  "cannot convert .const fixy::BgLoadCtx. \\{aka .const foundation::effects::Ctx<foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, ${VIGIL_PURE_ROW_TAIL}.\\} ${VIGIL_PURE_TO}"
  "${VIGIL_PURE_PARAM}")
crucible_neg_compile_test(neg_vigil_dispatch_op_pure_init_ctx
  "cannot convert .const fixy::InitLoadCtx. \\{aka .const foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, ${VIGIL_PURE_ROW_TAIL}.\\} ${VIGIL_PURE_TO}"
  "${VIGIL_PURE_PARAM}")
crucible_neg_compile_test(neg_vigil_dispatch_op_pure_test_ctx
  "cannot convert .const fixy::TestRunnerCtx. \\{aka .const foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test, ${VIGIL_PURE_ROW_TAIL}.\\} ${VIGIL_PURE_TO}"
  "${VIGIL_PURE_PARAM}")
crucible_neg_compile_test(neg_vigil_dispatch_op_pure_no_ctx
  "no matching function for call to .crucible::Vigil::dispatch_op_pure\\(const crucible::ValidatedOp&\\)."
  "crucible::Vigil::dispatch_op_pure\\(const crucible::VigilFgCtx&, const crucible::ValidatedOp&, ")

# mint_validated_op is the one door to a ValidatedOp.  The first fixture
# builds the op with its private constructor.  The second gives the mint an
# entry that still carries the tag of the foreign runtime, which only the
# checks of the trust ladder change.
crucible_neg_compile_test(neg_validated_op_built_outside_mint
  "is private within this context"
  "crucible::ValidatedOp::ValidatedOp\\(foundation::core::Ref<const foundation::core::Sealed<crucible::TraceRing::Entry> >, crucible::MetaRun\\)")
crucible_neg_compile_test(neg_validated_op_counted_outside_door
  ".static constexpr crucible::ValidatedOp crucible::detail::ValidatedOpDoor::counted_\\(foundation::core::Ref<const foundation::core::Sealed<crucible::TraceRing::Entry> >, crucible::MetaRun\\). is private within this context"
  "declared private here")
crucible_neg_compile_test(neg_validated_op_unchecked_entry
  "no matching function for call to .mint_validated_op\\(crucible::TraceRing::FromPytorchEntry\\)."
  "no known conversion for argument 1 from .Tagged<.....,fixy::tags::vessel_trust::FromPytorch>. to .Tagged<.....,crucible::vessel_trust::Validated>")
crucible_neg_compile_test(neg_validated_op_entry_not_sealed
  "no matching function for call to .mint_ffi_entry\\(crucible::TraceRing::Entry&\\)."
  "crucible::mint_ffi_entry\\(const TraceRing::SealedEntry&\\)")
# Validated is a keyed tag, and only the two doors of the trust ladder give
# it.  The fixtures retag into it with no key, write its key outside the
# door, call the private retag of the door, and give the ceiling door a
# ceiling past the ladder.
crucible_neg_compile_test(neg_validated_entry_raw_retag
  "no matching function for call to .fixy::Tagged<foundation::core::Ref<const foundation::core::Sealed<crucible::TraceRing::Entry> >, fixy::tags::vessel_trust::FromPytorch>::retag<crucible::vessel_trust::Validated>\\(\\)."
  "satisfaction of .RetagAllowed<From, To>. \\[with From = fixy::tags::vessel_trust::FromPytorch; To = crucible::vessel_trust::Validated\\]")
crucible_neg_compile_test(neg_validated_entry_key_outside_door
  ".constexpr crucible::detail::EntryLadderKey::EntryLadderKey\\(\\). is private within this context"
  "TraceRing.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_validated_entry_door_member
  "crucible::detail::EntryLadderDoor::retag_\\(crucible::TraceRing::FromPytorchEntry\\). is private within this context"
  "ValidatedOp.h:[0-9]+:[0-9]+: note: declared private here")
crucible_neg_compile_test(neg_validated_entry_ceiling_past_ladder
  "no matching function for call to .validate_entry_within_ceiling<[^>]+>\\(crucible::TraceRing::FromPytorchEntry\\)."
  "satisfaction of .LadderCeiling<Capacity>. \\[with Capacity = 4097\\]")
# The records of an op have no writer while the op lives.  The four
# fixtures give the mint a View, a named ViewMut, a temporary Sealed list and a
# temporary block, and each deleted twin gives its reason.
crucible_neg_compile_test(neg_validated_op_records_view
  "use of deleted function .void crucible::mint_validated_op\\(TraceRing::ValidatedEntry, foundation::core::View<const TensorMeta"
  "a View has no proof that no code writes its records after the mint")
crucible_neg_compile_test(neg_validated_op_records_named_writer
  "use of deleted function .void crucible::mint_validated_op\\(TraceRing::ValidatedEntry, foundation::core::ViewMut<TensorMeta, Brand, Extent>&\\)"
  "the mint takes the one writer of the records, so no name of the caller writes them after the mint")
crucible_neg_compile_test(neg_validated_op_sealed_temporary
  "use of deleted function .void crucible::mint_validated_op\\(TraceRing::ValidatedEntry, SealedRecords<N>&&\\)"
  "the op keeps a View of the sealed list, and a temporary list ends at the end of the full expression")
crucible_neg_compile_test(neg_validated_op_block_temporary
  "use of deleted function .void crucible::mint_validated_op\\(TraceRing::ValidatedEntry, const OpRecordBlock&&\\)"
  "the op keeps a View of the block, and a temporary block ends at the end of the full expression")
# An op names its sealed list or its block, and its sealed entry.  So no op leaves the function that holds one of
# them as a local.
crucible_neg_compile_test(neg_validated_op_past_its_list
  "neg_validated_op_past_its_list\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local records"
  "that object ends with the frame of the function")
crucible_neg_compile_test(neg_validated_op_past_its_block
  "neg_validated_op_past_its_block\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local records"
  "that object ends with the frame of the function")
crucible_neg_compile_test(neg_validated_op_past_its_entry
  "neg_validated_op_past_its_entry\\.cpp:[0-9]+:[0-9]+: error: this function gives back a borrow of the local entry"
  "that object ends with the frame of the function")
crucible_neg_compile_test(neg_validated_op_stored_past_its_list
  "neg_validated_op_stored_past_its_list\\.cpp:[0-9]+:[0-9]+: error: this function stores a borrow of the local records into the parameter kept"
  "the borrowed object can end before the object that keeps the borrow")
# Only a nest door opens a nest of the record of an op, as a local of the
# door, so the nests close in the reverse order of their opens.  Each fixture
# builds a nest with its private constructor.
crucible_neg_compile_test(neg_op_nest_built_outside_door
  "is private within this context"
  "crucible::OpNest::OpNest\\(crucible::OpRecordStack&\\)")
crucible_neg_compile_test(neg_vigil_op_nest_built_outside_door
  "is private within this context"
  "crucible::VigilOpNest::VigilOpNest\\(crucible::VigilRecorder&\\)")

# The door run_in_row(ctx) of a Stopped handle of a BackgroundThread requires
# CtxAdmits<Ctx, Row<Bg, Alloc, IO, Block>>.  Each fixture hands in a context
# whose row lacks one required atom or more.  The first regex pins the refused
# context, the second pins the gate and the row it demands.
set(BG_RUN_GATE "required for the satisfaction of .CtxAdmits<Ctx, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block, foundation::effects::Effect::Nondet, foundation::effects::Effect::Div> >.")
set(BG_RUN_CALL "no matching function for call to .crucible::BackgroundThread::Stopped<.anonymous.::Scope>::run_in_row\\(const foundation::effects::Ctx<")
crucible_neg_compile_test(neg_background_thread_run_in_row_empty
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_bg_only
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_alloc_only
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Alloc> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_io_only
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::IO> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_block_only
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Block> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_missing_bg
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_missing_alloc
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::IO, foundation::effects::Effect::Block> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_missing_io
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::Block> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_missing_block
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_missing_nondet
  "${BG_RUN_CALL}foundation::effects::Bg, foundation::effects::Row<foundation::effects::Effect::Bg, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO, foundation::effects::Effect::Block> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_init_only
  "${BG_RUN_CALL}foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init> >&\\)" "${BG_RUN_GATE}")
crucible_neg_compile_test(neg_background_thread_run_in_row_test_only
  "${BG_RUN_CALL}foundation::effects::Test, foundation::effects::Row<foundation::effects::Effect::Test> >&\\)" "${BG_RUN_GATE}")

# The tier mints keep their direction: mint_promote goes up the chain
# only and mint_demote goes down only.  Each mint and mint_restore also
# refuses a payload that cannot move, and mint_restore refuses a cold
# band over another value type and a payload with no content hash
# projection, because without the projection the hash check would run
# for ContentHash alone.
crucible_neg_compile_test(neg_cipher_tier_promote_hot_to_cold
  "no matching function for call to .mint_promote<foundation::algebra::lattices::CipherTierTag::Hot, foundation::algebra::lattices::CipherTierTag::Cold>"
  "the expression .can_promote_tier_v<From, To> .with From = foundation::algebra::lattices::CipherTierTag::Hot. To = foundation::algebra::lattices::CipherTierTag::Cold.. evaluated to .false.")
crucible_neg_compile_test(neg_cipher_tier_promote_unmovable_payload
  "required for the satisfaction of .PromotableTier<From, To, T>. .with From = foundation::algebra::lattices::CipherTierTag::Cold. To = foundation::algebra::lattices::CipherTierTag::Warm. T = ImmovablePayload."
  "required for the satisfaction of .move_constructible<T>. .with T = ImmovablePayload.")
crucible_neg_compile_test(neg_cipher_tier_demote_cold_to_hot
  "no matching function for call to .mint_demote<foundation::algebra::lattices::CipherTierTag::Cold, foundation::algebra::lattices::CipherTierTag::Hot>"
  "the expression .can_demote_tier_v<From, To> .with From = foundation::algebra::lattices::CipherTierTag::Cold. To = foundation::algebra::lattices::CipherTierTag::Hot.. evaluated to .false.")
crucible_neg_compile_test(neg_cipher_tier_demote_unmovable_payload
  "required for the satisfaction of .DemotableTier<From, To, T>. .with From = foundation::algebra::lattices::CipherTierTag::Hot. To = foundation::algebra::lattices::CipherTierTag::Warm. T = ImmovablePayload."
  "required for the satisfaction of .move_constructible<T>. .with T = ImmovablePayload.")
crucible_neg_compile_test(neg_cipher_tier_restore_unmovable_payload
  "required for the satisfaction of .RestorableTier<T>. .with T = ImmovablePayload."
  "required for the satisfaction of .move_constructible<T>. .with T = ImmovablePayload.")
crucible_neg_compile_test(neg_cipher_tier_restore_wrong_value_type
  "could not convert .std::declval<foundation::algebra::Graded<foundation::algebra::ModalityKind::Absolute, foundation::algebra::lattices::CipherTierLattice::At<foundation::algebra::lattices::CipherTierTag::Cold>, int, fixy::BandDoor> >"
  "from .Graded<.....,.....,int,.....>. to .Graded<.....,.....,crucible::ContentHash,.....>.")
crucible_neg_compile_test(neg_cipher_tier_restore_no_hash_projection
  "no matching function for call to .mint_restore<ProductionPayload>"
  "required for the satisfaction of .RestorableHashed<T>. .with T = ProductionPayload.")

# The three durable writers of crucible/cipher/CipherDurable.h.  Each mint
# opens a durable file, so a context without Block is refused, and so is a
# directory with the sync right alone.  Each regex holds the
# anonymous-namespace prefix that the compiler emits and the source does not.
crucible_neg_compile_test(neg_cipher_durable_warm_writer_ctx_lacks_block
  "no matching function for call"
  "mint_warm_writer\\(\\{anonymous\\}::IoOnlyCtx&")
crucible_neg_compile_test(neg_cipher_durable_warm_writer_lacks_create
  "no matching function for call"
  "mint_warm_writer\\(\\{anonymous\\}::IoBlockCtx&, fixy::fs::ProcRootRef&, fixy::os::HandleRef<fixy::os::kind::Directory, fixy::os::RightSet::sync>")
crucible_neg_compile_test(neg_cipher_durable_cold_writer_ctx_lacks_block
  "no matching function for call"
  "mint_cold_writer\\(\\{anonymous\\}::IoOnlyCtx&")
crucible_neg_compile_test(neg_cipher_durable_cold_writer_lacks_create
  "no matching function for call"
  "mint_cold_writer\\(\\{anonymous\\}::IoBlockCtx&, fixy::fs::ProcRootRef&, fixy::os::HandleRef<fixy::os::kind::Directory, fixy::os::RightSet::sync>")
crucible_neg_compile_test(neg_cipher_durable_head_advancer_ctx_lacks_block
  "no matching function for call"
  "mint_head_advancer\\(\\{anonymous\\}::IoOnlyCtx&")
crucible_neg_compile_test(neg_cipher_durable_head_advancer_lacks_create
  "no matching function for call"
  "mint_head_advancer\\(\\{anonymous\\}::IoBlockCtx&, fixy::fs::ProcRootRef&, fixy::os::HandleRef<fixy::os::kind::Directory, fixy::os::RightSet::sync>")

# State-discipline: SealedView cannot satisfy the MutableView parameter
# of register_name / register_op — the only typed registration path
# requires proof that the table is in the Mutable phase.
#
# [GCC-WRAPPER-TEXT] Production-side typed-view rejection.  The direct
# signature requires MutableView; SealedView reaches GCC's conversion
# diagnostic before any runtime path can exist.
crucible_neg_compile_test(neg_schema_register_with_sealed_view
  "no known conversion for argument 2 from .fixy::ScopedView<crucible::SchemaTableOf<512, [0-9]+>, crucible::schema_state::Sealed, foundation::brand::DefaultBrand>. to .const crucible::SchemaTableOf<512, [0-9]+>::MutableView&."
  "neg_schema_register_with_sealed_view.cpp:20")
crucible_neg_compile_test(neg_ckernel_register_with_sealed_view
  "cannot convert .fixy::ScopedView<crucible::CKernelTable, crucible::ckernel_state::Sealed>. to .const crucible::CKernelTable::MutableView&."
  "neg_ckernel_register_with_sealed_view.cpp:24")
# A field keeps the proof of a sealed view after the table is gone, so the
# field audit refuses it.
crucible_neg_compile_test(neg_ckernel_mint_sealed_view_in_field
  "static assertion failed: Type contains a fixy::ScopedView<> in some field"
  "! fixy::contains_scoped_view<SealedContainer>\\(\\). evaluates to false")

# HS14 floor for CKernelTable::mint_mutable_view.
# Paired fixtures pin the per-state lock at BOTH gates of the member
# mint.  The register_op fixture above pins only the inverse direction:
#   * _to_sealed_overload — value-level typed-overload rejection when
#     a freshly-minted MutableView is offered where SealedView is
#     required.  Dual of neg_ckernel_register_with_sealed_view: same
#     per-state lock, opposite direction.  [GCC-WRAPPER-TEXT]
#   * _in_field — structural Tier-2 field-storage audit reject when a
#     class declares CKernelTable::MutableView as a member.  Routes
#     through the same no_scoped_view_field_check audit that fires
#     for the Steady state of IterationDetector, and exercises the alias-stability path
#     (MutableView is a typedef of ScopedView<CKernelTable, Mutable>).
crucible_neg_compile_test(neg_ckernel_mint_mutable_view_to_sealed_overload
  "invalid initialization of reference of type .const crucible::CKernelTable::SealedView&. .aka .const fixy::ScopedView<crucible::CKernelTable, crucible::ckernel_state::Sealed>&.. from expression of type .const fixy::ScopedView<crucible::CKernelTable, crucible::ckernel_state::Mutable>"
  "in passing argument 1 of .void requires_sealed_view\\(const crucible::CKernelTable::SealedView&\\).")
crucible_neg_compile_test(neg_ckernel_mint_mutable_view_in_field
  "static assertion failed: Type contains a fixy::ScopedView<> in some field"
  "! fixy::contains_scoped_view<OffendingContainer>\\(\\). evaluates to false")

# Each carrier has its own ScopedView type, its own view_ok overload and its
# own no_scoped_view_field_check instance, so the kernel table fixtures do
# not see a defect in the schema table gate.  The HS14 scanner counts a
# fixture for the carrier whose class it names.  This pair is the schema
# table's own witness.
crucible_neg_compile_test(neg_schema_mint_mutable_view_to_sealed_overload
  "invalid initialization of reference of type .const crucible::SchemaTableOf<512, [0-9]+>::SealedView&."
  "from expression of type .const fixy::ScopedView<crucible::SchemaTableOf<512, [0-9]+>, crucible::schema_state::Mutable, foundation::brand::DefaultBrand>.")
crucible_neg_compile_test(neg_schema_mint_mutable_view_in_field
  "static assertion failed: Type contains a fixy::ScopedView<> in some field"
  "! fixy::contains_scoped_view<OffendingSchemaContainer>\\(\\). evaluates to false")

# A sealed table mints no mutable view.  The view comes back as an Option,
# so a registration that forgets the seal does not compile.
crucible_neg_compile_test(neg_schema_mutable_view_unchecked
  "no known conversion for argument 2 from .foundation::core::Option<fixy::ScopedView<crucible::SchemaTableOf<512, [0-9]+>, crucible::schema_state::Mutable, foundation::brand::DefaultBrand> >. to .const crucible::SchemaTableOf<512, [0-9]+>::MutableView&."
  "neg_schema_mutable_view_unchecked.cpp:16")
crucible_neg_compile_test(neg_ckernel_mutable_view_unchecked
  "cannot convert .foundation::core::Option<fixy::ScopedView<crucible::CKernelTable, crucible::ckernel_state::Mutable> >. to .const crucible::CKernelTable::MutableView&."
  "neg_ckernel_mutable_view_unchecked.cpp:17")

# Lock-free readers read a sealed table, so every write goes through the
# view and the seal phase.  The entry arrays are private, and clear(), which
# opens a sealed table again, takes the proof of a reopen that only the test
# context builds.
crucible_neg_compile_test(neg_schema_table_entries_private
  "is private within this context"
  "crucible::SchemaTableOf<512, [0-9]+>::entries_")
crucible_neg_compile_test(neg_schema_table_name_of_temporary_table
  "use of deleted function .void crucible::SchemaTableOf<Capacity, PoolBytes>::name_of\\(const crucible::SchemaEntry&\\) const &&"
  "the name of an entry points into the pool of its table, which the full expression ends")
crucible_neg_compile_test(neg_ckernel_table_entries_private
  "is private within this context"
  "crucible::CKernelTable::entries_")
crucible_neg_compile_test(neg_schema_table_clear_needs_test_context
  "no matching function for call to"
  "crucible::SchemaTableOf<512, [0-9]+>::clear..")
crucible_neg_compile_test(neg_ckernel_table_clear_needs_test_context
  "no matching function for call to"
  "crucible::CKernelTable::clear..")

# The seal and each write section wait with no exit, so they take the context
# of the caller (crucible/RegistrationSeal.h).  The seal takes a context that
# owns Div.  The claim of a write section takes the context of a Vigil's
# producer claim or a context that owns Div, and a registration takes the
# section.  The first fixture of each pair names no context and no section.
# The second gives the cold init context, which owns no Div.
crucible_neg_compile_test(neg_schema_table_seal_no_context
  "no matching function for call to .crucible::SchemaTableOf<512, [0-9]+>::seal\\(\\)."
  "neg_schema_table_seal_no_context.cpp:15")
crucible_neg_compile_test(neg_schema_table_seal_no_div
  "no matching function for call to .crucible::SchemaTableOf<512, [0-9]+>::seal\\(const fixy::ColdInitCtx&\\)."
  "satisfaction of .CtxMaySpinForSeal<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, ")
crucible_neg_compile_test(neg_schema_register_no_context
  "no matching function for call to .crucible::SchemaTableOf<512, [0-9]+>::register_name\\(const fixy::ScopedView<"
  "neg_schema_register_no_context.cpp:18")
crucible_neg_compile_test(neg_schema_register_no_div
  "no matching function for call to .crucible::SchemaTableOf<512, [0-9]+>::try_enter_write_section\\(const fixy::ColdInitCtx&\\)."
  "satisfaction of .CtxMayEnterWriteSection<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, ")

# An internal name is a text of the program image on a constant hash: its
# constructor is consteval.  A copy of a foreign text in a buffer, the old
# route of the boxed fallback, is no constant, and a part with a zero or the
# hash zero stops the check of the constructor.
crucible_neg_compile_test(neg_schema_internal_name_from_foreign_copy
  "call to consteval function .crucible::InternalSchemaName\\(crucible::SchemaHash\\(66\\), full_name.foundation::core::FixedText<64>::view\\(\\)\\). is not a constant expression"
  "the value of .full_name. is not usable in a constant expression")
crucible_neg_compile_test(neg_schema_internal_name_holds_zero
  "call to non-.constexpr. function .void crucible::detail::internal_schema_name_holds_a_zero_byte\\(\\)."
  "neg_schema_internal_name_holds_zero.cpp:24")
crucible_neg_compile_test(neg_schema_internal_name_zero_hash
  "call to non-.constexpr. function .void crucible::detail::internal_schema_name_has_the_zero_hash\\(\\)."
  "neg_schema_internal_name_zero_hash.cpp:17")

# The names and schemas in the two tables come from the ops that a Vigil
# records, so a mutable view, and a trace load that registers names, ask
# for the context of a Vigil's producer claim.
crucible_neg_compile_test(neg_schema_mint_mutable_view_unbranded_ctx
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_schema_mint_mutable_view_unbranded_ctx.cpp:11")
crucible_neg_compile_test(neg_schema_mint_mutable_view_other_brand
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Stranger>, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_schema_mint_mutable_view_other_brand.cpp:15")
crucible_neg_compile_test(neg_ckernel_mint_mutable_view_unbranded_ctx
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_ckernel_mint_mutable_view_unbranded_ctx.cpp:11")
crucible_neg_compile_test(neg_ckernel_mint_mutable_view_other_brand
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Stranger>, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_ckernel_mint_mutable_view_other_brand.cpp:15")
crucible_neg_compile_test(neg_trace_loader_names_unbranded_ctx
  "no matching function for call to .load_trace.const fixy::TestRunnerCtx&, foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >"
  "to type .const crucible::VigilFgCtx&."
  "neg_trace_loader_names_unbranded_ctx.cpp:15")
crucible_neg_compile_test(neg_trace_loader_names_other_brand
  "no matching function for call to .load_trace.const fixy::TestRunnerCtx&, foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Stranger>, foundation::effects::Row<> >"
  "to type .const crucible::VigilFgCtx&."
  "neg_trace_loader_names_other_brand.cpp:17")
# A trace load reads a file, so it asks for a context that owns IO and
# Block.  The foreground context of a Vigil owns neither.
crucible_neg_compile_test(neg_trace_loader_refuses_foreground_io
  "no matching function for call to .load_trace.foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<crucible::Vigil>, foundation::effects::Row<> >"
  "required for the satisfaction of .CtxFitsTraceLoad<Ctx>."
  "neg_trace_loader_refuses_foreground_io.cpp:13")

# The view mints of PoolAllocator and ReplayEngine.  A pool has a view for each
# of its two states, and the engine has one view.  Two fixtures per mint:
#   * _cross_carrier: the view is offered where a CKernelTable view is
#     required, and the two fixy::ScopedView instantiations do not
#     convert, so the carrier is locked into the type.
#   * _in_field: a class that stores the view fails the field audit
#     no_scoped_view_field_check, which sees through the view alias.

crucible_neg_compile_test(neg_pool_allocator_bytes_write
  "binding reference of type .uint8_t&. \\{aka .unsigned char&.\\} to .const unsigned char. discards qualifiers"
  "neg_pool_allocator_bytes_write\\.cpp:13:48: error")
crucible_neg_compile_test(neg_pool_allocator_bytes_fill
  "no matching function for call to .fill\\(foundation::core::View<const unsigned char"
  "the expression .!\\(is_const_v<T>\\) \\[with T = const unsigned char\\]. evaluated to .false.")
crucible_neg_compile_test(neg_pool_allocator_addresses_escape
  "no matching function for call to .crucible::PoolAllocator::with_addresses\\("
  "PoolColumnBody<.*lambda.*>")
crucible_neg_compile_test(neg_pool_allocator_addresses_body_writes_pool
  "no matching function for call to .crucible::PoolAllocator::with_addresses\\("
  "ReachesNoWriterOf<.*HeapColumnsOf<foundation::core::Alloc, foundation::core::Option<foundation::core::RunAddress>, crucible::TensorDevice")
crucible_neg_compile_test(neg_pool_allocator_addresses_of_temporary
  "use of deleted function .void crucible::PoolAllocator::with_addresses\\("
  "a temporary pool releases its memory at the end of the statement")
# A pooled slot of a planned pool has no address and no bytes, and the proof of a
# block ends with the block.
crucible_neg_compile_test(neg_pool_allocator_pooled_read_with_planned_view
  "neg_pool_allocator_pooled_read_with_planned_view\\.cpp:11:[0-9]+: error: "
  "neg_pool_allocator_pooled_read_with_planned_view\\.cpp:16:[0-9]+: error: ")
crucible_neg_compile_test(neg_pool_allocator_backed_view_past_the_block
  "neg_pool_allocator_backed_view_past_the_block\\.cpp:13:[0-9]+: error: this use reads a borrow of pool in backed"
  "neg_pool_allocator_backed_view_past_the_block\\.cpp:20:[0-9]+: error: this use reads a borrow of pool in backed")
crucible_neg_compile_test(neg_pool_allocator_slot_address_in_the_next_plan
  "neg_pool_allocator_slot_address_in_the_next_plan\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of pool in address"
  "after a call of crucible::PoolAllocator::detach with pool")
crucible_neg_compile_test(neg_pool_allocator_mint_backed_view_cross_carrier
  "invalid initialization of reference of type .const crucible::CKernelTable::MutableView&."
  "from expression of type .crucible::BackedPoolView.")
crucible_neg_compile_test(neg_pool_allocator_mint_backed_view_in_field
  "static assertion failed: Type contains a fixy::ScopedView<> in some field"
  "! fixy::contains_scoped_view<OffendingPoolContainer>\\(\\). evaluates to false"
  "neg_pool_allocator_mint_backed_view_in_field\\.cpp:13:[0-9]+: error: this function gives back a borrow of the local pool")
# The walk of the roster test of the product borrows stops at a planted class that
# holds a View with no row, and at a planted class that the unit cannot read.
crucible_neg_compile_test(neg_product_class_borrow_without_row
  "static assertion failed: the product class crucible::BorrowRosterProbe holds a borrow in its part crucible::BorrowRosterProbe::held and has no row in kBorrowRoster"
  "the product class crucible::BorrowRosterUnreadProbe is not complete in this unit, so the walk cannot read it")

crucible_neg_compile_test(neg_replay_engine_mint_active_view_cross_carrier
  "invalid initialization of reference of type .const crucible::CKernelTable::MutableView&."
  "from expression of type .fixy::ScopedView<crucible::ReplayEngine, crucible::engine_state::Active>.")
crucible_neg_compile_test(neg_replay_engine_mint_active_view_in_field
  "static assertion failed: Type contains a fixy::ScopedView<> in some field"
  "! fixy::contains_scoped_view<OffendingEngineContainer>\\(\\). evaluates to false")

# The compiled scope of a context (with_compiled) lends the doors of the compiled
# mode to a body for one call, and no proof of the mode outlives the scope.
#   * neg_crucible_context_compiled_body_reaches_its_context,
#     neg_crucible_context_compiled_body_reaches_a_second_context and
#     neg_crucible_context_compiled_body_changes_the_mode: a body reaches no
#     context, by a capture, by a reference to const or through a member of a
#     holder, so no body changes the mode or opens a second scope.
#   * neg_crucible_context_scope_leaves_its_body,
#     neg_crucible_context_scope_gives_an_address and
#     neg_crucible_context_scope_copied: the scope and an address of the pool do
#     not leave the body.
crucible_neg_compile_test(neg_crucible_context_compiled_body_reaches_its_context
  "use of deleted function .void crucible::CrucibleContext::with_compiled\\(Body&&\\) &"
  "a body of with_compiled reaches a context")
crucible_neg_compile_test(neg_crucible_context_compiled_body_reaches_a_second_context
  "use of deleted function .void crucible::CrucibleContext::with_compiled\\(Body&&\\) &"
  "a body of with_compiled reaches a context")
crucible_neg_compile_test(neg_crucible_context_compiled_body_changes_the_mode
  "use of deleted function .void crucible::CrucibleContext::with_compiled\\(Body&&\\) &"
  "a body of with_compiled reaches a context")
crucible_neg_compile_test(neg_crucible_context_scope_leaves_its_body
  "no matching function for call to .crucible::CrucibleContext::with_compiled\\("
  "CompiledBody"
  "no operand of the disjunction is satisfied")
crucible_neg_compile_test(neg_crucible_context_scope_gives_an_address
  "no matching function for call to .crucible::CrucibleContext::with_compiled\\("
  "CompiledBody"
  "no operand of the disjunction is satisfied")
# The proof of a matched op: only the engine makes one, and no body of a
# compiled scope gives one back.
crucible_neg_compile_test(neg_replay_matched_op_built_outside_engine
  "is private within this context"
  "crucible::MatchedOp::MatchedOp\\(foundation::core::Ref<const crucible::TraceEntry")
crucible_neg_compile_test(neg_replay_matched_op_leaves_compiled_scope
  "no matching function for call to .crucible::CrucibleContext::with_compiled\\("
  "CompiledBody"
  "no operand of the disjunction is satisfied")
crucible_neg_compile_test(neg_crucible_context_scope_copied
  "use of deleted function .crucible::CompiledScope::CompiledScope\\(const crucible::CompiledScope&\\)."
  "a compiled scope lives for the call of the body of with_compiled")
# The plan that a scope holds is the proof of the compiled mode, so only
# with_compiled makes a scope, from the plan of its own context.
crucible_neg_compile_test(neg_crucible_context_scope_built_outside
  "is private within this context"
  "crucible::CompiledScope::CompiledScope\\(crucible::CrucibleContext&, crucible::DagRef<const crucible::MemoryPlan>\\)")

# A context binds its table of leases at its construction, and the guard of
# each activation holds its lease in that table.
#   * neg_crucible_context_used_past_the_end_of_its_table: the marked
#     constructor gives the context the loan of the table, so a use of the
#     context after the end of the table in the same body is refused.
#   * neg_crucible_context_of_a_temporary_table: a temporary table binds to the
#     deleted twin of the constructor.
#   * neg_crucible_context_of_static_storage: a context of static storage, a
#     second name that no capture of a body shows, reaches the SlotMap of its
#     table, so brand-escape refuses a use of it.
#   * neg_sibling_table_ends_before_its_context: a holder in the shape of a
#     Vigil that declares the table after the reader of it, so the table ends
#     first.
#   * neg_sibling_state_of_a_moved_holder: a holder of a state and a Ref of it,
#     whose move the compiler writes, so the Ref names the state of the old
#     object.
crucible_neg_compile_test(neg_sibling_table_ends_before_its_context
  "neg_sibling_table_ends_before_its_context\\.cpp:[0-9]+:[0-9]+: error: this store keeps a borrow of this->held_ in this->reader_.table"
  "this->held_ ends before this->reader_")
crucible_neg_compile_test(neg_sibling_state_of_a_moved_holder
  "neg_sibling_state_of_a_moved_holder\\.cpp:[0-9]+:[0-9]+: error: this store keeps a borrow of this->state_ in this->reader_"
  "a copy or a move of .anonymous.::MovesWithItsRef leaves the borrow with the old object")
crucible_neg_compile_test(neg_crucible_context_used_past_the_end_of_its_table
  "neg_crucible_context_used_past_the_end_of_its_table\\.cpp:[0-9]+:[0-9]+: error: this use reads a borrow of table in ctx"
  "after an assignment of table")
crucible_neg_compile_test(neg_crucible_context_of_a_temporary_table
  "use of deleted function .crucible::CrucibleContext::CrucibleContext\\(foundation::effects::Alloc, crucible::HeldRegions&&, crucible::ReplayUse\\)."
  "a temporary table ends at the end of the statement")
crucible_neg_compile_test(neg_crucible_context_of_static_storage
  "neg_crucible_context_of_static_storage\\.cpp:[0-9]+:[0-9]+: error: a member arena tag does not name exactly one member"
  "g_context, an object of static or thread storage duration that reaches the arena")

# A body of with_output_views opens no second frame of the outputs: the frame
# door of the pair of the pool refuses a capture of the scope, and the step of the
# windows of the outputs then has no answer to give.
crucible_neg_compile_test(neg_crucible_context_nested_output_views
  "no matching function for call to .foundation::core::Paired<foundation::AnyAlignedBytes<256>, crucible::PoolSlots>::with_storage_mut\\("
  "no matching function for call to .foundation::core::Result<foundation::core::FixedList<foundation::ByteWindow, 8>, crucible::OutputRefusal>::and_then\\("
  "required for the satisfaction of .StoresNoBorrowOutside<Body>.")

# The bytes of a slot need the proof that the replay compares its tensors
# (ComparedTensors), and only the scope of the kernels gives it.
#   * neg_crucible_context_input_view_without_compare and
#     neg_crucible_context_output_views_without_compare: the doors of the bytes
#     take the proof.
#   * neg_crucible_context_compared_tensors_of_a_follower,
#     neg_crucible_context_compared_tensors_of_a_context and
#     neg_crucible_context_compared_tensors_built_outside: the scope that each
#     context lends gives no proof, a context gives none, and no other code makes
#     one.
#   * neg_crucible_context_kernels_body_reaches_its_context: the body of the scope
#     of the kernels reaches no context.
crucible_neg_compile_test(neg_crucible_context_input_view_without_compare
  "no matching function for call to .crucible::CompiledScope::input_view<float>\\("
  "const crucible::PoolAllocator::BackedView&, const crucible::ComparedTensors&\\) const &")
crucible_neg_compile_test(neg_crucible_context_output_views_without_compare
  "no matching function for call to .crucible::CompiledScope::with_output_views<float>\\("
  "const crucible::PoolAllocator::BackedView&, const crucible::ComparedTensors&, Body&&\\) &")
crucible_neg_compile_test(neg_crucible_context_compared_tensors_of_a_follower
  "no matching function for call to .mint_compared_tensors\\(crucible::CompiledScope&\\)."
  "required for the satisfaction of .ComparingScope<Scope>.")
crucible_neg_compile_test(neg_crucible_context_compared_tensors_of_a_context
  "no matching function for call to .mint_compared_tensors\\(const crucible::CrucibleContext&\\)."
  "required for the satisfaction of .ComparingScope<Scope>.")
crucible_neg_compile_test(neg_crucible_context_compared_tensors_built_outside
  "crucible::ComparedTensors::ComparedTensors\\(\\). is private within this context"
  "neg_crucible_context_compared_tensors_built_outside\\.cpp:11:")
crucible_neg_compile_test(neg_crucible_context_kernels_body_reaches_its_context
  "use of deleted function .void crucible::CrucibleContext::with_kernels\\(Body&&\\) &"
  "a body of with_kernels reaches a context")

# A caller registers the address of an external slot only through the door
# that reads the plan of the active region, and it reads the result.
#   * neg_crucible_context_external_slot_id_is_private: no code outside the
#     context keeps the id of an external slot of one activation.
#   * neg_crucible_context_unchecked_register_of_a_slot_id: the door that reads
#     no plan takes no SlotId.
#   * neg_crucible_context_register_external_unread_refusal: the result of
#     the checked door is not discarded.
crucible_neg_compile_test(neg_crucible_context_external_slot_id_is_private
  "class crucible::CrucibleContext::ExternalSlotId. is private within this context"
  "neg_crucible_context_external_slot_id_is_private\\.cpp:11:")
crucible_neg_compile_test(neg_crucible_context_unchecked_register_of_a_slot_id
  "cannot convert .crucible::SlotId. to .crucible::CrucibleContext::ExternalSlotId."
  "neg_crucible_context_unchecked_register_of_a_slot_id\\.cpp:20:")
crucible_neg_compile_test(neg_crucible_context_register_external_unread_refusal
  "ignoring return value of .*crucible::CompiledScope::register_external\\(crucible::SlotId, crucible::TensorData"
  "neg_crucible_context_register_external_unread_refusal\\.cpp:18:")

# A context holds the key of its doors, and no door takes a key.  A door that
# changes the mode or reads an address takes a mutable name of the context,
# and in product code only the replay state of a Vigil holds one.
#   * neg_crucible_context_key_brand_private: no code outside the context names
#     the brand of its key.
#   * neg_vigil_context_read_changes_the_mode and
#     neg_vigil_context_read_gives_an_address: Vigil::context() gives the
#     context only for a read of its state.
#   * neg_vigil_scope_context_changes_the_mode: a body in a member of the Vigil
#     that captures nothing gets the context from the scope only for a read.
#   * neg_vigil_body_reaches_the_replay_context: the context is a private member
#     of the replay state of the Vigil.
crucible_neg_compile_test(neg_crucible_context_key_brand_private
  "using crucible::CrucibleContext::key_brand = struct foundation::core::HolderKey<crucible::CrucibleContext>::brand. is private within this context"
  "neg_crucible_context_key_brand_private\\.cpp:12:")
crucible_neg_compile_test(neg_vigil_context_read_changes_the_mode
  "passing .const crucible::CrucibleContext. as .this. argument discards qualifiers"
  "in call to .void crucible::CrucibleContext::deactivate\\(\\).")
crucible_neg_compile_test(neg_vigil_context_read_gives_an_address
  "passing .const crucible::CrucibleContext. as .this. argument discards qualifiers"
  "crucible::CrucibleContext::read_slot_address")
crucible_neg_compile_test(neg_vigil_scope_context_changes_the_mode
  "passing .const crucible::CrucibleContext. as .this. argument discards qualifiers"
  "in call to .void crucible::CrucibleContext::deactivate\\(\\).")
crucible_neg_compile_test(neg_vigil_body_reaches_the_replay_context
  "crucible::CrucibleContext crucible::Vigil::ReplayState::ctx_. is private within this context"
  "neg_vigil_body_reaches_the_replay_context\\.cpp:17:")

# A door of the replay state that can publish a mode takes the proof of the
# writer of the mode (ModeProof of crucible/Vigil.h).
#   * neg_vigil_mode_write_without_the_context: a stop with no foreground
#     context has no proof.
#   * neg_vigil_mode_write_with_the_record_proof: the proof of the record path
#     has a different role.
crucible_neg_compile_test(neg_vigil_mode_write_without_the_context
  "no matching function for call to .crucible::Vigil::ReplayState::deactivate\\(\\)."
  "candidate expects 1 argument, 0 provided")
crucible_neg_compile_test(neg_vigil_mode_write_with_the_record_proof
  "neg_vigil_mode_write_with_the_record_proof\\.cpp:17:[0-9]+: error: cannot convert .foundation::SoleWriterProof<foundation::effects::host::ProducerClaim<crucible::Vigil>, crucible::RecordProducerRole>"
  "initializing argument 1 of .void crucible::Vigil::ReplayState::deactivate\\(const crucible::ModeProof&\\).")

# The bytes of an external slot are in the pool only for the time of a body, and
# the scope owns their blocks for that time, so no read reads ended memory.
#   * neg_crucible_context_external_blocks_named: the door takes the blocks by
#     move, so no name of one is in the body.
#   * neg_crucible_context_external_blocks_of_temporary: the door lends a context
#     that has a name.
#   * neg_crucible_context_external_blocks_body_holds_the_context: the body
#     reaches no context, as the body of with_compiled.
#   * neg_crucible_context_external_blocks_body_holds_a_view_slot: the body holds
#     no reference to a class that can store a View.
#   * neg_crucible_context_external_blocks_body_gives_a_view: the result of the
#     body holds no View.
#   * neg_crucible_context_foreign_views_without_licence and
#     neg_crucible_context_foreign_views_other_licence: the bytes of an owner
#     outside the program need the licence of the caller.
#   * neg_crucible_context_foreign_views_named: the door takes the list of the
#     Views by move, so no other name of it changes an entry in the body.
#   * neg_pool_allocator_external_bytes_are_private: only the context gives bytes
#     to its pool.
crucible_neg_compile_test(neg_crucible_context_external_blocks_named
  "use of deleted function .void crucible::CompiledScope::with_external_blocks\\("
  "with_external_blocks takes the blocks into its frame and gives them back")
crucible_neg_compile_test(neg_crucible_context_external_blocks_of_temporary
  "use of deleted function .void crucible::CrucibleContext::with_compiled\\(Body&&\\) &&"
  "a temporary context releases its pool at the end of the statement")
crucible_neg_compile_test(neg_crucible_context_external_blocks_body_holds_the_context
  "no matching function for call to .crucible::CompiledScope::with_external_blocks\\("
  "ExternalScopeBody"
  "ReachesNoLoanKey")
crucible_neg_compile_test(neg_crucible_context_external_blocks_body_holds_a_view_slot
  "no matching function for call to .crucible::CompiledScope::with_external_blocks\\("
  "ExternalScopeBody"
  "StoresNoBorrowOutside")
crucible_neg_compile_test(neg_crucible_context_external_blocks_body_gives_a_view
  "no matching function for call to .crucible::CompiledScope::with_external_blocks\\("
  "ExternalScopeBody"
  "no operand of the disjunction is satisfied")
crucible_neg_compile_test(neg_crucible_context_foreign_views_without_licence
  "use of deleted function .void crucible::CompiledScope::with_foreign_views\\("
  "name the licence foreign_block_stays")
crucible_neg_compile_test(neg_crucible_context_foreign_views_other_licence
  "no matching function for call to .crucible::CompiledScope::with_foreign_views<"
  "ForeignViewLicence")
crucible_neg_compile_test(neg_crucible_context_foreign_views_named
  "use of deleted function .void crucible::CompiledScope::with_foreign_views\\("
  "with_foreign_views takes the list of the Views into its frame and gives it back")
crucible_neg_compile_test(neg_pool_allocator_external_bytes_are_private
  "void crucible::PoolAllocator::register_external_bytes_\\(.*is private within this context"
  "neg_pool_allocator_external_bytes_are_private\\.cpp:11:")
crucible_neg_compile_test(neg_replay_engine_active_view_unbranded_ctx
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_replay_engine_active_view_unbranded_ctx.cpp:12")
crucible_neg_compile_test(neg_replay_engine_active_view_other_brand
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Stranger>, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_replay_engine_active_view_other_brand.cpp:16")
crucible_neg_compile_test(neg_pool_allocator_planned_view_unbranded_ctx
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_pool_allocator_planned_view_unbranded_ctx.cpp:11")
crucible_neg_compile_test(neg_pool_allocator_planned_view_other_brand
  "cannot convert .foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Stranger>, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_pool_allocator_planned_view_other_brand.cpp:15")
# Each of these members has a deleted `&&` twin.  A call with the wrong
# context then finds no match, and a note names the refused conversion.
crucible_neg_compile_test(neg_vigil_output_ptr_unbranded_ctx
  "\\(type .foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >.\\) to type .const crucible::VigilFgCtx&."
  "neg_vigil_output_ptr_unbranded_ctx.cpp:12")
# op_record_stack() hands out the stack into which the producer thread
# writes the records of an op, so it asks for the same context.
crucible_neg_compile_test(neg_vigil_op_record_stack_unbranded_ctx
  "no known conversion for argument 1 from .foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_vigil_op_record_stack_unbranded_ctx.cpp:12")
crucible_neg_compile_test(neg_vigil_op_record_stack_other_brand
  "no known conversion for argument 1 from .foundation::effects::Ctx<foundation::effects::ctx_cap::BrandedFg<.anonymous.::Stranger>, foundation::effects::Row<> >. to .const crucible::VigilFgCtx&."
  "neg_vigil_op_record_stack_other_brand.cpp:16")
# A frame door of the record stack gives its slots back when its arm
# returns, so no View of the slots leaves the arm: the store twin and the
# result twin of the window door give their reasons.
crucible_neg_compile_test(neg_op_record_frame_view_kept
  "use of deleted function .void foundation::core::WindowStack<T, N>::with_window\\(foundation::core::WindowCount, OnOpen&&, OnClosed&&\\) &"
  "a body of a frame door stores no borrow outside the frame")
crucible_neg_compile_test(neg_op_record_frame_gives_view
  "use of deleted function .void foundation::core::WindowStack<T, N>::with_window\\(foundation::core::WindowCount, OnOpen&&, OnClosed&&\\) &"
  "the result of a frame door leaves the frame, so it holds no reference and no address")
crucible_neg_compile_test(neg_vigil_mint_producer_context_const
  "passing .const crucible::Vigil. as .this. argument discards qualifiers"
  "neg_vigil_mint_producer_context_const.cpp:10")
crucible_neg_compile_test(neg_vigil_producer_context_to_unbranded_gate
  "invalid initialization of reference of type .const fixy::HotFgCtx&."
  "from expression of type .crucible::VigilFgCtx."
  "neg_vigil_producer_context_to_unbranded_gate.cpp:17")

# [GCC-WRAPPER-TEXT] Same class as schema/ckernel above — production-
# side overload-set rejection in Cipher.  Same accepted-intrinsic
# rationale.
crucible_neg_compile_test(neg_cipher_wrong_tag
  "cannot convert .st_view. .type .fixy::ScopedView<crucible::SchemaTableOf<512, [0-9]+>, crucible::schema_state::Sealed, foundation::brand::DefaultBrand>.. to type .const crucible::Cipher::OpenView&."
  "aka .const fixy::ScopedView<crucible::Cipher, crucible::cipher_state::Open>&.")

# deserialize_federation_entry takes the peer token of the reading
# organization.  A call with no token, or with the token of another
# organization, does not compile.
crucible_neg_compile_test(neg_federation_deserialize_without_permission
    "no matching function for call to .deserialize_federation_entry\\(foundation::core::View<const std::byte, 32>, uint16_t\\)."
    "deserialize_federation_entry\\(const foundation::permissions::Permission<foundation::permissions::tag::FederatedPeer<Org>, Brand>&,")
crucible_neg_compile_test(neg_federation_deserialize_wrong_org_permission
    "no matching function for call to .deserialize_federation_entry<OrgB>\\(foundation::permissions::Permission<foundation::permissions::tag::FederatedPeer<OrgA>,"
    "mismatched types .OrgB. and .OrgA.")
# A getter that lends a part of its object takes a named object, so no View and
# no Ref names a part of a temporary object that has ended.
crucible_neg_compile_test(neg_federation_key_digest_of_a_temporary
    "use of deleted function .void crucible::cipher::federation::FederationKey::digest\\(\\) const &&"
    "this getter lends a part of its object, and a temporary object ends at the end of the full expression: name the object first")
# The two kinds of ids of crucible/perf/GlobalId.h.  The options of a load take no
# id of getpid, and the ids of getpid and gettid make no GlobalTask.
crucible_neg_compile_test(neg_perf_load_watches_a_local_process
    "could not convert .foundation::core::some<fixy::process::ProcessId>"
    "to .Option<foundation::core::Ref<const crucible::perf::detail::GlobalTask>>.")
crucible_neg_compile_test(neg_perf_global_task_of_local_ids
    "crucible::perf::detail::GlobalTask::GlobalTask\\(crucible::perf::detail::CallerIds\\). is private within this context"
    "GlobalTask.h:[0-9]+:[0-9]+: note: declared private here")
# The facts of a load stay in the frame of with_load_facts: no result of its body
# and no capture carries them out.
crucible_neg_compile_test(neg_perf_load_facts_as_a_result
    "use of deleted function .void crucible::perf::detail::with_load_facts"
    "the result of a frame door leaves the frame, so it holds no reference and no address")
crucible_neg_compile_test(neg_perf_load_facts_in_a_capture
    "use of deleted function .void crucible::perf::detail::with_load_facts"
    "a body of a frame door stores no borrow outside the frame")
crucible_neg_compile_test(neg_perf_senses_hub_of_a_temporary
    "use of deleted function .void crucible::perf::Senses::sense_hub\\(\\) const &&"
    "this getter lends a part of its object, and a temporary object ends at the end of the full expression: name the object first")

crucible_neg_compile_test(neg_vigil_copy_attempt
    "use of deleted function .crucible::Vigil::Vigil\\(const crucible::Vigil&\\)."
    "the Refs of bg_ name the sides of ring_ and meta_log_ of this Vigil, so a Vigil has no copy")

# A Vigil comes only from its three mints, and each mint takes only the startup
# load context: the start seals two tables and can open a store.
crucible_neg_compile_test(neg_vigil_direct_construction
    "is private within this context"
    "crucible::Vigil::Vigil\\(Config, const fixy::InitLoadCtx&, Parts, foundation::core::Option<WatchdogStart>, OnRefusal\\).")
crucible_neg_compile_test(neg_vigil_boxed_mint_hot_fg_ctx
    "no matching function for call to .mint_boxed_vigil\\(const fixy::HotFgCtx&, <brace-enclosed initializer list>\\)."
    "required for the satisfaction of .CtxFitsVigil<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_vigil_boxed_mint_bg_ctx
    "no matching function for call to .mint_boxed_vigil\\(const fixy::BgLoadCtx&, <brace-enclosed initializer list>\\)."
    "required for the satisfaction of .CtxFitsVigil<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_vigil_mint_hot_fg_ctx
    "no matching function for call to .mint_vigil\\(const fixy::HotFgCtx&, <brace-enclosed initializer list>\\)."
    "required for the satisfaction of .CtxFitsVigil<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")
crucible_neg_compile_test(neg_vigil_mint_bg_ctx
    "no matching function for call to .mint_vigil\\(const fixy::BgLoadCtx&, <brace-enclosed initializer list>\\)."
    "required for the satisfaction of .CtxFitsVigil<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Bg,")
crucible_neg_compile_test(neg_vigil_watchdog_mint_cold_init_ctx
    "no matching function for call to .mint_vigil_with_deadline_watchdog\\(const fixy::ColdInitCtx&, <brace-enclosed initializer list>, const foundation::os::RootSetRef&, crucible::warden::Policy\\)."
    "required for the satisfaction of .CtxFitsVigil<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Init, foundation::effects::Row<foundation::effects::Effect::Init, foundation::effects::Effect::Alloc, foundation::effects::Effect::IO> >\\]")
crucible_neg_compile_test(neg_vigil_watchdog_mint_bare_path
    "no matching function for call to .mint_vigil_with_deadline_watchdog\\(const fixy::InitLoadCtx&, <brace-enclosed initializer list>, const foundation::os::RootSetRef&, crucible::warden::Policy, "
    "to type .const crucible::warden::ThreadFolder&.")
crucible_neg_compile_test(neg_vigil_watchdog_mint_hot_fg_ctx
    "no matching function for call to .mint_vigil_with_deadline_watchdog\\(const fixy::HotFgCtx&, <brace-enclosed initializer list>, const foundation::os::RootSetRef&, crucible::warden::Policy\\)."
    "required for the satisfaction of .CtxFitsVigil<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::ctx_cap::Fg, foundation::effects::Row<> >\\]")

# Vigil::AlignmentPos is fixy::Refined<bounded_above<5>, uint8_t>, and
# Vigil::alignment_pos_at is its one door.  A constant above the bound
# stops the constant evaluation of the mint.  The first fixture passes 6,
# one past the bound.  The second passes 255, the largest byte.
crucible_neg_compile_test(neg_vigil_alignment_pos_above_max
    "in .constexpr. expansion of .crucible::Vigil::alignment_pos_at\\(6\\)."
    "in .constexpr. expansion of .fixy::mint_refined<BoundedAbove<5>\\(\\), unsigned char>\\(pos\\)."
    "error: .__builtin_trap\\(\\). is not a constant expression")
crucible_neg_compile_test(neg_vigil_alignment_pos_uint8_max
    "in .constexpr. expansion of .crucible::Vigil::alignment_pos_at\\(255\\)."
    "in .constexpr. expansion of .fixy::mint_refined<BoundedAbove<5>\\(\\), unsigned char>\\(pos\\)."
    "error: .__builtin_trap\\(\\). is not a constant expression")

# ── PermissionedMetaLog role-discrimination tests ─────────────────
#
# MetaLog is append-only on the foreground side and drain-only on the
# background side.  The permissioned facade makes that distinction
# structural rather than convention-based.  Each fixture opens a frame of the
# log and calls the member in the body, on the handle of the frame.
crucible_neg_compile_test(neg_metalog_producer_drain
    "has no member named .try_drain_one."
    ".class crucible::MetaLogProducerHandle<.anonymous.::Tag, foundation::permissions::<lambda\\(\\)>, .* >. has no member")
crucible_neg_compile_test(neg_metalog_producer_try_append_pure_test_row
    "no matching function for call to .crucible::MetaLogProducerHandle<.anonymous.::Tag, foundation::permissions::<lambda\\(\\)>, .* >::try_append_pure\\(const fixy::TestRunnerCtx&"
    "satisfaction of .IsPure<foundation::effects::row_type_of_t<CtxT?> >. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, ")
crucible_neg_compile_test(neg_metalog_producer_try_append_pure_narrowed_test
    "no matching function for call to .crucible::MetaLogProducerHandle<.anonymous.::Tag, foundation::permissions::<lambda\\(\\)>, .* >::try_append_pure\\(foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<> >"
    "satisfaction of .CtxHasPureSource<Ctx>. \\[with Ctx = foundation::effects::Ctx<foundation::effects::Test, foundation::effects::Row<> >\\]")

crucible_neg_compile_test(neg_metalog_consumer_append
    "has no member named .try_append."
    ".class crucible::MetaLogConsumerHandle<.anonymous.::Tag, foundation::permissions::<lambda\\(\\)>, .* >. has no member")

# The consumer handle moves its tail only through the release of a read,
# which checks the floor against the head.  A step door with no compare moved
# the tail past the head, and the next drain copied unpublished slots.
crucible_neg_compile_test(neg_metalog_consumer_advance_tail
    "has no member named .advance_tail."
    ".class crucible::MetaLogConsumerHandle<.anonymous.::Tag, foundation::permissions::<lambda\\(\\)>, .* >. has no member")

# Each append of the producer endpoint takes the context of the caller, so
# the gate binds each caller.  The two fixtures call an append with no
# context, which an endpoint with an ungated append beside its gate admitted.
crucible_neg_compile_test(neg_metalog_producer_ungated_append
    "has no member named .try_append.. did you mean"
    ".class crucible::MetaLogProducerHandle<.anonymous.::Tag, foundation::permissions::<lambda\\(\\)>, .* >. has no member")
crucible_neg_compile_test(neg_metalog_producer_ungated_append_one
    "has no member named .try_append_one."
    ".class crucible::MetaLogProducerHandle<.anonymous.::Tag, foundation::permissions::<lambda\\(\\)>, .* >. has no member")

# Only the producer claim of the Vigils makes the proof of the record path, so
# a caller outside the claim builds none, and the claim of another brand gives
# a proof that the trace ring and the metadata log refuse.
crucible_neg_compile_test(neg_record_proof_outside_claim
    "is private within this context"
    "SoleWriterProof<Owner, Role>::SoleWriterProof\\(\\) .with Owner = foundation::effects::host::ProducerClaim<crucible::Vigil>. Role = crucible::RecordProducerRole."
    "neg_record_proof_outside_claim\\.cpp:[0-9]+:[0-9]+: error")
crucible_neg_compile_test(neg_record_proof_other_brand
    "cannot convert .* \\(type .foundation::SoleWriterProof<foundation::effects::host::ProducerClaim<neg_fixture::Stranger>, crucible::RecordProducerRole>.\\)"
    "to type .const foundation::SoleWriterProof<foundation::effects::host::ProducerClaim<crucible::Vigil>, crucible::RecordProducerRole>&.")

# No reader gets a reference into a slot of the log.  The producer writes a new
# record into a slot after the consumer releases it, so a reader copies.
crucible_neg_compile_test(neg_meta_log_reference_read
    "has no member named .at."
    ".struct crucible::MetaLog. has no member")
crucible_neg_compile_test(neg_metalog_consumer_reference_read
    "has no member named .at."
    ".class crucible::MetaLogConsumerHandle<.anonymous.::Tag, foundation::permissions::<lambda\\(\\)>, .* >. has no member")
# The MetaLog holds the ring of its records in a private FixedHeapArray, so no
# code outside the log names the ring, and none assigns it, which would free
# its storage.
crucible_neg_compile_test(neg_meta_log_buffer_assignment
    "crucible::MetaLog::records_. is private within this context"
    "neg_meta_log_buffer_assignment\\.cpp:17:[0-9]+: error:")
# An append of the log takes a MetaRun, a View of at most kMostMetaRunRecords
# records.  The door of a fixed extent takes an extent up to that bound and no
# dynamic extent.  The checked door takes the dynamic extent of a View of
# const records only.  A plain View converts to no run.
crucible_neg_compile_test(neg_meta_run_fixed_extent_past_capacity
    "no matching function for call to .mint_meta_run\\(PastCapacity&\\)."
    "the expression .Extent <= crucible::kMostMetaRunRecords \\[with Extent = 131073\\]. evaluated to .false.")
crucible_neg_compile_test(neg_meta_run_fixed_door_of_a_dynamic_view
    "no matching function for call to .mint_meta_run\\(foundation::core::View<const crucible::TensorMeta(, 18446744073709551615)?>&\\)."
    "constraints not satisfied")
crucible_neg_compile_test(neg_meta_run_checked_door_of_a_fixed_view
    "no matching function for call to .mint_checked_meta_run\\(FourRecords&\\)."
    "the expression .Extent == foundation::core::dynamic_extent \\[with Extent = 4\\]. evaluated to .false.")
crucible_neg_compile_test(neg_meta_run_checked_door_of_writable_records
    "no matching function for call to .mint_checked_meta_run\\(foundation::core::View<crucible::TensorMeta(, 18446744073709551615)?>&\\)."
    "types .const crucible::TensorMeta. and .crucible::TensorMeta. have incompatible cv-qualifiers")
crucible_neg_compile_test(neg_meta_log_append_of_a_plain_view
    "neg_meta_log_append_of_a_plain_view\\.cpp:[0-9]+:[0-9]+: error: cannot convert .const foundation::core::View<const crucible::TensorMeta(, 18446744073709551615)?>. to .crucible::MetaRun."
    "initializing argument 2 of .static crucible::MetaIndex crucible::MetaLog::try_append\\(Producer&, crucible::MetaRun\\).")
# copy_run and copy_record read the records of a PublishedRun, and a raw
# position of the log names no such run.  A read of copy_record past the head
# of an empty log gave a record with no refusal.
crucible_neg_compile_test(neg_meta_log_copy_run_raw_start
    "no matching function for call to .crucible::MetaLog::copy_run\\(crucible::MetaIndex, "
    "no known conversion for argument 1 from .crucible::MetaIndex. to .crucible::PublishedRun.")
crucible_neg_compile_test(neg_meta_log_copy_record_raw_index
    "no matching function for call to .crucible::MetaLog::copy_record\\(crucible::MetaIndex\\) const."
    "candidate expects 2 arguments, 1 provided")
# The mint of a published run takes the view of the consumer side, and no
# other reference to a log.
crucible_neg_compile_test(neg_meta_log_published_run_of_a_const_log
    "no matching function for call to .mint_published_run\\(const crucible::MetaLog&, crucible::MetaIndex, crucible::MetaIndex\\)."
    "constraints not satisfied")
crucible_neg_compile_test(neg_meta_log_published_run_of_another_view
    "no matching function for call to .mint_published_run\\(foundation::core::Ref<const crucible::MetaLog>&, crucible::MetaIndex, crucible::MetaIndex\\)."
    "constraints not satisfied")
# The step door of the tail compares nothing with the head, so it is private,
# and each release from outside goes through release_to.
crucible_neg_compile_test(neg_meta_log_advance_tail_by_a_step
    "is private within this context"
    "advance_tail_")

# HS14 for the two MetaLog session mints.  Each gate is one concept, and
# each fixture fails one clause of it: the context, the handle passed as
# an lvalue, a type that is not a permissioned log, and the handle of the
# other role.  Each fixture calls the mint in the body of a frame of the log.
crucible_neg_compile_test(neg_metalog_session_producer_not_a_context
    "no matching function for call to .mint_metalog_producer_session<"
    "satisfaction of .IsCtx<Ctx>. .with Ctx = int."
    "satisfaction of .CtxFitsMetaLogProducerSession<CtxT, Log, Handle>.")
crucible_neg_compile_test(neg_metalog_session_producer_lvalue_handle
    "no matching function for call to .mint_metalog_producer_session<"
    "satisfaction of .FrameProducerHandleOf<Handle, Log>. .with Handle = crucible::MetaLogProducerHandle<producer_lvalue_fixture::Tag, foundation::permissions::\\._anon_[0-9]+, .*>&. Log = crucible::PermissionedMetaLog<producer_lvalue_fixture::Tag"
    "satisfaction of .CtxFitsMetaLogProducerSession<CtxT, Log, Handle>.")
crucible_neg_compile_test(neg_metalog_session_consumer_not_a_log
    "no matching function for call to .mint_metalog_consumer_session<int>"
    "satisfaction of .MetaLogSessionSurface<Log>. .with Log = int."
    "satisfaction of .CtxFitsMetaLogConsumerSession<CtxT, Log, Handle>.")
crucible_neg_compile_test(neg_metalog_session_consumer_wrong_role
    "no matching function for call to .mint_metalog_consumer_session<"
    "satisfaction of .FrameConsumerHandleOf<Handle, Log>. .with Handle = crucible::MetaLogProducerHandle<consumer_wrong_role_fixture::Tag, foundation::permissions::\\._anon_[0-9]+, .*>. Log = crucible::PermissionedMetaLog<consumer_wrong_role_fixture::Tag"
    "satisfaction of .CtxFitsMetaLogConsumerSession<CtxT, Log, Handle>.")
crucible_neg_compile_test(neg_metalog_session_producer_not_a_log
    "no matching function for call to .mint_metalog_producer_session<int>"
    "satisfaction of .MetaLogSessionSurface<Log>. .with Log = int."
    "satisfaction of .CtxFitsMetaLogProducerSession<CtxT, Log, Handle>.")
crucible_neg_compile_test(neg_metalog_session_consumer_not_a_context
    "no matching function for call to .mint_metalog_consumer_session<"
    "satisfaction of .IsCtx<Ctx>. .with Ctx = int."
    "satisfaction of .CtxFitsMetaLogConsumerSession<CtxT, Log, Handle>.")
crucible_neg_compile_test(neg_metalog_session_consumer_lvalue_handle
    "no matching function for call to .mint_metalog_consumer_session<"
    "satisfaction of .FrameConsumerHandleOf<Handle, Log>. .with Handle = crucible::MetaLogConsumerHandle<consumer_lvalue_fixture::Tag, foundation::permissions::\\._anon_[0-9]+, .*>&. Log = crucible::PermissionedMetaLog<consumer_lvalue_fixture::Tag"
    "satisfaction of .CtxFitsMetaLogConsumerSession<CtxT, Log, Handle>.")
# A handle of the log binds the log, so it is a pole of a channel, and no
# mint that names its own protocol admits it.
crucible_neg_compile_test(neg_metalog_plain_session_over_a_handle
    "no matching function for call to .mint_session<fixy::session::Loop<fixy::session::Send<crucible::TensorMeta"
    "ReachesAChannelPole<Resource>. .with Resource = crucible::MetaLogProducerHandle<plain_handle_fixture::Tag, foundation::permissions::\\._anon_[0-9]+, .*>.")
crucible_neg_compile_test(neg_metalog_session_producer_wrong_role
    "no matching function for call to .mint_metalog_producer_session<"
    "satisfaction of .FrameProducerHandleOf<Handle, Log>. .with Handle = crucible::MetaLogConsumerHandle<producer_wrong_role_fixture::Tag, foundation::permissions::\\._anon_[0-9]+, .*>. Log = crucible::PermissionedMetaLog<producer_wrong_role_fixture::Tag"
    "satisfaction of .CtxFitsMetaLogProducerSession<CtxT, Log, Handle>.")

# The frame door of each role takes the Permission of its own role, and that
# parameter type is its whole admission.  Each fixture passes the Permission
# of the other role.
crucible_neg_compile_test(neg_metalog_producer_wrong_permission
    "no matching function for call to .with_producer\\(Log&, std::remove_reference<foundation::permissions::Permission<crucible::metalog_tag::Consumer<producer_wrong_permission_fixture::Tag>"
    "no known conversion for argument 2 from .*Permission<crucible::metalog_tag::Consumer<producer_wrong_permission_fixture::Tag>, foundation::permissions::<lambda\\(\\)> >.* to .foundation::permissions::Permission<crucible::metalog_tag::Producer<producer_wrong_permission_fixture::Tag>, foundation::permissions::<lambda\\(\\)> >&&")
crucible_neg_compile_test(neg_metalog_consumer_wrong_permission
    "no matching function for call to .with_consumer\\(Log&, std::remove_reference<foundation::permissions::Permission<crucible::metalog_tag::Producer<consumer_wrong_permission_fixture::Tag>"
    "no known conversion for argument 2 from .*Permission<crucible::metalog_tag::Producer<consumer_wrong_permission_fixture::Tag>, foundation::permissions::<lambda\\(\\)> >.* to .foundation::permissions::Permission<crucible::metalog_tag::Consumer<consumer_wrong_permission_fixture::Tag>, foundation::permissions::<lambda\\(\\)> >&&")

# SingletonInitGraph.h: the gate refuses a cycle, and it refuses an edge
# to a singleton that the registry does not hold.
crucible_neg_compile_test(neg_singleton_init_graph_cycle
    "template constraint failure for .template<class Registry, class Edges>  requires  AcyclicInitGraph<Registry, Edges> struct crucible::singleton_init_graph::init_graph."
    "the expression .\\(retires_each_node_<Registry>\\)\\(\\{\\}\\) \\[with Registry = foundation::reflect::Pack<fixy::atom::global::singleton<neg_singleton_init_graph_cycle_types::first_tag>.*\\]. evaluated to .false.")
crucible_neg_compile_test(neg_singleton_init_graph_unregistered_edge
    "template constraint failure for .template<class Registry, class Edges>  requires  AcyclicInitGraph<Registry, Edges> struct crucible::singleton_init_graph::init_graph."
    "required for the satisfaction of .EdgesNameRegisteredSingletons<Registry, Edges>. \\[with Registry = foundation::reflect::Pack<fixy::atom::global::singleton<neg_singleton_init_graph_unregistered_edge_types::registered_tag> >.*\\]"
    "the expression .edges_name_registered_<Registry, Edges> \\[with Registry = foundation::reflect::Pack<.*\\]. evaluated to .false.")

# ─── The proof of a held Vigil ─────────────────────────────────────
#
# A HeldVigil proves that the calling thread holds the live Vigil of a handle
# (vessel/torch/vigil_handles.h), so only the claim door of a slot of the table
# makes one, and it does not copy to another thread.
crucible_neg_compile_test(neg_vessel_held_vigil_direct_construction
    ".constexpr crucible::vessel::VigilSlot::Held::Held\\(crucible::vessel::VigilHandle\\). is private within this context"
    "neg_vessel_held_vigil_direct_construction.cpp:12")
crucible_neg_compile_test(neg_vessel_held_vigil_copy
    "use of deleted function .crucible::vessel::VigilSlot::Held::Held\\(const crucible::vessel::VigilSlot::Held&\\)."
    "a proof of a slot names one claim of one thread")

# ─── The lend of a Vigil ───────────────────────────────────────────
#
# The table lends a Vigil or its recorder to a body for one call
# (with_held_vigil and with_recorder), because a withdraw ends the Vigil.  A body
# gives no borrow of it back, and a body of a C entry keeps none outside of the
# call.  The lookup behind with_recorder is private.
crucible_neg_compile_test(neg_vessel_lent_vigil_given_back
    "no matching function for call to .crucible::vessel::VigilHandleTable<2>::with_held_vigil\\("
    "required for the satisfaction of .BoxWordCallable<Body&, crucible::Vigil>.")
crucible_neg_compile_test(neg_vessel_lent_vigil_kept_outside
    "no matching function for call to .crucible::vessel::VigilHandleTable<2>::with_held_vigil\\("
    "required for the satisfaction of .StoresNoBorrowOutside<Body>.")
crucible_neg_compile_test(neg_vessel_foreign_lent_vigil_in_a_class
    "no matching function for call to .crucible::vessel::VigilHandleTable<2>::with_foreign_held_vigil\\("
    "required for the satisfaction of .BoxWordCallable<Body&, crucible::Vigil>.")
crucible_neg_compile_test(neg_vessel_lent_recorder_given_back
    "no matching function for call to .crucible::vessel::VigilHandleTable<2>::with_recorder\\("
    "required for the satisfaction of .TakesRecorder<Body, Otherwise>."
    "names_vigil")
crucible_neg_compile_test(neg_vessel_lent_recorder_gives_its_vigil
    "no matching function for call to .with_recorder\\(crucible::vessel::ThreadOfOp&, "
    "required for the satisfaction of .TakesRecorder<Body, Otherwise>."
    "names_vigil")
crucible_neg_compile_test(neg_vessel_recorder_lookup_from_outside
    "crucible::vessel::RecorderDoor::find_\\(crucible::vessel::ThreadOfOp\\). is private within this context"
    "neg_vessel_recorder_lookup_from_outside.cpp:9")

# ─── Vessel ABI typed-meta direction fence ────────────────────────
#
# The matching neg-compile witness for as_meta_typed / metas_from_typed,
# the helpers of the C records beside the Vigil handle.  Pins that
# wrong-tag values cannot launder as ABIBoundary-tagged metas — same
# architectural rationale as the handle fence above, applied to the
# meta-array entry point.
crucible_neg_compile_test(neg_vessel_typed_meta_wrong_tag
    "could not convert .wrong_tag. from .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::External>."
    "to .Tagged<\\[\\.\\.\\.\\],fixy::tags::source::ABIBoundary>.")

# The typed records of a C caller hold CrucibleMeta, the type that the
# caller wrote.  A read of a record through TensorMeta breaks strict
# aliasing, so the fixture shows that a typed record is no TensorMeta for a
# reader of one.  decode_ffi_meta is the one door from a record to a
# TensorMeta.
crucible_neg_compile_test(neg_vessel_meta_records_are_not_tensor_meta
    "no matching function for call to .raw_grad_fn_hash\\(const CrucibleMeta&\\)."
    "neg_vessel_meta_records_are_not_tensor_meta.cpp:22")

# The records of a C caller pair with the fields of a descriptor by name, so a field
# that one side forgets stops the build.
crucible_neg_compile_test(neg_vessel_record_forgets_a_field
    "non-constant condition for static assertion"
    "error: .__builtin_unreachable\\(\\). is not a constant expression"
    "the field WiderRecord::is_sparse has no partner")

# A field of a class of the C header has no initializer, so each object of it
# must have one.
crucible_neg_compile_test(neg_vessel_c_object_without_value
    "this object has no initializer, and its class leaves a field with no value"
    "scalar of CrucibleBoundScalar")

# Only its two doors make the proof that the calling thread holds the GIL,
# and the read of a storage by its address takes the proof.
crucible_neg_compile_test(neg_vessel_gil_held_direct_construction
    "constexpr crucible::vessel::GilHeld::GilHeld\\(\\). is private within this context"
    "neg_vessel_gil_held_direct_construction.cpp:11")
# No bytes make the proof.  A cell that the GIL guards has no door with no
# proof, and no body gives a reference to its value.
crucible_neg_compile_test(neg_vessel_gil_held_from_bytes
    "no matching function for call to .bit_cast<crucible::vessel::GilHeld>\\(char\\)."
    "required for the satisfaction of .BitValid<To>. .with To = crucible::vessel::GilHeld.")
crucible_neg_compile_test(neg_vessel_gil_cell_with_no_proof
    "no matching function for call to .crucible::vessel::GilCell<int>::with\\(main\\(\\)::<lambda\\(int&\\)>\\)."
    "candidate expects 2 arguments, 1 provided")
crucible_neg_compile_test(neg_vessel_gil_cell_gives_a_reference
    "no matching function for call to .crucible::vessel::GilCell<int>::with\\(const crucible::vessel::GilHeld&, "
    "required for the satisfaction of .GilCellBody<Body, T>.")
crucible_neg_compile_test(neg_vessel_storage_generation_with_no_gil
    "invalid initialization of reference of type .const crucible::vessel::GilHeld&. from expression of type .std::nullptr_t."
    "in passing argument 1 of .crucible::StorageGeneration crucible::vessel::storage_generation_at\\(const GilHeld&, void\\*\\).")

# Only mint_supported_tensor makes the proof that the record path can read a
# tensor of PyTorch (vessel/torch/tensor_kind.h), and the reader of the meta
# takes the proof, not a raw tensor.  The fixtures include the headers of
# PyTorch, so only a build with the PyTorch header target registers and
# compiles them, under the label vessel.  Each other build has no test of
# them, and it counts their sources as registered, because the vessel preset
# compiles them.
if(TARGET crucible_torch_headers)
  crucible_fixture_template(fixture_template_torch crucible crucible_torch_headers)
  set(CRUCIBLE_FIXTURE_TEMPLATE fixture_template_torch)
  crucible_neg_compile_test(neg_vessel_supported_tensor_direct_construction
      ".crucible::vessel::SupportedTensor::SupportedTensor\\(const at::Tensor&, crucible::vessel::TensorKind\\). is private within this context"
      "vessel/torch/tensor_kind.h:[0-9]+:[0-9]+: note: declared private here")
  crucible_neg_compile_test(neg_vessel_supported_tensor_from_raw_tensor
      "invalid initialization of reference of type .const crucible::vessel::SupportedTensor&. from expression of type .const at::Tensor."
      "in passing argument 1 of .uint8_t \\{anonymous\\}::rank_of\\(const crucible::vessel::SupportedTensor&\\).")
  set(CRUCIBLE_FIXTURE_TEMPLATE fixture_template_crucible)
  set_tests_properties(neg_vessel_supported_tensor_direct_construction neg_vessel_supported_tensor_from_raw_tensor
    PROPERTIES LABELS "vessel_neg;vessel")
else()
  set_property(DIRECTORY APPEND PROPERTY CRUCIBLE_NEG_REGISTERED_SOURCES
    ${_crucible_neg_source_neg_vessel_supported_tensor_direct_construction}
    ${_crucible_neg_source_neg_vessel_supported_tensor_from_raw_tensor})
endif()

# The data slots of an op and the data arguments of a schema key their bit
# sets by the Side of their own role.  An Index<5> converts to an Index<32>, and
# the two roles keep a scalar slot out of the set of the arguments and a
# position out of the set of the slots.
crucible_neg_compile_test(neg_vessel_data_arguments_take_no_scalar_slot
    "cannot convert .Side<crucible::side::InlineScalarSlot,Index<5>>. to .Side<crucible::vessel::side::SchemaArgument,Index<32>>."
    "initializing argument 1 of .constexpr crucible::vessel::DataArguments crucible::vessel::DataArguments::with_data\\(crucible::vessel::ArgumentPosition\\) const.")
crucible_neg_compile_test(neg_vessel_data_slots_take_no_argument_position
    "cannot convert .Side<crucible::vessel::side::SchemaArgument,Index<32>>. to .Side<crucible::side::InlineScalarSlot,Index<5>>."
    "initializing argument 1 of .constexpr crucible::DataSlots crucible::DataSlots::with\\(crucible::ScalarSlot, crucible::ScalarRole\\) const.")

# ─── Vessel typed-accessor provenance fences ──────────────────────
#
# data_ptr_typed returns the key of a data pointer, which gives no pointer;
# refusing its conversion into Tagged<void*, source::Sanitized> stops a
# refactor from laundering raw-FFI bytes into the trust-validated
# slot the dispatch path expects.  schema_name_typed returns an Option of
# Tagged<CText, source::Interned>; refusing the converse (Interned →
# External) keeps validated names and unsanitized FFI input
# distinguishable at the type level.  Two fixtures, two directions of the
# wrong-tag axis, so neither retag direction can silently launder.
crucible_neg_compile_test(neg_data_ptr_typed_wrong_tag
    "conversion from .foundation::core::Option<foundation::core::ForeignAddressKey<crucible::TensorMeta> >."
    "to non-scalar type .fixy::Tagged<void\\*, fixy::tags::source::Sanitized>. requested")
crucible_neg_compile_test(neg_schema_name_typed_wrong_tag
    "conversion from .Option<Tagged<\\[\\.\\.\\.\\],fixy::tags::source::Interned>>. to non-scalar type .Option<Tagged<\\[\\.\\.\\.\\],fixy::tags::source::External>>. requested"
    "neg_schema_name_typed_wrong_tag.cpp:24")

# These fixtures pin crucible::live_intervals_disjoint_at<MaxLive>,
# which checks the MemoryPlan invariant with decide::intervals_pairwise_disjoint:
# at every op boundary `t`, the simultaneously-
# live TensorSlots must have non-overlapping byte ranges.  Two distinct
# mismatch classes:
#
#   * neg_memory_plan_live_intervals_overlap — two internal slots whose
#     live ranges intersect (both alive at op 3) AND whose byte intervals
#     `[0, 128)` and `[64, 192)` overlap on `[64, 128)`.  Catches the
#     bug where the planner puts a slot at an offset below the end of a
#     slot that lives at the same time.  In production this is a
#     silent corruption bug: writes from one slot trample reads from
#     the other.
#   * neg_memory_plan_live_intervals_max_overflow — three internal slots
#     all simultaneously live at op 1, but the caller's MaxLive=2 cap is
#     too tight.  Predicate must return false (cannot safely build a
#     live-set span without overflowing the stack array).  Catches the
#     misuse class where production code hardcodes too-small MaxLive
#     and silently mis-validates plans on larger live sets.
crucible_neg_compile_test(neg_memory_plan_live_intervals_overlap
    "neg_memory_plan_live_intervals_overlap.cpp:[0-9]+:[0-9]+: error: static assertion failed"
    "static assertion failed: MemoryPlan invariant must hold at op 3")
crucible_neg_compile_test(neg_memory_plan_live_intervals_max_overflow
    "neg_memory_plan_live_intervals_max_overflow.cpp:[0-9]+:[0-9]+: error: static assertion failed"
    "static assertion failed: MaxLive=2 must accommodate live count")

# A recorded DispatchResult gives no compiled step, and its position of an op
# is a private field.
crucible_neg_compile_test(neg_dispatch_result_compiled_of_record
    "in .constexpr. expansion of .crucible::DispatchResult::record\\(\\).crucible::DispatchResult::compiled\\(\\).foundation::core::Option<crucible::MatchedStep>::expect"
    "error: call to non-.constexpr. function .void foundation::core::fatal\\(Fmt<>\\).")
crucible_neg_compile_test(neg_dispatch_result_op_index_field
    "error: .crucible::DispatchResult::Word crucible::DispatchResult::word_. is private within this context"
    "crucible/CrucibleContext.h:[0-9]+:[0-9]+: note: declared private here")

# Cipher::open takes the key of its root in a root set, with each right of a
# directory.  The owner of the store plans the root, so only the mint of the
# set resolves its path from /.  The open refuses a path in place of the key,
# and the key of a root of a reader.
crucible_neg_compile_test(neg_cipher_open_rejects_a_path
    "no matching function for call to .crucible::Cipher::open.const fixy::TestRunnerCtx&, const foundation::core::Alloc&, const foundation::os::RootSetRef&, fixy::AbsolutePath."
    "to type .crucible::Cipher::RootKey. .aka .fixy::fs::RootKey<")
crucible_neg_compile_test(neg_cipher_open_rejects_read_root_key
    "no matching function for call to .crucible::Cipher::open.const fixy::TestRunnerCtx&, const foundation::core::Alloc&, const foundation::os::RootSetRef&, fixy::fs::RootKey<"
    "to type .crucible::Cipher::RootKey. .aka .fixy::fs::RootKey<")

# Each fixture file under test/*_neg/ has a registration above.  A file with
# no registration never compiles, so the gate that it names has no witness.
get_property(neg_registered_sources DIRECTORY PROPERTY CRUCIBLE_NEG_REGISTERED_SOURCES)
set(neg_unregistered_sources ${_crucible_neg_sources})
if(neg_registered_sources)
  list(REMOVE_ITEM neg_unregistered_sources ${neg_registered_sources})
endif()
if(neg_unregistered_sources)
  list(JOIN neg_unregistered_sources "\n  " neg_unregistered_text)
  message(FATAL_ERROR
    "These negative fixtures have no crucible_neg_compile_test registration, so no test compiles "
    "them:\n  ${neg_unregistered_text}\nRegister each one with the regexes of its rejection, or "
    "delete the file.")
endif()

# ── The substrate and its guards ──────────────────────────────────
#
# include/foundation/ and include/fixy/ are the canonical substrate.  These
# guards hold it to its rules.  cmake/Guards.cmake registers the tests of the
# tsast rules, such as guard_derived_pins, guard_header_checks and
# guard_layer_residual, and the test guard_derived_files of the meta rule
# derived-files.  The test guard_plugin runs the rules of the quarantine
# plugin, such as layer-boundary, detsafe-ledger and heavy-include.
#
#   guard_layer_residual — foundation < fixy < crucible: an #include of a base
#                         file in each preprocessor arm names only its own
#                         project root and the roots below it, and a base
#                         directory holds only C++ files and prose.  The rule
#                         layer-boundary of the plugin reads the names of
#                         each arm that a build compiles.  No allowlist.
#   guard_header_checks — a header holds no self-test namespace, no
#                         namespace-scope static_assert, no static_assert in
#                         a function that is not a template, and no
#                         reflection walk outside a template.  Each check
#                         lives in the check file of its header under
#                         test/layer/checks, each such walk is lazy, and
#                         utils/ledgers/header-checks.txt holds the items
#                         that remain, and the counts can only decrease.
#   guard_derived_files — test/layer/walk-checks.txt lists each check file
#                         whose checks can call members_of on the reflection
#                         of a namespace that a header opens, and no other
#                         file.  The walk units of test/layer compile each
#                         listed file after each header that can add to such
#                         a namespace.  Each row holds a weight, and a row
#                         with no measured weight gets the mean weight.

# The compile-time checks report each finding as a warning or an error, in the
# format of utils/assay/core/report.py.  An error fails the check, and a
# warning does not.  ctest shows no output of a test that passes, so a check
# that gets --warnings-dir ${CRUCIBLE_CHECK_WARNINGS_DIR} also writes its
# warnings and its plain numbers there, and `guard warnings`
# (utils/assay/guard/warnings.py) prints them.
# The measured rules of utils/registry.txt give the limits of the checks
# that measure a quantity.  The top of this file sets CRUCIBLE_CHECK_WARNINGS_DIR.
crucible_script_test(NAME check_report_self_test
  COMMAND ${CMAKE_COMMAND} -E env python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest core.report)
# `guard warnings` also prints the totals of the build as plain numbers.  They
# are the CPU time of the fixtures, of the executable tests and of the links,
# and the times of the last configure.  No rule judges a total.  Then it prints
# the plain numbers of the checks, such as the counts of codegen-shapes.  The
# CI step "Check warnings" runs it after the tests.
crucible_script_test(NAME guard_warnings_self_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest guard.warnings)
set_tests_properties(check_report_self_test guard_warnings_self_test PROPERTIES
    LABELS "ci_guard")

# The test launcher (cmake/TestLauncher.cmake) runs in front of each test
# except a negative fixture, and it holds the kind test of the rules
# step-memory and step-cost of utils/registry.txt while the test runs.  The fixture
# driver holds them for a fixture.  The rule registry (test guard_registry)
# refuses a test that the two do not run.  The test reads the level probe and
# the needs of this build (the need of a test of cmake/TestLevel.cmake).
crucible_script_test(NAME test_launcher_self_test
  COMMAND ${CMAKE_COMMAND} -E env ASSAY_TEST_BUILD_DIR=${CMAKE_BINARY_DIR}
          python3 -S ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.loop.test_teststep)
set_tests_properties(test_launcher_self_test PROPERTIES LABELS "ci_guard")

# cmake/BuildLauncher.cmake puts `loop step` (utils/assay/loop/step.py) in front of
# each compile and each link.  The launcher writes the cost of the step beside
# its output, fails a step above the memory limit that no ledger row
# admits, and stops a compile at 600 s and a link at 150 s of CPU time.
# build_launcher_test runs the launcher with planted tools, and with the real
# compiler and the real ccache.
crucible_script_test(NAME build_launcher_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.loop.test_step --cxx ${CRUCIBLE_REAL_CXX})
set_tests_properties(build_launcher_test PROPERTIES LABELS "ci_guard")


# build_target_self_test — utils/assay/core/target.py gives the build kind
# and the target tier to the rule quarantine, and the build kind to the rule
# artifact-symbols.  The self-test reads planted target help of x86_64 and
# aarch64 GCC.
crucible_script_test(NAME build_target_self_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest core.target)
set_tests_properties(build_target_self_test PROPERTIES LABELS "ci_guard")
# guard_plugin — the runner of the engine plugin
# (utils/assay/guard/engines/plugin/runner.py) reads the section of each object
# of all one time, and judges each rule of the engine plugin of
# utils/registry.txt.  The rule quarantine counts the distinct findings of the
# objects and of the census of each negative fixture in each directory and
# kind, and each opt-out region as the kind region, against
# utils/ledgers/quarantine.txt.  A count above its row fails, and so does a
# finding in a directory that the ledger does not hold.  The test starts after
# each fixture (crucible_order_census_checks below).  A finding inside an
# opt-out region counts with the reason of its region.  The rule heavy-include
# counts the includes of a heavy header in the same way, against
# utils/ledgers/heavy-include.txt.  The test exits 77 for a build whose
# compiles do not load the plugin, for a build of a configuration that a ledger
# does not have, and for a build that made only some targets.
# The witness of each rule ID of the engine is the test guard_ID_witness
# (crucible_plugin_rule_tests of cmake/Guards.cmake).  The test also writes the
# counts of each rule into the folder guard-counts of the build, and the reduce
# of the landing gate reads them (CHECKED_FOLDER of utils/assay/guard/counts_file.py).
crucible_script_test(NAME guard_plugin
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard check --engine plugin --build-dir ${CMAKE_BINARY_DIR}
          --warnings-dir ${CRUCIBLE_CHECK_WARNINGS_DIR} --counts-out ${CMAKE_BINARY_DIR}/guard-counts)
crucible_script_test(NAME plugin_runner_self_test NEAR
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.plugin.test_runner)
crucible_script_test(NAME plugin_witness_self_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.plugin.test_witness)
# plugin_declarations_self_test — the family declaration property of the
# engine plugin (utils/assay/guard/engines/plugin/declarations.py): the scope of
# a rule, one position for each entity, and the mint records that the rule
# mint reads, with the two parts of that rule.
crucible_script_test(NAME plugin_declarations_self_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.plugin.test_declarations)
# plugin_home_self_test — the rule home of the engine plugin
# (utils/assay/guard/engines/plugin/home.py): the paths of a home row, the
# files of a build, the findings and the texts of the rule, a path with no
# site, and the ledger of the rule with its refused kinds.
crucible_script_test(NAME plugin_home_self_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.plugin.test_home)
# plugin_owners_self_test — the rule owners of the engine plugin
# (utils/assay/guard/engines/plugin/owners.py), which reads the names of the
# source through utils/assay/guard/engines/plugin/names.py: the counted lines,
# the rows of its ledger with no reason, and the rows of a refused kind.
crucible_script_test(NAME plugin_owners_self_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.plugin.test_owners)
# plugin_moved_use_growth — the walk of the kind moved-use
# (utils/tools/quarantine/live.cpp, the moves) stays linear in the calls on one
# object.  The test parses a unit with 1280 and with 2560 calls of distinct
# template instances on one object, and it fails when the ratio of the user
# instructions of the plugin in the two parses is more than 3.  The test
# test_moved_use_many_calls compiles the same shape in the build.
crucible_script_test(NAME plugin_moved_use_growth
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/tools/quarantine/moved_use_growth_test.py ${CRUCIBLE_PLUGIN_CXX}
          ${CRUCIBLE_QUARANTINE_PLUGIN})
# plugin_borrow_programs — random programs with owners, homes and Views get the
# same answer from the kind stale-borrow of the rule view-escape
# (utils/tools/quarantine/live.cpp, the homes of an owner) and from their run
# under AddressSanitizer.  Programs with regions get the answer of a model.  The
# test has two fixed seeds, with 180 programs for each one, and the step
# borrow-programs of `loop nightly` has 800 seeds.  A build with no
# AddressSanitizer or with no plugin gives 77.
crucible_script_test(NAME plugin_borrow_programs
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.plugin.test_borrow_programs
          --build-dir ${CMAKE_BINARY_DIR})
# plugin_later_calls — programs in which a later call gets the holder of a View
# beside a second holder get the same answer from the kind stale-borrow
# (utils/tools/quarantine/carry.cpp) and from their run under AddressSanitizer.
# The test judges a fixed share of a table, in which each row of the table
# stands one time or more, and the step later-calls of `loop nightly` judges the
# whole table.  A build with no AddressSanitizer or with no plugin gives 77.
crucible_script_test(NAME plugin_later_calls
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.plugin.test_later_calls
          --build-dir ${CMAKE_BINARY_DIR})
# plugin_thread_bodies — programs in which two bodies reach one object at the
# same time.  Each door that runs the bodies must refuse each race, and it must
# accept the plain ways to an object that no body writes.  The test judges a
# fixed share of a table, and the step thread-bodies of `loop nightly` judges
# the whole table.  A build with no AddressSanitizer or with no plugin gives 77.
crucible_script_test(NAME plugin_thread_bodies
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.plugin.test_thread_bodies
          --build-dir ${CMAKE_BINARY_DIR})
# plugin_linear_steps — random programs with a linear value, such as the end of
# a channel or the handle of a session, get the same answer from the rule
# must-consume (utils/tools/quarantine/linear.cpp) and from a model of each
# path.  The test judges one file with programs of each family, and the step
# linear-steps of `loop nightly` judges many files and runs the programs of the
# families with an oracle.  A build with no AddressSanitizer or with no plugin
# gives 77.
crucible_script_test(NAME plugin_linear_steps
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.plugin.test_linear_steps
          --build-dir ${CMAKE_BINARY_DIR})
set_tests_properties(guard_plugin plugin_runner_self_test plugin_witness_self_test
    plugin_declarations_self_test plugin_home_self_test plugin_owners_self_test plugin_moved_use_growth
    plugin_borrow_programs plugin_later_calls plugin_thread_bodies plugin_linear_steps
    PROPERTIES LABELS "ci_guard" SKIP_RETURN_CODE 77)
crucible_plugin_rule_tests(view-escape 2)

# affected_tests_self_test — `loop test` (utils/assay/loop/affected.py) builds a tree
# and runs only the tests whose inputs changed since their last pass.  It is
# the test command of the inner loop (misc/GUIDE.md §XV, rule 14 of "Compile
# time").  CI and the checks before a landing run the full suite.  The
# self-test plants each kind of input in a
# scratch tree with a CTestTestfile.cmake that it writes.  The cases of the read
# set trace the planted tests, so the launcher does not trace the self-test.
crucible_script_test(NAME affected_tests_self_test TRACE never
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest loop.affected
          --ctest ${CMAKE_CTEST_COMMAND})
# loop_history_self_test — each call of `loop test` appends one line
# to BUILD_DIR/loop-history/history.jsonl: the build and test times, their CPU
# time and the host load, the critical path of the build, and the compiles and
# links that ran.  `python3 utils/bin/loop history BUILD_DIR` prints it.
crucible_script_test(NAME loop_history_self_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest loop.history)
set_tests_properties(affected_tests_self_test loop_history_self_test PROPERTIES LABELS "ci_guard")
# edit_loop_gauge_self_test — `loop gauge` (utils/assay/loop/gauge.py) measures the
# build and the full test run after one code edit of a base header, in a
# clone of the tree, against the rule edit-build-instructions of
# utils/registry.txt.  The measurement takes minutes, so the owner runs
# it before each stage gate, and only its self-test is a test.
crucible_script_test(NAME edit_loop_gauge_self_test
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest loop.gauge)
set_tests_properties(edit_loop_gauge_self_test PROPERTIES LABELS "ci_guard" SKIP_RETURN_CODE 3)
# The self-tests of `loop gauge --cold`, `loop pgo`, `loop bench`, `loop fuzz`
# and `loop derive`.  Each one plants its input in a scratch directory, and no
# one of them builds the tree or runs a bench or a campaign.
foreach(_loop_module loop.gauge_cold loop.pgo loop.bench loop.fuzz loop.derive)
  string(REPLACE "." "_" _loop_self_test "${_loop_module}_self_test")
  crucible_script_test(NAME ${_loop_self_test}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest ${_loop_module})
  set_tests_properties(${_loop_self_test} PROPERTIES LABELS "ci_guard")
endforeach()

# The tests of the PyTorch vessel under vessel/torch.  A build with a
# TORCH_DIR compiles the vessel against that PyTorch at -Werror, and each
# vessel/torch/test_*.py is a test vessel_test_NAME of the build, with the
# label vessel.  vessel/torch/test_replay_equivalence.py makes sure that
# replay gives the bytes of PyTorch alone.  CRUCIBLE_BUILD_DIR names the
# vessel libraries of this build, and the loader of crucible_native refuses a
# library with a sanitizer runtime.  The interpreter runs with -E, so the
# directory of the script is on sys.path and the test imports crucible_mode.
# -B writes no compiled module into the tree.  A test only reads the vessel
# libraries, and it writes each file into a temporary directory of its own.
# Thus the tests run at the same time.
#
# A build with no TORCH_DIR does not compile the vessel, and it has no vessel
# test.  A build with a TORCH_DIR that cannot operate the tests gets each one
# as a disabled test.  ctest shows it as "Not Run (Disabled)" with the others
# that did not run.  A build that must operate the tests sets
# CRUCIBLE_REQUIRE_VESSEL, and the configure step then stops with the reason.
# The preset vessel sets it, and the entries `loop nightly` and `loop release`
# build and test that preset.  The gate of `loop land` builds the vessel
# libraries of that preset and runs the tests with the label vessel, for each
# change that can change them (the vessel of utils/assay/loop/gate.py).
# CRUCIBLE_VESSEL_PYTHON is the interpreter of the PyTorch that TORCH_DIR
# names.  The default is the interpreter of the virtual environment that
# holds TORCH_DIR, when one exists.
option(CRUCIBLE_REQUIRE_VESSEL
  "Fail the configure step when the build cannot operate the vessel tests" OFF)
set(_vessel_blocker "")
if(NOT TARGET crucible_dispatch)
  set(_vessel_blocker
    "the build has no crucible_dispatch target, because TORCH_DIR names no PyTorch tree with torch/include")
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug" AND (CRUCIBLE_SANITIZE OR CRUCIBLE_TSAN))
  set(_vessel_blocker
    "the vessel libraries of this build carry a sanitizer runtime, and the tests run Python with no sanitizer runtime preloaded")
elseif(NOT CRUCIBLE_WERROR)
  set(_vessel_blocker "the build sets CRUCIBLE_WERROR to OFF, and the vessel tests accept only a -Werror build")
endif()
if(_vessel_blocker AND CRUCIBLE_REQUIRE_VESSEL)
  message(FATAL_ERROR "vessel tests: ${_vessel_blocker}.  Set CRUCIBLE_REQUIRE_VESSEL=OFF, or configure the "
                      "preset vessel, whose TORCH_DIR is the site-packages directory of .venv-torch-216.")
endif()
if(NOT "${TORCH_DIR}" STREQUAL "")
  get_filename_component(_vessel_venv_python "${TORCH_DIR}/../../../bin/python" ABSOLUTE)
  if(EXISTS "${_vessel_venv_python}")
    set(_vessel_default_python "${_vessel_venv_python}")
  else()
    set(_vessel_default_python "python3")
  endif()
  set(CRUCIBLE_VESSEL_PYTHON "${_vessel_default_python}" CACHE FILEPATH
    "The interpreter of the PyTorch that TORCH_DIR names, for the vessel tests")
  file(GLOB _vessel_tests CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/vessel/torch/test_*.py")
  foreach(_vessel_test IN LISTS _vessel_tests)
    get_filename_component(_vessel_stem "${_vessel_test}" NAME_WE)
    # test_default_tunables measures the preset settings of glibc, so it takes no other heap.
    set(_vessel_heap KEPT_HEAP)
    if(_vessel_stem STREQUAL "test_default_tunables")
      set(_vessel_heap "")
    endif()
    # One launcher answers each traced read of its test in sequence.  Each case of test_region_follow starts Crucible,
    # which reads the files of /sys for each CPU of the host.  So this test runs in parts, each with its launcher.
    # test_late_writes has some hundred such cases.  As one test it took 182 s of a landing, and the next one took 48 s.
    set(_vessel_words "NO_WORDS")
    if(_vessel_stem STREQUAL "test_region_follow")
      set(_vessel_words 0/4 1/4 2/4 3/4)
    elseif(_vessel_stem STREQUAL "test_late_writes")
      set(_vessel_words 0/6 1/6 2/6 3/6 4/6 5/6)
    endif()
    foreach(_vessel_part IN LISTS _vessel_words)
      set(_vessel_name vessel_${_vessel_stem})
      set(_vessel_command ${CRUCIBLE_VESSEL_PYTHON} -E -B ${_vessel_test})
      if(NOT _vessel_part STREQUAL "NO_WORDS")
        string(REGEX REPLACE "/.*" "" _vessel_index "${_vessel_part}")
        string(APPEND _vessel_name "_${_vessel_index}")
        list(APPEND _vessel_command --part ${_vessel_part})
      endif()
      # Each case is a child that reads some thousand files (NEAR of crucible_script_test()).
      crucible_script_test(NAME ${_vessel_name}
        COMMAND ${_vessel_command}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/vessel/torch ${_vessel_heap} NEAR)
      set_tests_properties(${_vessel_name} PROPERTIES LABELS vessel TIMEOUT 1800
        ENVIRONMENT "CRUCIBLE_BUILD_DIR=${CMAKE_BINARY_DIR}")
      if(_vessel_blocker)
        set_tests_properties(${_vessel_name} PROPERTIES DISABLED TRUE)
      endif()
    endforeach()
  endforeach()
  # The count is CHILDREN_AT_ONCE of vessel/torch/child_runner.py, which runs
  # each case of these tests in a child.
  set_tests_properties(vessel_test_abi_version vessel_test_evaluation_loops vessel_test_model_plans
    vessel_test_record_gate vessel_test_record_tensor_kinds vessel_test_region_follow_0 vessel_test_region_follow_1
    vessel_test_region_follow_2 vessel_test_region_follow_3 vessel_test_region_replay vessel_test_switched_reads
    vessel_test_tensor_memory vessel_test_watched_globals vessel_test_wrapped_models PROPERTIES PROCESSORS 16)
  if(_vessel_blocker)
    message(STATUS "vessel tests: ${_vessel_blocker}, so each vessel test is registered as disabled")
  endif()
endif()

# The C++ tests of the vessel that build tensors of PyTorch.  Each one links
# libtorch_cpu and libc10 of TORCH_DIR.  libtorch_cpu needs the CUDA runtime
# and the CUDA profiler library of the nvidia package beside PyTorch, which the
# Python package of PyTorch loads before it.  libtorch_cpu has a run path of
# its own, so the loader reads no run path of the test for those needs, and
# the test step gives no LD_LIBRARY_PATH.  So the test needs the two libraries
# itself, by their full paths: the loader loads them first, and the needs of
# libtorch_cpu then find them by their names.  The libtorch_cpu of a CPU-only
# wheel needs no CUDA library, and its package holds none, so the test links
# them only when they exist.  Each test joins crucible_vessel_tests, which
# the vessel step of the gate builds.
if(TARGET crucible_torch_headers)
  set(_torch_cuda_dir "${TORCH_DIR}/nvidia/cu13/lib")
  set(_torch_cuda_needs "")
  set(_torch_test_rpath "${TORCH_DIR}/torch/lib")
  if(EXISTS "${_torch_cuda_dir}/libcudart.so.13")
    set(_torch_cuda_needs "-Wl,--push-state,--no-as-needed" "${_torch_cuda_dir}/libcudart.so.13"
                          "${_torch_cuda_dir}/libcupti.so.13" "-Wl,--pop-state")
    list(APPEND _torch_test_rpath "${_torch_cuda_dir}")
  endif()
  crucible_test(test_vessel_tensor_kind)
  target_link_libraries(test_vessel_tensor_kind PRIVATE crucible_torch_headers ${_torch_cuda_needs} ${C10_LIB}
    ${TORCH_CPU_LIB})
  set_target_properties(test_vessel_tensor_kind PROPERTIES BUILD_RPATH "${_torch_test_rpath}")
  set_tests_properties(test_vessel_tensor_kind PROPERTIES LABELS vessel)
  if(_vessel_blocker)
    set_tests_properties(test_vessel_tensor_kind PROPERTIES DISABLED TRUE)
  endif()
  add_dependencies(crucible_vessel_tests test_vessel_tensor_kind)

  crucible_test(test_vessel_record_unwind)
  target_link_libraries(test_vessel_record_unwind PRIVATE crucible_torch_headers ${_torch_cuda_needs} ${C10_LIB}
    ${TORCH_CPU_LIB})
  set_target_properties(test_vessel_record_unwind PROPERTIES BUILD_RPATH "${_torch_test_rpath}")
  set_tests_properties(test_vessel_record_unwind PROPERTIES LABELS vessel)
  if(_vessel_blocker)
    set_tests_properties(test_vessel_record_unwind PROPERTIES DISABLED TRUE)
  endif()
  add_dependencies(crucible_vessel_tests test_vessel_record_unwind)

  # test/vessel_boundary/check_inline_copies.py reads the objects of the
  # vessel targets and the archives of the base.  A link of the vessel keeps
  # one copy of an inline function that both sides hold.  So no copy runs a
  # cleanup on a raise, which a copy with no exceptions would skip, and no
  # function of libstdc++ has a copy on each side.
  crucible_script_test(NAME vessel_inline_copies
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/vessel_boundary/check_inline_copies.py ${CMAKE_BINARY_DIR}
            ${CMAKE_SOURCE_DIR})
  set_tests_properties(vessel_inline_copies PROPERTIES LABELS vessel)
endif()

# The check module of the copies of vessel/torch/thp_variable.h, which the
# vessel test test_thp_variable.py loads from the folder test of the build.
# The module includes the header of PyTorch beside the copies, so its build
# stops when the layout of the copies differs from the pinned PyTorch.  As
# the replay module of vessel/torch/CMakeLists.txt, it takes the symbols of
# CPython from the interpreter that imports it.
if(TARGET crucible_replay)
  add_library(test_thp_variable_module MODULE vessel_thp_variable_module.cpp)
  target_link_libraries(test_thp_variable_module PRIVATE fixy crucible_torch_headers crucible_python_headers
    ${TORCH_PYTHON_LIB} ${C10_LIB} ${TORCH_CPU_LIB})
  get_target_property(_thp_module_suffix crucible_replay SUFFIX)
  set_target_properties(test_thp_variable_module PROPERTIES
    PREFIX ""
    OUTPUT_NAME "_crucible_thp_variable_check"
    SUFFIX "${_thp_module_suffix}"
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test
    BUILD_RPATH "${TORCH_DIR}/torch/lib")
  add_dependencies(crucible_vessel_tests test_thp_variable_module)
endif()

# The self-test of the parse reader.  Exit 3 (the pinned kit is absent) is a
# SKIP here.  A developer who has not run `python3 utils/bin/setup install
# tree-sitter` gets the instruction rather than a failure.  CI installs the kit
# in both the guards job and the build job, so CI always enforces.
crucible_script_test(NAME tsast_self_test
  COMMAND ${CMAKE_COMMAND} -E env python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest readers.tsast)
set_tests_properties(tsast_self_test PROPERTIES LABELS "ci_guard;ast" SKIP_RETURN_CODE 3)
# The run of the gate mutants weakens one gate of a header at a time and asks
# if a test sees it.  The coverage runner of `loop evidence` runs it on each
# header.  Its test, the group mutation of `guard selftest`, plants a header
# with gates that a negative fixture, a syntax-only compile and a death test
# hold, and gates that no test holds.  Each mutant must get its verdict and
# its killer, in each tier.  The group also shows that the run takes the
# program behind the test launcher.  Exit 77 (no tree-sitter kit) is a skip.
crucible_script_test(NAME selftest_mutation
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest mutation)
set_tests_properties(selftest_mutation PROPERTIES LABELS "ci_guard" SKIP_RETURN_CODE 77
  ENVIRONMENT "ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX};ASSAY_TEST_CMAKE=${CMAKE_COMMAND};ASSAY_TEST_NINJA=${CMAKE_MAKE_PROGRAM}")

# Each guard test of this directory that reads the parse trees starts on a
# full tree cache.  The rule parse-clean runs in eight parts, and each part
# parses the C++ files of the part with their macro bodies (the parts of the
# fill in utils/assay/readers/tsast.py).  These parts are the setup tests of
# the fixture tsast_trees.  Each test of a tsast rule requires the fixture
# (cmake/Guards.cmake), and each other test with the label ast gets it here.
# Without the fixture, a guard that starts cold parses each file again.  ctest
# adds the setup tests to a run that selects one such test.  A guard test with
# no label ast reads no parse tree, and it does not wait for the fill.  This
# block reads the tests of the directory, so it stays after the last guard
# test that reads the trees.  The rule registry refuses a test that
# runs a rule whose module reads the parse trees, when the test does not
# require the fixture.  It also refuses a guard test that requires the fixture
# and reads no tree of the tree, such as a witness, which reads only its
# plants.  These tests read the trees and their registrations give no label
# ast, so they get the label here.
set_property(TEST guard_plugin APPEND PROPERTY LABELS ast)
crucible_tsast_rule_tests(${CRUCIBLE_CHECK_WARNINGS_DIR} 8)
get_property(crucible_directory_tests DIRECTORY PROPERTY TESTS)
foreach(crucible_guard_test IN LISTS crucible_directory_tests)
  get_test_property(${crucible_guard_test} LABELS crucible_guard_labels)
  get_test_property(${crucible_guard_test} FIXTURES_SETUP crucible_guard_setup)
  if("ast" IN_LIST crucible_guard_labels AND NOT crucible_guard_setup)
    set_property(TEST ${crucible_guard_test} APPEND PROPERTY FIXTURES_REQUIRED tsast_trees)
  endif()
endforeach()

# The rules of the engine build read this build directory: the compile
# database, the replies of the CMake file API, build.ninja and the logs of
# Ninja, the records of the build launcher and of the tests, and the census
# (cmake/Guards.cmake).  The rule parse-builds judges the reports of each
# configured parse build of the presets.  `loop test` parses each such build
# before the tests.  The counted rule door-unit of a parse build reads parse
# trees, so the test of parse-builds requires the fixture tsast_trees.
# The rule reconfigure-noop configures a build again and builds it, and a
# ctest test cannot do that to the build that runs it.  So it gets only its
# witness, and a step of the CI build job runs the check.  The test of
# session-oracle has the label session_oracle of the emitted tests.  The census rule instruction-total and the rule
# quarantine of the test guard_plugin read the record of each negative fixture.  Each fixture
# registration appends its name to the global property
# CRUCIBLE_NEG_FIXTURE_TESTS, and a call at the end of the top directory makes
# these tests DEPEND on each fixture.
crucible_build_rule_tests(${CRUCIBLE_CHECK_WARNINGS_DIR} NO_CHECK reconfigure-noop)
set_tests_properties(guard_parse_builds PROPERTIES FIXTURES_REQUIRED tsast_trees)
set_property(TEST guard_session_oracle APPEND PROPERTY LABELS session_oracle)
# The record of the cells of the allocator, in the one build whose cells have rows (CMakeLists.txt, bench_alloc_cells).
# The rules alloc-memory and alloc-work judge the record, so their tests wait for it.  Each call of `loop test` runs the
# test, and a program that the gate measured before gives its kept record.  The cells run at the same time on the free
# slots of the jobserver of ctest (utils/assay/loop/cells.py).  With the label first, `loop test` runs the test and the
# two rules before each other test, when each slot is free.  The launcher does not trace the test, because the program
# has a tracer of its own that counts the system calls.
if(TARGET bench_alloc_cells AND NOT CRUCIBLE_BENCH)
  crucible_script_test(NAME alloc_cells_record TRACE never
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/loop cells ${CMAKE_BINARY_DIR})
  set_tests_properties(alloc_cells_record PROPERTIES LABELS "ci_guard;build;first" FIXTURES_SETUP alloc_cells)
  set_tests_properties(guard_alloc_memory guard_alloc_work PROPERTIES FIXTURES_REQUIRED alloc_cells)
endif()
# The compare of the benches of this build with the ones of main, which refuses a slower row (cmake/SpeedPrograms.cmake,
# utils/assay/loop/speed.py).  It runs only in a landing, on the reserved cores of this host, so it stays near.  A noisy
# row takes up to nine pairs of runs in place of three, so its instructions tell nothing about the size of the test.
if(TARGET speed_bench_trace_ring_1)
  crucible_script_test(NAME speed_beside_main TRACE never NEAR UNCOUNTED
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/loop speed ${CMAKE_BINARY_DIR} --landing)
  set_tests_properties(speed_beside_main PROPERTIES LABELS "ci_guard;build;first" SKIP_RETURN_CODE 77)
endif()
# Stop the configure step of a build whose cells have rows when no test writes the record.  A target that stands after
# this directory gives no such test and no message, and the two rules can then judge a record of an earlier build.  The
# rules read the name of the configuration from the same file.  A host with no python3 has no such file and no test of
# the rules.  The call comes after the one of cmake/BuildLauncher.cmake, which writes the file.
function(crucible_require_cell_record)
  if(NOT EXISTS "${CMAKE_BINARY_DIR}/build-configuration.txt")
    return()
  endif()
  file(STRINGS "${CMAKE_BINARY_DIR}/build-configuration.txt" _configuration)
  get_property(_tests DIRECTORY "${CMAKE_SOURCE_DIR}/test" PROPERTY TESTS)
  if(_configuration STREQUAL "x86_64-release-v3" AND NOT "alloc_cells_record" IN_LIST _tests)
    message(FATAL_ERROR "The configuration ${_configuration} has no test alloc_cells_record, so the rules alloc-memory "
                        "and alloc-work have no record of this build.  Define the target bench_alloc_cells in "
                        "CMakeLists.txt before add_subdirectory(test)")
  endif()
endfunction()
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL crucible_require_cell_record)
function(crucible_order_census_checks)
  get_property(_fixtures GLOBAL PROPERTY CRUCIBLE_NEG_FIXTURE_TESTS)
  set_tests_properties(guard_instruction_total guard_plugin
      DIRECTORY ${CMAKE_SOURCE_DIR}/test PROPERTIES DEPENDS "${_fixtures}")
endfunction()
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL crucible_order_census_checks)

# The rules of the engine meta read the registry, the ledgers, the plants, the
# modules of the package and the prose (cmake/Guards.cmake).
# The rules of TREES also read the parse trees, so their tests require the
# fixture tsast_trees.  The test modules
# of the rows grammar, the registry, the ledgers, the
# process module, the git module, the paths, the configuration of a build and
# its policy, the run of the cases, the reader
# and writer of the cost records, the record class of the step meters, the
# judge of the max rules, the runner and the planted
# build of the engine build, the base configuration of instruction-total, the reader
# of the compile database, the Python reader, the reader of the reports of
# mypy and ruff, the package scope, the parts of the rule registry and the
# import closure of its part tests, the counted rules of the
# engine plugin, the writer of the walk list, the writer of the header
# costs, the writer of the row-hash golden and the driver of a parse build
# plant their input in throwaway trees.  The tests of the read set of a test
# and of the tracer of its calls plant test programs in the work root of the
# caches.  The test of the reader of
# prose parses small planted files.  The test
# of the memo of the file hashes hashes
# planted files, and the test of the run of mypy runs a planted mypy.
# The rule clang-format runs in one test.  Its ignore file leaves out the
# generated tests of test/session_oracle/.  With a cold cache on 2026-11-12,
# one run on each file used 77 G user instructions and 4.1 s to 4.4 s, and
# eight parts at the same time used 99 G to 102 G and 3.5 s to 4.1 s.
crucible_meta_rule_tests(${CRUCIBLE_CHECK_WARNINGS_DIR}
  TREES admitted-audit derived-files prose-bans)
# The rules of the engine elf read the objects, the static libraries and the
# compile database of this build (cmake/Guards.cmake).  The test modules of
# the runner of the engine, of the module of its ledgers of one set and of its
# four rules build planted libraries, programs, modules and probe units with the
# compiler of this build, and they link with the pinned mold (the plants of
# assay.guard.engines.elf.runner).  The test of codegen-shapes
# also compiles the probe unit of this build with a planted header.  The test
# of the command guard bom reads the artifacts of this build.  The test of the
# command guard asm-compare compiles two planted units with the compiler of
# this build.  Of the elf
# rules, only codegen-shapes reads the parse trees, so only its test waits
# for the fill of the tree cache.
crucible_elf_rule_tests(${CRUCIBLE_CHECK_WARNINGS_DIR} TREES codegen-shapes)
foreach(_assay_test guard.engines.elf.test_runner guard.engines.elf.test_artifact_symbols
        guard.engines.elf.test_one_set
        guard.engines.elf.test_codegen_shapes guard.engines.elf.test_static_tls
        guard.engines.elf.test_artifacts
        guard.test_asm_compare guard.test_admit guard.test_counts_file)
  string(REPLACE "." "_" _assay_test_name "assay_${_assay_test}")
  crucible_script_test(NAME ${_assay_test_name}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.${_assay_test})
  set_tests_properties(${_assay_test_name} PROPERTIES LABELS "ci_guard;elf"
    ENVIRONMENT "ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX};ASSAY_TEST_BUILD_DIR=${CMAKE_BINARY_DIR}")
endforeach()
# The test of codegen-shapes runs six compilers at the same time, so ctest -j counts each one.
set_tests_properties(assay_guard_engines_elf_test_codegen_shapes PROPERTIES PROCESSORS 6)
foreach(_assay_test core.test_rows core.test_registry core.test_ledger core.test_git
        core.test_paths core.test_testing core.test_record core.test_cost_store core.test_value core.test_budget
        core.test_configuration core.test_cache_root
        core.test_jobserver core.test_digests core.test_scratch core.test_meter core.test_cells core.test_gaps
        guard.engines.buildsys.test_runner
        guard.engines.buildsys.test_planted guard.engines.buildsys.test_held guard.engines.buildsys.test_cost_totals
        guard.engines.buildsys.test_reconfigure_noop guard.engines.buildsys.test_configure_inputs
        guard.engines.buildsys.test_cell_budgets
        readers.test_compdb readers.test_python
        readers.test_tool_reports readers.test_bench
        readers.test_sections readers.test_prose
        guard.engines.meta.test_package guard.engines.meta.test_witness guard.engines.meta.test_derived_files
        guard.engines.meta.test_registry
        guard.engines.meta.test_types
        guard.engines.plugin.test_counted guard.engines.plugin.test_definition_home
        guard.engines.plugin.test_view_escape guard.engines.plugin.test_proof_routes
        guard.engines.plugin.test_kind_tables guard.engines.plugin.test_region_names
        guard.engines.plugin.test_accessor_names guard.engines.plugin.test_program_frame
        guard.engines.tsast.test_runner
        loop.derive.test_walk_units loop.derive.test_header_lists
        loop.derive.test_header_costs
        loop.derive.test_mint_inventory loop.derive.test_row_hashes loop.test_inputs loop.test_syntax
        loop.test_heavy loop.test_heal loop.test_tiers loop.test_plan loop.test_plan_memo loop.test_readset
        loop.test_preflight loop.test_merge loop.test_memory_use loop.test_page_cache
        loop.test_audit loop.test_farm_far loop.test_away_far loop.test_desk loop.test_ahead
        loop.test_balance
        loop.test_database
        loop.test_machine
        loop.test_metrics
        loop.test_runs
        loop.test_away_records
        loop.test_suite
        loop.test_levels
        loop.test_cells
        loop.test_cold_wakes
        loop.test_speed
        loop.test_caps
        loop.test_reconfigure_key
        loop.test_bench_record loop.test_bench_compare loop.test_bench_scale loop.test_bench_leftovers
        loop.test_bench_line loop.test_bench_groups loop.test_bench_windows loop.test_bench_steal
        loop.test_bench_rows loop.test_beside loop.test_beside_limits loop.test_core_times
        loop.test_bench_nodes
        loop.test_gauge_plugin
        core.test_calls loop.test_evidence loop.evidence.test_store loop.evidence.test_status
        loop.evidence.test_measurement loop.evidence.test_coverage loop.evidence.test_levels loop.test_entry)
  string(REPLACE "." "_" _assay_test_name "assay_${_assay_test}")
  # The tests of the loop start many short processes (NEAR of crucible_script_test()).
  set(_assay_place "")
  if(_assay_test MATCHES "^loop\\.test_")
    set(_assay_place NEAR)
  endif()
  crucible_script_test(NAME ${_assay_test_name} ${_assay_place}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.${_assay_test})
  set_tests_properties(${_assay_test_name} PROPERTIES LABELS "ci_guard;meta")
endforeach()
# The test of the artifact command reads the largest libraries of the build in each of its groups, so each group is a
# test of its own (the parts of assay.core.testing).
foreach(_assay_part RANGE 4)
  crucible_script_test(NAME assay_guard_test_bom_${_assay_part}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.test_bom --part ${_assay_part}/5)
  set_tests_properties(assay_guard_test_bom_${_assay_part} PROPERTIES LABELS "ci_guard;elf"
    ENVIRONMENT "ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX};ASSAY_TEST_BUILD_DIR=${CMAKE_BINARY_DIR}")
endforeach()
# The longest of these tests run in parts, so that ctest can run the parts at the same time (the parts of
# assay.core.testing).  Part K runs each group of cases whose position modulo the count of parts is K.
foreach(_assay_test loop.test_land loop.test_gate loop.test_farm loop.test_farm_failures loop.test_far_tests
        loop.test_away core.test_proc)
  string(REPLACE "." "_" _assay_test_name "assay_${_assay_test}")
  # The two tests of the gate have more than fifty groups each.
  set(_assay_parts 6)
  if(_assay_test MATCHES "test_land$|test_gate$")
    set(_assay_parts 16)
  endif()
  math(EXPR _assay_last_part "${_assay_parts} - 1")
  foreach(_assay_part RANGE ${_assay_last_part})
    crucible_script_test(NAME ${_assay_test_name}_${_assay_part} NEAR
      COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.${_assay_test}
              --part ${_assay_part}/${_assay_parts})
    set_tests_properties(${_assay_test_name}_${_assay_part} PROPERTIES LABELS "ci_guard;meta")
  endforeach()
endforeach()
# The test of the reader of utils/tools/quarantine/kinds.def
# (utils/assay/core/kinds.py) compares its rows with the kinds.txt that the
# plugin of this build writes, so the two readings of the file cannot differ.
crucible_script_test(NAME assay_core_test_kinds
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.core.test_kinds)
set_tests_properties(assay_core_test_kinds PROPERTIES LABELS "ci_guard;meta"
  ENVIRONMENT "ASSAY_TEST_BUILD_DIR=${CMAKE_BINARY_DIR}")
# The check file of foundation/os/Syscall.h refuses an enumerator with the name
# of a call of a deny row of the rule table, from its own list of the names.
# The test compares that list with the deny rows, so the two cannot differ.
crucible_script_test(NAME assay_guard_test_denied_syscalls
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.test_denied_syscalls)
set_tests_properties(assay_guard_test_denied_syscalls PROPERTIES LABELS "ci_guard;meta")
# The tests of the tracer and of its guard for the far host trace planted tests, so the launcher does not trace them.
foreach(_assay_test loop.test_tracer loop.test_far_guard)
  string(REPLACE "." "_" _assay_test_name "assay_${_assay_test}")
  crucible_script_test(NAME ${_assay_test_name} TRACE never
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.${_assay_test})
  set_tests_properties(${_assay_test_name} PROPERTIES LABELS "ci_guard;meta")
endforeach()
# The tests of the items of the evidence and of the runner of the kind repetition run the ctest of this build on the
# fake build tree of `loop test`.  The test of the items also builds a planted project with the compiler of this build.
foreach(_assay_test loop.evidence.test_items loop.evidence.test_repetition loop.evidence.test_search)
  string(REPLACE "." "_" _assay_test_name "assay_${_assay_test}")
  crucible_script_test(NAME ${_assay_test_name}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.${_assay_test})
  set_tests_properties(${_assay_test_name} PROPERTIES LABELS "ci_guard;meta"
    ENVIRONMENT "ASSAY_TEST_CTEST=${CMAKE_CTEST_COMMAND};ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX}")
endforeach()
# The test of the rule clang-format runs the pinned clang-format on planted
# files.  `python3 utils/bin/setup install clang-format` installs it.  With no
# install of the pin, the test runs only its cases with no formatter, and it
# exits with 77.
crucible_script_test(NAME assay_guard_engines_meta_test_clang_format
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.meta.test_clang_format)
set_tests_properties(assay_guard_engines_meta_test_clang_format PROPERTIES LABELS "ci_guard;meta"
  SKIP_RETURN_CODE 77)
# The test of the ledger writes compiles the planted headers of the plants of
# header-constexpr-ops, so it gets the compiler of this build.
crucible_script_test(NAME assay_guard_engines_buildsys_test_ledger_writes
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.guard.engines.buildsys.test_ledger_writes)
set_tests_properties(assay_guard_engines_buildsys_test_ledger_writes PROPERTIES LABELS "ci_guard;meta"
  ENVIRONMENT "ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX}")
# The test of the CMake reader configures a scratch project, so it gets the programs of this build.
crucible_script_test(NAME assay_readers_test_cmake
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.readers.test_cmake)
set_tests_properties(assay_readers_test_cmake PROPERTIES LABELS "ci_guard;meta"
  ENVIRONMENT "ASSAY_TEST_CMAKE=${CMAKE_COMMAND};ASSAY_TEST_CXX=${CMAKE_CXX_COMPILER};ASSAY_TEST_NINJA=${CMAKE_MAKE_PROGRAM}")
# The test of the Ninja reader builds a scratch graph, so it gets the ninja of this build.
crucible_script_test(NAME assay_readers_test_ninja
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.readers.test_ninja)
set_tests_properties(assay_readers_test_ninja PROPERTIES LABELS "ci_guard;meta"
  ENVIRONMENT "ASSAY_TEST_NINJA=${CMAKE_MAKE_PROGRAM}")
# The test of the ctest reader configures and tests a scratch project with the test launcher, so it gets the cmake
# and the ctest of this build.
crucible_script_test(NAME assay_readers_test_ctest
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.readers.test_ctest)
set_tests_properties(assay_readers_test_ctest PROPERTIES LABELS "ci_guard;meta"
  ENVIRONMENT "ASSAY_TEST_CMAKE=${CMAKE_COMMAND};ASSAY_TEST_CTEST=${CMAKE_CTEST_COMMAND}")
# The test of the SARIF reader compares the reader with the text output of the
# compiler of this build.  The tests of the ELF reader, of the DWARF reader, of
# the reader of the library bytes and of the reader of a disassembly read the
# objects that the compiler of this build gives.  The test of the reader of
# a link map reads the map that the pinned mold writes of a link with the
# compiler of this build.  The test of the reader of the statistics of ccache
# compiles through ccache with the compiler of this build.
foreach(_assay_test readers.test_sarif readers.test_elf readers.test_objdump
        readers.test_linkmap readers.test_dwarf readers.test_library_bytes readers.test_ccache)
  string(REPLACE "." "_" _assay_test_name "assay_${_assay_test}")
  crucible_script_test(NAME ${_assay_test_name}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard selftest tests.${_assay_test})
  set_tests_properties(${_assay_test_name} PROPERTIES LABELS "ci_guard;meta"
    ENVIRONMENT "ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX}")
endforeach()

# A property test of fixy/check/Property.h, after the call that adds its
# target and its test.  The test takes the shared main of property_main.cpp,
# which mints the plan of the runs from the arguments of main, so the test
# defines crucible::test::run_properties in place of main.  The label property
# makes the test an item of `loop evidence run search`, which gives it the
# flags --seed= and --scale= (utils/assay/loop/evidence/targets.py).
function(crucible_property_test name)
  if(ARGC GREATER 1)
    message(FATAL_ERROR "crucible_property_test(${name}): one argument, the name of a test target, not ${ARGC}")
  endif()
  target_sources(${name} PRIVATE ${CMAKE_SOURCE_DIR}/test/property_main.cpp)
  target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/test)
  target_link_libraries(${name} PRIVATE fixy)
  set_property(TEST ${name} APPEND PROPERTY LABELS property)
endfunction()

# Random programs that are faster than their pipeline.  ctest runs a few of them, and
# `loop evidence run search` runs many.
crucible_test(test_record_pause_random)
crucible_property_test(test_record_pause_random)
set_tests_properties(test_record_pause_random PROPERTIES TIMEOUT 240)

add_subdirectory(foundation)
add_subdirectory(bare)
add_subdirectory(fixy)
add_subdirectory(session_oracle)
add_subdirectory(ct)
add_subdirectory(order_proof)
add_subdirectory(layer)
add_subdirectory(shape)
add_subdirectory(model)

# The blocks that the pipeline takes for a batch, and the order and the hashes of
# its regions.  The test counts the calls of the allocation door, with the
# function of test/foundation/CMakeLists.txt, so it stands after that directory.
crucible_test(test_background_thread_marker_block)
crucible_counted_heap_test(test_background_thread_marker_block)

# The fuzz harnesses (opt-in).  test/fuzz/README.md tells how to run them.
#   ctest -L fuzz_property  the property tests on Philox-derived input
#   ctest -L fuzz_boundary  the boundary harnesses, on their seeds and mutated copies
# AFL++ with its GCC plugin drives the same boundary harnesses for a
# coverage-guided campaign (`loop fuzz`, utils/assay/loop/fuzz.py).
option(CRUCIBLE_FUZZ "Build property + boundary fuzz harnesses" OFF)
if(CRUCIBLE_FUZZ AND CRUCIBLE_TSAN AND CMAKE_BUILD_TYPE STREQUAL "Debug")
  message(FATAL_ERROR "The fuzz harnesses build under ASan, and CRUCIBLE_TSAN puts ThreadSanitizer on every target.  Set CRUCIBLE_FUZZ to OFF in a ThreadSanitizer build.")
endif()
if(CRUCIBLE_FUZZ)
  add_subdirectory(fuzz)
endif()
