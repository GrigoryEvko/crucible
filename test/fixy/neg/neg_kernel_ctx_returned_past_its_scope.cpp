// A kernel context holds the address of the FP scope that minted it.  The
// frame door with_fp_scope ends the scope when its body returns, so a body
// that gives the context back would give a context of an ended scope.  The
// door refuses a body whose result holds a borrow (FpScopeBody).

#include <fixy/Ctx.h>
#include <foundation/core/FpMode.h>
#include <foundation/os/FpControl.h>

namespace {

struct KernelBrand {};

[[maybe_unused]] void attempt() {
    namespace core = ::foundation::core;
    namespace os = ::foundation::os;
    [[maybe_unused]] auto const& ctx =
        os::with_fp_scope<core::kFpModeFlushToZero>([](os::FpScope<core::kFpModeFlushToZero> const& scope) noexcept {
            return ::fixy::mint_kernel_context<KernelBrand>(scope);
        });
}

}  // namespace

int main() { return 0; }
