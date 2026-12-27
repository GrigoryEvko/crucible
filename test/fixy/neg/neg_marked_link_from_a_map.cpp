// Negative compile test.  This file must fail to compile.
//
// The map of a reduce over grains gives a link back, and the caller reads the link of the
// reduce after the frame of the map ended.  A link has a seal against copies of bytes, so
// it is no value of a grain, and no link of a local leaves a map, whoever made it.

#include "../marked_link_rig.h"

namespace links = marked_link_rig;
namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        auto const map = [](rig::core::GrainId) noexcept { return links::Link{}; };
        auto const take_first = [](links::Link first, links::Link) noexcept { return first; };
        auto const answer =
            caller.reduce_grains<4>(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map, take_first)
                .expect("no thread cancels the scope")
                .expect("the plan has a grain");
        CRUCIBLE_FATAL_INVARIANT(links::number_of(answer) == 0);
    });
}
