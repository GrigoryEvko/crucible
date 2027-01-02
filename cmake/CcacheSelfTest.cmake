# The test of cmake/Ccache.cmake.  ctest runs it as:
#   cmake -DCXX=<compiler> -DWORK=<directory> -DCASE=<launcher|relocation|plain_relocation|symlink|wrapper>
#         [-DPLUGIN_DIR=<directory>] -P cmake/CcacheSelfTest.cmake
#
# Each case configures a small project in WORK that calls the macros of
# cmake/Ccache.cmake around project(), as the root CMakeLists.txt does.
# project() reads the environment variable CMAKE_CXX_COMPILER_LAUNCHER, so
# each case configures a project, and no case calls the macros in script mode.
#
# CASE=launcher reads the compiler launcher that the project keeps.
#   - With CRUCIBLE_USE_CCACHE=OFF, a ccache launcher from the environment or
#     from -D goes, and the project keeps no launcher.
#   - A launcher whose program is not named ccache, such as sccache, stays as
#     it is, with no ccache option.
#   - With CRUCIBLE_USE_CCACHE=ON and no launcher, the project finds ccache on
#     PATH, when PATH holds it, and gives it the options of the tree.
#
# The two relocation cases build the object of one source with debug
# information in build roots inside the source root.  The project loads the
# GCC plugin of the tree as the root CMakeLists.txt does
# (utils/tools/quarantine/Quarantine.cmake, after cmake/TestLauncher.cmake,
# which registers the tests of the plugin), with a rule table of its own, and
# the plugin options name the source root and the build root.
#   - CASE=relocation builds in two build roots with the ccache that PATH holds,
#     with a cache of their own in WORK, so the second gets a hit from the
#     first.  Then the second compiles its object again with CCACHE_RECACHE,
#     which reads no stored result.  The hit object must be the same as that
#     local object, and no object can name WORK.  Without ccache on PATH, the
#     case builds nothing.
#   - CASE=plain_relocation builds in one build root with no ccache, and its
#     object cannot name its build root.  The compile without ccache gets the
#     absolute path of the source, so its __FILE__ names WORK.
# PLUGIN_DIR names the directory of the plugin of the build that runs the test.
# Each build root gets a copy of the plugin and of its key, so the configure
# step finds the plugin current and does not build it.  The copy is not current
# when the sources of the plugin or the compiler changed after the last
# configure of the build, for example in a run of ctest with no build.  The
# first build root then builds the plugin, as it does with no PLUGIN_DIR, and
# each later build root gets the plugin of the root before it.  So the test
# builds the plugin one time at most.
#
# CASE=symlink configures the project through a symlink to its source root,
# with the build root under the link, and builds the probe with the ccache
# that PATH holds.  Each text of __FILE__ in the object must be a path from the
# source root, and no text can name the link.  Without ccache on PATH, the case
# builds nothing.
#
# CASE=wrapper configures the project with cmake/Toolchain-gcc16.cmake and with
# a compiler wrapper as CMAKE_CXX_COMPILER, as `loop fuzz` does with
# afl-g++-fast.  The wrapper links a reference to a symbol that no library
# defines into each shared library, as an instrumenting wrapper does.  The
# configure builds the plugin with no copy, and the build of the probe loads it.
# The two steps pass only when the plugin is built with the compiler of the
# toolchain file and not with the wrapper (the compiler of the plugin in
# utils/tools/quarantine/Quarantine.cmake).  That compiler does not depend on
# the code of the plugin, so the case builds a small plugin of its own: a tree
# in WORK links each file of cmake/ and of utils/, and the directory of the
# plugin there has the CMake files of the tree and an empty source for each
# unit.  Only plugin.cpp has code, which writes the file of the argument kinds.
cmake_minimum_required(VERSION 3.27)

if(NOT DEFINED CXX OR NOT DEFINED WORK)
  message(FATAL_ERROR "CcacheSelfTest.cmake: give -DCXX=<compiler> and -DWORK=<directory>")
endif()
if(NOT DEFINED CASE)
  set(CASE launcher)
