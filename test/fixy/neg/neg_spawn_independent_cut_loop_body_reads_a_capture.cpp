// Negative compile test.  This file must fail to compile.
//
// A body of independent ranges reads a run of its caller through a capture.  A second
// range can write that run, so the race rule refuses the capture.  Its text names an Atomic
// as a cure for other doors, and it adds that a door of independent bodies takes none.

#include "../pool_host_rig.h"
#include "../sibling_wait_rig.h"

namespace waits = sibling_wait_rig;

int main() {
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    ::fixy::HeapArray<float> const items = waits::rig::make_items();
    ::fixy::View<float const> const read = items.view();
    static_cast<void>(waits::core::with_mut(waits::rig::make_items(), [&host, &read](auto out) noexcept {
        auto const read_capture = [&read](auto part) noexcept {
            static_cast<void>(part);
            static_cast<void>(read);
        };
        static_cast<void>(::fixy::spawn::for_each_cut(waits::grant_pool(), ::fixy::spawn::independent_parts(*host),
                                                      waits::kBudget, waits::kPlan, ::fixy::spawn::cuts(std::move(out)),
                                                      ::fixy::spawn::windows(), read_capture));
    }));
    return 0;
}
