// A publish stage that ends a region only after a flush, and a foreground that flushes only after it
// started the next region.  With one region at a time, each of the two waits for the other.  The loop
// with two regions is the correct twin, which test_loop_room.cpp admits.

#include "../memory_loop.h"

namespace neg_stage_loop_lease_until_flush_types {

constexpr int require_live() noexcept {
    ::fixy::concurrent::ensure_loop_live<::memory_loop::LeaseUntilFlush<1>>();
    return 0;
}

}  // namespace neg_stage_loop_lease_until_flush_types

using namespace neg_stage_loop_lease_until_flush_types;

int main() { return require_live(); }
