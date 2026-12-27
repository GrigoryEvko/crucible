// Runs one phase of the differential harness (memory_harness.h) on one kind of
// forms, for one row of check_memory_mutants.py.
//
// The compile gives the two names: CRUCIBLE_MEMORY_PHASE is a phase of
// MemoryPhase, and CRUCIBLE_MEMORY_FORMS is a function below, level or apart.
// The program of test_os_memory.cpp takes the same names as arguments, so it
// holds the code of each phase and of each kind of forms.  A row reads one
// phase, and this program holds the code of that phase only.  Its compile takes
// a third of the time of the whole program, and a seventh with the sanitizers.
//
// Exit 0 when each check passes, 1 when the phase has no check.  The harness
// ends the process at the first check that fails.

#include "memory_harness.h"

#include <cstdint>

namespace {

using ::memory_harness::MemoryPhase;
using ::memory_harness::MemoryScope;

// Runs a phase on the forms of the level of the program.
template <MemoryPhase Phase>
[[nodiscard]] std::uint64_t level() noexcept {
    return ::memory_harness::run_phase<::memory_harness::LevelForms>(Phase, MemoryScope::split);
}

// Runs a phase on the copies of two ranges apart, the fills past the caches and
// the forms of a constant count.
template <MemoryPhase Phase>
[[nodiscard]] std::uint64_t apart() noexcept {
    return ::memory_harness::run_apart_phase(Phase, MemoryScope::split);
}

}  // namespace

int main() { return CRUCIBLE_MEMORY_FORMS<MemoryPhase::CRUCIBLE_MEMORY_PHASE>() == 0 ? 1 : 0; }
