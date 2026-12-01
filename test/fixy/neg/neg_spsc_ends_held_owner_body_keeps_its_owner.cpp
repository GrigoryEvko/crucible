// A body of the read door of a side of a held split keeps a Ref of the owner
// in an Option that it captures by reference.  The Ref outlives the frame,
// so the caller could read the owner after the held split ends.  The store
// twin of the read door of a side refuses the body with its reason.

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

class ProducerProof final {
    ProducerProof() noexcept = default;

public:
    ProducerProof(ProducerProof const&) = delete("a proof lives for its call");
    ~ProducerProof() = default;
};
class ConsumerProof final {
    ConsumerProof() noexcept = default;

public:
    ConsumerProof(ConsumerProof const&) = delete("a proof lives for its call");
    ~ConsumerProof() = default;
};
struct HeldBrand final {
    using producer_proof = ProducerProof;
    using consumer_proof = ConsumerProof;
};

}  // namespace

int main() {
    auto split =
        ::fixy::concurrent::mint_held_spsc_split<Owner, HeldBrand>(::foundation::effects::testing::test().alloc);
    ::fixy::Option<::fixy::Ref<Owner const>> kept{::fixy::none};
    split.consumer_side().with_owner(
        [&kept](Owner const& owner) noexcept { kept = ::fixy::some(::fixy::erase_brand(::fixy::to(owner))); });
    return kept.is_some() ? 0 : 1;
}
