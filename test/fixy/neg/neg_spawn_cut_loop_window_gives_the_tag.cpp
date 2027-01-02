// Negative compile test.  This file must fail to compile.
//
// The window of a loop of cuts lends each range the tag of Nondet, and the body captures a
// tally.  A range takes the tag from its part of the window and waits at the tally.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

#include <foundation/core/Strided.h>
#include <foundation/core/Walk.h>

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Tally const tally{};
    ::fixy::HeapArray<waits::Tagged> const tagged = waits::make_tagged(1);
    ::fixy::FixedArray<std::size_t, 1> const sizes{64};
    ::fixy::FixedArray<std::size_t, 1> const strides{0};
    ::fixy::View<waits::Tagged const> const run = tagged.view();
    auto const window =
        waits::core::mint_strided_view(run, sizes.view(), strides.view(), 0).expect("one tag for each unit");
    static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [&host, &tally, &window](auto out) noexcept {
        auto const wait = [&tally](auto, auto const& part) noexcept {
            static_cast<void>(::fixy::walk(
                [&tally](waits::Tagged const& given) noexcept { waits::add_and_wait(tally, given.tag, 128); }, part));
        };
        static_cast<void>(::fixy::spawn::for_each_cut(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                      waits::kBudget, waits::kPlan, ::fixy::spawn::cuts(std::move(out)),
                                                      ::fixy::spawn::windows(window), wait));
    }));
    return 0;
}
