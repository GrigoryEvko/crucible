# The test of the rule of the targets in cmake/HeapDoor.cmake.  ctest runs it as:
#   cmake -P cmake/HeapDoorSelfTest.cmake
#
# The rule must accept a marked target of test/ and each scope with no item of
# the rule.  It must reject the define in a scope with no mark, a marked target
# outside test/, and a link of a marked target outside test/.
cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/HeapDoor.cmake")

set(failures "")

# Makes the rule read one scope, and records a failure when its verdict is not
# the one that EXPECT_ERROR names.
function(expect name expect_error is_in_tests is_marked items links)
  crucible_heap_door_error(error "${is_in_tests}" "${is_marked}" "${items}" "${links}" "marked_library")
  if(expect_error AND NOT error)
    set(failures ${failures} "${name}: the rule accepts a scope that it must reject" PARENT_SCOPE)
  elseif(NOT expect_error AND error)
    set(failures ${failures} "${name}: the rule rejects a scope that it must accept (${error})" PARENT_SCOPE)
  endif()
endfunction()

expect("a marked target of test/" FALSE TRUE TRUE "-O3;CRUCIBLE_HEAP_ON_HEARTH=1" "foundation_memory")
expect("a test that links the marked target" FALSE TRUE FALSE "-O3" "marked_library;fixy")
expect("a product target" FALSE FALSE FALSE "-O3;NDEBUG" "foundation;fixy")
expect("a target with no property" FALSE FALSE "is_marked-NOTFOUND" "options-NOTFOUND" "links-NOTFOUND")
expect("a product target with the define" TRUE FALSE FALSE "CRUCIBLE_HEAP_ON_HEARTH=1" "foundation")
expect("a test target with the define and no mark" TRUE TRUE FALSE "CRUCIBLE_HEAP_ON_HEARTH=1" "")
expect("the define as an option" TRUE FALSE FALSE "-O3;-DCRUCIBLE_HEAP_ON_HEARTH=1" "")
expect("the define inside a generator expression" TRUE FALSE FALSE
  "$<$<CONFIG:Release>:CRUCIBLE_HEAP_ON_HEARTH>" "")
expect("a marked product target" TRUE FALSE TRUE "CRUCIBLE_HEAP_ON_HEARTH=1" "")
expect("a bench that links the marked target" TRUE FALSE FALSE "-O3" "fixy;marked_library")

if(failures)
  list(JOIN failures "\n  " text)
  message(FATAL_ERROR "HeapDoorSelfTest:\n  ${text}")
endif()
message(STATUS "HeapDoorSelfTest: the rule gives the correct verdict for each case")
