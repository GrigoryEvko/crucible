# The probe unit of the core families.
#
# core_shapes.cpp pairs each hot operation of include/foundation/core with
# the raw form that it replaces.  The rule codegen-shapes
# (utils/assay/guard/engines/elf/codegen_shapes.py) compiles the unit with the
# command of the object of this directory in the compile database, reads the
# disassembly, and compares the two functions of each pair.  The build
# compiles the object too, and the quarantine plugin, the warnings and the
# compile budgets then see the unit.
#
# The object takes the flags of the foundation library in each build: it
# links crucible_dialect, it takes the checks that the root CMakeLists.txt
# gives only to a static library (CRUCIBLE_LIBRARY_CHECKS), and that file
# makes each library of the tree position-independent.
# Each preset then compiles the two functions of a pair with its own level,
# sanitizer, hardening flags and contract semantic, and the rule compares the
# pair with the flags of that build.  The rule replaces the target words of
# the build, such as -march=native, with each target of a fixed list:
# x86-64, x86-64-v3 and x86-64-v4.  Thus each host gives the same verdict.
# The rule refuses a probe object with code flags that are not the code flags
# of the units of the foundation library, other than the target words.
#
# The expectations are for x86_64.  On another architecture, the directory
# builds no object, and the rule does not apply.

if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  return()
endif()

