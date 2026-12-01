// The compile-time checks of foundation/core/UniqueValue.h.

#include <foundation/core/UniqueValue.h>

#include <foundation/core/Owner.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::unique_value_checks {

// One value, with no copy, and moves with no throw.
static_assert(sizeof(UniqueValue<std::uint64_t>) == sizeof(std::uint64_t));
static_assert(!std::is_copy_constructible_v<UniqueValue<std::uint64_t>>);
static_assert(!std::is_copy_assignable_v<UniqueValue<std::uint64_t>>);
static_assert(std::is_nothrow_move_constructible_v<UniqueValue<std::uint64_t>>);
static_assert(std::is_nothrow_move_assignable_v<UniqueValue<std::uint64_t>>);
static_assert(!std::is_convertible_v<std::uint64_t, UniqueValue<std::uint64_t>>);

// The move constructor is user-provided, so no byte route copies the value.
static_assert(!std::is_trivially_move_constructible_v<UniqueValue<std::uint64_t>>);
static_assert(!std::is_trivially_copyable_v<UniqueValue<std::uint64_t>>);

// A payload copies and ends as its bytes, and its value-initialized object is
// the empty value.  A written assignment, as a seal gives, is no bar, because
// the doors never assign a payload.
struct WithEnd {
    ~WithEnd() {}
};
struct WithNoDefault {
    explicit WithNoDefault(int /*value*/) {}
};
struct WithAssignment {
    std::uint64_t word = 0;
    WithAssignment() noexcept = default;
    WithAssignment(WithAssignment const&) noexcept = default;
    WithAssignment& operator=(WithAssignment const& /*other*/) noexcept { return *this; }
};
static_assert(UniqueValuePayload<std::uint64_t> && UniqueValuePayload<WithAssignment>);
static_assert(!UniqueValuePayload<WithEnd>);
static_assert(!UniqueValuePayload<WithNoDefault>);

// The empty value is a constant.  A default constructor that no constant
// evaluation can run, such as one that calls code of a caller, refuses the
// payload: a move would run it with no guard, and MoveRunsCode reads no
// default constructor.  A constant default constructor passes, and the moves
// copy its constant, so its branch for a run at run time never runs.
void count_a_default_start() noexcept;
struct WithCodeInDefault {
    std::uint64_t word = 0;
    WithCodeInDefault() noexcept { count_a_default_start(); }
    WithCodeInDefault(WithCodeInDefault const&) noexcept = default;
};
struct WithConstantDefault {
    std::uint64_t word = 0;
    constexpr WithConstantDefault() noexcept {
        if !consteval {
            count_a_default_start();
        }
    }
    WithConstantDefault(WithConstantDefault const&) noexcept = default;
};
static_assert(std::is_nothrow_default_constructible_v<WithCodeInDefault>);
static_assert(std::is_trivially_copy_constructible_v<WithCodeInDefault>);
static_assert(!UniqueValuePayload<WithCodeInDefault> && UniqueValuePayload<WithConstantDefault>);
static_assert(!MoveRunsCode<UniqueValue<WithConstantDefault>> && !AssignRunsCode<UniqueValue<WithConstantDefault>>);

// The class states its payload as the type of its code (stated_code_of_ of
// foundation/core/Owner.h): its move and its end run no code of a caller.
static_assert(!MoveRunsCode<UniqueValue<std::uint64_t>> && !EndRunsCode<UniqueValue<std::uint64_t>>);

// A class that holds a UniqueValue and defaults its moves runs no code either.
struct HolderOfOne {
    UniqueValue<std::uint64_t> held{};
    std::uint64_t count = 0;
};
static_assert(!MoveRunsCode<HolderOfOne> && !EndRunsCode<HolderOfOne>);

// The statement also speaks for the assignment: the assignment of the class
// starts a copy of the value in place and assigns none, so the walk of
// AssignRunsCode reads it as the move and the end of the payload.  The
// assignment of WithAssignment is written and keeps the word of its target, so
// a UniqueValue that assigned its payload would keep its old value.
static_assert(!AssignRunsCode<UniqueValue<std::uint64_t>> && !AssignRunsCode<HolderOfOne>);
static_assert(AssignRunsCode<WithAssignment> && !AssignRunsCode<UniqueValue<WithAssignment>>);
consteval bool assigns_no_payload() {
    WithAssignment seven{};
    seven.word = 7;
    UniqueValue<WithAssignment> source{seven};
    UniqueValue<WithAssignment> target{};
    target = std::move(source);
    return target.value().word == 7;
}
static_assert(assigns_no_payload());

// A move gives the value to the target and leaves the empty value in the
// source, and a move assignment does the same.  The old name of a source is a
// second reference to it, as in test_core_identity.cpp, so the read of the
// moved-from object is a read of the state that the move left.
consteval bool moves_under_the_old_name(UniqueValue<std::uint64_t>& value, UniqueValue<std::uint64_t>& old_name) {
    UniqueValue<std::uint64_t> const moved{std::move(value)};
    return moved.value() == 7 && old_name.value() == 0;
}
consteval bool assigns_under_the_old_name(UniqueValue<std::uint64_t>& target, UniqueValue<std::uint64_t>& value,
                                          UniqueValue<std::uint64_t>& old_name) {
    target = std::move(value);
    return target.value() == 7 && old_name.value() == 0;
}
consteval bool moves_the_value() {
    UniqueValue<std::uint64_t> source{std::uint64_t{7}};
    UniqueValue<std::uint64_t> assigned_source{std::uint64_t{7}};
    UniqueValue<std::uint64_t> target{std::uint64_t{3}};
    return moves_under_the_old_name(source, source)
        && assigns_under_the_old_name(target, assigned_source, assigned_source);
}
static_assert(moves_the_value());

}  // namespace detail::unique_value_checks

}  // namespace foundation::core
