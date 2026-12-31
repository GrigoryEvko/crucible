#pragma once

// Three axes, one surface: a read of a region that a brand, a share and
// an effect row all agree on.
//
// Each axis already refuses something on its own, and each is blind to
// what the other two see.
//
//   The brand names one mint site.  Two regions of one tag minted at two
//   sites are two types, so a borrow of the first cannot stand in for
//   the second.  It says nothing about whether anyone may read now.
//
//   The fractional axis names a live share.  A SharedPermissionGuard is
//   outstanding exactly while its share is, and the pool's upgrade
//   cannot take the exclusive back while one is out.
//
//   The effect row names what the caller is allowed to do at all.
//   PoolCtx weighs the tag's row against the context's, so a foreground
//   context cannot touch a region whose tag says IO.  It says nothing
//   about instances or shares.
//
// The one door of a read is SharedRegion::read.  It takes a share of the
// pool of the region and the View of the run of the same region, and it
// gives the two in one value, a SharedRead.  So no door pairs a share of
// one region with another region: the region pairs its own pool with its
// own run, also for two regions of one mint site, which are one type
// (fact 2 of foundation/Brand.h).  No check at run time compares the two.
// The read holds its share, and its end gives the share back.  A move of
// a read takes the share and leaves the source with an empty run, so a
// moved-from read reads no element.
//
// What this does not catch, stated rather than implied.
//
//   A read that outlives its region.  The read holds a share of the pool
//   of the region, and the pool refuses to end while a share is out, so
//   the end of a region beside a live read ends the process
//   (shared_permission_pool_outlived_abort_ of
//   foundation/permissions/SharedPermission.h).  The deleted twin of read
//   refuses a region that ends at the end of the full expression.
//
//   What the context claims.  A context is a type minted behind its own
//   door, and the read weighs that claim without re-checking it at run
//   time.  The gate is only worth what mint_context is worth.
//
//   Whether the bytes mean anything.  The composition proves the read is
//   authorized.  It does not prove the region was ever written.

#include <fixy/OwnedRegion.h>
#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/DoorGates.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy {

// The claims the carriers in this header make that no lattice grades.
// foundation/diag/RowHash.h folds each identity, so every carrier here
// takes a cache slot of its own rather than the zero a bare payload has.
namespace row_discipline {
struct shared_region;
struct shared_read;
}  // namespace row_discipline

template <typename T, typename Tag, typename Brand = ::foundation::brand::DefaultBrand>
class SharedRead;

template <typename T, typename Tag, typename Brand = ::foundation::brand::DefaultBrand>
class SharedRegion;

// The one gate of the read, as §XXI asks: one concept, every conjunct
// inside it.  The elements are objects, and the context fits the lend of
// the pool (PoolCtx of foundation/permissions/SharedPermission.h): it
// admits the row of the tag, and it holds Nondet, because a lend fails
// while the exclusive is out.  The brand is no conjunct: the read takes
// its share from the pool of its own region, so no deduction pairs a share
// with a region, and the erased brand reads its own region too.
template <typename T, typename Tag, typename Ctx>
concept CtxFitsSharedRead =
    std::is_object_v<T> && ::foundation::effects::IsCtx<Ctx> && ::foundation::permissions::PoolCtx<Tag, Ctx>;

// A region whose exclusive permission is parked in a pool, so several
// readers may hold a share of it at once.  It is Pinned twice over: the
// pool's atomic state is the channel identity, and a read handed out
// points into this object's storage.
template <typename T, typename Tag, typename Brand>
class SharedRegion : public ::foundation::Pinned<SharedRegion<T, Tag, Brand>> {
    static_assert(::foundation::brand::IsBrand<Brand>, "SharedRegion<T, Tag, Brand>: Brand must be an empty class "
                                                       "type: the brand of the region that was surrendered, or "
                                                       "DefaultBrand.");

    // The run of the region that the door consumed.  The region made it
    // through the key of an owner on the core, so the shared region holds the
    // proof of its run and mints no View of its own.
    ::foundation::core::View<T> run_{};
    ::foundation::permissions::SharedPermissionPool<Tag, Brand> pool_;

