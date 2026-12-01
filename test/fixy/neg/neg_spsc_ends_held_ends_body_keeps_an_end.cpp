// A body of the door of two held sides keeps a Ref of the producer end in an
// Option that it captures by reference.  The Ref outlives the frame, so the
// caller could write the producer side with no proof.  The store twin of the
// door refuses the body with its reason.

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
    friend struct ProofDoor;

public:
    ProducerProof(ProducerProof const&) = delete("a proof lives for its call");
    ~ProducerProof() = default;
};
class ConsumerProof final {
    ConsumerProof() noexcept = default;
    friend struct ProofDoor;

public:
    ConsumerProof(ConsumerProof const&) = delete("a proof lives for its call");
    ~ConsumerProof() = default;
};
struct ProofDoor final {
    static ProducerProof producer() noexcept { return ProducerProof{}; }
    static ConsumerProof consumer() noexcept { return ConsumerProof{}; }
};
struct HeldBrand final {
    using producer_proof = ProducerProof;
    using consumer_proof = ConsumerProof;
};

}  // namespace

int main() {
    auto split =
        ::fixy::concurrent::mint_held_spsc_split<Owner, HeldBrand>(::foundation::effects::testing::test().alloc);
    ::fixy::Option<::fixy::Ref<::fixy::concurrent::ProducerEnd<Owner>>> kept{::fixy::none};
    with_held_ends(split.producer_side(), ProofDoor::producer(), split.consumer_side(), ProofDoor::consumer(),
                   [&kept](::fixy::concurrent::ProducerEnd<Owner>& producer,
                           ::fixy::concurrent::ConsumerEnd<Owner>& /*consumer*/) noexcept {
                       kept = ::fixy::some(::fixy::erase_brand(::fixy::to(producer)));
                   });
    return kept.is_some() ? 0 : 1;
}
