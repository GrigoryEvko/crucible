# The GCC plugin of the tree: CRUCIBLE_QUARANTINE_MODE = REPORT | ERROR
#
# The sources of utils/tools/quarantine/ build the quarantine plugin,
# crucible_quarantine.so: one source for each rule family, and plugin.h and
# rows.h, which each source includes (the head comment of plugin.h).  The
# plugin reads the rule table utils/rule-table.txt, which gives the base
# layers, the quarantined directories and the enforce mode of each path, and
# the head of plugin.h says what the plugin reports.  The plugin also applies
# the contract rule of the tree: a P2900 contract specifier is a compile error
# in each file under the source root, also in a generated file of the build
# directory.  CMake builds the plugin at configure time and loads it into every
# C++ compile of the tree, in each preset:
#
#   REPORT  The default.  Each object holds the findings of its unit in the
#           section .crucible.quarantine (the head comment of plugin.cpp,
#           the section), and utils/assay/readers/sections.py reads the
#           section.  A finding in a file whose enforce mode is error is a
#           compile error, and each other finding stops nothing.
#   ERROR   Each finding that no opt-out region covers is a compile error.
#
# The location rule decides what the plugin checks, and the target does not.
# So the flags go on the directory before the first target, and every target
# of the tree gets them.  execute_process builds the plugin, so the plugin is
# not a target and it is not built with itself loaded.
#
# Compiler of the plugin
#   The plugin loads into the cc1plus of the patched GCC, so the patched g++
#   builds it.  cmake/Toolchain-gcc16.cmake gives that compiler as
#   CRUCIBLE_TOOLCHAIN_CXX, also when CMAKE_CXX_COMPILER names a wrapper of it,
#   such as the afl-g++-fast of `loop fuzz`.  A wrapper that instruments the
#   code it compiles gives the plugin a reference to a symbol that cc1plus does
#   not define, and cc1plus then cannot load the plugin.  A configure with no
#   toolchain file builds the plugin with the compiler of the build.
#   A plugin of a cross compiler is code of the host.  The cross toolchain file
#   cmake/Toolchain-gcc16-aarch64.cmake then names the patched g++ of the host
#   as CRUCIBLE_PLUGIN_BUILD_CXX.  That g++ compiles and links the plugin with
#   the plugin headers of the cross compiler, and the cc1plus of the cross
#   compiler loads it.  With no such name, the compiler of the plugin builds it.
#
# Key of the plugin
#   The key of the plugin names the hash of each source, the compiler and the
#   flags.  The key file beside the plugin records that key and the hash of the
#   bytes of the plugin (utils/tools/quarantine/PluginKey.cmake).  A configure
#   builds the plugin when the plugin is not current: no plugin, no key file, a
#   different key, or bytes that do not give the recorded hash.  The build
#   removes the key file first and writes it last.  A stop of a configure during
#   or after the link, such as the stop of a run of the landing gate, then
#   leaves no plugin that the next configure takes as current.  A plugin of an
#   earlier build under the key file of a different build gave findings of a
#   rule that the sources of the tree did not have.  The hash of the bytes is
#   not part of the stamp, so a rebuild for the same key compiles no object
#   again.
#
# Cache of the plugin
#   The compile of a unit of the plugin goes through ccache, when the build
#   uses ccache.  A change of the plugin then compiles each unit one time for
#   all the build directories of a work tree.  CRUCIBLE_QUARANTINE_CCACHE names
#   a ccache for the plugin alone, in a build with CRUCIBLE_USE_CCACHE=OFF.  An
#   entry holds the directory of the sources, so a work tree gets no object of
#   the headers of another one.  The link does not go through ccache.  A plugin
#   of a cross compiler has no cache, because a different compiler builds it.
#
# Inputs of a compile
#   `loop stamps` (utils/assay/loop/stamps.py) runs at each configure.  It
#   divides the rule table into the global rows (table.txt), the local rows and
#   the enforce rows (enforce.txt).  It writes these files, and a fact file and a
#   mode stamp for each source file of a row, into
#   ${CMAKE_BINARY_DIR}/quarantine.  It writes a file only when its content
#   changes.  The plugin reads these files in place of the rule table and the
#   ledgers, so each input of a compile is in its command or in its dependency
#   file.
#   - The stamp argument holds the key of the plugin, the mode, the hash of
#     table.txt, the threshold of the rule padded-list and the hash of the list
#     of the headers that cannot compile alone.  A change of the plugin, of its
#     flags, of the compiler, of a global row or of that list changes each
#     compile line, and each object compiles again.  A change of a reason or of
#     a comment of the rule table changes no compile line.
#   - The plugin names the fact file of each file that a unit reads in the
#     dependency file of the unit.  It holds the local rows that the file can
#     use, such as the home row of a name that the file spells.  A change of a
#     local row compiles again only the units that read one of these files.
#   - The argument padded-list-limit is the limit of the row
#     padded-list of utils/registry.txt (crucible_rule_limit of
#     cmake/Guards.cmake).  The plugin gives a padded list only above it.  A
#     change of that threshold changes each compile line, and a change of each
#     other text of the registry changes none.
#   - The plugin names the mode stamp of each file with a finding in the
#     dependency file of the unit.  A change of the enforce mode of a file
#     compiles again only the units with a finding in that file.  The stamp of
#     a file of the mode error also holds the count rows of its directory in
#     the ledgers of the rules with counted lines (the counted lines of
#     plugin.cpp), and each such ledger reruns the configure.
#   - ccache runs in its depend mode (cmake/Ccache.cmake), so it takes the
#     inputs of a unit from the dependency file.  A hit then has the same fact
#     files and the same mode stamps as the compile that stored the object.
#   ccache ignores the paths that the plugin arguments name, so the build
#   directories of two work trees share the entries of the cache.  The stamp
#   stays in the hash, and the section of each object holds it.
#
# Refresh of the fact files
#   An edit of a source file can change the names that it spells.  The target
#   quarantine_stamps runs `loop stamps --refresh`, which writes the fact file
#   and the mode stamp of each file that changed.  Each target with a compile
#   has it as an order-only input, so it runs before the first compile, and it
#   makes no object old by itself.  Its dependency file names each source file
#   and each directory, so a build with no edit does not run it.
#
# Kinds
#   After each build of the plugin, the plugin writes the kinds of each rule to
#   ${CMAKE_BINARY_DIR}/quarantine/kinds.txt (the argument kinds of plugin.cpp).
#   This run also makes sure that cc1plus loads the plugin.  The part kinds of
#   the rule registry compares kinds.txt with the kinds of the rows of the
#   engine plugin of utils/registry.txt.
#
# Time of the build
#   A configure that builds the plugin writes the start and the end of that
#   build to ${CMAKE_BINARY_DIR}/quarantine/plugin-build-time.txt, in seconds
#   since the epoch.  The span holds the compiles, the link and the run that
#   writes kinds.txt.  `guard warnings`, the loop history and `loop gauge`
#   print the span, and the configure less the span, as plain numbers
#   (utils/assay/loop/history.py, the plugin build).  A configure that builds
#   no plugin writes no such file.
#
# The root CMakeLists.txt includes this file after the ccache block and the
# PGO block, which can also clear the compiler launcher, and before the first
# target.  A project that is not the tree, such as the project of
# cmake/CcacheSelfTest.cmake, sets CRUCIBLE_RULE_TABLE to a table of its own
# before the include.

