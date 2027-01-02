// The compile-time checks of foundation/alloc/EpochArena.h.

#include <foundation/alloc/EpochArena.h>

#include <foundation/core/DataAddress.h>
#include <foundation/core/Verbs.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace foundation::alloc::epoch_arena_checks {

using Bytes = core::Quantity<core::unit::Byte, std::size_t>;

struct Plain {
    std::uint64_t key = 0;
    std::uint32_t count = 0;
    std::uint32_t flags = 0;
};

// A linear class.  A make that holds one by value binds to the deleted twin
// of build_array, and an epoch makes no object that holds one.
struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] LinearEnd {
    std::uint64_t handle = 0;
    constexpr explicit LinearEnd(std::uint64_t value) noexcept : handle{value} {}
    constexpr LinearEnd(LinearEnd&&) noexcept = default;
    constexpr LinearEnd& operator=(LinearEnd&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    LinearEnd(LinearEnd const&) = delete("a linear end of the check does not copy");
    LinearEnd& operator=(LinearEnd const&) = delete("a linear end of the check does not copy");
};
struct HoldsLinearEnd {
    LinearEnd end{1};
    int count = 0;
};

// The tags of the checks: a member tag with a budget nested in its owner, and
// a family tag.
struct Owner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Member final {
        static consteval core::ByteCount epoch_budget() noexcept { return core::ByteCount{std::size_t{1} << 20}; }
    };
    EpochArena<Member> arena = mint_epoch_arena<Member>(Bytes{4096});
};
struct[[= ::foundation::brand::arena_family_brand{}]] Family final {};
using Member = Owner::Member;
using MemberEpoch = Epoch<EpochOf<Member>>;

static_assert(EpochBrand<EpochOf<Member>> && !EpochBrand<Member> && !EpochBrand<Family>);

// A budget tag is a member tag that states epoch_budget(), with no throw, as a
// ByteCount.  A member tag with no budget, a budget of another type and a
// budget that can throw are no budget tags, and an epoch brand needs only a
// member tag.
struct[[= ::foundation::brand::arena_member_brand{}]] NoBudget final {};
struct[[= ::foundation::brand::arena_member_brand{}]] WordBudget final {
    static consteval std::size_t epoch_budget() noexcept { return 4096; }
};
struct[[= ::foundation::brand::arena_member_brand{}]] ThrowingBudget final {
    static consteval core::ByteCount epoch_budget() { return core::ByteCount{4096}; }
};
struct[[= ::foundation::brand::arena_family_brand{}]] FamilyBudget final {
    static consteval core::ByteCount epoch_budget() noexcept { return core::ByteCount{4096}; }
};
static_assert(EpochBudgetTag<Member>);
static_assert(!EpochBudgetTag<NoBudget> && !EpochBudgetTag<WordBudget> && !EpochBudgetTag<ThrowingBudget>);
static_assert(!EpochBudgetTag<FamilyBudget> && EpochBrand<EpochOf<NoBudget>>);
static_assert(detail::budget_bytes_of_<Member>() == Member::epoch_budget().raw());

// A run of an epoch takes the bytes of its elements and the alignment of its
// element, for the bump of its first element.
static_assert(epoch_run_bytes<std::uint64_t>(3) == 3 * sizeof(std::uint64_t) + alignof(std::uint64_t));
static_assert(epoch_run_bytes<std::uint8_t>(0) == alignof(std::uint8_t));

// An epoch arena is its core and nothing more, and an epoch is one pointer to
// that core.  The bump reads the first three fields of the core, which share
// one cache line.
static_assert(sizeof(EpochArena<Member>) == sizeof(detail::EpochCore));
static_assert(sizeof(MemberEpoch) == sizeof(void*));

// An epoch arena has no public constructor and does not move, and an epoch
// does not move.
static_assert(!std::is_constructible_v<EpochArena<Member>, Bytes>);
static_assert(!std::is_move_constructible_v<EpochArena<Member>>);
static_assert(!std::is_move_constructible_v<MemberEpoch>);

