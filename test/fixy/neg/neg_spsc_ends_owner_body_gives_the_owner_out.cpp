// The read door with_owner of a split refuses a body that gives a Ref of the
// owner out of the frame.
//
// Violation: the body returns a Ref of the owner that the door lends as
// const.  The Ref would outlive the frame, beside the holders of the sides
// that write the owner.
//
// Expected diagnostic: SpscOwnerBody tests BorrowsOnlyFromCalls of
// foundation/core/Choice.h on the result.  Thus the call finds no door
// with_owner.

#include <fixy/Core.h>
#include <fixy/concurrent/SpscEnds.h>

#include <foundation/effects/Effect.h>

namespace {

struct OwnerBrand final {};

struct Owner final {
    using brand_type = OwnerBrand;

    struct producer_state {};
    struct consumer_state {};

    Owner() noexcept = default;
    Owner(Owner const&) = delete("pinned");
    Owner(Owner&&) = delete("pinned");
};

}  // namespace

int main() {
    auto minted = ::fixy::concurrent::mint_spsc_split<Owner>(::foundation::effects::testing::test().alloc);
    auto const kept = with_owner(minted.split, [](Owner const& owner) noexcept { return ::fixy::to(owner); });
    static_cast<void>(kept);
    return 0;
}
