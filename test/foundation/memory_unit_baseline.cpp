// The unit of test_os_memory at x86-64: the forms with chunks of 16 bytes of
// SSE2.  The unit comes first on the link line, so the link keeps its copy of
// each body that the units share, and the program runs on each host.

#include "memory_checks.h"
#include "memory_units.h"

void crucible::test::run_memory_checks_of_baseline_unit() noexcept {
    memory_checks::run_suite<memory_checks::LevelDoors>();
}
