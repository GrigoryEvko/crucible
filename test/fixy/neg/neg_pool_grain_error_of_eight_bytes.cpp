// Negative compile test.  This file must fail to compile.
//
// The error of a grain has 8 bytes.  One word holds the number of the lowest failed grain
// and its error, so an error has at most 4 bytes, and the body fails GrainBody.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct WideError {
    unsigned long position = 0;
};

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        auto const grain = [](rig::Worker&,
                              rig::core::GrainId at) noexcept -> ::fixy::Result<rig::core::Unit, WideError> {
            return ::fixy::err(WideError{at.raw()});
        };
        static_cast<void>(
            caller.for_each_grain(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain).is_ok());
    });
}
