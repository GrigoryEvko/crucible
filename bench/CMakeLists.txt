# Benchmark targets — O3 + native, no sanitizers.
# Built separately from tests:
#   cmake --preset bench && cmake --build --preset bench
#   ./build-bench/bench/bench_trace_ring
#
# A bench loads the eBPF sense hub only with three Linux capabilities:
#
#   cap_bpf               — bpf_prog_load (tracepoint)
#   cap_perfmon           — perf_event_open on tracepoint IDs
#   cap_dac_read_search   — read /sys/kernel/tracing/events/*/id
#
# `python3 utils/bin/loop bench` runs each bench through the launcher
# /usr/local/bin/crucible-caps, which gives them (utils/assay/loop/caps.py).

# eBPF sense hub: the substrate lives in include/crucible/perf/SenseHub.h
# and src/perf/SenseHub.cpp, and is bundled into the production
# `crucible_perf` static library wired by the root CMakeLists.txt via
# cmake/CrucibleBpf.cmake.
# Bench targets get the loader transitively when they link
# `crucible` — no per-bench BPF wiring needed below.
#
# The CRUCIBLE_HAVE_BPF compile definition is set PUBLIC on the
# `crucible` target (1 if the substrate compiled in, 0 otherwise),
# so bench_harness.h's #if defined(CRUCIBLE_HAVE_BPF)... gate fires
# correctly for every bench target without re-declaring the macro
# below.

# The directory builds the pinned reference libraries, which take no flag of
# the tree.  So its compile rule holds no flag of a library, and each bench
# gets the flags through the link (cmake/SharedFlags.cmake).
crucible_leave_out_flags(${CRUCIBLE_FLAG_LIBRARIES})

# crucible_bench(NAME [CORES COUNT] [OWN_OUTPUT]) makes the bench NAME from
# NAME.cpp.  A bench whose threads run at the same time states their count with CORES.
# The definition CRUCIBLE_BENCH_CORES=COUNT then tells `loop bench` to claim
# that many isolated cores for each run, one for each thread, and the harness
# pins each thread to one of them (the cores of a run of
# utils/assay/loop/bench.py).  A bench with no CORES gets one core.
# A program with OWN_OUTPUT prints no report of the harness, and a command of
# its own runs it and reads its lines, such as `loop cells`.  `loop bench`, its
# evidence and `loop pgo` do not list it, because they can judge no run of it.
function(crucible_bench name)
  cmake_parse_arguments(PARSE_ARGV 1 _bench "OWN_OUTPUT" "CORES" "")
  if(_bench_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR
      "crucible_bench(${name}): the arguments '${_bench_UNPARSED_ARGUMENTS}' are not CORES COUNT or OWN_OUTPUT")
  endif()
  add_executable(${name} ${name}.cpp)
  if(DEFINED _bench_CORES)
    if(NOT _bench_CORES MATCHES "^[1-9][0-9]*$")
      message(FATAL_ERROR "crucible_bench(${name}): CORES is '${_bench_CORES}', and it must be a count of at least one")
    endif()
    target_compile_definitions(${name} PRIVATE CRUCIBLE_BENCH_CORES=${_bench_CORES})
  endif()
  target_link_libraries(${name} PRIVATE crucible)
  # Each loop starts a line of 64 bytes, so a change of other code does not
  # move a timed loop inside its line.  With loops at 16 bytes, the roof of
  # bench_core_strided took 130 or 150 ns at L1 for one code, by the place of
  # its timed loop.
  target_compile_options(${name} PRIVATE
    -O3 -march=native -mtune=native -fno-omit-frame-pointer -falign-loops=64)
  target_compile_definitions(${name} PRIVATE CRUCIBLE_BENCH)
  # The CRUCIBLE_HAVE_BPF compile definition (1 when libbpf and the BPF
  # compiler are available, 0 otherwise) is set PUBLIC on the `crucible`
  # target by the root CMakeLists.txt and propagates here via the
  # link above.  Bench harness gates on it directly — no per-bench
  # macro definition needed.  `loop bench` reads the cache entry
  # CRUCIBLE_HAVE_BPF, and it runs each bench of a build with BPF
  # through the launcher.
  # The folder marks the target as a bench in the CMake file API.
  # `loop bench` and `loop pgo` read the bench list from there, through
  # bench_targets() of utils/assay/loop/bench.py.
  if(NOT _bench_OWN_OUTPUT)
    set_target_properties(${name} PROPERTIES FOLDER crucible_bench)
  endif()
  # The kernel balances no thread over the fenced cores of `loop bench`.  So a memory
  # helper would stay on the core of its starter, and its steps would make the row not
  # valid.
  set_target_properties(${name} PROPERTIES CRUCIBLE_HAS_NO_MEMORY_HELPER TRUE)
  # The scan of the timed windows at the end of this file reads each bench.
  set_property(GLOBAL APPEND PROPERTY CRUCIBLE_BENCH_TARGETS ${name})

  # Asm dump (gitignored, opt-in via -DCRUCIBLE_DUMP_ASM=ON).
  crucible_dump_asm(${name})
endfunction()

# crucible_bench_reference(TARGET TOOL DEFINITION SOURCE...) gives the bench
# TARGET a pinned source of the state of the art: the pin TOOL of
# utils/pins.txt, which `python3 utils/bin/setup install TOOL` puts into the
# tools directory (the sources of the bench of utils/assay/setup/install.py).
# The configure asks the install module for the directory src of the source,
# with no network.  When the source is at its pin, TARGET gets that
# directory as a system include directory, the compile definition
# DEFINITION=1 and each SOURCE, which holds the doors to the reference.  When
# the tools directory holds no source at the pin, the configure prints the
# install command, and TARGET builds with no DEFINITION and with no SOURCE, so
# the bench omits the rows of that reference.  Only the bench presets build
# a bench, so the product links none of the code of a reference.
#
# Each SOURCE compiles with no _FORTIFY_SOURCE, as the authors of a reference
# ship it.  With the macro, a copy of the reference reaches __memcpy_chk of the
# C library, and that check is no work of the reference.  With no macro, the
# copy runs the hidden memcpy of foundation_memory, as each other copy of the
# program does, and not the memcpy of glibc.  A reference with no SOURCE is
# only headers.  Its code compiles in the unit of the bench, with the flags of
# that unit.
#
# With RAISES before the sources, the source of the reference raises a C++
# exception, such as the pinned MPMCQueue of Erik Rigtorp on a capacity of
# zero, and it does not compile with no exceptions.  TARGET then compiles with
# -fexceptions, as a unit that includes PyTorch does.  Each timed op of a bench
# is noexcept and calls only noexcept code, so the flag adds no landing pad to
# a timed loop, and the archives of the base stay as the product builds them.
function(crucible_bench_reference target tool definition)
  cmake_parse_arguments(PARSE_ARGV 3 reference "RAISES" "" "")
  execute_process(
    COMMAND "${CRUCIBLE_PYTHON3}" -S "${CMAKE_SOURCE_DIR}/utils/bin/setup" install --print-bin "${tool}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE directory
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT status EQUAL 0 OR directory STREQUAL "")
    message(STATUS "${target}: the pinned ${tool} is not installed, so the bench omits its rows.  Install it with: "
                   "python3 ${CMAKE_SOURCE_DIR}/utils/bin/setup install ${tool}")
    return()
  endif()
  target_include_directories(${target} SYSTEM PRIVATE "${directory}")
  target_compile_definitions(${target} PRIVATE ${definition}=1)
  target_sources(${target} PRIVATE ${reference_UNPARSED_ARGUMENTS})
  foreach(source IN LISTS reference_UNPARSED_ARGUMENTS)
    set_property(SOURCE "${source}" APPEND PROPERTY COMPILE_OPTIONS -U_FORTIFY_SOURCE)
  endforeach()
  if(reference_RAISES)
    target_compile_options(${target} PRIVATE -fexceptions)
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${directory}")
endfunction()