set(CRUCIBLE_QUARANTINE_MODE "REPORT" CACHE STRING "The mode of the quarantine plugin of GCC: REPORT or ERROR")
set_property(CACHE CRUCIBLE_QUARANTINE_MODE PROPERTY STRINGS REPORT ERROR)
if(NOT CRUCIBLE_QUARANTINE_MODE MATCHES "^(REPORT|ERROR)$")
  message(FATAL_ERROR "CRUCIBLE_QUARANTINE_MODE is '${CRUCIBLE_QUARANTINE_MODE}'. The values are REPORT and ERROR. "
    "Each build loads the quarantine plugin, and REPORT is the default.")
endif()

# The build directory of a configuration that only parses (misc/GUIDE.md
# section XXII, The ratchet), such as a build of the presets syntax-x86-64 and
# syntax-aarch64.  `loop syntax BUILD_DIR` parses each unit of the target all
# with -fsyntax-only and the plugin.  The rules of the engine plugin then read
# the report file of each unit, and not the section of its object.  The option
# adds the word syntax to the name of the configuration.
option(CRUCIBLE_SYNTAX_ONLY "The units of this build directory are only parsed, by loop syntax" OFF)

# The sources of the plugin: one unit for each rule family, and the headers
# that each unit includes.  kinds.def holds the rows of the kinds, and plugin.h
# includes it.  rows_reader.cpp is the host program of the rule rows-readers,
# and no part of the plugin.
set(_crucible_quarantine_units plugin rule_table stamps regions contract binding borrow include unit library owner
    declaration expression niche home specialization namespace definition body linear gate fresh_brand escape route
    live carry keep narrowing abi_boundary initializer)
