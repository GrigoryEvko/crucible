// A body of mint_parallel_for keeps the lent run of its shard in an Option of
// its caller, through a capture by reference.  The caller would then hold a
// second writer of the run after the join.  Rule 9 of foundation/Closure.h
// refuses the capture of the body before any call (design note 3 of
// fixy/concurrent/Spawn.h).

#include "../parallel_loop_rig.h"

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>

#include <type_traits>
#include <utility>

namespace rig = ::parallel_loop_rig;

int main() {
    ::fixy::HeapArray<rig::Word> items = rig::make_items();
    items = ::fixy::with_region<rig::Written>(std::move(items), [](auto region) noexcept {
        using Kept = ::foundation::core::ViewMut<rig::Word, rig::Written>;
        ::foundation::core::Option<Kept> kept{::foundation::core::none};
        auto whole = rig::loop_over(std::move(region), [&kept](auto shard, auto) noexcept {
            if constexpr (std::is_same_v<decltype(shard), Kept>) {
                kept = ::foundation::core::Option<Kept>::some(std::move(shard));
            }
        });
        return whole;
    });
    return 0;
}
