// An arm of the rvalue match of an Option captures a linear end by a
// reference that is not const, so the arm could move the end out through the
// capture.  The match calls the arm, and no rule of the caller reads a consume
// through the capture.  The match refuses an arm that can consume a linear value of
// its caller through a reference (HoldsNoLinearValue of foundation/Linear.h).
#include <foundation/Linear.h>
#include <foundation/core/Choice.h>

namespace {
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] End {
    int handle = 0;
    constexpr explicit End(int value) noexcept : handle{value} {}
    constexpr End(End&&) noexcept = default;
    constexpr End& operator=(End&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    End(End const&) = delete("a linear end of the fixture does not copy");
    End& operator=(End const&) = delete("a linear end of the fixture does not copy");
};
}  // namespace

int main() {
    End end{7};
    return ::foundation::core::Option<int>::some(3).match(
        [&end](int value) noexcept {
            end.handle = value;
            return value;
        },
        [] noexcept { return 0; });
}
