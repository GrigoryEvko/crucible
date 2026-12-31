// The door with_held_ends of two held sides refuses a body that gives a Ref
// of one of the two ends out of the frame.
//
// Violation: the body returns a Ref of the producer end that the door lends.
// The Ref would let the caller write the side after the frame, beside the
// next holder of the side.
//
// Expected diagnostic: SpscHeldEndsBody tests SpscFrameValue, which tests
// BorrowsOnlyFromCalls of foundation/core/Choice.h on the result.  Thus the call
// finds no door with_held_ends.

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
    auto const kept = with_held_ends(
        split.producer_side(), ProofDoor::producer(), split.consumer_side(), ProofDoor::consumer(),
        [](::fixy::concurrent::ProducerEnd<Owner>& producer,
           ::fixy::concurrent::ConsumerEnd<Owner>& /*consumer*/) noexcept { return ::fixy::to(producer); });
    static_cast<void>(kept);
    return 0;
}
