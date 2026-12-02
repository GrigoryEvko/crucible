// The producer door of a lanes channel takes the token of a lane by move, and
// the handle of the lane holds its proof.  A caller that kept the token would
// hold the authority of a lane whose producer lives, so the door refuses a
// token by an lvalue reference (LaneTokenByMove).

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/effects/Effect.h>

namespace {

struct UserTag {};
struct UserBrand {};

using Lanes = ::fixy::concurrent::PermissionedChannel<::fixy::concurrent::ChannelForm::lanes, int, 8, UserTag,
                                                      UserBrand, ::fixy::concurrent::LaneCount{2}>;

[[maybe_unused]] void open_and_keep(Lanes::LaneToken& token, ::foundation::effects::cap::Nondet nondet) noexcept {
    static_cast<void>(::fixy::concurrent::with_producer(nondet, token, [](auto /*producer*/) noexcept {}));
}

}  // namespace

int main() { return 0; }