# The steal clock of the host for the cores of a claim, which loop bench reads
# before and after each run (utils/assay/loop/bench.py).  It is no bench, so
# it has no folder crucible_bench, and `loop bench` lists it as no target.  A
# build with no BPF substrate has no steal clock, and loop bench then reads the
# steal ticks of /proc/stat.
if(CRUCIBLE_HAVE_BPF)
  add_executable(steal_clock_read steal_clock_read.cpp)
  target_link_libraries(steal_clock_read PRIVATE crucible)
  target_compile_definitions(steal_clock_read PRIVATE CRUCIBLE_BENCH)
endif()

# ── Migrated to the new bench::Run / Report / Compare API ─────────────
crucible_bench(bench_meta_zero)
crucible_bench(bench_observe_metrics_swmr)
crucible_bench(bench_cipher)
crucible_bench(bench_ckernel)
crucible_bench(bench_content_hash)
crucible_bench(bench_core_atomic)
crucible_bench(bench_chase_lev_deque)
crucible_bench(bench_sleep_roster CORES 5)
crucible_bench(bench_worker_pool CORES 9)
crucible_bench(bench_pool_birth CORES 9)
crucible_bench(bench_thread_fork CORES 9)
crucible_bench(bench_thread_start CORES 16)
crucible_bench(bench_pool_scaling CORES 9)
crucible_bench(bench_barrier CORES 5)
crucible_bench(bench_spin_isolation CORES 6)
crucible_bench(bench_channel_forms)
# The producer and the 15 consumers of the largest row, each on a core of its own.
crucible_bench(bench_broadcast_ring CORES 16)
crucible_bench(bench_thread_local_ref)
crucible_bench(bench_thread_slot)
crucible_bench(bench_core_containers)
crucible_bench(bench_core_region)
crucible_bench(bench_core_walk)
crucible_bench(bench_core_reduce)
crucible_bench(bench_core_sort)
# The stable reference fluxsort, and on x86-64 the vector roof x86-simd-sort:
# its AVX2 arm in a unit at x86-64-v3, and the arm of the host.
crucible_bench_reference(bench_core_sort fluxsort CRUCIBLE_BENCH_FLUXSORT bench_core_sort_fluxsort.cpp)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  crucible_bench_reference(bench_core_sort x86-simd-sort CRUCIBLE_BENCH_X86_SIMD_SORT bench_core_sort_simd.cpp
                           bench_core_sort_simd_avx2.cpp)
  set_property(SOURCE bench_core_sort_simd_avx2.cpp APPEND PROPERTY COMPILE_OPTIONS -march=x86-64-v3)
endif()
# fp::fma at three levels in one program: two units at x86-64 and x86-64-v2
# run the exact form, and the main unit at the host runs the instruction.
# The flags of a source come after the flags of the target, so the last
# -march word of each unit is its own.  On aarch64 the three units compile
# for the host.
crucible_bench(bench_core_fma)
target_sources(bench_core_fma PRIVATE fma_bench_v1.cpp fma_bench_v2.cpp)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  set_source_files_properties(fma_bench_v1.cpp PROPERTIES COMPILE_OPTIONS -march=x86-64)
  set_source_files_properties(fma_bench_v2.cpp PROPERTIES COMPILE_OPTIONS -march=x86-64-v2)
endif()
crucible_bench(bench_core_strided)
# Nine threads: eight shards, each on its own core, and the measuring thread.
crucible_bench(bench_parallel_pointwise CORES 9)
# Five threads: four children, each on its own core, and the measuring thread.
crucible_bench(bench_spawn_arm CORES 5)
# The trip of one item over the stream ring and over the SPSC ring, with a budget for the ratio.  Two threads run in one
# L3 group and then in two groups.  A claim of nine cores holds a core of a second group.
crucible_bench(bench_ring_trips CORES 9)
# Rows of 1 to 8 threads, one on each core of one L3 group, and one core of a second group for the consumer of the
# spsc rows in another L3 group.  --cores 16 adds the row of 16 threads.  The pinned queues of Erik Rigtorp are the
# references of the two rings.  The rows of each group of ops are a unit of their own, and the units compile in parallel.
crucible_bench(bench_thread_scaling CORES 9)
target_sources(
  bench_thread_scaling
  PRIVATE bench_thread_scaling_adds.cpp
          bench_thread_scaling_calls.cpp
          bench_thread_scaling_lanes_channel.cpp
          bench_thread_scaling_merge.cpp
          bench_thread_scaling_merge_channel.cpp
          bench_thread_scaling_mpmc.cpp
          bench_thread_scaling_mpsc.cpp
          bench_thread_scaling_spsc.cpp)
crucible_bench_reference(bench_thread_scaling rigtorp-spscqueue CRUCIBLE_BENCH_RIGTORP_SPSC)
crucible_bench_reference(bench_thread_scaling rigtorp-mpmcqueue CRUCIBLE_BENCH_RIGTORP_MPMC RAISES)
crucible_bench_reference(bench_thread_scaling moodycamel-concurrentqueue CRUCIBLE_BENCH_MOODYCAMEL)
# The trip of a dialog against its limit, with a partner in the same L3 group and one in another group.  A claim of nine
# cores holds a core of a second group.
crucible_bench(bench_dialog CORES 9)
# A large content between two threads: the loop of chunks beside whole blocks, with a reader in the same L3 group and one
# in another group.
crucible_bench(bench_chunk_loop CORES 9)
# One producer and one consumer over a merge channel of one lane: the trips of bursts, and the two sides of a stream.
crucible_bench(bench_merge_pair CORES 2)
# Seven producers and one consumer over a merge channel, each on a core of one L3 group.
crucible_bench(bench_merge_many CORES 8)
# The floor and the costs of the consumer of a merge: one reader and up to 13 writers, the writers in the L3 group of
# the reader and in the other group of the claim, and the batch pops of one core alone.
# The rows of each argument are a unit of their own, and the units compile in parallel.
crucible_bench(bench_merge_consumer CORES 14)
target_sources(
  bench_merge_consumer
  PRIVATE bench_merge_consumer_floor.cpp
          bench_merge_consumer_groups.cpp
          bench_merge_consumer_hold.cpp
          bench_merge_consumer_lines.cpp
          bench_merge_consumer_push.cpp
          bench_merge_consumer_scale.cpp
          bench_merge_consumer_tails.cpp)

# ── The reference allocators of bench_alloc_scaling ──────────────────
#
# jemalloc, mimalloc and snmalloc are pins of utils/pins.txt.  Each builds as
# a static library whose public symbols take a prefix: je_, mi_ and sn_.  No
# library defines malloc, free, another call of the allocator of the C
# library, or an operator new or delete of C++, so no reference interposes
# the allocator of the process.  Each library takes the flags of its own
# build, apart from -fPIC for the executables of the tree, which are PIE, and
# the control-flow protection that the rule artifacts asks of each object of
# an executable.  No library takes the flags of the tree.
#   jemalloc   its configure script and make, in a directory of the build,
#              with the prefix je_ and with no C++ part (--disable-cxx)
#   mimalloc   its one unit src/static.c, with no MI_MALLOC_OVERRIDE and no
#              weak std::get_new_handler (MI_NO_CXX_NEW_HANDLER)
#   snmalloc   its unit override/malloc.cc alone, with the prefix sn_.  The
#              unit override/new.cc defines the operators of C++, so the
#              library leaves it out
# A pin that the tools directory does not hold gives no library, and the
# bench omits the rows of that reference and its unit
# bench_alloc_scaling_REFERENCE.cpp.  After the link, the check
# check_no_interposition.cmake reads the symbols that the bench defines,
# and it refuses each name of the allocator of the C library and each
# operator new or delete.
function(crucible_pinned_source tool result)
  execute_process(
    COMMAND "${CRUCIBLE_PYTHON3}" -S "${CMAKE_SOURCE_DIR}/utils/bin/setup" install --print-bin "${tool}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE directory
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT status EQUAL 0 OR directory STREQUAL "")
    message(STATUS "bench: the pinned ${tool} is not installed, so the benches omit its rows.  Install it with: "
                   "python3 ${CMAKE_SOURCE_DIR}/utils/bin/setup install ${tool}")
    set(${result} "" PARENT_SCOPE)
    return()
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${directory}")
  set(${result} "${directory}" PARENT_SCOPE)
