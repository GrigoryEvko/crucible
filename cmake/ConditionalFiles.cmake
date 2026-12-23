# cmake/ConditionalFiles.cmake — the files whose text has a preprocessor conditional.
#
# A header with an #if can give each configuration of the build a different
# text, such as an arm for ThreadSanitizer or for a level of the processor.
# test/layer/CMakeLists.txt then compiles the unit of such a header in each
# configuration, and the unit of each other header only in the configurations
# with CRUCIBLE_EACH_LAYER_UNIT.
#
# The rule reads the text of a file and no list of macro names.  A line that
# starts with #if, #ifdef or #ifndef is a conditional, whatever its condition.
# A conditional in a comment or in a raw string counts too, so the rule can
# take a file too many and never a file too few.
#
# crucible_conditional_files() evaluates the rule at the configure, and it adds
# one command to the build that evaluates the rule again when a file changes.
# The command writes its result only when the result changes.  The result is an
# input of the configure, and Ninja makes the inputs of build.ninja before it
# reads the graph.  So the first build after an edit that adds an #if to a
# header, or that removes the last one, configures the build again with the new
# result.  An edit that changes no result configures nothing.
#
# The command names the files in a dependency file and not as its inputs.  A
# file can go away, for example in a move to a different commit.  Ninja stops
# with an error when an input of a command is not there.  A file that only a
# dependency file names makes the command run again when it is not there, and
# the command skips it.  The caller finds its files with a glob of
# CONFIGURE_DEPENDS, which then configures the build with the new list.
# A source is also an input of its compile, and Ninja then stops with the same
# error.  So the dependency file names each file through TARGET.root, a link to
# ROOT in the build directory.  No command has such a path as an input.  Ninja
# follows the link, so it sees each edit of the file.
#
# The command runs before the configure, also after a move to a commit without
# this file.  So the configure copies this file to TARGET.cmake in the build
# directory, and the command runs the copy.
#
# The command runs this file as a script:
#   cmake -DROOT=<directory> -DFILES=<file> -DRESULT=<file> -DDEPFILE=<file> -P cmake/ConditionalFiles.cmake
# FILES holds one path relative to ROOT on each line.
#
# cmake/ConditionalFilesSelfTest.cmake is the test of this file.

set(CRUCIBLE_CONDITIONAL_FILES_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

# Set OUT_VAR to the paths of ARGN whose file under ROOT has a conditional, in
# the order of ARGN.  A file that is not there has none.  Complexity: linear in
# the bytes of the files.
function(crucible_select_conditional_files root out_var)
  set(selected "")
  foreach(path IN LISTS ARGN)
    if(NOT EXISTS "${root}/${path}")
      continue()
    endif()
    file(READ "${root}/${path}" text)
    if(text MATCHES "(^|\n)[ \t]*(#|%:)[ \t]*if")
      list(APPEND selected "${path}")
    endif()
  endforeach()
  set(${out_var} "${selected}" PARENT_SCOPE)
endfunction()

# Write the paths of ARGN with a conditional into the file RESULT, one on each
# line, and set OUT_VAR to them.  file(CONFIGURE) writes the file only when its
# text changes.
function(crucible_write_conditional_files root result out_var)
  crucible_select_conditional_files("${root}" selected ${ARGN})
  set(text "")
  foreach(path IN LISTS selected)
    string(APPEND text "${path}\n")
  endforeach()
  file(CONFIGURE OUTPUT "${result}" CONTENT "${text}" @ONLY)
  set(${out_var} "${selected}" PARENT_SCOPE)
endfunction()

# Write the dependency file DEPFILE of RESULT: each file of ARGN that is there,
# by its path through LINK, the link to the root of the files.  Complexity:
# linear in the files.
function(crucible_write_conditional_depfile link result depfile)
  set(text "${result}:")
  foreach(path IN LISTS ARGN)
    if(EXISTS "${link}/${path}")
      string(APPEND text "\n${link}/${path}")
    endif()
  endforeach()
  string(REPLACE "$" "$$" text "${text}")
  string(REPLACE "#" "\\#" text "${text}")
  string(REPLACE " " "\\ " text "${text}")
  string(REPLACE "\n" " \\\n " text "${text}")
  file(WRITE "${depfile}" "${text}\n")
endfunction()

# Set OUT_VAR to the paths of ARGN whose file under ROOT has a conditional, and
# configure the build again when an edit changes that result.  TARGET names the
# target that holds the command, and the current binary directory gets the
# files TARGET.files.txt, TARGET.txt and TARGET.cmake and the link TARGET.root.
function(crucible_conditional_files target root out_var)
  set(files "${CMAKE_CURRENT_BINARY_DIR}/${target}.files.txt")
  set(result "${CMAKE_CURRENT_BINARY_DIR}/${target}.txt")
  set(link "${CMAKE_CURRENT_BINARY_DIR}/${target}.root")
  set(script "${CMAKE_CURRENT_BINARY_DIR}/${target}.cmake")
  # A configure run writes only what it changes, so it keeps a link to ROOT.
  set(linked_root "")
  if(IS_SYMLINK "${link}")
    file(READ_SYMLINK "${link}" linked_root)
  endif()
  if(NOT linked_root STREQUAL root)
    file(CREATE_LINK "${root}" "${link}" SYMBOLIC)
  endif()
  configure_file("${CRUCIBLE_CONDITIONAL_FILES_SCRIPT}" "${script}" COPYONLY)
  set(text "")
  foreach(path IN LISTS ARGN)
    string(APPEND text "${path}\n")
  endforeach()
  file(CONFIGURE OUTPUT "${files}" CONTENT "${text}" @ONLY)
  crucible_write_conditional_files("${root}" "${result}" selected ${ARGN})
  add_custom_command(
    OUTPUT "${result}"
    COMMAND "${CMAKE_COMMAND}" "-DROOT=${link}" "-DFILES=${files}" "-DRESULT=${result}" "-DDEPFILE=${result}.d"
            -P "${script}"
    DEPENDS "${files}" "${script}"
    DEPFILE "${result}.d"
    COMMENT "Read which files of ${target} have a preprocessor conditional"
    VERBATIM)
  add_custom_target(${target} DEPENDS "${result}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${result}")
  set(${out_var} "${selected}" PARENT_SCOPE)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  foreach(name ROOT FILES RESULT DEPFILE)
    if(NOT DEFINED ${name})
      message(FATAL_ERROR "ConditionalFiles.cmake: give -DROOT=<directory>, -DFILES=<file>, -DRESULT=<file> and "
        "-DDEPFILE=<file>")
    endif()
  endforeach()
  file(STRINGS "${FILES}" paths ENCODING UTF-8)
  crucible_write_conditional_files("${ROOT}" "${RESULT}" selected ${paths})
  crucible_write_conditional_depfile("${ROOT}" "${RESULT}" "${DEPFILE}" ${paths})
endif()
