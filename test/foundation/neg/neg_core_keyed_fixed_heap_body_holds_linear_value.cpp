// The body of the element door of a keyed holder of a FixedHeapArray captures
// a linear end by move.  The door calls the body, and a call is no consume, so
// the end would end with the body.  The door refuses a body that holds a
// linear value.

#include <foundation/Linear.h>
#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};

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
    core::Keyed<core::FixedHeapArray<int, 4>, WordsBrand> words{core::fixed_heap_array_owner<int, 4>,
                                                                ::foundation::effects::testing::test().alloc, 0};
    End end{7};
    words.with_element(core::index<0>(), [held = std::move(end)](int& element) noexcept { element = held.handle; });
    return words.read(core::index<0>());
}
