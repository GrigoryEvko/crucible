# ═══════════════════════════════════════════════════════════════
# test/fuzz/CMakeLists.txt
#
# Two flavors of stress testing:
#
#   1. property/   — property tests on the Draw of
#                    fixy/check/Property.h: determinism, collision
#                    avoidance, round-trip equality, pool intern,
#                    avalanche and differential equivalence.  A
#                    failure shrinks to a small input.
#
#   2. boundary/   — one harness for each boundary where bytes from
#                    outside become typed values, behind the
#                    LLVMFuzzerTestOneInput signature.  The ctest
#                    smoke run replays generated seeds and mutated
#                    copies.  AFL++ with its GCC plugin drives the
#                    same binary for the coverage-guided run.
#
# Both inherit the project's sanitizer flags (ASan + UBSan +
# bounds-strict in the default preset) so any invariant violation
# at runtime aborts with a sanitizer report identifying the cause.
# ═══════════════════════════════════════════════════════════════

# ── Sanitizer flags ────────────────────────────────────────────
#
# Every fuzz binary runs under ASan + UBSan + bounds-strict, so an
# invariant violation at run time aborts with a sanitizer report.  The
# flags are the flags of the default preset.  This file sets them
# itself, so a fuzz binary has them in each build type, and it does not
# depend on a variable of test/CMakeLists.txt.
set(CRUCIBLE_FUZZ_SAN_COMPILE
  -fsanitize=address
  ${CRUCIBLE_POINTER_PAIR_FLAGS}
  -fsanitize=undefined,bounds-strict
  -fno-sanitize-recover=all
  -fno-omit-frame-pointer
)
set(CRUCIBLE_FUZZ_SAN_LINK
  -fsanitize=address,undefined,bounds-strict
)

# ── Property-based fuzzers ─────────────────────────────────────

# Each property test states the count of the runs of each property in its
# source, and the plan of fixy/check/Property.h scales it with --scale=.
# The label fuzz_property names the tests that only the build of bench-fuzz
# holds, and crucible_property_test of test/CMakeLists.txt adds the shared
# main and the label property, which the evidence search reads.
function(crucible_property_fuzzer name)
  if(ARGC GREATER 1)
    message(FATAL_ERROR "crucible_property_fuzzer(${name}): one argument, the name of the test, not ${ARGC}.  The "
                        "source states the count of each property")
  endif()
  add_executable(${name} property/${name}.cpp)
  target_link_libraries(${name} PRIVATE crucible)
  target_include_directories(${name} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/property)
  target_compile_options(${name} PRIVATE ${CRUCIBLE_FUZZ_SAN_COMPILE})
  target_link_options(${name} PRIVATE ${CRUCIBLE_FUZZ_SAN_LINK})

  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES LABELS "fuzz_property")
  crucible_property_test(${name})
endfunction()

crucible_property_fuzzer(prop_hash_determinism)
crucible_property_fuzzer(prop_hash_distinct)
crucible_property_fuzzer(prop_recipe_pool_intern)
crucible_property_fuzzer(prop_reflect_avalanche)
crucible_property_fuzzer(prop_diff_reflect_vs_packed)
crucible_property_fuzzer(prop_recipe_hashed_idempotent)
crucible_property_fuzzer(prop_content_hash_determinism)
crucible_property_fuzzer(prop_content_hash_recipe_disambiguates)
crucible_property_fuzzer(prop_recipe_registry_roundtrip)
crucible_property_fuzzer(prop_memory_plan_no_overlap)
crucible_property_fuzzer(prop_intervals_pairwise_disjoint)
crucible_property_fuzzer(prop_trace_graph_csr)
crucible_property_fuzzer(prop_iteration_detector)
crucible_property_fuzzer(prop_is_power_of_two_le)
crucible_property_fuzzer(prop_fractional_lattice)
# The memory forms, whose harness is in test/foundation.  Each loop of a form
# stays a loop and turns into no call of memmove, as in that harness.
crucible_property_fuzzer(prop_memory_forms)
target_compile_options(prop_memory_forms PRIVATE -fno-tree-loop-distribute-patterns)
crucible_property_fuzzer(prop_header_roundtrip)
crucible_property_fuzzer(prop_philox_determinism)
crucible_property_fuzzer(prop_philox_simd_equivalence)
crucible_property_fuzzer(prop_storage_nbytes_simd_equivalence)
crucible_property_fuzzer(prop_compute_storage_nbytes_saturation)
crucible_property_fuzzer(prop_kernel_cache_roundtrip)
crucible_property_fuzzer(prop_callsite_table_dedup)
crucible_property_fuzzer(prop_trace_ring_spsc)
crucible_property_fuzzer(prop_saturate_math_invariants)
crucible_property_fuzzer(prop_guard_hash_invariants)
crucible_property_fuzzer(prop_integrity_xxhash)
crucible_property_fuzzer(prop_hdr_histogram_buckets)
crucible_property_fuzzer(prop_sdc_tolerance)
crucible_property_fuzzer(prop_checked_arith)
crucible_property_fuzzer(prop_ptp_degradation)

