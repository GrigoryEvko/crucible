# The test of cmake/CMakePin.cmake.  ctest runs it as:
#   cmake -DWORK=<directory> -DMAKE_PROGRAM=<ninja> -P cmake/CMakePinSelfTest.cmake
#
# The check must accept the pinned version, and it must reject each other
# version with a message that gives the pin and the install command.  It must
# reject a pin table that is absent, that has no row of cmake, that gives no
# version X.Y.Z or that gives two versions.  The pin table of the tree must
# give the version of the CMake that runs this test, and the stamp of that CMake
# must name each patch of the tree.  The check of the build must reject a CMake
# with no stamp and a stamp of different patches.  Two configures of a
# scratch project that makes the call of the root CMakeLists.txt show the
# whole path.  A pin of another version stops the configure with the message,
# and a pin of the running version lets the configure complete.
cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/CMakePin.cmake")

if(NOT DEFINED WORK OR NOT DEFINED MAKE_PROGRAM)
  message(FATAL_ERROR "CMakePinSelfTest.cmake: give -DWORK=<directory> and -DMAKE_PROGRAM=<ninja>")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")

set(failures "")
set(digest "27b024e903ef985b37183d754a5c61230b56b41fe0971cd44b71b80c787ec594")
if(NOT CMAKE_VERSION MATCHES "^([0-9]+)\\.[0-9]+\\.[0-9]+$")
  message(FATAL_ERROR "CMakePinSelfTest.cmake: CMake ${CMAKE_VERSION} runs this test, and its version is "
                      "not X.Y.Z.  Run the test with the pinned CMake.")
endif()
math(EXPR other_major "${CMAKE_MATCH_1} + 1")
set(other "${other_major}.0.0")

# Write the pin table WORK/NAME with one row of cmake for each version, each
# for a platform of its own, and one row of another tool.  The cell of each row
# holds a semicolon, which divides the line into two elements of a CMake list.
function(write_pin name)
  set(text "# A pin table of the test.\nformat 1\n")
  set(platforms linux-x86_64 linux-aarch64 darwin-x86_64)
  set(index 0)
  foreach(version IN LISTS ARGN)
    list(GET platforms ${index} platform)
    math(EXPR index "${index} + 1")
    string(APPEND text "pin cmake via=archive version=${version} platform=${platform} "
                       "source=https://example.invalid/cmake.whl sha256=${digest} | a pin; of the test\n")
  endforeach()
  string(APPEND text "pin other via=host version=9.9.9 | another tool\n")
  file(WRITE "${WORK}/${name}" "${text}")
endfunction()

# Record a failure when the check accepts VERSION against PIN_FILE, or rejects
# it for a reason that does not match each pattern of ARGN.
function(expect_refusal label pin_file version)
  crucible_cmake_pin_problem("${pin_file}" "${version}" problem)
  if(problem STREQUAL "")
    set(failures "${failures}\n  ${label}: the check accepts it" PARENT_SCOPE)
    return()
  endif()
  foreach(pattern IN LISTS ARGN)
    if(NOT problem MATCHES "${pattern}")
      set(failures "${failures}\n  ${label}: the message does not match '${pattern}':\n${problem}" PARENT_SCOPE)
      return()
    endif()
  endforeach()
endfunction()

# Record a failure when the check rejects VERSION against PIN_FILE.
function(expect_pass label pin_file version)
  crucible_cmake_pin_problem("${pin_file}" "${version}" problem)
  if(NOT problem STREQUAL "")
    set(failures "${failures}\n  ${label}: the check rejects it:\n${problem}" PARENT_SCOPE)
  endif()
endfunction()

write_pin(running.txt "${CMAKE_VERSION}" "${CMAKE_VERSION}")
write_pin(other.txt "${other}")
write_pin(empty.txt)
write_pin(two_versions.txt "${CMAKE_VERSION}" "${other}")
write_pin(short_version.txt "4.4")

expect_pass("the pin table of the tree" "${CMAKE_CURRENT_LIST_DIR}/../utils/pins.txt" "${CMAKE_VERSION}")
expect_pass("a pin of the running version on two rows" "${WORK}/running.txt" "${CMAKE_VERSION}")
string(REPLACE "." "\\." escaped_running "${CMAKE_VERSION}")
string(REPLACE "." "\\." escaped_other "${other}")
expect_refusal("a pin of another version" "${WORK}/other.txt" "${CMAKE_VERSION}"
               "CMake ${escaped_running} runs this configure, but .* pins CMake ${escaped_other}\\."
               "python3 .*/utils/bin/setup install cmake\n"
               "setup install --print-bin cmake")
expect_refusal("a version with a suffix" "${WORK}/running.txt" "${CMAKE_VERSION}-rc1" "pins CMake")
expect_refusal("a version with one more digit" "${WORK}/running.txt" "${CMAKE_VERSION}0" "pins CMake")
expect_refusal("an absent pin table" "${WORK}/absent.txt" "${CMAKE_VERSION}" "does not exist")
expect_refusal("a pin table with no row of cmake" "${WORK}/empty.txt" "${CMAKE_VERSION}"
               "has no row 'pin cmake \\.\\.\\. version=X\\.Y\\.Z'")
