// The compile-time checks of foundation/core/ArenaFrame.h.

#include <foundation/core/ArenaFrame.h>

#include <foundation/Brand.h>
#include <foundation/Transfer.h>
#include <foundation/core/Branded.h>
#include <foundation/core/BumpArena.h>
#include <foundation/core/Link.h>
#include <foundation/core/Ref.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

namespace detail::arena_frame_checks {

// The family of the checks, and a second family that states no relation to
// it.
struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};
struct[[= ::foundation::brand::arena_family_brand{}]] OtherFamily final {};

// An object with the two slots of the family.
struct WithSlots {
    std::uint32_t value = 0;
    FrameLink<WithSlots, Family> next{};
    FrameRunSlot<std::uint32_t const, Family> items{};
};

// A slot does not copy and does not move, so no copy carries a link into an
// object of a different arena.
static_assert(!std::is_copy_constructible_v<FrameLink<WithSlots, Family>>);
static_assert(!std::is_move_constructible_v<FrameLink<WithSlots, Family>>);
static_assert(!std::is_copy_assignable_v<FrameLink<WithSlots, Family>>);
static_assert(!std::is_copy_constructible_v<FrameRunSlot<std::uint32_t const, Family>>);
static_assert(!std::is_copy_assignable_v<FrameRunSlot<std::uint32_t const, Family>>);

// An arena of the family keeps an object with the slots of its family, and an
// arena of another family refuses it (ArenaKeeps of foundation/core/BumpArena.h).
static_assert(ArenaKeeps<WithSlots, Family>);
static_assert(!ArenaKeeps<WithSlots, OtherFamily>);

// The same object with a Link and an ArenaRun in place of the two slots.  Two
// arenas of the family share the tag, so an arena of the family refuses it.
struct WithFamilyForms {
    std::uint32_t value = 0;
    Link<WithFamilyForms, Family> next{};
    ArenaRun<std::uint32_t const, Family> items{};
};
static_assert(!ArenaKeeps<WithFamilyForms, Family>);

// The arenas of two objects of one owner class share a member tag, so the slots are
// the one link in such an arena too.
struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Member final {};
    BumpArena<Member> arena = mint_bump_arena<Member>(ArenaBlockSize{ByteCount{4096}});
};
static_assert(ArenaKeeps<FrameLink<std::uint32_t, Owner::Member>, Owner::Member>
              && !ArenaKeeps<FrameLink<std::uint32_t, Owner::Member>, Family>);

// Each door of a frame that builds an object refuses the object with the family
// forms, and it takes the object with the slots.
template <class Frame, class Object>
concept MakesInFrame = requires(Frame frame, Alloc alloc) { frame.template make<Object>(alloc); };
template <class Frame, class Element>
concept FillsInFrame = requires(Frame frame, Alloc alloc, Element const& fill) { frame.array(alloc, 2, fill); };
template <class Frame, class Element>
concept BuildsInFrame = requires(Frame frame, Alloc alloc) {
    frame.template build_array<Element>(alloc, ElementCount{2}, [](RunStart) noexcept { return Element{}; });
};
template <class Frame, class Element>
concept WritesInFrame = requires(Frame frame, Alloc alloc) {
    frame.template write_array<Element>(alloc, ElementCount{2}, [](ArenaWriteLease<Element>&) noexcept {});
};
consteval bool refuses_the_family_forms_at_each_door() {
    using Fresh = CRUCIBLE_SCOPE_BRAND;
    using Frame = ArenaFrame<Family, Fresh>&;
    bool const is_taken = MakesInFrame<Frame, WithSlots> && BuildsInFrame<Frame, WithSlots>
                       && FillsInFrame<Frame, std::uint32_t> && WritesInFrame<Frame, std::uint32_t>;
    bool const is_passed = MakesInFrame<Frame, WithFamilyForms> || BuildsInFrame<Frame, WithFamilyForms>
                        || FillsInFrame<Frame, WithFamilyForms> || WritesInFrame<Frame, WithFamilyForms>;
    return is_taken && !is_passed;
}
static_assert(refuses_the_family_forms_at_each_door());

