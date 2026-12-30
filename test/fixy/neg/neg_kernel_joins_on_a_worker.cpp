// Negative compile test.  This file must fail to compile.
//
// A kernel captures a worker of a pool and joins two halves on it.  A kernel waits for
// nobody, and the joiner would run jobs of other callers under the context of the kernel.
// So a worker states parks_its_caller{}, and run_kernel refuses the kernel.

#include <foundation/core/FpMode.h>
#include <foundation/effects/Ctx.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

namespace {
struct KernelBrand final {};
using KernelContext = rig::eff::KernelCtx<KernelBrand, ::foundation::core::kFpModeIeee>;
using KernelCall = rig::eff::KernelCall<KernelBrand, ::foundation::core::kFpModeIeee>;

[[maybe_unused]] void run(KernelContext const& ctx, rig::Worker& worker) noexcept {
    rig::eff::run_kernel(ctx, [&worker](KernelCall const&) noexcept {
        worker.join([](rig::Worker&) noexcept {}, [](rig::Worker&) noexcept {});
    });
}
}  // namespace

int main() { return 0; }
