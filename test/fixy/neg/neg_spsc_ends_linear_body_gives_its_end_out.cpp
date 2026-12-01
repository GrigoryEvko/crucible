// A body of the producer door of a split holds a linear token by value and
// gives its end out as its result.  The body has two faults, and one twin
// gives the refusal: the linear twin, because the result twin states that
// the body holds no linear value.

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
    auto& escaped = with_producer(minted.split, minted.producer_token,
                                  [token = std::move(held)](::fixy::concurrent::ProducerEnd<Owner>& end) noexcept
                                      -> ::fixy::concurrent::ProducerEnd<Owner>& { return end; });
    static_cast<void>(escaped);
    return 0;
}
