# CMakePin.cmake: reject a CMake of another version than the pin, and warn about another build.
#
# The rows of the pin cmake of utils/pins.txt give one version of CMake and
# ctest.  Each row `pin cmake via=archive version=X.Y.Z ... | ...` gives that
# version.  The root CMakeLists.txt calls crucible_cmake_pin_problem() with
# CMAKE_VERSION before project(), so a configure with a CMake of another
# version stops before CMake tests the compiler.
#
# A CMake with the patches of utils/toolchain/cmake/patches/ gives the same
# version as a CMake with none.  So the root CMakeLists.txt also calls
# crucible_cmake_build_problem() with CMAKE_COMMAND.  It reads the stamp that
# `setup install cmake` writes beside the bin directory of its install
# (utils/assay/setup/install.py, the built tools).  A CMake with no patch gives
# the same result, only slower, so that problem is a warning.
#
# The rule tool-pins (the test guard_tool_pins) does the two checks for the
# cmake and the ctest of a build, and it refuses both
# (utils/assay/setup/pins.py).  cmake/Linker.cmake reads the version
# of the pin mold with crucible_pin_version().  cmake/CMakePinSelfTest.cmake is
# the test of this file.

# Set OUT_VAR to the version that the rows of the pin NAME of PIN_FILE give, or
# to an empty string when the file gives no version.  The rows must give one
# version X.Y.Z.  Set PROBLEM_VAR to an empty string, or to a message that
# tells what is wrong with the file.
function(crucible_pin_version pin_file name out_var problem_var)
  set(${out_var} "" PARENT_SCOPE)
  if(NOT EXISTS "${pin_file}")
    set(${problem_var} "Crucible pin ${name}: the pin file ${pin_file} does not exist." PARENT_SCOPE)
    return()
  endif()
  # Each line is one element of the list.  A semicolon in the cell of a row
  # divides that row into two elements, and only the first starts with the
  # head of the row.
  file(STRINGS "${pin_file}" rows REGEX "^pin ${name} ")
  set(pinned "")
  foreach(row IN LISTS rows)
    if(NOT row MATCHES "^pin ${name} ")
      continue()
    endif()
    if(NOT row MATCHES "^pin ${name}[^|]* version=([^ |]+)")
      set(${problem_var} "Crucible pin ${name}: the row '${row}' of ${pin_file} gives no field version." PARENT_SCOPE)
      return()
    endif()
    set(version "${CMAKE_MATCH_1}")
    if(NOT version MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
      string(CONCAT problem "Crucible pin ${name}: the row of ${name} with version=${version} of ${pin_file} does "
                            "not give a version X.Y.Z.")
      set(${problem_var} "${problem}" PARENT_SCOPE)
      return()
    endif()
    if(pinned STREQUAL "")
      set(pinned "${version}")
    elseif(NOT pinned STREQUAL version)
      string(CONCAT problem "Crucible pin ${name}: ${pin_file} gives the two versions ${pinned} and ${version} of "
                            "${name}.  Give one version on each row.")
      set(${problem_var} "${problem}" PARENT_SCOPE)
      return()
    endif()
  endforeach()
  if(pinned STREQUAL "")
    set(${problem_var} "Crucible pin ${name}: ${pin_file} has no row 'pin ${name} ... version=X.Y.Z'." PARENT_SCOPE)
    return()
  endif()
  set(${out_var} "${pinned}" PARENT_SCOPE)
  set(${problem_var} "" PARENT_SCOPE)
endfunction()

# Set OUT_VAR to an empty string when VERSION is the version that PIN_FILE
# pins.  Otherwise set it to a message that gives the pinned version and the
# command that installs it.
function(crucible_cmake_pin_problem pin_file version out_var)
  crucible_pin_version("${pin_file}" cmake pinned problem)
  if(NOT problem STREQUAL "")
    set(${out_var} "${problem}" PARENT_SCOPE)
    return()
  endif()
  if(version STREQUAL pinned)
    set(${out_var} "" PARENT_SCOPE)
    return()
  endif()
  get_filename_component(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
  string(CONCAT report
    "Crucible CMake pin: CMake ${version} runs this configure, but ${pin_file} pins CMake ${pinned}.  "
    "The tree configures, builds and tests only with the pinned CMake and ctest.  "
    "Install them with this command:\n"
    "  python3 ${root}/utils/bin/setup install cmake\n"
    "Then configure again with this command, which takes the pinned CMake:\n"
    "  python3 ${root}/utils/bin/loop heavy -- cmake --preset PRESET")
  set(${out_var} "${report}" PARENT_SCOPE)
endfunction()

# Set OUT_VAR to an empty string when the stamp beside the bin directory of
# PROGRAM names each file of the list PATCHES with its SHA-256 and no other
# patch.  Otherwise set it to a message with the command of the pinned CMake, or
# with the command that installs it.  PROGRAM can be a symlink to the program of
# an install.  With no patch, a program with no stamp passes.
function(crucible_cmake_build_problem patches program out_var)
  set(wanted "")
  foreach(patch IN LISTS patches)
    get_filename_component(name "${patch}" NAME)
    file(SHA256 "${patch}" digest)
    list(APPEND wanted "patch ${name} ${digest}")
  endforeach()
  file(REAL_PATH "${program}" real_program)
  get_filename_component(stamp "${real_program}/../../.crucible-pin" ABSOLUTE)
  set(found "")
  if(EXISTS "${stamp}")
    file(STRINGS "${stamp}" found REGEX "^patch ")
  endif()
  if(found STREQUAL wanted)
    set(${out_var} "" PARENT_SCOPE)
    return()
  endif()
  get_filename_component(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
  execute_process(
    COMMAND python3 -S "${root}/utils/bin/setup" install --print-dir cmake
    OUTPUT_VARIABLE pinned
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(pinned AND EXISTS "${pinned}/bin/cmake")
    set(command "${pinned}/bin/cmake --preset PRESET")
  else()
    string(CONCAT command "python3 ${root}/utils/bin/setup install cmake\n"
                          "  python3 ${root}/utils/bin/loop heavy -- cmake --preset PRESET")
  endif()
  string(CONCAT report
    "Crucible CMake pin: ${program} does not have each patch of utils/toolchain/cmake/patches.  The result of this "
    "configure is the same, but each configure is slower on a host with many CPUs.  The pinned CMake has each patch:\n"
    "  ${command}\n"
    "The commands loop and guard take the pinned CMake.  A build directory that changes between the two archives and "
    "links again.  The test guard_tool_pins refuses a build directory with this CMake.")
  set(${out_var} "${report}" PARENT_SCOPE)
endfunction()
