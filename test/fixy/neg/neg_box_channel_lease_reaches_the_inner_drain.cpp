// Negative compile test.  This file must fail to compile.
//
// The lease of the producer root of a Box channel holds the lease of its
// channel of cells and gives only its deposit.  The claim of a drain of that
// inner channel gives its drop each cell of a word, and a cell that the drop
// does not open leaks its object.  So the lease of a Box channel has no claim
// of a drain.
//
// Expected diagnostic: the lease of the Box channel has no member
// claim_drain.

#include <fixy/concurrent/PermissionedBoxChannel.h>

#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

struct UserTag {};
struct UserBrand {};

using Channel = ::fixy::concurrent::PermissionedBoxChannel<::fixy::concurrent::ChannelForm::merge, int, 8, UserTag,
                                                           UserBrand, ::fixy::concurrent::LaneCount{2}>;

[[maybe_unused]] void drain_the_cells(Channel& channel) noexcept {
    auto lease = channel.try_withdraw_producer_root(::foundation::effects::testing::test().nondet)
                     .expect("the root comes out with no producer out");
    {
        auto claim = lease.claim_drain();
        claim.drain([](auto /*cell*/) noexcept {});
    }
    std::move(lease).deposit();
}

}  // namespace

int main() { return 0; }
