// An arm of the rvalue match of an Option holds a Ref of a linear end by
// value.  The Ref is not const, so the arm could move the end out through it.
// The match calls the arm, and no rule of the caller reads a consume through
// the Ref.  The match refuses an arm with a member by value whose class
// states a borrow of a linear object that the arm can consume
// (HoldsNoLinearValue of foundation/Linear.h).  It is the same refusal as for
// a capture by reference.
#include <foundation/Linear.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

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
    auto const end_ref = ::foundation::core::to(end);
    return ::foundation::core::Option<int>::some(3).match(
        [end_ref](int value) noexcept {
            (*end_ref).handle = value;
            return value;
        },
        [] noexcept { return 0; });
}
