#pragma once

// The other units of test_os_memory.  On x86_64 the build compiles
// memory_unit_baseline.cpp for x86-64, memory_unit_v2.cpp for x86-64-v2,
// memory_unit_v3.cpp for x86-64-v3 and memory_unit_wide.cpp for x86-64-v4.
// Each unit runs the check suite of memory_checks.h on the forms of its own
// level, because the forms are in the inline namespace of each target.  The
// unit of the test takes the level of its preset.  The program runs the v3
// unit only on a host with x86-64-v3 or v4, and the wide unit only on a host
// with x86-64-v4.

namespace crucible::test {

void run_memory_checks_of_baseline_unit() noexcept;
void run_memory_checks_of_v2_unit() noexcept;
void run_memory_checks_of_v3_unit() noexcept;
void run_memory_checks_of_wide_unit() noexcept;

}  // namespace crucible::test
