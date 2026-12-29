# The proof of the order of the float operations of the kernels.
#
# The kernels of foundation/core/Reduce.h, Scan.h and Product.h and of
# crucible/mimic/cpu/Kernels.h compile into one shared library for each of the
# levels x86-64-v2, x86-64-v3 and x86-64-v4.  Two forms check each library
# against the orders that the headers state (stated_order.h and
# order_cases.h):
#   order_on_processor_*   each case runs on this processor with drawn values,
#                          and each output has the bits of the stated order
#   order_in_model_*       each proved case runs in a formal model of x86-64
#                          with an expression in the place of each float, and
#                          each output is the stated expression
#   order_controls_*       kernels with a known fault, which each form must see
# The processor form runs in each landing.  The model form keeps the result of
# a proof, and it runs again when an input of the proof changes
# (prove_order.py).
#
# The flags of a preset change no byte of a library of kernels, so only the
# preset default has the tests.

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64" OR CMAKE_CROSSCOMPILING)
  message(STATUS "order_proof: the libraries target x86-64-v2 to x86-64-v4, and this build is for ${CMAKE_SYSTEM_PROCESSOR}")
  return()
endif()
if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug" OR NOT CRUCIBLE_SANITIZE OR CRUCIBLE_BENCH OR CRUCIBLE_FUZZ
   OR CRUCIBLE_SYNTAX_ONLY)
  return()
endif()

# The compile rule of the directory holds no flag of crucible_dialect, because
# a library of kernels takes no sanitizer flag (cmake/SharedFlags.cmake).
crucible_leave_out_flags(crucible_dialect)

include(${CMAKE_SOURCE_DIR}/cmake/SailX86.cmake)
crucible_sail_x86(sail_x86_model)

# A library of kernels holds the code of a Release build in each build type:
# crucible_release_code_target() gives it the code flags of the tree, and it
# links no library of the build, whose flags can hold a sanitizer.  So each
# library compiles the base sources that its kernels call with its own flags.
# It also holds the memory functions of the base, so its code calls no
# function outside of it.  -g0 keeps the numbers of the source lines out of
# the file, so a change that moves only a comment gives the same bytes.
set(ORDER_KERNEL_LEVELS v2 v3 v4)
set(ORDER_CONTROL_LEVELS v3 v4)
set(_order_base_sources
  ${CRUCIBLE_HANDLER_SOURCES}
  ${CMAKE_SOURCE_DIR}/src/foundation/SlotCell.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/ThreadSlot.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/AbiRecords.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/Auxiliary.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/Elf.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/Fork.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/Hypervisor.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/SpinHint.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/ThreadExit.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/Vdso.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/WaitBudget.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/WaitEngine.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/WakeWord.cpp)

# The code of a Release build at a level.  A vector of more lanes than a
# register of the level passes in memory, and the dialect gives each unit of
# the tree -Wno-psabi for it (193b).
function(order_release_code target optimization level)
  target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/include ${CMAKE_SOURCE_DIR}/test)
  target_compile_options(${target} PRIVATE
    -Wno-psabi ${optimization} -march=x86-64-${level} -g0 -fno-sanitize=all
    -freflection -fcontracts -fannotations-on-definition-only -fcontract-evaluation-semantic=observe)
  crucible_release_code_target(${target})
  target_link_libraries(${target} PRIVATE crucible_warnings)
endfunction()

# The memory functions of the base for a level, with the flags of the target
# foundation_memory (CMakeLists.txt).
foreach(_level IN LISTS ORDER_KERNEL_LEVELS)
  add_library(order_memory_${_level} OBJECT ${CMAKE_SOURCE_DIR}/src/foundation/os/Memory.cpp)
  set_target_properties(order_memory_${_level} PROPERTIES POSITION_INDEPENDENT_CODE ON)
  order_release_code(order_memory_${_level} -O3 ${_level})
  target_compile_options(order_memory_${_level} PRIVATE
    -DNDEBUG -ffreestanding -fno-tree-loop-distribute-patterns -falign-functions=64)