endif()
set(module "${CMAKE_CURRENT_LIST_DIR}/Ccache.cmake")
set(toolchain "${CMAKE_CURRENT_LIST_DIR}/Toolchain-gcc16.cmake")
set(test_launcher "${CMAKE_CURRENT_LIST_DIR}/TestLauncher.cmake")
cmake_path(GET CMAKE_CURRENT_LIST_DIR PARENT_PATH root)
set(quarantine "${root}/utils/tools/quarantine/Quarantine.cmake")
if(CASE STREQUAL "wrapper")
  set(quarantine "${WORK}/tree/utils/tools/quarantine/Quarantine.cmake")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/project/include" "${WORK}/bin")
file(WRITE "${WORK}/project/CMakeLists.txt"
  "cmake_minimum_required(VERSION 3.27)\n"
  "include(\"${module}\")\n"
  "crucible_ccache_before_project()\n"
  "project(ccache_self_test LANGUAGES CXX)\n"
  "set(CRUCIBLE_REAL_CXX \"\${CMAKE_CXX_COMPILER}\")\n"
  "crucible_ccache_after_project()\n"
  "crucible_relocatable_objects()\n"
  "if(WITH_TREE_PLUGIN)\n"
  "  set(CRUCIBLE_RULE_TABLE \"\${CMAKE_SOURCE_DIR}/rules.txt\")\n"
  "  include(\"${test_launcher}\")\n"
  "  include(\"${quarantine}\")\n"
  "endif()\n"
  "file(WRITE \"\${CMAKE_BINARY_DIR}/launcher.txt\" \"\${CMAKE_CXX_COMPILER_LAUNCHER}\")\n"
  "add_library(probe OBJECT probe.cpp)\n"
  "target_include_directories(probe PRIVATE include)\n")
# The rule table of the project.  The plugin gives an error for a file of the
# source root that no row holds, so each file of the project has a row.
file(WRITE "${WORK}/project/rules.txt" "quarantine probe.cpp\nquarantine include/\n")
file(WRITE "${WORK}/project/include/probe.h"
  "#pragma once\n"
  "inline int twice(int value) { return 2 * value; }\n"
  "inline const char* header_file() { return __FILE__; }\n")
file(WRITE "${WORK}/project/probe.cpp"
  "#include <probe.h>\n"
  "int probe_twice(int value) { return twice(value); }\n"
  "const char* probe_file() { return __FILE__; }\n"
  "const char* probe_header_file() { return header_file(); }\n")
# A launcher that is not ccache.  It runs the compile that it gets.
file(WRITE "${WORK}/bin/sccache" "#!/bin/sh\nexec \"$@\"\n")
file(CHMOD "${WORK}/bin/sccache" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

# Configure the project in DIRECTORY with the options in ARGN and the launcher
# ENVIRONMENT in the environment (empty for none), and set OUT_VAR to the
# launcher that the project keeps.
function(configured_launcher directory environment out_var)
  if(environment STREQUAL "")
    unset(ENV{CMAKE_CXX_COMPILER_LAUNCHER})
  else()
    set(ENV{CMAKE_CXX_COMPILER_LAUNCHER} "${environment}")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${WORK}/project" -B "${directory}" -G Ninja
            "-DCMAKE_CXX_COMPILER=${CXX}" ${ARGN}
    RESULT_VARIABLE code
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
  unset(ENV{CMAKE_CXX_COMPILER_LAUNCHER})
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "CcacheSelfTest: the configure of ${directory} failed:\n${output}")
  endif()
  file(READ "${directory}/launcher.txt" launcher)
  set(${out_var} "${launcher}" PARENT_SCOPE)
endfunction()

