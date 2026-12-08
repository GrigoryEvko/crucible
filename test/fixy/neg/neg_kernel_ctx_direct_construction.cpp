// A kernel context comes only from mint_kernel_context, which reads the
// address of a live FP scope and the calling thread.  The constructor of the
// source of a kernel context is private, and its one friend is the context, so
// no code builds a context with a thread that is not the thread of the mint.

#include <foundation/core/FpMode.h>
#include <foundation/effects/Ctx.h>

namespace {

struct KernelBrand {};

using Source = ::foundation::effects::ctx_cap::KernelSource<KernelBrand, ::foundation::core::kFpModeIeee>;

[[maybe_unused]] void attempt() {
    ::foundation::os::with_fp_scope<::foundation::core::kFpModeIeee>(
        [](::foundation::os::FpScope<::foundation::core::kFpModeIeee> const& scope) noexcept {
            [[maybe_unused]] Source const source{scope, ::foundation::core::ThreadIdentity::no_thread};
        });
}

}  // namespace

int main() { return 0; }
