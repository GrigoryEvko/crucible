# The layer rule, enforced by the compiler.
#
# foundation names only foundation and std, and fixy names only foundation,
# fixy and std.  The rule layer-boundary of the quarantine plugin and the rule
# layer-residual of the parse tree hold that rule.  This directory makes the
# compiler hold it too: a header that
# includes or names a higher layer does not compile, whatever the spelling.
#
# Each layer gets its own include root in the build tree.  The root holds a
# symbolic link to the real include directory of each layer that the layer
# may name, so nothing is copied.  One sentinel translation unit per public
# header includes that header, alone, against the root of its layer.  An
# include of a higher layer then does not resolve, and a name of a higher
# layer then has no declaration to find.  The sentinels also prove that each
# header compiles alone.  Each build with CRUCIBLE_EACH_LAYER_UNIT compiles
# them, so a break stops the build and not only a test.
#
# Most headers give each configuration the same text.  Two flag sets of the
# landing gate compile each unit of this directory: the presets default and
# bench-fuzz with AddressSanitizer, and release-v3.  The presets release,
# tsan and ubsan-strict turn CRUCIBLE_EACH_LAYER_UNIT off.  Such a build
# compiles in `all` only the sentinel of each header with a preprocessor
# conditional in its text or in the text of its check file
# (cmake/ConditionalFiles.cmake), because an arm of that text can be for that
# build only.  The target layer_rest holds each other sentinel and each walk
# unit of such a build.  The nightly entry builds layer_rest in each build of
# objects (assay.loop.entry), so a warning of one flag set still shows there.
# In a build with CRUCIBLE_EACH_LAYER_UNIT, layer_rest holds nothing.
# The rule does not see a header with no conditional that includes a header
# with one, whose checks can then differ in tsan or in ubsan-strict.  The
# sentinel of the included header compiles there, and layer_rest covers the
# other one in the nightly entry.
#
# The crucible layer can name each layer, so its sentinels compile against
# the full include root.  A crucible header that cannot compile alone has a
# row in crucible-not-standalone.txt, `header | reason`, and no sentinel.
# The rule header-standalone compiles each listed header alone and fails
# when one compiles, so the list can only become shorter.  A reason has no
# semicolon, because CMake reads a semicolon as a list separator.
#
# The check file of a header is the sentinel of that header.
# checks/<layer>/<path>.cpp holds the self-test namespaces and the
# namespace-scope static_asserts of include/<layer>/<path>.h, and its first
# line of code includes that header.  One translation unit evaluates those
# checks one time, and an includer of the header does not evaluate them
# again.  The rule header-checks (utils/assay/guard/engines/tsast/header_checks.py)
# keeps the checks out of the headers and examines the first line of each
# check file.  This file refuses
# a check file that has no header.
#
# Each header also compiles alone in a one-line unit, with
# -fconstexpr-ops-limit at the limit of the rule
# header-constexpr-ops in utils/registry.txt.  A constant evaluation
# that runs where the header stands runs again in each translation unit that
# includes the header, so an evaluation of more operations stops the build.
# A variable template or a template that no code instantiates costs nothing
# there.  The one-line unit of a header with no check file is its sentinel.
# The one-line units of the headers with a check
# file are the objects of layer_alone_<layer>, because the checks of a check
# file can need more operations than the header.  The target layer_alone
# builds them, `all` does not, and the gate builds the target in the build of
# the preset default (assay.loop.gate, the run of a configuration).
# A row of header-constexpr-ops.txt,
# `<layer>/<path>.h | limit | reason`, gives one header a higher limit, and
# the rule header-constexpr-ops refuses a row that its header no longer
# needs.  GCC gives no warning form of the limit, so the limit is an error
# only.  The rule header-checks gives the warnings: it finds each eager
# evaluation in the parse tree.
#
# The two negative fixtures show that the sentinel fails: a foundation
# header that includes a fixy header, and a foundation header that names a
# fixy type through a declaration that it expects its includer to supply.

set(_layer_roots "${CMAKE_BINARY_DIR}/layer-roots")
set(_layer_include "${CMAKE_SOURCE_DIR}/include")
set(_layer_checks "${CMAKE_CURRENT_SOURCE_DIR}/checks")

# The layers that each layer may name, lowest first.
set(_layer_names_foundation foundation)
set(_layer_names_fixy foundation fixy)

