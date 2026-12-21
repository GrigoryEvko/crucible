// An arm of the element door of a keyed holder of a HeapArray captures an
// ErasedAddress.  The address is the address of a closure that reaches the
// holder.  The arm gives the closure back with restore, and its call gives the
// holder new storage under the element that the door lends.  The gate of the
// key reads no class behind the address.  The gate of an erased object refuses
// the arm.

#include <foundation/core/Array.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace core = ::foundation::core;

namespace {

struct WordsBrand final {};

[[nodiscard]] core::HeapArray<std::uint32_t> mint_storage() noexcept {
    return core::mint_heap_array(::foundation::effects::testing::test().alloc,
                                 core::HeapCount<std::uint32_t>::constant<8>(), std::uint32_t{0});
}

}  // namespace

int main() {
    core::Keyed<core::HeapArray<std::uint32_t>, WordsBrand> words{mint_storage()};
    auto reopen = [&words]() noexcept { words.replace(mint_storage()); };
    core::ErasedAddress const hidden = core::mint_erased_address(reopen);
    words.with_element(
        3,
        [hidden](std::uint32_t& slot) noexcept {
            ::foundation::core::detail::restore_erased_<decltype(reopen)>(hidden)();
            slot = 1;
        },
        [] noexcept {});
    return static_cast<int>(words.size());
}
