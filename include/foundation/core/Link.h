#pragma once

// The Link family: an optional borrow of one object, with the brand of the
// store of the object, which gives the object only as const through a const
// Link.
//
// A Link<T, Brand> refers to one object of T or to no object, as an
// Option<Ref<T, Brand>> does, and it takes one pointer.  The brand names the
// store of the object, such as the arena family of a graph
// (foundation/core/BumpArena.h).  It is a fresh brand and never the erased
// brand DefaultBrand, and no constructor changes it, so a Ref of a different
// store does not go into the Link.  A Link that is not const gives a
// Ref<T, Brand>.  A const Link gives only a Ref<T const, Brand>.  So a reader
// of a const object that holds a Link writes nothing through the Link, as a
// reader of a Rust struct through a shared borrow writes nothing through a
// field that is a mutable borrow.  A Link only borrows its object, so it
// dangles when the owner of the object ends.
//
//   is_some(), is_none()      true when the Link refers to an object, or not
//   option()                  the Link as an Option of a Ref: a Ref<T, Brand>
//                             from a Link that is not const, a
//                             Ref<T const, Brand> from a const Link
//   expect(why)               the Ref, or the end of the process with why
//   match(on_some, on_none)   on_some with the Ref, or on_none
//   is_some_and(holds)        true when the Link refers to an object and
//                             holds gives true for its Ref<T const, Brand>
//   for (Ref<T, Brand> object : link)
//                             one pass over the object, or no pass
//
// A Link of a target that is not const copies only from a Link that is not
// const, as a mutable borrow of Rust moves but does not copy out of a shared
// borrow.  So no copy of a const Link writes the object.  A Link of a const
// target copies also from a const Link, as a shared borrow of Rust copies,
// because the copy gives only const access too.  ConstCopyGate below gives
// the two forms.  A Link states refers_deep{^^T} (foundation/Transfer.h),
// which names T as its target.  Two
// threads can read one const Link when two threads can read the object.  A
// copy of a Link that is not const refers to the same object and can write
// it, so a Link of a target that is not const is Sendable only when two
// threads can write the object.  A Link of a const target is Sendable when
// two threads can read the object.
//
// A Ref of an object of the process that is not const does not widen
// (GivesConstRef of foundation/core/Ref.h).  So a const Link of such a target
// tells only whether it refers to an object, and each door that gives the
// object as const is a deleted function with that reason.

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>

#include <type_traits>
#include <utility>

namespace foundation::core {

// The member that gives a class that states refers_deep{} its copy, such as
// a Link or an ArenaRun.  A copy of a const object of such a class must not
// give a writer of its target (foundation/Transfer.h).  The gate of a target
// that is not const copies only from a gate that is not const.  The gate of a
// const target copies also from a const gate, because no copy writes a const
// target.  The holder declares no copy and no move, so its implicit copy
// takes the form of the copy of its gate, and so does the implicit copy of
// each class that holds the holder.  The holder names the same target in
// its statement, refers_deep{^^Target}, because the transfer walk admits a
// copy from a const object only for a named const target.  Under
// [[no_unique_address]] the gate takes no byte.
template <class Target>
class ConstCopyGate final {
public:
    constexpr ConstCopyGate() noexcept = default;
    constexpr ConstCopyGate(ConstCopyGate& other) noexcept = default;
    constexpr ConstCopyGate(ConstCopyGate&& other) noexcept = default;
    constexpr ConstCopyGate& operator=(ConstCopyGate& other) noexcept = default;
    constexpr ConstCopyGate& operator=(ConstCopyGate&& other) noexcept = default;
    constexpr ~ConstCopyGate() = default;
};

template <class Target>
class ConstCopyGate<Target const> final {};

// The cursor of the pass over a Link.  It holds a copy of the Ref, so a pass
// over a temporary Link reads no object that the full expression ends.
template <class T, ::foundation::brand::IsFreshBrand Brand>
class LinkCursor final {
public:
    constexpr LinkCursor() noexcept = default;
    explicit constexpr LinkCursor(Option<Ref<T, Brand>> at) noexcept : at_{at} {}

