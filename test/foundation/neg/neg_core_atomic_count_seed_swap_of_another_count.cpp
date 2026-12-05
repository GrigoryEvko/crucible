// The swap of relaxed order is a door of the seed, and not of the count, so a
// seed steps only the count that made it.  A count has no swap that takes the
// seed of a different count.

#include <foundation/core/Atomic.h>

#include <cstdint>

int main() {
    ::foundation::core::Atomic<std::uint64_t, ::foundation::core::Counter> first{};
    ::foundation::core::Atomic<std::uint64_t, ::foundation::core::Counter> second{};
    auto seed = first.load_seed();
    return second.cas_weak_relaxed(seed, std::uint64_t{1}) ? 0 : 1;
}
