# Tests of the model checker (test/model/Runtime.h).
#
# The compiler turns each access of a unit with -fsanitize=thread into a call, and
# the runtime of the model checker takes these calls in place of libtsan.  So the
# tests belong to the preset tsan, and each other preset leaves them out.  The
# switch of the fibers is code for x86-64.
if(NOT CRUCIBLE_TSAN OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  return()
endif()

# A target takes the options of its libraries in their order.  These two libraries
# come after the ones of the base, so their option removes the one of the
# sanitizer.  A unit of the runtime then has no instrumentation, and no link takes
# libtsan.
add_library(crucible_model_no_sanitizer INTERFACE)
target_compile_options(crucible_model_no_sanitizer INTERFACE -fno-sanitize=all)
add_library(crucible_model_no_libtsan INTERFACE)
target_link_options(crucible_model_no_libtsan INTERFACE -fno-sanitize=all)

# The runtime is a shared library, so it shares no inline function with a test.  It
# compiles its own copy of the handler sources, of the memory symbols and of the doors
# that it uses, because the archives of the base have the instrumentation.  -O2 makes a
# search faster.  The memory symbols take the flags of foundation_memory.
set(_model_door_sources
  fixy/os/CounterTrap.cpp fixy/os/Futex.cpp fixy/os/RangeSnapshot.cpp fixy/os/RawThread.cpp fixy/os/ThreadBlock.cpp
  foundation/os/Auxiliary.cpp foundation/os/GuardedRegion.cpp foundation/os/MemoryReport.cpp
  foundation/os/RangeEnd.cpp)
list(TRANSFORM _model_door_sources PREPEND ${CMAKE_SOURCE_DIR}/src/)
set(_model_memory ${CMAKE_SOURCE_DIR}/src/foundation/os/Memory.cpp)
set_source_files_properties(${_model_memory} PROPERTIES
  COMPILE_OPTIONS "-ffreestanding;-fno-tree-loop-distribute-patterns;-falign-functions=64")
add_library(crucible_model SHARED Runtime.cpp ${CRUCIBLE_HANDLER_SOURCES} ${_model_door_sources} ${_model_memory})
target_include_directories(crucible_model PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(crucible_model PRIVATE crucible_dialect crucible_model_no_sanitizer
                                             crucible_model_no_libtsan)
target_compile_options(crucible_model PRIVATE -O2)
set_target_properties(crucible_model PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# The functions that the link gives to Doors.cpp.  A name that no library defines
# stops the link, because Doors.cpp calls the function too, apart from the three checked
# copies.  The first list has the
# functions of the C library, and the second one those of the base: the futex door of
# fixy/os/Futex.h, the one function under the raw system calls, and the clock doors of
# foundation/os/Vdso.h.  The runtime links with no wrap, so it calls the first ones.
add_library(crucible_model_wraps INTERFACE)
foreach(_name IN ITEMS malloc aligned_alloc calloc free pthread_key_create pthread_setspecific
                       __cxa_thread_atexit_impl
                       __memcpy_chk __memmove_chk __memset_chk
                       pthread_create pthread_atfork fork kill dlopen atexit at_quick_exit _exit)
  target_link_options(crucible_model_wraps INTERFACE "LINKER:--wrap=${_name}")
endforeach()
set(_model_base_names
  ISSUE=_ZN10foundation2os6detail13PrimitiveDoor6issue_ENS0_7SyscallENS0_4WordES4_S4_S4_S4_S4_
  READ_VDSO_CLOCK=_ZN10foundation2os15read_vdso_clockEi
  READ_KERNEL_CLOCK=_ZN10foundation2os17read_kernel_clockEi
  WAIT_ON=_ZN4fixy5futex6detail7wait_onENS_8GrantKeyILNS_4atom7syscall9SyscallIdE25EEERN10foundation4core6AtomicIjvEEjNS8_6OptionINS0_8DeadlineEEE
  WAKE_AT=_ZN4fixy5futex6detail7wake_atENS_8GrantKeyILNS_4atom7syscall9SyscallIdE25EEEN10foundation4core2IdINS0_14WordAddressTagEmEEj
  WAKE_WAITERS=_ZN4fixy5futex6detail12wake_waitersENS_8GrantKeyILNS_4atom7syscall9SyscallIdE25EEERKN10foundation4core6AtomicIjvEEj)
add_library(crucible_model_program OBJECT Doors.cpp)
target_link_libraries(crucible_model_program PUBLIC fixy)
foreach(_name IN LISTS _model_base_names)
  target_compile_definitions(crucible_model_program PRIVATE CRUCIBLE_MODEL_${_name})
  string(REGEX REPLACE "^[A-Z_]+=" "" _name "${_name}")
  target_link_options(crucible_model_wraps INTERFACE "LINKER:--wrap=${_name}")
endforeach()

# One test of the model checker.  The limit of ten seconds is a part of the design:
# a test takes sizes whose search ends in that time.  It is a limit of CPU time (the CPU
# limit of a test of utils/assay/loop/teststep.py), because a busy host makes a search
# slower and not longer.  A search runs its threads as fibers of one thread, so a program
# that does not end comes to the limit too.  A busy host can double the CPU time, so a
# search of more than about 3 seconds splits.  Each further argument is the name of a part
# of the program, which runs as the test NAME_PART (is_part_run of Litmus.h).  The argument
# PART=COUNT splits the searches of a part, which have a bound of the preemptions.  It runs
# as the tests NAME_PART_0 up to COUNT - 1, and together they take each execution
# (SearchPart of Runtime.h).
# The runtime sets the static data of the program back before each search, so the
# program has no memory helper: a thread of the kernel would read that data, and the
# static tables of the allocator make each search 16 ms longer.
function(model_test name)
  add_executable(${name} ${name}.cpp)
  set_target_properties(${name} PROPERTIES CRUCIBLE_HAS_NO_MEMORY_HELPER TRUE)
  target_link_libraries(${name} PRIVATE crucible_model_program crucible_model crucible_model_wraps
                                        crucible_model_no_libtsan)
  target_compile_options(${name} PRIVATE -UNDEBUG)
  # The pause of a spin is a call of the runtime (CRUCIBLE_SPIN_PAUSE of
  # foundation/Platform.h).  No other target has this definition.
  target_compile_definitions(${name} PRIVATE CRUCIBLE_MODEL_CHECK=1)
  if(CMAKE_TEST_LAUNCHER)
    set_property(TARGET ${name} APPEND PROPERTY TEST_LAUNCHER --cpu-limit 10)
  endif()
  # The check of the orders and the report of a failure read the debug lines (Lines.h).
  crucible_near_target(${name})
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES LABELS "model")
  foreach(_part IN LISTS ARGN)
    if(_part MATCHES "^(.+)=([0-9]+)$")
      set(_part "${CMAKE_MATCH_1}")
      set(_count "${CMAKE_MATCH_2}")
      math(EXPR _last "${_count} - 1")
      foreach(_index RANGE ${_last})
        add_test(NAME ${name}_${_part}_${_index} COMMAND ${name} ${_part} ${_index} ${_count})
        set_tests_properties(${name}_${_part}_${_index} PROPERTIES LABELS "model")
      endforeach()
    else()
      add_test(NAME ${name}_${_part} COMMAND ${name} ${_part})
      set_tests_properties(${name}_${_part} PROPERTIES LABELS "model")
    endif()
  endforeach()
endfunction()

model_test(test_model_litmus)
model_test(test_model_state)
model_test(test_model_copies)
model_test(test_model_axioms odd_numbers barriers)
model_test(test_model_event_count orders)
model_test(test_model_park_word orders)
model_test(test_model_park_barrier drain late)
model_test(test_model_nap_word orders)
model_test(test_model_sleeper_word orders)
model_test(test_model_seat_turns calls=3 threads=3 ends owner=3 short)
model_test(test_model_spsc_ring)
model_test(test_model_merge_channel orders)
model_test(test_model_parked_merge ends no-join answers box_answers two_items=2)
model_test(test_model_merge_late_join lanes two_pools boxes withdrawal no-join)
model_test(test_model_broadcast_ring orders)
model_test(test_model_broadcast_channel orders)
model_test(test_model_chunk_loop orders closes)
model_test(test_model_channel_farm)
model_test(test_model_channel_end)
model_test(test_model_channel_owner)
model_test(test_model_turn_lines)
model_test(test_model_stream_ring count_apart takes words)
model_test(test_model_atomic_snapshot)
# The headers of the product that a model test includes.  They take only names of the base.
foreach(_name IN ITEMS test_model_copied_floors test_model_mark_queue test_model_publication_slot
                       test_model_record_room)
  model_test(${_name})
  target_include_directories(${_name} PRIVATE ${CMAKE_SOURCE_DIR}/include)
endforeach()
model_test(test_model_chase_lev_deque)
model_test(test_model_sleep_roster)
model_test(test_model_sleep_roster_orders last_orders)
model_test(test_model_pool_tickets two_calls=2)
model_test(test_model_range_call)
model_test(test_model_heap_seat first_orders last_orders)
model_test(test_model_chunks_at_rest)
model_test(test_model_run_box two_heaps claim first_orders last_orders)
model_test(test_model_large_space)
model_test(test_model_look)
model_test(test_model_held_memory)
model_test(test_model_recall_gate owners rests quiet_flips forks)
model_test(test_model_returned_blocks)
model_test(test_model_segment_turns two_rows=3)
model_test(test_model_range_table orders four_threads)
