# The programs of `loop speed`: benches that a landing compares with the ones of main (utils/assay/loop/speed.py).
#
# bench/CMakeLists.txt compiles each bench for the processor of the host, in a build of its own.  A program of this file
# takes the flags of the preset release-v3, so it measures the code that the product runs, and the gate builds that
# preset for each change of the code.

# The links of each bench, each with another order of its sections.  The count is ORDERS of speed.py.
set(CRUCIBLE_SPEED_ORDERS 9)
set(CRUCIBLE_SPEED_DIRECTORY "${CMAKE_BINARY_DIR}/speed")

# Add the bench NAME of bench/ with a claim of CORES cores: one object, and one program for each order.  A program has no
# debug information, because the cache of `loop speed` keeps a copy of it.
function(crucible_speed_program name cores)
  add_library(speed_${name} OBJECT "${CMAKE_SOURCE_DIR}/bench/${name}.cpp")
  target_link_libraries(speed_${name} PRIVATE crucible)
  target_compile_options(speed_${name} PRIVATE -fno-omit-frame-pointer -falign-loops=64)
  target_compile_definitions(speed_${name} PRIVATE CRUCIBLE_BENCH CRUCIBLE_BENCH_CORES=${cores} ${ARGN})
  foreach(_order RANGE 1 ${CRUCIBLE_SPEED_ORDERS})
    add_executable(speed_${name}_${_order} "$<TARGET_OBJECTS:speed_${name}>")
    target_link_libraries(speed_${name}_${_order} PRIVATE crucible)
    target_link_options(speed_${name}_${_order} PRIVATE "LINKER:--shuffle-sections=${_order}" "LINKER:--strip-debug")
    set_target_properties(speed_${name}_${_order} PROPERTIES LINKER_LANGUAGE CXX OUTPUT_NAME "${name}.${_order}"
      RUNTIME_OUTPUT_DIRECTORY "${CRUCIBLE_SPEED_DIRECTORY}" CRUCIBLE_HAS_NO_MEMORY_HELPER TRUE)
  endforeach()
  set_property(GLOBAL APPEND_STRING PROPERTY CRUCIBLE_SPEED_LINES "${name} ${cores}\n")
endfunction()

# Write the names of the benches with their cores, which speed.py reads.
function(crucible_write_speed_programs)
  get_property(_lines GLOBAL PROPERTY CRUCIBLE_SPEED_LINES)
  file(CONFIGURE OUTPUT "${CRUCIBLE_SPEED_DIRECTORY}/programs.txt" CONTENT "${_lines}" @ONLY)
endfunction()
