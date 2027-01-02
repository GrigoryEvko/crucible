# The check of a program with no C library (test/bare/test_bare_program.cpp).
#
# Usage: cmake -DPROGRAM=<test_bare_program> -P check_bare_program.cmake
#
# The program cannot start a child, so this script runs each of its cases and reads the end and the text:
#   facts   the exit code 0
#   code    the exit code 3, which the program gives back
#   fatal   the end by a signal, and the text of the report
#   smash   the end by a signal, and the text of the canary

if(NOT DEFINED PROGRAM OR PROGRAM STREQUAL "")
  message(FATAL_ERROR "check_bare_program.cmake needs -DPROGRAM=<value>")
endif()

# Runs a case of the program.  Its status must be the wanted one, and its output must hold the text.
function(check_case case wanted_status wanted_text)
  execute_process(COMMAND "${PROGRAM}" ${case} "two words" RESULT_VARIABLE _status
                  OUTPUT_VARIABLE _output ERROR_VARIABLE _error)
  if(NOT _status STREQUAL wanted_status)
    message(FATAL_ERROR "the case ${case} ends with ${_status} and not with ${wanted_status}:\n${_output}${_error}")
  endif()
  string(FIND "${_output}${_error}" "${wanted_text}" _place)
  if(_place EQUAL -1)
    message(FATAL_ERROR "the case ${case} does not write \"${wanted_text}\":\n${_output}${_error}")
  endif()
  message(STATUS "check_bare_program: ${case} ends with ${_status}")
endfunction()

check_case(facts "0" "test_bare_program: all tests passed")
check_case(code "3" "")
check_case(fatal "Subprocess aborted" "foundation: fatal: the program stops here on purpose, with the number 1712")
check_case(smash "Subprocess aborted" "foundation: fatal: a function wrote past the end of an object in its frame")