# The crucible headers that cannot compile alone, relative to include/.
set(_not_standalone_list "${CMAKE_CURRENT_SOURCE_DIR}/crucible-not-standalone.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_not_standalone_list}")
file(STRINGS "${_not_standalone_list}" _not_standalone_rows ENCODING UTF-8)
set(_not_standalone "")
foreach(_row IN LISTS _not_standalone_rows)
  string(STRIP "${_row}" _row)
  if(_row STREQUAL "" OR _row MATCHES "^#")
    continue()
  endif()
  string(FIND "${_row}" " | " _cut)
  if(_cut EQUAL -1)
    message(FATAL_ERROR "test/layer/crucible-not-standalone.txt: the row `${_row}` has no ` | `.  A row is "
                        "`crucible/<path>.h | reason`.")
  endif()
  string(SUBSTRING "${_row}" 0 ${_cut} _header)
  math(EXPR _reason_at "${_cut} + 3")
  string(SUBSTRING "${_row}" ${_reason_at} -1 _reason)
  string(STRIP "${_header}" _header)
  string(STRIP "${_reason}" _reason)
  if(NOT _header MATCHES "^crucible/.+\\.h$" OR NOT EXISTS "${_layer_include}/${_header}")
    message(FATAL_ERROR "test/layer/crucible-not-standalone.txt: ${_header} is not a header under "
                        "include/crucible.  Remove the row.")
  endif()
  if(_reason STREQUAL "")
    message(FATAL_ERROR "test/layer/crucible-not-standalone.txt: the row of ${_header} gives no reason.  Say "
                        "why the header cannot compile alone.")
  endif()
  if(_header IN_LIST _not_standalone)
    message(FATAL_ERROR "test/layer/crucible-not-standalone.txt: ${_header} has two rows.  Remove one.")
  endif()
  list(APPEND _not_standalone "${_header}")
endforeach()

# The operation limit of a header alone: the limit of the rule
# header-constexpr-ops in utils/registry.txt (cmake/Guards.cmake).
crucible_rule_limit(header-constexpr-ops _ops_limit)

# The headers that need a higher limit, relative to include/, with the limit
# of each one.
set(_ops_list "${CMAKE_CURRENT_SOURCE_DIR}/header-constexpr-ops.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_ops_list}")
file(STRINGS "${_ops_list}" _ops_rows ENCODING UTF-8)
set(_ops_headers "")
foreach(_row IN LISTS _ops_rows)
  string(STRIP "${_row}" _row)
  if(_row STREQUAL "" OR _row MATCHES "^#")
    continue()
  endif()
  if(NOT _row MATCHES "^([^ |]+) [|] ([0-9]+) [|] (.*)$")
    message(FATAL_ERROR "test/layer/header-constexpr-ops.txt: the row `${_row}` is malformed.  A row is "
                        "`<layer>/<path>.h | limit | reason`.")
  endif()
  set(_header "${CMAKE_MATCH_1}")
  set(_limit "${CMAKE_MATCH_2}")
  string(STRIP "${CMAKE_MATCH_3}" _reason)
  if(NOT _header MATCHES "^(foundation|fixy|crucible)/.+\\.h$" OR NOT EXISTS "${_layer_include}/${_header}")
    message(FATAL_ERROR "test/layer/header-constexpr-ops.txt: ${_header} is not a header under include/.  Remove "
                        "the row.")
  endif()
  if(_header IN_LIST _not_standalone)
    message(FATAL_ERROR "test/layer/header-constexpr-ops.txt: ${_header} has a row in "
                        "test/layer/crucible-not-standalone.txt, so it has no unit that compiles it alone.  Remove "
                        "its row.")
  endif()
  if(_reason STREQUAL "")
    message(FATAL_ERROR "test/layer/header-constexpr-ops.txt: the row of ${_header} gives no reason.  Say which "
                        "evaluation needs the higher limit.")
  endif()
  if(_limit LESS_EQUAL _ops_limit)
    message(FATAL_ERROR "test/layer/header-constexpr-ops.txt: the limit ${_limit} of ${_header} is not more than "
                        "the threshold ${_ops_limit} of utils/registry.txt.  Remove the row.")
  endif()
  if(_header IN_LIST _ops_headers)
    message(FATAL_ERROR "test/layer/header-constexpr-ops.txt: ${_header} has two rows.  Remove one.")
  endif()
  list(APPEND _ops_headers "${_header}")
  set("_ops_limit_of_${_header}" "${_limit}")
endforeach()

