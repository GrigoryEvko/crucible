# The test of cmake/ConditionalFiles.cmake.  ctest runs it as:
#   cmake -DWORK=<directory> -DMAKE_PROGRAM=<ninja> -P cmake/ConditionalFilesSelfTest.cmake
#
# The rule must take each form of a conditional, and it must take no text
# without one.  A scratch project then calls crucible_conditional_files(), and
# only the builds of that project run.  An edit that adds a conditional to a
# file must configure the project again in the next build, and the file must
# then be in the result.  An edit that adds no conditional must configure
# nothing, and a build with no edit must do no work.  The project finds its
# files with a glob, as test/layer/CMakeLists.txt does, and it compiles each
# source.  A file that comes, that goes or that gets a different name must
# configure the project again, and the build must go on.  A move to a different
# commit does all three.  This must hold for a header, which no command of the
# build names, and for a source, which is an input of its compile.  A move can
# also go to a commit with no scan and no module, and the build must go on.
# A second configure with no change must write no file and no link again.
cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/ConditionalFiles.cmake")

if(NOT DEFINED WORK OR NOT DEFINED MAKE_PROGRAM)
  message(FATAL_ERROR "ConditionalFilesSelfTest.cmake: give -DWORK=<directory> and -DMAKE_PROGRAM=<ninja>")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/project")

set(failures "")

# Record a failure when the rule does not give EXPECTED for a file with TEXT.
function(expect_rule label expected text)
  file(WRITE "${WORK}/rule.h" "${text}")
  crucible_select_conditional_files("${WORK}" selected rule.h)
  if(expected AND selected STREQUAL "")
    set(failures "${failures}\n  ${label}: the rule must take the file" PARENT_SCOPE)
  elseif(NOT expected AND NOT selected STREQUAL "")
    set(failures "${failures}\n  ${label}: the rule must not take the file" PARENT_SCOPE)
  endif()
endfunction()

expect_rule("a conditional on a macro" TRUE "#pragma once\n#if defined(NDEBUG)\nint a;\n#endif\n")
expect_rule("a conditional with an indent and a space" TRUE "int a;\n  #  ifdef __AVX2__\n#  endif\n")
expect_rule("a negative conditional" TRUE "#ifndef GUARD\n#endif\n")
expect_rule("a conditional with the digraph of the number sign" TRUE "%:if 1\n%:endif\n")
expect_rule("a file with a list separator and a bracket before its conditional" TRUE "int a[1]; int b;\n#if 1\n#endif\n")
expect_rule("a file with no conditional" FALSE "#pragma once\n#include <a.h>\n#define IF 1\nint if_a;\n")
expect_rule("a file that names a macro with no conditional" FALSE "// NDEBUG\nint value = __AVX2__;\n")
expect_rule("an empty file" FALSE "")

# The scratch project, with a copy of the module of its own.  Each configure
# writes one more line into configures.txt.
file(WRITE "${WORK}/project/plain.h" "#pragma once\n")
file(WRITE "${WORK}/project/arm.h" "#if 1\n#endif\n")
file(COPY "${CMAKE_CURRENT_LIST_DIR}/ConditionalFiles.cmake" DESTINATION "${WORK}/project")
file(WRITE "${WORK}/project/CMakeLists.txt"
  "cmake_minimum_required(VERSION 3.25)\n"
  "project(conditional_files_probe NONE)\n"
  "include(ConditionalFiles.cmake)\n"
  "file(GLOB headers CONFIGURE_DEPENDS RELATIVE \"\${CMAKE_CURRENT_SOURCE_DIR}\" \"\${CMAKE_CURRENT_SOURCE_DIR}/*.h\")\n"
  "file(GLOB sources CONFIGURE_DEPENDS RELATIVE \"\${CMAKE_CURRENT_SOURCE_DIR}\" \"\${CMAKE_CURRENT_SOURCE_DIR}/*.cpp\")\n"
  "crucible_conditional_files(probe \"\${CMAKE_CURRENT_SOURCE_DIR}\" selected \${headers} \${sources})\n"
  "foreach(source IN LISTS sources)\n"
  "  add_custom_command(OUTPUT \"\${source}.o\" COMMAND \"\${CMAKE_COMMAND}\" -E touch \"\${source}.o\"\n"
  "    DEPENDS \"\${CMAKE_CURRENT_SOURCE_DIR}/\${source}\" VERBATIM)\n"
  "  list(APPEND objects \"\${source}.o\")\n"
  "endforeach()\n"
  "add_custom_target(objects ALL DEPENDS \${objects})\n"
  "file(APPEND \"\${CMAKE_CURRENT_BINARY_DIR}/configures.txt\" \"\${selected}\\n\")\n")

