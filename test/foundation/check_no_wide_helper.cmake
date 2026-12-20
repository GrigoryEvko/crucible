# The import check of the helpers of 128 bits of libgcc.
#
# Usage: cmake -DNM=<nm> -DARCHIVES=<archive>[|<archive>...] -DCONTROL=<object> -P check_no_wide_helper.cmake
#
# The tree divides a word of 128 bits by a word through divide_wide of
# foundation/core/Arithmetic.h, whose door of the ISA is one divq on x86_64
# (foundation/os/DivideWide.h).  It converts a word of 128 bits to double
# through fp::convert_wide_to_double of foundation/core/Float.h.  So each
# archive of ARCHIVES, a list with the separator |, imports none of these
# helpers of libgcc: __udivti3, __umodti3, __divti3, __modti3, __floatuntidf
# and __floattidf.  A program that links the tree then needs no runtime
# library of the compiler for them.
# CONTROL is the object of wide_helper_control.cpp, which imports each of the
# helpers.  This control shows that nm reads the objects and that the pattern
# finds each import.

foreach(_input NM ARCHIVES CONTROL)
  if(NOT DEFINED ${_input} OR "${${_input}}" STREQUAL "")
    message(FATAL_ERROR "check_no_wide_helper.cmake needs -D${_input}=<value>")
  endif()
endforeach()

set(_helpers __udivti3 __umodti3 __divti3 __modti3 __floatuntidf __floattidf)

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
  foreach(_helper IN LISTS _helpers)
    if(_imports MATCHES "(^|\n)${_helper}(\n|$)")
      message(FATAL_ERROR "The archive ${_archive} imports ${_helper} of libgcc.  Divide a word of 128 bits "
                          "through divide_wide of include/foundation/core/Arithmetic.h, and convert it to double "
                          "through fp::convert_wide_to_double of include/foundation/core/Float.h")
    endif()
  endforeach()
endforeach()

read_imports("${CONTROL}" _control_imports)
foreach(_helper IN LISTS _helpers)
  if(NOT _control_imports MATCHES "(^|\n)${_helper}(\n|$)")
    message(FATAL_ERROR "The control ${CONTROL} imports no ${_helper}, so the check cannot see that import.  The "
                        "undefined symbols are: ${_control_imports}")
  endif()
endforeach()
