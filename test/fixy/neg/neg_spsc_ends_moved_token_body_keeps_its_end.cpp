// A body of the move form of the producer door keeps a Ref of its end in an
// Option that it captures by reference.  The Ref outlives the frame, so the
// caller could write the producer side after the frame, beside the next
// holder of the side.  The store twin of the door refuses the body with its
// reason.

#include <fixy/Core.h>
#include <fixy/concurrent/SpscEnds.h>

#include <foundation/effects/Effect.h>

#include <utility>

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
    static_cast<void>(with_producer(minted.split, std::move(minted.producer_token),
                                    [&kept](::fixy::concurrent::ProducerEnd<Owner>& end) noexcept {
                                        kept = ::fixy::some(::fixy::erase_brand(::fixy::to(end)));
                                    }));
    return kept.is_some() ? 0 : 1;
}