// A slot takes the bytes of the family form that it holds, so an object keeps
// its size when a slot takes the place of a Link or an ArenaRun.
static_assert(sizeof(WithSlots) == sizeof(WithFamilyForms));
static_assert(sizeof(FrameLink<WithSlots, Family>) == sizeof(Link<WithSlots, Family>));
static_assert(sizeof(FrameRunSlot<std::uint32_t const, Family>) == sizeof(ArenaRun<std::uint32_t const, Family>));

// The match of a slot forwards to the match of its Link, and its constraint
// is that call, so a requires test of arms that the Link refuses gives false
// and does not stop the build.  An arm that can store a borrow of the Ref
// outside the match is such an arm (the store twin of the match of a Link):
// it holds a pointer that it can write, so the store check refuses it.  An
// arm that takes the Ref by value passes.
struct KeepsPointerOfSlot {
    int*& slot;
    template <class Given>
    [[nodiscard]] constexpr int operator()(Given const&) const noexcept {
        return 0;
    }
};
using TakesSlotCopy = decltype([](auto) noexcept { return 0; });
using SlotNoneArm = decltype([]() noexcept { return 0; });
template <class Target, class Arm>
concept MatchesSlot =
    requires(Target slot, Arm arm) { static_cast<Target>(slot).match(static_cast<Arm&&>(arm), SlotNoneArm{}); };
static_assert(MatchesSlot<FrameLink<WithSlots, Family>&, TakesSlotCopy>
              && MatchesSlot<FrameLink<WithSlots, Family> const&, TakesSlotCopy>);
static_assert(!MatchesSlot<FrameLink<WithSlots, Family>&, KeepsPointerOfSlot>
              && !MatchesSlot<FrameLink<WithSlots, Family> const&, KeepsPointerOfSlot>);

// A set of runs with two slots of counts: two counts of 16 bits and two
// addresses, with bytes of pad at its end.
using CountedRuns = ArenaRunSet<std::uint16_t, Family, RunOf<std::uint32_t const, 0>, RunOf<std::uint64_t const, 1>>;
using CountedSlot =
    FrameRunSetSlot<std::uint16_t, Family, RunOf<std::uint32_t const, 0>, RunOf<std::uint64_t const, 1>>;

// An object that holds the set and then two small members, as TraceEntry of
// crucible/MerkleDag.h holds its arrays and then its flags.  The members take
// the bytes of pad at the end of the set, also when a slot holds the set.
struct WithCountedRuns {
    [[no_unique_address]] CountedRuns runs{};
    std::uint8_t first = 0;
    std::uint8_t second = 0;
};
struct WithCountedSlot {
    [[no_unique_address]] CountedSlot runs{};
    std::uint8_t first = 0;
    std::uint8_t second = 0;
};
static_assert(sizeof(CountedSlot) == sizeof(CountedRuns));
static_assert(sizeof(WithCountedRuns) == sizeof(CountedRuns));
static_assert(sizeof(WithCountedSlot) == sizeof(WithCountedRuns));

// The first of three runs that no store filled, or three when the stores filled each run,
// in each order and also two times.  Only a store of a frame makes the object of a store,
// and the object is empty.
using FirstOfThree = std::make_index_sequence<3>;
static_assert(detail::first_run_with_no_store_<StoredRuns<0, 1>, StoredRuns<2>>(FirstOfThree{}) == 3);
static_assert(detail::first_run_with_no_store_<StoredRuns<2, 1>, StoredRuns<1, 0>>(FirstOfThree{}) == 3);
static_assert(detail::first_run_with_no_store_<StoredRuns<0>, StoredRuns<2>>(FirstOfThree{}) == 1);
static_assert(detail::first_run_with_no_store_<>(FirstOfThree{}) == 0);
static_assert(std::is_empty_v<StoredRuns<0, 1>> && !std::is_default_constructible_v<StoredRuns<0, 1>>);

