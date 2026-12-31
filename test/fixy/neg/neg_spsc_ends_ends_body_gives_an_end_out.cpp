// The frame door with_ends of a split refuses a body that gives a Ref of one
// of the two ends out of the frame.
//
// Violation: the body returns a Ref of the producer end that the door lends.
// The Ref would let the caller write the side after the frame, beside the
// next holder of the side.
//
// Expected diagnostic: SpscEndsBody tests BorrowsOnlyFromCalls of
// foundation/core/Choice.h on the result.  Thus the call finds no door
// with_ends.

#include <fixy/Core.h>
#include <fixy/concurrent/SpscEnds.h>

#include <foundation/effects/Effect.h>

namespace {

struct Owner final {
    struct producer_state {};
    struct consumer_state {};

    Owner() noexcept = default;
    Owner(Owner const&) = delete("pinned");
    Owner(Owner&&) = delete("pinned");
};

}  // namespace

int main() {
    auto minted = ::fixy::concurrent::mint_spsc_split<Owner>(::foundation::effects::testing::test().alloc);
    auto const kept =
        with_ends(minted.split, minted.producer_token, minted.consumer_token,
                  [](::fixy::concurrent::ProducerEnd<Owner>& producer,
                     ::fixy::concurrent::ConsumerEnd<Owner>& /*consumer*/) noexcept { return ::fixy::to(producer); });
    static_cast<void>(kept);
    return 0;
}
