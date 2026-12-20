// The unit of test_os_memory at x86-64-v4: the forms with chunks of 64 bytes
// of AVX-512F.  The program calls the unit only on a host with x86-64-v4.

#include "memory_checks.h"
#include "memory_units.h"

void crucible::test::run_memory_checks_of_wide_unit() noexcept {
    memory_checks::run_suite<memory_checks::LevelDoors>();
}
