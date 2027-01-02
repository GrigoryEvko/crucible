// Negative compile test.  This file must fail to compile.
//
// The window has the stride 0, so each range reads the one flag through its own part of
// the window.  A range that waits for the word of the flag never ends when a later range
// raises it.  The gate reads the elements of each window.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

#include <foundation/core/Strided.h>
#include <foundation/core/Walk.h>

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ::fixy::HeapArray<waits::Flag> const flags = waits::make_flags();
    ::fixy::FixedArray<std::size_t, 1> const sizes{64};
    ::fixy::FixedArray<std::size_t, 1> const strides{0};
    ::fixy::View<waits::Flag const> const run = flags.view();
    auto const window =
        waits::core::mint_strided_view(run, sizes.view(), strides.view(), 0).expect("one flag for each unit");
    static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [&host, &window](auto out) noexcept {
        auto const wait = [](auto, auto const& part) noexcept {
            static_cast<void>(
                ::fixy::walk([](waits::Flag const& flag) noexcept { waits::wait_or_signal(true, flag.raised); }, part));
        };
        static_cast<void>(::fixy::spawn::for_each_cut(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                      waits::kBudget, waits::kPlan, ::fixy::spawn::cuts(std::move(out)),
                                                      ::fixy::spawn::windows(window), wait));
    }));
    return 0;
}
