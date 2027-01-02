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

# BareThreads.cpp defines each function of the raw door of a thread.  The library stands before fixy in the link, so
# the link takes the door from here, and it takes no member of fixy that needs the threads of a C library.  A program
# with no thread links bare_library alone, and its link shows what foundation needs of a C library.
add_library(bare_threads STATIC BareThreads.cpp)
target_link_libraries(bare_threads PUBLIC bare_library fixy foundation)
foreach(library IN ITEMS bare_library bare_threads)
  target_compile_options(${library} PRIVATE -UNDEBUG -fno-stack-protector -fno-tree-loop-distribute-patterns)
endforeach()

# A program with no C library, no start file and no loader, on one of the two libraries.  The link fails when the
# base needs a symbol that bare_library does not give.  The program is position independent, and its library applies the relocations.  CMake
# gives each executable of the tree the option -pie, which wins over an earlier -static-pie, and the program then asks
# for a loader.  So the linker gets the parts of -static-pie.
function(bare_program name library)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE ${library})
  target_compile_options(${name} PRIVATE -UNDEBUG)
  target_link_options(${name} PRIVATE -nostdlib -nostartfiles "LINKER:-static,--no-dynamic-linker,-z,text")
endfunction()

bare_program(test_bare_program bare_library test_bare_program.cpp)
bare_program(test_bare_threads bare_threads test_bare_threads.cpp KernelFaults.cpp)
foreach(program IN ITEMS program threads)
  crucible_script_test(NAME bare_${program}_runs
    COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:test_bare_${program}>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_bare_program.cmake)
endforeach()
crucible_part_test(bare_threads_memory test_bare_threads memory)
crucible_part_test(bare_threads_faults test_bare_threads faults)
crucible_test_reads_emulator(test_bare_threads)
set_tests_properties(bare_program_runs PROPERTIES LABELS "foundation")
set_tests_properties(bare_threads_runs bare_threads_memory bare_threads_faults PROPERTIES LABELS "fixy")

# The times of the threads of this folder and of the ones of the C library, from one source.  No test runs them.
# Like each bench, they have no memory helper, whose thread and memory would stand in the numbers.
bare_program(bare_thread_times bare_threads thread_times.cpp)
add_executable(hosted_thread_times thread_times.cpp HostedMain.cpp)
target_link_libraries(hosted_thread_times PRIVATE fixy foundation)
target_compile_options(hosted_thread_times PRIVATE -UNDEBUG)
set_target_properties(bare_thread_times hosted_thread_times PROPERTIES CRUCIBLE_HAS_NO_MEMORY_HELPER TRUE)
