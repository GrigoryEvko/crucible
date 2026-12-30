// Negative compile test.  This file must fail to compile.
//
// A grain stores the link of its own local into a cell of its caller, and the caller
// reads the cell after the frame of the grain ended.  Only post_and_wait makes a link of
// an object, so the maker is private.

#include <fixy/Ctx.h>

#include "../marked_link_rig.h"

namespace links = marked_link_rig;
namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        rig::core::Atomic<links::Link> cell{links::Link{}};
        auto const grain = [&cell](rig::Worker&, rig::core::GrainId) noexcept {
            rig::SharedNumber const local{};
            cell.store_release(links::Link::of_(local));
        };
        static_cast<void>(caller
                              .for_each_waiting_grain(::fixy::TestRunnerCtx{rig::eff::testing::test()},
                                                      "each grain writes the cell of the caller", scope,
                                                      rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain)
                              .is_ok());
        CRUCIBLE_FATAL_INVARIANT(links::number_of(cell.load_acquire()) == 7);
    });
}