endfunction()

function(crucible_alloc_references target)
  set(_reference_flags -O3 -DNDEBUG -fPIC -fcf-protection=full -fvisibility=hidden -ftls-model=initial-exec)

  crucible_pinned_source(mimalloc _mimalloc_directory)
  if(NOT _mimalloc_directory STREQUAL "")
    add_library(mimalloc_reference STATIC "${_mimalloc_directory}/src/static.c")
    target_include_directories(mimalloc_reference SYSTEM PUBLIC "${_mimalloc_directory}/include")
    target_compile_definitions(mimalloc_reference PRIVATE MI_NO_CXX_NEW_HANDLER)
    target_compile_options(mimalloc_reference PRIVATE ${_reference_flags} -fno-builtin-malloc)
    target_link_libraries(${target} PRIVATE mimalloc_reference)
    target_compile_definitions(${target} PRIVATE CRUCIBLE_BENCH_MIMALLOC=1)
    target_sources(${target} PRIVATE ${target}_mimalloc.cpp)
  endif()

  # The flags of the shim of the snmalloc build (its function compile), with
  # no exceptions, so the library imports no personality routine of C++.
  crucible_pinned_source(snmalloc _snmalloc_directory)
  if(NOT _snmalloc_directory STREQUAL "")
    add_library(snmalloc_reference STATIC "${_snmalloc_directory}/snmalloc/override/malloc.cc")
    set_target_properties(snmalloc_reference PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS OFF)
    target_include_directories(snmalloc_reference SYSTEM PRIVATE "${_snmalloc_directory}")
    target_compile_definitions(snmalloc_reference PRIVATE
      SNMALLOC_STATIC_LIBRARY_PREFIX=sn_
      SNMALLOC_USE_CXX11_THREAD_ATEXIT_DIRECT
      SNMALLOC_USE_WAIT_ON_ADDRESS=1
      SNMALLOC_CHECK_LOADS=false
      SNMALLOC_PAGEID=false
      "SNMALLOC_EXPORT=__attribute__((visibility(\"default\")))")
    target_compile_options(snmalloc_reference PRIVATE ${_reference_flags} -fno-exceptions -fno-rtti
      -fomit-frame-pointer -ffunction-sections)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
      target_compile_options(snmalloc_reference PRIVATE -mcx16 -mprfchw)
    endif()
    target_link_libraries(${target} PRIVATE snmalloc_reference)
    target_compile_definitions(${target} PRIVATE CRUCIBLE_BENCH_SNMALLOC=1)
    target_sources(${target} PRIVATE ${target}_snmalloc.cpp)
  endif()

  # The configure script of jemalloc adds its own flags, -O3 among them, after
  # the CFLAGS of the call.  The build writes only into its binary directory,
  # and the source directory of the tools directory stays as the pin gave it.
  crucible_pinned_source(jemalloc _jemalloc_directory)
  find_program(CRUCIBLE_MAKE_PROGRAM make)
  if(NOT _jemalloc_directory STREQUAL "" AND NOT CRUCIBLE_MAKE_PROGRAM)
    message(STATUS "bench_alloc_scaling: the host has no make, which builds the pinned jemalloc, so the bench omits "
                   "its rows")
  endif()
  if(NOT _jemalloc_directory STREQUAL "" AND CRUCIBLE_MAKE_PROGRAM)
    set(_jemalloc_binary "${CMAKE_CURRENT_BINARY_DIR}/jemalloc_reference")
    ExternalProject_Add(jemalloc_reference_build
      SOURCE_DIR "${_jemalloc_directory}"
      BINARY_DIR "${_jemalloc_binary}"
      DOWNLOAD_COMMAND ""
      UPDATE_COMMAND ""
      CONFIGURE_COMMAND "${_jemalloc_directory}/configure" "CC=${CMAKE_C_COMPILER}"
                        "CFLAGS=-O3 -fPIC -fcf-protection=full" --with-jemalloc-prefix=je_
                        --with-private-namespace=je_internal_ --disable-cxx --disable-libdl --disable-doc
      # Ninja gives make no job server, so the job count is fixed: about
      # fifty units at -O3 take some tens of seconds on eight jobs.
      BUILD_COMMAND "${CRUCIBLE_MAKE_PROGRAM}" -j 8 build_lib_static
      INSTALL_COMMAND ""
      BUILD_BYPRODUCTS "${_jemalloc_binary}/lib/libjemalloc.a"
      LOG_CONFIGURE ON
      LOG_BUILD ON
      LOG_OUTPUT_ON_FAILURE ON)
    # The bench declares the calls of jemalloc itself, so the library gives
    # no include directory: the generated header is in the build directory,
    # under the source root, where the quarantine plugin refuses its pragma.
    add_library(jemalloc_reference STATIC IMPORTED)
    set_target_properties(jemalloc_reference PROPERTIES IMPORTED_LOCATION "${_jemalloc_binary}/lib/libjemalloc.a")
    add_dependencies(jemalloc_reference jemalloc_reference_build)
    target_link_libraries(${target} PRIVATE jemalloc_reference)
    target_compile_definitions(${target} PRIVATE CRUCIBLE_BENCH_JEMALLOC=1)
    target_sources(${target} PRIVATE ${target}_jemalloc.cpp)
  endif()

  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}" "-DBINARY=$<TARGET_FILE:${target}>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_interposition.cmake"
    VERBATIM)
endfunction()

# Rows of 1 to 8 threads, one on each core of one L3 group, and one core of a second group for the pair rows across two
# groups.  --cores 16 adds the rows of 16 threads.  The three reference allocators of the block above take their place
# beside the allocation door of the base.  enable_language must run at the scope of the file, so the C language and
# the module ExternalProject come here, before the call.
enable_language(C)
include(ExternalProject)
# Each allocator has its own unit, and the base has three (the units of bench_alloc_scaling_rows.h).
crucible_bench(bench_alloc_scaling CORES 9)
target_sources(bench_alloc_scaling PRIVATE bench_alloc_scaling_base.cpp bench_alloc_scaling_base_block.cpp
                                           bench_alloc_scaling_base_mix.cpp bench_alloc_scaling_floor.cpp
                                           bench_alloc_scaling_glibc.cpp)
crucible_alloc_references(bench_alloc_scaling)
# The smoke run of the base alloc-test row with one and two threads.  Its
# worker calls the body that RawWorkers owns until the join.  In the build of
# bench-fuzz, AddressSanitizer reports a read of a body after the end of its
# scope (stack-use-after-scope), so the test fails if a worker reads a body
# that ended before the worker called it.
add_test(NAME bench_alloc_scaling_workers_smoke COMMAND bench_alloc_scaling base alloc-test 2)
set_tests_properties(bench_alloc_scaling_workers_smoke PROPERTIES
  TIMEOUT 120
  ENVIRONMENT "CRUCIBLE_BENCH_JSON=0"
  LABELS "bench")
# The owner read of the chunk map against the lookups of the metadata of a
# block in mimalloc and jemalloc.  The libraries of the two references come
# from the call above, and the check of the symbols runs on this binary too.
crucible_bench(bench_alloc_owner_lookup)
foreach(_reference mimalloc jemalloc)
  if(TARGET ${_reference}_reference)
    string(TOUPPER "${_reference}" _reference_upper)
    target_link_libraries(bench_alloc_owner_lookup PRIVATE ${_reference}_reference)
    target_compile_definitions(bench_alloc_owner_lookup PRIVATE CRUCIBLE_BENCH_${_reference_upper}=1)
  endif()
endforeach()
add_custom_command(TARGET bench_alloc_owner_lookup POST_BUILD
  COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}" "-DBINARY=$<TARGET_FILE:bench_alloc_owner_lookup>"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_interposition.cmake"
  VERBATIM)
