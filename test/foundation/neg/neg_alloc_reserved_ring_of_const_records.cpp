// Negative-compile test. This file must fail to compile.
//
// A ring copy-constructs each record into its slot, and a later write ends
// the record and starts a new one.  A const record would change under a
// reader that holds it as const, so the mint refuses a const record type.
//
// Expected diagnostic: the constraints of ReservedRingElement are not
// satisfied.

#include <foundation/alloc/ReservedRing.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct Owner {};

}  // namespace

int main() {
    auto ring = ::foundation::alloc::mint_reserved_ring<std::uint64_t const, Owner>(
        ::foundation::effects::testing::test().alloc, ::foundation::alloc::RingRecords{std::uint64_t{1024}},
        ::foundation::alloc::RingRecords{std::uint64_t{256}});
    static_cast<void>(ring);
    return 0;
}
