#pragma once

// The Choice family: one value of a closed set of types.
//
// OneOf<Ts...> holds a value of exactly one of its alternatives Ts.  It has
// no default constructor and no empty state, so each OneOf holds a value.  A
// value of one of Ts converts to a OneOf with no conversion of its type, so
// `return code;` and `return count;` give a OneOf.  The gate
// OneOfAlternatives of Choice.h admits 2 to 255 payloads with no type two
// times, so each value selects one alternative.
//
// The roads to a value are the total match(), with one arm for each
// alternative in the order of Ts, and expect<T>(), the fatal unwrap of one
// alternative.  get<T>() lends the active alternative as an Option of a Ref
// of a const T, with no value for a different alternative.  The one road
// that writes the active alternative in place is the frame door
// one_of.with_mut(arms...) of foundation/core/Frame.h.  is<T>()
// tells the active alternative, and which() gives its index as an Index<N>
// of the Region family.  The type has no operator*, no operator-> and no
// operator bool, and it is [[nodiscard]].
//
// Each door of the sum writes the index of the alternative that it builds,
// and each byte route into a sum is refused at compile time (the doors of the
// tag of Choice.h).  So the tag names the active alternative in each state:
// which() gives the tag as an Index, and the last step of a walk of the tag
// takes the last alternative with no compare.
//
// The storage is the sum of the family (Choice.h).  The sum of plain
// alternatives holds the storage and a tag, and its copy, move and end are
// those of its bytes.  It is trivially copyable when each alternative is,
// and a sealed alternative gives it an assignment that copies the bytes.
// A sum with an alternative that owns something is move-only.  Its move
// keeps the moved-from alternative in the source, which its destructor
// ends, so a borrow of the source stays a borrow of a live object.  A
// linear alternative takes the owning form, and only expect<T>() and the
// rvalue match() give it out.  get<T>() lends each alternative only as a
// const borrow, and the frame door refuses a linear alternative.
//
// The includers of Choice.h do not read OneOf, so it has a header of its own.

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Index.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Report.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/reflect/TypeList.h>

#include <concepts>
#include <cstddef>
#include <type_traits>

namespace foundation::core {

namespace detail {

// Arms of a door of a OneOf of Count alternatives, one for each alternative.
// It is a concept, and not a bare comparison, so the frame door and the twin
// of its gates state one atom, and the door wins over the twin by its
// constraints (NamesNoArgument of foundation/core/DoorGates.h).
template <std::size_t Count, class... Arms>
concept ArmsOfCount = sizeof...(Arms) == Count;

// Alternatives that the frame door of a OneOf can lend: each one is
// droppable (DroppablePayload of foundation/core/Choice.h).  It is a concept
// for the same cause.
template <class... Ts>
concept DroppableAlternatives = (DroppablePayload<Ts> && ...);

}  // namespace detail

template <class... Ts>
    requires OneOfAlternatives<Ts...>
class OneOf;

// The door of a OneOf to the door of a Ref (the doors of the owners above
// foundation/core/Ref.h).  Its one member is private, and OneOf is its one
// friend.  The invariant: get() lends only the active alternative, after the
// compare of the tag, so the Ref names the live alternative, and the brand is
// the fresh brand of the call of get().  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class OneOfRefDoor final : ::foundation::NoObject<OneOfRefDoor> {
    template <class... Ts>
        requires OneOfAlternatives<Ts...>
    friend class OneOf;

    // The active alternative, as a Ref of the brand.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

// The door of a OneOf to the key of the frame doors (the doors of the owners
// above foundation/core/Frame.h).  Its one member is private, and OneOf is
// its one friend.  The invariant: the frame door of a OneOf lends the active
// alternative in place, after the compare of the tag, with the scope brand of
// the call of the door.  A home owner row of utils/rule-table.txt keeps this
// definition in this header.
class OneOfFrameKeyDoor final : ::foundation::NoObject<OneOfFrameKeyDoor> {
    template <class... Ts>
        requires OneOfAlternatives<Ts...>
    friend class OneOf;

