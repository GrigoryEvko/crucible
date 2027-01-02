// Negative compile test.  This file must fail to compile.
//
// The build of a Lazy joins two halves on a worker of a pool.  The joiner can help with a
// job of another caller that asks for the same Lazy.  That job waits for the end of the
// build, which is below it on the same thread, so the wait never ends.  A worker states
// parks_its_caller{}, and get_or_init refuses the build.

#include <fixy/handle/Once.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;
using WaitCtx =
    rig::eff::Ctx<rig::eff::Bg, rig::eff::Row<rig::eff::Effect::Bg, rig::eff::Effect::Alloc, rig::eff::Effect::Div>>;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::handle::Lazy<int> value{};
        static_cast<void>(value.get_or_init(WaitCtx{rig::eff::testing::bg()}, [&caller]() noexcept {
            caller.join([](rig::Worker&) noexcept {}, [](rig::Worker&) noexcept {});
            return 1;
        }));
    });
}
