# The check that the heap pad moves the blocks of each size class.
#
# Usage: cmake -DPROGRAM=<print_first_blocks> -P check_heap_pad.cmake
#
# PROGRAM prints one line for each size class with a slot below 4 KiB: the
# offset in its page of the first block of the class.  The check runs it with
# these pads of the reserved argument --crucible-heap-pad (fixy/os/Args.h):
#   none, none    the two runs give the same lines, so an offset changes only
#                 with the pad
#   656, 1312     the pads of the first two rounds of the runner of
#                 repetitions.  Each class has another offset in each of the
#                 runs with no pad, with the first pad and with the second one

if(NOT DEFINED PROGRAM OR PROGRAM STREQUAL "")
  message(FATAL_ERROR "check_heap_pad.cmake needs -DPROGRAM=<value>")
endif()

# Writes the lines of the classes of one run into the variable out.
function(read_offsets out)
  execute_process(COMMAND "${PROGRAM}" ${ARGN} RESULT_VARIABLE _status OUTPUT_VARIABLE _output ERROR_VARIABLE _error)
  if(NOT _status EQUAL 0)
    message(FATAL_ERROR "${PROGRAM} ${ARGN} exits with ${_status}: ${_error}")
  endif()
  string(REGEX MATCHALL "class [0-9]+ offset [0-9]+" _lines "${_output}")
  set(${out} "${_lines}" PARENT_SCOPE)
endfunction()

read_offsets(_plain)
read_offsets(_again)
read_offsets(_first --crucible-heap-pad=656)
read_offsets(_second --crucible-heap-pad=1312)

list(LENGTH _plain _count)
if(_count LESS 20)
  message(FATAL_ERROR "${PROGRAM} prints ${_count} classes, and the check needs at least 20: ${_plain}")
endif()
if(NOT _plain STREQUAL _again)
  message(FATAL_ERROR "Two runs with no pad give other offsets, so the offsets do not show the pad:\n"
                      "  ${_plain}\n  ${_again}")
endif()
foreach(_plain_line _first_line _second_line IN ZIP_LISTS _plain _first _second)
  if(_plain_line STREQUAL _first_line OR _first_line STREQUAL _second_line)
    message(FATAL_ERROR "The heap pad does not move the first block of a class.  With no pad: ${_plain_line}.  With "
                        "the pad 656: ${_first_line}.  With the pad 1312: ${_second_line}")
  endif()
endforeach()
message(STATUS "check_heap_pad: the heap pad moves the first block of each of the ${_count} classes")