endforeach()

# A library of kernels at a level, and the table of its instructions.  The
# disassembly of a library takes some seconds, so it is a step of the build.
function(order_kernel_library name level)
  add_library(${name} SHARED ${ARGN} ${_order_base_sources} $<TARGET_OBJECTS:order_memory_${level}>)
  set_target_properties(${name} PROPERTIES POSITION_INDEPENDENT_CODE ON DEFINE_SYMBOL "")
  order_release_code(${name} -O3 ${level})
  target_compile_options(${name} PRIVATE -DNDEBUG)
  target_link_options(${name} PRIVATE -fno-sanitize=all "LINKER:--gc-sections" "LINKER:-z,defs"
                                      "LINKER:--build-id=none")
  # A test that names the file of the library runs its code, so the test needs
  # a host of the level (cmake/TestLevel.cmake).
  set_target_properties(${name} PROPERTIES ${CRUCIBLE_X86_LEVEL_NEED_PROPERTY} ${level})
  set(_table ${CMAKE_CURRENT_BINARY_DIR}/${name}.instructions)
  set(_script ${CMAKE_CURRENT_SOURCE_DIR}/instruction_table.py)
  add_custom_command(OUTPUT ${_table}
    COMMAND ${CRUCIBLE_PYTHON3} -B ${_script} ${CMAKE_SOURCE_DIR} $<TARGET_FILE:${name}> ${_table}
    DEPENDS ${name} ${_script} ${CMAKE_SOURCE_DIR}/utils/assay/readers/objdump.py
            ${CMAKE_SOURCE_DIR}/utils/assay/readers/elf.py
    COMMENT "Reading the instructions of ${name}"
    VERBATIM)
  add_custom_target(${name}_table ALL DEPENDS ${_table})
endfunction()

foreach(_level IN LISTS ORDER_KERNEL_LEVELS)
  order_kernel_library(order_kernels_${_level} ${_level}
    kernel_library.cpp kernels_reduce.cpp kernels_scan.cpp kernels_product.cpp kernels_backend_product.cpp
    kernels_backend_select.cpp kernels_backend_difference.cpp kernels_backend_scale.cpp
    ${CMAKE_SOURCE_DIR}/src/mimic/cpu/Kernels.cpp)
endforeach()
# The controls hold the instructions of x86-64-v3 and of x86-64-v4.
foreach(_level IN LISTS ORDER_CONTROL_LEVELS)
  order_kernel_library(order_controls_${_level} ${_level} controls.cpp)
endforeach()

# The kernels under test have the code flags of a Release unit of the tree, as
# the constant-time tests have (cmake/CodeFlagsCheck.cmake).
crucible_script_test(NAME order_kernel_flags
  COMMAND ${CMAKE_COMMAND} -DBUILD_DIR=${CMAKE_BINARY_DIR}
          -DTARGETS=order_kernels_v2,order_kernels_v3,order_kernels_v4,order_controls_v3,order_controls_v4
          -P ${CMAKE_SOURCE_DIR}/cmake/CodeFlagsCheck.cmake)
crucible_script_test(NAME order_instruction_table_self_test
  COMMAND ${CRUCIBLE_PYTHON3} ${CMAKE_CURRENT_SOURCE_DIR}/instruction_table.py ${CMAKE_SOURCE_DIR} --self-test)
crucible_script_test(NAME order_kept_result_self_test
  COMMAND ${CRUCIBLE_PYTHON3} ${CMAKE_CURRENT_SOURCE_DIR}/prove_order.py ${CMAKE_SOURCE_DIR} --self-test)

# The processor form, with the flags of the other tests of the build.
function(order_program name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE fixy)
  target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/test)
  target_compile_options(${name} PRIVATE -UNDEBUG ${CRUCIBLE_SAN_COMPILE_FLAGS})
  target_link_options(${name} PRIVATE ${CRUCIBLE_SAN_LINK_FLAGS})
endfunction()