set(_crucible_quarantine_headers plugin.h rows.h kinds.def)
set(CRUCIBLE_QUARANTINE_SOURCES "")
foreach(_crucible_quarantine_unit IN LISTS _crucible_quarantine_units)
  list(APPEND CRUCIBLE_QUARANTINE_SOURCES "${CMAKE_CURRENT_LIST_DIR}/${_crucible_quarantine_unit}.cpp")
endforeach()
foreach(_crucible_quarantine_header IN LISTS _crucible_quarantine_headers)
  list(APPEND CRUCIBLE_QUARANTINE_SOURCES "${CMAKE_CURRENT_LIST_DIR}/${_crucible_quarantine_header}")
endforeach()
cmake_path(SET _crucible_quarantine_utils NORMALIZE "${CMAKE_CURRENT_LIST_DIR}/../..")
# The compile jobs at one time, CRUCIBLE_COMPILE_POOL_DEPTH, for the plugin build.
include("${_crucible_quarantine_utils}/../cmake/JobPools.cmake")
set(CRUCIBLE_GUARD "${_crucible_quarantine_utils}/bin/guard")
set(CRUCIBLE_LOOP "${_crucible_quarantine_utils}/bin/loop")
if(NOT DEFINED CRUCIBLE_RULE_TABLE)
  set(CRUCIBLE_RULE_TABLE "${_crucible_quarantine_utils}/rule-table.txt")
endif()
find_program(CRUCIBLE_PYTHON3 NAMES python3 REQUIRED)
# The key file of the plugin (the key of the plugin).
include("${CMAKE_CURRENT_LIST_DIR}/PluginKey.cmake")

# The compiler of the plugin (the compiler of the plugin).
if(DEFINED CRUCIBLE_TOOLCHAIN_CXX)
  set(CRUCIBLE_PLUGIN_CXX "${CRUCIBLE_TOOLCHAIN_CXX}")
else()
  set(CRUCIBLE_PLUGIN_CXX "${CRUCIBLE_REAL_CXX}")
endif()
if(NOT DEFINED CRUCIBLE_PLUGIN_BUILD_CXX)
  set(CRUCIBLE_PLUGIN_BUILD_CXX "${CRUCIBLE_PLUGIN_CXX}")
endif()

