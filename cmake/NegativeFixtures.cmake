# cmake/NegativeFixtures.cmake — the tests of code that the compiler must refuse.
#
# A negative fixture is one source that must not compile.  CTest runs
# `loop fixture` for it, and the driver compiles the source and searches the
# diagnostics for each regex of the registration.  Ninja builds no fixture.
#
# Compile template
#   The fixtures of one family compile with one command, apart from the path
#   of the source.  A family thus has one target, its compile template, and a
#   fixture has no target.  A target costs CMake a part of each configure and
#   some kilobytes of the build graph, and the tree has thousands of fixtures.
#   A fixture that needs an include directory or a library of its own gets a
#   template of its own (CRUCIBLE_FIXTURE_TEMPLATE).
#
# Fixture list
#   The configure writes CRUCIBLE_FIXTURE_LIST.  Each line holds the source of
#   a template, a tab and the source of a fixture.  The reader of the compile
#   database (assay.readers.compdb) gives each fixture the command of its
#   template.  Each reader of the database then sees one compile for each
#   fixture, and a fixture with no template is an error of the reader.
#
# Floor of two regexes
#   A registration gives two regexes or more.  The first shows that a
#   rejection occurred, and the next ones show which gate rejected.

set(CRUCIBLE_FIXTURE_LIST "${CMAKE_BINARY_DIR}/fixture-list.txt")

# Makes the compile template TEMPLATE of the calling directory.  It links each
# library after TEMPLATE.  Its source is a program with no content, so a build
# of the target shows that the flags of the family compile.
function(crucible_fixture_template template)
  set(_source "${CMAKE_BINARY_DIR}/fixture-templates/${template}.cpp")
  file(CONFIGURE OUTPUT "${_source}" CONTENT "int main() {}\n" @ONLY)
  add_executable(${template} EXCLUDE_FROM_ALL "${_source}")
  target_link_libraries(${template} PRIVATE ${ARGN})
endfunction()

# Stops the configure at a registration whose regexes do not hold.  COUNT is
# the length of the list of the regexes, and WRITTEN is the number that the
# registration wrote.
function(_crucible_refuse_fixture_regexes name count written)
  # CMake counts brackets when it splits a list.  A regex with an unbalanced
  # `[` swallows the separator and the regex after it.  A `;` outside
  # brackets splits one regex into two.
  if(NOT count EQUAL written)
    message(FATAL_ERROR
      "The negative fixture ${name}: ${written} regexes were written and ${count} survived.  An unbalanced `[` "
      "merged a regex with the next one, or a `;` split a regex in two.  Balance the bracket or match it with `.`, "
      "and match a `;` with `.`")
  endif()
  message(FATAL_ERROR
    "The negative fixture ${name}: the registration passes ${count} regex, and the floor is two.  Split the regex "
    "into the generic half that shows the rejection and the project-specific half that shows WHICH gate rejected.  "
    "The driver requires both.  If the fixture has no honest second token, say so rather than invent one: a fixture "
    "that cannot name what it proves is the defect that the floor exists to find.")
endfunction()

# Registers the test NAME of the fixture SOURCE, with each regex after
# WRITTEN.  WRITTEN is the number of the regexes in the registration, from the
# ARGC of the function of the family.  The variable CRUCIBLE_FIXTURE_TEMPLATE
# of the caller names the compile template.
function(crucible_add_fixture name source written)
  list(LENGTH ARGN _count)
  if(_count LESS 2 OR NOT _count EQUAL written)
    _crucible_refuse_fixture_regexes(${name} ${_count} ${written})
  endif()
  # The driver uses the standard library only, so `-S` skips the site module,
  # about 5 ms of each run.
  add_test(NAME ${name}
    COMMAND python3 -S ${CMAKE_SOURCE_DIR}/utils/bin/loop fixture
            --warnings-dir ${CRUCIBLE_CHECK_WARNINGS_DIR}
            ${CMAKE_BINARY_DIR}
            ${source}
            ${name}
            ${ARGN})
  set_property(DIRECTORY APPEND PROPERTY CRUCIBLE_DIRECTORY_FIXTURES ${name})
  set_property(GLOBAL APPEND PROPERTY CRUCIBLE_NEG_FIXTURE_TESTS ${name})
  set_property(GLOBAL APPEND_STRING PROPERTY _CRUCIBLE_FIXTURE_ROWS
    "${CMAKE_BINARY_DIR}/fixture-templates/${CRUCIBLE_FIXTURE_TEMPLATE}.cpp\t${source}\n")
endfunction()

# Gives each fixture of the calling directory the label LABEL and the strict
# mode of the driver, which permits one error only.  A call at the end of the
# directory sets the properties of all its fixtures at one time.
function(crucible_label_strict_fixtures label)
  get_property(_fixtures DIRECTORY PROPERTY CRUCIBLE_DIRECTORY_FIXTURES)
  set_property(TEST ${_fixtures} PROPERTY LABELS "${label}")
  set_property(TEST ${_fixtures} APPEND PROPERTY ENVIRONMENT "CRUCIBLE_NEG_STRICT_SINGLE_ERROR=1")
endfunction()

# Writes the fixture list at the end of the root directory.  The file changes
# only when its content changes.
function(_crucible_write_fixture_list)
  get_property(_rows GLOBAL PROPERTY _CRUCIBLE_FIXTURE_ROWS)
  file(CONFIGURE OUTPUT "${CRUCIBLE_FIXTURE_LIST}" CONTENT "${_rows}" @ONLY)
endfunction()
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL _crucible_write_fixture_list)
