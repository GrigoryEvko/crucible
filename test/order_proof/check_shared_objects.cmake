# The check of the process-wide objects that a program and a library of kernels
# share.
#
# Usage: cmake -DNM=<nm> -DPROGRAM=<program> -DLIBRARY=<library> -P check_shared_objects.cmake
#
# PROGRAM exports each object that CRUCIBLE_PROCESS_WIDE of
# foundation/Platform.h marks, so LIBRARY binds to the object of the program.
# The program has the flags of the build, with its sanitizer, and the library
# holds the code of a Release build.  An object whose layout depends on the
# build would then have two layouts at one address.  So each object that the
# two name has one size.  A build with a sanitizer adds state to an object only
# behind has_test_oracles of foundation/Platform.h, which makes it larger.
# The check reads sizes only.  An object that the two builds would read through
# two protocols, such as a word of 128 bits with a lock in one of them, needs a
# library that is kept apart too.
#
# When an object differs, keep the library apart: give it a link option that
# binds its symbols to its own objects.  Do not change the export of
# CMakeLists.txt.

foreach(_input NM PROGRAM LIBRARY)
  if(NOT DEFINED ${_input} OR "${${_input}}" STREQUAL "")
    message(FATAL_ERROR "check_shared_objects.cmake needs -D${_input}=<value>")
  endif()
endforeach()

# Writes the marked symbols that the dynamic table of the file defines into the
# variable names, and the size of each one into the variable PREFIX_SYMBOL.  A
# failure of nm stops the check.
macro(read_objects file prefix names)
  execute_process(COMMAND "${NM}" --dynamic --defined-only --print-size --format=posix "${file}"
                  RESULT_VARIABLE _status OUTPUT_VARIABLE _table ERROR_VARIABLE _error)
  if(NOT _status EQUAL 0)
    message(FATAL_ERROR "${NM} cannot read the dynamic symbols of ${file}: ${_error}")
  endif()
  string(REGEX MATCHALL "[^\n]*B12process_wide[^\n]*" _lines "${_table}")
  set(${names} "")
  foreach(_line IN LISTS _lines)
    # A line of the posix form: the name, the kind, the value and the size.
    if(NOT _line MATCHES "^([^ ]+) [A-Za-z] [0-9a-f]+ ([0-9a-f]+)$")
      message(FATAL_ERROR "The check cannot read the line of nm: ${_line}")
    endif()
    list(APPEND ${names} "${CMAKE_MATCH_1}")
    set(${prefix}_${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
  endforeach()
endmacro()

read_objects("${PROGRAM}" _program _program_names)
read_objects("${LIBRARY}" _library _library_names)

set(_shared 0)
foreach(_name IN LISTS _library_names)
  if(NOT DEFINED _program_${_name})
    continue()
  endif()
  math(EXPR _shared "${_shared} + 1")
  math(EXPR _program_bytes "0x${_program_${_name}}")
  math(EXPR _library_bytes "0x${_library_${_name}}")
  if(NOT _program_bytes EQUAL _library_bytes)
    message(FATAL_ERROR "The process-wide object ${_name} has ${_program_bytes} bytes in ${PROGRAM} and "
                        "${_library_bytes} bytes in ${LIBRARY}, and the two share it.  Its layout depends on the "
                        "build.  Bind the symbols of the library to its own objects with a link option of its target")
  endif()
endforeach()
if(_shared EQUAL 0)
  message(FATAL_ERROR "${PROGRAM} and ${LIBRARY} name no process-wide object in common, so the check reads nothing.  "
                      "Look at the export of CRUCIBLE_PROCESS_WIDE in CMakeLists.txt")
endif()
message(STATUS "check_shared_objects: ${_shared} shared objects have one size in the program and in the library")
