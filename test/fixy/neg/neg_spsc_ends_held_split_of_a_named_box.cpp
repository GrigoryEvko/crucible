// A held split takes the Box of its owner, and the caller gives the Box up.  A
// named Box stays with the caller, so the caller could end the owner while the
// split lends it, or give it to a second split.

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
    ::fixy::Box<Owner> owner = ::fixy::mint_box<Owner>(::foundation::effects::testing::test().alloc);
    auto split = ::fixy::concurrent::mint_held_spsc_split<Owner, HeldBrand>(owner);
    static_cast<void>(split);
    return 0;
}
