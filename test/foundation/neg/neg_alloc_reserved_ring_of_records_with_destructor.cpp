// Negative-compile test. This file must fail to compile.
//
// A ring ends a record with the next write into its slot, and with no call of
// a destructor.  A record whose destructor does work would lose that work, so
// the mint refuses a record type that is not trivially destructible.
//
// Expected diagnostic: the constraints of ReservedRingElement are not
// satisfied.

#include <foundation/alloc/ReservedRing.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct Owner {};

struct Counted {
    std::uint64_t value = 0;
    ~Counted() { value = 0; }
};

}  // namespace

int main() {
    auto ring = ::foundation::alloc::mint_reserved_ring<Counted, Owner>(
        ::foundation::effects::testing::test().alloc, ::foundation::alloc::RingRecords{std::uint64_t{1024}},
        ::foundation::alloc::RingRecords{std::uint64_t{256}});
    static_cast<void>(ring);
    return 0;
}
