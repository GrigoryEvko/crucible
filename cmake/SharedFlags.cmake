# cmake/SharedFlags.cmake — the compile flags that the units of the tree share,
# as one text in the compile rule of CMake.
#
# CMake holds each compile option of a target as an entry of its own.  It
# evaluates each entry again for each target, and it writes each one again into
# build.ninja and into the reply of the file API.  About 225 options are the
# same for each of about 880 targets.  On 2026-12-26 they took 36 % of the
# instructions of a configure, and 37 of the 48 MB of the reply.
#
# crucible_share_flags() takes these options out of the properties that hold
# them.  It puts them into CMAKE_CXX_COMPILE_OBJECT, the rule of a compile.  A
# link command and the compiler probes of try_compile() do not read that rule.
#
# The shared flags come before <FLAGS>.  So a flag of a target, of a source file
# or of the build type comes after them, and it wins over a shared one.
#
# The shared flags come from the root directory and from the libraries of
# CRUCIBLE_FLAG_LIBRARIES.  Each target gets them all, also a target that links
# none of the libraries.  A directory with a target that must not have the flags
# of a library calls crucible_leave_out_flags().
#
# A program that needs the flags of a compile reads compile_commands.json,
# which holds the whole command.  The reply of the file API holds only the
# flags that a target has of its own.

# The interface libraries whose options go into the compile rule:
#   crucible_dialect    the flags of the dialect, with the sanitizers
#   crucible_fp_strict  the floor of the floating-point flags
#   crucible_warnings   the warning flags
set(CRUCIBLE_FLAG_LIBRARIES crucible_dialect crucible_fp_strict crucible_warnings)

# The libraries of CRUCIBLE_FLAG_LIBRARIES whose flags the compile rule of the
# target does not hold.  Each target takes the value from the variable of the
# same name at its creation.
define_property(TARGET PROPERTY CRUCIBLE_LEFT_OUT_FLAGS INITIALIZE_FROM_VARIABLE CRUCIBLE_LEFT_OUT_FLAGS)

# Sets PLAIN to the options of the list OPTIONS that can stand in the compile
# rule, and OTHERS to the rest.  An option with a generator expression is not
# plain, because the rule is the same for each target.  An option with a
# character that a shell or Ninja reads is not plain.
# Complexity: linear in the options.
function(crucible_split_options plain others options)
  set(rule_options "")
  set(other_options "")
  # The open brackets of an expression that holds a list.  Its items stay together.
  set(depth 0)
  foreach(option IN LISTS options)
    string(REGEX MATCHALL "\\$<" opened "${option}")
    string(REGEX MATCHALL ">" closed "${option}")
    list(LENGTH opened opened_count)
    list(LENGTH closed closed_count)
    if(depth EQUAL 0 AND option MATCHES "^[-+=:,./@%A-Za-z0-9_]+$")
      list(APPEND rule_options "${option}")
    else()
      list(APPEND other_options "${option}")
      math(EXPR depth "${depth} + ${opened_count} - ${closed_count}")
    endif()
  endforeach()
  set(${plain} "${rule_options}" PARENT_SCOPE)
  set(${others} "${other_options}" PARENT_SCOPE)
endfunction()

# Sets SHARED to the options of the list OPTIONS that go into the compile rule,
# and KEPT to the options that stay in their property.  The rule compiles only
# C++.  So a condition on the language C++ goes away, and an option with no
# condition also stays for each other language.
# Complexity: linear in the options.
function(crucible_take_shared_options shared kept options)
  set(cxx_condition "\\$<\\$<COMPILE_LANGUAGE:CXX>:([^<>$]*)>")
  string(REGEX REPLACE "${cxx_condition}" "\\1" for_cxx "${options}")
  crucible_split_options(rule_options others "${for_cxx}")
  string(REGEX REPLACE "${cxx_condition}" "" for_each_language "${options}")
  crucible_split_options(language_options ignored "${for_each_language}")
  if(language_options)
    list(APPEND others "$<$<NOT:$<COMPILE_LANGUAGE:CXX>>:${language_options}>")
  endif()
  set(${shared} "${rule_options}" PARENT_SCOPE)
  set(${kept} "${others}" PARENT_SCOPE)
