// Negative compile test.  This file must fail to compile.
//
// The left body waits for a word that the right body writes.  The budget is small, so the
// spawn would run the two bodies one after another on the calling thread, and the wait
// would never end.  A spawn of independent bodies refuses a capture that a body can wait
// on.  With WaitOnEachOther, each body gets a thread of its own.

#include <fixy/concurrent/Spawn.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace eff = foundation::effects;
namespace perm = foundation::permissions;

namespace {
struct Left;
struct Right;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
}  // namespace

int main() {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    foundation::core::Atomic<int> ping{0};
    auto started = fixy::spawn::mint_spawn<fixy::spawn::BodyCoupling::Independent, Left, Right>(
        ctx, fixy::concurrent::WorkBudget{.read_bytes = 64}, perm::mint_permission_root<Whole>(),
        [&ping](auto const& /*left_view*/, auto const&) noexcept {
            while (ping.load_acquire() == 0) {
                CRUCIBLE_SPIN_PAUSE;
            }
        },
        [&ping](auto const& /*right_view*/, auto const&) noexcept { ping.store_release(1); });
    foundation::linear::drop(std::move(started).expect("the spawn starts its bodies"));
    return 0;
}