set(failures "")
find_program(path_ccache ccache)
if(CASE STREQUAL "launcher")
  # The compiler check of CMake runs the launcher of the environment.  On a host without ccache, a
  # program of that name that runs the compile that it gets stands in its place.
  if(NOT path_ccache)
    file(COPY_FILE "${WORK}/bin/sccache" "${WORK}/bin/ccache")
    set(ENV{PATH} "${WORK}/bin:$ENV{PATH}")
  endif()
  configured_launcher("${WORK}/off_environment" ccache launcher -DCRUCIBLE_USE_CCACHE=OFF)
  if(NOT launcher STREQUAL "")
    string(APPEND failures "\n  With CRUCIBLE_USE_CCACHE=OFF and ccache in the environment, the launcher is "
                           "'${launcher}'.")
  endif()
  configured_launcher("${WORK}/off_option" "" launcher -DCRUCIBLE_USE_CCACHE=OFF -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
  if(NOT launcher STREQUAL "")
    string(APPEND failures "\n  With CRUCIBLE_USE_CCACHE=OFF and -DCMAKE_CXX_COMPILER_LAUNCHER=ccache, the launcher "
                           "is '${launcher}'.")
  endif()
  configured_launcher("${WORK}/other_launcher" "${WORK}/bin/sccache" launcher -DCRUCIBLE_USE_CCACHE=ON)
  if(NOT launcher STREQUAL "${WORK}/bin/sccache")
    string(APPEND failures "\n  A launcher named sccache becomes '${launcher}', and it must stay "
                           "'${WORK}/bin/sccache'.")
  endif()
  if(path_ccache)
    configured_launcher("${WORK}/found" "" launcher -DCRUCIBLE_USE_CCACHE=ON)
    list(GET launcher 0 program)
    if(NOT program STREQUAL path_ccache OR NOT launcher MATCHES "base_dir=")
      string(APPEND failures "\n  With CRUCIBLE_USE_CCACHE=ON and no launcher, the launcher is '${launcher}', and it "
                             "must be ${path_ccache} with the options of the tree.")
    endif()
  endif()
elseif(CASE STREQUAL "relocation" OR CASE STREQUAL "plain_relocation")
  file(WRITE "${WORK}/ccache.conf" "")
  set(ENV{CCACHE_DIR} "${WORK}/ccache")
  set(ENV{CCACHE_CONFIGPATH} "${WORK}/ccache.conf")
  if(DEFINED PLUGIN_DIR)
    file(GLOB plugin_files "${PLUGIN_DIR}/*.so" "${PLUGIN_DIR}/*.so.key")
    if(plugin_files)
      file(COPY ${plugin_files} DESTINATION "${WORK}/plugin")
    endif()
  endif()
  # Build the probe in DIRECTORY, and set OUT_VAR to its object.
  function(probe_object directory out_var)
    execute_process(
      COMMAND "${CMAKE_COMMAND}" --build "${directory}" --target probe
      RESULT_VARIABLE code
      OUTPUT_VARIABLE output
      ERROR_VARIABLE output)
    if(NOT code EQUAL 0)
      message(FATAL_ERROR "CcacheSelfTest: the build of ${directory} failed:\n${output}")
    endif()
    file(GLOB_RECURSE object "${directory}/CMakeFiles/probe.dir/*.o")
    set(${out_var} "${object}" PARENT_SCOPE)
  endfunction()
  # Configure and build the probe in WORK/project/LABEL, and set OUT_VAR to its object.
  function(built_object label use_ccache out_var)
    set(directory "${WORK}/project/${label}")
    if(EXISTS "${WORK}/plugin")
      file(COPY "${WORK}/plugin/" DESTINATION "${directory}/quarantine")
    endif()
    configured_launcher("${directory}" "" launcher -DCMAKE_BUILD_TYPE=Debug -DCRUCIBLE_USE_CCACHE=${use_ccache}
                        -DWITH_TREE_PLUGIN=ON)
    # The plugin of this root is current after its configure.  The next root
    # gets it, also when the copy of PLUGIN_DIR was not current.
    file(GLOB plugin_files "${directory}/quarantine/*.so" "${directory}/quarantine/*.so.key")
    file(COPY ${plugin_files} DESTINATION "${WORK}/plugin")
    probe_object("${directory}" object)
    set(${out_var} "${object}" PARENT_SCOPE)
  endfunction()
  # Append a failure when the object OBJECT holds the text of PATH.
  function(expect_unnamed object path)
    file(READ "${object}" object_hex HEX)
    string(HEX "${path}" path_hex)
    string(FIND "${object_hex}" "${path_hex}" position)
    if(NOT position EQUAL -1)
      string(APPEND failures "\n  The object ${object} names ${path}.")
    endif()
    set(failures "${failures}" PARENT_SCOPE)
  endfunction()
  if(CASE STREQUAL "plain_relocation")
    built_object(build_three OFF plain_object)
    expect_unnamed("${plain_object}" "${WORK}/project/build_three")
  elseif(path_ccache)
    built_object(build_one ON miss_object)
    built_object(build_two ON hit_object)
    file(SHA256 "${miss_object}" miss_hash)
    file(SHA256 "${hit_object}" hit_hash)
    if(NOT miss_hash STREQUAL hit_hash)
      string(APPEND failures "\n  The object ${hit_object} is not the same as ${miss_object}.")
    endif()
    expect_unnamed("${miss_object}" "${WORK}")
    expect_unnamed("${hit_object}" "${WORK}")
    # The local object of the second build root: a compile that reads no
    # stored result, and stores its own.
    file(REMOVE "${hit_object}")
    set(ENV{CCACHE_RECACHE} 1)
    probe_object("${WORK}/project/build_two" local_object)
    unset(ENV{CCACHE_RECACHE})
    file(SHA256 "${local_object}" local_hash)
    if(NOT local_hash STREQUAL hit_hash)
      string(APPEND failures "\n  The ccache hit from the build root build_one is not the object that a compile in the "
                             "build root build_two gives.")
    endif()
  endif()
elseif(CASE STREQUAL "symlink")
  # A source root behind a symlink, with the build root under the link.  The
  # compile through ccache runs in the physical build root, so ccache gives
  # each path from there to the logical roots.  The macro prefix maps must
  # still give __FILE__ the paths from the source root.
  file(WRITE "${WORK}/ccache.conf" "")
  set(ENV{CCACHE_DIR} "${WORK}/ccache")
  set(ENV{CCACHE_CONFIGPATH} "${WORK}/ccache.conf")
  if(path_ccache)
    file(CREATE_LINK "${WORK}/project" "${WORK}/link" SYMBOLIC)
    set(directory "${WORK}/link/build_link")
    execute_process(
      COMMAND "${CMAKE_COMMAND}" -S "${WORK}/link" -B "${directory}" -G Ninja "-DCMAKE_CXX_COMPILER=${CXX}"
              -DCRUCIBLE_USE_CCACHE=ON
      RESULT_VARIABLE code
      OUTPUT_VARIABLE output
      ERROR_VARIABLE output)
    if(NOT code EQUAL 0)
      message(FATAL_ERROR "CcacheSelfTest: the configure of ${directory} failed:\n${output}")
    endif()
    execute_process(
      COMMAND "${CMAKE_COMMAND}" --build "${directory}" --target probe
      RESULT_VARIABLE code
      OUTPUT_VARIABLE output
      ERROR_VARIABLE output)
    if(NOT code EQUAL 0)
      message(FATAL_ERROR "CcacheSelfTest: the build of ${directory} failed:\n${output}")
    endif()
    file(GLOB_RECURSE object "${directory}/CMakeFiles/probe.dir/*.o")
    file(READ "${object}" object_hex HEX)
    # The configure gives no -g, so only the texts of __FILE__ name the files.
    foreach(text "probe.cpp" "include/probe.h")
      string(HEX "${text}" text_hex)
      string(FIND "${object_hex}" "${text_hex}00" position)
      if(position EQUAL -1)
        string(APPEND failures "\n  The object ${object} holds no text '${text}' of __FILE__.")
      endif()
    endforeach()
    string(HEX "link/" link_hex)
    string(FIND "${object_hex}" "${link_hex}" position)
    if(NOT position EQUAL -1)
      string(APPEND failures "\n  The object ${object} names the link: a text of __FILE__ is not a path from the "
                             "source root.")
    endif()
  endif()
elseif(CASE STREQUAL "wrapper")
  # The object with the undefined reference, and the wrapper that adds it to
  # each link of a shared library.
  file(WRITE "${WORK}/bin/marker.cpp"
    "extern int crucible_wrapper_marker;\n"
    "int crucible_wrapper_use() { return crucible_wrapper_marker; }\n")
  execute_process(
    COMMAND "${CXX}" -fPIC -c "${WORK}/bin/marker.cpp" -o "${WORK}/bin/marker.o"
    RESULT_VARIABLE code
    ERROR_VARIABLE output)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "CcacheSelfTest: the marker object did not compile:\n${output}")
  endif()
  file(WRITE "${WORK}/bin/g++-wrapper"
    "#!/bin/sh\n"
    "for word in \"$@\"; do\n"
    "  if [ \"$word\" = \"-shared\" ]; then\n"
    "    exec \"${CXX}\" \"$@\" \"${WORK}/bin/marker.o\"\n"
    "  fi\n"
    "done\n"
    "exec \"${CXX}\" \"$@\"\n")
  file(CHMOD "${WORK}/bin/g++-wrapper" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  # The tree with the small plugin.
  file(MAKE_DIRECTORY "${WORK}/tree/utils/tools/quarantine")
  file(CREATE_LINK "${root}/cmake" "${WORK}/tree/cmake" SYMBOLIC)
  file(GLOB entries LIST_DIRECTORIES true RELATIVE "${root}/utils" "${root}/utils/*")
  list(REMOVE_ITEM entries tools)
  foreach(entry IN LISTS entries)
    file(CREATE_LINK "${root}/utils/${entry}" "${WORK}/tree/utils/${entry}" SYMBOLIC)
  endforeach()
  file(GLOB sources RELATIVE "${root}/utils/tools/quarantine" "${root}/utils/tools/quarantine/*")
  foreach(source IN LISTS sources)
    if(source MATCHES "\\.cmake$")
      file(CREATE_LINK "${root}/utils/tools/quarantine/${source}" "${WORK}/tree/utils/tools/quarantine/${source}"
           SYMBOLIC)
    else()
      file(WRITE "${WORK}/tree/utils/tools/quarantine/${source}" "")
    endif()
  endforeach()
  file(WRITE "${WORK}/tree/utils/tools/quarantine/plugin.cpp"
    "#include <gcc-plugin.h>\n"
    "#include <plugin-version.h>\n"
    "int plugin_is_GPL_compatible;\n"
    "int plugin_init(plugin_name_args* plugin, plugin_gcc_version* version) {\n"
    "  if (!plugin_default_version_check(version, &gcc_version)) return 1;\n"
    "  for (int place = 0; place < plugin->argc; ++place) {\n"
    "    if (strcmp(plugin->argv[place].key, \"kinds\") != 0) continue;\n"
    "    FILE* const kinds = fopen(plugin->argv[place].value, \"w\");\n"
    "    if (kinds == nullptr || fclose(kinds) != 0) return 1;\n"
    "  }\n"
    "  return 0;\n"
    "}\n")
  set(directory "${WORK}/project/build_wrapper")
  set(ENV{CRUCIBLE_CXX} "${CXX}")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${WORK}/project" -B "${directory}" -G Ninja "-DCMAKE_TOOLCHAIN_FILE=${toolchain}"
            "-DCMAKE_CXX_COMPILER=${WORK}/bin/g++-wrapper" -DCMAKE_BUILD_TYPE=Debug -DCRUCIBLE_USE_CCACHE=OFF
            -DWITH_TREE_PLUGIN=ON
    RESULT_VARIABLE code
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
  unset(ENV{CRUCIBLE_CXX})
  if(NOT code EQUAL 0)
    string(APPEND failures "\n  With a compiler wrapper, the configure failed:\n${output}")
  else()
    execute_process(
      COMMAND "${CMAKE_COMMAND}" --build "${directory}" --target probe
      RESULT_VARIABLE code
      OUTPUT_VARIABLE output
      ERROR_VARIABLE output)
    if(NOT code EQUAL 0)
      string(APPEND failures "\n  With a compiler wrapper, cc1plus did not load the plugin:\n${output}")
    endif()
  endif()
else()
  message(FATAL_ERROR "CcacheSelfTest.cmake: CASE is '${CASE}', and the cases are launcher, relocation, "
                      "plain_relocation, symlink and wrapper")
endif()
file(REMOVE_RECURSE "${WORK}")
if(NOT failures STREQUAL "")
  message(FATAL_ERROR "CcacheSelfTest:${failures}")
endif()
message(STATUS "CcacheSelfTest: the case ${CASE} gives the expected result")