// The doors of an epoch give a run of the epoch brand, and refuse a temporary
// epoch.  An epoch has no make: an object of an epoch comes from a slot of its
// plan.  An epoch arena has no door of its own: only its epoch gives bytes.
template <class Arena>
concept MakesInt = requires { std::declval<Arena>().template make<int>(std::declval<core::Alloc>(), 5); };
template <class Arena>
concept FillsInts = requires { std::declval<Arena>().array(std::declval<core::Alloc>(), std::size_t{4}, 0); };
static_assert(!MakesInt<EpochArena<Member>&> && !FillsInts<EpochArena<Member>&>);
static_assert(!MakesInt<MemberEpoch&> && !MakesInt<MemberEpoch&&>);
static_assert(FillsInts<MemberEpoch&> && !FillsInts<MemberEpoch&&>);
static_assert(
    std::is_same_v<decltype(std::declval<MemberEpoch&>().array(std::declval<core::Alloc>(), std::size_t{4}, 0)),
                   EpochSpend<int, EpochOf<Member>>>);

// A spend gives the run or EpochFull, a plain class of two counts that a
// Result takes as its error.
static_assert(
    std::is_same_v<EpochSpend<int, EpochOf<Member>>, core::Result<core::ArenaRun<int, EpochOf<Member>>, EpochFull>>);
static_assert(core::ErrorValue<EpochFull> && std::is_trivially_copyable_v<EpochFull>);
static_assert(sizeof(EpochFull) == 2 * sizeof(std::size_t));

// A slot of a plan builds its one object as a Ref of the epoch brand, from an
// rvalue only.  It moves, it does not copy or assign, and it is one pointer.
// Only with_epoch builds it.
using IntSlot = EpochSlot<int, EpochOf<Member>>;
template <class Slot>
concept SlotMakesInt = requires { std::declval<Slot>().make(std::declval<core::Alloc>(), 5); };
static_assert(SlotMakesInt<IntSlot&&> && !SlotMakesInt<IntSlot&> && !SlotMakesInt<IntSlot const&&>);
static_assert(std::is_same_v<decltype(std::declval<IntSlot&&>().make(std::declval<core::Alloc>(), 5)),
                             core::Ref<int, EpochOf<Member>>>);
static_assert(!std::is_copy_constructible_v<IntSlot> && std::is_nothrow_move_constructible_v<IntSlot>);
static_assert(!std::is_move_assignable_v<IntSlot> && !std::is_constructible_v<IntSlot, std::uint8_t*>);
static_assert(sizeof(IntSlot) == sizeof(void*));

// The make of a slot takes no type that holds a linear value, and build_array
// takes no make that holds one, because the arena ends no object.
template <class T>
concept SlotMakesHeld =
    requires { std::declval<EpochSlot<T, EpochOf<Member>>&&>().make(std::declval<core::Alloc>(), std::declval<T>()); };
template <class Arena, class Make, class Count = core::ElementCount>
concept BuildsPlains = requires {
    std::declval<Arena>().template build_array<Plain>(std::declval<core::Alloc>(), std::declval<Count>(),
                                                      std::declval<Make>());
};
using MakesPlain = decltype([](core::RunStart) noexcept { return Plain{}; });
using HoldsEnd = decltype([held = LinearEnd{1}](core::RunStart) noexcept {
    return Plain{.key = held.handle, .count = 0, .flags = 0};
});
static_assert(SlotMakesHeld<Plain>);
static_assert(!SlotMakesHeld<LinearEnd> && !SlotMakesHeld<HoldsLinearEnd>);
static_assert(BuildsPlains<MemberEpoch&, MakesPlain> && !BuildsPlains<MemberEpoch&&, MakesPlain>);
static_assert(!BuildsPlains<MemberEpoch&, MakesPlain, std::size_t> && !BuildsPlains<MemberEpoch&, HoldsEnd>);
static_assert(!BuildsPlains<EpochArena<Member>&, MakesPlain>);
static_assert(std::is_same_v<decltype(std::declval<MemberEpoch&>().build_array<Plain>(
                                 std::declval<core::Alloc>(), core::ElementCount{2}, std::declval<MakesPlain>())),
                             EpochSpend<Plain, EpochOf<Member>>>);

