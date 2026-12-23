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
# The command runs this file as a script:
#   cmake -DROOT=<directory> -DFILES=<file> -DRESULT=<file> -P cmake/ConditionalFiles.cmake
# FILES holds one path relative to ROOT on each line.
#
# cmake/ConditionalFilesSelfTest.cmake is the test of this file.

set(CRUCIBLE_CONDITIONAL_FILES_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

# Set OUT_VAR to the paths of ARGN whose file under ROOT has a conditional, in
# the order of ARGN.  Complexity: linear in the bytes of the files.
function(crucible_select_conditional_files root out_var)
  set(selected "")
  foreach(path IN LISTS ARGN)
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

# Set OUT_VAR to the paths of ARGN whose file under ROOT has a conditional, and
# configure the build again when an edit changes that result.  TARGET names the
# target that holds the command, and the current binary directory gets the
# files TARGET.files.txt and TARGET.txt.
function(crucible_conditional_files target root out_var)
  set(files "${CMAKE_CURRENT_BINARY_DIR}/${target}.files.txt")
  set(result "${CMAKE_CURRENT_BINARY_DIR}/${target}.txt")
  set(text "")
  set(inputs "")
  foreach(path IN LISTS ARGN)
    string(APPEND text "${path}\n")
    list(APPEND inputs "${root}/${path}")
  endforeach()
  file(CONFIGURE OUTPUT "${files}" CONTENT "${text}" @ONLY)
  crucible_write_conditional_files("${root}" "${result}" selected ${ARGN})
  add_custom_command(
    OUTPUT "${result}"
    COMMAND "${CMAKE_COMMAND}" "-DROOT=${root}" "-DFILES=${files}" "-DRESULT=${result}"
            -P "${CRUCIBLE_CONDITIONAL_FILES_SCRIPT}"
    DEPENDS ${inputs} "${files}" "${CRUCIBLE_CONDITIONAL_FILES_SCRIPT}"
    COMMENT "Read which files of ${target} have a preprocessor conditional"
    VERBATIM)
  add_custom_target(${target} DEPENDS "${result}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${result}")
  set(${out_var} "${selected}" PARENT_SCOPE)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  foreach(name ROOT FILES RESULT)
    if(NOT DEFINED ${name})
      message(FATAL_ERROR "ConditionalFiles.cmake: give -DROOT=<directory>, -DFILES=<file> and -DRESULT=<file>")
    endif()
  endforeach()
  file(STRINGS "${FILES}" paths ENCODING UTF-8)
  crucible_write_conditional_files("${ROOT}" "${RESULT}" selected ${paths})
endif()