add_library(core_shape_probes OBJECT core_shapes.cpp)
target_include_directories(core_shape_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(core_shape_probes PRIVATE crucible_dialect)
target_compile_options(core_shape_probes PRIVATE ${CRUCIBLE_LIBRARY_CHECKS})

# The probes of the checks that read the code of the optimizer.  Each build
# compiles them, so the quarantine plugin, the warnings and the compile budgets
# see each unit.
add_library(spsc_pop_probes OBJECT spsc_pop.cpp)
target_include_directories(spsc_pop_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(spsc_pop_probes PRIVATE crucible_dialect)
add_library(visit_body_probes OBJECT visit_bodies.cpp)
target_include_directories(visit_body_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(visit_body_probes PRIVATE crucible_dialect)
add_library(fresh_push_probes OBJECT fresh_push.cpp)
target_include_directories(fresh_push_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(fresh_push_probes PRIVATE crucible_dialect)
add_library(constant_copy_probes OBJECT constant_copy.cpp)
target_include_directories(constant_copy_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(constant_copy_probes PRIVATE crucible_dialect)
add_library(hot_frame_probes OBJECT hot_frames.cpp)
target_link_libraries(hot_frame_probes PRIVATE crucible)
add_library(bound_loop_probes OBJECT bound_loops.cpp)
target_include_directories(bound_loop_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(bound_loop_probes PRIVATE crucible_dialect)
add_library(store_fence_probes OBJECT store_fences.cpp)
target_include_directories(store_fence_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(store_fence_probes PRIVATE crucible_dialect)
add_library(text_equal_probes OBJECT text_equal.cpp)
target_include_directories(text_equal_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(text_equal_probes PRIVATE crucible_dialect)
add_library(run_door_probes OBJECT run_doors.cpp)
target_include_directories(run_door_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(run_door_probes PRIVATE crucible_dialect)
add_library(try_form_probes OBJECT try_form_callers.cpp)
target_include_directories(try_form_probes PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(try_form_probes PRIVATE crucible_dialect)
add_library(memory_link_probe OBJECT memory_link.cpp)
target_include_directories(memory_link_probe PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(memory_link_probe PRIVATE crucible_dialect)

# The checks of the code of the optimizer.  Each one reads the code of -O2 or
# -O3 and refuses a build at a different level, so only a release build has
# these tests.
if(CMAKE_BUILD_TYPE MATCHES "Release")
  # The steady loop of a session send on a local handle.  The check compiles
  # session_send.cpp with the command of core_shapes.cpp, and it refuses a call
  # and each read of memory other than the slot of the thread in that loop
  # (test/shape/check_session_send.py).
  crucible_script_test(NAME session_send_steady_loop
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_session_send.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The loops of one block of the refill and of the flush of the allocator.
  # The check compiles Refill.cpp and Flush.cpp with their own commands, and it
  # refuses a setcc or more than ten instructions in the loop of one block of
  # take_slots_, and a call or a read of memory other than the block of the run
  # in the loop of one block of give_back_stretches_
  # (test/shape/check_alloc_loops.py).
  crucible_script_test(NAME alloc_block_loops
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_alloc_loops.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The empty pop of the SPSC ring.  spsc_pop.cpp holds a consumer that spins
  # on a pop and a producer that spins on a push.  The check compiles it with
  # its own command, and it refuses a call in the steady loop of the empty pop:
  # the reload of the head stays in line (the reloads of
  # fixy/concurrent/SpscRing.h).  The push keeps its cold reload of the tail,
  # so the control must call it.  The deferred pop asks for the lines ahead of
  # an interval of eight lines, and not for those of an interval past the
  # limit (test/shape/check_spsc_pop.py).
  crucible_script_test(NAME spsc_empty_pop_loop
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_spsc_pop.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The body of a visit in place of a stream ring.  visit_bodies.cpp visits two
  # rings whose consumer takes the lines that it read, and one ring that takes
  # none.  The check compiles it with its own command, and it refuses a visit
  # that does not hold its body three times (test/shape/check_visit_bodies.py).
  crucible_script_test(NAME stream_visit_bodies
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_visit_bodies.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The push of an item that its caller built right before.  fresh_push.cpp
  # builds items of 32 bytes with members of 8 and of 4 bytes and pushes them.
  # The check compiles it with its own command, and it refuses a load of the
  # item that is wider than the stores of its members
  # (test/shape/check_fresh_push.py).
  crucible_script_test(NAME fresh_push_loads
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_fresh_push.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The copy of a constant count that the next copy reads.  constant_copy.cpp
  # copies items of 24 to 56 bytes into its frame and out of it again.  The
  # check compiles it with its own command, and it refuses two stores of a copy
  # that share a byte.  The copy of the compiler of 28 bytes has such stores, so
  # it is the control (test/shape/check_constant_copy.py).
  crucible_script_test(NAME constant_copy_overlaps
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_constant_copy.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The doors that copy and fill a run.  run_doors.cpp holds one call of each
  # door.  The check compiles it with its own command and holds the count of the
  # instructions of each one: a copy and a fill of a small fixed extent stand in
  # line, and each other one is one call of the function that its facts name
  # (test/shape/check_run_doors.py).
  crucible_script_test(NAME run_door_shapes
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_run_doors.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The link of the memory unit.  A program that includes the typed entries and
  # holds no src/foundation/os/Memory.cpp would take memmove from the C library
  # with no error.  The check links memory_link.cpp as a program and as a shared
  # library without that file, and each link must fail at the reference of the
  # entries to it (test/shape/check_memory_link.py).  The check reads the link
  # commands of Ninja, so another generator registers no test.
  if(CMAKE_GENERATOR MATCHES "Ninja")
    crucible_script_test(NAME memory_unit_link
      COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_memory_link.py ${CMAKE_BINARY_DIR} ${CMAKE_MAKE_PROGRAM}
              $<TARGET_OBJECTS:memory_link_probe>)
  endif()

  # The frames of the hot paths.  hot_frames.cpp holds one probe for each hot
  # path, and the check compiles it with its own command and reads the entry
  # block of each listed function: a call of Vigil::dispatch_op saves no
  # register and does not realign the stack.  One control pushes its registers,
  # and one control moves a register to the stack, so the check reads each form
  # of a save (test/shape/check_frames.py).
  crucible_script_test(NAME hot_path_frames
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_frames.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The loops over a type that states a bound.  A Ranged states its bound with
  # an assume at each read, and no step of a vector loop over a run of them may
  # test it.  The control states its bound with a plain comparison, and its
  # loop keeps the branch (test/shape/check_bound_loops.py).
  crucible_script_test(NAME bound_type_loops
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_bound_loops.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The store fence of the memory forms.  A store past the caches is weakly
  # ordered, and no test of the bytes sees a missing fence.  The check compiles
  # store_fences.cpp at each x86-64 level and reads each path: a fence stands
  # between such a store and the end of the function or a release store, and
  # the control with no fence is refused (test/shape/check_store_fences.py).
  # On aarch64 each store of the forms goes through the caches, and this
  # directory builds nothing there.
  crucible_script_test(NAME memory_store_fences
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_store_fences.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The == of two texts.  text_equal.cpp compares a text with texts of 1 to 33
  # characters that GCC knows, with ten names in turn, and with a text that
  # only the run knows.  The check compiles it with its own command.  It
  # refuses a call or a loop over the characters in a compare with a known text
  # of at most 32 characters, and it counts the instructions of each probe.  A
  # compare with each other text is one call (test/shape/check_text_equal.py).
  crucible_script_test(NAME text_equal_shape
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_text_equal.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The compiler itself.  GCC 16 without the patch 0019 of
  # utils/toolchain/gcc/patches can give a wrong answer for a plain question
  # about a known count.  is_known_count_ of foundation/core/MemoryCalls.h asks
  # in a form that needs no patch.  cmake/probes/constant_question.cpp
  # includes no header of the project.  The check compiles it with the command
  # of text_equal.cpp, runs it and reads the summary that the inliner writes, so
  # a failure names a change of the compiler
  # (test/shape/check_constant_question.py).
  crucible_script_test(NAME gcc_constant_question
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_constant_question.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The place of the C symbols of memory.  A path that runs over the end of a
  # page of code is slower, and the link order places a symbol.  The check
  # compiles src/foundation/os/Memory.cpp at each x86-64 level and reads the
  # size and the alignment of each symbol with a body: the symbol stands whole
  # in one page at each link order.  At x86-64-v4 it also reads the place of
  # each block of a copy (test/shape/check_symbol_places.py).
  crucible_script_test(NAME memory_symbol_places
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_symbol_places.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

  # The section of the hot functions of the product.  GCC puts a function that
  # always calls a cold function into the cold section, and it compiles it for
  # size.  The check reads the objects of the build, and it refuses a stage of
  # the background pipeline there, and a caller of a try form of the base in
  # try_form_callers.cpp (test/shape/check_hot_sections.py).  A build
  # with a profile has no such test, because its profile can place a function
  # that ran rarely in the cold section, and that is right.
  if(CRUCIBLE_PGO STREQUAL "off")
    crucible_script_test(NAME hot_code_sections
      COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_hot_sections.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})
  endif()
endif()

# The undefined flags of the base libraries.  The manuals leave some flags
# undefined after some instructions, such as the sign flag after a multiply,
# so a branch on such a flag can differ between two processors.  The check
# reads each object of the base libraries at the level of the build, and it
# refuses a read of such a flag.  The walk works inside one function only
# (test/shape/check_undefined_flags.py).  The check assembles the control
# undefined_flags.s in the same run, and it must find each planted read there.
crucible_script_test(NAME undefined_flags
  COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_undefined_flags.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})

# The inline string instructions of a build with a sanitizer.  A memcpy or a
# memset that GCC expands into rep movs or rep stos has no check of
# ThreadSanitizer and no check of the memory symbols, so no object of such a
# build holds one (test/shape/check_string_instructions.py).  The control
# string_instructions.cpp holds one in an asm statement, and the check must
# find it.
if(_crucible_sanitizers)
  add_library(string_instruction_control OBJECT string_instructions.cpp)
  target_include_directories(string_instruction_control PRIVATE ${CMAKE_SOURCE_DIR}/include)
  target_link_libraries(string_instruction_control PRIVATE crucible_dialect)
  crucible_script_test(NAME sanitizer_string_instructions
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/check_string_instructions.py ${CMAKE_BINARY_DIR} ${CMAKE_SOURCE_DIR})
endif()
