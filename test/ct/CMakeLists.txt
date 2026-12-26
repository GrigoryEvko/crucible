# Constant-time proofs: the ctgrind taint tests, the dudect timing harness and
# the tests that run a form on a stack of its own.
#
# A taint test marks every secret operand as undefined to memcheck and
# runs the constant-time code under valgrind.  A conditional jump or an
# address that depends on a secret bit is then a memcheck error, and
# --error-exitcode turns it into a test failure.
#
# The tests build with release optimization, because the optimizer is
# what turns arithmetic into a branch.  They build for x86-64-v3, the
# widest ISA that valgrind decodes: valgrind 3.27 stops on AVX-512 with an
# illegal opcode.  The rule codegen-shapes covers the x86-64-v4 code
# instead.  The tests link no library from the tree that compiles code: the
# code under test is header-only, and a sanitizer flag inherited from a
# library target would stop valgrind.  They link the INTERFACE library
# crucible_warnings, which gives the warning flags of the tree and -Werror
# and no code flag.  -fno-sanitize=all removes a sanitizer flag that a preset
# puts in CMAKE_CXX_FLAGS.
#
# crucible_release_code_target() of cmake/CodeFlags.cmake gives each test
# and the timing harness the code flags of a Release unit of the tree, also
# in a Debug build directory: the hardening flags of each build, the flags
# that each build other than Debug takes, the zero fill, FORTIFY and the FP
# floor.  The library takes the same lists.  So a test runs the code that a
# Release build runs, at the ISA level that valgrind decodes.  The test
# ct_taint_flags (cmake/CodeFlagsCheck.cmake) reads the flags of each
# compile from the compile database.  It fails when a target of this directory
# and the foundation library do not have the same code flags, apart from the
# flags that change with the kind of build.
#
# The compile rule of the directory holds no flag of crucible_dialect, because
# a test takes no sanitizer flag (cmake/SharedFlags.cmake).
#
# The observe semantic keeps the checks of CRUCIBLE_PRE, as in a Release
# library, and a check references the violation handler.  Because of this,
# each binary compiles the handler sources of foundation with its own flags
# (CRUCIBLE_HANDLER_SOURCES of CMakeLists.txt).

crucible_leave_out_flags(crucible_dialect)

find_program(CRUCIBLE_VALGRIND valgrind)
find_path(CRUCIBLE_VALGRIND_INCLUDE valgrind/memcheck.h HINTS $ENV{HOME}/.local/include)
option(CRUCIBLE_REQUIRE_CT_TAINT
  "Fail the configure step when valgrind or its client-request headers are missing" OFF)

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  message(STATUS "ct_taint: the taint tests target x86-64-v3, and this host is ${CMAKE_SYSTEM_PROCESSOR}")
  return()
endif()

# The rule codegen-shapes (utils/assay/guard/engines/elf/codegen_shapes.py)
# compiles each constant-time primitive with the flags of each kind of build:
# the Debug, Release and verify flags, at their levels, for the ISA levels
# x86-64, x86-64-v3 and x86-64-v4.
# It refuses a conditional branch, a call, a division or a data-dependent load
# in the body of a primitive.  The compile of ct_dudect gives the rule the
# flags of a Release build in each build type.

# The dudect timing harness is evidence, not a test: a timing result
# depends on the host and its load.  Build it on request with
# `cmake --build <dir> --target ct_dudect` and run it on an isolated core.
# It builds with the Release optimization for this host.  It reads its
# arguments through the argument door, so it compiles src/fixy/os/Args.cpp.
# The memory symbols of the base have the lowest level, which each host runs.
add_executable(ct_dudect EXCLUDE_FROM_ALL dudect.cpp ${CMAKE_SOURCE_DIR}/src/fixy/os/Args.cpp
               ${CRUCIBLE_HANDLER_SOURCES} $<TARGET_OBJECTS:ct_call_memory_v1>)
