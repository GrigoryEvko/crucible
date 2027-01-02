// The compile-time checks of foundation/core/OwnerParts.h.

#include <foundation/core/OwnerParts.h>

#include <foundation/Pinned.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Region.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::detail::owner_parts_self_test {

// The owner of two stages: a state for each one, a count that the first one writes and the
// second one reads, a limit that no code changes, a stop that a third thread gives, and a
// thread that only the code at rest uses.
struct Owner final {
    int first_state = 0;
    std::uint64_t second_state = 0;
    Atomic<std::uint64_t> count{0};
    std::uint64_t const limit = 8;
    mutable Atomic<bool> stop{false};
    int thread = 0;

    using First = PartRole<Writes<^^Owner::first_state, ^^Owner::count>, Reads<^^Owner::limit, ^^Owner::stop>>;
    using Second = PartRole<Writes<^^Owner::second_state>, Reads<^^Owner::count, ^^Owner::limit, ^^Owner::stop>>;
    using parts_plan =
        PartPlan<Owner, Beside<Writes<^^Owner::stop>, Reads<^^Owner::count>>, AtRest<^^Owner::thread>, First, Second>;
};
using First = Owner::First;
using Second = Owner::Second;
using Third = PartRole<Writes<^^Owner::thread>>;
using FirstParts = OwnerParts<Owner, First>;
using SecondParts = OwnerParts<Owner, Second>;

// The plan holds its facts, and its two roles are the only ones that get parts.
static_assert(holds_plan_facts_v<Owner::parts_plan>);
static_assert(RoleOfOwner<Owner, First> && RoleOfOwner<Owner, Second> && !RoleOfOwner<Owner, Third>);

// A class has a plan when it names one itself.  A class with no plan has none, a derived class
// inherits the plan of another class, and a class with a private alias shows none.
struct NoPlan final {
    int state = 0;
};
struct PlannedBase {
    using parts_plan = PartPlan<PlannedBase, Beside<>, AtRest<>>;
};
struct Derived final : PlannedBase {
    int state = 0;
};
class HiddenPlan final {
    using parts_plan = PartPlan<HiddenPlan, Beside<>, AtRest<>>;
};
struct PlanOfNoKind final {
    using parts_plan = int;
};
static_assert(NamesPartsPlan<Owner> && NamesPartsPlan<PlannedBase> && !NamesPartsPlan<Owner const>);
static_assert(!NamesPartsPlan<NoPlan> && !NamesPartsPlan<Derived> && !NamesPartsPlan<HiddenPlan>);
static_assert(!NamesPartsPlan<PlanOfNoKind>);

// An empty base holds no member, so an owner can have one.
struct PinnedOwner final : ::foundation::Pinned<PinnedOwner> {
    int state = 0;

    using Writing = PartRole<Writes<^^PinnedOwner::state>>;
    using parts_plan = PartPlan<PinnedOwner, Beside<>, AtRest<>, Writing>;
};
static_assert(holds_plan_facts_v<PinnedOwner::parts_plan>);

// A member of a write list comes as a reference that writes, and a member of a read list as a
// reference to const.
static_assert(std::is_same_v<decltype(std::declval<FirstParts const&>().get<^^Owner::first_state>()), int&>);
static_assert(
    std::is_same_v<decltype(std::declval<SecondParts const&>().get<^^Owner::count>()), Atomic<std::uint64_t> const&>);
static_assert(std::is_same_v<decltype(std::declval<FirstParts const&>().get<^^Owner::limit>()), std::uint64_t const&>);

// A role reaches no member of another role, and none at rest.
template <class Parts, std::meta::info Member>
concept Gives = requires(Parts const& parts) { parts.template get<Member>(); };
static_assert(Gives<FirstParts, ^^Owner::first_state> && !Gives<FirstParts, ^^Owner::second_state>);
static_assert(Gives<SecondParts, ^^Owner::second_state> && !Gives<SecondParts, ^^Owner::first_state>);
static_assert(!Gives<FirstParts, ^^Owner::thread> && !Gives<SecondParts, ^^Owner::thread>);

// The parts are one address, and they come only from the mint.  A fixture holds that a temporary
// owner gives none.  A call passes them in a register, and no bytes of an address make them.
static_assert(sizeof(FirstParts) == sizeof(Owner*) && std::is_trivially_copy_constructible_v<FirstParts>
              && std::is_trivially_destructible_v<FirstParts> && !std::is_trivially_copyable_v<FirstParts>);
static_assert(!std::is_constructible_v<FirstParts, Owner&> && !std::is_default_constructible_v<FirstParts>);

// A use of the parts reads and writes the members of the owner itself.
consteval bool write_through_parts() {
    Owner owner{};
    auto const first = mint_owner_parts<First>(owner);
    auto const second = mint_owner_parts<Second>(owner);
    first.get<^^Owner::first_state>() = 3;
    second.get<^^Owner::second_state>() = second.get<^^Owner::limit>();
    return owner.first_state == 3 && owner.second_state == 8;
}
static_assert(write_through_parts());

