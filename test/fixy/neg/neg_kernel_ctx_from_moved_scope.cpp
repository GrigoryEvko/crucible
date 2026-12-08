// A kernel context holds the address of its FP scope, so the mint takes the
// scope only as an lvalue of the body of with_fp_scope.  Its overload for an
// rvalue is deleted.

#include <fixy/Ctx.h>
#include <foundation/core/FpMode.h>
#include <foundation/os/FpControl.h>

#include <utility>

namespace {

struct KernelBrand {};

[[maybe_unused]] void attempt() {
    namespace core = ::foundation::core;
    namespace os = ::foundation::os;
    os::with_fp_scope<core::kFpModeFlushToZero>([](os::FpScope<core::kFpModeFlushToZero> const& scope) noexcept {
        [[maybe_unused]] auto const& ctx = ::fixy::mint_kernel_context<KernelBrand>(std::move(scope));
    });
}

}  // namespace

int main() { return 0; }
