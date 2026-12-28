// Negative compile test.  This file must fail to compile.
//
// The captured object is a plain class, and the word that the left body waits for is a
// member of it.  The gate of a spawn of independent bodies reads the parts of a capture at
// each depth, so a holder does not hide the word.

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
struct Signals {
    foundation::core::Atomic<int> ping{0};
};
}  // namespace

int main() {
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    Signals signals{};
    auto started = fixy::spawn::mint_spawn<fixy::spawn::BodyCoupling::Independent, Left, Right>(
        ctx, fixy::concurrent::WorkBudget{.read_bytes = 64}, perm::mint_permission_root<Whole>(),
        [&signals](auto const& /*left_view*/, auto const&) noexcept {
            while (signals.ping.load_acquire() == 0) {
                CRUCIBLE_SPIN_PAUSE;
            }
        },
        [&signals](auto const& /*right_view*/, auto const&) noexcept { signals.ping.store_release(1); });
    foundation::linear::drop(std::move(started).expect("the spawn starts its bodies"));
    return 0;
}
