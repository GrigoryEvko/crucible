# The test of the two rules in cmake/HeapDoor.cmake.  ctest runs it as:
#   cmake -P cmake/HeapDoorSelfTest.cmake
#
# The rule of the arm must give the allocator of the base to a build with
# neither AddressSanitizer nor ThreadSanitizer, and to no other build.
#
# The rule of the targets must accept the library foundation, a marked target
# of test/ and each scope with no item of the rule.  It must reject the define
# in a scope with no mark, a marked target outside test/, a link of a marked
# target of test/ outside test/, and the define of the inline door in each scope
# other than the library foundation on the allocator of the base.
cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/HeapDoor.cmake")

set(failures "")

# Records a failure when the rule of the arm does not give the arm that
# EXPECT_BASE names for a build with the sanitizers.
function(expect_arm name expect_base sanitizers)
  crucible_heap_door_is_on_hearth(is_on_hearth "${sanitizers}")
  if(expect_base AND NOT is_on_hearth)
    set(failures ${failures} "${name}: the door must take the allocator of the base" PARENT_SCOPE)
  elseif(NOT expect_base AND is_on_hearth)
    set(failures ${failures} "${name}: the door must take the allocator of the sanitizer" PARENT_SCOPE)
  endif()
endfunction()

expect_arm("a build with no sanitizer" TRUE "")
expect_arm("the strict UBSan build" TRUE "undefined,float-cast-overflow,float-divide-by-zero,bounds-strict")
expect_arm("a build with AddressSanitizer" FALSE "address")
expect_arm("a build with ThreadSanitizer" FALSE "thread")
expect_arm("a build with UBSan and AddressSanitizer" FALSE "undefined,address")

# Makes the rule of the targets read one scope, and records a failure when its
# verdict is not the one that EXPECT_ERROR names.
function(expect name expect_error place is_marked items links)
  crucible_heap_door_error(error "${place}" "${is_marked}" "${items}" "${links}" "marked_library")
  if(expect_error AND NOT error)
    set(failures ${failures} "${name}: the rule accepts a scope that it must reject" PARENT_SCOPE)
  elseif(NOT expect_error AND error)
    set(failures ${failures} "${name}: the rule rejects a scope that it must accept (${error})" PARENT_SCOPE)
  endif()
endfunction()

expect("the library foundation on the allocator of the base" FALSE foundation TRUE "-O3;CRUCIBLE_HEAP_ON_HEARTH=1"
  "crucible_dialect")
expect("the library foundation on the allocator of the sanitizer" FALSE foundation "is_marked-NOTFOUND" "-O3" "")
expect("a marked target of test/" FALSE tests TRUE "-O3;CRUCIBLE_HEAP_ON_HEARTH=1" "foundation_memory")
expect("a test that links the marked target" FALSE tests FALSE "-O3" "marked_library;fixy")
expect("a product target" FALSE other FALSE "-O3;NDEBUG" "foundation;fixy")
expect("a target with no property" FALSE other "is_marked-NOTFOUND" "options-NOTFOUND" "links-NOTFOUND")
expect("the library foundation with the define and no mark" TRUE foundation FALSE "CRUCIBLE_HEAP_ON_HEARTH=1" "")
expect("the library foundation that links the marked target" TRUE foundation TRUE "CRUCIBLE_HEAP_ON_HEARTH=1"
  "marked_library")
expect("a product target with the define" TRUE other FALSE "CRUCIBLE_HEAP_ON_HEARTH=1" "foundation")
expect("a test target with the define and no mark" TRUE tests FALSE "CRUCIBLE_HEAP_ON_HEARTH=1" "")
expect("the define as an option" TRUE other FALSE "-O3;-DCRUCIBLE_HEAP_ON_HEARTH=1" "")
expect("the define inside a generator expression" TRUE other FALSE
  "$<$<CONFIG:Release>:CRUCIBLE_HEAP_ON_HEARTH>" "")
expect("a marked product target" TRUE other TRUE "CRUCIBLE_HEAP_ON_HEARTH=1" "")
expect("a bench that links the marked target" TRUE other FALSE "-O3" "fixy;marked_library")
expect("the library foundation that gives the inline door" FALSE foundation TRUE
  "CRUCIBLE_HEAP_ON_HEARTH=1;CRUCIBLE_HEAP_DOOR_INLINE=1" "")
expect("the library foundation that gives the inline door with no allocator of the base" TRUE foundation FALSE
  "CRUCIBLE_HEAP_DOOR_INLINE=1" "")
expect("a product target with the inline door" TRUE other FALSE "CRUCIBLE_HEAP_DOOR_INLINE=1" "foundation")
expect("a marked target of test/ with the inline door" TRUE tests TRUE
  "CRUCIBLE_HEAP_ON_HEARTH=1;CRUCIBLE_HEAP_DOOR_INLINE=1" "")
expect("a test target that removes the inline door" TRUE tests FALSE "-UCRUCIBLE_HEAP_DOOR_INLINE" "foundation")

if(failures)
  list(JOIN failures "\n  " text)
  message(FATAL_ERROR "HeapDoorSelfTest:\n  ${text}")
endif()
message(STATUS "HeapDoorSelfTest: each rule gives the correct verdict for each case")
