// Negative compile test.  This file must fail to compile.
//
// Two channels of one type, such as two channels of one call site that runs
// two times, share each type.  The claim of a drain of a merge channel is a
// door of the lease of its producer root, and the lease holds its channel.
// So the channel has no claim door that takes a lease, and no claim of one
// channel takes the lease of the other channel.
//
// Expected diagnostic: no matching function for claim_drain with a lease.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/effects/Ctx.h>

#include <utility>

namespace {

struct UserTag {};
struct UserBrand {};

using Channel = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::merge, int, 8, UserTag,
                                                        UserBrand, ::fixy::concurrent::LaneCount{2}>;

[[maybe_unused]] void drain_with_the_lease_of_other(Channel& channel, Channel& other) noexcept {
    auto lease = other.try_withdraw_producer_root(::foundation::effects::testing::test().nondet)
                     .expect("the root comes out with no producer out");
    {
        Channel::DrainClaim claim = channel.claim_drain(lease);
        claim.drain([](int /*item*/) noexcept {});
    }
    std::move(lease).deposit();
}

}  // namespace

int main() { return 0; }
