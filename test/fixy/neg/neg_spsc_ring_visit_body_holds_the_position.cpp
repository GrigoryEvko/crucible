// Negative-compile test.  This file must fail to compile.
//
// A visit that defers its publish moves the position of the consumer after its body
// returned.  A body that holds the position by reference can pop from the ring of the
// visit, also when no capture shows the ring.  The two then move the tail over the same
// items, and it passes the head (the pop inside a visit of fixy/concurrent/SpscRing.h).
//
// Expected diagnostic: the body fails the writer gate of the position.

#include <fixy/concurrent/SpscRing.h>

#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace {

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::SpscRing<std::uint64_t, 64, Owner>;

    [[nodiscard]] static Ring& kept_ring() noexcept {
        static Ring ring{};
        return ring;
    }

    [[maybe_unused]] static std::size_t pop_in_the_body(Ring::DeferredPosition& own) noexcept {
        return kept_ring().try_visit_deferred_proven(
            Ring::consumer_proof{}, own, 8, [&own](foundation::core::View<std::uint64_t const> /*items*/) noexcept {
                static_cast<void>(kept_ring().try_pop_deferred_proven<8>(Ring::consumer_proof{}, own));
            });
    }
};

}  // namespace

int main() { return 0; }
