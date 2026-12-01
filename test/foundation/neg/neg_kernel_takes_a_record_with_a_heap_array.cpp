// A kernel takes by value a record with a HeapArray member, so the end of the
// kernel frees the elements of the array, and a free can take a lock.
// run_kernel refuses a kernel argument that holds an owner by value
// (KernelArgument of foundation/effects/Ctx.h).

#include <foundation/core/Array.h>
#include <foundation/core/FpMode.h>
#include <foundation/effects/Ctx.h>

namespace {
struct KernelBrand final {};

using KernelContext = ::foundation::effects::KernelCtx<KernelBrand, ::foundation::core::kFpModeIeee>;
using KernelCall = ::foundation::effects::KernelCall<KernelBrand, ::foundation::core::kFpModeIeee>;

struct Buffers final {
    ::foundation::core::HeapArray<float> values;
};

[[maybe_unused]] void run(KernelContext const& ctx, Buffers buffers) noexcept {
    ::foundation::effects::run_kernel(
        ctx,
        [](KernelCall const& call, Buffers held) noexcept {
            static_cast<void>(call);
            static_cast<void>(held);
        },
        static_cast<Buffers&&>(buffers));
}
}  // namespace

int main() { return 0; }