// A body in a function template takes a reference out of the parts in a statement of its own, and
// a body that captures the reference writes the member too (the use).
template <class Given>
constexpr int write_in_bodies(Given& owner, int value) {
    FirstParts const parts = mint_owner_parts<First>(owner);
    int& state = parts.get<^^Owner::first_state>();
    auto const write_captured = [&state, value]() noexcept { state = value; };
    auto const add_through_parts = [parts, value]() noexcept {
        int& own = parts.get<^^Owner::first_state>();
        own += value;
    };
    write_captured();
    add_through_parts();
    return owner.first_state;
}
static_assert([] consteval {
    Owner owner{};
    return write_in_bodies(owner, 4) == 8;
}());

// Two of three roles write each cell, each one in one atomic step, and the third one and a
// thread beside them can read it.  A role that writes a cell gets a reference that writes.
struct SharingOwner final {
    Atomic<std::uint64_t> refusals{0};
    Atomic<bool> has_told{false};
    Atomic<std::uint32_t, Counter> steps{0};
};
using Counting = PartRole<WritesShared<^^SharingOwner::refusals, ^^SharingOwner::steps>>;
using Telling = PartRole<WritesShared<^^SharingOwner::refusals, ^^SharingOwner::has_told>>;
using Stepping =
    PartRole<WritesShared<^^SharingOwner::has_told, ^^SharingOwner::steps>, Reads<^^SharingOwner::refusals>>;
using SharingPlan =
    PartPlan<SharingOwner, Beside<Reads<^^SharingOwner::refusals>>, AtRest<>, Counting, Telling, Stepping>;
static_assert(holds_plan_facts_v<SharingPlan>);
static_assert(
    std::is_same_v<decltype(std::declval<OwnerParts<SharingOwner, Telling> const&>().get<^^SharingOwner::has_told>()),
                   Atomic<bool>&>);

// A cell of many writers is a cell of the base with one step for each thread, or a class of the
// base of such cells and const parts, as the two classes here.  A cell of one writer and a plain
// value are none, and a class that holds one of them is none.  A fixture holds the refusal of a
// class outside the base.
struct CellRole final {};
struct CellsOfMany final {
    Atomic<bool> first{false};
    Atomic<bool> second{false};
    std::uint64_t const limit = 8;
};
struct CellBesidePlain final {
    Atomic<bool> first{false};
    std::uint64_t plain = 0;
};
static_assert(is_cell_of_many_writers_(^^Atomic<std::uint64_t>) && is_cell_of_many_writers_(^^Atomic<bool>));
static_assert(is_cell_of_many_writers_(^^Atomic<std::uint64_t, Counter>));
static_assert(!is_cell_of_many_writers_(^^Atomic<std::uint64_t, ::foundation::SoleWriterProof<Owner, CellRole>>));
static_assert(!is_cell_of_many_writers_(^^Atomic<std::uint64_t, SoleWriter<CellRole, CellRole>>));
static_assert(!is_cell_of_many_writers_(^^unsigned) && !is_cell_of_many_writers_(^^View<int const>));
static_assert(is_cell_of_many_writers_(^^CellsOfMany) && !is_cell_of_many_writers_(^^CellBesidePlain));
static_assert(!is_cell_of_many_writers_(^^CellRole));

// The store check reads the lists of the parts.  The owner holds a View that only the keeping
// role writes, so a body with the parts of the plain role passes, and a body with the parts of
// the keeping role, or with the owner itself, does not.
struct KeepingOwner final {
    View<int const> kept{};
    int number = 0;
};
using Keeping = PartRole<Writes<^^KeepingOwner::kept>>;
using Plain = PartRole<Writes<^^KeepingOwner::number>>;
using KeepingPlan = PartPlan<KeepingOwner, Beside<>, AtRest<>, Keeping, Plain>;
static_assert(holds_plan_facts_v<KeepingPlan>);

template <class Held>
struct BodyWith final {
    Held held;
    void operator()() const noexcept {}
};
static_assert(StoresNoBorrowOutside<BodyWith<OwnerParts<KeepingOwner, Plain>>>);
static_assert(!StoresNoBorrowOutside<BodyWith<OwnerParts<KeepingOwner, Keeping>>>);
static_assert(!StoresNoBorrowOutside<BodyWith<KeepingOwner&>>);

// A role that only reads the View stores nothing into it.
using Reading = PartRole<Reads<^^KeepingOwner::kept>, Writes<^^KeepingOwner::number>>;
static_assert(StoresNoBorrowOutside<BodyWith<OwnerParts<KeepingOwner, Reading>>>);

}  // namespace foundation::core::detail::owner_parts_self_test