    // The Ref of the pass.  A cursor at the end refers to no object, and a
    // read of it ends the process.
    [[nodiscard]] CRUCIBLE_INLINE constexpr Ref<T, Brand> operator*() const noexcept {
        return Option<Ref<T, Brand>>{at_}.expect("a cursor at the end of a Link refers to no object");
    }

    constexpr LinkCursor& operator++() noexcept {
        at_ = none;
        return *this;
    }

    // Two cursors are equal when both refer to an object or neither does.  A
    // pass compares a cursor only with the end.
    [[nodiscard]] friend constexpr bool operator==(LinkCursor const& left, LinkCursor const& right) noexcept {
        return left.at_.is_some() == right.at_.is_some();
    }

private:
    Option<Ref<T, Brand>> at_{};
};

template <class T, ::foundation::brand::IsFreshBrand Brand>
class[[= ::foundation::transfer::refers_deep{^^T}]][[= detail::names_owner_second{}]] Link final {
public:
    // A Link that refers to no object.
    constexpr Link() noexcept = default;
    constexpr Link(NoValue /*none*/) noexcept {}

    // A Link to the object of the Ref, or to no object.  The conversion is
    // implicit, so some(ref) and a Ref<T, Brand> give a Link.  The Ref keeps
    // its brand, so a Ref of a different brand gives no Link.
    constexpr Link(Option<Ref<T, Brand>> target) noexcept : target_{target} {}
    constexpr Link(Ref<T, Brand> target) noexcept : target_{some(target)} {}

    // The Link declares no copy and no move.  Its gate gives the copy: from a
    // Link that is not const, or also from a const Link of a const target.  A
    // class that holds a Link gets the same copy.

    [[nodiscard]] constexpr bool is_some() const noexcept { return target_.is_some(); }
    [[nodiscard]] constexpr bool is_none() const noexcept { return target_.is_none(); }

    // The Link as an Option of a Ref.  A const Link gives a Ref of const.
    [[nodiscard]] constexpr Option<Ref<T, Brand>> option() & noexcept { return target_; }
    [[nodiscard]] constexpr Option<Ref<T, Brand>> option() && noexcept { return target_; }
    [[nodiscard]] constexpr Option<Ref<T const, Brand>> option() const& noexcept
        requires GivesConstRef<T, Brand>
    {
        return target_.match([](Ref<T, Brand> const& object) noexcept { return some(Ref<T const, Brand>{object}); },
                             []() noexcept { return Option<Ref<T const, Brand>>{}; });
    }
    void option() const&
        requires(!GivesConstRef<T, Brand>)
    = delete(CRUCIBLE_WRITTEN_PROCESS_OBJECT_REFUSAL);

    // The Ref, or the end of the process with the reason why.  A const Link
    // gives a Ref of const.
    [[nodiscard]] constexpr Ref<T, Brand> expect(Fmt<> why) & noexcept { return option().expect(why); }
    [[nodiscard]] constexpr Ref<T, Brand> expect(Fmt<> why) && noexcept { return option().expect(why); }
    [[nodiscard]] constexpr Ref<T const, Brand> expect(Fmt<> why) const& noexcept
        requires GivesConstRef<T, Brand>
    {
        return option().expect(why);
    }
    void expect(Fmt<> why) const&
        requires(!GivesConstRef<T, Brand>)
    = delete(CRUCIBLE_WRITTEN_PROCESS_OBJECT_REFUSAL);