# ── Boundary fuzzers (adversarial input) ───────────────────────
#
# One harness per boundary, in boundary/harnesses/<name>.h, with run_<name>
# and seeds_<name>.  The seeds come from the real writers and include every
# minimized crash.  Two harness headers can include headers that do not
# compile together, so each harness compiles alone, once, into the object
# library fuzz_harness_<name>.  Two kinds of binary link it:
#
#   fuzz_<name>              the fuzz binary.  Its smoke test replays the
#                            seeds, then a fixed stream of mutated copies.
#                            Built with afl-g++-fast, it runs under afl-fuzz
#                            with no arguments: see `loop fuzz`.
#   prop_boundary_harnesses  the property test that runs every harness on
#                            Philox-edited seeds.
#
# The interface of each harness holds only types of the base: its run_<name>
# takes a View of bytes, and its seeds_<name> gives a list of seeds of the
# base.  boundary/fuzz_main.cpp holds the ABI regions of the input, of main and
# of the crash path.

set(CRUCIBLE_FUZZ_HARNESS_NAMES "")
set(CRUCIBLE_FUZZ_HARNESS_LIST "")

function(crucible_boundary_fuzzer name mutations)
  if(ARGC GREATER 2)
    message(FATAL_ERROR "crucible_boundary_fuzzer(${name}): two arguments, the name and the count of mutations, not ${ARGC}")
  endif()
  add_library(fuzz_harness_${name} OBJECT boundary/harness_entry.cpp)
  target_link_libraries(fuzz_harness_${name} PRIVATE crucible)
  target_include_directories(fuzz_harness_${name} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/boundary)
  target_compile_definitions(fuzz_harness_${name} PRIVATE
    "CRUCIBLE_FUZZ_HARNESS_NAME=${name}"
    "CRUCIBLE_FUZZ_HARNESS_HEADER=\"harnesses/${name}.h\"")
  target_compile_options(fuzz_harness_${name} PRIVATE ${CRUCIBLE_FUZZ_SAN_COMPILE})

  add_executable(fuzz_${name} boundary/fuzz_main.cpp)
  target_link_libraries(fuzz_${name} PRIVATE fuzz_harness_${name} crucible)
  target_compile_definitions(fuzz_${name} PRIVATE "CRUCIBLE_FUZZ_HARNESS_NAME=${name}")
  target_compile_options(fuzz_${name} PRIVATE ${CRUCIBLE_FUZZ_SAN_COMPILE})
  target_link_options(fuzz_${name} PRIVATE ${CRUCIBLE_FUZZ_SAN_LINK})

  add_test(NAME fuzz_${name} COMMAND fuzz_${name} --mutate=${mutations})
  set_tests_properties(fuzz_${name} PROPERTIES LABELS "fuzz_boundary;fuzz_smoke")

  set(CRUCIBLE_FUZZ_HARNESS_NAMES ${CRUCIBLE_FUZZ_HARNESS_NAMES} ${name} PARENT_SCOPE)
  set(CRUCIBLE_FUZZ_HARNESS_LIST "${CRUCIBLE_FUZZ_HARNESS_LIST}CRUCIBLE_FUZZ_HARNESS(${name})\n" PARENT_SCOPE)
