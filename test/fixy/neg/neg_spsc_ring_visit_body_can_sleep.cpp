// Negative-compile test.  This file must fail to compile.
//
// The body of a visit holds the places of the items that it reads.  A body that sleeps
// until the producer acts can sleep for ever, because the producer can wait for one of
// these places.  A context with Block opens each door that sleeps, so the visit refuses
// a body that reaches one (foundation/effects/WaitReach.h).
//
// The visit with a context that only allocates is the correct twin, and it compiles.
//
// Expected diagnostic: the body fails the gate of the contexts that can wait.

#include <fixy/concurrent/SpscRing.h>

#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
using Allocates = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Sleeps = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block>>;

// The one maker of the proofs of the ring.
struct Owner final {
    using Ring = fixy::concurrent::SpscRing<std::uint64_t, 64, Owner>;

    template <class Context>
    [[nodiscard]] static std::size_t visit_with(Ring& ring, Ring::DeferredPosition& own, Context const& ctx) noexcept {
        return ring.try_visit_deferred_proven(
            Ring::consumer_proof{}, own, 8,
            [&ctx](foundation::core::View<std::uint64_t const> /*items*/) noexcept { static_cast<void>(ctx); });
    }
    [[maybe_unused]] static std::size_t visit_and_allocate(Ring& ring, Ring::DeferredPosition& own,
                                                           Allocates const& ctx) noexcept {
        return visit_with(ring, own, ctx);
    }
    [[maybe_unused]] static std::size_t visit_and_sleep(Ring& ring, Ring::DeferredPosition& own,
                                                        Sleeps const& ctx) noexcept {
        return visit_with(ring, own, ctx);
    }
};

}  // namespace

int main() { return 0; }
