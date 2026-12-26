# cmake/CompileFirst.cmake — Ninja starts the long compiles of the tree first, and the longest of them before the others.
#
# Of the ready edges of a build, Ninja 1.12 and later start first the edge
# with the longest chain of edges to a target of the build, and on a tie the
# edge that comes first in build.ninja.  Ninja does not read the time of a
# job.  The object of a test has a chain of two edges, the compile and the
# link.  The object of a library has a chain of up to eleven, because a
# library stands behind the libraries that it links, and a tool behind them.
# So Ninja starts the libraries first and the tests in the order of
# build.ninja.  A long compile then starts late, and it makes the tail of the
# build.
#
# cmake/compile-first.txt lists the targets with a long compile, each one with
# a level from 1 to CRUCIBLE_COMPILE_FIRST_LEVELS.  This file makes a chain of
# stamp commands: one for each level from the highest to the level 1, and then
# CRUCIBLE_COMPILE_FIRST_END more.  The stamp of a level has as its inputs the
# objects of the targets of that level and the stamp of the next higher level.
# It reads the objects and not the programs, because a program waits for each
# library, and the objects of the libraries would then get the longer chain.
# An object of the level N has a chain of N + 1 + CRUCIBLE_COMPILE_FIRST_END
# edges.  So Ninja starts the objects of a higher level before the objects of
# a lower level, and each listed object before the objects of the libraries.
#
# A stamp command runs again after a compile of an object of its level or of a
# higher level.  The chain then costs a few milliseconds for each stamp.
#
# A listed name that is not a target of this build, a target outside `all`
# and a target with no compile are ignored, because a preset can leave out a
# target, and a stamp must not add a target to `all`.

set(CRUCIBLE_COMPILE_FIRST_LIST "${CMAKE_CURRENT_LIST_DIR}/compile-first.txt")
set(CRUCIBLE_COMPILE_FIRST_LEVELS 4)
set(CRUCIBLE_COMPILE_FIRST_END 10)
set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CRUCIBLE_COMPILE_FIRST_LIST}")

# Complexity: linear in the directories, the targets and the rows of the list.
function(crucible_compile_first)
  set(candidates "")
  set(directories "${CMAKE_SOURCE_DIR}")
  while(directories)
    list(POP_FRONT directories directory)
    get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    list(APPEND directories ${children})
    get_property(directory_excluded DIRECTORY "${directory}" PROPERTY EXCLUDE_FROM_ALL)
    if(directory_excluded)
      continue()
    endif()
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS targets)
      get_target_property(type ${target} TYPE)
      if(NOT type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
        continue()
      endif()
      get_target_property(excluded ${target} EXCLUDE_FROM_ALL)
      if(excluded)
        continue()
      endif()
      list(APPEND candidates "${target}")
    endforeach()
  endwhile()

  # The place of a stamp in the chain counts down to 1.  The stamps after the
  # level 1 have no objects.
  math(EXPR first_place "${CRUCIBLE_COMPILE_FIRST_LEVELS} + ${CRUCIBLE_COMPILE_FIRST_END}")
  foreach(place RANGE 1 ${first_place})
    set(objects_${place} "")
  endforeach()
  file(STRINGS "${CRUCIBLE_COMPILE_FIRST_LIST}" rows ENCODING UTF-8)
  foreach(row IN LISTS rows)
    if(row STREQUAL "" OR row MATCHES "^#")
      continue()
    endif()
    if(NOT row MATCHES "^([1-${CRUCIBLE_COMPILE_FIRST_LEVELS}]) ([A-Za-z0-9_.+-]+)$")
      message(FATAL_ERROR
        "${CRUCIBLE_COMPILE_FIRST_LIST} has the row \"${row}\". Write a level from 1 to "
        "${CRUCIBLE_COMPILE_FIRST_LEVELS}, one space and the name of a target.")
    endif()
    set(target "${CMAKE_MATCH_2}")
    math(EXPR place "${CMAKE_MATCH_1} + ${CRUCIBLE_COMPILE_FIRST_END}")
    if(target IN_LIST candidates)
      list(APPEND objects_${place} "$<TARGET_OBJECTS:${target}>")
    endif()
  endforeach()

  # The chain starts at the highest level that has a target of this build.
  set(before "")
  foreach(place RANGE ${first_place} 1 -1)
    if(NOT objects_${place} AND NOT before)
      continue()
    endif()
    set(stamp "${CMAKE_BINARY_DIR}/compile-first-${place}.stamp")
    add_custom_command(OUTPUT "${stamp}"
      COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
      DEPENDS ${objects_${place}} ${before}
      COMMENT "Stamp the place ${place} of the chain of the objects that Ninja compiles first"
      VERBATIM)
    set(before "${stamp}")
  endforeach()
  if(before)
    add_custom_target(compile_first ALL DEPENDS "${before}")
  endif()
endfunction()

cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL crucible_compile_first)
