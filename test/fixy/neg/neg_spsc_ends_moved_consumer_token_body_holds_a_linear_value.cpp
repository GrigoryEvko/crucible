// A body of the move form of the consumer door holds a linear token by
// value.  The door calls the body with no consume, so the token would end
// with the body.  The linear twin of the door refuses the body with its
// reason.

#include <fixy/Core.h>
#include <fixy/concurrent/SpscEnds.h>

#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {

struct Owner final {
    struct producer_state {};
    struct consumer_state {};
    Owner() noexcept = default;
    Owner(Owner const&) = delete("pinned");
    Owner(Owner&&) = delete("pinned");
};
struct HeldTag final {
    using permission_row = ::foundation::effects::Row<>;
};

}  // namespace

int main() {
    auto minted = ::fixy::concurrent::mint_spsc_split<Owner>(::foundation::effects::testing::test().alloc);
    auto held = ::foundation::permissions::mint_permission_root<HeldTag>();
    static_cast<void>(
        with_consumer(minted.split, std::move(minted.consumer_token),
                      [token = std::move(held)](::fixy::concurrent::ConsumerEnd<Owner>& /*end*/) noexcept {}));
    return 0;
}
