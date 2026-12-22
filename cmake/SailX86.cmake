# The library of sail-x86, the formal model of x86-64 that the model form of
# the check of the order steps (test/order_proof/CMakeLists.txt).
#
# `python3 utils/bin/setup sail-x86 PREFIX` builds the library from the pins of
# utils/pins.txt and installs it into PREFIX.  crucible_sail_x86(TARGET) makes
# an imported library of it.  The command `setup sail-x86 --print-prefix` finds
# the install, and it checks the pins and the SHA-256 of each installed file.
# If the install is missing or different, the configure step stops, and the
# message gives the command.  A skip would leave the kernels with no proof.

function(crucible_sail_x86 target)
  execute_process(
    COMMAND "${CRUCIBLE_PYTHON3}" -S "${CMAKE_SOURCE_DIR}/utils/bin/setup" sail-x86 --print-prefix
    RESULT_VARIABLE _status
    OUTPUT_VARIABLE _prefix
    ERROR_VARIABLE _error
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)
  if(NOT _status EQUAL 0 OR _prefix STREQUAL "")
    message(FATAL_ERROR
      "The proof of the order of the kernels needs the library of sail-x86, and this host has no install that meets "
      "the pins of utils/pins.txt:\n  ${_error}\nRun the command of the message, and then configure again.")
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/utils/pins.txt" "${_prefix}/manifest.txt")
  add_library(${target} STATIC IMPORTED GLOBAL)
  # The runtime of Sail has a header elf.h, which must not hide the elf.h of
  # the system, so its directory comes last.
  set_target_properties(${target} PROPERTIES
    IMPORTED_LOCATION "${_prefix}/lib/libsail_x86.a"
    INTERFACE_COMPILE_OPTIONS
      "SHELL:-isystem ${_prefix}/include;SHELL:-isystem ${_prefix}/include/emu-shared;SHELL:-idirafter ${_prefix}/include/sail")
endfunction()
