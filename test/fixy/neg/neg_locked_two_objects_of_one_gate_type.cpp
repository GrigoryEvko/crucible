// A body of one account takes the lock of a second account of the same type,
// as a transfer does.  A transfer in the other direction on another thread
// takes the two locks in the other order: a deadlock.  The two locks have one
// level, so the door gives the order refusal (design note 8 of
// fixy/os/SpinLock.h).  Such a pair needs one gate of its own over the data
// of the two.

#include <fixy/os/SpinLock.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace eff = ::foundation::effects;

namespace {
struct AccountTag final {};
using Account = ::fixy::spin::BlockingLocked<std::uint64_t, AccountTag, ::fixy::GateLevel{1}>;
using BlockCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

void transfer(BlockCtx const& ctx, Account& from, Account& to) noexcept {
    from.with(ctx, [&to](auto const& held, std::uint64_t& source) noexcept {
        to.with(held, [&source](std::uint64_t& target) noexcept {
            target += source;
            source = 0;
        });
    });
}
}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    Account first{std::uint64_t{5}};
    Account second{std::uint64_t{7}};
    transfer(ctx, first, second);
    return 0;
}
