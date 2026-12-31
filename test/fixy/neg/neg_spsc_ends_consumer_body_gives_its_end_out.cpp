// The frame door with_consumer of a split refuses a body that gives a Ref of
// the consumer end out of the frame.
//
// Violation: the body returns a Ref of the end that the door lends.  The Ref
// would let the caller read the side after the frame, beside the next holder
// of the side.
//
// Expected diagnostic: SpscFrameValue tests BorrowsOnlyFromCalls of
// foundation/core/Choice.h on the result, so the call takes the deleted twin
// of with_consumer, which gives the reason.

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
        with_consumer(minted.split, minted.consumer_token,
                      [](::fixy::concurrent::ConsumerEnd<Owner>& end) noexcept { return ::fixy::to(end); });
    static_cast<void>(kept);
    return 0;
}