// An object of an epoch keeps only borrows of that epoch and of static storage.  An
// arena of a family keeps no borrow of an epoch.
using EpochRef = core::Ref<int, EpochOf<Member>>;
struct OtherOwner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Tag final {
        static consteval core::ByteCount epoch_budget() noexcept { return core::ByteCount{4096}; }
    };
    EpochArena<Tag> arena = mint_epoch_arena<Tag>(Bytes{4096});
};
static_assert(core::ArenaKeeps<EpochRef, EpochOf<Member>> && !core::ArenaKeeps<EpochRef, Family>);
static_assert(!core::ArenaKeeps<EpochRef, Member> && !core::ArenaKeeps<EpochRef, EpochOf<OtherOwner::Tag>>);
static_assert(!core::ArenaKeeps<core::Ref<int, Family>, EpochOf<Member>>);
static_assert(!core::ArenaKeeps<core::ArenaRun<int, Member>, EpochOf<Member>>);
static_assert(core::ArenaKeeps<core::Ref<int, core::StaticStorageBrand>, EpochOf<Member>>);

// An epoch has no list of the slots that own a share, so it builds no object with one.
struct KeepsAShare final {
    explicit KeepsAShare(core::ArenaBuildKey<Family, KeepsAShare> /*key*/) noexcept
        : slot{core::kept_slot_key<KeepsAShare, Family>{}, *this} {}
    core::KeptSlot<int const, Member> slot;
};
static_assert(core::ArenaMakes<KeepsAShare, Family, core::Alloc>);
static_assert(!core::ArenaMakes<KeepsAShare, EpochOf<Member>, core::Alloc>);
static_assert(core::SlotHolder<KeepsAShare, Family> && !core::SlotHolder<KeepsAShare, EpochOf<Member>>);

// An epoch keeps no borrow of the arena of a scope, and the arena of a scope keeps no
// borrow of an epoch, also when its body names one.
[[nodiscard]] consteval bool keeps_no_scope_brand_in_an_epoch() {
    using Scope = CRUCIBLE_SCOPE_BRAND;
    using NamesAnEpoch = ::foundation::brand::CallLife<Scope, EpochRef>;
    return !core::ArenaKeeps<core::Ref<int, Scope>, EpochOf<Member>>
        && !core::ArenaKeeps<core::Ref<int, NamesAnEpoch>, EpochOf<Member>>
        && !core::ArenaKeeps<EpochRef, NamesAnEpoch>;
}
static_assert(keeps_no_scope_brand_in_an_epoch());

// An epoch brand is no arena tag.
static_assert(!core::detail::is_arena_tag_(^^EpochOf<Member>));
static_assert(core::detail::arena_brand_kind_(^^EpochOf<Member>) == core::detail::ArenaBrandKind::epoch);

// Each door of an epoch takes a type that it can keep, and no other one.  A
// BumpArena keeps no borrow of an epoch.
template <class Arena, class T>
concept FillsHeld = requires { std::declval<Arena>().array(std::declval<core::Alloc>(), 2, std::declval<T const&>()); };
template <class Arena, class T, class Make>
concept BuildsHeld = requires {
    std::declval<Arena>().template build_array<T>(std::declval<core::Alloc>(), core::ElementCount{2},
                                                  std::declval<Make>());
};
struct HoldsView {
    core::View<int const> view{};
};
struct MakesView {
    [[nodiscard]] core::View<int const> operator()(core::RunStart) const noexcept { return {}; }
};
struct MakesFamilyRun {
    [[nodiscard]] core::ArenaRun<int, Family> operator()(core::RunStart) const noexcept { return {}; }
};
using EpochRun = core::ArenaRun<int, EpochOf<Member>>;
struct MakesEpochRun {
    [[nodiscard]] EpochRun operator()(core::RunStart) const noexcept { return {}; }
};
template <class T>
concept BumpMakesHeld = requires {
    std::declval<core::BumpArena<Family>&>().template make<T>(std::declval<core::Alloc>(), std::declval<T>());
};
static_assert(SlotMakesHeld<EpochRef> && !SlotMakesHeld<core::Ref<int, Family>>);
static_assert(!SlotMakesHeld<HoldsView> && !BumpMakesHeld<EpochRef>);
static_assert(FillsHeld<MemberEpoch&, EpochRef> && !FillsHeld<MemberEpoch&, core::Ref<int, Family>>);
static_assert(!FillsHeld<MemberEpoch&, HoldsView>);
static_assert(BuildsHeld<MemberEpoch&, EpochRun, MakesEpochRun>);
static_assert(!BuildsHeld<MemberEpoch&, core::ArenaRun<int, Family>, MakesFamilyRun>);
static_assert(!BuildsHeld<MemberEpoch&, core::View<int const>, MakesView>);

