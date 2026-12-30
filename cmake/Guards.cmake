# cmake/Guards.cmake — read a limit of the build from the registry, and register the tests of the meta rules, of
# the elf rules, of the plugin rules, of the tsast rules and of the build rules.
#
# utils/registry.txt is the registry of the rules of the utils system.  A measured rule row is
#
#     rule ID engine=ENGINE scope=SCOPE ledger=POLICY limit=N unit=UNIT ... doc=REF | MEASURES | ACTION
#
# utils/assay/core/registry.py is the reader of the registry for the Python modules.  The build reads
# the limit of a rule that GCC enforces, such as -fconstexpr-ops-limit, here.  The quarantine plugin
# gets the limit of the rule padded-list in the same way (utils/tools/quarantine/Quarantine.cmake),
# and that file includes this file before the root CMakeLists.txt does.

include_guard(GLOBAL)

set(CRUCIBLE_REGISTRY "${CMAKE_CURRENT_LIST_DIR}/../utils/registry.txt")
cmake_path(NORMAL_PATH CRUCIBLE_REGISTRY)

# crucible_rule_rows(<regex> <out-var>)
#
# Set <out-var> to the rows of the registry that match <regex>, and make the calling directory
# configure again when the registry changes.
function(crucible_rule_rows regex out_var)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CRUCIBLE_REGISTRY}")
  file(STRINGS "${CRUCIBLE_REGISTRY}" rows REGEX "${regex}" ENCODING UTF-8)
  set(${out_var} "${rows}" PARENT_SCOPE)
endfunction()

# crucible_rule_limit(<rule> <out-var>)
#
# Set <out-var> to the limit of the measured rule <rule>, which must be a whole number.  A missing row
# and a limit that is not a whole number stop the configure.
function(crucible_rule_limit rule out_var)
  crucible_rule_rows("^rule[ \t]+${rule}[ \t]" rows)
  list(LENGTH rows row_count)
  if(NOT row_count EQUAL 1)
    message(FATAL_ERROR "utils/registry.txt: the registry holds ${row_count} rows of the rule ${rule}, and the build "
                        "needs one measured rule row with the field limit=N.")
  endif()
  string(REGEX MATCH "[ \t]limit=([^ \t|]*)" match "${rows}")
  set(limit "${CMAKE_MATCH_1}")
  if(NOT limit MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "utils/registry.txt: the limit `${limit}` of the rule ${rule} is not a whole number.")
  endif()
  set(${out_var} "${limit}" PARENT_SCOPE)
endfunction()

# crucible_meta_rule_tests(<warnings-dir> [TREES <rule>...])
#
# Register two tests for each rule of the engine meta: guard_ID runs the rule on the tree, and
# guard_ID_witness runs it on each plant and control of utils/plants/ID/.  The rule registry
# reads the tests of this build directory, so each rule gets --build-dir.  A rule that does not apply
# to the tree exits 77, and ctest shows a skip.  The guard_ID of
# each rule of TREES reads the parse trees of the tree, so it requires the fixture tsast_trees.  The rule
# registry refuses a rule that reads the trees and is not in TREES.  Each guard_ID reads all the files of
# its rule in one test.
function(crucible_meta_rule_tests warnings_dir)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "TREES")
  if(arg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "crucible_meta_rule_tests: the words ${arg_UNPARSED_ARGUMENTS} are not part of TREES.  "
                        "Give the rules that read the parse trees after the word TREES.")
  endif()
  crucible_rule_rows("^rule[ \t]+[a-z0-9-]+[ \t]+(.*[ \t])?engine=meta[ \t]" rows)
  list(LENGTH rows row_count)
  if(row_count EQUAL 0)
    message(FATAL_ERROR "utils/registry.txt: the registry holds no rule of the engine meta, and the build registers "
                        "the tests of those rules.  Make sure that each meta rule row has the field engine=meta.")
  endif()
  set(meta_rules "")
  foreach(row IN LISTS rows)
    string(REGEX MATCH "^rule[ \t]+([a-z0-9-]+)" match "${row}")
    set(rule "${CMAKE_MATCH_1}")
    list(APPEND meta_rules "${rule}")
    string(REPLACE "-" "_" test_name "guard_${rule}")
    crucible_script_test(NAME ${test_name}
      COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard check --rule ${rule} --build-dir ${CMAKE_BINARY_DIR}
              --warnings-dir ${warnings_dir})
    crucible_script_test(NAME ${test_name}_witness
      COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard witness --rule ${rule})
    set_tests_properties(${test_name} ${test_name}_witness PROPERTIES LABELS "ci_guard;meta" SKIP_RETURN_CODE 77)
    if(rule IN_LIST arg_TREES)
      set_tests_properties(${test_name} PROPERTIES FIXTURES_REQUIRED tsast_trees)
    endif()
  endforeach()
  foreach(rule IN LISTS arg_TREES)
    if(NOT rule IN_LIST meta_rules)
      message(FATAL_ERROR "crucible_meta_rule_tests: the rule ${rule} of TREES is no rule of the engine meta "
                          "in utils/registry.txt.  Remove it, or correct its name.")
    endif()
  endforeach()