# Each check file belongs to one header, and that header compiles alone.
file(GLOB_RECURSE _check_files CONFIGURE_DEPENDS LIST_DIRECTORIES false RELATIVE "${_layer_checks}"
     "${_layer_checks}/*")
foreach(_check IN LISTS _check_files)
  if(NOT _check MATCHES "^(foundation|fixy|crucible)/.+\\.cpp$")
    message(FATAL_ERROR "test/layer/checks/${_check}: a check file is test/layer/checks/<layer>/<path>.cpp, for "
                        "the header include/<layer>/<path>.h.  Rename the file, or move it out of test/layer/checks.")
  endif()
  string(REGEX REPLACE "\\.cpp$" ".h" _header "${_check}")
  if(NOT EXISTS "${_layer_include}/${_header}")
    message(FATAL_ERROR "test/layer/checks/${_check}: no header include/${_header} exists.  A check file belongs "
                        "to one header.  Move the check file with its header, or delete it.")
  endif()
  if(_header IN_LIST _not_standalone)
    message(FATAL_ERROR "test/layer/checks/${_check}: include/${_header} has a row in "
                        "test/layer/crucible-not-standalone.txt, so its check file cannot compile.  Make the "
                        "header compile alone, and remove its row, before you give it a check file.")
  endif()
endforeach()

# The headers that each walk unit at the foot of this file includes: each
# foundation and fixy header, and each crucible header that can add a
# member to a namespace of foundation or fixy.  `loop derive header-lists
# --write` reads the parse trees, and it writes the crucible headers into the
# fragment walk-headers.cmake as CRUCIBLE_WALK_HEADERS.  The rule
# derived-files fails when the fragment and the tree disagree.
include("${CMAKE_CURRENT_SOURCE_DIR}/walk-headers.cmake")

# The one-line units of the headers with a check file cost about 500 s of
# CPU and 4 s of wall time in a clean Debug build at -j128, so `all` does not
# build them.  The gate builds this target in the build of the preset default.
add_custom_target(layer_alone)

# The units that `all` of this build leaves out (the head comment).
option(CRUCIBLE_EACH_LAYER_UNIT
       "The target all compiles each unit of test/layer, and not only the units with a preprocessor conditional" ON)
add_custom_target(layer_rest)

# The headers and the check files with a preprocessor conditional, relative to
# the source root.  A build with CRUCIBLE_EACH_LAYER_UNIT does not read them.
# A header of crucible-not-standalone.txt has no sentinel, so it is not in the
# list.
include("${CMAKE_SOURCE_DIR}/cmake/ConditionalFiles.cmake")
set(_conditional_files "")
if(NOT CRUCIBLE_EACH_LAYER_UNIT)
  set(_layer_texts "")
  foreach(_layer foundation fixy crucible)
    file(GLOB_RECURSE _headers CONFIGURE_DEPENDS
         RELATIVE "${_layer_include}" "${_layer_include}/${_layer}/*.h")
    if(_not_standalone)
      list(REMOVE_ITEM _headers ${_not_standalone})
    endif()
    list(TRANSFORM _headers PREPEND "include/")
    list(APPEND _layer_texts ${_headers})
  endforeach()
  list(TRANSFORM _check_files PREPEND "test/layer/checks/" OUTPUT_VARIABLE _check_texts)
  list(APPEND _layer_texts ${_check_texts})
  list(SORT _layer_texts)
  crucible_conditional_files(layer_conditional_files "${CMAKE_SOURCE_DIR}" _conditional_files ${_layer_texts})
endif()

