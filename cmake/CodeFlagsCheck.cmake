# The check that a target compiles the code of a Release build of the tree.
# ctest runs it as:
#   cmake -DBUILD_DIR=<build> -DTARGETS=<a,b,...> -P cmake/CodeFlagsCheck.cmake
#   cmake -DWORK_DIR=<scratch directory> -DSELF_TEST=ON -P cmake/CodeFlagsCheck.cmake
#
# The check reads compile_commands.json of the build directory, which holds the
# whole command of each unit.  The reply of the CMake file API does not hold
# the shared flags of cmake/SharedFlags.cmake.  The check compares the code
# words of each unit of each target of TARGETS with those of the foundation
# library, through crucible_code_flag_problems() of cmake/CodeFlags.cmake.
# Each problem stops the script with an error, so the test fails.
#
# The self-test plants the words of units and a compile database of four
# targets.  It records a failure when the comparison or the reader gives a
# wrong verdict.
cmake_minimum_required(VERSION 3.27)
include("${CMAKE_CURRENT_LIST_DIR}/CodeFlags.cmake")

set(_crucible_base_target foundation)

# The options of a compile whose next word is an operand and no flag.
set(_crucible_operand_options -isystem -idirafter -iquote -include -imacros -o -MF -MT -MQ)

# Sets OUT to the command line of each unit of the targets TARGETS in the
# compile database DATABASE, or to an empty list when the file does not exist.
# CMake writes each command on a line of its own, and the output of the command
# stands in the folder <target>.dir, so a target with a longer name does not
# count.
# Complexity: one read of the database.
function(crucible_command_lines out database targets)
  set(lines "")
  if(EXISTS "${database}")
    list(JOIN targets "|" names)
    file(STRINGS "${database}" lines REGEX "CMakeFiles/(${names})\\.dir/")
    list(FILTER lines INCLUDE REGEX "^ *\"command\":")
  endif()
  set(${out} "${lines}" PARENT_SCOPE)
endfunction()

# Sets ${PREFIX}_COUNT to the number of different flag lists of the units of
# TARGET in the command lines LINES, and ${PREFIX}_<I> to the words of list I,
# with no compiler, no source, no output and no include directory.  Sets
# ${PREFIX}_ERROR to a reason when the target has no unit.
# Complexity: linear in the lines, and in the words of the target.
function(crucible_unit_flags prefix lines target)
  set(${prefix}_COUNT 0 PARENT_SCOPE)
  set(${prefix}_ERROR "" PARENT_SCOPE)
  list(FILTER lines INCLUDE REGEX "CMakeFiles/${target}\\.dir/")
  if(NOT lines)
    set(${prefix}_ERROR "the compile database holds no unit of the target ${target}" PARENT_SCOPE)
    return()
  endif()
  # The units of a target differ in the source and the output.  Without them,
  # most commands are equal, and the check reads each different one one time.
  list(TRANSFORM lines REPLACE " -o [^ ]+ -c [^ ]+\",?$" "\"")
  list(REMOVE_DUPLICATES lines)
  set(count 0)
  foreach(line IN LISTS lines)
    string(JSON command GET "{ ${line} }" command)
    separate_arguments(command_words UNIX_COMMAND "${command}")
    list(POP_FRONT command_words)
    set(words "")
    set(is_operand FALSE)
    foreach(word IN LISTS command_words)
      if(is_operand)
        set(is_operand FALSE)
      elseif(word IN_LIST _crucible_operand_options)
        set(is_operand TRUE)
      else()
        list(APPEND words "${word}")
      endif()
    endforeach()
    set(${prefix}_${count} "${words}" PARENT_SCOPE)
    math(EXPR count "${count} + 1")
  endforeach()
  set(${prefix}_COUNT ${count} PARENT_SCOPE)
endfunction()

# Sets OUT to the problems of each target of TARGETS against the foundation
# library, with the commands of the compile database DATABASE.  Each unit of the
# foundation library must have the same code words, so that one base exists.
# Complexity: one read of the database, and linear in the units of the targets,
# times the number of targets.
function(crucible_release_code_problems out database targets)
  set(problems "")
  crucible_command_lines(commands "${database}" "${_crucible_base_target};${targets}")
  crucible_unit_flags(base "${commands}" ${_crucible_base_target})
  if(NOT base_ERROR STREQUAL "")
    set(${out} "${base_ERROR}" PARENT_SCOPE)
    return()
  endif()
  crucible_code_words(base_codes "${base_0}")
  math(EXPR last_base "${base_COUNT} - 1")
  foreach(unit RANGE ${last_base})
    crucible_code_words(codes "${base_${unit}}")
    if(NOT codes STREQUAL base_codes)
      list(APPEND problems "the units of the foundation library do not have the same code flags")
      break()
    endif()
  endforeach()
  foreach(target IN LISTS targets)
    crucible_unit_flags(release "${commands}" ${target})
    if(NOT release_ERROR STREQUAL "")
      list(APPEND problems "${release_ERROR}")
      continue()
    endif()
    math(EXPR last_release "${release_COUNT} - 1")
    foreach(unit RANGE ${last_release})
      crucible_code_flag_problems(found "the target ${target}" "${base_0}" "${release_${unit}}")
      list(APPEND problems ${found})
    endforeach()
  endforeach()
  list(REMOVE_DUPLICATES problems)
  set(${out} "${problems}" PARENT_SCOPE)