    // The run of a region that the door consumes.  The region gives its base
    // and its count up, so it covers no byte afterwards.
    [[nodiscard]] static constexpr ::foundation::core::View<T> take_run_(OwnedRegion<T, Tag, Brand>& region) noexcept {
        auto const taken = region.take_state_();
        return ::foundation::core::View<T>{OwnedRegion<T, Tag, Brand>::run_key_(), taken.base, taken.count};
    }

public:
    using value_type = T;
    using tag_type = Tag;
    using brand_type = Brand;
    using row_discipline = ::fixy::row_discipline::shared_region;
    using row_payload = T;

    // The door consumes the exclusive region, which is the evidence:
    // there is no shared region without one.  The door takes the base and
    // the count out of that region, so it is empty afterwards and cannot
    // write beside a share.  This is the shape SharedPermissionPool uses for the
    // same reason, and it is why this class is not on the witness
    // roster: a constructor that consumes its own evidence guards
    // nothing a private one would guard better.  The run comes out first,
    // and then the release door consumes the region and gives its
    // permission to the pool, so the region ends at a door of its own.
    constexpr explicit SharedRegion(OwnedRegion<T, Tag, Brand>&& region) noexcept
        : run_{take_run_(region)}, pool_{std::move(region).release()} {}

    // A caller who offers the region without surrendering it means to go
    // on reading it exclusively, and the rvalue reference alone answers
    // that with a binding error rather than with the reason.  The twin
    // says the reason.
    SharedRegion(OwnedRegion<T, Tag, Brand>&) = delete(
        "a shared region consumes the exclusive one: the permission it parks is the region's, and a "
        "region that kept it would read beside every share; pass std::move(region)");

    // The extent is not the data.  A reader that has no share can still
    // ask how large the region is, which is what a scheduler does before
    // it decides whether to take one.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return run_.size(); }
    [[nodiscard]] constexpr bool empty() const noexcept { return run_.size() == 0; }

    // Both forward to the pool, which already weighs the tag's row
    // against the context.  They are here so a caller holds one object
    // rather than a region beside a pool that happens to match it.
    template <typename Ctx>
        requires ::foundation::permissions::PoolCtx<Tag, Ctx>
    [[nodiscard]] ::foundation::core::Option<::foundation::permissions::SharedPermissionGuard<Tag, Brand>>
    lend(Ctx const& ctx) noexcept {
        return pool_.lend(ctx);
    }

    // A read of the region: a share of the pool of this region and the View
    // of the run of this region, in one value, or no value while the
    // exclusive is out.  Complexity: the lend of the pool, O(1).
    template <typename Ctx>
        requires CtxFitsSharedRead<T, Tag, Ctx>
    [[nodiscard]] ::foundation::core::Option<SharedRead<T, Tag, Brand>> read(Ctx const& ctx) & noexcept {
        using Read = ::foundation::core::Option<SharedRead<T, Tag, Brand>>;
        CRUCIBLE_TRY(share, pool_.lend(ctx));
        return Read::some(SharedRead<T, Tag, Brand>{std::move(share), ::foundation::core::View<T const>{run_}});
    }

    // A region that ends at the end of the full expression ends its pool
    // with the share of the read out, so this twin refuses an rvalue region.
    template <typename Ctx>
        requires CtxFitsSharedRead<T, Tag, Ctx>
    void read(Ctx const& ctx) && = delete("the region is destroyed at the end of the full expression, so the read "
                                          "would point into storage that is gone; bind the region to a name that "
                                          "outlives the read");

    // The inverse of the constructor: when no share is outstanding the
    // exclusive comes back, and with it the region it covered.
    template <typename Ctx>
        requires ::foundation::permissions::PoolCtx<Tag, Ctx>
    [[nodiscard]] ::foundation::core::Option<OwnedRegion<T, Tag, Brand>> try_upgrade(Ctx const& ctx) noexcept {
        using Upgraded = ::foundation::core::Option<OwnedRegion<T, Tag, Brand>>;
        CRUCIBLE_TRY(exclusive, pool_.try_upgrade(ctx));
        return Upgraded::some(OwnedRegion<T, Tag, Brand>{first_of_(::foundation::core::detail::BaseLayerRead{}, run_),
                                                         run_.size(), std::move(exclusive).leave_pool()});
    }

    [[nodiscard]] std::uint64_t outstanding() const noexcept { return pool_.outstanding(); }
};

template <typename T, typename Tag, typename Brand>
SharedRegion(OwnedRegion<T, Tag, Brand>&&) -> SharedRegion<T, Tag, Brand>;

