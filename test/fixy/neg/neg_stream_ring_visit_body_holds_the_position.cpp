// Negative-compile test.  This file must fail to compile.
//
// A visit moves the position of the consumer after its body returned.  A body that
// holds the position by reference can pop from the ring of the visit, also when the
// ring stands in static storage and no capture shows it.  That pop takes the items of
// the visit a second time (the pop inside a visit of fixy/concurrent/SpscRing.h).
//
// Expected diagnostic: the body fails the writer gate of the position.

#include <fixy/concurrent/StreamRing.h>

#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace {

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::StreamRing<std::uint64_t, 64, Owner>;

    [[nodiscard]] static Ring& kept_ring() noexcept {
        static Ring ring{};
        return ring;
    }

    [[maybe_unused]] static std::size_t pop_in_the_body(Ring::ConsumerPosition& own) noexcept {
        return kept_ring().try_visit_proven(
            Ring::consumer_proof{}, own, [&own](foundation::core::View<std::uint64_t const> /*items*/) noexcept {
                static_cast<void>(kept_ring().try_pop_proven(Ring::consumer_proof{}, own));
            });
    }
};

}  // namespace

int main() { return 0; }