endfunction()

# Records a failure of the self-test in the list `failures` of the caller
# when the problems of the case do not agree with EXPECT_PROBLEM.
function(_crucible_expect name expect_problem problems)
  if(expect_problem AND problems STREQUAL "")
    set(failures ${failures} "${name}: the check gives no problem, and the case must give one" PARENT_SCOPE)
  elseif(NOT expect_problem AND NOT problems STREQUAL "")
    list(JOIN problems " | " text)
    set(failures ${failures} "${name}: the check gives a problem, and the case must give none (${text})" PARENT_SCOPE)
  endif()
endfunction()

# Adds two units of a planted target to the compile database, in the form of
# CMake.  The second unit takes one more flag, EXTRA, or none.  The include
# directory has the name of a flag, so a reader that takes it as a word fails.
function(_crucible_plant_units database target flags extra)
  list(JOIN flags " " text)
  foreach(unit IN ITEMS first second)
    set(own "")
    if(unit STREQUAL "second" AND NOT extra STREQUAL "")
      set(own " ${extra}")
    endif()
    file(APPEND "${database}"
      "{\n  \"directory\": \"/build\",\n  \"command\": \"/usr/bin/g++ -isystem -ffast-math -DNAME=\\\\\\\"text\\\\\\\" ${text}${own}"
      " -o lib/CMakeFiles/${target}.dir/${unit}.cpp.o -c /tree/${unit}.cpp\",\n"
      "  \"file\": \"/tree/${unit}.cpp\",\n  \"output\": \"/build/${unit}.cpp.o\"\n},\n")
  endforeach()
endfunction()

