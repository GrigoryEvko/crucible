// The door run_in_fp_mode returns the result of its body.  A body can be a
// temporary, so a reference to a part of it would dangle after the call.  The
// door refuses a result that borrows a part of the body (FpModeBody).

#include <foundation/core/FpMode.h>
#include <foundation/os/FpControl.h>

namespace {

[[maybe_unused]] void attempt() {
    namespace core = ::foundation::core;
    namespace os = ::foundation::os;
    [[maybe_unused]] int const seen =
        os::run_in_fp_mode<core::kFpModeIeee>([kept = 3]() noexcept -> int const& { return kept; });
}

}  // namespace

int main() { return 0; }
