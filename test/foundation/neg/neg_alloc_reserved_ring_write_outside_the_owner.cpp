// Negative-compile test. This file must fail to compile.
//
// Only the Owner of a ring writes its slots, because only the protocol of the
// Owner knows the head and the released position that the room test reads.
//
// Expected diagnostic: the write door of the ring is private within this
// context.

#include <foundation/alloc/ReservedRing.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct Owner {};

}  // namespace

int main() {
    auto ring = ::foundation::alloc::mint_reserved_ring<std::uint64_t, Owner>(
                    ::foundation::effects::testing::test().alloc, ::foundation::alloc::RingRecords{std::uint64_t{1024}},
                    ::foundation::alloc::RingRecords{std::uint64_t{256}})
                    .expect("the host reserves a small ring");
    ::foundation::core::FixedArray<std::uint64_t, 1> const record{};
    return ring.try_put_run(0, 0, ::foundation::alloc::RingRun<std::uint64_t, 1>::of(record.view()),
                            [] noexcept { return std::uint64_t{0}; })
             ? 0
             : 1;
}