// The slot of a set names its family, so an arena of the family keeps it, an arena of
// another family refuses it, and an arena of the family refuses the set itself.
static_assert(type_parts_v<CountedSlot>.owner_brand == ^^Family);
static_assert(ArenaKeeps<WithCountedSlot, Family> && !ArenaKeeps<WithCountedSlot, OtherFamily>);
static_assert(!ArenaKeeps<WithCountedRuns, Family>);

// The arena of a scope keeps each slot of its scope, and an arena of the family keeps
// none of them.
consteval bool keeps_the_slots_of_a_scope() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Link = FrameLink<std::uint32_t, Scope>;
    using Set = FrameRunSetSlot<std::uint16_t, Scope, RunOf<std::uint32_t const, 0>>;
    return ArenaKeeps<Link, Scope> && ArenaKeeps<Set, Scope> && !ArenaKeeps<Link, Family> && !ArenaKeeps<Set, Family>;
}
static_assert(keeps_the_slots_of_a_scope());

// Each slot states filled_by_frame{} of foundation/core/TypeParts.h: only the
// store of a frame fills it, and it has no copy and no move.  So the store
// check of a body reads no borrow of a slot as a borrow slot, and a capture by
// reference of an object with the slots passes.  The check still reads the
// target of each slot, because a slot that is not const gives a writable Ref
// of its target: a View in the object behind a link refuses the body.
static_assert(!std::is_copy_constructible_v<CountedSlot> && !std::is_move_constructible_v<CountedSlot>);
static_assert(!std::is_copy_assignable_v<CountedSlot> && !std::is_move_assignable_v<CountedSlot>);
static_assert(type_parts_v<FrameLink<WithSlots, Family>>.is_frame_slot
              && type_parts_v<FrameRunSlot<std::uint32_t const, Family>>.is_frame_slot
              && type_parts_v<CountedSlot>.is_frame_slot && !type_parts_v<CountedRuns>.is_frame_slot);
struct HoldsView {
    View<int> view{};
};
struct LinksToView {
    FrameLink<HoldsView, Family> next{};
};
consteval bool reads_slots_as_no_store_slots() {
    WithSlots slots{};
    WithCountedSlot counted{};
    LinksToView link{};
    auto into_slots = [&slots](auto run) noexcept { static_cast<void>(run); };
    auto into_counted = [&counted](auto run) noexcept { static_cast<void>(run); };
    auto into_link = [&link](auto run) noexcept { static_cast<void>(run); };
    return StoresNoBorrowOutside<decltype(into_slots)> && StoresNoBorrowOutside<decltype(into_counted)>
        && !StoresNoBorrowOutside<decltype(into_link)>;
}
static_assert(reads_slots_as_no_store_slots());

// A slot moves between threads and is shared as the family form that it holds
// is (foundation/Transfer.h).
static_assert(::foundation::transfer::Sendable<WithSlots> == ::foundation::transfer::Sendable<WithFamilyForms>);
static_assert(::foundation::transfer::Shareable<WithSlots> == ::foundation::transfer::Shareable<WithFamilyForms>);

// Only a frame makes a FrameRef: a family Ref gives none.  A class holds a
// FrameRef, a FrameRun or a FrameElement as a member only when its template
// arguments give the brand, as FramePartition does, because the rule
// brand-escape refuses each other member that names a scope brand.  The check
// reads the type in the body of a function, where the scope brand of a frame
// lives.
consteval bool is_frame_ref_only_of_a_frame() {
    using Fresh = CRUCIBLE_SCOPE_BRAND;
    return !std::is_constructible_v<FrameRef<std::uint32_t, Family, Fresh>, Ref<std::uint32_t, Family>>
        && !std::is_constructible_v<FrameRun<std::uint32_t, Family, Fresh>, ArenaRun<std::uint32_t, Family>>;
}
static_assert(is_frame_ref_only_of_a_frame());

