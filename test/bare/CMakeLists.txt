# Programs of the base with no C library (test/bare/BareLibrary.h).
#
# The runtime of a sanitizer and the one of a profile need a C library.  AddressSanitizer and ThreadSanitizer act
# only in a Debug build, so these programs exist only in a Release build with no strict UBSan and no profile.  A parse
# links nothing, so both parse presets read the units too, and the one for aarch64 is the only preset that reads the
# arms of that architecture.
if(NOT CRUCIBLE_SYNTAX_ONLY
   AND (NOT CMAKE_BUILD_TYPE STREQUAL "Release" OR CRUCIBLE_UBSAN_STRICT OR NOT CRUCIBLE_PGO STREQUAL "off"))
  return()
endif()

# The first functions of the library run before the thread pointer has a value, so they hold no canary.  GCC turns
# a loop over a text into a call of strlen, which no library here gives.
add_library(bare_library STATIC BareLibrary.cpp)
target_link_libraries(bare_library PUBLIC foundation)
target_compile_options(bare_library PRIVATE -UNDEBUG -fno-stack-protector -fno-tree-loop-distribute-patterns)

# A program with no C library, no start file and no loader.  The link fails when the base needs a symbol that
# bare_library does not give.  The program is position independent, and its library applies the relocations.  CMake
# gives each executable of the tree the option -pie, which wins over an earlier -static-pie, and the program then asks
# for a loader.  So the linker gets the parts of -static-pie.
function(bare_program name)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE bare_library)
  target_compile_options(${name} PRIVATE -UNDEBUG)
  target_link_options(${name} PRIVATE -nostdlib -nostartfiles "LINKER:-static,--no-dynamic-linker,-z,text")
endfunction()

bare_program(test_bare_program)
crucible_script_test(NAME bare_program_runs
  COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:test_bare_program>
          -P ${CMAKE_CURRENT_SOURCE_DIR}/check_bare_program.cmake)
set_tests_properties(bare_program_runs PROPERTIES LABELS "foundation")
