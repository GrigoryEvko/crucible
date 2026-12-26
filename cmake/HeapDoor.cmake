# The one place that picks the allocator behind the allocation door of the base.
#
# src/foundation/os/Heap.cpp holds two arms of the door: the allocator of the
# base, and the allocator of the C library.  The define of
# CRUCIBLE_HEAP_ON_HEARTH_DEFINE picks the first one.
#
# The library foundation has the allocator of the base in each build that puts
# neither AddressSanitizer nor ThreadSanitizer on it.  A build with one of the
# two has the arm of the C library, because the runtime of the sanitizer puts
# its own allocator there, and it sees an overflow, a use after a release and a
# race only in blocks of its own allocator.  crucible_pick_heap_door() reads
# the arm from the sanitizers of the build.  No option, no cache variable and
# no preset sets it, so nobody sets the arm apart from the sanitizer.
#
# In a build with a sanitizer, a library of test/ takes the allocator of the
# base through crucible_heap_on_hearth_target(), so the tests of that arm run
# there too.  The function gives the define to a target and marks the target.
# After the last target, crucible_check_heap_door_targets() examines the
# targets of the build.  It stops the configure step in these cases:
#   - A scope with no mark holds the define.
#   - A marked target is outside test/, and it is not the library foundation.
#   - A target outside test/ links a marked target of test/.
#   - A scope other than the library foundation names the define of the inline
#     door.
#
# The inline door: foundation/core/Storage.h puts the pop and the push of a bin
# into a unit with CRUCIBLE_HEAP_DOOR_INLINE_DEFINE.  Only the library
# foundation gives that define, to itself and to each target that links it, and
# only when it has the allocator of the base.  A target that does not link
# foundation calls the door out of line, into the arm that its program holds.
# So no program takes a block from one allocator and gives it to the other one.
#
# The link guard: each link of foundation names the sign of the arm of the
# build as a need.  Only that arm defines the symbol, so the linker takes the
# member Heap.cpp from the archive of foundation.  A link that also holds a
# body of the other arm then has each function of the door two times, and the
# linker refuses it.  A rename of the symbol fails each link too.
#
# The need also puts the member and its imports into a link that calls no
# function of the door.  A module that links a shared library of the build has
# the base of that library: the allocator, and the start hook of the wait facts
# (CMakeLists.txt).  Such a module sets the property
# CRUCIBLE_HAS_BASE_OF_ITS_LIBRARY, and its link names none of the two needs.
# When its code calls the door in spite of the property, the call takes the
# member from the archive as before, and the rule artifact-symbols shows the
# new imports.

set(CRUCIBLE_HEAP_ON_HEARTH_DEFINE CRUCIBLE_HEAP_ON_HEARTH)
set(CRUCIBLE_HEAP_ON_HEARTH_PROPERTY CRUCIBLE_HEAP_ON_HEARTH_TARGET)
set(CRUCIBLE_HEAP_DOOR_INLINE_DEFINE CRUCIBLE_HEAP_DOOR_INLINE)
set(CRUCIBLE_HEAP_DOOR_SIGN_OF_THE_BASE _ZN10foundation4core6detail22heap_door_of_the_base_Ev)
set(CRUCIBLE_HEAP_DOOR_SIGN_OF_THE_C_LIBRARY _ZN10foundation4core6detail27heap_door_of_the_c_library_Ev)

# Puts the allocation door of TARGET on the allocator of the base.  TARGET
# compiles src/foundation/os/Heap.cpp.  It is a target of test/, or the library
# foundation, for which crucible_pick_heap_door() makes the call.
function(crucible_heap_on_hearth_target target)
  set_property(TARGET ${target} PROPERTY ${CRUCIBLE_HEAP_ON_HEARTH_PROPERTY} TRUE)
  target_compile_definitions(${target} PRIVATE ${CRUCIBLE_HEAP_ON_HEARTH_DEFINE}=1)
endfunction()

# Sets OUT to TRUE when a library with the sanitizers of the list SANITIZERS,
# the argument of -fsanitize, has the allocator of the base behind the door.
function(crucible_heap_door_is_on_hearth out sanitizers)
  if(sanitizers MATCHES "address|thread")
    set(${out} FALSE PARENT_SCOPE)
  else()
    set(${out} TRUE PARENT_SCOPE)
  endif()
endfunction()

# Picks the arm of the library foundation from the SANITIZERS that the build
# puts on it, and names the sign of the arm in each link of foundation, except
# the link of a target with the property CRUCIBLE_HAS_BASE_OF_ITS_LIBRARY.  A
# TARGET_PROPERTY with no target reads the property of the target that links.
# On the allocator of the base, each unit that links foundation has the inline
# door.
function(crucible_pick_heap_door sanitizers)
  crucible_heap_door_is_on_hearth(is_on_hearth "${sanitizers}")
  if(is_on_hearth)
    crucible_heap_on_hearth_target(foundation)
    target_compile_definitions(foundation PUBLIC ${CRUCIBLE_HEAP_DOOR_INLINE_DEFINE}=1)
    set(sign ${CRUCIBLE_HEAP_DOOR_SIGN_OF_THE_BASE})
  else()
    set(sign ${CRUCIBLE_HEAP_DOOR_SIGN_OF_THE_C_LIBRARY})
  endif()
  target_link_options(foundation INTERFACE
    "$<$<NOT:$<BOOL:$<TARGET_PROPERTY:CRUCIBLE_HAS_BASE_OF_ITS_LIBRARY>>>:LINKER:--require-defined=${sign}>")