# The roster test of the product borrows (test/test_product_borrow_roster.cpp)
# reads each class of the namespace crucible by reflection.  The loop below
# writes each crucible header that compiles alone into product_headers.h, which
# that test includes.  So a new header joins the walk with no edit of the test.
set(_product_header_lines "")
set(_walk_header_lines "")
foreach(_layer foundation fixy crucible)
  if(_layer STREQUAL "crucible")
    set(_root "${_layer_include}")
  else()
    set(_root "${_layer_roots}/${_layer}")
    file(MAKE_DIRECTORY "${_root}")
    # A configure run makes a link again only when its target changes, so
    # the run writes nothing that it does not change.
    foreach(_named IN LISTS _layer_names_${_layer})
      set(_link "${_root}/${_named}")
      if(IS_SYMLINK "${_link}")
        file(READ_SYMLINK "${_link}" _link_target)
        if(_link_target STREQUAL "${_layer_include}/${_named}")
          continue()
        endif()
      endif()
      file(REMOVE "${_link}")
      file(CREATE_LINK "${_layer_include}/${_named}" "${_link}" SYMBOLIC)
    endforeach()
  endif()

  # One sentinel per public header: its check file when it has one, and a
  # generated one-line file when it has none.  Each header gets the one-line
  # file, with the operation limit of a header alone, and the one-line file
  # of a header with a check file goes to layer_alone_<layer>.  A build with no
  # CRUCIBLE_EACH_LAYER_UNIT gives the sentinel of a header with no conditional
  # to layer_rest_<layer>.
  # file(CONFIGURE) rewrites a generated file only when its text changes, so
  # a configure run does not force a rebuild.
  file(GLOB_RECURSE _headers CONFIGURE_DEPENDS
       RELATIVE "${_layer_include}" "${_layer_include}/${_layer}/*.h")
  list(SORT _headers)
  set(_sentinels "")
  set(_rest_units "")
  set(_alone_units "")
  foreach(_header IN LISTS _headers)
    if(_header IN_LIST _not_standalone)
      continue()
    endif()
    if(NOT _layer STREQUAL "crucible" OR _header IN_LIST CRUCIBLE_WALK_HEADERS)
      string(APPEND _walk_header_lines "#include <${_header}>\n")
    endif()
    if(_layer STREQUAL "crucible")
      string(APPEND _product_header_lines "#include <${_header}>\n")
    endif()
    string(MAKE_C_IDENTIFIER "${_header}" _stem)
    set(_sentinel "${CMAKE_CURRENT_BINARY_DIR}/sentinels/${_layer}/${_stem}.cpp")
    file(CONFIGURE OUTPUT "${_sentinel}" CONTENT "#include <${_header}>\n" @ONLY)
    set(_header_limit "${_ops_limit}")
    if(_header IN_LIST _ops_headers)
      set(_header_limit "${_ops_limit_of_${_header}}")
    endif()
    # A source property comes last on the compile line, so this limit wins
    # over the limit of the whole build.  The quarantine plugin reads some
    # facts of a header only in the sentinel of the header, which names the
    # header with the sentinel argument: the family declaration property reads
    # the declarations of a foundation or fixy header there, and the family
    # home reads the gates of each header there.  A crucible header is
    # quarantined, and the family declaration property reads it in each unit.
    # The one-line unit of a header with a check file goes to layer_alone and
    # does not get the argument, so each header has one sentinel unit.  A
    # header of crucible-not-standalone.txt has none, and the family home
    # reads its gates in each unit that includes it (the scope of
    # utils/tools/quarantine/home.cpp).
    set(_sentinel_options "-fconstexpr-ops-limit=${_header_limit}")
    set(_sentinel_argument "${CRUCIBLE_QUARANTINE_SENTINEL_ARGUMENT}=include/${_header}")
    string(REGEX REPLACE "\\.h$" ".cpp" _check "${_header}")
    set(_sentinel_list _sentinels)
    if(NOT CRUCIBLE_EACH_LAYER_UNIT AND NOT "include/${_header}" IN_LIST _conditional_files
       AND NOT "test/layer/checks/${_check}" IN_LIST _conditional_files)
      set(_sentinel_list _rest_units)
    endif()
    if(EXISTS "${_layer_checks}/${_check}")
      list(APPEND ${_sentinel_list} "${_layer_checks}/${_check}")
      list(APPEND _alone_units "${_sentinel}")
      set_source_files_properties("${_layer_checks}/${_check}" PROPERTIES COMPILE_OPTIONS "${_sentinel_argument}")
    else()
      list(APPEND ${_sentinel_list} "${_sentinel}")
      list(APPEND _sentinel_options ${_sentinel_argument})
    endif()
    set_source_files_properties("${_sentinel}" PROPERTIES COMPILE_OPTIONS "${_sentinel_options}")
  endforeach()
  if(NOT _sentinels AND NOT _rest_units)
    message(FATAL_ERROR "test/layer: include/${_layer} has no header, so the layer sentinel would compile nothing")
  endif()

  set(_layer_targets "")
  if(_sentinels)
    add_library(layer_sentinel_${_layer} OBJECT ${_sentinels})
    list(APPEND _layer_targets layer_sentinel_${_layer})
  endif()
  if(_rest_units)
    add_library(layer_rest_${_layer} OBJECT EXCLUDE_FROM_ALL ${_rest_units})
    add_dependencies(layer_rest layer_rest_${_layer})
    list(APPEND _layer_targets layer_rest_${_layer})
  endif()
  if(_alone_units)
    add_library(layer_alone_${_layer} OBJECT EXCLUDE_FROM_ALL ${_alone_units})
    add_dependencies(layer_alone layer_alone_${_layer})
    list(APPEND _layer_targets layer_alone_${_layer})
  endif()
  foreach(_target IN LISTS _layer_targets)
    target_link_libraries(${_target} PRIVATE crucible_dialect)
    target_include_directories(${_target} PRIVATE "${_root}")
    # A crucible header reads the definitions that the crucible library
    # gives its consumers, for example CRUCIBLE_HAVE_BPF and
    # CRUCIBLE_SENSE_HUB_EXTENDED.  The sentinels take the same definitions,
    # so a check under one of them compiles as each consumer compiles it.
    if(_layer STREQUAL "crucible")
      target_compile_definitions(${_target} PRIVATE $<TARGET_PROPERTY:crucible,INTERFACE_COMPILE_DEFINITIONS>)
    endif()
  endforeach()
