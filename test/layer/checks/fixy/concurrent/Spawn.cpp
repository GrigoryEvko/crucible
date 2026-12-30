// The compile-time checks of fixy/concurrent/Spawn.h.

#include <fixy/concurrent/Spawn.h>

#include <foundation/Sharded.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/StaticText.h>

namespace fixy::spawn::detail::spawn_self_test {

namespace atom_spawn = ::fixy::atom::spawn;
using ::fixy::atom::IsAtom;

// ── The rationale atoms ─────────────────────────────────────────────

static_assert(atom_spawn::rationale_nonempty_v<::fixy::atom::ctrl::rationale{"x"}>);
static_assert(atom_spawn::rationale_nonempty_v<::fixy::atom::ctrl::rationale{"reason"}>);
static_assert(!atom_spawn::rationale_nonempty_v<::fixy::atom::ctrl::rationale{""}>);

// Each one is an atom, on the axis design note 2 names.
static_assert(IsAtom<atom_spawn::detach_with<"r">>);
static_assert(IsAtom<atom_spawn::syscall_only<"r">>);
static_assert(IsAtom<atom_spawn::subprocess<"r">>);
static_assert(atom_spawn::detach_with<"r">::axis == Axis::Protocol);
static_assert(atom_spawn::syscall_only<"r">::axis == Axis::Protocol);
static_assert(atom_spawn::subprocess<"r">::axis == Axis::Protocol);

// Stating a justification performs no operation, so none of them lifts to
// an effect row.  That is what keeps a rationale out of a context gate.
static_assert(!::foundation::effects::LiftsToRow<atom_spawn::detach_with<"r">>,
              "a rationale atom must not lift to a row: saying why is not doing anything.");
static_assert(!::foundation::effects::LiftsToRow<atom_spawn::syscall_only<"r">>);
static_assert(!::foundation::effects::LiftsToRow<atom_spawn::subprocess<"r">>);

static_assert(::fixy::atom::detail::every_roster_member_is_atom_<::fixy::atom::detail::spawn_atom_samples>(),
              "fixy/concurrent/Spawn.h: a member of spawn_atom_samples is not an atom.");
static_assert(
    ::fixy::atom::detail::every_roster_member_on_axis_<::fixy::atom::detail::spawn_atom_samples, Axis::Protocol>(),
    "fixy/concurrent/Spawn.h: every spawn rationale atom engages Axis::Protocol.");

static_assert(std::is_empty_v<atom_spawn::detach_with<"x">>);
static_assert(sizeof(atom_spawn::detach_with<"x">) == 1);
static_assert(atom_spawn::detach_with<"audit">::reason.size() == 6);  // "audit" plus the terminator

// The rationale is part of the type, so two reasons are two types.
static_assert(!std::is_same_v<atom_spawn::detach_with<"reason_a">, atom_spawn::detach_with<"reason_b">>);
static_assert(!std::is_same_v<atom_spawn::detach_with<"x">, atom_spawn::syscall_only<"x">>);

// ── The throws gate ─────────────────────────────────────────────────

struct PlainCallable {
    void operator()() const noexcept {}
};

// A callable whose type names the atom, at the default family and at a
// named one.
template <typename Marker>
struct MarkedCallable {
    void operator()() const noexcept {}
};

struct SampleException {};

static_assert(detail::no_callable_throws_v<PlainCallable>);
static_assert(detail::no_callable_throws_v<PlainCallable, PlainCallable>);
static_assert(!detail::no_callable_throws_v<MarkedCallable<::fixy::atom::ctrl::throws<>>>);
static_assert(!detail::no_callable_throws_v<MarkedCallable<::fixy::atom::ctrl::throws<SampleException>>>,
              "a callable marked with a named exception family must be refused too. A search for the default "
              "family alone lets this case pass.");
static_assert(!detail::no_callable_throws_v<PlainCallable, MarkedCallable<::fixy::atom::ctrl::throws<>>>,
              "one marked callable anywhere in the pack refuses the whole spawn.");
static_assert(detail::no_callable_throws_v<>, "an empty pack spawns nothing and carries no throw.");

// ── The elements of the parallel loops ──────────────────────────────

// Two threads can write the object of each Ref and View here, so no race rule
// refuses an element.  A loop refuses each one that can keep a borrow of the
// frame of a body: a Ref, a View, a class, a cell or an owner that holds one.
struct SharedBrand final {};
struct SharedNumber {
    using brand_type = SharedBrand;
    ::foundation::core::Atomic<int> value{0};
};
using SharedRef = ::foundation::core::Ref<SharedNumber const, SharedBrand>;
using MaybeRef = ::foundation::core::Option<SharedRef>;
struct KeyedRef {
    int key = 0;
    MaybeRef part{::foundation::core::none};
};
template <class Element>
inline constexpr bool is_refused_for_a_borrow = is_shard_element_(^^Element) && can_keep_borrow_(^^Element);

static_assert(is_refused_for_a_borrow<SharedRef> && is_refused_for_a_borrow<MaybeRef>);
static_assert(is_refused_for_a_borrow<KeyedRef> && is_refused_for_a_borrow<::foundation::core::Atomic<MaybeRef>>);
static_assert(is_refused_for_a_borrow<::foundation::core::View<SharedNumber const>>);
static_assert(is_refused_for_a_borrow<::foundation::core::HeapArray<SharedRef>>);

// A const door writes a mutable cell, so a const element with one can keep a borrow.
struct HoldsACell {
    mutable ::foundation::core::Atomic<MaybeRef> kept{MaybeRef{::foundation::core::none}};
};
static_assert(can_keep_borrow_(^^HoldsACell const));

// No body writes a const element, so a region of const elements can hold Refs.
// A plain value, an owner of plain values and a text of static storage keep no
// borrow of a frame.
static_assert(!can_keep_borrow_(^^MaybeRef const) && !can_keep_borrow_(^^::foundation::core::View<int const> const));
static_assert(!can_keep_borrow_(^^float) && !can_keep_borrow_(^^::foundation::core::Option<int>));
static_assert(!can_keep_borrow_(^^::foundation::core::Atomic<int>)
              && !can_keep_borrow_(^^::foundation::core::Index<8>));
static_assert(!can_keep_borrow_(^^::foundation::core::HeapArray<int>));
static_assert(!can_keep_borrow_(^^::foundation::core::StaticText));

// ── The bodies that the shards of one member share ──────────────────

// A const call writes a mutable member that the body holds by value: in a base,
// in an array and at each depth.  A member that is a reference names another
// object, so it changes no byte of the body.
struct CountsInItself {
    mutable int calls = 0;
};
struct CountsInABase : CountsInItself {};
struct CountsAtADepth {
    ::foundation::core::FixedArray<CountsInItself, 2> parts{};
};
struct NamesACount {
    CountsInItself const& named;
};
static_assert(holds_mutable_part_(^^CountsInItself) && holds_mutable_part_(^^CountsInABase));
static_assert(holds_mutable_part_(^^CountsAtADepth) && !holds_mutable_part_(^^NamesACount));
static_assert(!holds_mutable_part_(^^PlainCallable) && !holds_mutable_part_(^^KeyedRef));

// The shards share a lambda whose copy is a copy of its bytes and whose call writes none
// of them: one with a table, a Ref, a View or a borrow of the caller.  A copy of an owner
// is no copy of bytes, and a named class is no lambda.
template <class Body>
consteval bool shares_its_copy(Body const& /*body*/) {
    return shares_its_copy_(^^Body);
}
struct CopiesByHand {
    int number = 0;
    CopiesByHand() = default;
    constexpr CopiesByHand(CopiesByHand const& other) noexcept : number{other.number + 1} {}
    CopiesByHand& operator=(CopiesByHand const&) = delete("the check asks for a copy constructor of its own");
    ~CopiesByHand() = default;
};
consteval bool does_each_plain_lambda_share() {
    int const number = 1;
    ::foundation::core::View<int const> const run{};
    ::foundation::core::FixedArray<float, 4> const table{};
    ::foundation::core::Option<int> const option{::foundation::core::none};
    return shares_its_copy([](auto, auto) noexcept {})
        && shares_its_copy([number](auto, auto) noexcept { return number; })
        && shares_its_copy([&number](auto, auto, auto const&) noexcept { return number; })
        && shares_its_copy([run, table, option](auto, auto, auto const&, auto const&) noexcept {
               return run.size() + table.size() + option.is_some();
           })
        && shares_its_copy([table](auto, auto, auto const&, auto const&, auto const&, auto const&, auto const&,
                                   auto&&) noexcept { return table.size(); });
}
static_assert(does_each_plain_lambda_share());
// The question of the call does not reach a parameter of a stated type, a pack and a
// ninth parameter, so each shard has a copy of these right bodies.  The text at
// mint_parallel_for_n tells it to the writer of a body.
consteval bool does_each_unasked_lambda_copy() {
    ::foundation::core::FixedArray<float, 4> const table{};
    return !shares_its_copy([table](auto, auto, ::foundation::core::View<float const> const&) noexcept {
        return table.size();
    }) && !shares_its_copy([table](auto, auto, auto const&...) noexcept { return table.size(); })
        && !shares_its_copy(
            [table](auto, auto, auto, auto, auto, auto, auto, auto, auto) noexcept { return table.size(); });
}
static_assert(does_each_unasked_lambda_copy());
consteval bool does_each_other_body_copy() {
    CopiesByHand const by_hand{};
    CountsInItself const counts{};
    return !shares_its_copy([calls = 0](auto, auto) mutable noexcept { return ++calls; })
        && !shares_its_copy([calls = 0](this auto const& /*self*/, auto, auto) noexcept { return calls; })
        && !shares_its_copy([by_hand](auto, auto) noexcept { return by_hand.number; })
        && !shares_its_copy([counts](auto, auto) noexcept { return ++counts.calls; })
        && !shares_its_copy(PlainCallable{});
}
static_assert(does_each_other_body_copy());
// A class with no name can have a second call, and a shared copy would run the const one in
// its place.
struct HoldsABodyWithNoName {
    struct {
        int number = 0;
        int operator()(auto, auto) const noexcept { return number; }
        int operator()(auto, auto) noexcept { return ++number; }
    } body{};
};
static_assert(!shares_its_copy_(^^decltype(HoldsABodyWithNoName::body)));

// ── The classes that lend no wait ───────────────────────────────────

// The gate passes a host and a tally for a body with no tag of Nondet, which the counts of
// the host and the read of the tally take.  A body of a spawn takes the context of its
// thread, so a context that owns Nondet gives it the tag.
template <class Shared>
consteval bool lends_a_wait(::foundation::transfer::NondetTag tag) {
    return ::foundation::transfer::first_writable_cell(^^Shared const&, tag) != std::meta::info{};
}
using ::foundation::transfer::NondetTag;
using SmallHost = ::fixy::concurrent::PoolHost<8, 1>;
static_assert(!lends_a_wait<SmallHost>(NondetTag::Absent) && lends_a_wait<SmallHost>(NondetTag::Held));
static_assert(!lends_a_wait<IndependentParts<SmallHost>>(NondetTag::Absent));
static_assert(!lends_a_wait<::foundation::ShardedTally>(NondetTag::Absent)
              && lends_a_wait<::foundation::ShardedTally>(NondetTag::Held));
template <::foundation::effects::Effect... Effects>
using SpawnCtx = eff::Ctx<eff::Bg, eff::Row<Effects...>>;
static_assert(independent_body_policy<SpawnCtx<eff::Effect::Bg, eff::Effect::Alloc>>.waits
              == ::foundation::closure::SiblingWaits::Refused);
static_assert(independent_body_policy<SpawnCtx<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Nondet>>.waits
              == ::foundation::closure::SiblingWaits::RefusedWithNondet);

// ── The parts that can wait on each other ───────────────────────────

// Each loop refuses a wait with independent parts and admits it with waiting parts.
// An element that gives the tag of Nondet gives it to the whole call.
using ::foundation::closure::SiblingWaits;
template <SiblingWaits Waits>
consteval bool has_each_loop_the_answer() {
    return parallel_for_body_policy<float, Waits>.waits == Waits
        && parallel_for_body_policy<float const, Waits>.waits == Waits && grain_loop_body_policy<Waits>.waits == Waits
        && cut_loop_body_policy<Waits>.waits == Waits;
}
static_assert(has_each_loop_the_answer<SiblingWaits::Refused>() && has_each_loop_the_answer<SiblingWaits::Open>());
struct GivesTheTag {
    float value = 0.0F;
    ::foundation::effects::cap::Nondet tag;
};
static_assert(loop_waits<BodyCoupling::Independent> == SiblingWaits::Refused);
static_assert(loop_waits<BodyCoupling::Independent, float, int const> == SiblingWaits::Refused);
static_assert(loop_waits<BodyCoupling::Independent, float, GivesTheTag const> == SiblingWaits::RefusedWithNondet);
static_assert(loop_waits<BodyCoupling::WaitOnEachOther, GivesTheTag> == SiblingWaits::Open);

// A loop of shards takes the parts with no count, and a loop of ranges takes the parts
// of a stated count.  A type states 1 to 16 ranges.
static_assert(ShardParts<WaitingParts> && !RangeParts<WaitingParts>);
static_assert(RangeParts<WaitingRanges<>> && RangeParts<WaitingRanges<4>> && !ShardParts<WaitingRanges<4>>);
static_assert(!WaitingRangeCount<0> && WaitingRangeCount<1> && WaitingRangeCount<16> && !WaitingRangeCount<17>);
static_assert(waiting_parts<4>().ranges().raw() == 4 && waiting_parts<4>().with_at_most(3).ranges().raw() == 3);
static_assert(waiting_parts<4>().with_at_most(9).ranges().raw() == 4);
static_assert(waiting_parts<4>().with_at_most(0).ranges().raw() == 1);

// The types refuse more ranges than grains only when they state both counts.
struct UnitsBrand final {};
template <std::size_t Extent>
using Units = ::foundation::core::ViewMut<float, UnitsBrand, Extent>;
static_assert(states_fewer_grains_<WaitingRanges<4>, Units<3>> && !states_fewer_grains_<WaitingRanges<4>, Units<4>>);
static_assert(states_fewer_grains_<WaitingRanges<4>, Units<9>, Units<3>>);
static_assert(!states_fewer_grains_<WaitingRanges<>, Units<3>>);
static_assert(!states_fewer_grains_<WaitingRanges<4>, Units<::foundation::core::dynamic_extent>>);
static_assert(!states_fewer_grains_<WaitingRanges<4>>);

}  // namespace fixy::spawn::detail::spawn_self_test
