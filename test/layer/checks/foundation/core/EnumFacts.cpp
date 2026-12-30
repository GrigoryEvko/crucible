// The compile-time checks of foundation/core/EnumFacts.h.

#include <foundation/core/EnumFacts.h>

#include <cstdint>

namespace foundation::core::enum_facts_check {

struct Weight final {
    std::uint32_t grams = 0;
    [[nodiscard]] constexpr bool operator==(Weight const&) const noexcept = default;
};

struct OtherFact final {};

enum class Fruit : std::uint8_t {
    apple[[= Weight{180}]] = 1,
    // A fact of another class does not count as a weight.
    grape[[= OtherFact{}]][[= Weight{5}]] = 7,
    // Two weights are no weight, because no rule tells which one is right.
    melon[[= Weight{1}]][[= Weight{2}]] = 9,
    unknown = 11,
};

static_assert(enumerator_fact<Fruit>(1, Weight{}) == Weight{180});
static_assert(enumerator_fact<Fruit>(7, Weight{}) == Weight{5});
static_assert(enumerator_fact<Fruit>(9, Weight{3}) == Weight{3});
static_assert(enumerator_fact<Fruit>(11, Weight{3}) == Weight{3});
static_assert(enumerator_fact<Fruit>(12, Weight{3}) == Weight{3});
static_assert(count_enumerators_without<Fruit, Weight>() == 2);
static_assert(count_enumerators_without<Fruit, OtherFact>() == 3);

// An unscoped enumeration, whose second enumerator is an alias of the first.
enum Slot : std::uint32_t {
    READS = 4,
    ALIAS_OF_READS = 4,
    WRITES = 6
};

static_assert(enumerator_text_of<Slot>(4).value_or("") == "READS");
static_assert(enumerator_text_of<Slot>(6).value_or("") == "WRITES");
static_assert(enumerator_text_of<Slot>(5).is_none());
static_assert(enumerator_text_of<Fruit>(9).value_or("") == "melon");

}  // namespace foundation::core::enum_facts_check
