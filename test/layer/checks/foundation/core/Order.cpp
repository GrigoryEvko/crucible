// The compile-time checks of foundation/core/Order.h.

#include <foundation/core/Order.h>

#include <foundation/core/Array.h>
#include <foundation/core/Number.h>

#include <compare>
#include <cstdint>

namespace foundation::core {

namespace detail::order_checks {

enum class Level : std::uint8_t {
    low = 1,
    high = 9
};

// A class whose <=> is that of its member, so the language states its order.
struct Position {
    std::uint32_t index = 0;
    [[nodiscard]] friend constexpr std::strong_ordering operator<=>(Position, Position) noexcept = default;
};

// A class whose <=> leaves two values with no order.
struct Reading {
    double value = 0;
    [[nodiscard]] friend constexpr std::partial_ordering operator<=>(Reading, Reading) noexcept = default;
};

static_assert(OrderOf<Ascending, int> && OrderOf<Ascending, std::uint64_t> && OrderOf<Ascending, Level>);
static_assert(OrderOf<Ascending, float> && OrderOf<Ascending, double> && OrderOf<Ascending, Position>);
static_assert(OrderOf<Descending, int> && OrderOf<Descending, double> && OrderOf<Descending, Position>);

// Two bool values, two readings with a NaN and two pointers have no order here.
static_assert(!OrderOf<Ascending, bool> && !OrderOf<Ascending, Reading> && !OrderOf<Ascending, int const*>);
static_assert(!OrderOf<Descending, bool> && !OrderOf<Descending, Reading> && !OrderOf<Descending, int const*>);

// Each value stands before a larger one, and Descending is the reverse.
static_assert(Ascending{}(-3, 2) && !Ascending{}(2, -3) && !Ascending{}(4u, 4u));
static_assert(Descending{}(2, -3) && !Descending{}(-3, 2) && !Descending{}(4u, 4u));
static_assert(Ascending{}(Level::low, Level::high) && Descending{}(Level::high, Level::low));
static_assert(Ascending{}(Position{1}, Position{2}) && !Ascending{}(Position{2}, Position{2}));
static_assert(Descending{}(Position{2}, Position{1}) && !Descending{}(Position{2}, Position{2}));

// The special values of an order over a float, from the first to the last.
// For each pair of places, exactly the earlier value stands before the later
// one, so the order is strict, total and transitive over these values.  A NaN
// has one place, and so has each zero.
template <class T>
[[nodiscard]] consteval bool orders_the_special_values() noexcept {
    T const nan = quiet_nan_of<T>;
    FixedArray<T, 12> const values{-nan, -infinity_of<T>,     -max_of<T>, T{-1},     -min_subnormal_of<T>, -T{0},
                                   T{0}, min_subnormal_of<T>, T{1},       max_of<T>, infinity_of<T>,       nan};
    int left_place = 0;
    for (T const left : values.view()) {
        int right_place = 0;
        for (T const right : values.view()) {
            if (Ascending{}(left, right) != (left_place < right_place)) return false;
            if (Descending{}(left, right) != (right_place < left_place)) return false;
            ++right_place;
        }
        ++left_place;
    }
    return left_place == 12;
}
static_assert(orders_the_special_values<float>() && orders_the_special_values<double>());

// A comparison with no statement, one that can throw, one that gives an int,
// one that holds state and a statement of another type make no order.
struct NoStatement {
    [[nodiscard]] constexpr bool operator()(int left, int right) const noexcept { return left <= right; }
};
struct Throws {
    static constexpr total_order_statement states_total_order{};
    [[nodiscard]] constexpr bool operator()(int left, int right) const { return left < right; }
};
struct GivesNumber {
    static constexpr total_order_statement states_total_order{};
    [[nodiscard]] constexpr int operator()(int left, int right) const noexcept { return left < right ? 1 : 0; }
};
struct HoldsState {
    static constexpr total_order_statement states_total_order{};
    int offset = 0;
    [[nodiscard]] constexpr bool operator()(int left, int right) const noexcept { return left + offset < right; }
};
struct StatesNumber {
    static constexpr int states_total_order = 1;
    [[nodiscard]] constexpr bool operator()(int left, int right) const noexcept { return left < right; }
};
struct States {
    static constexpr total_order_statement states_total_order{};
    [[nodiscard]] constexpr bool operator()(int left, int right) const noexcept { return left < right; }
};
static_assert(OrderOf<States, int> && !OrderOf<NoStatement, int> && !OrderOf<Throws, int>);
static_assert(!OrderOf<GivesNumber, int> && !OrderOf<HoldsState, int> && !OrderOf<StatesNumber, int>);
static_assert(!OrderOf<States, Position>);

// The key of an element is the element itself, and a temporary element gives
// none.
inline constexpr Position named{7};
static_assert(&ByElement{}(named) == &named);
template <class Element>
concept GivesKeyOfTemporary = requires(Element element) { ByElement{}(static_cast<Element&&>(element)); };
static_assert(!GivesKeyOfTemporary<Position>);

}  // namespace detail::order_checks

}  // namespace foundation::core
