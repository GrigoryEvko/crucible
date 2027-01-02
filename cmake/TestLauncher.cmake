# The test launcher, and the warnings directory of the compile-time checks.
#
# `loop test-step` (utils/assay/loop/teststep.py) runs in front of each test of
# the tree, except a negative fixture.  It runs the test, writes its wall time,
# CPU time, peak memory and user instructions to
# BUILD/test-records/NAME.test.cost, holds the kind test of the measured rules
# step-memory and step-cost of utils/registry.txt, and exits with the
# status of the test (the docstring of the launcher gives the rules).  It
# gives each test a soft core limit of 1 byte.  A child that aborts then writes
# no core dump, unless CRUCIBLE_TEST_CORES=keep keeps the cores (core dumps in
# that docstring).  The driver of a negative fixture, `loop fixture`, writes the
# same record and holds the same rules itself.
#
# CMake puts CMAKE_TEST_LAUNCHER in front of a test whose command names an
# executable target.  It gives no launcher to a script test.  Each script test
# of the tree comes from crucible_script_test(), which puts the launcher in
# front of its command.  The rule registry (`guard check --rule registry`)
# refuses a test that the launcher and the fixture driver do not run.
#
# A target reads CMAKE_TEST_LAUNCHER when it is created, and a test reads the
# launcher when crucible_script_test() registers it.  This file must come
# before the first target and the first test.  It finds CRUCIBLE_PYTHON3, the
# cache entry that cmake/BuildLauncher.cmake also reads.  The paths of the
# masters are relative to this file.  A scratch project of a self-test can then
# include it.
#
# CRUCIBLE_CHECK_WARNINGS_DIR is where a compile-time check writes the
# warnings and the plain numbers that do not fail it
# (utils/assay/core/report.py).  A check gets it as --warnings-dir.

set(CRUCIBLE_CHECK_WARNINGS_DIR "${CMAKE_BINARY_DIR}/check-warnings")
# An earlier version of this file wrote CTestCustom.cmake, with a command that read the log of each ctest run.  ctest
# runs that command while the file is in the build directory.  The configure removes the file.
file(REMOVE "${CMAKE_BINARY_DIR}/CTestCustom.cmake")