# The flags that build the plugin.  GCC is built without RTTI, and the plugin
# loads into cc1plus, so it finds the libstdc++ of the compiler that builds it
# through an rpath.  The plugin headers are those of the compiler of the plugin.
execute_process(
  COMMAND "${CRUCIBLE_PLUGIN_CXX}" -print-file-name=plugin
  OUTPUT_VARIABLE _crucible_quarantine_gcc_plugin_dir
  OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(
  COMMAND "${CRUCIBLE_PLUGIN_BUILD_CXX}" -print-file-name=libstdc++.so
  OUTPUT_VARIABLE _crucible_quarantine_libstdcxx
  OUTPUT_STRIP_TRAILING_WHITESPACE)
get_filename_component(_crucible_quarantine_library_dir "${_crucible_quarantine_libstdcxx}" DIRECTORY)
set(CRUCIBLE_QUARANTINE_COMPILE_FLAGS
  -std=gnu++17 -fno-rtti -fPIC -O2 -g -Wall -Wextra -Werror
  -isystem "${_crucible_quarantine_gcc_plugin_dir}/include")
set(CRUCIBLE_QUARANTINE_LINK_FLAGS -fno-rtti -shared "-Wl,-rpath,${_crucible_quarantine_library_dir}")

crucible_script_test(NAME quarantine_stamps_self_test
  COMMAND "${CRUCIBLE_PYTHON3}" "${CRUCIBLE_GUARD}" selftest loop.stamps)
crucible_script_test(NAME quarantine_plugin_key_self_test
  COMMAND "${CMAKE_COMMAND}" "-DWORK=${CMAKE_BINARY_DIR}" -P "${CMAKE_CURRENT_LIST_DIR}/PluginKeySelfTest.cmake")
set_tests_properties(quarantine_stamps_self_test quarantine_plugin_key_self_test PROPERTIES LABELS "ci_guard")

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  message(FATAL_ERROR "The quarantine rule and the contract rule of the tree load a GCC plugin, and the compiler is "
    "${CMAKE_CXX_COMPILER_ID}. Configure with GCC 16 (cmake/Toolchain-gcc16.cmake).")
endif()
if(NOT EXISTS "${_crucible_quarantine_gcc_plugin_dir}/include/gcc-plugin.h")
  message(FATAL_ERROR "The quarantine rule and the contract rule of the tree load a GCC plugin, and "
    "'${CRUCIBLE_PLUGIN_CXX} -print-file-name=plugin' gave '${_crucible_quarantine_gcc_plugin_dir}', which holds no "
    "include/gcc-plugin.h. Use a compiler with plugin support: python3 utils/bin/setup gcc PREFIX builds one.")
endif()

# A plugin must match the cc1plus that loads it, so the compiler is part of
# the key that decides whether a plugin is current.  When ccache is the
# launcher, cmake/Ccache.cmake hashed the same driver and the same cc1plus in
# this configure run, and a hash of the 400 MB cc1plus costs about one second.
execute_process(
  COMMAND "${CRUCIBLE_PLUGIN_CXX}" -print-prog-name=cc1plus
  OUTPUT_VARIABLE _crucible_quarantine_cc1plus
  OUTPUT_STRIP_TRAILING_WHITESPACE)
set(_crucible_quarantine_out "${CMAKE_BINARY_DIR}/quarantine")
if(DEFINED CRUCIBLE_DRIVER_SHA256 AND NOT DEFINED CACHE{CRUCIBLE_DRIVER_SHA256}
   AND CRUCIBLE_REAL_CXX STREQUAL CRUCIBLE_PLUGIN_CXX)
  set(_crucible_quarantine_driver_hash "${CRUCIBLE_DRIVER_SHA256}")
else()
  file(SHA256 "${CRUCIBLE_PLUGIN_CXX}" _crucible_quarantine_driver_hash)
endif()
set(_crucible_quarantine_compiler_key
  "${_crucible_quarantine_driver_hash} ${CRUCIBLE_QUARANTINE_COMPILE_FLAGS} ${CRUCIBLE_QUARANTINE_LINK_FLAGS}")
if(NOT CRUCIBLE_PLUGIN_BUILD_CXX STREQUAL CRUCIBLE_PLUGIN_CXX)
  file(SHA256 "${CRUCIBLE_PLUGIN_BUILD_CXX}" _crucible_quarantine_build_driver_hash)
  string(APPEND _crucible_quarantine_compiler_key " build=${_crucible_quarantine_build_driver_hash}")
endif()
if(EXISTS "${_crucible_quarantine_cc1plus}")
  if(DEFINED CRUCIBLE_CC1PLUS_SHA256 AND NOT DEFINED CACHE{CRUCIBLE_CC1PLUS_SHA256}
     AND CRUCIBLE_CC1PLUS STREQUAL _crucible_quarantine_cc1plus)
    set(_crucible_quarantine_cc1plus_hash "${CRUCIBLE_CC1PLUS_SHA256}")
  else()
    file(SHA256 "${_crucible_quarantine_cc1plus}" _crucible_quarantine_cc1plus_hash)
  endif()
  string(APPEND _crucible_quarantine_compiler_key " ${_crucible_quarantine_cc1plus_hash}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_crucible_quarantine_cc1plus}")
endif()

# The plugin builds when it is not current (the key of the plugin).  Each unit compiles in the directory
# of the sources, which the compile maps to `.`, so the plugin bytes hold no
# path of the work tree, and two work trees build the same bytes.  The result
# store of the negative fixtures keys these bytes (utils/assay/loop/fixture/store.py).
# The key names the map with no path, so the key and the stamp stay the same
# in each work tree.  The units compile at the same time, at most
# CRUCIBLE_COMPILE_POOL_DEPTH units in one batch: execute_process runs the
# commands of one batch as one pipeline, and no compiler reads its input or
# writes its output.
set(_crucible_quarantine_launcher "")
if(NOT DEFINED CRUCIBLE_QUARANTINE_CCACHE AND DEFINED CRUCIBLE_CCACHE)
  set(CRUCIBLE_QUARANTINE_CCACHE "${CRUCIBLE_CCACHE}")
endif()
if(CRUCIBLE_QUARANTINE_CCACHE AND DEFINED _crucible_quarantine_cc1plus_hash
   AND CRUCIBLE_PLUGIN_BUILD_CXX STREQUAL CRUCIBLE_PLUGIN_CXX)
  set(_crucible_quarantine_launcher "${CRUCIBLE_QUARANTINE_CCACHE}"
      "compiler_check=string:${_crucible_quarantine_driver_hash}-${_crucible_quarantine_cc1plus_hash}"
      "base_dir=${CMAKE_CURRENT_LIST_DIR}" "namespace=quarantine-plugin")
endif()
set(_crucible_quarantine_key "")
foreach(_crucible_quarantine_source IN LISTS CRUCIBLE_QUARANTINE_SOURCES)
  file(SHA256 "${_crucible_quarantine_source}" _crucible_quarantine_source_hash)
  get_filename_component(_crucible_quarantine_source_name "${_crucible_quarantine_source}" NAME)
  string(APPEND _crucible_quarantine_key "${_crucible_quarantine_source_name}=${_crucible_quarantine_source_hash} ")
endforeach()
string(APPEND _crucible_quarantine_key "${_crucible_quarantine_compiler_key} -ffile-prefix-map=SOURCE_DIRECTORY=.")
set(CRUCIBLE_QUARANTINE_PLUGIN "${_crucible_quarantine_out}/crucible_quarantine.so")
set(_crucible_quarantine_kinds "${_crucible_quarantine_out}/kinds.txt")
crucible_quarantine_plugin_is_current(_crucible_quarantine_is_current "${CRUCIBLE_QUARANTINE_PLUGIN}"
  "${_crucible_quarantine_key}")
unset(_crucible_quarantine_build_start)
if(NOT _crucible_quarantine_is_current)
  string(TIMESTAMP _crucible_quarantine_build_start "%s.%f" UTC)
  file(REMOVE "${CRUCIBLE_QUARANTINE_PLUGIN}.key")
  set(_crucible_quarantine_objects_dir "${_crucible_quarantine_out}/plugin-objects")
  file(REMOVE_RECURSE "${_crucible_quarantine_objects_dir}")
  file(MAKE_DIRECTORY "${_crucible_quarantine_objects_dir}")
  set(_crucible_quarantine_objects "")
  set(_crucible_quarantine_pending "${_crucible_quarantine_units}")
  while(_crucible_quarantine_pending)
    set(_crucible_quarantine_compiles "")
    set(_crucible_quarantine_batch 0)
    while(_crucible_quarantine_pending AND _crucible_quarantine_batch LESS CRUCIBLE_COMPILE_POOL_DEPTH)
      list(POP_FRONT _crucible_quarantine_pending _crucible_quarantine_unit)
      math(EXPR _crucible_quarantine_batch "${_crucible_quarantine_batch} + 1")
      set(_crucible_quarantine_object "${_crucible_quarantine_objects_dir}/${_crucible_quarantine_unit}.o")
      list(APPEND _crucible_quarantine_objects "${_crucible_quarantine_object}")
      list(APPEND _crucible_quarantine_compiles
        COMMAND ${_crucible_quarantine_launcher} "${CRUCIBLE_PLUGIN_BUILD_CXX}" ${CRUCIBLE_QUARANTINE_COMPILE_FLAGS}
                "-ffile-prefix-map=${CMAKE_CURRENT_LIST_DIR}=." -c -o "${_crucible_quarantine_object}"
                "${_crucible_quarantine_unit}.cpp")
    endwhile()
    execute_process(${_crucible_quarantine_compiles}
      WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
      RESULTS_VARIABLE _crucible_quarantine_results
      ERROR_VARIABLE _crucible_quarantine_error)
    foreach(_crucible_quarantine_result IN LISTS _crucible_quarantine_results)
      if(NOT _crucible_quarantine_result EQUAL 0)
        message(FATAL_ERROR "The quarantine plugin did not build:\n${_crucible_quarantine_error}")
      endif()
    endforeach()
  endwhile()
  execute_process(
    COMMAND "${CRUCIBLE_PLUGIN_BUILD_CXX}" ${CRUCIBLE_QUARANTINE_LINK_FLAGS} -o "${CRUCIBLE_QUARANTINE_PLUGIN}"
            ${_crucible_quarantine_objects}
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    RESULT_VARIABLE _crucible_quarantine_result
    ERROR_VARIABLE _crucible_quarantine_error)
  if(NOT _crucible_quarantine_result EQUAL 0)
    message(FATAL_ERROR "The quarantine plugin did not link:\n${_crucible_quarantine_error}")
  endif()
  file(REMOVE_RECURSE "${_crucible_quarantine_objects_dir}")
  file(REMOVE "${_crucible_quarantine_kinds}")
  crucible_quarantine_write_plugin_key("${CRUCIBLE_QUARANTINE_PLUGIN}" "${_crucible_quarantine_key}")
endif()

# The kinds of each rule (the kinds).
if(NOT EXISTS "${_crucible_quarantine_kinds}")
  execute_process(
    COMMAND "${CRUCIBLE_PLUGIN_CXX}" -fsyntax-only -x c++ /dev/null "-fplugin=${CRUCIBLE_QUARANTINE_PLUGIN}"
            "-fplugin-arg-crucible_quarantine-kinds=${_crucible_quarantine_kinds}"
    RESULT_VARIABLE _crucible_quarantine_result
    ERROR_VARIABLE _crucible_quarantine_error)
  if(NOT _crucible_quarantine_result EQUAL 0 OR NOT EXISTS "${_crucible_quarantine_kinds}")
    message(FATAL_ERROR "cc1plus did not load the quarantine plugin ${CRUCIBLE_QUARANTINE_PLUGIN}, or the plugin did "
      "not write ${_crucible_quarantine_kinds}:\n${_crucible_quarantine_error}")
  endif()
endif()

# The time of the plugin build (the time of the build).
if(DEFINED _crucible_quarantine_build_start)
  string(TIMESTAMP _crucible_quarantine_build_end "%s.%f" UTC)
  file(WRITE "${_crucible_quarantine_out}/plugin-build-time.txt"
    "${_crucible_quarantine_build_start} ${_crucible_quarantine_build_end}\n")
endif()

# The facts, the enforce rows and the mode stamps of the rule table.
execute_process(
  COMMAND "${CRUCIBLE_PYTHON3}" "${CRUCIBLE_LOOP}" stamps
          --root "${CMAKE_SOURCE_DIR}" --rules "${CRUCIBLE_RULE_TABLE}" --out "${_crucible_quarantine_out}"
          --build "${CMAKE_BINARY_DIR}"
  RESULT_VARIABLE _crucible_quarantine_result
  ERROR_VARIABLE _crucible_quarantine_error)
if(NOT _crucible_quarantine_result EQUAL 0)
  message(FATAL_ERROR "The quarantine stamps were not written:\n${_crucible_quarantine_error}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${CRUCIBLE_QUARANTINE_SOURCES} "${CRUCIBLE_RULE_TABLE}"
  "${CRUCIBLE_LOOP}" "${_crucible_quarantine_utils}/assay/loop/stamps.py"
  "${_crucible_quarantine_utils}/assay/core/ruletable.py" "${_crucible_quarantine_utils}/assay/core/rows.py"
  "${_crucible_quarantine_utils}/assay/core/paths.py" "${_crucible_quarantine_utils}/assay/core/kinds.py")
# The ledgers of the rules with counted lines, which counted.txt names (the
# counted lines of plugin.cpp).  A change of one writes the mode stamps again.
file(STRINGS "${_crucible_quarantine_out}/counted.txt" _crucible_quarantine_counted_ledgers)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_crucible_quarantine_counted_ledgers})

