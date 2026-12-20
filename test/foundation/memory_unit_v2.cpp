// The unit of test_os_memory at x86-64-v2: the forms with chunks of 16 bytes
// of SSE4.2.

#include "memory_checks.h"
#include "memory_units.h"

void crucible::test::run_memory_checks_of_v2_unit() noexcept { memory_checks::run_suite<memory_checks::LevelDoors>(); }
