#pragma once

// The scope of an object that gives one right for each of its slots.
// mint_count_latch, mint_tree_barrier, mint_central_barrier, mint_phaser,
// mint_merge and mint_broadcast share it.
//
// Scope
//   A mint builds its object in its frame, and it gives the body the object
//   and the rights of all its slots, in one list in the order of the slots.
//   No other door makes a right of a slot, so no slot stays without an owner,
//   and no code gets a second right of a slot.
//
//   The object and its rights carry the brand of the call site of the mint
//   (foundation/Brand.h).  The result of the body names no value of that
//   brand, so no right leaves the scope.
//
// Body of a scope
//   The scope runs its body one time.  A closure that holds a linear value, such as an end of
//   an outer channel, moves into the scope, which calls it through call_once
//   (foundation/Linear.h).  So the caller gives it up, and one thread can hold ends of two
//   objects.  Each other body stays with the caller, and the scope calls it as a lent body.  A
//   named body could run again, so it holds no linear value.  No body reaches an outer end by
//   reference.
//
//   A lent body lives to the end of the scope.  A closure with a linear value ends when its call
//   returns, and mint_count_latch waits for its last arrival only after that.  So no thread that
//   arrives later can read a value of that closure.  Each thread door of fixy/os joins its thread
//   in the call or refuses the reference, so only a raw thread can break this.
//
//   An end of an outer object does not come back as the result of an inner scope.  That end
//   holds a borrow of the outer object, and the scope cannot tell it from a borrow of its own
//   frame: FrameResult of foundation/core/Choice.h knows only a Ref, a Link and an ArenaRun as
//   loans of an outer call.  So the inner body closes that end, or gives it to a thread.
//
// Count of the slots
//   An object lives in the frame of the caller of its mint, and it has lines for
//   each slot that its type admits.  So max_slots bounds the slots of each object.
//   With 1024 slots, a tree barrier has 217 KB, a phaser 205 KB and a count latch
//   74 KB.  The build refuses a frame of more than 512 KiB (-Wstack-usage).
//   A merge channel holds its lanes on the heap, so there max_slots bounds only the
//   list of its producers.
//
// End of a right
//   A right is linear and owes a consume (foundation/Linear.h).  Its one
//   consumer gives the EndProof of the right (foundation/EndProof.h).
//   run_beside_rights of fixy/os/ThreadTasks.h asks each thread for that
//   proof, so a body that lets its right end on some path does not compile.
//   The body of a scope takes each right by value.  A body that takes one by a
//   reference to const can only look at it, and no rule would see the loss.  So a
//   mint refuses that body, and also one that takes a right by auto&&.  A latch
//   would wait for the lost arrival for ever.  At a barrier or a phaser nobody waits
//   for a seat that no thread has, but a right that a body cannot consume is always
//   a mistake.  So each mint has the same test.
//   In other code, the rule must-consume counts a right, or the list of the
//   rights, that a path leaves live or that the code discards.  Nothing sees a
//   right that ends in a holder whose own && member returns early, in a member
//   function with an explicit object parameter by value, in a
//   foundation::Locked or in a class with scope_end_door.
//
// Refusal of a mint
//   Each mint has a deleted twin, whose text gives the reasons of a refusal.  The twin asks nothing
//   about the body or the object.  Each overload opens a brand of its own, so such a question would
//   make one more class of the object and compile the body one more time, for each call of the mint.
//   So both fit a right call, and the mint has to win it.  There are two ways:
//     - The mint has each constraint of the twin and more, and the two have the same template
//       parameters.  Then the language takes the mint, when a call deduces or names each parameter
//       that the types of the arguments use.
//     - The shape of mint_merge and of mint_broadcast gives the type of the count, and no call deduces
//       a shape from it.  So their twins take the first argument through a conversion (SecondChoice).
//
// Object of a scope
//   The object states the list of its rights as Rights.  An object with more than
//   one role, such as a merge channel, states a Record with the rights of each
//   role, and the body gets each part as an argument of its own.  A Record asks
//   that its parts are complete.  An object with a right that reads the class of
//   the object states a RightList of the same parts, which asks nothing, so code can
//   name that right before the object.  The scope refuses an object that gives other
//   rights than it states.
//   The object has two public doors that take the ScopeKey: the constructor, with the
//   shape of the object, and rights_of_each_slot, which the scope calls one time.
//   Only the scope makes a key.  So the two doors need no friend, and the door check
//   of foundation/Transfer.h reads them.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/algebra/Graded.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::concurrent::detail::slot_scope {

