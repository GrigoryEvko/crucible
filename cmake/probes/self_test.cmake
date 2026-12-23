# The test of cmake/PatchedGccProbe.cmake.  ctest runs it as:
#   cmake -DCXX=<compiler> -DWORK=<directory> -DSOURCE=<source tree> -P cmake/probes/self_test.cmake
#
# With SOURCE, it also configures the tree with a compiler that lacks a fix,
# and the configure must stop.  A ccache link must resolve to the compiler
# that ccache runs.
#
# The compiler of the build must pass every probe.  Fifteen stub compilers
# in WORK must each get the result that their behaviour calls for:
#   - A stub that accepts every file stands for a compiler without the
#     contract fix.  The probes must refuse it.
#   - A stub that refuses every file with a different error stands for a
#     broken compiler.  The probes must refuse it.
#   - A stub that writes the contract error of the patched compiler to its
#     SARIF log but gives the exit status 0 must be refused, because a
#     warning is not a refusal.
#   - A stub with the contract diagnostic as a note in its log, and a stub
#     that prints the contract error and writes no log, must be refused.  The
#     contract probe reads the kind and the message of a result of the log,
#     and no text output.
#   - A stub that has the contract fix but refuses the memchr probe stands
#     for a compiler without the memchr fix.  The probes must refuse it.
#   - A stub that writes a SARIF log without the constraint line stands for
#     a compiler without the SARIF fix.  The probes must refuse it.
#   - A stub that refuses the probe of the plugin events stands for a
#     compiler without the six events of the C++ front end.  The probes must refuse
#     it.
#   - A stub that refuses the probe of the plugin events only at the slots of
#     the direct events stands for a compiler with the previous form of the
#     patch.  That compiler gives PLUGIN_NAME_USE and PLUGIN_MEMBER_ACCESS
#     through invoke_plugin_callbacks.  The probes must refuse it.
#   - A stub that refuses the probe of the initializer events stands for a
#     compiler with only the first four patches.  That compiler has no event
#     for a folded initializer or for a trivial assignment of an empty class.
#     The probes must refuse it.
#   - A stub that refuses the probe of the closure captures stands for a
#     compiler with only the first five patches.  That compiler shows no
#     capture of a closure.  The probes must refuse it.
#   - A stub that refuses the probe of the annotations for the unknown option
#     stands for a compiler with only the first six patches.  That compiler
#     has no -fannotations-on-definition-only.  The probes must refuse it.
#   - A stub that writes the error of the annotation probe to its SARIF log
#     as a warning, and gives the exit status 0, must be refused.  A diagnostic
#     pragma can turn a warning off.
#   - A stub that accepts the probe of the removed call and passes each other
#     probe stands for a compiler that removes the call of an arm that a later
#     pass can select.  The probes must refuse it.
#   - A stub that does what the patched compiler does must pass.
cmake_minimum_required(VERSION 3.25)
include("${CMAKE_CURRENT_LIST_DIR}/../PatchedGccProbe.cmake")

if(NOT DEFINED CXX OR NOT DEFINED WORK)
  message(FATAL_ERROR "self_test.cmake: give -DCXX=<compiler> and -DWORK=<directory>")
endif()
file(MAKE_DIRECTORY "${WORK}")

set(contract_error
  "contract_cache.cpp:6:22: error: call to consteval function 'held_value(42)' is not a constant expression")
# The SARIF log of the contract probe.  The JSON escape ' is a quote,
# because the shell of a stub writes the log inside single quotes.
set(contract_log
  "{\"runs\": [{\"results\": [{\"ruleId\": \"error\", \"message\": {\"text\": \"call to consteval function \\u0027held_value(42)\\u0027 is not a constant expression\"}}]}]}")
# The log of a compiler that gives the error only as a note.
set(contract_note_log
  "{\"runs\": [{\"results\": [{\"ruleId\": \"note\", \"message\": {\"text\": \"call to consteval function \\u0027held_value(42)\\u0027 is not a constant expression\"}}]}]}")
set(memchr_error "memchr_offset.cpp:19:37: error: static assertion failed")
set(sarif_error "sarif_context.cpp:16:19: error: no matching function for call to 'use(int)'")
set(events_error "plugin_events.cpp:23:22: error: 'PLUGIN_EXPLICIT_INSTANTIATION_text' was not declared in this scope")
set(slots_error "plugin_events.cpp:43:39: error: 'plugin_name_use_slot' was not declared in this scope")
set(initializer_events_error
  "plugin_initializer_events.cpp:17:22: error: 'PLUGIN_FOLDED_INITIALIZER_text' was not declared in this scope")
