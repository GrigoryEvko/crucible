// A seed refers to its count.  A temporary count ends at the end of the full
// expression, so it makes no seed.

#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

[[nodiscard]] std::uint64_t seed_of_temporary() {
    auto seed = ::foundation::core::Atomic<std::uint64_t, ::foundation::core::Counter>{}.load_seed();
    return seed.value();
}

}  // namespace

int main() { return seed_of_temporary() == 0 ? 0 : 1; }