# The fast paths of the heap state of the allocator of the base on one core:
# the pair, the rows with refills and flushes, the warm rows and the pair
# through a call, against mimalloc and jemalloc, with the speed of light of
# the core and the two measures of the heap table.
crucible_bench(bench_alloc_fast_paths)
foreach(_reference mimalloc jemalloc)
  if(TARGET ${_reference}_reference)
    string(TOUPPER "${_reference}" _reference_upper)
    target_link_libraries(bench_alloc_fast_paths PRIVATE ${_reference}_reference)
    target_compile_definitions(bench_alloc_fast_paths PRIVATE CRUCIBLE_BENCH_${_reference_upper}=1)
  endif()
endforeach()
add_custom_command(TARGET bench_alloc_fast_paths POST_BUILD
  COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}" "-DBINARY=$<TARGET_FILE:bench_alloc_fast_paths>"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_interposition.cmake"
  VERBATIM)
# The speed of a loop over some long arrays that live together, which the starts
# of their blocks decide.
crucible_bench(bench_alloc_arrays)
# One object on the heap from its source to its end: a Box of the base against
# malloc, memcpy and free of mimalloc, jemalloc and the C library, with the same
# copy in the frame as the floor.
crucible_bench(bench_alloc_objects)
foreach(_reference mimalloc jemalloc)
  if(TARGET ${_reference}_reference)
    string(TOUPPER "${_reference}" _reference_upper)
    target_link_libraries(bench_alloc_objects PRIVATE ${_reference}_reference)
    target_compile_definitions(bench_alloc_objects PRIVATE CRUCIBLE_BENCH_${_reference_upper}=1)
  endif()
endforeach()
add_custom_command(TARGET bench_alloc_objects POST_BUILD
  COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}" "-DBINARY=$<TARGET_FILE:bench_alloc_objects>"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_interposition.cmake"
  VERBATIM)
# The cells of the allocator: the memory and the work of one piece of work, with
# one process for each cell (bench_alloc_cells_table.h).  The smoke run is the
# cell with the most sizes.  It fails when the kernel gives less resident memory
# than the written bytes of its live blocks.  setarch gives the program the same
# addresses in each run, so its values are equal.
crucible_bench(bench_alloc_cells OWN_OUTPUT)
target_sources(bench_alloc_cells PRIVATE bench_alloc_cells_turns.cpp bench_alloc_cells_programs.cpp
                                         bench_alloc_cells_writers.cpp)
crucible_script_test(NAME bench_alloc_cells_smoke
  COMMAND setarch -R $<TARGET_FILE:bench_alloc_cells> --cell mix/8MiB/256MiB/1t --counts)
set_tests_properties(bench_alloc_cells_smoke PROPERTIES
  TIMEOUT 120
  LABELS "bench")
# The memory of a program with the base beside mimalloc, jemalloc, snmalloc and the
# C library: what it holds more than its live blocks, and how fast free memory goes
# back.  No value is a time, so it takes no reserved core.  `loop beside` runs its cells.
crucible_bench(bench_alloc_memory OWN_OUTPUT)
foreach(_reference mimalloc jemalloc snmalloc)
  if(TARGET ${_reference}_reference)
    string(TOUPPER "${_reference}" _reference_upper)
    target_link_libraries(bench_alloc_memory PRIVATE ${_reference}_reference)
    target_compile_definitions(bench_alloc_memory PRIVATE CRUCIBLE_BENCH_${_reference_upper}=1)
  endif()
endforeach()
add_custom_command(TARGET bench_alloc_memory POST_BUILD
  COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}" "-DBINARY=$<TARGET_FILE:bench_alloc_memory>"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_interposition.cmake"
  VERBATIM)
# The smoke run is a cell that sleeps for no reading.  It starts each process of a
# cell, and it fails when the kernel gives less memory than the live blocks hold.
crucible_script_test(NAME bench_alloc_memory_smoke
  COMMAND $<TARGET_FILE:bench_alloc_memory> --cell churn/medium/512MiB/8t/ours-helper --counts)
set_tests_properties(bench_alloc_memory_smoke PROPERTIES
  TIMEOUT 120
  LABELS "bench")
# The longest waits of a take and of a free: a pair of a large block, 8 busy
# threads, and 8 threads that go on with small work after a phase.  Nine cores:
# the 8 threads and the purger of the process run on one core each.
crucible_bench(bench_alloc_waits CORES 9)
# The first takes of a thread that slept for 4 s, with 128 threads on seven
# cores and the memory helper on the eighth one.  A run takes about 13 s, and
# `loop cold-wakes` runs it.  The smoke run has eight threads and rests of 20 ms.
crucible_bench(bench_cold_wakes CORES 8 OWN_OUTPUT)
crucible_script_test(NAME bench_cold_wakes_smoke
  COMMAND $<TARGET_FILE:bench_cold_wakes> --short)
set_tests_properties(bench_cold_wakes_smoke PROPERTIES
  TIMEOUT 120
  PASS_REGULAR_EXPRESSION "\"suite\": \"cold-wakes\", \"threads\": 8,.*\"first-4000-takes\", \"samples\": 16,"
  LABELS "bench")
# The free of a block on another thread: an owner allocates a window of
# blocks, and a second thread frees them, in turns, against mimalloc and
# jemalloc.  Two cores: the owner and the freeing thread run on one core each.
crucible_bench(bench_alloc_remote_free CORES 2)
foreach(_reference mimalloc jemalloc)
  if(TARGET ${_reference}_reference)
    string(TOUPPER "${_reference}" _reference_upper)
    target_link_libraries(bench_alloc_remote_free PRIVATE ${_reference}_reference)
    target_compile_definitions(bench_alloc_remote_free PRIVATE CRUCIBLE_BENCH_${_reference_upper}=1)
  endif()
endforeach()
add_custom_command(TARGET bench_alloc_remote_free POST_BUILD
  COMMAND "${CMAKE_COMMAND}" "-DNM=${CMAKE_NM}" "-DBINARY=$<TARGET_FILE:bench_alloc_remote_free>"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_interposition.cmake"
  VERBATIM)
crucible_bench(bench_decide_compile_time)
# Six cores: the measuring thread, and the five threads of the pipeline of each
# Vigil (make_vigil of bench_dispatch.cpp), each on a core of its own.
crucible_bench(bench_dispatch CORES 6)
# A row of bench_dispatch calls crucible_dispatch_op_ex, the C entry of the
# extended dispatch, as a ctypes caller reaches it.
target_link_libraries(bench_dispatch PRIVATE crucible_vessel)
crucible_bench(bench_fp_control)
crucible_bench(bench_diag_emission)
crucible_bench(bench_iteration_detector)
crucible_bench(bench_kernel_cache)
crucible_bench(bench_keyed_hash)
# The reference of the keyed hash of the base: the official BLAKE3, its C and
# its assembly of x86-64 in the static library blake3_reference.  This
# directory enables the C and ASM languages for that library alone, and only
# a bench preset reads this directory (CRUCIBLE_BENCH), so no product preset
# compiles a line of C.  The library takes no flag of the tree, as the
# official build takes none, apart from the control-flow protection that the
# rule artifacts asks of each object of an executable.  With that flag the
# compiler sets __CET__, and the official assembly then includes <cet.h> for
# its marks of IBT and SHSTK.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  execute_process(
    COMMAND "${CRUCIBLE_PYTHON3}" -S "${CMAKE_SOURCE_DIR}/utils/bin/setup" install --print-bin blake3
    RESULT_VARIABLE _blake3_status
    OUTPUT_VARIABLE _blake3_directory
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(_blake3_status EQUAL 0 AND NOT _blake3_directory STREQUAL "")
    enable_language(C ASM)
    add_library(blake3_reference STATIC
      "${_blake3_directory}/blake3.c"
      "${_blake3_directory}/blake3_dispatch.c"
      "${_blake3_directory}/blake3_portable.c"
      "${_blake3_directory}/blake3_sse2_x86-64_unix.S"
      "${_blake3_directory}/blake3_sse41_x86-64_unix.S"
      "${_blake3_directory}/blake3_avx2_x86-64_unix.S"
      "${_blake3_directory}/blake3_avx512_x86-64_unix.S")
    target_compile_options(blake3_reference PRIVATE $<$<COMPILE_LANGUAGE:C>:-O3> -fcf-protection=full)
    # The switch of the official tests makes the CPU features of the dispatch
    # a plain variable, so the door can pick the arm of each x86-64 level.
    set_source_files_properties("${_blake3_directory}/blake3_dispatch.c" PROPERTIES
      COMPILE_DEFINITIONS "BLAKE3_TESTING;BLAKE3_ATOMICS=0")
    target_link_libraries(bench_keyed_hash PRIVATE blake3_reference)
  endif()
  crucible_bench_reference(bench_keyed_hash blake3 CRUCIBLE_BENCH_BLAKE3 bench_keyed_hash_blake3.cpp)
  # The x86-64 level of the library of the base, 0 for a build with no level.
  # The official rows run the arm of that level, so each ratio compares two
  # arms of one level.
  set(_keyed_level 0)
  if(CRUCIBLE_X86_LEVEL MATCHES "^v([1234])$")
    set(_keyed_level "${CMAKE_MATCH_1}")
  endif()
  target_compile_definitions(bench_keyed_hash PRIVATE CRUCIBLE_BENCH_KEYED_LEVEL=${_keyed_level})