endforeach()

# The list of the product headers.  file(CONFIGURE) rewrites the file only
# when its text changes, so a configure run does not force a rebuild.
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/product_headers/product_headers.h"
     CONTENT "#pragma once\n${_product_header_lines}" @ONLY)

# The walks of the check files, across the headers.  A check file includes
# only its header and the includes of that header, so a walk in it does not
# see a member that another header adds to the namespace that it walks.
# walks_across_headers.cpp includes each header of walk_headers.h, and then
# each check file of walk_checks.h.  walk-checks.txt lists each check file
# whose checks can call members_of on the reflection of a namespace that a
# header opens, one row `<layer>/<path>.cpp | weight | namespaces` each.
# `loop derive walk-units --write` (utils/assay/loop/derive/walk_units.py)
# writes the list from the parse tree, and the test guard_derived_files fails
# when the list and the tree disagree.  Each build with
# CRUCIBLE_EACH_LAYER_UNIT compiles the units, so a
# refused member stops the build.  file(CONFIGURE) rewrites a list only when
# its text changes.
#
# The weight of a row is the share of its check file in a unit, in units of
# 10^9 user instructions.  `loop derive walk-units --measure BUILD_DIR` writes
# the weights.  A row with no measured weight gets the mean weight of the measured
# rows.  When no row has a measured weight, each row weighs 1.0.  The number
# of units is the total weight divided by _walk_weight_per_unit, rounded up.
#
# The check files go to the units in the order of their weights, the heaviest
# first.  Each check file goes to the unit with the least weight at that time.
# When two units have the same weight, it goes to the unit with fewer check
# files.  So the longest unit holds the heaviest check file, or not much more
# than the mean weight of a unit.
#
# Measured on 2026-10-02: a unit of walk_headers.h alone cost 15.6 G
# instructions.  The 105 check files added 116.0 G, and the check file of
# fixy/Collision.h added 22.9 G of it.  A unit for each 24.0 G of weight gives
# 5 units.  The record of the build launcher also counts the preprocessor run
# of ccache, which adds about 2.5 G to each unit.
#
# In one batch of compiles at the same load, 7 units of 16 check files in the
# order of the list cost 197.9 G and 34.6 s of CPU time.  The largest of them
# cost 61.8 G and 9.5 s.  The 5 weighted units cost 171.0 G and 29.1 s.  The
# largest of them cost 38.9 G, and no unit took more than 6.5 s.
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/walk_headers/walk_headers.h"
     CONTENT "#pragma once\n${_walk_header_lines}" @ONLY)
