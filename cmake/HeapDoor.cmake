# The one way to put the allocation door of the base on its own allocator.
#
# src/foundation/os/Heap.cpp holds two arms of the door: the allocator of the
# C library, and the allocator of the base.  The define of
# CRUCIBLE_HEAP_ON_HEARTH_DEFINE picks the second one.  Only a target of
# test/ can take that arm, so the library foundation and each product and
# bench that links it keep the arm of the C library.
#
# crucible_heap_on_hearth_target() gives the define to a target and marks the
# target.  After the last target, crucible_check_heap_door_targets() examines
# the targets of the build.  It stops the configure step in these cases:
#   - A scope with no mark holds the define.
#   - A marked target is outside test/.
#   - A target outside test/ links a marked target.
#
# The link guard: each link of foundation names CRUCIBLE_HEAP_DOOR_SIGN as a
# need.  Only the arm of the C library defines that symbol, so the linker
# takes the member Heap.cpp from the archive of foundation.  A link that also
# holds a marked target then has each function of the door two times, and the
# linker refuses it.  A rename of the symbol fails each link too.

set(CRUCIBLE_HEAP_ON_HEARTH_DEFINE CRUCIBLE_HEAP_ON_HEARTH)
set(CRUCIBLE_HEAP_ON_HEARTH_PROPERTY CRUCIBLE_HEAP_ON_HEARTH_TARGET)
set(CRUCIBLE_HEAP_DOOR_SIGN _ZN10foundation4core6detail27heap_door_of_the_c_library_Ev)

# Puts the allocation door of TARGET on the allocator of the base.  TARGET
# compiles src/foundation/os/Heap.cpp, and it is a target of test/.
function(crucible_heap_on_hearth_target target)
  set_property(TARGET ${target} PROPERTY ${CRUCIBLE_HEAP_ON_HEARTH_PROPERTY} TRUE)
  target_compile_definitions(${target} PRIVATE ${CRUCIBLE_HEAP_ON_HEARTH_DEFINE}=1)
endfunction()

# Sets OUT to an error text for a scope that breaks the rule, and to an empty
# string for each other scope.  IS_IN_TESTS says whether the scope is in test/,
# IS_MARKED whether it is a target with the mark, ITEMS holds its compile
# options and definitions, LINKS the targets that it links, and MARKED each
# marked target of the build.
# Complexity: linear in the length of the lists.
function(crucible_heap_door_error out is_in_tests is_marked items links marked)
  set(error "")
  string(FIND "${items}" "${CRUCIBLE_HEAP_ON_HEARTH_DEFINE}" define_at)
  if(NOT define_at EQUAL -1 AND NOT is_marked)
    set(error "holds the define ${CRUCIBLE_HEAP_ON_HEARTH_DEFINE} with no call of crucible_heap_on_hearth_target()")
  elseif(is_marked AND NOT is_in_tests)
    set(error "calls crucible_heap_on_hearth_target() outside test/")
  elseif(NOT is_in_tests)
    foreach(library IN LISTS marked)
      if(library IN_LIST links)
        set(error "links ${library}, whose allocation door is on the allocator of the base")
      endif()
    endforeach()
  endif()
  set(${out} "${error}" PARENT_SCOPE)
endfunction()

# Examines the global flags, each directory and each target of the build, and
# the source properties of src/foundation/os/Heap.cpp in the library
# foundation.  It stops the configure step for each scope that breaks the rule
# of crucible_heap_door_error().  Call it after the last target of the build.
# Complexity: linear in the directories and the targets.
function(crucible_check_heap_door_targets)
  set(marked "")
  set(every_target "")
  set(errors "")
  string(TOUPPER "${CMAKE_BUILD_TYPE}" build_type)
  crucible_heap_door_error(error FALSE FALSE "${CMAKE_CXX_FLAGS};${CMAKE_CXX_FLAGS_${build_type}}" "" "")
  if(error)
    list(APPEND errors "the global flags: ${error}")
  endif()
  get_source_file_property(definitions "${CMAKE_SOURCE_DIR}/src/foundation/os/Heap.cpp" TARGET_DIRECTORY foundation
                           COMPILE_DEFINITIONS)
  get_source_file_property(options "${CMAKE_SOURCE_DIR}/src/foundation/os/Heap.cpp" TARGET_DIRECTORY foundation
                           COMPILE_OPTIONS)
  crucible_heap_door_error(error FALSE FALSE "${definitions};${options}" "" "")
  if(error)
    list(APPEND errors "the source src/foundation/os/Heap.cpp of foundation: ${error}")
  endif()
  set(directories "${CMAKE_SOURCE_DIR}")
  while(directories)
    list(POP_FRONT directories directory)
    get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    list(APPEND directories ${children})
    get_property(options DIRECTORY "${directory}" PROPERTY COMPILE_OPTIONS)
    get_property(definitions DIRECTORY "${directory}" PROPERTY COMPILE_DEFINITIONS)
    crucible_heap_door_error(error FALSE FALSE "${options};${definitions}" "" "")
    if(error)
      list(APPEND errors "the directory ${directory}: ${error}")
    endif()
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    list(APPEND every_target ${targets})
    foreach(target IN LISTS targets)
      get_target_property(is_marked ${target} ${CRUCIBLE_HEAP_ON_HEARTH_PROPERTY})
      if(is_marked)
        list(APPEND marked ${target})
      endif()
    endforeach()
  endwhile()
  foreach(target IN LISTS every_target)
    get_target_property(source_dir ${target} SOURCE_DIR)
    set(tests "${CMAKE_SOURCE_DIR}/test")
    cmake_path(IS_PREFIX tests "${source_dir}" NORMALIZE is_in_tests)
    get_target_property(is_marked ${target} ${CRUCIBLE_HEAP_ON_HEARTH_PROPERTY})
    get_target_property(options ${target} COMPILE_OPTIONS)
    get_target_property(definitions ${target} COMPILE_DEFINITIONS)
    get_target_property(shared_options ${target} INTERFACE_COMPILE_OPTIONS)
    get_target_property(shared_definitions ${target} INTERFACE_COMPILE_DEFINITIONS)
    get_target_property(links ${target} LINK_LIBRARIES)
    get_target_property(shared_links ${target} INTERFACE_LINK_LIBRARIES)
    crucible_heap_door_error(error "${is_in_tests}" "${is_marked}"
      "${options};${definitions};${shared_options};${shared_definitions}" "${links};${shared_links}" "${marked}")
    if(error)
      list(APPEND errors "the target ${target}: ${error}")
    endif()
  endforeach()
  if(errors)
    list(JOIN errors "\n  " text)
    message(FATAL_ERROR
      "Only a target of test/ can put the allocation door on the allocator of the base, through "
      "crucible_heap_on_hearth_target() of cmake/HeapDoor.cmake:\n  ${text}")
  endif()
endfunction()
