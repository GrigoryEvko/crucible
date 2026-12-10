// The compile-time checks of foundation/core/Oracle.h.

#include <foundation/core/Oracle.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::oracle_checks {

// A cell holds its state only in a build with the test oracles, and only while
// its condition holds.  Each other cell is an empty class that takes no byte
// of its owner.
static_assert(OracleCell<int>::is_checked == ::foundation::has_test_oracles);
static_assert(!OracleCell<int, false>::is_checked && std::is_empty_v<OracleCell<int, false>>);
static_assert(std::is_empty_v<OracleCell<long long>> == !::foundation::has_test_oracles);
static_assert(std::is_trivially_copyable_v<OracleCell<int, false>> && std::is_trivially_copyable_v<OracleCell<int>>);

struct HoldsAWord {
    std::uint32_t word = 0;
    [[no_unique_address]] OracleCell<bool, false> never{false};
};
static_assert(sizeof(HoldsAWord) == sizeof(std::uint32_t));

struct HoldsAMark {
    std::uint32_t word = 0;
    [[no_unique_address]] OracleCell<bool> mark{false};
};
inline constexpr std::size_t mark_bytes = ::foundation::has_test_oracles ? sizeof(std::uint32_t) : 0;
static_assert(sizeof(HoldsAMark) == sizeof(std::uint32_t) + mark_bytes);

// A cell takes no number and no bool in place of its state, and a kind is no
// number.
static_assert(!std::is_convertible_v<bool, OracleCell<bool>> && !std::is_default_constructible_v<OracleCell<bool>>);
static_assert(sizeof(OracleKind) == 1 && !std::is_convertible_v<OracleKind, int>);

// The kind of a postcondition of a door of the product has its own value.
static_assert(static_cast<std::uint8_t>(OracleKind::restated_write) == 8);
// The kind of the alias proof of two brands has its own value.
static_assert(static_cast<std::uint8_t>(OracleKind::aliased_brands) == 9);

// A write and a check that holds run in a constant evaluation, in each build.
[[nodiscard]] consteval bool writes_and_checks_a_cell() noexcept {
    OracleCell<bool> mark{false};
    mark.write([](bool& is_spent) noexcept { is_spent = true; });
    static constexpr Site here{};
    mark.require([](bool is_spent) noexcept { return is_spent; }, OracleKind::owed_alternative_end, here);
    CRUCIBLE_ORACLE(OracleKind::forged_tag, true);
    CRUCIBLE_ORACLE_AT(OracleKind::forged_tag, here, true);
    return true;
}
static_assert(writes_and_checks_a_cell());

// admits gives the fact for a cell with a state, and true for a cell with no
// state, in each build.
[[nodiscard]] consteval bool admits_the_fact_or_true() noexcept {
    OracleCell<bool> const spent{true};
    OracleCell<bool, false> const never{false};
    bool const is_spent = spent.admits([](bool mark) noexcept { return mark; });
    bool const is_clear = spent.admits([](bool mark) noexcept { return !mark; });
    bool const is_admitted = never.admits([](bool mark) noexcept { return mark; });
    return is_spent && is_clear == !::foundation::has_test_oracles && is_admitted;
}
static_assert(admits_the_fact_or_true());

}  // namespace foundation::core::detail::oracle_checks