// A read the three axes agreed on: a share of the pool of one region and
// the View of the run of that region.  The instance it names is in its own
// type, and only SharedRegion::read builds one, from its own pool and its
// own run.
//
// The read lends its elements only to a body, for the time of the call, and
// the result of the body borrows only from calls (BorrowsOnlyFromCalls of
// foundation/core/Choice.h).  So no View and no reference of an element
// outlives the call.  The read does not copy.  A move takes the share and
// the run, and leaves the source with no share and an empty run, so the
// source reads no element.  The end of the read gives its share back.
template <typename T, typename Tag, typename Brand>
class [[nodiscard]] SharedRead {
    static_assert(::foundation::brand::IsBrand<Brand>, "SharedRead<T, Tag, Brand>: Brand must be an empty class "
                                                       "type: the brand of the region read, or DefaultBrand.");

    // The share of the pool of the region, which the end of the read gives
    // back.
    ::foundation::permissions::SharedPermissionGuard<Tag, Brand> share_;

    // The run of the shared region, which holds the View that its region
    // made, so the read mints no View of its own.  The seal of the View
    // refuses each byte route, so no byte route builds a read.
    ::foundation::core::View<T const> run_{};

    constexpr SharedRead(::foundation::permissions::SharedPermissionGuard<Tag, Brand>&& share,
                         ::foundation::core::View<T const> run) noexcept
        : share_{std::move(share)}, run_{run} {}

    friend class SharedRegion<T, Tag, Brand>;

public:
    using element_type = T const;
    using tag_type = Tag;
    using brand_type = Brand;
    using row_discipline = ::fixy::row_discipline::shared_read;
    using row_payload = T;

    SharedRead() = delete(
        "a read holds a share of the pool of one region and the run of that region: only SharedRegion::read builds "
        "one");
    SharedRead(SharedRead const&) = delete(
        "a read holds one share of its pool: a copy would read with no share of its own, after the pool gives "
        "the exclusive back");
    SharedRead& operator=(SharedRead const&) = delete("a read holds one share of its pool: a copy would read with no "
                                                      "share of its own");

    // The move takes the share and the run, and the source keeps an empty
    // run, so the source reads no element.
    constexpr SharedRead(SharedRead&& other) noexcept : share_{std::move(other.share_)}, run_{other.run_} {
        other.run_ = ::foundation::core::View<T const>{};
    }
    SharedRead& operator=(SharedRead&&) = delete("a read binds one share for its whole life: an assignment would end "
                                                 "the share of the target with no door");
    ~SharedRead() = default;

    [[nodiscard]] constexpr std::size_t size() const noexcept { return run_.size(); }
    [[nodiscard]] constexpr bool empty() const noexcept { return run_.size() == 0; }

