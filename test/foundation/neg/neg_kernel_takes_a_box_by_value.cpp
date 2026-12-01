// A kernel takes a Box by value, so the end of the kernel frees the storage of
// the Box, and a free can take a lock.  run_kernel refuses a kernel argument
// that is an owner (KernelArgument of foundation/effects/Ctx.h).

#include <foundation/core/FpMode.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Ctx.h>

namespace {
struct KernelBrand final {};

using KernelContext = ::foundation::effects::KernelCtx<KernelBrand, ::foundation::core::kFpModeIeee>;
using KernelCall = ::foundation::effects::KernelCall<KernelBrand, ::foundation::core::kFpModeIeee>;
using OwnedInt = ::foundation::core::Box<int>;

[[maybe_unused]] void run(KernelContext const& ctx, OwnedInt box) noexcept {
    ::foundation::effects::run_kernel(
        ctx,
        [](KernelCall const& call, OwnedInt owned) noexcept {
            static_cast<void>(call);
            static_cast<void>(owned);
        },
        static_cast<OwnedInt&&>(box));
}
}  // namespace

int main() { return 0; }