endfunction()

# Sets OUT to the compile rule with the flags of the root directory and of each
# library of CRUCIBLE_FLAG_LIBRARIES that is not in the list LEFT_OUT.
function(crucible_shared_rule out left_out)
  set(flags ${CRUCIBLE_ROOT_FLAGS})
  foreach(library IN LISTS CRUCIBLE_FLAG_LIBRARIES)
    if(NOT library IN_LIST left_out)
      list(APPEND flags ${${library}_SHARED_FLAGS})
    endif()
  endforeach()
  list(REMOVE_DUPLICATES flags)
  list(JOIN flags " " text)
  string(REPLACE "<FLAGS>" "${text} <FLAGS>" rule "${CRUCIBLE_BASE_COMPILE_OBJECT}")
  set(${out} "${rule}" PARENT_SCOPE)
endfunction()

# Leaves the flags of the libraries ARGN out of the compile rule of the current
# directory and of each directory below it.  A target of the directory that
# links such a library gets its flags through the link.  Call it at the scope of
# the directory and before its first target.
macro(crucible_leave_out_flags)
  set(CRUCIBLE_LEFT_OUT_FLAGS ${ARGN})
  crucible_shared_rule(CMAKE_CXX_COMPILE_OBJECT "${CRUCIBLE_LEFT_OUT_FLAGS}")
endmacro()

# Moves the options of the current directory and of the libraries of
# CRUCIBLE_FLAG_LIBRARIES into the compile rule of the directory and of each
# directory below it.  Call it one time, at the scope of the root directory,
# after the last option of a library and before the first add_subdirectory().
# An option that a library gets after the call reaches a target through the link.
#
# Sets in the scope of the caller:
#   CMAKE_CXX_COMPILE_OBJECT      the rule with each shared flag
#   CRUCIBLE_BASE_COMPILE_OBJECT  the rule of CMake, with no shared flag
#   CRUCIBLE_ROOT_FLAGS           the shared flags of the directory
#   <library>_SHARED_FLAGS        the shared flags of each library
#   CRUCIBLE_SHARED_FLAGS         each shared flag, for the checks that read
#                                 the flags of the whole build
# Complexity: linear in the options.
macro(crucible_share_flags)
  if(NOT CMAKE_CXX_COMPILE_OBJECT MATCHES "<FLAGS>")
    message(FATAL_ERROR "SharedFlags: the compile rule '${CMAKE_CXX_COMPILE_OBJECT}' has no <FLAGS>, so the shared "
                        "flags have no place")
  endif()
  set(CRUCIBLE_BASE_COMPILE_OBJECT "${CMAKE_CXX_COMPILE_OBJECT}")
  get_property(_shared_options DIRECTORY PROPERTY COMPILE_OPTIONS)
  crucible_take_shared_options(CRUCIBLE_ROOT_FLAGS _shared_kept "${_shared_options}")
  set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "${_shared_kept}")
  set(CRUCIBLE_SHARED_FLAGS ${CRUCIBLE_ROOT_FLAGS})
  foreach(_shared_library IN LISTS CRUCIBLE_FLAG_LIBRARIES)
    get_property(_shared_options TARGET ${_shared_library} PROPERTY INTERFACE_COMPILE_OPTIONS)
    crucible_take_shared_options(${_shared_library}_SHARED_FLAGS _shared_kept "${_shared_options}")
    set(_shared_left_out "$<IN_LIST:${_shared_library},$<TARGET_PROPERTY:CRUCIBLE_LEFT_OUT_FLAGS>>")
    list(APPEND _shared_kept "$<${_shared_left_out}:${${_shared_library}_SHARED_FLAGS}>")
    set_property(TARGET ${_shared_library} PROPERTY INTERFACE_COMPILE_OPTIONS "${_shared_kept}")
    list(APPEND CRUCIBLE_SHARED_FLAGS ${${_shared_library}_SHARED_FLAGS})
  endforeach()
  crucible_shared_rule(CMAKE_CXX_COMPILE_OBJECT "")
endmacro()
