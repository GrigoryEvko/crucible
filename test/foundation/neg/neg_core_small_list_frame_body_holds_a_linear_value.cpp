// The free frame door with_mut of a SmallList calls its body with no consume
// of the captures of the body.  A body that holds a linear value by value
// would end that value with no door, after the call.  The linear twin of the
// door refuses such a body, and gives its reason (LinearFrameBody of
// foundation/core/Region.h).

#include <foundation/Linear.h>
#include <foundation/core/Array.h>
#include <foundation/core/SmallList.h>

#include <cstddef>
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
    namespace core = ::foundation::core;
    core::SmallList<int, 4> list = core::mint_small_list<int, 4>(core::Quantity<core::unit::Element, std::size_t>{8});
    auto back = core::with_mut(std::move(list), [held = End{1}](auto run) noexcept { static_cast<void>(run); });
    static_cast<void>(back);
    return 0;
}
