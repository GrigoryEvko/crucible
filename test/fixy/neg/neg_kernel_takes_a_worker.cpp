// Negative compile test.  This file must fail to compile.
//
// A kernel takes a worker of a pool as an argument and joins two halves on it.  The capture
// of the kernel is empty, so the gate of run_kernel reads each argument too.  A worker
// states parks_its_caller{}, because its joiner can sleep and can run jobs of other callers.

#include <foundation/core/FpMode.h>
#include <foundation/effects/Ctx.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

namespace {
struct KernelBrand final {};
using KernelContext = rig::eff::KernelCtx<KernelBrand, ::foundation::core::kFpModeIeee>;
using KernelCall = rig::eff::KernelCall<KernelBrand, ::foundation::core::kFpModeIeee>;

[[maybe_unused]] void run(KernelContext const& ctx, rig::Worker& worker) noexcept {
    rig::eff::run_kernel(
        ctx,
        [](KernelCall const&, rig::Worker& lent) noexcept {
            lent.join([](rig::Worker&) noexcept {}, [](rig::Worker&) noexcept {});
        },
        worker);
}
}  // namespace

int main() { return 0; }
