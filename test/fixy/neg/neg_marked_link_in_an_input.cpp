// Negative compile test.  This file must fail to compile.
//
// An input of a parallel loop holds a mutable cell of a link.  The body stores the link
// of its own local through the const element, and the caller reads the cell after the
// loop.  Only post_and_wait makes a link of an object, so the maker is private.

#include <fixy/concurrent/Spawn.h>

#include "../marked_link_rig.h"

namespace links = marked_link_rig;
namespace rig = stored_borrow_rig;

struct HoldsALink {
    mutable rig::core::Atomic<links::Link> kept{links::Link{}};
};

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    ::fixy::FixedArray<HoldsALink, 1> const inputs{};
    auto const back = ::fixy::with_region<rig::Written>(rig::make_items(), [&ctx, &inputs](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for<2>(
            ctx, ::fixy::spawn::waiting_parts(), ::fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region),
            ::fixy::spawn::reads(inputs), [](auto, auto, auto const& read) noexcept {
                rig::SharedNumber const local{};
                for (HoldsALink const& input : read) {
                    input.kept.store_release(links::Link::of_(local));
                }
            });
    });
    static_cast<void>(back);
    return links::number_of(inputs.at(rig::core::index<0>()).kept.load_acquire());
}
