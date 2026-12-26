# cmake/CompilerIdentity.cmake — a text that changes when a compiler changes,
# and the hash of a large file that did not change.
#
# A configure asks the compiler the same questions each time: does it have
# each fix, and which macros does it predefine.  The answers stay the same
# while the compiler and the question stay the same.  A caller keeps an answer
# in the build directory under a key that holds this text and the question.
#
# A configure also hashes the compiler and the quarantine plugin, which hold
# some hundred megabytes.  crucible_file_sha256() keeps each hash under the
# real path, the size and the time of the last change of the file.  A stopped
# link leaves a file with a different time, so its bytes get a hash again.

# Sets OUT to the SHA-256 of FILE.  Complexity: one look at the file, and one
# read of it when the build directory has no hash of this state.
function(crucible_file_sha256 out file)
  file(REAL_PATH "${file}" _real)
  file(SIZE "${_real}" _size)
  file(TIMESTAMP "${_real}" _time "%s.%f" UTC)
  string(SHA256 _state "${_real} ${_size} ${_time}")
  set(_kept "${CMAKE_BINARY_DIR}/CMakeFiles/crucible-file-hashes/${_state}")
  if(EXISTS "${_kept}")
    file(READ "${_kept}" _hash)
  else()
    file(SHA256 "${_real}" _hash)
    file(WRITE "${_kept}" "${_hash}")
  endif()
  set(${out} "${_hash}" PARENT_SCOPE)
endfunction()

# Sets OUT to the identity of the compiler CXX: for the driver, for its
# cc1plus and for the plugin headers plugin.def and plugin.h, the real path,
# the size and the time of the last change in microseconds.  A file that is
# not there gives its name only, so its first appearance changes the text.  A
# global property keeps the text for the second call of a configure.
# Complexity: two runs of the driver, and one look at each file.
function(crucible_compiler_identity out cxx)
  string(SHA256 _name "${cxx}")
  get_property(_identity GLOBAL PROPERTY _CRUCIBLE_COMPILER_IDENTITY_${_name})
  if(_identity)
    set(${out} "${_identity}" PARENT_SCOPE)
    return()
  endif()
  execute_process(COMMAND "${cxx}" -print-prog-name=cc1plus
    OUTPUT_VARIABLE _cc1plus OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  execute_process(COMMAND "${cxx}" -print-file-name=plugin
    OUTPUT_VARIABLE _plugin OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  set(_identity "${cxx}")
  foreach(_file "${cxx}" "${_cc1plus}" "${_plugin}/include/plugin.def" "${_plugin}/include/plugin.h")
    string(APPEND _identity "\n${_file}")
    if(IS_ABSOLUTE "${_file}" AND EXISTS "${_file}")
      file(REAL_PATH "${_file}" _real)
      file(SIZE "${_real}" _size)
      file(TIMESTAMP "${_real}" _time "%s.%f" UTC)
      string(APPEND _identity " ${_real} ${_size} ${_time}")
    endif()
  endforeach()
  set_property(GLOBAL PROPERTY _CRUCIBLE_COMPILER_IDENTITY_${_name} "${_identity}")
  set(${out} "${_identity}" PARENT_SCOPE)
endfunction()
