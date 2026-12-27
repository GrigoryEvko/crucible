// Negative compile test.  This file must fail to compile.
//
// A body of a parallel loop writes the link of its own local into the elements of its
// shard, and the caller reads the links after the loop.  Only post_and_wait makes a
// link of an object, so the maker is private.

#include <fixy/concurrent/Spawn.h>

#include "../marked_link_rig.h"

namespace links = marked_link_rig;
namespace rig = stored_borrow_rig;

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    auto items = ::fixy::mint_heap_array(rig::eff::testing::test().alloc, ::fixy::HeapCount<links::Link>::constant<8>(),
                                         links::Link{});
    auto const back = ::fixy::with_region<rig::Written>(std::move(items), [&ctx](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(ctx, ::fixy::spawn::waiting_parts(),
                                                   ::fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region),
                                                   ::fixy::spawn::reads(), [](auto shard, auto) noexcept {
                                                       rig::SharedNumber const local{};
                                                       for (links::Link& element : shard) {
                                                           element = links::Link::of_(local);
                                                       }
                                                   });
    });
    int sum = 0;
    for (links::Link const& link : back) {
        sum += links::number_of(link);
    }
    return sum;
}
