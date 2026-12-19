// The engine of a wait reads the counter of the core with no tag of Nondet,
// and only the engine reads it: the value chooses between the arms of the
// engine and reaches no result.  A read from outside the engine would give a
// nondeterministic value to a caller with no tag, so it does not compile.

#include <foundation/os/WaitEngine.h>

#include <cstdint>

int main() {
    std::uint64_t const ticks = ::foundation::os::EngineCounter::read_();
    return ticks == 0 ? 0 : 1;
}
