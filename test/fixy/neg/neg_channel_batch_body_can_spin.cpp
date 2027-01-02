// Negative-compile test.  This file must fail to compile.
//
// The body of a batch receive holds the places of the items that it reads.  A spin with
// no bound in the body never ends when the producer waits for one of these places.  A
// context with Div opens each door with such a spin, so the handle refuses a body that
// reaches one (foundation/effects/WaitReach.h).
//
// A spin with a budget gives up, and it asks its context for Nondet alone.  The receive
// with such a context is the correct twin, and it compiles.
//
// Expected diagnostic: the body fails the gate of the contexts that can wait.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;

struct WireTag final {};
struct WireBrand final {};
struct FrameBrand final {};

using Wire = cc::PermissionedChannel<cc::ChannelForm::wire, std::uint64_t, 8, WireTag, WireBrand>;
using Consumer = Wire::consumer_handle<FrameBrand>;
using SpinsForATime = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Nondet>>;
using SpinsWithNoEnd = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Div>>;

template <class Context>
void receive_with(Consumer& consumer, Context const& ctx) noexcept {
    static_cast<void>(consumer.try_receive_batch(
        [&ctx](::foundation::core::View<std::uint64_t const> /*items*/) noexcept { static_cast<void>(ctx); }));
}

[[maybe_unused]] void receive_and_give_up(Consumer& consumer, SpinsForATime const& ctx) noexcept {
    receive_with(consumer, ctx);
}
[[maybe_unused]] void receive_and_spin(Consumer& consumer, SpinsWithNoEnd const& ctx) noexcept {
    receive_with(consumer, ctx);
}

}  // namespace

int main() { return 0; }
