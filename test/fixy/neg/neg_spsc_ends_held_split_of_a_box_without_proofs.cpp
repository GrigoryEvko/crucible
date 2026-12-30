// The held split of a finished Box needs a held brand too.  A plain brand names no
// proof for a side, so nothing would tell which thread opens it.

#include <fixy/Core.h>
#include <fixy/concurrent/SpscEnds.h>

#include <foundation/effects/Effect.h>

namespace {

struct Owner final {
    struct producer_state {};
    struct consumer_state {};
    Owner() noexcept = default;
    Owner(Owner const&) = delete("pinned");
    Owner(Owner&&) = delete("pinned");
};

struct PlainBrand final {};

}  // namespace

int main() {
    auto split = ::fixy::concurrent::mint_held_spsc_split<Owner, PlainBrand>(
        ::fixy::mint_box<Owner>(::foundation::effects::testing::test().alloc));
    static_cast<void>(split);
    return 0;
}