# The weights are in tenths of 10^9 instructions, because CMake has only
# integer arithmetic.
set(_walk_weight_per_unit 240)
set(_walk_list "${CMAKE_CURRENT_SOURCE_DIR}/walk-checks.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_walk_list}")
file(STRINGS "${_walk_list}" _walk_rows ENCODING UTF-8)
set(_walk_checks "")
set(_walk_unmeasured "")
set(_walk_measured_sum 0)
set(_walk_measured_count 0)
foreach(_row IN LISTS _walk_rows)
  string(STRIP "${_row}" _row)
  if(_row STREQUAL "" OR _row MATCHES "^#")
    continue()
  endif()
  if(NOT _row MATCHES "^([^ |]+) [|] (([0-9]+)[.]([0-9])|unmeasured) [|] [^|]+$")
    message(FATAL_ERROR "test/layer/walk-checks.txt: the row `${_row}` is malformed.  A row is "
                        "`<layer>/<path>.cpp | weight | namespaces`, and a weight is a number with one decimal or "
                        "unmeasured.  Write the list again: python3 utils/bin/loop derive walk-units --write")
  endif()
  set(_check "${CMAKE_MATCH_1}")
  set(_weight "${CMAKE_MATCH_2}")
  set(_weight_units "${CMAKE_MATCH_3}")
  set(_weight_tenths "${CMAKE_MATCH_4}")
  if(NOT _check IN_LIST _check_files)
    message(FATAL_ERROR "test/layer/walk-checks.txt: ${_check} is not a check file under test/layer/checks.  Write "
                        "the list again: python3 utils/bin/loop derive walk-units --write")
  endif()
  if(_check IN_LIST _walk_checks)
    message(FATAL_ERROR "test/layer/walk-checks.txt: ${_check} has two rows.  Write the list again: python3 "
                        "utils/bin/loop derive walk-units --write")
  endif()
  list(APPEND _walk_checks "${_check}")
  if(_weight STREQUAL "unmeasured")
    list(APPEND _walk_unmeasured "${_check}")
  else()
    math(EXPR "_walk_weight_of_${_check}" "${_weight_units} * 10 + ${_weight_tenths}")
    math(EXPR _walk_measured_sum "${_walk_measured_sum} + ${_walk_weight_of_${_check}}")
    math(EXPR _walk_measured_count "${_walk_measured_count} + 1")
  endif()
endforeach()
list(LENGTH _walk_checks _walk_count)
if(_walk_count EQUAL 0)
  message(FATAL_ERROR "test/layer/walk-checks.txt lists no check file, so the walks of the check files run with no "
                      "header in view.  Write the list again: python3 utils/bin/loop derive walk-units --write")
endif()
set(_walk_mean_weight 10)
if(_walk_measured_count GREATER 0)
  math(EXPR _walk_mean_weight "(${_walk_measured_sum} + ${_walk_measured_count} - 1) / ${_walk_measured_count}")
endif()
foreach(_check IN LISTS _walk_unmeasured)
  set("_walk_weight_of_${_check}" "${_walk_mean_weight}")
endforeach()

# The heaviest check file first.  A key of ten digits sorts as text in the
# order of its number, and two keys of equal weight sort by the check file.
set(_walk_total 0)
set(_walk_order "")
foreach(_check IN LISTS _walk_checks)
  math(EXPR _walk_total "${_walk_total} + ${_walk_weight_of_${_check}}")
  math(EXPR _walk_rank "2000000000 - ${_walk_weight_of_${_check}}")
  list(APPEND _walk_order "${_walk_rank}|${_check}")
endforeach()
list(SORT _walk_order)
math(EXPR _walk_unit_count "(${_walk_total} + ${_walk_weight_per_unit} - 1) / ${_walk_weight_per_unit}")
if(_walk_unit_count LESS 1)
  set(_walk_unit_count 1)
elseif(_walk_unit_count GREATER _walk_count)
  set(_walk_unit_count ${_walk_count})
endif()
math(EXPR _walk_last_unit "${_walk_unit_count} - 1")
foreach(_unit RANGE ${_walk_last_unit})
  set(_walk_load_${_unit} 0)
  set(_walk_size_${_unit} 0)
  set(_walk_unit_checks_${_unit} "")
endforeach()
# Complexity: the number of check files times the number of units.
foreach(_entry IN LISTS _walk_order)
  string(FIND "${_entry}" "|" _cut)
  math(EXPR _cut "${_cut} + 1")
  string(SUBSTRING "${_entry}" ${_cut} -1 _check)
  set(_least 0)
  foreach(_unit RANGE ${_walk_last_unit})
    if(${_walk_load_${_unit}} LESS ${_walk_load_${_least}}
       OR (${_walk_load_${_unit}} EQUAL ${_walk_load_${_least}}
           AND ${_walk_size_${_unit}} LESS ${_walk_size_${_least}}))
      set(_least ${_unit})
    endif()
  endforeach()
  list(APPEND _walk_unit_checks_${_least} "${_check}")
  math(EXPR _walk_load_${_least} "${_walk_load_${_least}} + ${_walk_weight_of_${_check}}")
  math(EXPR _walk_size_${_least} "${_walk_size_${_least}} + 1")
endforeach()

