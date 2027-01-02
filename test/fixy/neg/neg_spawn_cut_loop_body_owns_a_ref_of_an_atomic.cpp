// Negative compile test.  This file must fail to compile.
//
// The body of a loop of cuts owns a Ref by value, and the Ref names the word that one part
// waits for.  The gate of independent ranges reads the targets of the borrows of a capture.

#include <foundation/core/Ref.h>

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    waits::Word word{0};
    auto const signal = waits::core::erase_brand(waits::core::to(word));
    static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [&host, signal](auto out) noexcept {
        static_cast<void>(::fixy::spawn::for_each_cut(
            waits::grant_pool(), ::fixy::spawn::independent_parts(*host), waits::kBudget, waits::kPlan,
            ::fixy::spawn::cuts(std::move(out)), ::fixy::spawn::windows(),
            [signal](auto part) noexcept { waits::wait_or_signal(part.size() > 1, *signal); }));
    }));
    return 0;
}
