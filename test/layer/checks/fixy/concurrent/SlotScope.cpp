// The compile-time checks of fixy/concurrent/SlotScope.h.

#include <fixy/concurrent/SlotScope.h>

#include <fixy/concurrent/BroadcastChannel.h>
#include <foundation/core/Region.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>

namespace fixy::concurrent::detail::slot_scope_checks {

struct OuterTag final {};
struct OuterBrand final {};
struct InnerBrand final {};
using Shape = BroadcastOf<std::uint64_t, LaneCells{8}, LaneCount{2}>;
using Outer = Shape::channel<OuterBrand>;
using Inner = Shape::channel<InnerBrand>;

// The arguments of a body of the scope of Inner.
#define CRUCIBLE_CHECK_ARGUMENTS Inner&, Inner::ProducerEnd, Inner::Consumers

// Each class can be called as a name, as an rvalue and as a const object, so only a gate refuses it.
struct HoldsNothing final {
    void operator()(CRUCIBLE_CHECK_ARGUMENTS) const noexcept;
};
struct OwnsAnEnd final {
    Outer::ConsumerEnd end;
    void operator()(CRUCIBLE_CHECK_ARGUMENTS) const noexcept;
};
struct ReachesAnEnd final {
    Outer::ConsumerEnd& end;
    void operator()(CRUCIBLE_CHECK_ARGUMENTS) const noexcept;
};
struct ReachesAPermission final {
    ::foundation::permissions::Permission<OuterTag, OuterBrand>& permission;
    void operator()(CRUCIBLE_CHECK_ARGUMENTS) const noexcept;
};
struct ReachesAView final {
    ::foundation::core::View<int const>& view;
    void operator()(CRUCIBLE_CHECK_ARGUMENTS) const noexcept;
};
struct GivesTheOuterEnd final {
    Outer::ConsumerEnd end;
    Outer::ConsumerEnd operator()(CRUCIBLE_CHECK_ARGUMENTS) const noexcept;
};
struct GivesTheInnerEnd final {
    Inner::ProducerEnd operator()(CRUCIBLE_CHECK_ARGUMENTS) const noexcept;
};
using Function = void (*)(CRUCIBLE_CHECK_ARGUMENTS) noexcept;
using ThrowingFunction = void (*)(CRUCIBLE_CHECK_ARGUMENTS);
#undef CRUCIBLE_CHECK_ARGUMENTS

template <class Body>
inline constexpr bool fits = slot_scope::BodyLeavesScope<Body, Inner>;

// Only a closure that the caller gives up owns an end of an outer object (the body of a scope).
static_assert(fits<OwnsAnEnd> && !fits<OwnsAnEnd&> && !fits<OwnsAnEnd const>);
// No body reaches a linear value by a reference that can consume it.  A permission holds no
// borrow, so the gate of the stores does not refuse it.  That gate refuses the View, where a body
// could store a borrow of the scope.  No end comes back as the result.
static_assert(!fits<ReachesAnEnd> && !fits<ReachesAnEnd&>);
static_assert(!fits<ReachesAPermission> && !fits<ReachesAPermission&>);
static_assert(!fits<ReachesAView> && !fits<ReachesAView&>);
static_assert(!fits<GivesTheOuterEnd> && !fits<GivesTheInnerEnd>);
// A body that holds no linear value fits in each form.  A function and a const closure stay lent.
static_assert(fits<HoldsNothing> && fits<HoldsNothing&> && fits<HoldsNothing const&> && fits<HoldsNothing const>);
static_assert(fits<Function> && fits<Function&> && !fits<ThrowingFunction>);

// A body takes each right by value or by an rvalue reference (the end of a right).  A body that takes
// one by a reference to const can only look at it, whether the object has one list or some parts.
template <class... Ways>
struct BodyWith final {
    void operator()(Inner&, Ways...) const noexcept;
};
using End = Inner::ProducerEnd;
using Ends = Inner::Consumers;
static_assert(fits<BodyWith<End, Ends>> && fits<BodyWith<End&&, Ends&&>>);
static_assert(!fits<BodyWith<End const&, Ends>> && !fits<BodyWith<End, Ends const&>>);
static_assert(!fits<BodyWith<End const&&, Ends>> && !fits<BodyWith<End, Ends const&&>>);
template <class Rights, class Way>
inline constexpr bool takes_rights = slot_scope::BodyCall<Rights>::template takes_each_part<BodyWith<Way>, Inner>();
static_assert(takes_rights<Ends, Ends> && takes_rights<Ends, Ends&&> && !takes_rights<Ends, Ends const&>);
// A part that copies is no linear right, so a body can look at it.
static_assert(takes_rights<int, int const&>);
// A class with a second call operator that only looks does not fit.  By value beside const&, the call
// of the scope is ambiguous.  By && beside const&, the call selects the operator that takes, and the
// scope refuses the class all the same.  A deleted operator for a name does not hide the look.
struct TakesByValueOrLooks final {
    void operator()(Inner&, End, Ends) const noexcept;
    void operator()(Inner&, End const&, Ends) const noexcept;
};
struct TakesByRvalueOrLooks final {
    void operator()(Inner&, End&&, Ends) const noexcept;
    void operator()(Inner&, End const&, Ends) const noexcept;
};
struct LooksBesideADeletedName final {
    void operator()(Inner&, End const&, Ends) const noexcept;
    void operator()(Inner&, End&, Ends) const noexcept = delete;
};
static_assert(!std::is_invocable_v<TakesByValueOrLooks, Inner&, End, Ends> && !fits<TakesByValueOrLooks>);
static_assert(std::is_invocable_v<TakesByRvalueOrLooks, Inner&, End, Ends> && !fits<TakesByRvalueOrLooks>);
static_assert(std::is_invocable_v<LooksBesideADeletedName, Inner&, End, Ends> && !fits<LooksBesideADeletedName>);

// An object gives exactly the rights that it states: the same parts in the same order, as the list or
// as the Record of a RightList.
template <class Stated, class Given>
struct ObjectOfRights final {
    using Rights = Stated;
    Given rights_of_each_slot(slot_scope::ScopeKey const&) noexcept;
};
template <class... Parts>
using ListOf = slot_scope::RightList<Parts...>;
template <class... Parts>
using RecordOf = ::foundation::core::Record<Parts...>;
template <class Stated, class Given>
inline constexpr bool gives_stated_rights = slot_scope::GivesStatedRights<ObjectOfRights<Stated, Given>>;
static_assert(slot_scope::GivesStatedRights<Inner>);
static_assert(gives_stated_rights<ListOf<int, long>, RecordOf<int, long>>);
static_assert(gives_stated_rights<RecordOf<int, long>, RecordOf<int, long>>);
static_assert(!gives_stated_rights<ListOf<int, long>, RecordOf<long, int>>);
static_assert(!gives_stated_rights<ListOf<int, long>, RecordOf<int>>);
static_assert(!gives_stated_rights<ListOf<Inner::ProducerEnd, int>, RecordOf<Outer::ProducerEnd, int>>);
static_assert(!gives_stated_rights<ListOf<int, long>, ListOf<int, long>>);

}  // namespace fixy::concurrent::detail::slot_scope_checks