endfunction()

# crucible_elf_rule_tests(<warnings-dir> [TREES <rule>...])
#
# Register the tests of each rule of the engine elf that has a module of its own: a row with no field
# legacy.  guard_ID runs the rule on the objects and the compile database of this build directory, and
# guard_ID_witness builds each plant and control of utils/plants/ID/ with the compiler of this build
# (assay.guard.engines.elf.runner, the plants).  A rule of the engine can read the parse trees, as the
# census of the rule codegen-shapes does.  The guard_ID of each rule of TREES requires the fixture
# tsast_trees, and no other test waits for the fill.  The rule registry refuses a rule that reads
# the trees and is not in TREES, and a rule of TREES that reads no tree.  Exit 77 is a skip: the rule does
# not apply, for example on a host of another architecture.
function(crucible_elf_rule_tests warnings_dir)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "TREES")
  crucible_rule_rows("^rule[ \t]+[a-z0-9-]+[ \t]+(.*[ \t])?engine=elf[ \t]" rows)
  set(elf_rules "")
  foreach(row IN LISTS rows)
    if(row MATCHES "[ \t]legacy=")
      continue()
    endif()
    string(REGEX MATCH "^rule[ \t]+([a-z0-9-]+)" match "${row}")
    set(rule "${CMAKE_MATCH_1}")
    list(APPEND elf_rules "${rule}")
    string(REPLACE "-" "_" test_name "guard_${rule}")
    crucible_script_test(NAME ${test_name}
      COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard check --rule ${rule} --build-dir ${CMAKE_BINARY_DIR}
              --warnings-dir ${warnings_dir})
    crucible_script_test(NAME ${test_name}_witness
      COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard witness --rule ${rule})
    set_tests_properties(${test_name} ${test_name}_witness PROPERTIES LABELS "ci_guard;elf" SKIP_RETURN_CODE 77)
    if(rule IN_LIST arg_TREES)
      set_tests_properties(${test_name} PROPERTIES FIXTURES_REQUIRED tsast_trees)
    endif()
    set_tests_properties(${test_name}_witness PROPERTIES ENVIRONMENT "ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX}")
  endforeach()
  foreach(rule IN LISTS arg_TREES)
    if(NOT rule IN_LIST elf_rules)
      message(FATAL_ERROR "crucible_elf_rule_tests: the rule ${rule} of TREES is no rule of the engine elf with a "
                          "module in utils/registry.txt.  Remove it from TREES, or correct its name.")
    endif()
  endforeach()
endfunction()