# Build the scratch project, and record a failure when the build fails, when it
# does not leave EXPECTED as the lines of configures.txt, or when a second
# build does work.
function(expect_build label expected)
  foreach(run first second)
    execute_process(
      COMMAND "${CMAKE_COMMAND}" --build "${WORK}/build"
      RESULT_VARIABLE code
      OUTPUT_VARIABLE output
      ERROR_VARIABLE output)
    if(NOT code EQUAL 0)
      set(failures "${failures}\n  ${label}: the ${run} build fails:\n${output}" PARENT_SCOPE)
      return()
    endif()
  endforeach()
  if(NOT output MATCHES "no work to do")
    set(failures "${failures}\n  ${label}: a build with no edit does work:\n${output}" PARENT_SCOPE)
    return()
  endif()
  file(READ "${WORK}/build/configures.txt" configures)
  if(NOT configures STREQUAL expected)
    set(failures "${failures}\n  ${label}: the configures gave\n${configures}and not\n${expected}" PARENT_SCOPE)
  endif()
endfunction()

# Set OUT_VAR to the inode and the modification time of each file that the
# module makes in the build directory.  Ninja compares the modification time.
# The line of the link gives the link and not its target.
function(read_made_files out_var)
  execute_process(
    COMMAND stat -c "%n %i %y" probe.root probe.cmake probe.files.txt probe.txt
    WORKING_DIRECTORY "${WORK}/build"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "ConditionalFilesSelfTest: the state of the made files cannot be read:\n${output}")
  endif()
  set(${out_var} "${output}" PARENT_SCOPE)
endfunction()

# Configure the scratch project, and set OUT_VAR to the output when that fails.
function(configure_project out_var)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${WORK}/project" -B "${WORK}/build" -G Ninja "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
  if(code EQUAL 0)
    set(output "")
  endif()
  set(${out_var} "${output}" PARENT_SCOPE)
endfunction()

configure_project(output)
if(NOT output STREQUAL "")
  string(APPEND failures "\n  the configure of the scratch project fails:\n${output}")