endif()
crucible_bench(bench_merkle_dag)
crucible_bench(bench_meta_log)
crucible_bench(bench_net_checks)
crucible_bench(bench_phases)
# The default trace of bench_phases is in the tree: a training loop of a
# MiniGPT on the CPU, which the vessel recorded, 1091 ops in the trace format
# 1, which the loader reads too (crucible/TraceLoader.h).  A trace of more ops, such as the 36499 ops of an
# SD1.5 U-Net, gives the phases a cleaner split.  Give its path as the first
# argument of the bench.
target_compile_definitions(bench_phases PRIVATE
  CRUCIBLE_BENCH_DEFAULT_TRACE="${CMAKE_SOURCE_DIR}/test/data/minigpt_cpu.crtrace")
crucible_bench(bench_perf_loader)
crucible_bench(bench_philox)
crucible_bench(bench_plan_shapes)
crucible_bench(bench_pool_allocator)
crucible_bench(bench_reflect)
# The reference rapidhash of the hash of the Protocol family.
crucible_bench_reference(bench_reflect rapidhash CRUCIBLE_BENCH_RAPIDHASH bench_reflect_rapidhash.cpp)
crucible_bench(bench_region_cache)
crucible_bench(bench_replay_engine)
crucible_bench(bench_safety)
crucible_bench(bench_saturate)
crucible_bench(bench_schema_table)
crucible_bench(bench_serialize)
crucible_bench(bench_simd)
crucible_bench(bench_siphash)
crucible_bench(bench_smoke)
# One write_full of one byte on a regular file.
crucible_bench(bench_file_doors)
# Reads of a ring of io_uring beside the plain reads of one thread and of eight threads, from the memory
# of the kernel and from the disk.
crucible_bench(bench_ring_requests CORES 8)
# The commit of 1, 8 and 64 regions to a store on the disk, in one call and one by one.
crucible_bench(bench_cipher_commit_regions)
# One getsockopt through the borrow of a socket Handle and through its shared
# ref, which a table of cntp stores.
crucible_bench(bench_socket_doors)
# A waiter and a writer on two cores: the wake latency of each spin wait and
# the cost of a spin for the writer of its line.
crucible_bench(bench_spin_wake CORES 2)
# The distance at which the words of two cores stop to slow each other: eight cores of one L3 group, and the ninth core
# holds the partner in another group.
crucible_bench(bench_line_interference CORES 9)
# The calibration of the profile of the host (fixy/os/HostProfile.h): the
# handoff matrix of the groups, the stream bandwidth of a core, a die and a
# node, the wait arms and the interference size.  It pins a thread to each
# CPU that it measures, so it runs with no claim.  Its write and copy streams
# are loops of its own unit, which compiles with
# -fno-tree-loop-distribute-patterns, so the floors of the profile measure
# the host and not the memset and the memcpy of the program.
crucible_bench(bench_host_calibrate)
set_source_files_properties(bench_host_calibrate.cpp PROPERTIES COMPILE_OPTIONS -fno-tree-loop-distribute-patterns)
# The calibration on one CPU, as on a claim of one core.  The driver
# test/host_calibrate/check_one_core.py runs it on the last CPU of its
# affinity with a temporary directory of the profiles, and it refuses a run
# that does not end with the status 0, or a profile that states another count
# than one thread for a scope of the bandwidth.
crucible_script_test(NAME bench_host_calibrate_one_core
  COMMAND python3 ${CMAKE_SOURCE_DIR}/test/host_calibrate/check_one_core.py $<TARGET_FILE:bench_host_calibrate>)
set_tests_properties(bench_host_calibrate_one_core PROPERTIES
  TIMEOUT 600
  ENVIRONMENT "CRUCIBLE_BENCH_JSON=0")
# The test of the arithmetic of the calibration: the edge point of the L1
# keeps the fastest of its placements, and the load of the host comes from two
# planted texts of /proc/stat.  It measures nothing.
add_test(NAME bench_host_calibrate_check COMMAND bench_host_calibrate check)
set_tests_properties(bench_host_calibrate_check PROPERTIES
  TIMEOUT 60
  ENVIRONMENT "CRUCIBLE_BENCH_JSON=0"
  LABELS "bench")
# The cell of 128 bits beside libatomic of the compiler, the reference of
# each atomic operation of 16 bytes, which GCC does not put in line.
crucible_bench(bench_wide_atomic CORES 2)
target_link_libraries(bench_wide_atomic PRIVATE atomic)
crucible_bench(bench_swiss_table)
crucible_bench(bench_trace_ring)
crucible_bench(bench_concurrent_queues)
crucible_bench(bench_concurrent_saturation)
crucible_bench(bench_pipeline_dispatch)
# The program and the five threads of the pipeline of its Vigil, each on a core of its own.
crucible_bench(bench_pipeline_load CORES 6)
# The same program and pipeline in one L3 group, and then with the pipeline in another group.  A claim of 14 cores out
# of two groups of eight has at least six in each group, so the program finds five cores on each side.
crucible_bench(bench_record_pace CORES 14)
# The measuring thread and the eight threads of the largest parallel arm, each
# on a core of its own.
crucible_bench(bench_no_regression CORES 9)
# The measuring thread, the eight producers of the largest row and the
# consumer, each on a core of its own.  The measuring thread starts the
# threads of a cycle while the first ones already spin, so it has a core too.
crucible_bench(bench_mpsc_contention CORES 10)
crucible_bench(bench_permissioned_zero_cost)
# Rows of 2 and 4 threads, one on each core of one L3 group.
crucible_bench(bench_permissioned_channel CORES 4)
crucible_bench(bench_permissioned_session_handle)
crucible_bench(bench_spsc_session)
crucible_bench(bench_metalog_session)
crucible_bench(bench_swmr_session)
crucible_bench(bench_session_replay)
# The merge of session event logs, the loser tree against the scan.  The
# reference std::ranges::merge of two logs is a unit of its own, with the
# opt-out region of a measure.
crucible_bench(bench_session_log_merge)
target_sources(bench_session_log_merge PRIVATE bench_session_log_merge_reference.cpp)

