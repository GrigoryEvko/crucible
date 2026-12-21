// The none arm of the element door of a keyed holder of a HeapArray captures
// its holder and gives it new storage.  The gate reads each arm of the door.
// A holder holds its key, so the gate of the key refuses an arm that reaches
// the holder.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};

[[nodiscard]] core::HeapArray<std::uint64_t> mint_storage() noexcept {
    return core::mint_heap_array(::foundation::effects::testing::test().alloc,
                                 core::HeapCount<std::uint64_t>::constant<4>(), std::uint64_t{0});
}

}  // namespace

int main() {
    core::Keyed<core::HeapArray<std::uint64_t>, WordsBrand> words{mint_storage()};
    words.with_element(
        9, [](std::uint64_t& word) noexcept { word = 1; }, [&words] noexcept { words.replace(mint_storage()); });
    return static_cast<int>(words.size());
}