if(SELF_TEST)
  if(NOT WORK_DIR)
    message(FATAL_ERROR "CodeFlagsCheck: give -DWORK_DIR=<a scratch directory> with -DSELF_TEST=ON")
  endif()
  set(failures "")
  set(release_base
    -O3 -march=native -DNDEBUG -g -std=c++26 -freflection -fcontracts -fstack-protector-strong
    -fcf-protection=full -fharden-compares -ftrivial-auto-var-init=zero
    -fcontract-evaluation-semantic=observe -fPIC -Wall -fdiagnostics-color=always _FORTIFY_SOURCE=3)
  set(debug_base
    -g -O1 -std=c++26 -freflection -fcontracts -fstack-protector-strong -fcf-protection=full
    -ftrivial-auto-var-init=zero -fsanitize=address -fno-sanitize-recover=all -fPIC -Wall
    -D_GLIBCXX_ASSERTIONS=1 -D_GLIBCXX_SANITIZE_VECTOR=1 _FORTIFY_SOURCE=3)
  set(taint
    -O1 -march=native -O3 -march=x86-64-v3 -DNDEBUG -g -fno-sanitize=all -std=c++26 -freflection -fcontracts
    -fstack-protector-strong -fcf-protection=full -fharden-compares
    -ftrivial-auto-var-init=zero -fcontract-evaluation-semantic=observe -DCRUCIBLE_QUARANTINE_ACTIVE
    -fplugin=crucible_quarantine.so -D_FORTIFY_SOURCE=3)

  crucible_code_flag_problems(found "a taint unit" "${release_base}" "${taint}")
  _crucible_expect("a taint unit against a Release unit" FALSE "${found}")
  crucible_code_flag_problems(found "a taint unit" "${debug_base}" "${taint}")
  _crucible_expect("a taint unit against a Debug unit with sanitizers" FALSE "${found}")
  set(planted "${taint}")
  list(REMOVE_ITEM planted -fstack-protector-strong)
  crucible_code_flag_problems(found "a taint unit" "${release_base}" "${planted}")
  _crucible_expect("a taint unit with no flag of each build" TRUE "${found}")
  set(planted "${taint}")
  list(REMOVE_ITEM planted -fharden-compares)
  crucible_code_flag_problems(found "a taint unit" "${debug_base}" "${planted}")
  _crucible_expect("a taint unit with no Release flag in a Debug build" TRUE "${found}")
  crucible_code_flag_problems(found "a taint unit" "${release_base}" "${taint};-ffast-math")
  _crucible_expect("a taint unit with a flag that no Release unit has" TRUE "${found}")
  crucible_code_flag_problems(found "a taint unit" "${release_base};-fzero-call-used-regs=used" "${taint}")
  _crucible_expect("a new flag of the tree that names no class" TRUE "${found}")
  crucible_code_flag_problems(found "a taint unit" "${release_base}" "${taint};-D_FORTIFY_SOURCE=2")
  _crucible_expect("a taint unit with another value of a definition" TRUE "${found}")
  crucible_code_flag_problems(found "a taint unit"
    "${release_base};-fprofile-use=/profile;-fprofile-partial-training;CRUCIBLE_PGO_PROFILE=\"tier\"" "${taint}")
  _crucible_expect("a Release unit with a profile" FALSE "${found}")
  crucible_code_flag_problems(found "a taint unit" "${release_base};CRUCIBLE_HEAP_ON_HEARTH=1" "${taint}")
  _crucible_expect("a Release unit with the pick of the allocator" FALSE "${found}")
  crucible_code_flag_problems(found "a taint unit" "${release_base};-fanalyzer;-Wanalyzer-malloc-leak" "${taint}")
  _crucible_expect("a unit under the analyzer" FALSE "${found}")
  # The fill of a local with no initializer: the base unit of the preset
  # ubsan-strict has the pattern fill, and a Release unit keeps the zero fill
  # as its last fill word.
  set(strict_base "${debug_base}")
  list(TRANSFORM strict_base REPLACE "^-ftrivial-auto-var-init=zero$" "-ftrivial-auto-var-init=pattern")
  crucible_code_flag_problems(found "a taint unit" "${strict_base}" "${taint}")
  _crucible_expect("a taint unit against a unit with the pattern fill" FALSE "${found}")
  set(planted "${taint}")
  list(REMOVE_ITEM planted -ftrivial-auto-var-init=zero)
  crucible_code_flag_problems(found "a taint unit" "${release_base}" "${planted}")
  _crucible_expect("a taint unit with no fill flag" TRUE "${found}")
  crucible_code_flag_problems(found "a taint unit" "${strict_base}" "${taint};-ftrivial-auto-var-init=pattern")
  _crucible_expect("a taint unit with the pattern fill as its last fill word" TRUE "${found}")

  # The reader: a planted compile database with the foundation library and
  # targets with each flag, with no stack protector, and with a flag of one
  # unit that no Release unit has.  The name of one more target starts with the
  # name of the foundation library, and its units stand first.
  set(database "${WORK_DIR}/compile_commands.json")
  file(REMOVE_RECURSE "${WORK_DIR}")
  file(MAKE_DIRECTORY "${WORK_DIR}")
  list(TRANSFORM release_base REPLACE "^_FORTIFY" "-D_FORTIFY" OUTPUT_VARIABLE base_flags)
  _crucible_plant_units("${database}" foundation-Aux "-ffast-math" "")
  _crucible_plant_units("${database}" foundation "${base_flags}" "")
  _crucible_plant_units("${database}" planted_taint "${taint}" "")
  _crucible_plant_units("${database}" planted_taint_wide "${taint}" "-funsafe-math-optimizations")
  set(planted "${taint}")
  list(REMOVE_ITEM planted -fstack-protector-strong)
  _crucible_plant_units("${database}" planted_taint_short "${planted}" "")
  crucible_release_code_problems(found "${database}" planted_taint)
  _crucible_expect("the units of a target with each flag" FALSE "${found}")
  crucible_release_code_problems(found "${database}" planted_taint_short)
  _crucible_expect("the units of a target with no stack protector" TRUE "${found}")
  crucible_release_code_problems(found "${database}" planted_taint_wide)
  _crucible_expect("a target with a wrong flag on its second unit" TRUE "${found}")
  crucible_release_code_problems(found "${database}" planted_absent)
  _crucible_expect("a target with no unit" TRUE "${found}")
  crucible_release_code_problems(found "${WORK_DIR}/absent.json" planted_taint)
  _crucible_expect("a build with no compile database" TRUE "${found}")
  file(REMOVE_RECURSE "${WORK_DIR}")

  if(failures)
    list(JOIN failures "\n  " text)
    message(FATAL_ERROR "CodeFlagsCheck self-test:\n  ${text}")
  endif()
  message(STATUS "CodeFlagsCheck self-test: the comparison and the reader give the correct verdict for each case")
  return()
endif()

if(NOT BUILD_DIR OR NOT TARGETS)
  message(FATAL_ERROR "CodeFlagsCheck: give -DBUILD_DIR=<build directory> and -DTARGETS=<target,target,...>")
endif()
string(REPLACE "," ";" targets "${TARGETS}")
crucible_release_code_problems(problems "${BUILD_DIR}/compile_commands.json" "${targets}")
if(problems)
  list(JOIN problems "\n  " text)
  message(FATAL_ERROR "CodeFlagsCheck: a target does not compile the code of a Release build of the tree:\n  ${text}")
endif()
message(STATUS "CodeFlagsCheck: ${TARGETS} compile with the code flags of a Release unit of the tree")