// A FrameRun copies as its ArenaRun does: a run of elements that are not
// const only from a run that is not const, and a run of const elements also
// from a const run.  A const run of const elements gives its family run.
consteval bool copies_as_its_family_run() {
    using Fresh = CRUCIBLE_SCOPE_BRAND;
    using Writable = FrameRun<std::uint32_t, Family, Fresh>;
    using Read = FrameRun<std::uint32_t const, Family, Fresh>;
    return std::is_constructible_v<Writable, Writable&> && !std::is_constructible_v<Writable, Writable const&>
        && !std::is_assignable_v<Writable&, Writable const&> && std::is_copy_constructible_v<Read>
        && std::is_copy_assignable_v<Read>
        && std::is_same_v<decltype(std::declval<Read const&>().weaken()), ArenaRun<std::uint32_t const, Family>>
        && sizeof(Read) == sizeof(View<std::uint32_t const>);
}
static_assert(copies_as_its_family_run());

// Only parallel() of a FrameRun makes a BrandedFrameRun: a BrandedView of the
// scope gives none, so each element of a BrandedFrameRun is an element of a
// run of its frame.  It takes the place of the View of its run, and the index
// of its scope gives the holder of an element of the frame.
consteval bool is_branded_run_only_of_a_run() {
    using Fresh = CRUCIBLE_SCOPE_BRAND;
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Branded = BrandedFrameRun<std::uint32_t, Family, Fresh, Scope>;
    return !std::is_constructible_v<Branded, BrandedView<std::uint32_t, Scope>>
        && !std::is_default_constructible_v<Branded> && sizeof(Branded) == sizeof(View<std::uint32_t>)
        && std::is_same_v<decltype(std::declval<Branded const&>().element(std::declval<BrandedIndex<Scope>>())),
                          FrameElement<std::uint32_t, Family, Fresh>>;
}
static_assert(is_branded_run_only_of_a_run());

// Only mint_partition_plan makes a PartitionPlan, and only
// mint_frame_partition makes a FramePartition: a View of words, totals and
// runs give none.  A plan holds the View of its words and the total of each
// shape, and a partition the View of the words and its runs.  The parts of an
// index are a Record with the parts of each run, each a Record of the runs of
// its shape.
consteval bool is_partition_only_of_its_mints() {
    using Fresh = CRUCIBLE_SCOPE_BRAND;
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Run = FrameRun<std::uint32_t, Family, Fresh>;
    using Marks = FrameRun<std::uint64_t, Family, Fresh>;
    using Plan = PartitionPlan<Scope, 2, PartShape<0, 1>, PartShape<0>>;
    using Partition = FramePartition<Family, Fresh, Plan, RunShapes<0, 1>, std::uint32_t, std::uint64_t>;
    using Index = BrandedIndex<Scope>;
    return !std::is_constructible_v<Plan, View<std::size_t const>, FixedArray<std::size_t, 2>>
        && !std::is_default_constructible_v<Plan> && Plan::row_words == 4
        && sizeof(Plan) == sizeof(View<std::size_t const>) + 2 * sizeof(std::size_t)
        && !std::is_constructible_v<Partition, View<std::size_t const>, Record<Run, Marks>>
        && !std::is_default_constructible_v<Partition>
        && sizeof(Partition) == sizeof(View<std::size_t const>) + sizeof(Run) + sizeof(Marks)
        && std::is_same_v<decltype(std::declval<Partition&>().parts(std::declval<Index>())),
                          Record<Record<Run, Run>, Record<Marks>>>;
}
static_assert(is_partition_only_of_its_mints());