    // on_some with the Ref, or on_none.  A const Link gives on_some a Ref of
    // const.  The match borrows a copy of the Link, so on_some takes the Ref
    // by const reference or by value.  The match calls one arm, and a call is
    // no consume, so the arms hold no linear value by value
    // (ArmsHoldNoLinearValue of foundation/core/DoorGates.h), and on_some stores
    // no borrow of the Ref outside the match (LentArmStoresNoBorrow).  Each
    // match has a deleted twin for each of the two refusals.
    template <class OnSome, class OnNone>
        requires ::foundation::linear::LentCall<OnSome, Ref<T, Brand> const&> && ::foundation::linear::LentCall<OnNone>
              && ArmsHoldNoLinearValue<OnSome, OnNone> && LentArmStoresNoBorrow<OnSome, Ref<T, Brand>>
    constexpr auto match(OnSome&& on_some, OnNone&& on_none) & {
        ::foundation::linear::lend_kept(on_some);
        ::foundation::linear::lend_kept(on_none);
        const Option<Ref<T, Brand>> target = target_;
        return target.match(std::forward<OnSome>(on_some), std::forward<OnNone>(on_none));
    }
    template <class OnSome, class OnNone>
        requires ::foundation::linear::LentCall<OnSome, Ref<T, Brand> const&> && ::foundation::linear::LentCall<OnNone>
              && ArmsHoldNoLinearValue<OnSome, OnNone> && LentArmStoresNoBorrow<OnSome, Ref<T, Brand>>
    constexpr auto match(OnSome&& on_some, OnNone&& on_none) && {
        ::foundation::linear::lend_kept(on_some);
        ::foundation::linear::lend_kept(on_none);
        const Option<Ref<T, Brand>> target = target_;
        return target.match(std::forward<OnSome>(on_some), std::forward<OnNone>(on_none));
    }
    template <class OnSome, class OnNone>
        requires GivesConstRef<T, Brand> && ::foundation::linear::LentCall<OnSome, Ref<T const, Brand> const&>
              && ::foundation::linear::LentCall<OnNone> && ArmsHoldNoLinearValue<OnSome, OnNone>
              && LentArmStoresNoBorrow<OnSome, Ref<T const, Brand>>
    constexpr auto match(OnSome&& on_some, OnNone&& on_none) const& {
        ::foundation::linear::lend_kept(on_some);
        ::foundation::linear::lend_kept(on_none);
        const Option<Ref<T const, Brand>> target = option();
        return target.match(std::forward<OnSome>(on_some), std::forward<OnNone>(on_none));
    }

    // Arms that hold a linear value by value bind to these overloads, so the
    // refusal gives its reason.  They test no call, as the twin of call_lent
    // does.
    template <class OnSome, class OnNone>
        requires(!ArmsHoldNoLinearValue<OnSome, OnNone>)
    void match(OnSome&& on_some, OnNone&& on_none) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires(!ArmsHoldNoLinearValue<OnSome, OnNone>)
    void match(OnSome&& on_some, OnNone&& on_none) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires GivesConstRef<T, Brand> && (!ArmsHoldNoLinearValue<OnSome, OnNone>)
    void match(OnSome&& on_some, OnNone&& on_none) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires(!GivesConstRef<T, Brand>)
    void match(OnSome&& on_some, OnNone&& on_none) const& = delete(CRUCIBLE_WRITTEN_PROCESS_OBJECT_REFUSAL);