# Each unit is a static library, which no target links.  Ninja starts the
# ready job of the longest chain of edges to a target first, and it does not
# read the time of a job.  The object of an object library has a chain of one
# edge, so Ninja starts it after each object of a test, and a unit of 6 s then
# makes the tail of an edit build.  The archive gives the object a chain of
# two edges, as each object of a test has.  The archive step takes
# approximately 10 ms.
set(_walk_placed "")
foreach(_unit RANGE ${_walk_last_unit})
  set(_unit_checks ${_walk_unit_checks_${_unit}})
  list(SORT _unit_checks)
  list(APPEND _walk_placed ${_unit_checks})
  set(_unit_lines "")
  foreach(_check IN LISTS _unit_checks)
    string(APPEND _unit_lines "#include \"checks/${_check}\"\n")
  endforeach()
  set(_unit_dir "${CMAKE_CURRENT_BINARY_DIR}/walk_units/${_unit}")
  file(CONFIGURE OUTPUT "${_unit_dir}/walk_checks.h" CONTENT "#pragma once\n${_unit_lines}" @ONLY)
  add_library(layer_walks_across_headers_${_unit} STATIC walks_across_headers.cpp)
  target_link_libraries(layer_walks_across_headers_${_unit} PRIVATE crucible_dialect)
  target_include_directories(layer_walks_across_headers_${_unit} PRIVATE "${_layer_include}"
                             "${CMAKE_CURRENT_BINARY_DIR}/walk_headers" "${_unit_dir}" "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_definitions(layer_walks_across_headers_${_unit} PRIVATE
    $<TARGET_PROPERTY:crucible,INTERFACE_COMPILE_DEFINITIONS>)
  if(NOT CRUCIBLE_EACH_LAYER_UNIT)
    set_target_properties(layer_walks_across_headers_${_unit} PROPERTIES EXCLUDE_FROM_ALL TRUE)
    add_dependencies(layer_rest layer_walks_across_headers_${_unit})
  endif()
endforeach()
# Each check file of the list is in exactly one unit.
list(SORT _walk_placed)
set(_walk_listed ${_walk_checks})
list(SORT _walk_listed)
if(NOT _walk_placed STREQUAL _walk_listed)
  message(FATAL_ERROR "test/layer/CMakeLists.txt did not put each check file of walk-checks.txt in exactly one walk "
                      "unit.  Correct the division into units.")
endif()

# The flag matrix of the audited standard library names.
# admitted_flag_matrix.cpp holds a static_assert for each property of each name
# of utils/admitted-audit.txt.  One generated unit for each
# flag set includes the file, and the COMPILE_OPTIONS property of the unit gives
# the flags of the set.  A source property comes last on the compile line, so
# the flags of the set win over the flags of the build, and each build compiles
# each flag set.  A flag that changes a property then stops the build.  The
# flags of a set give each flag of its preset that changes a macro, the
# optimization level, a sanitizer or the contract semantic.  The PGO units need
# no profile: the generate unit only writes instrumented code, and the use unit
# finds no counter file and gives no warning.  The rule table refuses each unit
# that defines _GLIBCXX_DEBUG (`admit <meta> unless _GLIBCXX_DEBUG`), so the
# matrix has no flag set for it.
#
# Measured on 2026-10-02: each unit takes approximately 0.35 s of CPU time.
#
# A cross compiler refuses -march=native, because it cannot read the processor of
# the target.  The release set of a cross build then compiles for the default
# processor of the target.
set(_matrix_native -march=native)
if(CMAKE_CROSSCOMPILING)
  set(_matrix_native "")
endif()
set(_matrix_release -O3 ${_matrix_native} -DNDEBUG -U_GLIBCXX_ASSERTIONS -U_GLIBCXX_SANITIZE_VECTOR -fno-sanitize=all
    ${CRUCIBLE_RELEASE_CODE_FLAGS} ${CRUCIBLE_RELEASE_TRAP_FLAGS} -fno-strict-overflow)
set(_matrix_debug -O1 -UNDEBUG -D_GLIBCXX_ASSERTIONS=1 -D_GLIBCXX_SANITIZE_VECTOR=1 -fno-sanitize=all)
set(_matrix_flags_debug ${_matrix_debug} -fsanitize=address ${CRUCIBLE_POINTER_PAIR_FLAGS}
    -fno-sanitize-recover=all -fno-strict-overflow -fcontract-evaluation-semantic=enforce)
