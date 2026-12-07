// A door lends a closure that captures a linear end by move to call_lent.  The
// lent door can call the body more than one time or not at all, and a call is
// no consume, so the end would end with the closure.  call_lent refuses a body
// that holds a linear value, and the deleted twin gives the reason.
#include <foundation/Linear.h>

#include <utility>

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
    End end{9};
    int const handle = ::foundation::linear::call_lent([held = std::move(end)]() noexcept { return held.handle; });
    return handle;
}
