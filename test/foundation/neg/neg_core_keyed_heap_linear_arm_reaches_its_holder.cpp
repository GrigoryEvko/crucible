// An arm of the element door of a keyed holder of a HeapArray reaches its
// holder and holds a linear value by value.  The key twin and the linear twin
// of the door each refuse such an arm, so each states the fact of the other
// and only the key twin binds: the call gives the reason of the key, and not
// "call of overloaded with_element is ambiguous".

#include <foundation/Linear.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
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

[[nodiscard]] core::HeapArray<std::uint64_t> mint_storage() noexcept {
    return core::mint_heap_array(::foundation::effects::testing::test().alloc,
                                 core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{0});
}

}  // namespace

int main() {
    core::Keyed<core::HeapArray<std::uint64_t>, WordsBrand> words{mint_storage()};
    End end{7};
    words.with_element(
        1,
        [&words, held = std::move(end)](std::uint64_t& word) noexcept {
            word = words.size() + static_cast<std::uint64_t>(held.handle);
        },
        [] noexcept {});
    return static_cast<int>(words.size());
}