# The threshold of the rule padded-list (the inputs of a compile).
include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/Guards.cmake")
crucible_rule_limit(padded-list _crucible_quarantine_padded_limit)

# The list of the headers of include/ that cannot compile alone.  No unit is
# the sentinel of such a header, so the family home reads it in each unit that
# includes it (the sentinel of plugin.h).  A project that is not the tree has
# no such list, and its compiles get no argument not-standalone.
if(NOT DEFINED CRUCIBLE_NOT_STANDALONE_LIST AND EXISTS "${CMAKE_SOURCE_DIR}/test/layer/crucible-not-standalone.txt")
  set(CRUCIBLE_NOT_STANDALONE_LIST "${CMAKE_SOURCE_DIR}/test/layer/crucible-not-standalone.txt")
endif()
set(_crucible_quarantine_not_standalone_hash "")
if(DEFINED CRUCIBLE_NOT_STANDALONE_LIST)
  file(SHA256 "${CRUCIBLE_NOT_STANDALONE_LIST}" _crucible_quarantine_not_standalone_hash)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CRUCIBLE_NOT_STANDALONE_LIST}")
endif()

string(TOLOWER "${CRUCIBLE_QUARANTINE_MODE}" _crucible_quarantine_mode)
file(SHA256 "${_crucible_quarantine_out}/table.txt" _crucible_quarantine_table_hash)
set(_crucible_quarantine_stamp_input "${_crucible_quarantine_key} ${_crucible_quarantine_mode}")
string(APPEND _crucible_quarantine_stamp_input " ${_crucible_quarantine_table_hash}"
  " padded-list-limit=${_crucible_quarantine_padded_limit} ${_crucible_quarantine_not_standalone_hash}")