# crucible_script_test(NAME <name> COMMAND <program> [<arg>...] [CONFIGURATIONS <config>...]
#                      [WORKING_DIRECTORY <dir>] [COMMAND_EXPAND_LISTS] [TRACE never] [KEEP_TMPDIR] [KEPT_HEAP]
#                      [NEAR] [UNCOUNTED])
#
# Register a script test, with the arguments of add_test(), and put the test
# launcher with the name of the test in front of its command.  With no python3,
# the test runs with no launcher.  TRACE never gives the launcher the option
# --trace never.  The launcher then does not trace the test, and the test runs
# on each call of `loop test` (utils/assay/loop/teststep.py, the read set).
# Only a test that needs a listener of seccomp of its own takes it.
# KEEP_TMPDIR gives the launcher the option --tmpdir keep, for a test whose
# property sets TMPDIR (the TMPDIR of a property below).
# KEPT_HEAP gives the launcher the option --heap kept, for a program that
# takes many large blocks from the heap of glibc, such as PyTorch
# (utils/assay/loop/teststep.py, the heap of a test).
# NEAR gives the launcher the option --far never, for a test that starts many
# short processes.  The far host of the gate stops each file call of a test
# (utils/assay/loop/far_guard.py).  On 2026-12-27, the self-tests of the gate
# and the PyTorch tests, which fork a child for each case, took 1.4 to 3.6
# times longer there.  The script tests that start compilers did not.
# UNCOUNTED gives the launcher the option --count never, for a test that runs
# benches.  The launcher then counts no instructions, and the rule step-cost
# has no judge of the test (utils/assay/loop/teststep.py, the measured rules).
#
# On x86_64, a command that names the file of a target ($<TARGET_FILE:NAME>)
# gives the launcher --x86-level with the need of each such target, so the
# launcher skips the test on a host below the need (the need of a test of
# cmake/TestLevel.cmake).  The value starts with v1, so it is never empty.
function(crucible_script_test)
  cmake_parse_arguments(PARSE_ARGV 0 _script "COMMAND_EXPAND_LISTS;KEEP_TMPDIR;KEPT_HEAP;NEAR;UNCOUNTED"
                        "NAME;WORKING_DIRECTORY;TRACE" "COMMAND;CONFIGURATIONS")
  if(NOT _script_NAME OR NOT _script_COMMAND OR _script_UNPARSED_ARGUMENTS OR _script_KEYWORDS_MISSING_VALUES)
    message(FATAL_ERROR "crucible_script_test() takes NAME <name> COMMAND <program> [<arg>...] and the other "
                        "keywords of add_test(), and it got: ${ARGV}")
  endif()
  if(DEFINED _script_TRACE AND NOT _script_TRACE STREQUAL "never")
    message(FATAL_ERROR "crucible_script_test(${_script_NAME}): TRACE takes the value never, and it got "
                        "${_script_TRACE}")
  endif()
  set(_script_options "")
  if(DEFINED _script_WORKING_DIRECTORY)
    list(APPEND _script_options WORKING_DIRECTORY "${_script_WORKING_DIRECTORY}")
  endif()
  if(_script_CONFIGURATIONS)
    list(APPEND _script_options CONFIGURATIONS ${_script_CONFIGURATIONS})
  endif()
  if(_script_COMMAND_EXPAND_LISTS)
    list(APPEND _script_options COMMAND_EXPAND_LISTS)
  endif()
  set(_script_launcher "")
  if(CRUCIBLE_TEST_STEP)
    set(_script_launcher ${CRUCIBLE_TEST_STEP} --name "${_script_NAME}")
    if(DEFINED _script_TRACE)
      list(APPEND _script_launcher --trace "${_script_TRACE}")
    endif()
    if(_script_KEEP_TMPDIR)
      list(APPEND _script_launcher --tmpdir keep)
      set_property(GLOBAL APPEND PROPERTY _CRUCIBLE_KEEP_TMPDIR_SCRIPT_TESTS "${_script_NAME}")
    endif()
    if(_script_KEPT_HEAP)
      list(APPEND _script_launcher --heap kept)
    endif()
    if(_script_NEAR)
      list(APPEND _script_launcher --far never)
    endif()
    if(_script_UNCOUNTED)
      list(APPEND _script_launcher --count never)
    endif()
    string(REGEX MATCHALL "\\$<TARGET_FILE:[A-Za-z0-9_.+-]+>" _script_files "${_script_COMMAND}")
    if(_script_files AND CRUCIBLE_TEST_LEVELS)
      list(TRANSFORM _script_files REPLACE "^\\$<TARGET_FILE:(.+)>$" "\\1")
      list(REMOVE_DUPLICATES _script_files)
      set(_script_needs "v1")
      foreach(_script_target IN LISTS _script_files)
        string(APPEND _script_needs ",$<TARGET_PROPERTY:${_script_target},${CRUCIBLE_X86_LEVEL_NEED_PROPERTY}>")
      endforeach()
      list(APPEND _script_launcher --x86-level "${_script_needs}")
      list(JOIN _script_files "|" _script_record)
      set_property(GLOBAL APPEND PROPERTY _CRUCIBLE_LEVEL_SCRIPT_TESTS
                   "${_script_NAME}|${CMAKE_CURRENT_SOURCE_DIR}|${_script_record}")
    endif()
  endif()
  add_test(NAME "${_script_NAME}" COMMAND ${_script_launcher} ${_script_COMMAND} ${_script_options})
endfunction()