else()
  # A second configure with no change writes none of the files again.
  read_made_files(made)
  configure_project(output)
  read_made_files(made_again)
  if(NOT output STREQUAL "" OR NOT made STREQUAL made_again)
    string(APPEND failures "\n  a second configure with no change: ${output}\n${made}became\n${made_again}")
  endif()
  # A link to a different root gets the right root again.
  file(CREATE_LINK "${WORK}" "${WORK}/build/probe.root" SYMBOLIC)
  configure_project(output)
  file(READ_SYMLINK "${WORK}/build/probe.root" root)
  if(NOT output STREQUAL "" OR NOT root STREQUAL "${WORK}/project")
    string(APPEND failures "\n  a link to a different root: ${output}\nthe link names ${root}")
  endif()
  file(WRITE "${WORK}/build/configures.txt" "arm.h\n")
  expect_build("the first build" "arm.h\n")
  file(WRITE "${WORK}/project/plain.h" "#pragma once\nint a;\n")
  expect_build("an edit with no conditional" "arm.h\n")
  file(WRITE "${WORK}/project/plain.h" "#pragma once\n#ifdef NDEBUG\nint a;\n#endif\n")
  set(configures "arm.h\narm.h;plain.h\n")
  expect_build("an edit that adds a conditional" "${configures}")
  file(WRITE "${WORK}/project/arm.h" "int b;\n")
  string(APPEND configures "plain.h\n")
  expect_build("an edit that removes the conditional" "${configures}")
  file(WRITE "${WORK}/project/new_arm.h" "#if 1\n#endif\n")
  string(APPEND configures "new_arm.h;plain.h\n")
  expect_build("a new file with a conditional" "${configures}")
  file(REMOVE "${WORK}/project/arm.h")
  string(APPEND configures "new_arm.h;plain.h\n")
  expect_build("a file with no conditional that goes" "${configures}")
  file(RENAME "${WORK}/project/new_arm.h" "${WORK}/project/other_arm.h")
  string(APPEND configures "other_arm.h;plain.h\n")
  expect_build("a file with a conditional that gets a different name" "${configures}")
  file(REMOVE "${WORK}/project/other_arm.h")
  string(APPEND configures "plain.h\n")
  expect_build("a file with a conditional that goes" "${configures}")
  file(WRITE "${WORK}/project/plain.h" "#pragma once\n#ifdef NDEBUG\nint c;\n#endif\n")
  expect_build("an edit that changes no result" "${configures}")
  # A source is also an input of its compile, so the graph of the build names it.
  file(WRITE "${WORK}/project/unit.cpp" "#if 1\n#endif\n")
  string(APPEND configures "plain.h;unit.cpp\n")
  expect_build("a new source with a conditional" "${configures}")
  file(RENAME "${WORK}/project/unit.cpp" "${WORK}/project/other_unit.cpp")
  string(APPEND configures "plain.h;other_unit.cpp\n")
  expect_build("a source that gets a different name" "${configures}")
  file(WRITE "${WORK}/project/other_unit.cpp" "int unit;\n")
  string(APPEND configures "plain.h\n")
  expect_build("an edit that removes the conditional of a source" "${configures}")
  file(WRITE "${WORK}/project/other_unit.cpp" "#if 1\n#endif\n")
  string(APPEND configures "plain.h;other_unit.cpp\n")
  expect_build("an edit that adds a conditional to a source" "${configures}")
  file(REMOVE "${WORK}/project/other_unit.cpp")
  string(APPEND configures "plain.h\n")
  expect_build("a source that goes" "${configures}")
  # A move to a commit with no scan, and back.
  file(RENAME "${WORK}/project/ConditionalFiles.cmake" "${WORK}/ConditionalFiles.cmake")
  file(RENAME "${WORK}/project/CMakeLists.txt" "${WORK}/CMakeLists.txt")
  file(WRITE "${WORK}/project/CMakeLists.txt"
    "cmake_minimum_required(VERSION 3.25)\n"
    "project(conditional_files_probe NONE)\n"
    "file(APPEND \"\${CMAKE_CURRENT_BINARY_DIR}/configures.txt\" \"no scan\\n\")\n")
  file(WRITE "${WORK}/project/plain.h" "#pragma once\n")
  string(APPEND configures "no scan\n")
  expect_build("a commit with no scan" "${configures}")
  file(RENAME "${WORK}/ConditionalFiles.cmake" "${WORK}/project/ConditionalFiles.cmake")
  file(RENAME "${WORK}/CMakeLists.txt" "${WORK}/project/CMakeLists.txt")
  file(TOUCH "${WORK}/project/ConditionalFiles.cmake" "${WORK}/project/CMakeLists.txt")
  string(APPEND configures "\n")
  expect_build("a commit with the scan again" "${configures}")
endif()

file(REMOVE_RECURSE "${WORK}")
if(NOT failures STREQUAL "")
  message(FATAL_ERROR "ConditionalFilesSelfTest:${failures}")
endif()
message(STATUS "ConditionalFilesSelfTest: the rule and the configure give the expected results")