expect_refusal("a pin table with two versions" "${WORK}/two_versions.txt" "${CMAKE_VERSION}" "gives the two versions")
expect_refusal("a version that is not X.Y.Z" "${WORK}/short_version.txt" "${CMAKE_VERSION}"
               "does not give a version X\\.Y\\.Z")

# Record a failure when the check of the build of PROGRAM against the list
# PATCHES does not give the verdict WANTED, accepts or rejects.  A rejection must
# give the install command.
function(expect_build wanted label patches program)
  crucible_cmake_build_problem("${patches}" "${program}" problem)
  if(problem STREQUAL "")
    set(verdict accepts)
  elseif(problem MATCHES "python3 .*/utils/bin/setup install cmake\n")
    set(verdict rejects)
  else()
    set(verdict "rejects it with no install command")
  endif()
  if(NOT verdict STREQUAL wanted)
    set(failures "${failures}\n  ${label}: the check ${verdict}, and not ${wanted}:\n${problem}" PARENT_SCOPE)
  endif()
endfunction()

# Three installs with a program: one with the stamp of the patch 0001, one with
# the stamp of a build with no patch, and one with no stamp.
set(patch "${WORK}/patches/0001-one.patch")
file(WRITE "${patch}" "one\n")
file(SHA256 "${patch}" patch_digest)
foreach(install patched unpatched plain)
  file(WRITE "${WORK}/${install}/bin/cmake" "a program\n")
endforeach()
file(WRITE "${WORK}/patched/.crucible-pin" "4.4.2 ${digest}\npatch 0001-one.patch ${patch_digest}\nconfigure -DA=B\n")
file(WRITE "${WORK}/unpatched/.crucible-pin" "4.4.2 ${digest}\nconfigure -DA=B\n")
file(CREATE_LINK "${WORK}/patched/bin/cmake" "${WORK}/link" SYMBOLIC)
expect_build(accepts "an install with the patch" "${patch}" "${WORK}/patched/bin/cmake")
expect_build(accepts "a symlink to an install with the patch" "${patch}" "${WORK}/link")
expect_build(rejects "an install with no stamp" "${patch}" "${WORK}/plain/bin/cmake")
expect_build(rejects "an install of a build with no patch" "${patch}" "${WORK}/unpatched/bin/cmake")
expect_build(accepts "an install with no stamp, when the tree has no patch" "" "${WORK}/plain/bin/cmake")
expect_build(rejects "an install with a patch that the tree does not have" "" "${WORK}/patched/bin/cmake")
file(WRITE "${WORK}/patches/0002-two.patch" "two\n")
expect_build(rejects "an install with one patch of two" "${patch};${WORK}/patches/0002-two.patch"
             "${WORK}/patched/bin/cmake")
file(WRITE "${patch}" "changed\n")
expect_build(rejects "an install with an older form of the patch" "${patch}" "${WORK}/patched/bin/cmake")
file(GLOB tree_patches "${CMAKE_CURRENT_LIST_DIR}/../utils/toolchain/cmake/patches/*.patch")
expect_build(accepts "the CMake that runs this test" "${tree_patches}" "${CMAKE_COMMAND}")

# A scratch project that makes the call of the root CMakeLists.txt.
file(MAKE_DIRECTORY "${WORK}/project")
file(WRITE "${WORK}/project/CMakeLists.txt"
  "cmake_minimum_required(VERSION 3.25)\n"
  "include(\"${CMAKE_CURRENT_LIST_DIR}/CMakePin.cmake\")\n"
  "crucible_cmake_pin_problem(\"\${PIN}\" \"\${CMAKE_VERSION}\" problem)\n"
  "if(NOT problem STREQUAL \"\")\n  message(FATAL_ERROR \"\${problem}\")\nendif()\n"
  "project(cmake_pin_probe NONE)\n")

# Configure the scratch project with the pin WORK/PIN_NAME, and set CODE_VAR and
# OUTPUT_VAR to the exit status and the output of the configure.
function(configure_with pin_name code_var output_var)
  file(REMOVE_RECURSE "${WORK}/build-${pin_name}")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${WORK}/project" -B "${WORK}/build-${pin_name}" -G Ninja
            "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}" "-DPIN=${WORK}/${pin_name}"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
  set(${code_var} "${code}" PARENT_SCOPE)
  set(${output_var} "${output}" PARENT_SCOPE)
endfunction()

configure_with(other.txt code output)
if(code EQUAL 0 OR NOT output MATCHES "pins CMake ${escaped_other}")
  string(APPEND failures "\n  a configure with a pin of another version must stop with the message, but it gave "
                         "the exit status '${code}' and:\n${output}")
endif()
configure_with(running.txt code output)
if(NOT code EQUAL 0)
  string(APPEND failures "\n  a configure with a pin of the running version must complete, but it gave the exit "
                         "status '${code}' and:\n${output}")
endif()

file(REMOVE_RECURSE "${WORK}")
if(NOT failures STREQUAL "")
  message(FATAL_ERROR "CMakePinSelfTest:${failures}")
endif()
message(STATUS "CMakePinSelfTest: the pin check gives the correct verdict for each case")
