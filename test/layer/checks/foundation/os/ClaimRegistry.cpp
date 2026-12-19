// The compile-time checks of foundation/os/ClaimRegistry.h.

#include <foundation/os/ClaimRegistry.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os::detail::claim_registry_checks {

// The largest mark: a fork epoch folded to 30 bits, plus one.
inline constexpr std::uint32_t kLargestMark = std::uint32_t{1} << 30U;

// Each claiming word is 2 or more, so no claim reads free or published, and
// the claiming word of the largest mark with a waiter fits 32 bits.
static_assert(claiming_word(1) > kClaimPublished && claiming_word(1) > kClaimFree);
static_assert(claiming_waited_word(kLargestMark) == (std::uint32_t{1} << 31U | 1U));
static_assert(claiming_waited_word(kLargestMark) > claiming_word(kLargestMark));

// A word is a claim of a mark with a waiter or with none, and of no other
// mark, and free and published are claims of no mark.
static_assert(is_claim_of(claiming_word(5), 5) && is_claim_of(claiming_waited_word(5), 5));
static_assert(!is_claim_of(claiming_word(5), 6) && !is_claim_of(claiming_waited_word(6), 5));
static_assert(!is_claim_of(kClaimFree, 1) && !is_claim_of(kClaimPublished, 1));
static_assert(is_claim_of(claiming_waited_word(kLargestMark), kLargestMark));

// A registry is built at compile time, so a constinit registry of the
// process needs no constructor at run time, and it does not copy or move,
// because a waiter sleeps on the address of its word.
consteval bool builds_at_compile_time() {
    ClaimRegistry<4> const registry{};
    return registry.size() == 4;
}
static_assert(builds_at_compile_time());
static_assert(!std::is_copy_constructible_v<ClaimRegistry<4>> && !std::is_move_constructible_v<ClaimRegistry<4>>);

}  // namespace foundation::os::detail::claim_registry_checks