// A plan takes shapes whose positions are below the count of the counts of an
// index, and a partition takes one shape of the plan for each run.
consteval bool takes_only_shapes_of_its_counts() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Index = BrandedIndex<Scope>;
    using Scratch = BumpArena<OtherFamily>;
    using PairCounts =
        decltype([](Index) noexcept { return Record<ElementCount, ElementCount>{ElementCount{1}, ElementCount{2}}; });
    using Plan = PartitionPlan<Scope, 2, PartShape<0, 1>, PartShape<0>>;
    return CanMintPartitionPlan<PairCounts, Scope, Alloc, Scratch, PartShape<1, 0>, PartShape<1>>
        && !CanMintPartitionPlan<PairCounts, Scope, Alloc, Scratch, PartShape<0, 2>>
        && !CanMintPartitionPlan<PairCounts, Scope, Alloc, Scratch>
        && !CanMintPartitionPlan<PairCounts, Scope, Alloc, Scratch, RunShapes<0>>
        && CanMintFramePartition<Plan, RunShapes<0, 1, 0>, 3> && !CanMintFramePartition<Plan, RunShapes<0, 2>, 2>
        && !CanMintFramePartition<Plan, RunShapes<0, 1>, 3> && !CanMintFramePartition<Plan, PartShape<0>, 1>
        && !CanMintFramePartition<Record<std::size_t>, RunShapes<0>, 1>;
}
static_assert(takes_only_shapes_of_its_counts());

// The counter of a plan gives one ElementCount, or a Record of more than one,
// for an index of its scope, with no throw.  A raw count, a Record of one
// count, a Record that holds a raw count, a counter of the index of another
// scope and a counter that can throw give no mint.
consteval bool takes_only_counts_of_its_scope() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using Other = CRUCIBLE_SCOPE_BRAND;
    using Index = BrandedIndex<Scope>;
    using Scratch = BumpArena<OtherFamily>;
    using Counts = decltype([](Index) noexcept { return ElementCount{1}; });
    using PairCounts =
        decltype([](Index) noexcept { return Record<ElementCount, ElementCount>{ElementCount{1}, ElementCount{2}}; });
    using RawCounts = decltype([](Index) noexcept { return std::size_t{1}; });
    using OneCount = decltype([](Index) noexcept { return Record<ElementCount>{ElementCount{1}}; });
    using MixedCounts =
        decltype([](Index) noexcept { return Record<ElementCount, std::size_t>{ElementCount{1}, std::size_t{2}}; });
    using OtherScope = decltype([](BrandedIndex<Other>) noexcept { return ElementCount{1}; });
    using Throwing = decltype([](Index) { return ElementCount{1}; });
    using Shape = PartShape<0>;
    return CanMintPartitionPlan<Counts, Scope, Alloc, Scratch, Shape>
        && CanMintPartitionPlan<PairCounts, Scope, Alloc, Scratch, Shape>
        && !CanMintPartitionPlan<RawCounts, Scope, Alloc, Scratch, Shape>
        && !CanMintPartitionPlan<OneCount, Scope, Alloc, Scratch, Shape>
        && !CanMintPartitionPlan<MixedCounts, Scope, Alloc, Scratch, Shape>
        && !CanMintPartitionPlan<OtherScope, Scope, Alloc, Scratch, Shape>
        && !CanMintPartitionPlan<Throwing, Scope, Alloc, Scratch, Shape>;
}
static_assert(takes_only_counts_of_its_scope());

// A parcel owns its family tag and each element type (rule 6 of
// foundation/Transfer.h), so it holds a property when each element type holds
// it.  An element type at the second position that is not Sendable refuses
// the parcel, as one at the first position does.
using ScalarParcel = ArenaParcel<Family, std::uint32_t, std::uint64_t>;
static_assert(::foundation::transfer::Sendable<ScalarParcel> && ::foundation::transfer::SendableOwned<ScalarParcel>);
static_assert(::foundation::transfer::SendableBeside<ScalarParcel> && ::foundation::transfer::Shareable<ScalarParcel>);
static_assert(!::foundation::transfer::Sendable<ArenaParcel<Family, std::uint32_t, int*>>);
static_assert(!::foundation::transfer::Sendable<ArenaParcel<Family, int*, std::uint32_t>>);
static_assert(!::foundation::transfer::Shareable<ArenaParcel<Family, std::uint32_t, int*>>);

}  // namespace detail::arena_frame_checks

}  // namespace foundation::core