set(closure_captures_error "closure_captures.cpp:11:15: error: static assertion failed")
set(annotation_option_error "g++-16p: error: unrecognized command-line option -fannotations-on-definition-only")
set(annotation_error
  "annotation_definition.cpp:9:1: error: annotation on a declaration of forward_declared that is not its definition")
# The SARIF log of the annotation probe, and the log of a compiler that gives
# the same diagnostic as a warning.
set(annotation_log
  "{\"runs\": [{\"results\": [{\"ruleId\": \"error\", \"message\": {\"text\": \"annotation on a declaration of \\u0027forward_declared\\u0027 that is not its definition\"}}]}]}")
set(annotation_warning_log
  "{\"runs\": [{\"results\": [{\"ruleId\": \"warning\", \"message\": {\"text\": \"annotation on a declaration of \\u0027forward_declared\\u0027 that is not its definition\"}}]}]}")
set(kept_call_error
  "removed_call.cpp:31:12: error: call to 'sum_by_call' declared with attribute error: the inliner keeps the call")
# The SARIF log of the probe of the removed call.
set(kept_call_log
  "{\"runs\": [{\"results\": [{\"ruleId\": \"error\", \"message\": {\"text\": \"call to \\u0027sum_by_call\\u0027 declared with attribute error: the inliner keeps the call\"}}]}]}")
# The SARIF log of the probe with the constraint line, and the log that a
# compiler without the SARIF fix writes.
set(sarif_with_context
  "{\"runs\": [{\"results\": [{\"level\": \"error\", \"relatedLocations\": [{\"message\": {\"text\": \"required for the satisfaction of has_size<T> [with T = int]\"}, \"properties\": {\"gcc/context\": \"constraint\"}}]}]}]}")
set(sarif_without_context
  "{\"runs\": [{\"results\": [{\"level\": \"error\", \"relatedLocations\": [{\"message\": {\"text\": \"constraints not satisfied\"}, \"properties\": {\"nestingLevel\": 4}}]}]}]}")