string(SHA256 _crucible_quarantine_stamp "${_crucible_quarantine_stamp_input}")
string(SUBSTRING "${_crucible_quarantine_stamp}" 0 16 _crucible_quarantine_stamp)
set(_crucible_quarantine_argument "-fplugin-arg-crucible_quarantine")
# The families declaration property and expression shape read a base header
# only in the sentinel unit of that header, and the family home reads the
# gates of each header of include/ only there (the sentinel of plugin.h).
# test/layer/CMakeLists.txt gives each sentinel unit this argument with the
# path of its header under the root.  The path is relative to the source
# root, so each work tree gives ccache one text.
set(CRUCIBLE_QUARANTINE_SENTINEL_ARGUMENT "${_crucible_quarantine_argument}-sentinel")
# CRUCIBLE_QUARANTINE_ACTIVE makes the region macros of
# include/foundation/Quarantine.h expand to the pragmas of the plugin.
set(_crucible_quarantine_flags
  "-DCRUCIBLE_QUARANTINE_ACTIVE"
  "-fplugin=${CRUCIBLE_QUARANTINE_PLUGIN}"
  "${_crucible_quarantine_argument}-root=${CMAKE_SOURCE_DIR}"
  "${_crucible_quarantine_argument}-build=${CMAKE_BINARY_DIR}"
  "${_crucible_quarantine_argument}-rules=${_crucible_quarantine_out}/table.txt"
  "${_crucible_quarantine_argument}-stamps=${_crucible_quarantine_out}"
  "${_crucible_quarantine_argument}-mode=${_crucible_quarantine_mode}"
  "${_crucible_quarantine_argument}-stamp=${_crucible_quarantine_stamp}"
  "${_crucible_quarantine_argument}-padded-list-limit=${_crucible_quarantine_padded_limit}"
  "${_crucible_quarantine_argument}-library-records=on"
  "${_crucible_quarantine_argument}-must-consume=on"
  "${_crucible_quarantine_argument}-linear-shapes=on"
  "${_crucible_quarantine_argument}-specialization-home=on"
  "${_crucible_quarantine_argument}-base-namespace=on"
  "${_crucible_quarantine_argument}-fresh-brand=on"
  "${_crucible_quarantine_argument}-open-field=on"
  "${_crucible_quarantine_argument}-definition-home=on"
  "${_crucible_quarantine_argument}-narrowing-cast=on"
  "${_crucible_quarantine_argument}-abi-boundary=on")
