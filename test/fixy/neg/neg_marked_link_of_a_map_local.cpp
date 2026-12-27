// Negative compile test.  This file must fail to compile.
//
// The map of a reduce over grains gives the link of its own local, and the caller reads
// the link of the reduce after the frame of the map ended.  Only post_and_wait makes a
// link of an object, so the maker is private.

#include "../marked_link_rig.h"

namespace links = marked_link_rig;
namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        auto const map = [](rig::core::GrainId) noexcept {
            rig::SharedNumber const local{};
            return links::Link::of_(local);
        };
        auto const take_first = [](links::Link first, links::Link) noexcept { return first; };
        auto const answer =
            caller.reduce_grains<4>(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map, take_first)
                .expect("no thread cancels the scope")
                .expect("the plan has a grain");
        CRUCIBLE_FATAL_INVARIANT(links::number_of(answer) == 7);
    });
}