# Write the stub compiler WORK/NAME.  Its body runs with the name of the
# probe file in $probe, and the path of the SARIF log of the compile, or an
# empty string, in $sarif.
function(write_stub name body)
  file(WRITE "${WORK}/${name}"
       "#!/bin/sh\nfor probe; do :; done\nsarif=''\n"
       "for argument; do case \"$argument\" in -fdiagnostics-add-output=sarif:file=*) "
       "sarif=\"\${argument#-fdiagnostics-add-output=sarif:file=}\" ;; esac; done\n${body}")
  file(CHMOD "${WORK}/${name}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endfunction()

# The body of a stub that refuses the SARIF probe and writes the log LOG.
function(sarif_case out_var log)
  set(${out_var} "*sarif_context.cpp) echo \"${sarif_error}\" >&2; printf '%s\\n' '${log}' > \"$sarif\"; exit 1 ;;\n"
      PARENT_SCOPE)
endfunction()
sarif_case(patched_sarif_case "${sarif_with_context}")
sarif_case(unpatched_sarif_case "${sarif_without_context}")

# The line of a stub that refuses the contract probe, writes the log LOG and
# gives the exit status STATUS.
function(contract_case out_var log status)
  set(${out_var}
      "*contract_cache.cpp) echo \"${contract_error}\" >&2; printf '%s\\n' '${log}' > \"$sarif\"; exit ${status} ;;\n"
      PARENT_SCOPE)
endfunction()
contract_case(patched_contract_case "${contract_log}" 1)
contract_case(warned_contract_case "${contract_log}" 0)
contract_case(noted_contract_case "${contract_note_log}" 1)

# The line of a stub that refuses the annotation probe, writes the log LOG and
# gives the exit status STATUS.
function(annotation_case out_var log status)
  set(${out_var}
      "*annotation_definition.cpp) echo \"${annotation_error}\" >&2; printf '%s\\n' '${log}' > \"$sarif\"; exit ${status} ;;\n"
      PARENT_SCOPE)
endfunction()
annotation_case(patched_annotation_case "${annotation_log}" 1)
annotation_case(warned_annotation_case "${annotation_warning_log}" 0)

# The line of a stub that keeps the call of the arm, so it refuses the probe of
# the removed call and writes the log of the patched compiler.
set(patched_call_case
    "*removed_call.cpp) echo \"${kept_call_error}\" >&2; printf '%s\\n' '${kept_call_log}' > \"$sarif\"; exit 1 ;;\n")

write_stub(accepts_all "exit 0\n")
write_stub(refuses_all "echo 'probe.cpp:1:1: error: unrelated' >&2\nexit 1\n")
write_stub(warns_only "case \"$probe\" in\n${warned_contract_case}${patched_sarif_case}esac\nexit 0\n")
write_stub(notes_only "case \"$probe\" in\n${noted_contract_case}${patched_sarif_case}esac\nexit 0\n")
write_stub(prints_only
  "case \"$probe\" in\n*contract_cache.cpp) echo \"${contract_error}\" >&2; exit 1 ;;\n${patched_sarif_case}esac\nexit 0\n")
write_stub(lacks_memchr_fix
  "case \"$probe\" in\n${patched_contract_case}*memchr_offset.cpp) echo \"${memchr_error}\" >&2; exit 1 ;;\n${patched_sarif_case}esac\nexit 0\n")
write_stub(lacks_sarif_fix "case \"$probe\" in\n${patched_contract_case}${unpatched_sarif_case}esac\nexit 0\n")
write_stub(lacks_plugin_events
  "case \"$probe\" in\n${patched_contract_case}*plugin_events.cpp) echo \"${events_error}\" >&2; exit 1 ;;\n${patched_sarif_case}esac\nexit 0\n")
write_stub(lacks_direct_events
  "case \"$probe\" in\n${patched_contract_case}*plugin_events.cpp) echo \"${slots_error}\" >&2; exit 1 ;;\n${patched_sarif_case}esac\nexit 0\n")
write_stub(lacks_initializer_events
  "case \"$probe\" in\n${patched_contract_case}*plugin_initializer_events.cpp) echo \"${initializer_events_error}\" >&2; exit 1 ;;\n${patched_sarif_case}esac\nexit 0\n")
write_stub(lacks_closure_captures
  "case \"$probe\" in\n${patched_contract_case}*closure_captures.cpp) echo \"${closure_captures_error}\" >&2; exit 1 ;;\n${patched_sarif_case}${patched_annotation_case}esac\nexit 0\n")
write_stub(lacks_annotation_rule
  "case \"$probe\" in\n${patched_contract_case}*annotation_definition.cpp) echo \"${annotation_option_error}\" >&2; exit 1 ;;\n${patched_sarif_case}esac\nexit 0\n")
write_stub(warns_on_annotation
  "case \"$probe\" in\n${patched_contract_case}${patched_sarif_case}${warned_annotation_case}esac\nexit 0\n")
write_stub(removes_the_call
  "case \"$probe\" in\n${patched_contract_case}${patched_sarif_case}${patched_annotation_case}esac\nexit 0\n")
write_stub(acts_patched
  "case \"$probe\" in\n${patched_contract_case}${patched_sarif_case}${patched_annotation_case}${patched_call_case}esac\nexit 0\n")

function(expect_pass cxx label)
  crucible_patched_gcc_problem("${cxx}" problem)
  if(NOT problem STREQUAL "")
    message(SEND_ERROR "self_test: ${label} must pass the probes, but the probes gave:\n${problem}")
  endif()
endfunction()

function(expect_refusal cxx label reason)
  crucible_patched_gcc_problem("${cxx}" problem)
  if(problem STREQUAL "")
    message(SEND_ERROR "self_test: the probes must refuse ${label}, but they accept it")
  elseif(NOT problem MATCHES "${reason}")
    message(SEND_ERROR "self_test: the probes refuse ${label} for a different reason:\n${problem}")
  endif()
endfunction()

set(contract_reason "constexpr cache of contracts")
set(memchr_reason "constant evaluation of memchr")
set(sarif_reason "context of a diagnostic to the SARIF output")
set(events_reason "plugin events of the C\\+\\+ front end")
set(initializer_events_reason "plugin events of the folded initializers")
set(closure_captures_reason "capture fields of a closure")
set(annotation_definition_reason "annotation on a declaration of a class that is not its definition")
set(removed_call_reason "keeps the call of an arm for a value that is not constant")

# A ccache masquerade link resolves to the program of the same name that PATH
# holds outside the directory of the link.  Any other compiler is itself.
file(MAKE_DIRECTORY "${WORK}/masquerade" "${WORK}/real" "${WORK}/bin")
write_stub(bin/ccache "exit 1\n")
write_stub(real/c++ "exit 0\n")
file(REMOVE "${WORK}/masquerade/c++")
file(CREATE_LINK "${WORK}/bin/ccache" "${WORK}/masquerade/c++" SYMBOLIC)
set(saved_path "$ENV{PATH}")
set(ENV{PATH} "${WORK}/masquerade:${WORK}/real:${saved_path}")
crucible_real_compiler("${WORK}/masquerade/c++" resolved)
set(ENV{PATH} "${saved_path}")
if(NOT resolved STREQUAL "${WORK}/real/c++")
  message(SEND_ERROR "self_test: a ccache link must resolve to ${WORK}/real/c++, but it resolves to ${resolved}")
endif()
crucible_real_compiler("${WORK}/real/c++" itself)
if(NOT itself STREQUAL "${WORK}/real/c++")
  message(SEND_ERROR "self_test: a compiler that is not a ccache link must resolve to itself, not ${itself}")
endif()

expect_pass("${CXX}" "the compiler of the build (${CXX})")
expect_pass("${WORK}/acts_patched" "a stub that acts as the patched compiler")
expect_refusal("${WORK}/accepts_all" "a stub that accepts every file" "${contract_reason}")
expect_refusal("${WORK}/refuses_all" "a stub that refuses every file" "${contract_reason}")
expect_refusal("${WORK}/refuses_all" "a stub that refuses every file" "${memchr_reason}")
expect_refusal("${WORK}/accepts_all" "a stub that accepts every file" "${sarif_reason}")
expect_refusal("${WORK}/refuses_all" "a stub that refuses every file" "${sarif_reason}")
expect_refusal("${WORK}/warns_only" "a stub that only warns" "${contract_reason}")
expect_refusal("${WORK}/notes_only" "a stub that gives the contract error only as a note" "${contract_reason}")
expect_refusal("${WORK}/prints_only" "a stub that prints the contract error and writes no log" "${contract_reason}")
expect_refusal("${WORK}/lacks_memchr_fix" "a stub without the memchr fix" "${memchr_reason}")
expect_refusal("${WORK}/lacks_sarif_fix" "a stub without the SARIF fix" "${sarif_reason}")
expect_refusal("${WORK}/refuses_all" "a stub that refuses every file" "${events_reason}")
expect_refusal("${WORK}/lacks_plugin_events" "a stub without the plugin events" "${events_reason}")
expect_refusal("${WORK}/lacks_direct_events" "a stub with the previous form of the plugin events" "${events_reason}")
expect_refusal("${WORK}/refuses_all" "a stub that refuses every file" "${initializer_events_reason}")
expect_refusal("${WORK}/lacks_initializer_events" "a stub with only the first four patches"
               "${initializer_events_reason}")
expect_refusal("${WORK}/refuses_all" "a stub that refuses every file" "${closure_captures_reason}")
expect_refusal("${WORK}/lacks_closure_captures" "a stub with only the first five patches" "${closure_captures_reason}")
expect_refusal("${WORK}/refuses_all" "a stub that refuses every file" "${annotation_definition_reason}")
expect_refusal("${WORK}/accepts_all" "a stub that accepts every file" "${annotation_definition_reason}")
expect_refusal("${WORK}/lacks_annotation_rule" "a stub with only the first six patches" "${annotation_definition_reason}")
expect_refusal("${WORK}/warns_on_annotation" "a stub that gives the annotation diagnostic as a warning"
               "${annotation_definition_reason}")
expect_refusal("${WORK}/refuses_all" "a stub that refuses every file" "${removed_call_reason}")
expect_refusal("${WORK}/removes_the_call" "a stub that removes the call of an arm that a later pass can select"
               "${removed_call_reason}")

# A configure of the tree, without the toolchain file, with a compiler that
# lacks a fix, stops at the check after project().  The wrapper runs the
# compiler of the build for everything but the contract probe, which it
# accepts as the stock compiler does, so CMake's own compiler test passes.
if(DEFINED SOURCE)
  write_stub(unpatched_wrapper "case \"$probe\" in\n*contract_cache.cpp) exit 0 ;;\nesac\nexec \"${CXX}\" \"$@\"\n")
  file(REMOVE_RECURSE "${WORK}/refusal")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${SOURCE}" -B "${WORK}/refusal" -G Ninja
            "-DCMAKE_CXX_COMPILER=${WORK}/unpatched_wrapper" -DCRUCIBLE_USE_CCACHE=OFF
    RESULT_VARIABLE refusal_code
    OUTPUT_VARIABLE refusal_output
    ERROR_VARIABLE refusal_output)
  if(refusal_code EQUAL 0 OR NOT refusal_output MATCHES "${contract_reason}")
    message(SEND_ERROR "self_test: a configure with a compiler that lacks the contract fix must stop, but it gave "
                       "the exit status '${refusal_code}' and:\n${refusal_output}")
  endif()
  file(REMOVE_RECURSE "${WORK}/refusal")
endif()
