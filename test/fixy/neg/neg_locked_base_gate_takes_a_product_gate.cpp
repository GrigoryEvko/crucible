// A body of a gate of the base (a level of fixy) takes a gate of the product
// (a level of crucible).  Product code holds its gate and calls down into the
// base, so each level of the product is below each level of the base, and a
// base door that called up into a product lock would invert that order.  The
// door gives the order refusal (design note 8 of fixy/os/SpinLock.h).

#include <crucible/GateLevel.h>
#include <fixy/os/SpinLock.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace eff = ::foundation::effects;

namespace {
struct BaseTag final {};
struct ProductTag final {};
using BlockCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    ::fixy::spin::BlockingLocked<std::uint64_t, BaseTag, ::fixy::GateLevel{0}> base{};
    ::fixy::spin::BlockingLocked<std::uint64_t, ProductTag, ::crucible::GateLevel::connection_pool> product{};
    base.with(ctx, [&product](auto const& held, std::uint64_t& outer) noexcept {
        product.with(held, [&outer](std::uint64_t& inner) noexcept { inner += outer; });
    });
    return 0;
}