order_program(order_check_on_processor check_on_processor.cpp order_cases.cpp)
foreach(_level IN LISTS ORDER_KERNEL_LEVELS)
  crucible_script_test(NAME order_on_processor_${_level}
    COMMAND $<TARGET_FILE:order_check_on_processor> $<TARGET_FILE:order_kernels_${_level}>)
endforeach()
order_program(order_check_controls_on_processor check_controls_on_processor.cpp order_cases.cpp)
foreach(_level IN LISTS ORDER_CONTROL_LEVELS)
  crucible_script_test(NAME order_controls_on_processor_${_level}
    COMMAND $<TARGET_FILE:order_check_controls_on_processor> $<TARGET_FILE:order_controls_${_level}>)
endforeach()
# A program and the library that it loads share each process-wide object that
# the two name, also when the program has a sanitizer and the library has none.
# So each such object has one size on the two sides.
foreach(_level IN LISTS ORDER_KERNEL_LEVELS)
  crucible_script_test(NAME order_shared_objects_${_level}
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DPROGRAM=$<TARGET_FILE:order_check_on_processor>
            -DLIBRARY=$<TARGET_FILE:order_kernels_${_level}>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_shared_objects.cmake)
endforeach()

# The model form.  The prover steps some hundred thousand instructions for each
# kernel, and each step allocates numbers of GMP.  So it holds the code of a
# Release build in each build type, with no sanitizer, as the libraries of
# kernels do.
add_executable(order_prover
  prove_order.cpp prove_case.cpp order_cases.cpp order_terms.cpp x86_code.cpp x86_recorder.cpp x86_model.cpp
  ${_order_base_sources} $<TARGET_OBJECTS:order_memory_v2>
  ${CMAKE_SOURCE_DIR}/src/fixy/check/Check.cpp
  ${CMAKE_SOURCE_DIR}/src/fixy/os/Args.cpp
  ${CMAKE_SOURCE_DIR}/src/fixy/os/Loader.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/GuardedRegion.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/Heap.cpp
  ${CMAKE_SOURCE_DIR}/src/foundation/os/RangeEnd.cpp)
order_release_code(order_prover -O2 v2)
target_compile_options(order_prover PRIVATE -UNDEBUG)
target_link_libraries(order_prover PRIVATE sail_x86_model)
target_link_options(order_prover PRIVATE -fno-sanitize=all "LINKER:--gc-sections" "LINKER:--build-id=none")

# order_model_test(LIBRARY LEVEL PART...) registers one part of the model form.
# A part takes some seconds on a loaded host.
function(order_model_test library level)
  list(JOIN ARGN "_" _part)
  crucible_script_test(NAME order_in_model_${level}_${_part}
    COMMAND ${CRUCIBLE_PYTHON3} ${CMAKE_CURRENT_SOURCE_DIR}/prove_order.py ${CMAKE_SOURCE_DIR}
            $<TARGET_FILE:order_prover> $<TARGET_FILE:${library}>
            ${CMAKE_CURRENT_BINARY_DIR}/${library}.instructions $<TARGET_FILE:sail_x86_model> ${level} ${ARGN})
endfunction()

# The numbers of the kernels are those of the enumeration Kernel
# (kernel_call.h).  The last part of each type goes to the last kernel of the
# type, so it takes each kernel that the enumeration gains.
foreach(_level IN LISTS ORDER_KERNEL_LEVELS)
  foreach(_range "0;6" "7;11" "12;15" "16;19" "20;21" "22;22" "23;24" "25;27" "28;30" "31;last")
    order_model_test(order_kernels_${_level} ${_level} float ${_range})
  endforeach()
  foreach(_range "0;8" "9;13" "14;17" "18;21" "22;last")
    order_model_test(order_kernels_${_level} ${_level} double ${_range})
  endforeach()
endforeach()
foreach(_level IN LISTS ORDER_CONTROL_LEVELS)
  order_model_test(order_controls_${_level} ${_level} control)
endforeach()
