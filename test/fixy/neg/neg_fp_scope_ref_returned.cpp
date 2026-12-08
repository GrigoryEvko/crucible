// The frame door with_fp_scope ends the scope when its body returns.  A body
// that gives back a Ref of the scope would give a Ref of an ended scope, so
// the door refuses a body whose result holds a borrow (FpScopeBody).

#include <foundation/core/FpMode.h>
#include <foundation/core/Ref.h>
#include <foundation/os/FpControl.h>

namespace {

[[maybe_unused]] void attempt() {
    namespace core = ::foundation::core;
    namespace os = ::foundation::os;
    [[maybe_unused]] auto const kept = os::with_fp_scope<core::kFpModeIeee>(
        [](os::FpScope<core::kFpModeIeee> const& scope) noexcept { return core::to(scope); });
}

}  // namespace

int main() { return 0; }