// erase_brand refuses an epoch brand, so a Ref of an epoch keeps its brand.
static_assert(!core::ErasableBrand<EpochOf<Member>>);

// The gate of an epoch: a body with no capture, a capture by value and a
// capture by a const reference of the owner pass.  A capture by a reference
// that is not const of the owner reaches the arena, and a capture by such a
// reference of an Option of a Ref of the epoch can keep a value of it.
using KeptRef = core::Option<core::Ref<int, EpochOf<Member>>>;
inline constexpr auto silent_body = [](MemberEpoch& /*epoch*/) noexcept { return 3; };
static_assert(EpochBody<decltype(silent_body) const&, Member>);
using ConstOwnerBody = decltype([](Owner const& owner) noexcept {
    return [&owner](MemberEpoch&) noexcept { return owner.arena.retained_bytes(); };
}(std::declval<Owner const&>()));
static_assert(EpochCaptures<ConstOwnerBody, Member>);
using OwnerBody = decltype([](Owner& owner) noexcept {
    return [&owner](MemberEpoch&) noexcept { return owner.arena.retained_bytes(); };
}(std::declval<Owner&>()));
static_assert(!EpochCaptures<OwnerBody, Member>);
using KeepingBody = decltype([](KeptRef& kept, core::Alloc alloc) noexcept {
    return [&kept, alloc](MemberEpoch&, IntSlot slot) noexcept { kept = core::some(std::move(slot).make(alloc, 1)); };
}(std::declval<KeptRef&>(), std::declval<core::Alloc>()));
static_assert(!EpochCaptures<KeepingBody, Member>);

// An Address holds no borrow and names no brand, so a capture by a reference
// that is not const of an Option of an Address passes.  A body writes the
// address of a value of the epoch there, and the caller compares it after the
// epoch with no read of the bytes.
using AddressBody = decltype([](core::Option<core::Address>& seen) noexcept {
    return [&seen](MemberEpoch&) noexcept { seen = core::none; };
}(std::declval<core::Option<core::Address>&>()));
static_assert(EpochCaptures<AddressBody, Member>);

// C++ const is shallow: a const Ref of the owner and a const reference to a
// Ref of an Option still reach a place that is not const.
using ConstRefOwnerBody = decltype([](core::Ref<Owner, Family> const owner) noexcept {
    return [owner](MemberEpoch&) noexcept { return owner->arena.retained_bytes(); };
}(std::declval<core::Ref<Owner, Family>>()));
static_assert(!EpochCaptures<ConstRefOwnerBody, Member>);
using ConstRefKeepingBody = decltype([](core::Ref<KeptRef, Family> const& kept, core::Alloc alloc) noexcept {
    return [&kept, alloc](MemberEpoch&, IntSlot slot) noexcept { *kept = core::some(std::move(slot).make(alloc, 1)); };
}(std::declval<core::Ref<KeptRef, Family> const&>(), std::declval<core::Alloc>()));
static_assert(!EpochCaptures<ConstRefKeepingBody, Member>);
// A const reference to a place that can hold the epoch brand is no writer of
// it.  A mutable member of that place is one.  A body that holds such a place
// by value is refused too, because the body itself outlives the epoch.
using ConstKeptBody = decltype([](KeptRef const& kept) noexcept {
    return [&kept](MemberEpoch&) noexcept { return kept.is_some(); };
}(std::declval<KeptRef const&>()));
static_assert(EpochCaptures<ConstKeptBody, Member>);
struct MutableKept {
    using brand_type = EpochOf<Member>;
    mutable KeptRef kept{};
};
using MutableKeptBody = decltype([](MutableKept const& holder) noexcept {
    return [&holder](MemberEpoch&) noexcept { return holder.kept.is_some(); };
}(std::declval<MutableKept const&>()));
static_assert(!EpochCaptures<MutableKeptBody, Member>);
using ValueKeptBody = decltype([](KeptRef kept) noexcept {
    return [kept](MemberEpoch&) noexcept { return kept.is_some(); };
}(std::declval<KeptRef>()));
static_assert(!EpochCaptures<ValueKeptBody, Member>);

