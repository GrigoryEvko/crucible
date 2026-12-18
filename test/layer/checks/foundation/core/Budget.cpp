// The compile-time checks of foundation/core/Budget.h.

#include <foundation/core/Budget.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::budget_checks {

struct SlotDomain final {};
struct WordDomain final {};
using Slots = CountOf<SlotDomain, std::uint16_t>;
using Words = CountOf<WordDomain, std::uint16_t>;
using SlotBudget = Budget<SlotDomain, std::uint16_t>;

// A budget takes only counts of its own domain, and a number is no count: the
// doors take count_type, and nothing else converts to it.
static_assert(std::is_same_v<SlotBudget::count_type, Slots>);
static_assert(!std::is_convertible_v<Words, Slots> && !std::is_convertible_v<std::uint16_t, Slots>);
static_assert(!std::is_convertible_v<ElementCount, Slots>);
static_assert(!std::is_default_constructible_v<SlotBudget> && !std::is_convertible_v<Slots, SlotBudget>);
static_assert(std::is_trivially_copyable_v<SlotBudget> && sizeof(SlotBudget) == 2 * sizeof(std::uint16_t));

// A spend that fits gives the count that is left, a spend past the cap gives
// no value and changes nothing, and a refund gives the count back.  The cap
// of the widest count spends in full.
[[nodiscard]] consteval bool spends_and_refunds() {
    SlotBudget budget{Slots{std::uint16_t{10}}};
    bool const is_first = budget.spend(Slots{std::uint16_t{6}}).is_some_and([](Slots left) noexcept {
        return left == Slots{std::uint16_t{4}};
    });
    bool const is_refused =
        budget.spend(Slots{std::uint16_t{5}}).is_none() && budget.spent() == Slots{std::uint16_t{6}};
    budget.refund(Slots{std::uint16_t{6}});
    bool const is_back = budget.spent() == Slots{std::uint16_t{0}} && budget.left() == budget.cap();
    SlotBudget full{Slots{std::uint16_t{0xFFFF}}};
    bool const is_full = full.spend(Slots{std::uint16_t{0xFFFF}}).is_some_and([](Slots left) noexcept {
        return left == Slots{std::uint16_t{0}};
    }) && full.spend(Slots{std::uint16_t{1}}).is_none();
    return is_first && is_refused && is_back && is_full;
}
static_assert(spends_and_refunds());

}  // namespace foundation::core::detail::budget_checks