# ── The one gated latency number ─────────────────────────────────────
#
# Deliberately absent from CRUCIBLE_CONTRACT_IGNORE_TUS in the root
# CMakeLists.  The six TUs on that list compile with contracts erased,
# so none of them can say what the production Release build costs —
# which is the only question this target exists to answer.  It takes
# the Release default, `observe`, and measures the armed shape.
#
# Keep it off that list.
# Six threads: the producer, and the pipeline thread and the four stages of
# each Vigil.
crucible_bench(bench_record_leaf CORES 6)
# The baseline of the hardware tier of this host (cmake/HostTier.cmake).  A
# host of a tier with no baseline file measures, prints its numbers and passes.
# A host with no tier gets the absolute path of a tier directory that does not
# exist, with the same result.  The read takes only an absolute path.
set(_record_leaf_baseline "${CMAKE_CURRENT_SOURCE_DIR}/baselines/no-tier/record_leaf.json")
if(CRUCIBLE_HOST_TIER)
  set(_record_leaf_baseline "${CMAKE_CURRENT_SOURCE_DIR}/baselines/${CRUCIBLE_HOST_TIER}/record_leaf.json")
endif()
target_compile_definitions(bench_record_leaf PRIVATE
  CRUCIBLE_RECORD_LEAF_TIER="${CRUCIBLE_HOST_TIER}"
  CRUCIBLE_RECORD_LEAF_BASELINE="${_record_leaf_baseline}")