// The result of an epoch holds no borrow and names no epoch brand, so it is
// no Ref, no run and no slot of the epoch.
using RefResult = decltype(std::declval<IntSlot&&>().make(std::declval<core::Alloc>(), 1));
static_assert(!EpochResult<RefResult, Member> && !EpochResult<core::ArenaRun<int, EpochOf<Member>>, Member>);
static_assert(!EpochResult<IntSlot, Member> && !EpochResult<EpochSpend<int, EpochOf<Member>>, Member>);
static_assert(EpochResult<EpochFull, Member>);
static_assert(EpochResult<int, Member> && EpochResult<void, Member>);
// A class can take the type of a member from the body that the life of a call names, so
// the gate reads the arguments of the life too.
template <class Named>
struct NamesOne final {};
static_assert(!EpochResult<NamesOne<::foundation::brand::CallLife<int, EpochOf<Member>>>, Member>);
static_assert(EpochResult<NamesOne<::foundation::brand::CallLife<int, Member>>, Member>);

// A plan fixes the place of each slot at compile time: each slot at the
// alignment of its type, after the slot before it, in the order of the plan.
// The bytes of a plan for a budget are epoch_run_bytes of one element of each
// type, which hold the block of the slots and the padding before its start.
// The bytes of a plan are at most the budget of the tag, and a type can stand
// in a plan more than one time.
using ThreePlan = EpochPlan<std::uint8_t, std::uint64_t, std::uint32_t>;
using ThreeLayout = detail::EpochPlanLayout<ThreePlan>;
static_assert(ThreeLayout::offset_(0) == 0 && ThreeLayout::offset_(1) == 8 && ThreeLayout::offset_(2) == 16);
static_assert(ThreeLayout::bytes == 20 && ThreeLayout::alignment == alignof(std::uint64_t));
static_assert(epoch_plan_bytes<ThreePlan>() == (1 + 1) + (8 + 8) + (4 + 4));
static_assert(detail::planned_bytes_of_<Member, ThreePlan>() == ThreeLayout::bytes);
static_assert(epoch_plan_bytes<EpochPlan<>>() == 0 && detail::EpochPlanLayout<EpochPlan<>>::bytes == 0);
static_assert(detail::EpochPlanLayout<EpochPlan<Plain, Plain>>::offset_(1) == sizeof(Plain));
static_assert(EpochPlanList<ThreePlan> && EpochPlanList<EpochPlan<>> && !EpochPlanList<int>);

// The plan budget of a tag is the epoch_plan_budget() that it states, or else
// its budget.  A plan of a tag that states one reads no budget, and an empty
// plan reads neither.
struct PlanOwner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Tag final {
        static consteval core::ByteCount epoch_budget() noexcept { return core::ByteCount{std::size_t{1} << 20}; }
        static consteval core::ByteCount epoch_plan_budget() noexcept { return core::ByteCount{64}; }
    };
    EpochArena<Tag> arena = mint_epoch_arena<Tag>(Bytes{4096});
};
static_assert(StatesEpochPlanBudget<PlanOwner::Tag> && !StatesEpochPlanBudget<Member>);
static_assert(detail::plan_budget_bytes_of_<PlanOwner::Tag>() == 64);
static_assert(detail::plan_budget_bytes_of_<Member>() == Member::epoch_budget().raw());
static_assert(detail::planned_bytes_of_<PlanOwner::Tag, ThreePlan>() == ThreeLayout::bytes);
struct[[= ::foundation::brand::arena_member_brand{}]] LateBudget final {
    // The body stands in no unit, as the body of a budget can stand in one
    // source file only.
    static consteval core::ByteCount epoch_budget() noexcept;
};
static_assert(detail::planned_bytes_of_<LateBudget, EpochPlan<>>() == 0);
static_assert(!EpochPlanList<EpochOf<Member>> && !std::is_default_constructible_v<ThreePlan>);

