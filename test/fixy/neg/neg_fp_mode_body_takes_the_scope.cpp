// The door run_in_fp_mode gives its body the arguments of the caller and no
// scope.  So the result of the body cannot hold a borrow of the scope.  A body
// that asks for the scope has no call.

#include <foundation/core/FpMode.h>
#include <foundation/core/Ref.h>
#include <foundation/os/FpControl.h>

namespace {

[[maybe_unused]] void attempt() {
    namespace core = ::foundation::core;
    namespace os = ::foundation::os;
    [[maybe_unused]] auto const kept = os::run_in_fp_mode<core::kFpModeIeee>(
        [](os::FpScope<core::kFpModeIeee> const& scope) noexcept { return core::to(scope); });
}

}  // namespace

int main() { return 0; }