// The most slots of an object of a scope (the count of the slots).
inline constexpr std::size_t max_slots = 1024;

// A count of slots that an object of a scope admits.
template <std::size_t Slots>
concept SlotCount = (Slots > 0) && (Slots <= max_slots);

// The groups of the slots of an object: the group of each slot, the size of
// each group, and the counts of the slots and of the groups.  The slots of a
// group are contiguous, the first group first.  An object holds it as a const
// member, so no thread writes it after the construction.
template <std::size_t MaxSlots>
class Groups {
public:
    // The groups of the sizes that sizes gives.  Each size is above zero, and
    // the sizes sum to at most MaxSlots.  Complexity: linear in the slots.
    explicit Groups(::foundation::core::View<std::uint32_t const> sizes) noexcept {
        CRUCIBLE_PRE(sizes.size() > 0 && sizes.size() <= MaxSlots);
        for (std::uint32_t const size : sizes) {
            CRUCIBLE_PRE(size > 0 && size <= MaxSlots - slots_);
            group_size_[groups_] = size;
            for (std::uint32_t local = 0; local < size; ++local) {
                slot_group_[slots_ + local] = groups_;
            }
            slots_ += size;
            ++groups_;
        }
    }

    // The group of a slot below the count of the slots, and the size of a
    // group below the count of the groups.
    [[nodiscard]] constexpr std::uint32_t group_of(std::uint32_t slot) const noexcept { return slot_group_[slot]; }
    [[nodiscard]] constexpr std::uint32_t size_of(std::uint32_t group) const noexcept { return group_size_[group]; }
    [[nodiscard]] constexpr std::uint32_t slots() const noexcept { return slots_; }
    [[nodiscard]] constexpr std::uint32_t groups() const noexcept { return groups_; }

private:
    std::uint32_t slot_group_[MaxSlots]{};
    std::uint32_t group_size_[MaxSlots]{};
    std::uint32_t slots_ = 0;
    std::uint32_t groups_ = 0;
};

// The one builder of an object of a scope: each mint of a scope calls it.
class ScopeDoor;

// The key of the two doors of an object that only the scope calls.
using ScopeKey = ::foundation::algebra::grade_key<ScopeDoor>;

// A closure with a linear value that the caller gives up (the body of a scope).  Body is the
// deduced type of a forwarding parameter, so a named body deduces a reference and is none.
template <class Body>
concept GivenUpBody = std::is_class_v<Body> && !std::is_const_v<Body> && ::foundation::linear::is_linear_type(^^Body);

// Such a closure that the scope can call with Given: it reaches no linear value by a reference
// that can consume it, and the call does not throw.  The references come first, because the test
// of a call compiles the body, and an error there would hide the reason.
template <class Body, class... Given>
concept OwnedCall =
    (!::foundation::linear::borrows_linear_to_consume(^^Body))
    && ::foundation::linear::OnceClosure<Body, Given...> && ::foundation::linear::OnceNothrowClosure<Body, Given...>;

// True when the scope can call the body with Given and the call does not throw.
template <class Body, class... Given>
inline constexpr bool is_nothrow_call_v = ::foundation::linear::LentNothrowCall<Body&&, Given...>;
template <GivenUpBody Body, class... Given>
inline constexpr bool is_nothrow_call_v<Body, Given...> = OwnedCall<Body, Given...>;

// The type that this call gives.
template <class Body, class... Given>
struct CallResult final {
    using type = ::foundation::linear::lent_result_t<Body&&, Given...>;
};
template <GivenUpBody Body, class... Given>
struct CallResult<Body, Given...> final {
    using type = ::foundation::linear::once_result_t<Body, Given...>;
};

// The call of a body with an object and the parts of its rights, each one as an argument.
template <class... Parts>
struct PartsCall {
    template <class Body, class Object>
    using result_t = typename CallResult<Body, Object&, Parts...>::type;
    template <class Body, class Object>
    static constexpr bool is_nothrow = is_nothrow_call_v<Body, Object&, Parts...>;

