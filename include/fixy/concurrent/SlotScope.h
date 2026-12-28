#pragma once

// The scope of an object that gives one right for each of its slots.
// mint_count_latch, mint_tree_barrier, mint_central_barrier and mint_phaser
// share it.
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
// Count of the slots
//   The object lives in the frame of the caller of the mint, and it has lines for
//   each slot that its type admits.  So max_slots bounds the slots of each object.
//   With 1024 slots, a tree barrier has 217 KB, a phaser 205 KB and a count latch
//   74 KB.  The build refuses a frame of more than 512 KiB (-Wstack-usage).
//
// End of a right
//   A right is linear and owes a consume (foundation/Linear.h).  Its one
//   consumer gives the EndProof of the right (foundation/EndProof.h).
//   run_beside_rights of fixy/os/ThreadTasks.h asks each thread for that
//   proof, so a body that lets its right end on some path does not compile.
//   In other code, the rule must-consume counts a right, or the list of the
//   rights, that a path leaves live or that the code discards.  Nothing sees a
//   right that ends in a holder whose own && member returns early, in a member
//   function with an explicit object parameter by value, in a
//   foundation::Locked or in a class with scope_end_door.
//
// Object of a scope
//   The object states the list of its rights as Rights.  It has two public
//   doors that take the ScopeKey: the constructor, with the sizes of its
//   groups, and rights_of_each_slot, which the scope calls one time.  Only the
//   scope makes a key.  So the two doors need no friend, and the door check of
//   foundation/Transfer.h reads them.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/algebra/Graded.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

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

// The one builder of an object of a scope: the four mints call it.
class ScopeDoor;

// The key of the two doors of an object that only the scope calls.
using ScopeKey = ::foundation::algebra::grade_key<ScopeDoor>;

// What a body of the scope of an object gives.
template <class Body, class Object>
using body_result_t = ::foundation::linear::lent_result_t<Body&&, Object&, typename Object::Rights>;

// A body of the scope of an object: it takes the object by reference and its
// rights by value, it does not throw, and it passes the gates of a frame
// (FrameGates of foundation/core/DoorGates.h).
template <class Body, class Object>
concept ScopeBody = ::foundation::linear::LentNothrowCall<Body&&, Object&, typename Object::Rights>
                 && ::foundation::core::FrameGates<Body>;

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
    constexpr void operator()(Object& /*object*/) const noexcept {}
};

class ScopeDoor final : ::foundation::NoObject<ScopeDoor> {
public:
    // Builds the object, calls the body with it and with its rights, calls
    // at_end with it, and gives the value of the body.  Each call site has its
    // own brand, so it has its own instance, and the inline mark copies no code.
    template <class Object, class Body, class AtEnd = EndsWithTheBody>
    [[nodiscard]] CRUCIBLE_INLINE static ::foundation::core::body_value_t<body_result_t<Body, Object>>
    run(::foundation::core::View<std::uint32_t const> group_sizes, Body&& body, AtEnd const& at_end = {}) noexcept {
        ScopeKey const key{};
        Object object{key, group_sizes};
        if constexpr (std::is_void_v<body_result_t<Body, Object>>) {
            ::foundation::linear::call_lent(static_cast<Body&&>(body), object, object.rights_of_each_slot(key));
            ::foundation::linear::call_lent(at_end, object);
            return ::foundation::core::Unit{};
        } else {
            ::foundation::core::body_value_t<body_result_t<Body, Object>> value =
                ::foundation::linear::call_lent(static_cast<Body&&>(body), object, object.rights_of_each_slot(key));
            ::foundation::linear::call_lent(at_end, object);
            return value;
        }
    }
};

}  // namespace fixy::concurrent::detail::slot_scope

// The end of the reason of the deleted twin of a mint whose body does not fit the
// scope.  Each twin puts the name of its mint before it.
#define CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL                                                                              \
    "the body does not fit the scope.  It takes the object by reference and the list of the rights by value, and it " \
    "is noexcept.  It holds no linear value, and no capture of it can store a borrow outside the call.  Its result "  \
    "holds no right and no borrow, because the object ends with the call"