set(_matrix_flags_release ${_matrix_release} -fcontract-evaluation-semantic=observe)
set(_matrix_flags_tsan ${_matrix_debug} -fsanitize=thread -Wno-tsan -fno-strict-overflow
    -fcontract-evaluation-semantic=enforce)
set(_matrix_flags_ubsan_strict ${_matrix_debug}
    -fsanitize=undefined,float-cast-overflow,float-divide-by-zero,bounds-strict -fno-sanitize-recover=all
    -fstrict-overflow -fcontract-evaluation-semantic=enforce)
set(_matrix_flags_verify ${_matrix_release} -UNDEBUG -fcontract-evaluation-semantic=enforce)
set(_matrix_flags_pgo_generate ${_matrix_release} -fprofile-generate -fprofile-update=atomic
    -fcontract-evaluation-semantic=observe)
set(_matrix_flags_pgo_use ${_matrix_release} -fprofile-use -fprofile-partial-training -Wno-missing-profile
    -fcontract-evaluation-semantic=observe)
set(_matrix_flags_glibcxx_assertions -D_GLIBCXX_ASSERTIONS=1)
set(_matrix_flags_ndebug -DNDEBUG)
set(_matrix_flags_contract_ignore ${CRUCIBLE_CONTRACT_IGNORE_OPTIONS})
set(_matrix_flags_contract_observe -fcontract-evaluation-semantic=observe)
set(_matrix_flags_contract_enforce -fcontract-evaluation-semantic=enforce)
set(_matrix_flags_contract_quick_enforce -fcontract-evaluation-semantic=quick_enforce)
set(_matrix_units "")
foreach(_set debug release tsan ubsan_strict verify pgo_generate pgo_use glibcxx_assertions ndebug
             contract_ignore contract_observe contract_enforce contract_quick_enforce)
  set(_unit "${CMAKE_CURRENT_BINARY_DIR}/admitted_flag_matrix/${_set}.cpp")
  file(CONFIGURE OUTPUT "${_unit}" CONTENT "#include \"admitted_flag_matrix.cpp\"\n" @ONLY)
  set_source_files_properties("${_unit}" PROPERTIES COMPILE_OPTIONS "${_matrix_flags_${_set}}")
  list(APPEND _matrix_units "${_unit}")
endforeach()
add_library(layer_admitted_flag_matrix OBJECT ${_matrix_units})
target_link_libraries(layer_admitted_flag_matrix PRIVATE crucible_dialect)
# The root of the foundation layer gives foundation/Quarantine.h, which opens
# the ORACLE region of the matrix.  The matrix includes no other base header.
target_include_directories(layer_admitted_flag_matrix PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_layer_roots}/foundation")

# The meta rule admitted-audit (test guard_admitted_audit) gives each admitted
# entry and each candidate of the audit one row in the audit table and one
# section in the flag matrix.

# The rule header-standalone (test guard_header_standalone) compiles each
# header of crucible-not-standalone.txt with the command of the crucible
# sentinels from the compile database, and it fails when one compiles alone.
# The rule header-constexpr-ops (test guard_header_constexpr_ops) holds the
# operation limit of each one-line unit, and it refuses a row of
# header-constexpr-ops.txt that its header no longer needs.  Each row gives a
# warning.  test/CMakeLists.txt registers the tests of the two build rules.

# A fixture compiles against the root of the foundation layer, as a
# foundation header would, and the test passes when the compiler refuses it
# for the named reason.
function(layer_neg_compile_test name)
  add_executable(${name} EXCLUDE_FROM_ALL ${name}.cpp)
  target_link_libraries(${name} PRIVATE crucible_dialect)
  target_include_directories(${name} PRIVATE "${_layer_roots}/foundation")
  add_test(NAME ${name}
    COMMAND python3 -S ${CMAKE_SOURCE_DIR}/utils/bin/loop fixture
            --warnings-dir ${CRUCIBLE_CHECK_WARNINGS_DIR}
            ${CMAKE_BINARY_DIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/${name}.cpp
            ${name}
            ${ARGN})
  set_tests_properties(${name} PROPERTIES LABELS "layer_neg")
  set_property(GLOBAL APPEND PROPERTY CRUCIBLE_NEG_FIXTURE_TESTS ${name})
endfunction()

layer_neg_compile_test(neg_layer_foundation_includes_fixy
  "fixy/Secret.h: No such file or directory"
  "compilation terminated")
layer_neg_compile_test(neg_layer_foundation_names_fixy
  "fixy. in namespace .::. does not name a type"
  "neg_layer_foundation_names_fixy.cpp:8")
