// The unit of test_os_memory at x86-64-v3: the forms with chunks of 32 bytes
// of AVX2, and the compare through the masks of 32 bytes.

#include "memory_checks.h"
#include "memory_units.h"

void crucible::test::run_memory_checks_of_v3_unit() noexcept { memory_checks::run_suite<memory_checks::LevelDoors>(); }