# crucible_plugin_rule_tests([<rule> <parts>]...)
#
# Register the witness of each rule of the engine plugin.  guard_ID_witness compiles each plant and each control of
# utils/plants/ID/ with the quarantine plugin that this configure builds (assay.guard.engines.plugin.witness).  The
# test guard_plugin runs the rules of the engine on the objects of the build.  A rule with the field held-by has no
# witness of its own.  A rule with the field legacy gets a witness only when utils/plants/ID/ exists, as `guard witness
# --engine plugin` selects it.  The cost of one test is thus the cost of the plants of one rule, and ctest runs the
# witnesses of different rules at the same time.  At most 32 compilers of one test run at one time, and the test asks
# ctest for 32 processors, so ctest -j counts each compiler of the test.
#
# Each pair <rule> <parts> gives a rule whose plants cost too much for one test.  Its witness runs in <parts> parts,
# guard_ID_witness_K for K from 1.  The rule registry refuses a part with no test.
function(crucible_plugin_rule_tests)
  set(jobs 32)
  set(split_rules ${ARGN})
  crucible_rule_rows("^rule[ \t]+[a-z0-9-]+[ \t]+(.*[ \t])?engine=plugin[ \t]" rows)
  foreach(row IN LISTS rows)
    string(REGEX MATCH "^rule[ \t]+([a-z0-9-]+)" match "${row}")
    set(rule "${CMAKE_MATCH_1}")
    if(row MATCHES "[ \t]held-by=" OR (row MATCHES "[ \t]legacy=" AND NOT IS_DIRECTORY
                                        "${CMAKE_SOURCE_DIR}/utils/plants/${rule}"))
      continue()
    endif()
    string(REPLACE "-" "_" test_name "guard_${rule}_witness")
    set(witness python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard witness --rule ${rule} --cxx ${CRUCIBLE_PLUGIN_CXX}
                --plugin ${CRUCIBLE_QUARANTINE_PLUGIN} --build-dir ${CMAKE_BINARY_DIR} --jobs ${jobs})
    list(FIND split_rules "${rule}" place)
    if(place EQUAL -1)
      crucible_script_test(NAME ${test_name} COMMAND ${witness})
      set(names ${test_name})
    else()
      math(EXPR place "${place} + 1")
      list(GET split_rules ${place} parts)
      set(names)
      foreach(part RANGE 1 ${parts})
        crucible_script_test(NAME ${test_name}_${part} COMMAND ${witness} --part ${part}/${parts})
        list(APPEND names ${test_name}_${part})
      endforeach()
    endif()
    set_tests_properties(${names} PROPERTIES LABELS "ci_guard;plugin" PROCESSORS ${jobs})
  endforeach()
endfunction()

# crucible_tsast_rule_tests(<warnings-dir> <parts>)
#
# Register the tests of each rule of the engine tsast that has a module of its own: a row with no field
# legacy.  guard_ID runs the rule on the tree, and guard_ID_witness runs it on each plant and control of
# utils/plants/ID/.  The rule parse-clean fills the tree cache, so it runs in <parts> parts,
# guard_parse_clean_K for K from 1, and these tests are the setup of the fixture tsast_trees.  The rule registry
# refuses a part with no test (the parts of a rule of assay.guard.engines.meta.registry_tests).  Each
# other guard_ID requires the fixture, so it starts on a full tree cache.  A witness copies each plant
# to a scratch repository and parses only the plant (assay.guard.engines.tsast.runner), so it does not
# wait for the fill.  Exit 77 is a skip: the rule does not apply, for example because the pinned kit is
# not installed (`python3 utils/bin/setup install tree-sitter`).
function(crucible_tsast_rule_tests warnings_dir parts)
  crucible_rule_rows("^rule[ \t]+[a-z0-9-]+[ \t]+(.*[ \t])?engine=tsast[ \t]" rows)
  foreach(row IN LISTS rows)
    if(row MATCHES "[ \t]legacy=")
      continue()
    endif()
    string(REGEX MATCH "^rule[ \t]+([a-z0-9-]+)" match "${row}")
    set(rule "${CMAKE_MATCH_1}")
    string(REPLACE "-" "_" test_name "guard_${rule}")
    if(rule STREQUAL "parse-clean")
      foreach(part RANGE 1 ${parts})
        crucible_script_test(NAME ${test_name}_${part}
          COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard check --rule ${rule} --part ${part}/${parts}
                  --build-dir ${CMAKE_BINARY_DIR} --warnings-dir ${warnings_dir})
        set_tests_properties(${test_name}_${part} PROPERTIES
          LABELS "ci_guard;tsast" FIXTURES_SETUP tsast_trees SKIP_RETURN_CODE 77)
      endforeach()
    else()
      crucible_script_test(NAME ${test_name}
        COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard check --rule ${rule} --build-dir ${CMAKE_BINARY_DIR}
                --warnings-dir ${warnings_dir})
      set_tests_properties(${test_name} PROPERTIES
        LABELS "ci_guard;tsast" FIXTURES_REQUIRED tsast_trees SKIP_RETURN_CODE 77)
    endif()
    crucible_script_test(NAME ${test_name}_witness
      COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard witness --rule ${rule})
    set_tests_properties(${test_name}_witness PROPERTIES LABELS "ci_guard;tsast" SKIP_RETURN_CODE 77)
  endforeach()
