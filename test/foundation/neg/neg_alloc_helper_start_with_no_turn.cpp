// An arm of the start of the memory helper takes the proof of the turn.  Two threads
// that change the start at one time would leave a wrong count of the held bytes, so an
// arm with no proof does not compile.

#include <foundation/alloc/HeldMemory.h>

#include <cstddef>

namespace {

void start_nothing() noexcept {}

}  // namespace

int main() {
    ::foundation::alloc::process_held_memory.arm(::foundation::core::ByteCount{std::size_t{1}}, &start_nothing);
    return 0;
}
