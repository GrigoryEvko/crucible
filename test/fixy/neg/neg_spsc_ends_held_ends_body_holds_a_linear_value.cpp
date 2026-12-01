// A body of the door of two held sides holds a linear token by value.  The
// door calls the body with no consume, so the token would end with the body.
// The linear twin of the door refuses the body with its reason.

#include <fixy/Core.h>
#include <fixy/concurrent/SpscEnds.h>

#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <utility>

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
struct HeldTag final {
    using permission_row = ::foundation::effects::Row<>;
};

}  // namespace

int main() {
    auto split =
        ::fixy::concurrent::mint_held_spsc_split<Owner, HeldBrand>(::foundation::effects::testing::test().alloc);
    auto held = ::foundation::permissions::mint_permission_root<HeldTag>();
    with_held_ends(split.producer_side(), ProofDoor::producer(), split.consumer_side(), ProofDoor::consumer(),
                   [token = std::move(held)](::fixy::concurrent::ProducerEnd<Owner>& /*producer*/,
                                             ::fixy::concurrent::ConsumerEnd<Owner>& /*consumer*/) noexcept {});
    return 0;
}