endfunction()

# crucible_build_rule_tests(<warnings-dir> [NO_CHECK <rule>...])
#
# Register the tests of each rule of the engine build with no field legacy.  guard_ID runs the rule on this build
# directory, and guard_ID_witness runs it on each plant and control of utils/plants/ID/.  A rule of NO_CHECK gets
# only its witness, because a ctest test cannot run that rule on the tree that runs the test.  A measured rule with
# the field held-by gets only its witness too, because its holder judges it and it has no run of its own.  Its
# witness runs the judge of the holder on each plant.  The witness gets the patched compiler, the cmake and the
# ninja of the build (ASSAY_TEST_CXX, ASSAY_TEST_CMAKE and ASSAY_TEST_NINJA), because some plants compile a planted
# unit or configure a planted project.  The tests do not require the fixture tsast_trees.  test/CMakeLists.txt
# gives the fixture to the test of each build rule that reads the parse trees.  Exit 77 is a skip: the rule does
# not apply to the build.
function(crucible_build_rule_tests warnings_dir)
  cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "NO_CHECK")
  crucible_rule_rows("^rule[ \t]+[a-z0-9-]+[ \t]+(.*[ \t])?engine=build[ \t]" rows)
  foreach(row IN LISTS rows)
    if(row MATCHES "[ \t]legacy=")
      continue()
    endif()
    string(REGEX MATCH "^rule[ \t]+([a-z0-9-]+)" match "${row}")
    set(rule "${CMAKE_MATCH_1}")
    string(REPLACE "-" "_" test_name "guard_${rule}")
    if(NOT rule IN_LIST arg_NO_CHECK AND NOT row MATCHES "[ \t]held-by=")
      crucible_script_test(NAME ${test_name}
        COMMAND python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard check --rule ${rule} --build-dir ${CMAKE_BINARY_DIR}
                --warnings-dir ${warnings_dir})
      set_tests_properties(${test_name} PROPERTIES LABELS "ci_guard;build" SKIP_RETURN_CODE 77)
    endif()
    crucible_script_test(NAME ${test_name}_witness
      COMMAND ${CMAKE_COMMAND} -E env ASSAY_TEST_CXX=${CRUCIBLE_REAL_CXX} ASSAY_TEST_CMAKE=${CMAKE_COMMAND}
              ASSAY_TEST_NINJA=${CMAKE_MAKE_PROGRAM}
              python3 ${CMAKE_SOURCE_DIR}/utils/bin/guard witness --rule ${rule})
    set_tests_properties(${test_name}_witness PROPERTIES LABELS "ci_guard;build" SKIP_RETURN_CODE 77)
  endforeach()
endfunction()
