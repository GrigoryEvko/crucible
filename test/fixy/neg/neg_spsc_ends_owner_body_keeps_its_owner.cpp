// A body of the read door of a split keeps a Ref of the owner in an Option
// that it captures by reference.  The Ref outlives the frame, so the caller
// could read the owner after the split ends.  The store twin of the door
// refuses the body with its reason.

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
    ::fixy::Option<::fixy::Ref<Owner const>> kept{::fixy::none};
    with_owner(minted.split,
               [&kept](Owner const& owner) noexcept { kept = ::fixy::some(::fixy::erase_brand(::fixy::to(owner))); });
    return kept.is_some() ? 0 : 1;
}