endfunction()

# Sets OUT to an error text for a scope that breaks the rule, and to an empty
# string for each other scope.  PLACE is tests for a scope in test/, foundation
# for the library foundation, and other for each other scope.  IS_MARKED says
# whether it is a target with the mark, ITEMS holds its compile options and
# definitions, LINKS the targets that it links, and MARKED each marked target
# of test/.
# Complexity: linear in the length of the lists.
function(crucible_heap_door_error out place is_marked items links marked)
  set(error "")
  string(FIND "${items}" "${CRUCIBLE_HEAP_ON_HEARTH_DEFINE}" define_at)
  string(FIND "${items}" "${CRUCIBLE_HEAP_DOOR_INLINE_DEFINE}" inline_at)
  if(NOT define_at EQUAL -1 AND NOT is_marked)
    set(error "holds the define ${CRUCIBLE_HEAP_ON_HEARTH_DEFINE} with no call of crucible_heap_on_hearth_target()")
  elseif(NOT inline_at EQUAL -1 AND NOT (is_marked AND place STREQUAL "foundation"))
    set(error "names the define ${CRUCIBLE_HEAP_DOOR_INLINE_DEFINE}, which only a link of foundation gives")
  elseif(is_marked AND place STREQUAL "other")
    set(error "calls crucible_heap_on_hearth_target() outside test/")
  elseif(NOT place STREQUAL "tests")
    foreach(library IN LISTS marked)
      if(library IN_LIST links)
        set(error "links ${library}, a library of test/ with an allocation door of its own")
      endif()
    endforeach()
  endif()
  set(${out} "${error}" PARENT_SCOPE)
endfunction()

# Sets OUT to the place of TARGET for crucible_heap_door_error().
function(crucible_heap_door_place out target)
  get_target_property(source_dir ${target} SOURCE_DIR)
  set(tests "${CMAKE_SOURCE_DIR}/test")
  cmake_path(IS_PREFIX tests "${source_dir}" NORMALIZE is_in_tests)
  if(is_in_tests)
    set(${out} tests PARENT_SCOPE)
  elseif(target STREQUAL "foundation")
    set(${out} foundation PARENT_SCOPE)
  else()
    set(${out} other PARENT_SCOPE)
  endif()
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
  crucible_heap_door_error(error other FALSE
    "${CMAKE_CXX_FLAGS};${CMAKE_CXX_FLAGS_${build_type}};${CRUCIBLE_SHARED_FLAGS}" "" "")
  if(error)
    list(APPEND errors "the global flags: ${error}")
  endif()
  get_source_file_property(definitions "${CMAKE_SOURCE_DIR}/src/foundation/os/Heap.cpp" TARGET_DIRECTORY foundation
                           COMPILE_DEFINITIONS)
  get_source_file_property(options "${CMAKE_SOURCE_DIR}/src/foundation/os/Heap.cpp" TARGET_DIRECTORY foundation
                           COMPILE_OPTIONS)
  crucible_heap_door_error(error foundation FALSE "${definitions};${options}" "" "")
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
    crucible_heap_door_error(error other FALSE "${options};${definitions}" "" "")
    if(error)
      list(APPEND errors "the directory ${directory}: ${error}")
    endif()
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    list(APPEND every_target ${targets})
    foreach(target IN LISTS targets)
      get_target_property(is_marked ${target} ${CRUCIBLE_HEAP_ON_HEARTH_PROPERTY})
      if(is_marked AND NOT target STREQUAL "foundation")
        list(APPEND marked ${target})
      endif()
    endforeach()
  endwhile()
  foreach(target IN LISTS every_target)
    crucible_heap_door_place(place ${target})
    get_target_property(is_marked ${target} ${CRUCIBLE_HEAP_ON_HEARTH_PROPERTY})
    get_target_property(options ${target} COMPILE_OPTIONS)
    get_target_property(definitions ${target} COMPILE_DEFINITIONS)
    get_target_property(shared_options ${target} INTERFACE_COMPILE_OPTIONS)
    get_target_property(shared_definitions ${target} INTERFACE_COMPILE_DEFINITIONS)
    get_target_property(links ${target} LINK_LIBRARIES)
    get_target_property(shared_links ${target} INTERFACE_LINK_LIBRARIES)
    crucible_heap_door_error(error "${place}" "${is_marked}"
      "${options};${definitions};${shared_options};${shared_definitions}" "${links};${shared_links}" "${marked}")
    if(error)
      list(APPEND errors "the target ${target}: ${error}")
    endif()
  endforeach()
  if(errors)
    list(JOIN errors "\n  " text)
    message(FATAL_ERROR
      "cmake/HeapDoor.cmake picks the allocator of the library foundation from the sanitizers of the build.  Apart "
      "from it, only a library of test/ puts its allocation door on the allocator of the base, through "
      "crucible_heap_on_hearth_target():\n  ${text}")
  endif()
endfunction()
