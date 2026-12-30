// Negative compile test.  This file must fail to compile.
//
// The error of a grain names a row of a table by its number, so it is a borrow of the
// table.  The table can be a local of the grain, which ended before the caller reads the
// error.  GrainErrorValue asks for a value with no borrow, and the body fails GrainBody.

#include "../stored_borrow_rig.h"
#include "../thread_token_rig.h"

namespace rig = stored_borrow_rig;
using Error = thread_token_rig::RowOfTable;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope const scope{};
        auto const grain = [](rig::Worker&, rig::core::GrainId) noexcept -> ::fixy::Result<rig::core::Unit, Error> {
            return ::fixy::err(Error{.row = 1});
        };
        static_cast<void>(
            caller.for_each_grain(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain).is_ok());
    });
}
