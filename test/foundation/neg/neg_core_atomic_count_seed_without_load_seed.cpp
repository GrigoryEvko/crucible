// A seed reads its count when it is built, so it holds a value that its count
// gave.  No constructor takes a value for the seed.

#include <foundation/core/Atomic.h>

#include <cstdint>

int main() {
    ::foundation::core::Atomic<std::uint64_t, ::foundation::core::Counter> head{};
    ::foundation::core::Atomic<std::uint64_t, ::foundation::core::Counter>::Seed seed{head, std::uint64_t{40}};
    return seed.cas_weak_relaxed(41) ? 0 : 1;
}