endfunction()

crucible_boundary_fuzzer(region 2000)
crucible_boundary_fuzzer(branch 2000)
crucible_boundary_fuzzer(federation 4000)
crucible_boundary_fuzzer(cipher_store 300)
crucible_boundary_fuzzer(trace_file 500)
crucible_boundary_fuzzer(session_log 4000)
crucible_boundary_fuzzer(fec 2000)
crucible_boundary_fuzzer(fountain 2000)
crucible_boundary_fuzzer(discovery_text 4000)
crucible_boundary_fuzzer(telemetry_text 4000)
crucible_boundary_fuzzer(cntp_text 4000)
crucible_boundary_fuzzer(cpu_list 4000)
crucible_boundary_fuzzer(source_position 4000)
crucible_boundary_fuzzer(recipe 4000)
crucible_boundary_fuzzer(protocol_image 20000)
crucible_boundary_fuzzer(protocol_heap 20000)
crucible_boundary_fuzzer(counter_clock_image 20000)
# The doors of the C entries of the vessel library: the decode of a record, the
# trust ladder of an op, the door of a pointer and count pair, and the
# registration of a schema name.
crucible_boundary_fuzzer(vessel_entries 4000)
# The harnesses fec and fountain evaluate the GF(256) tables of cntp/Fec.h, so
# their units take the operation limit of the two Fec tests of
# test/CMakeLists.txt, with the same reason.  Each harness compiles the one
# source harness_entry.cpp, so the property names the two targets, and each
# other harness keeps the default limit.  A source property comes last on the
# compile line, so its limit wins over the limit of the tree.
set_source_files_properties(boundary/harness_entry.cpp PROPERTIES COMPILE_OPTIONS
  "$<$<OR:$<STREQUAL:$<TARGET_PROPERTY:NAME>,fuzz_harness_fec>,$<STREQUAL:$<TARGET_PROPERTY:NAME>,fuzz_harness_fountain>>:-fconstexpr-ops-limit=67108864>")

# The input in flight of the runner, which the death path writes to the crash
# file (boundary/runner_main.h).  The test takes the place of the harness.
add_executable(test_fuzz_runner_input boundary/test_fuzz_runner_input.cpp)
target_link_libraries(test_fuzz_runner_input PRIVATE crucible)
target_compile_options(test_fuzz_runner_input PRIVATE ${CRUCIBLE_FUZZ_SAN_COMPILE})
target_link_options(test_fuzz_runner_input PRIVATE ${CRUCIBLE_FUZZ_SAN_LINK})
add_test(NAME test_fuzz_runner_input COMMAND test_fuzz_runner_input)
set_tests_properties(test_fuzz_runner_input PROPERTIES LABELS fuzz_boundary)

# The probe of the AFL++ build: `loop fuzz --probe` compiles fuzz_main.cpp and
# the unit of the harness region with the afl-g++-fast of the pin aflplusplus
# (utils/pins.txt), from their commands in this build, and refuses a plugin of
# AFL++ outside that install.  So a change that breaks the compile of a
# campaign fails here and not in the nightly.  With no install of the pin, the
# probe prints why it does not run and exits with 77.  No AFL++ of PATH runs.
crucible_script_test(NAME fuzz_afl_probe
  COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/loop fuzz --probe ${CMAKE_BINARY_DIR} region)
set_tests_properties(fuzz_afl_probe PROPERTIES LABELS "ci_guard;fuzz_boundary" SKIP_RETURN_CODE 77)

file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/boundary_harness_list.h
  CONTENT "// Generated by test/fuzz/CMakeLists.txt.  One line per boundary harness.\n${CRUCIBLE_FUZZ_HARNESS_LIST}")

crucible_property_fuzzer(prop_boundary_harnesses)
target_include_directories(prop_boundary_harnesses PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
foreach(name IN LISTS CRUCIBLE_FUZZ_HARNESS_NAMES)
  target_link_libraries(prop_boundary_harnesses PRIVATE fuzz_harness_${name})
endforeach()
set_property(TEST prop_boundary_harnesses APPEND PROPERTY LABELS fuzz_smoke)
