// An access of a target builtin that runs past its block, under
// AddressSanitizer.
//
// GCC gives no check of a sanitizer to a masked load, to a masked store and
// to a store past the caches.  The form gives its bytes to the sanitizer first
// (foundation/core/BuiltinAccess.h), so an access past a block must end the
// process with a report.
//
//   test_builtin_access_overrun load    a prefix load of 12 lanes of 4 bytes
//                                       from a block of 10 lanes
//   test_builtin_access_overrun store   a prefix store of 12 lanes into it
//   test_builtin_access_overrun line    a store past the caches of the line
//                                       after a block of two lines
//
// The program compiles for x86-64-v4, so the prefix forms take their masked
// arms.  test/foundation/CMakeLists.txt registers it only in a build with
// AddressSanitizer, and each test passes only on the report of its access.

#include <fixy/OwnedRegion.h>
#include <fixy/os/Args.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/Simd.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/os/MemoryLevel.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::foundation::core::HeapArray;
using ::foundation::core::HeapCount;
using ::foundation::core::TextView;
using ::foundation::os::MemoryLine;
using Lanes = ::foundation::simd::vec<std::uint32_t, 16>;
static_assert(::foundation::simd::kPrefixLoadIsMasked);

constexpr std::size_t kHeldLanes = 10;
constexpr std::size_t kTakenLanes = 12;
constexpr std::size_t kHeldLines = 2;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[builtin-access-overrun]: a raw count past a block goes to the prefix forms and to a store past the caches, which AddressSanitizer must refuse")

[[gnu::noipa, nodiscard]] std::uint32_t load_past_block(HeapArray<std::uint32_t> const& block,
                                                        std::size_t lanes) noexcept {
    // The foreign View claims the lanes past the block, which no View of the block does.
    ::foundation::core::View<std::uint32_t const> const claimed = ::foundation::core::mint_foreign_view(
        ::foundation::core::foreign_first(block.view()), ::foundation::core::ElementCount{lanes});
    Lanes const loaded = ::foundation::simd::load_prefix<Lanes>(claimed);
    return loaded.raw()[0];
}

// The View of an array lends no element to write, so a write takes the address
// of the block as a number.
template <class T>
[[nodiscard]] std::uintptr_t address_of(HeapArray<T> const& block) noexcept {
    return __builtin_bit_cast(std::uintptr_t, ::foundation::core::foreign_first(block.view()));
}

// The permission of the foreign region that claims the lanes past the block.
struct ClaimedLanes {
    using permission_row = ::foundation::effects::Row<>;
};

[[gnu::noipa]] void store_past_block(std::uintptr_t block, std::size_t lanes) noexcept {
    auto claimed = ::fixy::mint_foreign_owned_region(__builtin_bit_cast(std::uint32_t*, block),
                                                     ::foundation::core::ElementCount{lanes},
                                                     ::foundation::permissions::mint_permission_root<ClaimedLanes>());
    ::foundation::linear::drop(::fixy::with_mut(
        std::move(claimed), [](auto run) noexcept { ::foundation::simd::store_prefix(Lanes{1U}, std::move(run)); }));
}

[[gnu::noipa]] void store_line_past_block(std::uintptr_t block, std::size_t line) noexcept {
    ::foundation::os::PastCacheStores stores{};
    MemoryLine* const past = __builtin_bit_cast(MemoryLine*, block) + line;
    stores.store(*past, MemoryLine{7});
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

[[nodiscard]] bool is_word(TextView word) noexcept {
    return ::fixy::os::args().get(1).is_some_and(
        [word](::foundation::core::CText held) noexcept { return held.view() == word; });
}

}  // namespace

int main() {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    HeapArray<std::uint32_t> const lanes =
        ::foundation::core::mint_heap_array(alloc, HeapCount<std::uint32_t>::constant<kHeldLanes>(), std::uint32_t{1});
    HeapArray<MemoryLine> const lines =
        ::foundation::core::mint_heap_array(alloc, HeapCount<MemoryLine>::constant<kHeldLines>(), MemoryLine{});
    std::uint32_t first_lane = 0;
    if (is_word("load")) {
        first_lane = load_past_block(lanes, kTakenLanes);
    } else if (is_word("store")) {
        store_past_block(address_of(lanes), kTakenLanes);
    } else {
        store_line_past_block(address_of(lines), kHeldLines);
    }
    ::foundation::core::report(::foundation::core::Sink::Out, "the access past the block gave no report, lane {}\n",
                               first_lane);
    return 0;
}