    // The read door of the run: body gets the View of the const elements for
    // the time of the call, and the door gives the result of body, which
    // borrows only from calls.  The body holds no linear value by value, and it stores
    // no borrow outside the call (FrameGates of foundation/core/DoorGates.h).
    // Complexity: O(1), and the cost of body.
    template <class Body>
        requires ::foundation::linear::LentCall<Body, ::foundation::core::View<T const>>
              && ::foundation::core::BorrowsOnlyFromCalls<
                     ::foundation::linear::lent_result_t<Body, ::foundation::core::View<T const>>>
              && ::foundation::core::FrameGates<Body>
    constexpr ::foundation::linear::lent_result_t<Body, ::foundation::core::View<T const>> with_view(Body&& body) const
        noexcept(::foundation::linear::LentNothrowCall<Body, ::foundation::core::View<T const>>) {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), run_);
    }

    // A body whose result holds a borrow that is no loan of a call binds to this
    // overload, so the refusal gives its reason.
    template <class Body>
        requires ::foundation::linear::LentCall<Body, ::foundation::core::View<T const>>
                  && (!::foundation::core::BorrowsOnlyFromCalls<
                      ::foundation::linear::lent_result_t<Body, ::foundation::core::View<T const>>>)
    void with_view(Body&& body) const = delete("the result of a read door holds no borrow of an element, because the "
                                               "borrow would outlive the share of the read: " CRUCIBLE_RESULT_ADVICE);

    // A body that holds a linear value by value binds to these overloads, so
    // the refusal gives its reason (LinearBody and ArmsHoldNoLinearValue of
    // foundation/core/DoorGates.h).  They test no call, as the twin of
    // call_lent does.  The lent call test of each other twin refuses a linear
    // body, so the twins stay disjoint.
    template <class Body>
        requires ::foundation::core::LinearBody<Body>
    void with_view(Body&& body) const = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires(!::foundation::core::ArmsHoldNoLinearValue<OnSome, OnNone>)
    void with_element(std::size_t position, OnSome&& on_some,
                      OnNone&& on_none) const = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A body that can store a borrow of an element outside the door binds to
    // these overloads, so the refusal gives its reason (StoringBody of
    // foundation/core/DoorGates.h).  The borrow would outlive the share.  A
    // body with a refused result binds to the result twin, as a linear body does
    // to its own, so each refused body binds one twin.
    template <class Body>
        requires ::foundation::linear::LentCall<Body, ::foundation::core::View<T const>>
                  && ::foundation::core::BorrowsOnlyFromCalls<
                      ::foundation::linear::lent_result_t<Body, ::foundation::core::View<T const>>>
                  && ::foundation::core::StoringBody<Body>
    void with_view(Body&& body) const = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires ::foundation::linear::LentCall<OnSome, T const&> && ::foundation::linear::LentCall<OnNone>
                  && std::same_as<::foundation::linear::lent_result_t<OnSome, T const&>,
                                  ::foundation::linear::lent_result_t<OnNone>>
                  && ::foundation::core::BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<OnNone>>
                  && ::foundation::core::ArmsHoldNoLinearValue<OnSome, OnNone>
                  && (!::foundation::core::LentArmStoresNoBorrow<OnSome, T>)
    void with_element(std::size_t position, OnSome&& on_some,
                      OnNone&& on_none) const = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // Arms that give two types, or a type that holds a borrow that is no loan of a
    // call, bind to this overload, so the refusal gives its reason.  A linear arm
    // binds to the linear twin alone, and a storing arm with such a result binds to
    // this twin alone.
    template <class OnSome, class OnNone>
        requires ::foundation::linear::LentCall<OnSome, T const&> && ::foundation::linear::LentCall<OnNone>
                  && ::foundation::core::ArmsHoldNoLinearValue<OnSome, OnNone>
                  && (!std::same_as<::foundation::linear::lent_result_t<OnSome, T const&>,
                                    ::foundation::linear::lent_result_t<OnNone>>
                      || !::foundation::core::BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<OnNone>>)
    void with_element(std::size_t position, OnSome&& on_some, OnNone&& on_none) const =
        delete("the two arms of a read door give one type, and that type holds no borrow of an element, because the "
               "borrow would outlive the share of the read: " CRUCIBLE_RESULT_ADVICE);

    // The read door of one element: on_some gets the element at position for
    // the time of the call, and at or past size() on_none runs.  The two arms
    // give the same type, which borrows only from calls.  No type holds the count of
    // a read, so the position is a count, as for with_element of a HeapArray.
    // Complexity: one compare, and the cost of the arm.
    template <class OnSome, class OnNone>
        requires ::foundation::linear::LentCall<OnSome, T const&> && ::foundation::linear::LentCall<OnNone>
              && std::same_as<::foundation::linear::lent_result_t<OnSome, T const&>,
                              ::foundation::linear::lent_result_t<OnNone>>
              && ::foundation::core::BorrowsOnlyFromCalls<::foundation::linear::lent_result_t<OnNone>>
              && ::foundation::core::ArmsHoldNoLinearValue<OnSome, OnNone>
              && ::foundation::core::LentArmStoresNoBorrow<OnSome, T>
    constexpr ::foundation::linear::lent_result_t<OnNone> with_element(std::size_t position, OnSome&& on_some,
                                                                       OnNone&& on_none) const
        noexcept(::foundation::linear::LentNothrowCall<OnSome, T const&>
                 && ::foundation::linear::LentNothrowCall<OnNone>) {
        if (position >= run_.size()) {
            return ::foundation::linear::call_lent(static_cast<OnNone&&>(on_none));
        }
        return ::foundation::linear::call_lent(static_cast<OnSome&&>(on_some),
                                               first_of_(::foundation::core::detail::BaseLayerRead{}, run_)[position]);
    }
};

}  // namespace fixy