    // An on_some that stores a borrow of the Ref outside the match binds to
    // these overloads, so the refusal gives its reason.
    template <class OnSome, class OnNone>
        requires ArmsHoldNoLinearValue<OnSome, OnNone> && ::foundation::linear::LentCall<OnSome, Ref<T, Brand> const&>
                  && ::foundation::linear::LentCall<OnNone> && (!LentArmStoresNoBorrow<OnSome, Ref<T, Brand>>)
    void match(OnSome&& on_some, OnNone&& on_none) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires ArmsHoldNoLinearValue<OnSome, OnNone> && ::foundation::linear::LentCall<OnSome, Ref<T, Brand> const&>
                  && ::foundation::linear::LentCall<OnNone> && (!LentArmStoresNoBorrow<OnSome, Ref<T, Brand>>)
    void match(OnSome&& on_some, OnNone&& on_none) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class OnSome, class OnNone>
        requires GivesConstRef<T, Brand> && ArmsHoldNoLinearValue<OnSome, OnNone>
                  && ::foundation::linear::LentCall<OnSome, Ref<T const, Brand> const&>
                  && ::foundation::linear::LentCall<OnNone> && (!LentArmStoresNoBorrow<OnSome, Ref<T const, Brand>>)
    void match(OnSome&& on_some, OnNone&& on_none) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // True when the Link refers to an object and holds gives true for it.
    // The door calls holds with no consume, so holds holds no linear value by
    // value (ArmsHoldNoLinearValue of foundation/core/DoorGates.h).  holds
    // stores no borrow of the Ref outside the call, as for is_some_and of an
    // Option (LentArmStoresNoBorrow of foundation/core/Choice.h).
    template <class Holds>
        requires GivesConstRef<T, Brand> && ::foundation::linear::LentCallTo<bool, Holds&, Ref<T const, Brand> const&>
              && ArmsHoldNoLinearValue<Holds> && LentArmStoresNoBorrow<Holds, Ref<T const, Brand>>
    [[nodiscard]] constexpr bool is_some_and(Holds&& holds) const {
        ::foundation::linear::lend_kept(holds);
        return option().is_some_and(holds);
    }

    // A holds that holds a linear value by value binds to this overload, so
    // the refusal gives its reason.
    template <class Holds>
        requires GivesConstRef<T, Brand> && (!ArmsHoldNoLinearValue<Holds>)
    void is_some_and(Holds&& holds) const = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Holds>
        requires(!GivesConstRef<T, Brand>)
    void is_some_and(Holds&& holds) const = delete(CRUCIBLE_WRITTEN_PROCESS_OBJECT_REFUSAL);

    // A holds that stores a borrow of the Ref outside the call binds to this
    // overload, so the refusal gives its reason (LentArmStoresNoBorrow).
    template <class Holds>
        requires GivesConstRef<T, Brand> && ArmsHoldNoLinearValue<Holds>
                  && ::foundation::linear::LentCallTo<bool, Holds&, Ref<T const, Brand> const&>
                  && (!LentArmStoresNoBorrow<Holds, Ref<T const, Brand>>)
    void is_some_and(Holds&& holds) const = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // One pass over the object, or no pass.  A const Link gives a Ref of
    // const.
    [[nodiscard]] constexpr LinkCursor<T, Brand> begin() & noexcept { return LinkCursor<T, Brand>{target_}; }
    [[nodiscard]] constexpr LinkCursor<T, Brand> end() & noexcept { return LinkCursor<T, Brand>{}; }
    [[nodiscard]] constexpr LinkCursor<T, Brand> begin() && noexcept { return LinkCursor<T, Brand>{target_}; }
    [[nodiscard]] constexpr LinkCursor<T, Brand> end() && noexcept { return LinkCursor<T, Brand>{}; }
    [[nodiscard]] constexpr LinkCursor<T const, Brand> begin() const& noexcept
        requires GivesConstRef<T, Brand>
    {
        return LinkCursor<T const, Brand>{option()};
    }
    [[nodiscard]] constexpr LinkCursor<T const, Brand> end() const& noexcept
        requires GivesConstRef<T, Brand>
    {
        return LinkCursor<T const, Brand>{};
    }
    void begin() const&
        requires(!GivesConstRef<T, Brand>)
    = delete(CRUCIBLE_WRITTEN_PROCESS_OBJECT_REFUSAL);
    void end() const&
        requires(!GivesConstRef<T, Brand>)
    = delete(CRUCIBLE_WRITTEN_PROCESS_OBJECT_REFUSAL);

private:
    Option<Ref<T, Brand>> target_{};
    [[no_unique_address]] ConstCopyGate<T> gate_{};
};

}  // namespace foundation::core
