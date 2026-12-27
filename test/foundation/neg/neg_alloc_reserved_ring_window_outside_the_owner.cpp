// Negative-compile test. This file must fail to compile.
//
// Only the Owner of a ring reads its slots, because only the protocol of the
// Owner proves which slots hold a written record.  A slot with no write holds
// no record, so a read of it from other code reads no object.
//
// Expected diagnostic: the window of the ring is private within this context.

#include <foundation/alloc/ReservedRing.h>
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
    auto const parts = ring.window_parts(0, 1);
    static_cast<void>(parts);
    return 0;
}
