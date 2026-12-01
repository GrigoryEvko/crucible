// A body of the door of the two ends keeps a Ref of the producer end in an
// Option that it captures by reference.  The Ref outlives the frame, so the
// caller could write the producer side after the frame.  The store twin of
// the door refuses the body with its reason.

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
    ::fixy::Option<::fixy::Ref<::fixy::concurrent::ProducerEnd<Owner>>> kept{::fixy::none};
    with_ends(minted.split, minted.producer_token, minted.consumer_token,
              [&kept](::fixy::concurrent::ProducerEnd<Owner>& producer,
                      ::fixy::concurrent::ConsumerEnd<Owner>& /*consumer*/) noexcept {
                  kept = ::fixy::some(::fixy::erase_brand(::fixy::to(producer)));
              });
    return kept.is_some() ? 0 : 1;
}