// A plan holds an object of an arena that is not const, whose end runs no code and
// that holds no secret.
struct EndsWithCode {
    int value = 0;
    ~EndsWithCode() noexcept { value = 0; }
};
struct[[= core::secret_payload{}]] KeyWord final {
    std::uint64_t word = 0;
    constexpr KeyWord() noexcept {}
    KeyWord(KeyWord const&) = delete("a secret has one holder");
    KeyWord& operator=(KeyWord const&) = delete("a secret has one holder");
    constexpr KeyWord(KeyWord&& other) noexcept : word{other.word} { other.word = 0; }
};
static_assert(std::is_trivially_destructible_v<KeyWord> && !EpochPlanned<KeyWord>);
static_assert(EpochPlanned<Plain> && EpochPlanned<EpochRef>);
static_assert(!EpochPlanned<Plain const> && !EpochPlanned<int&> && !EpochPlanned<EndsWithCode>);

// The body of an epoch of a plan takes the epoch and one slot of each type of
// the plan as an rvalue, and a body of a different plan is no body of it.
inline constexpr auto planned_body = [](MemberEpoch&, IntSlot, EpochSlot<Plain, EpochOf<Member>>) noexcept {
    return 3;
};
static_assert(EpochBody<decltype(planned_body) const&, Member, EpochPlan<int, Plain>>);
static_assert(!EpochCall<decltype(planned_body) const&, Member>);
static_assert(!EpochCall<decltype(silent_body) const&, Member, EpochPlan<int>>);
static_assert(std::is_same_v<EpochBodyResult<decltype(planned_body) const&, Member, EpochPlan<int, Plain>>, int>);

// The store gate of an epoch: a capture by a reference that is not const of a
// View can keep a View of a run of the epoch, so the gate refuses it, and the
// body is no EpochBody.  A borrow whose owner is an arena tag holds no borrow
// of the epoch, so a capture of a place that holds a family Ref or a family
// run passes, as ArenaKeeps reads it.  A capture by value passes.
using KeptView = core::Option<core::View<int const>>;
using ViewKeepingBody = decltype([](KeptView& kept) noexcept {
    return [&kept](MemberEpoch&) noexcept { kept = core::none; };
}(std::declval<KeptView&>()));
static_assert(EpochCaptures<ViewKeepingBody, Member> && !core::StoresNoEpochBorrowOutside<ViewKeepingBody>);
static_assert(!EpochBody<ViewKeepingBody, Member>);
struct HoldsFamilyBorrows {
    core::Option<core::Ref<int, Family>> one{};
    core::ArenaRun<int const, Family> run{};
};
using FamilyKeepingBody = decltype([](HoldsFamilyBorrows& kept) noexcept {
    return [&kept](MemberEpoch&) noexcept { kept.one = core::none; };
}(std::declval<HoldsFamilyBorrows&>()));
static_assert(core::StoresNoEpochBorrowOutside<FamilyKeepingBody> && !core::StoresNoBorrowOutside<FamilyKeepingBody>);
static_assert(EpochBody<FamilyKeepingBody, Member>);
using ViewValueBody = decltype([](core::View<int const> seen) noexcept {
    return [seen](MemberEpoch&) noexcept { return seen.size(); };
}(std::declval<core::View<int const>>()));
static_assert(EpochBody<ViewValueBody, Member>);
// A family Ref of a place that holds a View still reaches the View.
struct HoldsSeenView {
    core::View<int const> seen{};
};
using ViewBehindFamilyRefBody = decltype([](core::Ref<HoldsSeenView, Family> kept) noexcept {
    return [kept](MemberEpoch&) noexcept { return kept->seen.size(); };
}(std::declval<core::Ref<HoldsSeenView, Family>>()));
static_assert(!core::StoresNoEpochBorrowOutside<ViewBehindFamilyRefBody>);

// An owner of an arena tag is no object of an arena, so a door gives it a fresh
// brand.
static_assert(core::detail::brand_statement_v<EpochArena<Member>> == core::detail::BrandStatement::of_owner);
static_assert(core::detail::brand_statement_v<MemberEpoch> == core::detail::BrandStatement::of_owner);
template <class Object, class Tag>
constexpr bool has_brand_of_tag = std::is_same_v<decltype(core::to(std::declval<Object&>())), core::Ref<Object, Tag>>;
static_assert(!has_brand_of_tag<EpochArena<Member>, Member> && !has_brand_of_tag<MemberEpoch, EpochOf<Member>>);