target_include_directories(ct_dudect PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_options(ct_dudect PRIVATE
  -O3 -march=native -DNDEBUG -fno-sanitize=all
  -freflection -fcontracts -fannotations-on-definition-only -fcontract-evaluation-semantic=observe)
crucible_release_code_target(ct_dudect)
target_link_libraries(ct_dudect PRIVATE crucible_warnings)
target_link_options(ct_dudect PRIVATE -fno-sanitize=all)

# Registers the check of the code flags of TARGETS and its self-test.  The
# check reads only the compile database that the configure step writes, so it
# needs no build of the targets.
function(ct_code_flags_tests)
  list(JOIN ARGN "," targets)
  crucible_script_test(NAME ct_taint_flags
    COMMAND ${CMAKE_COMMAND} -DBUILD_DIR=${CMAKE_BINARY_DIR} -DTARGETS=${targets}
            -P ${CMAKE_SOURCE_DIR}/cmake/CodeFlagsCheck.cmake)
  crucible_script_test(NAME ct_taint_flags_self_test
    COMMAND ${CMAKE_COMMAND} -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/code_flags_self_test -DSELF_TEST=ON
            -P ${CMAKE_SOURCE_DIR}/cmake/CodeFlagsCheck.cmake)
  set_tests_properties(ct_taint_flags ct_taint_flags_self_test PROPERTIES LABELS "ci_guard;ct")
endfunction()

# The isolated-call tests (isolated_call.h).  Each one runs a form on a stack
# of its own, with no valgrind, so it also reads the code of x86-64-v4.
#   test_ct_residue_fixy   the bytes of a key that a door leaves on the dead
#                          stack and in the call-used registers
#   test_ct_trace_fixy     the instructions of each constant-time form, for
#                          many secrets
# Each test compiles for each x86-64 level at -O3, as a Release library does.
# The residue test also compiles at -O2, where GCC keeps more calls out of
# line, and a value that one body holds in a register can be in the frame of
# another.  The memory symbols of the base have the level of the test too: a
# copy of a key runs through their registers.  The other sources that a test
# needs hold no form, so one object library at x86-64 serves each level.  A
# host below the level of a test skips it (cmake/TestLevel.cmake).
set(CRUCIBLE_CT_CALL_FLAGS
  -DNDEBUG -g -fno-sanitize=all
  -freflection -fcontracts -fannotations-on-definition-only -fcontract-evaluation-semantic=observe)

# Gives a target of the isolated-call tests the code of a Release unit at the
# level MARCH, with the optimization OPT.
function(ct_call_target name march opt)
  target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/include)
  target_compile_options(${name} PRIVATE -${opt} -march=${march} ${CRUCIBLE_CT_CALL_FLAGS})
  crucible_release_code_target(${name})
  target_link_libraries(${name} PRIVATE crucible_warnings)
endfunction()

add_library(ct_call_support OBJECT ${CMAKE_SOURCE_DIR}/src/fixy/check/Check.cpp ${CRUCIBLE_HANDLER_SOURCES})
ct_call_target(ct_call_support x86-64 O3)

set(CRUCIBLE_CT_CALL_TESTS "")
foreach(_march IN ITEMS x86-64 x86-64-v2 x86-64-v3 x86-64-v4)
  string(REPLACE "x86-64" "" _level "${_march}")
  string(REPLACE "-" "" _level "${_level}")
  if(_level STREQUAL "")
    set(_level v1)
  endif()
  # The flags of the library foundation_memory (CMakeLists.txt of the root).
  add_library(ct_call_memory_${_level} OBJECT ${CMAKE_SOURCE_DIR}/src/foundation/os/Memory.cpp)
  ct_call_target(ct_call_memory_${_level} ${_march} O3)
  target_compile_options(ct_call_memory_${_level} PRIVATE -ffreestanding -fno-tree-loop-distribute-patterns
                                                          -falign-functions=64)
  foreach(_test IN ITEMS "test_ct_residue_fixy;O2" "test_ct_residue_fixy;O3" "test_ct_trace_fixy;O3")
    list(GET _test 0 _source)
    list(GET _test 1 _opt)
    set(_name ${_source}_${_level}_${_opt})
    add_executable(${_name} ${_source}.cpp $<TARGET_OBJECTS:ct_call_memory_${_level}>
                            $<TARGET_OBJECTS:ct_call_support>)
    ct_call_target(${_name} ${_march} ${_opt})
    target_link_options(${_name} PRIVATE -fno-sanitize=all)
    add_test(NAME ${_name} COMMAND ${_name})
    set_tests_properties(${_name} PROPERTIES LABELS "ct")
    list(APPEND CRUCIBLE_CT_CALL_TESTS ${_name})
  endforeach()
endforeach()

# The clear of a heap block that holds a secret, with the code of the preset
# release-v3.  The linker gives each call of free to the test, which reads the
# block before the allocator gets it.
add_executable(test_ct_release_fixy test_ct_release_fixy.cpp ${CMAKE_SOURCE_DIR}/src/foundation/os/Heap.cpp
                                    $<TARGET_OBJECTS:ct_call_memory_v3> $<TARGET_OBJECTS:ct_call_support>)