    // True when the body accepts Way as the part at Place, with each other part from the scope.
    template <class Body, class Object, std::size_t Place, class Way, std::size_t... At>
    [[nodiscard]] static consteval bool accepts(std::index_sequence<At...> /*places*/) noexcept {
        return is_nothrow_call_v<Body, Object&, std::conditional_t<At == Place, Way, Parts>...>;
    }
    // True when the body takes the part at Place from the scope (the end of a right).  A body that
    // takes it by value or by an rvalue reference refuses its name and a const one, because a right
    // does not copy.  A reference to const and auto&& accept the name.  The const test comes only
    // after that, because an auto&& body that consumes a const part is an error inside the body.  A
    // class with a second call operator for a name or for a const part is refused too, whichever one
    // the call selects.  A part that copies is no linear right, so it has no test.
    template <class Body, class Object, std::size_t Place, class Part>
    [[nodiscard]] static consteval bool takes_part() noexcept {
        using Places = std::index_sequence_for<Parts...>;
        if constexpr (std::is_copy_constructible_v<Part>) {
            return true;
        } else if constexpr (accepts<Body, Object, Place, Part&>(Places{})) {
            return false;
        } else {
            return !accepts<Body, Object, Place, Part const>(Places{});
        }
    }
    template <class Body, class Object>
    [[nodiscard]] static consteval bool takes_each_part() noexcept {
        return []<std::size_t... At>(std::index_sequence<At...>) {
            return (takes_part<Body, Object, At, Parts>() && ...);
        }(std::index_sequence_for<Parts...>{});
    }
};

// The call of a body with an object and its rights (the object of a scope): the one
// list of its rights, or each part of a Record in the order of the parts.
template <class Rights>
struct BodyCall final : PartsCall<Rights> {};
template <class... Parts>
struct BodyCall<::foundation::core::Record<Parts...>> final : PartsCall<Parts...> {};

// The rights of an object as a list of types (the object of a scope).  The value of
// rights_of_each_slot is the Record of the same parts.
template <class... Parts>
struct RightList final {};
template <class... Parts>
struct BodyCall<RightList<Parts...>> final : PartsCall<Parts...> {};

// The type of the value of rights_of_each_slot: the stated list itself, or the Record of a RightList.
template <class Rights>
struct RightsValue final {
    using type = Rights;
};
template <class... Parts>
struct RightsValue<RightList<Parts...>> final {
    using type = ::foundation::core::Record<Parts...>;
};

// True when an object gives exactly the rights that it states.  Each test of a body reads the stated
// ones.
template <class Object>
concept GivesStatedRights = requires(Object& object, ScopeKey const& key) {
    { object.rights_of_each_slot(key) } -> std::same_as<typename RightsValue<typename Object::Rights>::type>;
};

// A shape whose channel states its facts as a part that holds contents (foundation/alloc/PlaceFacts.h).
// So no scope gives a channel whose contents have no bound.
template <class Shape, class Brand>
concept ShapeStatesPlaces = ::foundation::alloc::StatesPlaces<typename Shape::template channel<Brand>>;

// The first argument of the twin that refuses a call of a mint (the refusal of a mint).  The mint
// takes the argument itself, and the twin takes it through this conversion, so the mint wins each
// call that it fits.
template <class Argument>
struct SecondChoice final {
    constexpr SecondChoice(Argument const& /*argument*/) noexcept {}
};

// What a body of the scope of an object gives.
template <class Body, class Object>
using body_result_t = typename BodyCall<typename Object::Rights>::template result_t<Body, Object>;

// A body of the scope of an object: it takes the object by reference and its
// rights by value, it does not throw, and it stores no borrow outside the call.  Only a
// body that the caller gives up can hold a linear value (the body of a scope).
template <class Body, class Object>
concept ScopeBody = BodyCall<typename Object::Rights>::template is_nothrow<Body, Object>
                 && BodyCall<typename Object::Rights>::template takes_each_part<Body, Object>()
                 && ::foundation::core::StoresNoBorrowOutside<Body>;

// Such a body whose result leaves the scope: void, or a value that holds no
// borrow of the scope and no value of its brand.
template <class Body, class Object>
concept BodyLeavesScope =
    ScopeBody<Body, Object> && ::foundation::core::FrameResult<body_result_t<Body, Object>, typename Object::brand_type>
    && ::foundation::core::ChoicePayload<::foundation::core::body_value_t<body_result_t<Body, Object>>>;