# crucible_near_target(<target>)
#
# Give the launcher of each test of an executable target the option --far never, as
# NEAR of crucible_script_test() does.  The gate then does not start the test on
# its far host, where the test would fail, and then runs again here.  It is for a
# program with a need that the far host does not meet:
#   debug information   the far host gets the program with none (lean_bytes() of
#                       utils/assay/loop/farm.py)
#   a new file          an open there that can make a file outside of TMPDIR gets
#                       an error (utils/assay/loop/far_guard.py)
#   a ring of io_uring  the setup of a ring gets an error there (the same file)
#   a hidden path       the launcher there cannot read a path in the memory of a child
#                       that is not dumpable (the same file)
#   a fixture           the setup test of FIXTURES_REQUIRED ran here
function(crucible_near_target target)
  if(CMAKE_TEST_LAUNCHER)
    set_property(TARGET ${target} APPEND PROPERTY TEST_LAUNCHER --far never)
  endif()
endfunction()

# crucible_part_test(<name> <target> [<arg>...])
#
# Register the test <name>, which runs the program of an executable target with
# arguments, when more than one test runs that program.  The launcher gets the
# name of the test, so each test has a record and a read set of its own.  With
# add_test(), the tests of a program share the name of the program: each one
# replaces the record of the others, and the gate knows no cost of them.  In a
# cross build only add_test() puts the emulator in front of the program, so the
# tests share the name there.
function(crucible_part_test name target)
  if(CRUCIBLE_TEST_STEP AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
    crucible_script_test(NAME "${name}" COMMAND "$<TARGET_FILE:${target}>" ${ARGN})
  else()
    add_test(NAME "${name}" COMMAND "${target}" ${ARGN})
  endif()
endfunction()

# crucible_test_reads_emulator(<target>)
#
# Give the target the definition CRUCIBLE_TEST_UNDER_EMULATOR: 1 when ctest
# runs its test through the emulator of a cross build, such as qemu-user, and
# 0 in each other build.  The condition is the condition of the option
# --emulator-words of the launcher below.  A test reads the definition to
# accept an answer that only the emulator gives, and a comment states the
# answer and its reason.  Each other case of the test runs under the emulator.
function(crucible_test_reads_emulator target)
  cmake_policy(GET CMP0158 _emulator_policy)
  if(CMAKE_CROSSCOMPILING_EMULATOR AND (CMAKE_CROSSCOMPILING OR NOT _emulator_policy STREQUAL "NEW"))
    target_compile_definitions(${target} PRIVATE CRUCIBLE_TEST_UNDER_EMULATOR=1)
  else()
    target_compile_definitions(${target} PRIVATE CRUCIBLE_TEST_UNDER_EMULATOR=0)
  endif()
endfunction()

find_program(CRUCIBLE_PYTHON3 NAMES python3 DOC "The Python interpreter of the build launcher")
if(NOT CRUCIBLE_PYTHON3)
  message(WARNING "The test launcher `loop test-step` needs python3, and no python3 is on PATH, so no test writes a "
                  "cost record or holds its budget.")
  return()
endif()
cmake_path(SET _crucible_test_masters NORMALIZE "${CMAKE_CURRENT_LIST_DIR}/../utils/bin")
set(CRUCIBLE_TEST_STEP "${CRUCIBLE_PYTHON3}" -S "${_crucible_test_masters}/loop" test-step
    --build-dir "${CMAKE_BINARY_DIR}")
set(CMAKE_TEST_LAUNCHER ${CRUCIBLE_TEST_STEP})

# CMake puts CMAKE_CROSSCOMPILING_EMULATOR after the launcher and before the
# program of a test of an executable target.  With the policy CMP0158 NEW, it
# does so only in a cross build.  The launcher then gets the number of the
# words of the emulator.  The program of the test is the word after them, and
# each test gets a record of its own (the emulator of utils/assay/loop/teststep.py).
cmake_policy(GET CMP0158 _crucible_emulator_policy)
if(CMAKE_CROSSCOMPILING_EMULATOR AND (CMAKE_CROSSCOMPILING OR NOT _crucible_emulator_policy STREQUAL "NEW"))
  list(LENGTH CMAKE_CROSSCOMPILING_EMULATOR _crucible_emulator_words)
  list(APPEND CMAKE_TEST_LAUNCHER --emulator-words ${_crucible_emulator_words})
endif()

# The TMPDIR of a property
#   The launcher gives each test a TMPDIR of its own, unless it has the option
#   --tmpdir keep (the scratch of a test of utils/assay/loop/teststep.py).  A
#   test whose property ENVIRONMENT or ENVIRONMENT_MODIFICATION names TMPDIR
#   reads the TMPDIR of that property, so it needs the option.  The property
#   comes after the registration of the test, so the configure gives the option
#   at its end, when each test and each property exists:
#     - a test of an executable target with the name of the test gets the
#       option in the launcher of the target (TEST_LAUNCHER).  Each test of
#       that target then gets it
#     - a script test takes it with KEEP_TMPDIR of crucible_script_test()
#   The configure stops at a test that names TMPDIR and that neither route
#   reaches, and at a script test with KEEP_TMPDIR whose property names no
#   TMPDIR.  So the option and the property hold together, with no manual
#   step for a test of a target.

# The directory and each directory below it, in the order of a walk from the
# directory.  Complexity: linear in the directories.
function(_crucible_launcher_directories out directory)
  set(_found "${directory}")
  get_property(_children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
  foreach(_child IN LISTS _children)
    _crucible_launcher_directories(_below "${_child}")
    list(APPEND _found ${_below})
  endforeach()
  set(${out} ${_found} PARENT_SCOPE)
endfunction()

# Gives --tmpdir keep to each test whose property names TMPDIR (the TMPDIR of
# a property).  The configure calls it at the end of the root directory.
# Complexity: linear in the tests and in the items of their environment
# properties.
function(_crucible_keep_property_tmpdir)
  get_property(_kept_scripts GLOBAL PROPERTY _CRUCIBLE_KEEP_TMPDIR_SCRIPT_TESTS)
  _crucible_launcher_directories(_directories "${CMAKE_SOURCE_DIR}")
  foreach(_directory IN LISTS _directories)
    get_property(_tests DIRECTORY "${_directory}" PROPERTY TESTS)
    foreach(_test IN LISTS _tests)
      get_property(_environment TEST "${_test}" DIRECTORY "${_directory}" PROPERTY ENVIRONMENT)
      get_property(_modification TEST "${_test}" DIRECTORY "${_directory}" PROPERTY ENVIRONMENT_MODIFICATION)
      set(_names_tmpdir FALSE)
      if(";${_environment};${_modification}" MATCHES ";TMPDIR=")
        set(_names_tmpdir TRUE)
      endif()
      if("${_test}" IN_LIST _kept_scripts)
        if(NOT _names_tmpdir)
          message(FATAL_ERROR "The script test ${_test} takes KEEP_TMPDIR, and its property ENVIRONMENT or "
                              "ENVIRONMENT_MODIFICATION names no TMPDIR.  Remove KEEP_TMPDIR, so the test gets a "
                              "TMPDIR of its own, or set TMPDIR in its property (cmake/TestLauncher.cmake).")
        endif()
        continue()
      endif()
      if(NOT _names_tmpdir)
        continue()
      endif()
      set(_type "")
      set(_launcher "")
      if(TARGET "${_test}")
        get_target_property(_type "${_test}" TYPE)
        get_target_property(_launcher "${_test}" TEST_LAUNCHER)
      endif()
      if(NOT _type STREQUAL "EXECUTABLE" OR NOT _launcher)
        message(FATAL_ERROR "The test ${_test} sets TMPDIR in its property, and no executable target with a test "
                            "launcher has its name, so the configure cannot give its launcher --tmpdir keep.  Register "
                            "a script test with crucible_script_test(... KEEP_TMPDIR), or name the test after its "
                            "target (cmake/TestLauncher.cmake).")
      endif()
      if(NOT "--tmpdir" IN_LIST _launcher)
        set_property(TARGET "${_test}" APPEND PROPERTY TEST_LAUNCHER --tmpdir keep)
      endif()
    endforeach()
  endforeach()
endfunction()
cmake_language(DEFER CALL _crucible_keep_property_tmpdir)