    // The key of the frame doors, for the active alternative.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

template <class... Ts>
    requires OneOfAlternatives<Ts...>
class [[nodiscard]][[= equal_parts{}]][[= ::foundation::linear::linear_when<HoldsLinearAlternative<Ts...>>]]
                   [[= ::foundation::linear::sum{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] OneOf {
    detail::SumSlot<Ts...> slot_;

    // The tag and the alternative at Index, through the door of the readers
    // of a sum slot (Choice.h).
    [[nodiscard]] constexpr std::size_t index_() const noexcept { return slot_.index_(detail::SumDoor::key()); }
    template <std::size_t Index>
    [[nodiscard]] constexpr auto& alternative_() noexcept {
        return slot_.template alternative_<Index>(detail::SumDoor::key());
    }
    template <std::size_t Index>
    [[nodiscard]] constexpr auto const& alternative_() const noexcept {
        return slot_.template alternative_<Index>(detail::SumDoor::key());
    }

    // Walks of the tag.  The match and the compare walk the tag from the
    // first index.  Each step before the last one compares the tag with its
    // index.  The tag names an alternative (the doors of the tag of
    // Choice.h), so the last step takes the last alternative with no
    // compare.  Complexity: at most one compare for each alternative but the
    // last.

    // The arm at Index takes the alternative at Index (the walks of the tag).
    template <std::size_t Index, class Result, class... Arms>
    constexpr Result moved_from_(Arms&&... arms) && {
        if constexpr (Index + 1 != sizeof...(Ts)) {
            if (index_() != Index) {
                return static_cast<OneOf&&>(*this).template moved_from_<Index + 1, Result>(
                    static_cast<Arms&&>(arms)...);
            }
        }
        slot_.spend_(detail::SumDoor::key());
        return ::foundation::linear::call_lent(static_cast<Arms...[Index]&&>(arms...[Index]),
                                               static_cast<Ts...[Index]&&>(alternative_<Index>()));
    }

    // The compare of the alternative at Index and after, when the two tags
    // are equal (the walks of the tag).  Complexity: at most one compare of a
    // tag for each alternative but the last, and one compare of the active
    // alternatives.
    template <std::size_t Index>
    [[nodiscard]] constexpr bool equal_from_(OneOf const& other) const noexcept {
        if constexpr (Index + 1 != sizeof...(Ts)) {
            if (index_() != Index) {
                return this->template equal_from_<Index + 1>(other);
            }
        }
        return ::foundation::core::equal(alternative_<Index>(), other.template alternative_<Index>());
    }

    // The arm at Index takes a borrow of the alternative at Index (the walks
    // of the tag).
    template <std::size_t Index, class Result, class... Arms>
    constexpr Result borrowed_from_(Arms&&... arms) const {
        if constexpr (Index + 1 != sizeof...(Ts)) {
            if (index_() != Index) {
                return this->template borrowed_from_<Index + 1, Result>(static_cast<Arms&&>(arms)...);
            }
        }
        return ::foundation::linear::call_lent(static_cast<Arms...[Index]&&>(arms...[Index]), alternative_<Index>());
    }

    // The arm at Index of the frame door takes the RefMut of the alternative
    // at Index, with the brand of the frame (the walks of the tag).
    template <std::size_t Index, class Result, class Brand, class... Arms>
    constexpr Result written_from_(Arms&&... arms) {
        if constexpr (Index + 1 != sizeof...(Ts)) {
            if (index_() != Index) {
                return this->template written_from_<Index + 1, Result, Brand>(static_cast<Arms&&>(arms)...);
            }
        }
        return ::foundation::linear::call_lent(
            static_cast<Arms...[Index]&&>(arms...[Index]),
            RefMut<Ts... [Index], Brand> { OneOfFrameKeyDoor::key_(), alternative_<Index>() });
    }

public:
    // The alternative of the type of the value.  The conversion is implicit,
    // and the type of the value must be one of Ts, so no conversion of the
    // value selects an alternative.
    template <class U>
        requires ::foundation::reflect::OccursIn<std::remove_cvref_t<U>, Ts...>
              && std::constructible_from<std::remove_cvref_t<U>, U&&>
    [[nodiscard]] constexpr OneOf(U&& value) noexcept(std::is_nothrow_constructible_v<std::remove_cvref_t<U>, U&&>)
        : slot_{detail::AlternativeAt<::foundation::reflect::index_of_v<std::remove_cvref_t<U>, Ts...>>{},
                static_cast<U&&>(value)} {}

    // The index of the active alternative, as an Index of the Region family.
    // Each door of the slot writes the index of the alternative that it
    // builds (the doors of the tag of Choice.h), and the read of the tag
    // states that the tag is below the count, so the optimizer removes the
    // check of the Index.
    [[nodiscard]] constexpr Index<sizeof...(Ts)> which() const noexcept {
        return Index<sizeof...(Ts)>::check(index_()).expect("the tag of a OneOf names an alternative");
    }

    // True when the active alternative is T.  The cost is one compare.
    template <class T>
        requires ::foundation::reflect::OccursIn<T, Ts...>
    [[nodiscard]] constexpr bool is() const noexcept {
        return index_() == ::foundation::reflect::index_of_v<T, Ts...>;
    }

    // The fatal unwrap at a boundary.  The reason tells why the active
    // alternative is T there.  A different alternative gives the reason and
    // the place of the call to fatal(), and the process ends.  A passing
    // expect() costs one branch.  The value is the alternative that the
    // OneOf holds (gives_part).
    template <class T>
        requires ::foundation::reflect::OccursIn<T, Ts...>
    [[= ::foundation::transfer::gives_part{}]] [[nodiscard]] constexpr T expect(Fmt<> why) && noexcept {
        constexpr std::size_t index = ::foundation::reflect::index_of_v<T, Ts...>;
        if (index_() != index) [[unlikely]] {
            fatal(why);
        }
        slot_.spend_(detail::SumDoor::key());
        return static_cast<T&&>(alternative_<index>());
    }

    // The active alternative when it is T, as an Option of a Ref of a const
    // T with the fresh brand of the call, or no value for each other
    // alternative: one compare.  The OneOf keeps the alternative.  The Ref
    // reads the alternative, also of a OneOf that is not const.  The frame
    // door with_mut writes the active alternative in place
    // (foundation/core/Frame.h).  The pack refuses each explicit argument
    // after T, so no caller names the brand, and the result type holds the
    // brand in undeducible_brand_t.  The address of an alternative is not
    // null, because a reference names an object.  The build keeps each test
    // of an address for null (-fno-delete-null-pointer-checks), so the
    // assumption states that fact, and a match of the Option tests only the
    // tag.  The condition reads a local reference and no member, so a
    // hardened build folds it too.
    template <class T, class... Refused, ::foundation::brand::IsBrand Fresh = CRUCIBLE_FRESH_BRAND>
        requires ::foundation::reflect::OccursIn<T, Ts...> && (sizeof...(Refused) == 0)
    [[nodiscard]] constexpr Option<Ref<T const, ::foundation::brand::undeducible_brand_t<Fresh>>>
    get() const& noexcept {
        constexpr std::size_t index = ::foundation::reflect::index_of_v<T, Ts...>;
        if (index_() != index) return Option<Ref<T const, Fresh>>{none};
        T const& alternative = alternative_<index>();
        [[assume(__builtin_addressof(alternative) != nullptr)]];
        return Option<Ref<T const, Fresh>>::some(OneOfRefDoor::lend_<Fresh>(alternative));
    }
    template <class T, class... Refused>
        requires ::foundation::reflect::OccursIn<T, Ts...>
    void get() && = delete("an alternative of a temporary OneOf dangles at the end of the full expression");
    template <class T, class... Refused>
        requires ::foundation::reflect::OccursIn<T, Ts...>
    void get() const&& = delete("an alternative of a temporary OneOf dangles at the end of the full expression");

    // The total match: the arm at each position takes the alternative at
    // that position, the arm of the active alternative gets its value, and
    // each arm gives the same type.  A call with an arm too many or too few
    // does not compile, so no caller forgets an alternative.  The rvalue form
    // gives up the OneOf, which is often a temporary, so each arm takes its
    // alternative by value.  Each alternative and each arm end in the match or
    // in its full expression, so the result borrows no part of them: such a
    // borrow would dangle (BorrowsNoPart of foundation/core/Choice.h).  A
    // borrow of another object passes.  The conjunction reads the arms with
    // the alternatives only when the counts agree.
    template <class... Arms>
        requires(sizeof...(Arms) == sizeof...(Ts)) && (::foundation::linear::LentCall<Arms, Ts &&> && ...)
             && ArmsHoldNoLinearValue<Arms...>
             && (std::same_as<::foundation::linear::lent_result_t<Arms, Ts &&>,
                              ::foundation::linear::lent_result_t<Arms...[0], Ts...[0] &&>>
                 && ...)
             && (TakesPayloadByValue<Arms, Ts> && ...)
             && BorrowsNoPart<::foundation::linear::lent_result_t<Arms...[0], Ts...[0]&&>, Ts..., Arms...>
    constexpr ::foundation::linear::lent_result_t<Arms...[0], Ts...[0]&&>
    match(Arms&&... arms) && noexcept((::foundation::linear::LentNothrowCall<Arms, Ts&&> && ...)) {
        using Result = ::foundation::linear::lent_result_t<Arms...[0], Ts...[0]&&>;
        return static_cast<OneOf&&>(*this).template moved_from_<0, Result>(static_cast<Arms&&>(arms)...);
    }

    // An arm of the rvalue match that takes its alternative by reference
    // binds to this overload, so the refusal gives its reason.
    template <class... Arms>
        requires(sizeof...(Arms) == sizeof...(Ts))
                 && ArmsHoldNoLinearValue<Arms...> && (::foundation::linear::LentCall<Arms, Ts &&> && ...)
                 && (std::same_as<::foundation::linear::lent_result_t<Arms, Ts &&>,
                                  ::foundation::linear::lent_result_t<Arms...[0], Ts...[0] &&>>
                     && ...)
                 && (!(TakesPayloadByValue<Arms, Ts> && ...))
    void match(Arms&&... arms) && = delete("an arm of the rvalue match takes its alternative by value, so it names no "
                                           "object that the match ends: write the parameter as a value, or name the "
                                           "OneOf and match its borrow");

    // A result of the rvalue match that can borrow a part of an alternative or
    // of an arm binds to this overload, so the refusal gives its reason.
    template <class... Arms>
        requires(sizeof...(Arms) == sizeof...(Ts))
                 && ArmsHoldNoLinearValue<Arms...> && (::foundation::linear::LentCall<Arms, Ts &&> && ...)
                 && (std::same_as<::foundation::linear::lent_result_t<Arms, Ts &&>,
                                  ::foundation::linear::lent_result_t<Arms...[0], Ts...[0] &&>>
                     && ...)
                 && (TakesPayloadByValue<Arms, Ts> && ...)
                 && (!BorrowsNoPart<::foundation::linear::lent_result_t<Arms...[0], Ts...[0] &&>, Ts..., Arms...>)
    void match(Arms&&... arms) && = delete("the result of the rvalue match borrows no part of the payload, because "
                                           "each alternative ends in its arm: give a value with no borrow of an "
                                           "alternative or of a capture of an arm, or name the OneOf and match its "
                                           "borrow");

    // Arms of the rvalue match that hold a linear value by value bind to this
    // overload, so the refusal gives its reason (ArmsHoldNoLinearValue of
    // foundation/core/Choice.h).
    template <class... Arms>
        requires(sizeof...(Arms) == sizeof...(Ts)) && (!ArmsHoldNoLinearValue<Arms...>)
    void match(Arms&&... arms) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // The total match of a borrow: the arm of the active alternative gets its
    // value as a const reference, and the OneOf keeps it.  The parameter of
    // each arm is the alternative at its position or a const reference to
    // it, so no conversion reads an alternative as another type, and arms in
    // the wrong order do not compile.  The arm gate (admit_arm of
    // foundation/core/DoorGates.h) refuses an arm that reaches a writer of a
    // OneOf of this type, and an owning OneOf counts the lend (the lend count
    // in Choice.h).  Each arm stores no
    // borrow of its alternative outside the match (LentArmStoresNoBorrow of
    // Choice.h).
    template <class... Arms>
        requires(sizeof...(Arms) == sizeof...(Ts)) && (::foundation::linear::LentCall<Arms, Ts const&> && ...)
             && ArmsHoldNoLinearValue<Arms...>
             && (std::same_as<::foundation::linear::lent_result_t<Arms, Ts const&>,
                              ::foundation::linear::lent_result_t<Arms...[0], Ts...[0] const&>>
                 && ...)
             && (TakesPayloadByBorrow<Arms, Ts> && ...) && (LentArmStoresNoBorrow<Arms, Ts> && ...)
    [[= ::foundation::linear::borrow_match{}]] constexpr ::foundation::linear::lent_result_t<Arms...[0],
                                                                                             Ts...[0] const&>
        match(Arms&&... arms) const& noexcept((::foundation::linear::LentNothrowCall<Arms, Ts const&> && ...)) {
        (::foundation::core::admit_arm(*this, arms), ...);
        using Result = ::foundation::linear::lent_result_t<Arms...[0], Ts...[0] const&>;
        [[maybe_unused]] auto const lend = slot_.lend_(detail::SumDoor::key());
        return this->template borrowed_from_<0, Result>(static_cast<Arms&&>(arms)...);
    }

    // An arm of the borrow match that takes another type binds to this
    // overload, so the refusal gives its reason.
    template <class... Arms>
        requires(sizeof...(Arms) == sizeof...(Ts))
                 && ArmsHoldNoLinearValue<Arms...> && (::foundation::linear::LentCall<Arms, Ts const&> && ...)
                 && (std::same_as<::foundation::linear::lent_result_t<Arms, Ts const&>,
                                  ::foundation::linear::lent_result_t<Arms...[0], Ts...[0] const&>>
                     && ...)
                 && (!(TakesPayloadByBorrow<Arms, Ts> && ...))
    void match(Arms&&... arms) const& = delete("an arm of the borrow match takes the alternative at its position, as a "
                                               "value or a const reference, so no conversion reads an alternative as "
                                               "another type: write the parameter as that alternative");

    // An arm that stores a borrow of its alternative outside the match binds
    // to this overload, so the refusal gives its reason
    // (LentArmStoresNoBorrow of Choice.h).
    template <class... Arms>
        requires(sizeof...(Arms) == sizeof...(Ts))
                 && ArmsHoldNoLinearValue<Arms...> && (::foundation::linear::LentCall<Arms, Ts const&> && ...)
                 && (std::same_as<::foundation::linear::lent_result_t<Arms, Ts const&>,
                                  ::foundation::linear::lent_result_t<Arms...[0], Ts...[0] const&>>
                     && ...)
                 && (TakesPayloadByBorrow<Arms, Ts> && ...) && (!(LentArmStoresNoBorrow<Arms, Ts> && ...))
    void match(Arms&&... arms) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // Arms of the borrow match that hold a linear value by value bind to this
    // overload, so the refusal gives its reason (ArmsHoldNoLinearValue of
    // foundation/core/Choice.h).  A const rvalue binds to it too.
    template <class... Arms>
        requires(sizeof...(Arms) == sizeof...(Ts)) && (!ArmsHoldNoLinearValue<Arms...>)
    void match(Arms&&... arms) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A const rvalue of a OneOf that the borrow match would take binds to
    // this overload, so an arm cannot give a reference into an object that the
    // full expression ends.  An rvalue that is not const binds to the rvalue
    // match.  The constraint is that of the borrow match, so a call with the
    // wrong arms gets the refusal of its arms.
    template <class... Arms>
        requires(sizeof...(Arms) == sizeof...(Ts))
                 && ArmsHoldNoLinearValue<Arms...> && (::foundation::linear::LentCall<Arms, Ts const&> && ...)
                 && (std::same_as<::foundation::linear::lent_result_t<Arms, Ts const&>,
                                  ::foundation::linear::lent_result_t<Arms...[0], Ts...[0] const&>>
                     && ...)
                 && (TakesPayloadByBorrow<Arms, Ts> && ...)
    void match(Arms&&... arms) const&& = delete("a borrow match of a temporary OneOf gives a reference into an object "
                                                "that the full expression ends: match the rvalue, or name the OneOf");

    // The frame door of the active alternative (foundation/core/Frame.h): the
    // arm of the active alternative gets its RefMut in place, and the door
    // gives the result of the arm.  The arm at each position takes the
    // alternative at that position, and each arm gives the same type.  The
    // OneOf keeps the alternative, and the door writes no byte of the OneOf.
    // The arm gate (admit_arm of foundation/core/DoorGates.h) refuses an arm
    // that reaches a writer of a OneOf of this type, and an owning OneOf
    // counts the lend (the lend count in Choice.h).  A linear alternative has no frame door, because an arm
    // could move it out through the RefMut and leave the OneOf with it.  Each
    // explicit argument goes to the pack of the arms, so no caller names the
    // brand.  The gates come first (DroppableAlternatives and ArmsFrameGates
    // of Choice.h), as in the frame door of an Option.  Complexity: at most
    // one compare of the tag for each alternative.
    template <class... Arms, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires detail::ArmsOfCount<sizeof...(Ts), Arms...> && detail::DroppableAlternatives<Ts...>
              && (LentElement<Ts> && ...)
              && ArmsFrameGates<Arms...> && (::foundation::linear::LentNothrowCall<Arms &&, RefMut<Ts, Fresh>> && ...)
              && (std::same_as<::foundation::linear::lent_result_t<Arms &&, RefMut<Ts, Fresh>>,
                               ::foundation::linear::lent_result_t<Arms...[0] &&, RefMut<Ts...[0], Fresh>>>
                  && ...)
              && FrameResult<::foundation::linear::lent_result_t<Arms...[0]&&, RefMut<Ts...[0], Fresh>>, Fresh>
    [[= ::foundation::linear::borrow_match{}]] constexpr scope_result_t<
        Fresh, ::foundation::linear::lent_result_t<Arms...[0]&&, RefMut<Ts...[0], Fresh>>>
        with_mut(Arms&&... arms) & noexcept {
        (::foundation::core::admit_arm(*this, arms), ...);
        using Result = ::foundation::linear::lent_result_t<Arms...[0]&&, RefMut<Ts...[0], Fresh>>;
        [[maybe_unused]] auto const lend = slot_.lend_(detail::SumDoor::key());
        return this->template written_from_<0, Result, Fresh>(static_cast<Arms&&>(arms)...);
    }

    // Arms that pass the gates and are no arms of the door bind to this
    // overload, so the refusal gives its reason, as for the twin of the gates
    // of Option::with_mut.  The twin states the gates alone, so it reads no
    // call of an arm.
    template <class... Arms, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires detail::ArmsOfCount<sizeof...(Ts), Arms...> && detail::DroppableAlternatives<Ts...>
                  && ArmsFrameGates<Arms...>
    void with_mut(Arms&&... arms) & = delete(CRUCIBLE_SUM_FRAME_ARM_REFUSAL);

    // Arms that hold a linear value by value, and arms that store a borrow
    // outside the frame, bind to these overloads, so each refusal gives its
    // reason (ArmsHoldNoLinearValue and ArmsStoreNoBorrowOutside of
    // foundation/core/Choice.h).  Each states its negated gate first, so it
    // reads no call of an arm.
    template <class... Arms, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires detail::ArmsOfCount<sizeof...(Ts), Arms...> && (!ArmsHoldNoLinearValue<Arms...>)
                  && detail::DroppableAlternatives<Ts...>
    void with_mut(Arms&&... arms) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class... Arms, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires detail::ArmsOfCount<sizeof...(Ts), Arms...> && (!ArmsStoreNoBorrowOutside<Arms...>)
                  && ArmsHoldNoLinearValue<Arms...> && detail::DroppableAlternatives<Ts...>
    void with_mut(Arms&&... arms) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    template <class... Arms>
    void with_mut(Arms&&... arms) && = delete("a frame door of a temporary OneOf writes an alternative that the full "
                                              "expression ends: name the OneOf");

    // Two OneOfs of one type are equal when the same alternative is active
    // in each, with equal values.  The cost is one compare of the tags and
    // the walk of equal_from_.
    [[nodiscard]] friend constexpr bool operator==(OneOf const& left, OneOf const& right) noexcept
        requires(Equatable<Ts> && ...)
    {
        return left.index_() == right.index_() && left.template equal_from_<0>(right);
    }

    // Each other operand, such as a value of an alternative or a OneOf of
    // different types, binds to this overload, so no implicit constructor
    // makes a compare of two types.
    template <class Other>
        requires(!std::same_as<Other, OneOf>)
    friend bool operator==(OneOf const&, Other const&) =
        delete("a OneOf compares only with a OneOf of its own alternatives: test is<T>(), or match");
};

}  // namespace foundation::core