// The result of a mint: the value of its body, or Unit.
template <class Body, class Object>
using scope_value_t = ::foundation::core::scope_result_t<typename Object::brand_type,
                                                         ::foundation::core::body_value_t<body_result_t<Body, Object>>>;

// The end of a scope whose object no thread uses after the body.
struct EndsWithTheBody final {
    template <class Object>
    constexpr void operator()(Object& /*object*/, ScopeKey const& /*key*/) const noexcept {}
};

class ScopeDoor final : ::foundation::NoObject<ScopeDoor> {
    // Calls the body: one time through the once door, or lent (the body of a scope).
    template <class Body, class... Given>
    CRUCIBLE_INLINE static decltype(auto) call_(Body&& body, Given&&... given) noexcept {
        if constexpr (GivenUpBody<Body>) {
            return ::foundation::linear::call_once(static_cast<Body&&>(body), static_cast<Given&&>(given)...);
        } else {
            return ::foundation::linear::call_lent(static_cast<Body&&>(body), static_cast<Given&&>(given)...);
        }
    }

    // The value of the body, or Unit for a body that gives void.
    template <class Value, class Body, class Object, class... Given>
    [[nodiscard]] CRUCIBLE_INLINE static Value value_of_(Body&& body, Object& object, Given&&... given) noexcept {
        if constexpr (std::is_void_v<typename CallResult<Body, Object&, Given&&...>::type>) {
            call_(static_cast<Body&&>(body), object, static_cast<Given&&>(given)...);
            return ::foundation::core::Unit{};
        } else {
            return call_(static_cast<Body&&>(body), object, static_cast<Given&&>(given)...);
        }
    }

    // The same with each part of the Record as an argument of its own (BodyCall).
    template <class Value, class Body, class Object, class... Parts>
    [[nodiscard]] CRUCIBLE_INLINE static Value value_of_(Body&& body, Object& object,
                                                         ::foundation::core::Record<Parts...>&& rights) noexcept {
        auto [... parts] = static_cast<::foundation::core::Record<Parts...>&&>(rights);
        return value_of_<Value>(static_cast<Body&&>(body), object, static_cast<Parts&&>(parts)...);
    }

public:
    // Builds the object from the key and its shape, such as the sizes of its groups,
    // calls the body with it and with its rights, calls at_end with it and with the key,
    // and gives the value of the body.  Only a mint writes an at_end, so the key reaches no
    // code of a caller.  Each call site has its own brand, so it has its own instance, and
    // the inline mark copies no code.
    template <class Object, class Shape, class Body, class AtEnd = EndsWithTheBody>
    [[nodiscard]] CRUCIBLE_INLINE static ::foundation::core::body_value_t<body_result_t<Body, Object>>
    run(Shape const& shape, Body&& body, AtEnd const& at_end = {}) noexcept {
        static_assert(GivesStatedRights<Object>,
                      "rights_of_each_slot gives other rights than the list Rights of the object states, so the scope "
                      "tested the body against a wrong list.  State each right that the function gives, in its order");
        ScopeKey const key{};
        Object object{key, shape};
        using Value = ::foundation::core::body_value_t<body_result_t<Body, Object>>;
        Value value = value_of_<Value>(static_cast<Body&&>(body), object, object.rights_of_each_slot(key));
        ::foundation::linear::call_lent(at_end, object, key);
        return value;
    }
};

}  // namespace fixy::concurrent::detail::slot_scope

// The end of the reason of the deleted twin of a mint whose body does not fit the
// scope.  Each twin puts the name of its mint before it.
#define CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL                                                                              \
    "the body does not fit the scope.  It takes the object by reference and the list of the rights by value, and it " \
    "is noexcept.  It holds no linear value, unless the caller gives the closure up with std::move.  It reaches "     \
    "none by a reference that can consume it, and no capture of it can store a borrow outside the call.  Its result " \
    "holds no right and no borrow, because the object ends with the call"

// What the twin of a channel mint adds to that end, for a shape whose channel states no facts
// (ShapeStatesPlaces).
#define CRUCIBLE_SLOT_SCOPE_FACTS_REFUSAL                                                                           \
    ".  Or the channel of this shape states no bound of its contents, so no sum of the memory of a program counts " \
    "them.  Give the channel value_type and place_facts() with a count of places above zero, and no_loss or "       \
    "drops() when a start can lose a content (StatesPlaces of foundation/alloc/PlaceFacts.h)"
