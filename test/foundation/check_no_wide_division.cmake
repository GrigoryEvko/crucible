# The import check of the division of 128 bits of the base.
#
# Usage: cmake -DNM=<nm> -DARCHIVES=<archive>[|<archive>...] -DCONTROL=<object> -P check_no_wide_division.cmake
#
# The tree divides a word of 128 bits by a word through divide_wide of
# foundation/core/Arithmetic.h, whose door of the ISA is one divq on x86_64
# (foundation/os/DivideWide.h).  So each archive of ARCHIVES, a list with the
# separator |, imports no division and no remainder of 128 bits of libgcc:
# __udivti3, __umodti3, __divti3 or __modti3, and a program that links the
# tree needs no runtime library of the compiler for them.
# CONTROL is the object of wide_division_control.cpp.  Its division of
# unsigned __int128 by a value of run time imports __udivti3.  This control
# shows that nm reads the objects and that the pattern finds an import.

foreach(_input NM ARCHIVES CONTROL)
  if(NOT DEFINED ${_input} OR "${${_input}}" STREQUAL "")
    message(FATAL_ERROR "check_no_wide_division.cmake needs -D${_input}=<value>")
  endif()
endforeach()

# Writes the undefined symbols of the file into the variable out, one on each
# line.  A failure of nm stops the check.
function(read_imports file out)
  execute_process(COMMAND "${NM}" --undefined-only --format=just-symbols "${file}"
                  RESULT_VARIABLE _status OUTPUT_VARIABLE _symbols ERROR_VARIABLE _error)
  if(NOT _status EQUAL 0)
    message(FATAL_ERROR "${NM} cannot read the undefined symbols of ${file}: ${_error}")
  endif()
  set(${out} "${_symbols}" PARENT_SCOPE)
endfunction()

string(REPLACE "|" ";" _archives "${ARCHIVES}")
foreach(_archive IN LISTS _archives)
  read_imports("${_archive}" _imports)
  string(REGEX MATCHALL "(^|\n)__(u?divti3|u?modti3)(\n|$)" _wide_calls "${_imports}")
  if(_wide_calls)
    message(FATAL_ERROR "The archive ${_archive} imports ${_wide_calls} of libgcc.  Divide a word of 128 bits "
                        "through divide_wide of include/foundation/core/Arithmetic.h, whose door of the ISA is "
                        "include/foundation/os/DivideWide.h")
  endif()
endforeach()

read_imports("${CONTROL}" _control_imports)
if(NOT _control_imports MATCHES "(^|\n)__udivti3(\n|$)")
  message(FATAL_ERROR "The control ${CONTROL} imports no __udivti3, so the check cannot see an import.  The "
                      "undefined symbols are: ${_control_imports}")
endif()