if(DEFINED CRUCIBLE_NOT_STANDALONE_LIST)
  list(APPEND _crucible_quarantine_flags "${_crucible_quarantine_argument}-not-standalone=${CRUCIBLE_NOT_STANDALONE_LIST}")
endif()

crucible_launcher_is_ccache("${CMAKE_CXX_COMPILER_LAUNCHER}" _crucible_quarantine_launcher_is_ccache)
if(_crucible_quarantine_launcher_is_ccache)
  # ccache hashes the plugin path and the paths of the plugin arguments as
  # text, and each work tree has its own.  The stamp stays in the hash.  It
  # holds the hash of table.txt and of the list of the argument
  # not-standalone.
  list(APPEND CMAKE_CXX_COMPILER_LAUNCHER
    "ignore_options=-fplugin=* ${_crucible_quarantine_argument}-root=* ${_crucible_quarantine_argument}-build=* ${_crucible_quarantine_argument}-rules=* ${_crucible_quarantine_argument}-stamps=* ${_crucible_quarantine_argument}-not-standalone=*")
endif()
# One expression holds the whole list, because CMake evaluates each expression
# again for each target.
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:${_crucible_quarantine_flags}>")

# The refresh of the fact files.
set(CRUCIBLE_QUARANTINE_REFRESH "${_crucible_quarantine_out}/refresh.stamp")
add_custom_command(OUTPUT "${CRUCIBLE_QUARANTINE_REFRESH}"
  COMMAND "${CRUCIBLE_PYTHON3}" "${CRUCIBLE_LOOP}" stamps
          --root "${CMAKE_SOURCE_DIR}" --rules "${CRUCIBLE_RULE_TABLE}" --out "${_crucible_quarantine_out}"
          --build "${CMAKE_BINARY_DIR}" --refresh
          --depfile "${CRUCIBLE_QUARANTINE_REFRESH}.d" --stamp "${CRUCIBLE_QUARANTINE_REFRESH}"
  DEPFILE "${CRUCIBLE_QUARANTINE_REFRESH}.d"
  COMMENT "Write the fact files of the changed source files"
  VERBATIM)
add_custom_target(quarantine_stamps DEPENDS "${CRUCIBLE_QUARANTINE_REFRESH}")

# Give each target with a compile the refresh as an order-only input.  Complexity: linear in the directories and the
# targets.
function(crucible_quarantine_order_targets)
  set(directories "${CMAKE_SOURCE_DIR}")
  while(directories)
    list(POP_FRONT directories directory)
    get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    list(APPEND directories ${children})
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS targets)
      get_target_property(type ${target} TYPE)
      if(type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
        add_dependencies(${target} quarantine_stamps)
      endif()
    endforeach()
  endwhile()
endfunction()

cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL crucible_quarantine_order_targets)
message(STATUS "CRUCIBLE_QUARANTINE_MODE=${CRUCIBLE_QUARANTINE_MODE}: plugin ${CRUCIBLE_QUARANTINE_PLUGIN} (stamp "
  "${_crucible_quarantine_stamp})")
