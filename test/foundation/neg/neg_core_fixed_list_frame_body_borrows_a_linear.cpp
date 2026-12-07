// The free frame door with_mut of a FixedList calls its body with no consume
// of the captures of the body.  A body that holds a linear value of its caller
// by a reference that is not const can consume that value with no line of a
// rule, because the consume is in the body and the value is in the caller.
// The linear twin of the door refuses such a body, also a hand-written class
// with a reference member, and gives its reason (HoldsNoLinearValue of
// foundation/Linear.h).

#include <foundation/Linear.h>
#include <foundation/core/Array.h>
#include <foundation/core/List.h>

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

struct Borrower {
    End& end;
    template <class Run>
    void operator()(Run run) const noexcept {
        static_cast<void>(run);
        end.handle = 0;
    }
};
}  // namespace

int main() {
    namespace core = ::foundation::core;
    End end{1};
    core::FixedList<int, 4> list{};
    auto back = core::with_mut(std::move(list), Borrower{end});
    static_cast<void>(back);
    return 0;
}