# The latency gate of bench/.  Most of bench/ is a compile gate, but this
# test runs, compares against a committed ceiling and fails.
#
# The ceiling is the latency of a Release build with no instrumentation.
# Each configuration below measures a different program, so the test is
# registered there as disabled, and ctest lists it as not run with no red.
# The list names the configurations that do not apply, and every other
# configuration runs the gate, so a new latency configuration cannot skip it.
#
# The binary also decides for itself: a sample whose coefficient of
# variation is past the code guide's 5% bar reports SKIP and passes,
# so on a loaded box or a shared runner this reports rather than
# flaps.  A real regression on a quiet box is what turns it red.
#
# Pinning is left to the harness, which routes through
# warden::select_hot_cpu and already prefers an isolated core.
set(_record_leaf_not_measured "")
if(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
  list(APPEND _record_leaf_not_measured "the build type is '${CMAKE_BUILD_TYPE}', not Release")
endif()
if(CRUCIBLE_UBSAN_STRICT)
  list(APPEND _record_leaf_not_measured "CRUCIBLE_UBSAN_STRICT puts UBSan on every target")
endif()
if(CRUCIBLE_PGO STREQUAL "generate")
  list(APPEND _record_leaf_not_measured "CRUCIBLE_PGO=generate instruments every branch")
endif()
if(CRUCIBLE_VERIFY)
  list(APPEND _record_leaf_not_measured "CRUCIBLE_VERIFY arms the contract families that Release leaves out")
endif()
add_test(NAME bench_record_leaf COMMAND bench_record_leaf)
set_tests_properties(bench_record_leaf PROPERTIES
  TIMEOUT 300
  ENVIRONMENT "CRUCIBLE_BENCH_JSON=0"
  LABELS "bench;latency")
if(_record_leaf_not_measured)
  string(JOIN ", and " _record_leaf_reasons ${_record_leaf_not_measured})
  message(STATUS "bench_record_leaf is disabled in this configuration, because ${_record_leaf_reasons}.")
  set_tests_properties(bench_record_leaf PROPERTIES DISABLED TRUE)
endif()

# The regression budget of the strided walks: the median time of each case
# over the median time of its roof in the same run, against a budget for
# each case.  A ratio does not change with the clock of the host.  The test
# skips a case whose run drifts by more than 5%.  It measures the code of a
# Release build, so each configuration that disables bench_record_leaf
# disables it too.
crucible_bench(bench_strided_budget)
add_test(NAME bench_strided_budget COMMAND bench_strided_budget)
set_tests_properties(bench_strided_budget PROPERTIES
  TIMEOUT 300
  ENVIRONMENT "CRUCIBLE_BENCH_JSON=0"
  LABELS "bench;latency")
if(_record_leaf_not_measured)
  set_tests_properties(bench_strided_budget PROPERTIES DISABLED TRUE)
endif()

# The library core_math_reference holds the six C files of exp, log and erf
# of the pinned CORE-MATH, for float and double.  The bench and the sweep of
# fixy/fp below read it.  A tools directory with no install of the pin gives
# no library.
#
# Each C reference of fixy/fp (CORE-MATH, SLEEF, GMP and MPFR) compiles with
# the control-flow flags of the tree, _CRUCIBLE_CFI_FLAGS of
# cmake/CodeFlags.cmake.  The link keeps the control-flow property of an
# executable only if each input has it, and guard_artifacts refuses an
# executable with no such property.  _fp_reference_cfi_text is the same list
# as one text, for the C flags of a configure script or of a CMake project.
list(JOIN _CRUCIBLE_CFI_FLAGS " " _fp_reference_cfi_text)
crucible_pinned_source(core-math _core_math_directory)
if(NOT _core_math_directory STREQUAL "")
  add_library(core_math_reference STATIC
    "${_core_math_directory}/src/binary32/exp/expf.c"
    "${_core_math_directory}/src/binary32/log/logf.c"
    "${_core_math_directory}/src/binary32/erf/erff.c"
    "${_core_math_directory}/src/binary64/exp/exp.c"
    "${_core_math_directory}/src/binary64/log/log.c"
    "${_core_math_directory}/src/binary64/erf/erf.c")
  target_compile_options(core_math_reference PRIVATE -O2 -march=native -fPIC ${_CRUCIBLE_CFI_FLAGS})
endif()

# The bench of exp, log and erf of fixy/fp against glibc libm, CORE-MATH and
# SLEEF (bench/bench_fp_elementary.cpp).  Each reference has a unit of its
# own: fp_elementary_glibc.cpp, fp_elementary_core_math.cpp and
# fp_elementary_sleef.cpp.  The library sleef_reference comes from the CMake
# of the pinned SLEEF, as a static library with no test, no DFT and no quad
# library.  Its build writes only into the build directory, in some seconds.
# The unit of SLEEF declares the calls of SLEEF itself, so the library gives
# no include directory: the generated header is in the build directory, under
# the source root.  A pin that the tools directory does not hold gives no
# rows of that reference.
crucible_bench(bench_fp_elementary)
target_sources(bench_fp_elementary PRIVATE fp_elementary_glibc.cpp)
if(TARGET core_math_reference)
  target_sources(bench_fp_elementary PRIVATE fp_elementary_core_math.cpp)
  target_link_libraries(bench_fp_elementary PRIVATE core_math_reference)
  target_compile_definitions(bench_fp_elementary PRIVATE CRUCIBLE_BENCH_CORE_MATH=1)
endif()
crucible_pinned_source(sleef _sleef_directory)
if(NOT _sleef_directory STREQUAL "")
  set(_sleef_prefix "${CMAKE_CURRENT_BINARY_DIR}/sleef_reference/prefix")
  ExternalProject_Add(sleef_reference_build
    SOURCE_DIR "${_sleef_directory}"
    BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/sleef_reference/build"
    DOWNLOAD_COMMAND ""
    UPDATE_COMMAND ""
    # Each configure starts from an empty cache.  A change of the path of the
    # C compiler makes CMake delete the cache of the build directory and
    # configure again with none of the options below, so the defaults of SLEEF
    # would build its testers.
    CMAKE_ARGS --fresh "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}" -DCMAKE_BUILD_TYPE=Release
               "-DCMAKE_C_FLAGS=${_fp_reference_cfi_text}"
               "-DCMAKE_INSTALL_PREFIX=${_sleef_prefix}" -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF
               -DCMAKE_POSITION_INDEPENDENT_CODE=ON
               -DSLEEF_BUILD_TESTS=OFF -DSLEEF_BUILD_GNUABI_LIBS=OFF -DSLEEF_BUILD_DFT=OFF -DSLEEF_BUILD_QUAD=OFF
               -DSLEEF_ENABLE_TLFLOAT=OFF -DSLEEF_ENABLE_TESTER4=OFF -DSLEEF_DISABLE_MPFR=ON -DSLEEF_DISABLE_SSL=ON
               -DSLEEF_DISABLE_FFTW=ON -DSLEEF_SHOW_CONFIG=OFF
    # Ninja gives the build no job server, so the job count is fixed.
    BUILD_COMMAND "${CMAKE_COMMAND}" --build . -j 8
    BUILD_BYPRODUCTS "${_sleef_prefix}/lib/libsleef.a"
    LOG_CONFIGURE ON
    LOG_BUILD ON
    LOG_INSTALL ON
    LOG_OUTPUT_ON_FAILURE ON)
  add_library(sleef_reference STATIC IMPORTED)
  set_target_properties(sleef_reference PROPERTIES IMPORTED_LOCATION "${_sleef_prefix}/lib/libsleef.a")
  add_dependencies(sleef_reference sleef_reference_build)
  target_sources(bench_fp_elementary PRIVATE fp_elementary_sleef.cpp)
  target_link_libraries(bench_fp_elementary PRIVATE sleef_reference)
  target_compile_definitions(bench_fp_elementary PRIVATE CRUCIBLE_BENCH_SLEEF=1)
endif()

# The bench of record of memcpy, memmove, memset and memcmp of the base
# against glibc (bench/bench_memory.cpp).  Two shared libraries give two of
# its doors in one call shape.  bench_memory_glibc links no part of the base,
# so each call of the four names in it binds to the body that the IFUNC of
# glibc picks.  bench_memory_ours links foundation, which gives it
# foundation_memory as a whole archive, so each call of the four names in it
# binds to the hidden symbols of the base in the library.  In a build with a
# sanitizer, memcpy also takes its report of an overlap from foundation.  In
# the lean build the four symbols import nothing, so the library holds no
# other member of the base.  The test bench_memory_check runs the check of
# each door, with no row.
add_library(bench_memory_glibc SHARED memory_glibc.cpp)
target_include_directories(bench_memory_glibc PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(bench_memory_glibc PRIVATE crucible_dialect)
add_library(bench_memory_ours SHARED memory_ours.cpp)
target_link_libraries(bench_memory_ours PRIVATE foundation)
crucible_bench(bench_memory)
target_link_libraries(bench_memory PRIVATE bench_memory_glibc bench_memory_ours)
add_test(NAME bench_memory_check COMMAND bench_memory check)
# The search of a character and of a text (foundation/core/Algorithms.h) beside memchr and memmem of glibc.
crucible_bench(bench_text_search)
target_link_libraries(bench_text_search PRIVATE bench_memory_glibc)
set_tests_properties(bench_memory_check PROPERTIES
  TIMEOUT 120
  ENVIRONMENT "CRUCIBLE_BENCH_JSON=0"
  LABELS "bench")

# The sweep of exp, log and erf of fixy/fp against its oracles
# (bench/fp_sweep.cpp): each float input against the pinned CORE-MATH, and a
# sample of double inputs against the pinned MPFR.  Only the preset bench
# sets CRUCIBLE_FP_SWEEP, so the gate builds no MPFR and no sweep: bench-fuzz
# leaves it off.  The sweep is no bench: it measures no time, and `loop bench`
# does not list it.  Its tests with the label fp_sweep are tests of the build
# of the nightly preset bench, so the nightly entry runs them in the test
# preset bench: those of exp, log and erf, and on x86_64 those of fp::fma with
# no fused multiply-add (bench/fp_sweep_fma.h).  That test preset leaves out
# guard_plugin and guard_artifacts, because no build of the gate compiles the
# sweep, and no ledger counts its findings.
#
# The sweep reads the library core_math_reference above.  GMP
# and MPFR build with their configure scripts into the build directory, MPFR
# against that GMP, as static libraries with no shared library.  Each build
# writes only into its binary directory, so the sources of the tools
# directory stay as the pins gave them.
#
# A build with no install of the three pins, or with no make, gives no sweep
# and no test, and the configure prints the install command.
option(CRUCIBLE_FP_SWEEP "Build the sweep of fixy/fp against CORE-MATH and MPFR" OFF)
set(_fp_sweep_ready OFF)
if(CRUCIBLE_FP_SWEEP)
  crucible_pinned_source(gmp _gmp_directory)
  crucible_pinned_source(mpfr _mpfr_directory)
  if(NOT TARGET core_math_reference OR _gmp_directory STREQUAL "" OR _mpfr_directory STREQUAL ""
     OR NOT CRUCIBLE_MAKE_PROGRAM)
    message(STATUS "bench_fp_sweep: the sweep needs the pinned core-math, gmp and mpfr and the program make, so the "
                   "build has no sweep.  Install the pins with: python3 ${CMAKE_SOURCE_DIR}/utils/bin/setup install "
                   "core-math gmp mpfr")
  else()
    set(_fp_sweep_ready ON)
  endif()
endif()
if(_fp_sweep_ready)
  # The tests of the configure script of GMP 6.3.0 declare functions in the
  # form of C before C23, which GCC 16 refuses in its default C23, so the
  # two builds name the language C17 with the extensions of GNU.
  set(_gmp_prefix "${CMAKE_CURRENT_BINARY_DIR}/gmp_reference/prefix")
  ExternalProject_Add(gmp_reference_build
    SOURCE_DIR "${_gmp_directory}"
    BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/gmp_reference/build"
    DOWNLOAD_COMMAND ""
    UPDATE_COMMAND ""
    CONFIGURE_COMMAND "${_gmp_directory}/configure" "CC=${CMAKE_C_COMPILER}"
                      "CFLAGS=-O2 -fPIC -std=gnu17 ${_fp_reference_cfi_text}"
                      "--prefix=${_gmp_prefix}" --disable-shared --enable-static
    BUILD_COMMAND "${CRUCIBLE_MAKE_PROGRAM}" -j 8
    INSTALL_COMMAND "${CRUCIBLE_MAKE_PROGRAM}" install
    BUILD_BYPRODUCTS "${_gmp_prefix}/lib/libgmp.a"
    LOG_CONFIGURE ON
    LOG_BUILD ON
    LOG_INSTALL ON
    LOG_OUTPUT_ON_FAILURE ON)
  set(_mpfr_prefix "${CMAKE_CURRENT_BINARY_DIR}/mpfr_reference/prefix")
  ExternalProject_Add(mpfr_reference_build
    SOURCE_DIR "${_mpfr_directory}"
    BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/mpfr_reference/build"
    DOWNLOAD_COMMAND ""
    UPDATE_COMMAND ""
    CONFIGURE_COMMAND "${_mpfr_directory}/configure" "CC=${CMAKE_C_COMPILER}"
                      "CFLAGS=-O2 -fPIC -std=gnu17 ${_fp_reference_cfi_text}"
                      "--prefix=${_mpfr_prefix}" "--with-gmp=${_gmp_prefix}" --disable-shared --enable-static
    BUILD_COMMAND "${CRUCIBLE_MAKE_PROGRAM}" -j 8
    INSTALL_COMMAND "${CRUCIBLE_MAKE_PROGRAM}" install
    BUILD_BYPRODUCTS "${_mpfr_prefix}/lib/libmpfr.a"
    DEPENDS gmp_reference_build
    LOG_CONFIGURE ON
    LOG_BUILD ON
    LOG_INSTALL ON
    LOG_OUTPUT_ON_FAILURE ON)
  add_library(mpfr_reference STATIC IMPORTED)
  set_target_properties(mpfr_reference PROPERTIES IMPORTED_LOCATION "${_mpfr_prefix}/lib/libmpfr.a")
  add_dependencies(mpfr_reference mpfr_reference_build)
  add_library(gmp_reference STATIC IMPORTED)
  set_target_properties(gmp_reference PROPERTIES IMPORTED_LOCATION "${_gmp_prefix}/lib/libgmp.a")
  add_dependencies(gmp_reference gmp_reference_build)

  add_executable(bench_fp_sweep fp_sweep.cpp fp_sweep_oracles.cpp fp_sweep_fma.cpp fp_sweep_fma_baseline.cpp)
  target_link_libraries(bench_fp_sweep PRIVATE fixy core_math_reference mpfr_reference gmp_reference)
  # The oracle unit alone reads the headers of the two libraries, from their
  # pins outside the tree.  The quarantine plugin judges each file of the build
  # directory as a file of the tree, so the unit reads no header that the two
  # builds install there.  MPFR installs its mpfr.h with no change.  The gmp.h of
  # GMP comes only from its configure script.  With MPFR_USE_MINI_GMP, mpfr.h
  # takes the types of GMP from mini-gmp.h of the GMP pin.  The two headers give
  # mp_limb_t the same type, and the unit calls no function of GMP.  The static
  # library of MPFR stays built against the full GMP.
  set_source_files_properties(fp_sweep_oracles.cpp PROPERTIES
    COMPILE_DEFINITIONS MPFR_USE_MINI_GMP
    COMPILE_OPTIONS "-isystem;${_mpfr_directory}/src;-isystem;${_gmp_directory}/mini-gmp")
  target_compile_options(bench_fp_sweep PRIVATE -O3 -march=native)
  foreach(_sweep_kind float double)
    foreach(_sweep_function exp log erf)
      add_test(NAME fp_sweep_${_sweep_function}_${_sweep_kind}
               COMMAND bench_fp_sweep ${_sweep_kind} ${_sweep_function})
      set_tests_properties(fp_sweep_${_sweep_function}_${_sweep_kind} PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
    endforeach()
  endforeach()
  # The correct round of exp(double): each input of the list exp.wc of the
  # pinned CORE-MATH on standard input, through exp and its slow path, and the
  # error of the pair of its fast path against the bound of its budget.
  crucible_script_test(NAME fp_sweep_exp_hard
    COMMAND sh -c "\"$<TARGET_FILE:bench_fp_sweep>\" hard exp < \"${_core_math_directory}/src/binary64/exp/exp.wc\"")
  set_tests_properties(fp_sweep_exp_hard PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  add_test(NAME fp_sweep_exp_fast_bound COMMAND bench_fp_sweep fast-bound exp)
  set_tests_properties(fp_sweep_exp_fast_bound PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  # The correct round of log(double): each input of the list log.wc, the
  # errors of its three paths against the bounds of its budget, and 2^28
  # subnormal inputs against MPFR with the closest midpoint.
  crucible_script_test(NAME fp_sweep_log_hard
    COMMAND sh -c "\"$<TARGET_FILE:bench_fp_sweep>\" hard log < \"${_core_math_directory}/src/binary64/log/log.wc\"")
  set_tests_properties(fp_sweep_log_hard PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  add_test(NAME fp_sweep_log_fast_bound COMMAND bench_fp_sweep fast-bound log)
  set_tests_properties(fp_sweep_log_fast_bound PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  add_test(NAME fp_sweep_log_subnormal COMMAND bench_fp_sweep subnormal log)
  set_tests_properties(fp_sweep_log_subnormal PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  # One of the 952 chunks of the walk of the subnormal inputs of log(double) that
  # are close to a midpoint (bench/fp_sweep_midpoints.h).  All chunks take about 10
  # CPU hours.  This one holds two inputs of the list, and the test demands both by
  # their count, because a chunk with no input of the list passes too.
  crucible_script_test(NAME fp_sweep_log_midpoints
    COMMAND sh -c "\"$<TARGET_FILE:bench_fp_sweep>\" midpoints 109 < \"${_core_math_directory}/src/binary64/log/log.wc\"")
  set_tests_properties(fp_sweep_log_midpoints PROPERTIES TIMEOUT 3600 LABELS "fp_sweep"
    PASS_REGULAR_EXPRESSION "2 within 2\\^-48, 2 of the list, the same")
  # Each bounded recipe against the bound of its header.
  foreach(_sweep_function exp log erf)
    add_test(NAME fp_sweep_${_sweep_function}_bounded COMMAND bench_fp_sweep bounded ${_sweep_function})
    set_tests_properties(fp_sweep_${_sweep_function}_bounded PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  endforeach()
  # The search for the input of each row of erf(double) that takes the largest
  # share of the margin of its rounding test.
  add_test(NAME fp_sweep_erf_margins COMMAND bench_fp_sweep margins erf)
  set_tests_properties(fp_sweep_erf_margins PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  # The operations of exp_bounded_v1 and of the pairs of log(double) and
  # erf(double), changed one at a time: the list of witnesses of the test must
  # name each change.
  foreach(_sweep_function exp log erf)
    add_test(NAME fp_sweep_${_sweep_function}_operations COMMAND bench_fp_sweep operations ${_sweep_function})
    set_tests_properties(fp_sweep_${_sweep_function}_operations PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  endforeach()
  # The correct round of erf(double): each input of the list erf.wc through
  # erf and its slow path, the errors of its two pairs against the bounds of
  # its budget, the slow path alone on each of its rows, and the tiny path on
  # the list scaled into each binade below 2^-61.
  crucible_script_test(NAME fp_sweep_erf_hard
    COMMAND sh -c "\"$<TARGET_FILE:bench_fp_sweep>\" hard erf < \"${_core_math_directory}/src/binary64/erf/erf.wc\"")
  set_tests_properties(fp_sweep_erf_hard PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  add_test(NAME fp_sweep_erf_fast_bound COMMAND bench_fp_sweep fast-bound erf)
  set_tests_properties(fp_sweep_erf_fast_bound PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  add_test(NAME fp_sweep_erf_slow COMMAND bench_fp_sweep slow erf)
  set_tests_properties(fp_sweep_erf_slow PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  crucible_script_test(NAME fp_sweep_erf_tiny
    COMMAND sh -c "\"$<TARGET_FILE:bench_fp_sweep>\" tiny erf < \"${_core_math_directory}/src/binary64/erf/erf.wc\"")
  set_tests_properties(fp_sweep_erf_tiny PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
  # The baseline unit of the fma sweep compiles for x86-64, which has no fused
  # multiply-add, so its fp::fma is the form in doubles.  The other units
  # compile for the host, and their fp::fma is the instruction, the second
  # oracle.  An aarch64 build has no such unit, so it has no fma sweep.
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set_source_files_properties(fp_sweep_fma_baseline.cpp PROPERTIES COMPILE_OPTIONS -march=x86-64)
    foreach(_sweep_type float double)
      add_test(NAME fp_sweep_fma_${_sweep_type} COMMAND bench_fp_sweep fma ${_sweep_type})
      set_tests_properties(fp_sweep_fma_${_sweep_type} PROPERTIES TIMEOUT 3600 LABELS "fp_sweep")
    endforeach()
  endif()
endif()

# The scan of the timed windows of each bench.  test/bench_windows/check_windows.py
# reads each bench, and it refuses a timed window whose loops hold no
# instruction of the body of the row: the optimizer moved the work of the
# body out of the timed loop, and the row measures nothing (the counter).  It
# also refuses a timed window in cold code, or a loop of one that calls a
# timed body in cold code: GCC took the row for unlikely executed and
# optimized it for size (the placement).  The
# gate does not build a bench preset, so `loop nightly` runs the scan, and
# the probe of test/CMakeLists.txt is the control that the gate runs.  `loop
# bench` runs the same scan on a bench before it starts it.  The
# scan reads the code of a Release build, so each configuration that disables
# bench_record_leaf disables it too.  It runs no bench, and it reads each
# bench in some seconds.  Each bench has a test of its own, so the scans run
# at the same time, and the refusal of one bench hides no other one.
get_property(_bench_targets GLOBAL PROPERTY CRUCIBLE_BENCH_TARGETS)
foreach(_bench_target IN LISTS _bench_targets)
  string(REGEX REPLACE "^bench_" "bench_windows_" _bench_scan "${_bench_target}")
  crucible_script_test(NAME ${_bench_scan}
    COMMAND python3 ${CMAKE_SOURCE_DIR}/test/bench_windows/check_windows.py scan ${CMAKE_SOURCE_DIR}
            $<TARGET_FILE:${_bench_target}>)
  set_tests_properties(${_bench_scan} PROPERTIES
    TIMEOUT 300
    SKIP_RETURN_CODE 77
    LABELS "bench")
  if(_record_leaf_not_measured OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
    set_tests_properties(${_bench_scan} PROPERTIES DISABLED TRUE)
  endif()
endforeach()
