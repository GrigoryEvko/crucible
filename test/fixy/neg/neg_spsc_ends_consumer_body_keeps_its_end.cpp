// A body of the borrow form of the consumer door keeps a Ref of its end in an
// Option that it captures by reference.  The Ref outlives the frame, so the
// caller could write the consumer side after the frame, beside the next
// holder of the side.  The store twin of the door refuses the body with its
// reason.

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
    ::fixy::Option<::fixy::Ref<::fixy::concurrent::ConsumerEnd<Owner>>> kept{::fixy::none};
    with_consumer(minted.split, minted.consumer_token, [&kept](::fixy::concurrent::ConsumerEnd<Owner>& end) noexcept {
        kept = ::fixy::some(::fixy::erase_brand(::fixy::to(end)));
    });
    return kept.is_some() ? 0 : 1;
}
