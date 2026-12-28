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

}  // namespace fixy::concurrent::detail::slot_scope_checks