ct_call_target(test_ct_release_fixy x86-64-v3 O3)
target_link_options(test_ct_release_fixy PRIVATE -fno-sanitize=all -Wl,--wrap=free)
add_test(NAME test_ct_release_fixy COMMAND test_ct_release_fixy)
set_tests_properties(test_ct_release_fixy PROPERTIES LABELS "ct")
list(APPEND CRUCIBLE_CT_CALL_TESTS test_ct_release_fixy)

if(NOT CRUCIBLE_VALGRIND OR NOT CRUCIBLE_VALGRIND_INCLUDE)
  if(CRUCIBLE_REQUIRE_CT_TAINT)
    message(FATAL_ERROR
      "ct_taint: valgrind (${CRUCIBLE_VALGRIND}) or valgrind/memcheck.h (${CRUCIBLE_VALGRIND_INCLUDE}) "
      "is missing. Install valgrind and valgrind-devel, or set CRUCIBLE_REQUIRE_CT_TAINT=OFF.")
  endif()
  message(STATUS
    "ct_taint: valgrind or valgrind/memcheck.h is missing, so the constant-time taint tests are "
    "registered as disabled")
  crucible_script_test(NAME ct_taint_unavailable COMMAND ${CMAKE_COMMAND} -E false)
  set_tests_properties(ct_taint_unavailable PROPERTIES DISABLED TRUE LABELS "ct_taint")
  ct_code_flags_tests(ct_dudect ${CRUCIBLE_CT_CALL_TESTS})
  return()
endif()

set(CRUCIBLE_CT_TAINT_FLAGS
  -march=x86-64-v3 -DNDEBUG -g -fno-sanitize=all
  -freflection -fcontracts -fannotations-on-definition-only -fcontract-evaluation-semantic=observe)

# One taint test per source and optimization level.  The same binary also
# runs the two leaking controls, which pass only when memcheck reports the
# leak, so a blind harness fails.  The Tally of the Check family counts the
# functional checks, so each binary also compiles the cold reports of the
# family (src/fixy/check/Check.cpp) with its own flags.
#
# When DEBUGINFOD_URLS names a server, valgrind asks that server for the
# debug information of each loaded object that has none on the host.  A
# lookup goes over the network and can take seconds.  So each taint test
# runs with no DEBUGINFOD_URLS: the property below removes the variable, and
# the clean environment of the test launcher holds no such variable.  The
# harness reads its arguments through the argument door, so each binary
# compiles src/fixy/os/Args.cpp with its own flags.  It takes the memory symbols
# of the base at its level, as the isolated-call tests do.
function(ct_taint_test source opt)
  set(name ${source}_${opt})
  add_executable(${name} ${source}.cpp ${CMAKE_SOURCE_DIR}/src/fixy/check/Check.cpp
                 ${CMAKE_SOURCE_DIR}/src/fixy/os/Args.cpp ${CRUCIBLE_HANDLER_SOURCES}
                 $<TARGET_OBJECTS:ct_call_memory_v3>)
  # valgrind.h comes from outside the tree, and its client-request macros
  # hold casts of C, so its directory is a system directory: the warnings of
  # crucible_warnings stop at that header, as at each header of the toolchain.
  target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/include)
  target_include_directories(${name} SYSTEM PRIVATE ${CRUCIBLE_VALGRIND_INCLUDE})
  target_compile_options(${name} PRIVATE -${opt} ${CRUCIBLE_CT_TAINT_FLAGS})
  crucible_release_code_target(${name})
  target_link_libraries(${name} PRIVATE crucible_warnings)
  target_link_options(${name} PRIVATE -fno-sanitize=all)
  set(_valgrind ${CRUCIBLE_VALGRIND} --tool=memcheck -q)
  crucible_script_test(NAME ${name}
    COMMAND ${_valgrind} --error-exitcode=99 $<TARGET_FILE:${name}>)
  crucible_script_test(NAME ${name}_control_branch
    COMMAND ${_valgrind} $<TARGET_FILE:${name}> --control-branch)
  crucible_script_test(NAME ${name}_control_index
    COMMAND ${_valgrind} $<TARGET_FILE:${name}> --control-index)
  set_tests_properties(${name} ${name}_control_branch ${name}_control_index
    PROPERTIES LABELS "ct_taint" ENVIRONMENT_MODIFICATION "DEBUGINFOD_URLS=unset:")
endfunction()

ct_taint_test(test_ct_taint_fixy O2)
ct_taint_test(test_ct_taint_fixy O3)
ct_code_flags_tests(ct_dudect test_ct_taint_fixy_O2 test_ct_taint_fixy_O3 ${CRUCIBLE_CT_CALL_TESTS})