// The closed surface of an epoch arena.
inline constexpr core::TextView epoch_arena_names{"EpochArena with_epoch retained_bytes committed_bytes "
                                                  "reserved_bytes refused_decommits set_retained_limit "
                                                  "retained_limit default_retained_bytes_limit brand_type "
                                                  "value_type place_facts no_loss most_memory"};
CRUCIBLE_CLOSED_SURFACE(epoch_arena_names, EpochArena<Member>);

// The facts of an arena as a part that holds bytes: the budget of its tag, which one end of an epoch ends
// whole.  The memory is the reservation, rounded up to the largest page of a host.
static_assert(StatesPlaces<EpochArena<Member>>);
static_assert(EpochArena<Member>::place_facts()
              == PlaceFacts{.places = core::ElementCount{std::size_t{1} << 20}, .order = EndOrder::together});
static_assert(EpochArena<Member>::most_memory() == MemoryBound{.own_pages = core::ByteCount{std::size_t{1} << 20}});
struct SmallOwner {
    struct[[= ::foundation::brand::arena_member_brand{}]] Member final {
        static consteval core::ByteCount epoch_budget() noexcept { return core::ByteCount{std::size_t{4097}}; }
    };
    EpochArena<Member> arena = mint_epoch_arena<Member>(Bytes{4096});
};
static_assert(EpochArena<SmallOwner::Member>::place_facts().places.raw() == 4097
              && EpochArena<SmallOwner::Member>::most_memory().own_pages
                     == whole_pages(core::ByteCount{std::size_t{4097}}));

// The doors of an epoch.  An epoch states keeps_own_borrows{}, so the store
// check of a frame body reads no member of it.  That holds because each door
// that stores an object, array, build_array and write_array, runs ArenaKeeps
// (the pins FillsHeld and BuildsHeld above, and the requires clause of
// write_array) and no door writes a member of the epoch.  commit_refusal gives
// a value and stores nothing.  The closed surface pins that list of doors.  The
// control: a class with the same doors is a closed surface of its list, and with
// one more door it is not.  The epoch
// takes no door of ArenaBuilds, which only a BumpArena takes.  The one door
// of a slot is its make, which runs ArenaKeeps (the pin SlotMakesHeld above).
inline constexpr core::TextView epoch_names{"Epoch array build_array write_array commit_refusal brand_type"};
CRUCIBLE_CLOSED_SURFACE(epoch_names, MemberEpoch);
inline constexpr core::TextView epoch_slot_names{"EpochSlot make brand_type"};
CRUCIBLE_CLOSED_SURFACE(epoch_slot_names, IntSlot);
static_assert(core::detail::type_parts_v<MemberEpoch>.keeps_own_borrows);
template <class Arena, class Brand>
concept TakesArenaBuilds = requires { typename core::ArenaBuilds<Arena, Brand>; };
static_assert(!TakesArenaBuilds<MemberEpoch, EpochOf<Member>> && !TakesArenaBuilds<EpochArena<Member>, Member>);
template <class Brand, bool HasStore>
struct EpochShape {
    using brand_type = Brand;
    template <class T>
    void array(T const& /*value*/) noexcept {}
    template <class T>
    void build_array(T const& /*value*/) noexcept {}
    template <class T>
    void write_array(T const& /*value*/) noexcept {}
    void keep(core::Ref<int, Brand> /*borrow*/) noexcept
        requires HasStore
    {}
};
inline constexpr core::TextView epoch_shape_names{"EpochShape array build_array write_array brand_type"};
static_assert(core::closed_surface<EpochShape<EpochOf<Member>, false>>(epoch_shape_names).is_closed());
static_assert(!core::closed_surface<EpochShape<EpochOf<Member>, true>>(epoch_shape_names).is_closed());

// The door of the epochs to the core of an arena has no object, so only its
// friends reach the core through it.
static_assert(!std::is_default_constructible_v<EpochCoreDoor>);

}  // namespace foundation::alloc::epoch_arena_checks
