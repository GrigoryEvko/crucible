#pragma once

// Bounded ring buffer that keeps the last N elements, evicting the oldest on
// overflow, and reads most recent first.
//
// The fill count is a separate saturating counter rather than
// min(cursor.raw(), N).  The cursor is free-running and wraps at 2^bits, so
// once it laps, `raw < N` becomes true again and a derived size would
// under-report a full ring.
//
// Slots
//   A slot is an Index<N> into the storage.  The next claim writes
//   next_slot(), and slot_back(back) names the slot of the element that the
//   claim before the last back claims wrote: slot_back(index<0>()) is the
//   newest element.  A slot of a position at or past size() holds a stale or
//   default element.  The mask keeps each slot inside the storage, so that
//   bound is a bound of logic and not of safety.
//
// Element
//   Each claim of a full ring ends or replaces the element of its slot, so a
//   ring holds only an element that a holder can drop (DroppablePayload of
//   foundation/core/Choice.h).  A claim of a ring of linear elements would end
//   an older one with no consume.
//
// Doors
//   The ring gives no reference to an element out.  A body borrows one
//   element for the time of a call, and its result holds no borrow:
//     with_slot(slot, body)        the element of a slot, to read, and in a
//                                  held ring also to write
//     with_claim(body)             of a held ring: the slot of the next claim,
//                                  with its old element, to write
//     with_fresh_claim(body)       of a held ring: the slot of the next claim,
//                                  with a new value-initialized element in it
//   A later claim reuses each slot, so a reference that left a door would name
//   a later element.
//
// Value doors
//   A ring of Unkeyed, the default, is the plain ring.  It lends no element
//   that a body writes, because another name of the ring, such as a capture,
//   a helper or a Ref, could claim the same slot and end the element while the
//   body holds it.  It writes through value doors:
//     push(value)         the slot of the next claim becomes value
//     push_new(value)     value takes the place of the element of the slot of
//                         the next claim, also for an element with no
//                         assignment whose move and end are trivial
//     update(slot, body)  body changes a copy of the element of a slot, and
//                         the door then puts the copy in its place (the update
//                         door of a FixedArray, foundation/core/Array.h)
//     pass_slot()         claims a slot and keeps its element
//   No body of a caller runs while one of them writes the storage.
//
// Holder
//   A ring of a brand is a held ring: it is the holder of its own storage and
//   of the one key of its frames (the holder key of
//   foundation/core/KeyedMint.h), as a holder Keyed of foundation/core/Keyed.h
//   is.  A local held ring comes from mint_keyed(cyclic_buffer_owner<T, N>),
//   with the fresh brand of its call, and a member names a brand of its class.
//   The key has the brand of a private member class, and no door takes a key.
//   Each door that takes a body refuses a body that reaches the ring, also
//   through a reference to const or a member of a captured object.  So no
//   code inside a body opens a second door of the ring: not a nested door,
//   not a helper, and not a Ref of the ring.  A held ring does not copy and
//   does not move, so a body finds no second name of its storage.  It writes
//   through push and pass_slot too, and no body is open while they write.

#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace fixy {

// The body of a door of a ring of Unkeyed: it takes the element, its result
// holds no borrow, and it passes the gates of a body (FrameGates of
// foundation/core/DoorGates.h): it holds no linear value by value, and it
// stores no borrow of the element outside the door.  A later claim reuses
// each slot, so a borrow that a body kept would name a later element.
template <class Body, class Element>
concept CyclicBody = ::foundation::core::LentElement<Element> && ::foundation::linear::LentCall<Body&&, Element&>
                  && ::foundation::core::HoldsNoBorrow<::foundation::linear::lent_result_t<Body&&, Element&>>
                  && ::foundation::core::FrameGates<Body>;

// A body of a door of a ring of Unkeyed that holds a linear value by value
// (LinearBody of foundation/core/DoorGates.h): the linear twin of the door
// binds to it.  The test reads no call, as the twin of call_lent does.  The
// lent call test of each other twin refuses a linear body, so the twins stay
// disjoint.
template <class Body, class Element>
concept CyclicLinearBody = ::foundation::core::LinearBody<Body>;

// A body of a door of a ring of Unkeyed whose result holds no borrow, that
// holds no linear value and that stores a borrow of the element outside the
// door (StoringBody of foundation/core/DoorGates.h): the store twin of the
// door binds to it.  The twin reads the capture facts before the call, so it
// reads no call of an admitted body.
template <class Body, class Element>
concept CyclicStoringBody =
    ::foundation::core::StoringElementOf<Body, Element> && ::foundation::linear::LentCall<Body&&, Element&>
    && ::foundation::core::HoldsNoBorrow<::foundation::linear::lent_result_t<Body&&, Element&>>;

// A body that takes its element to write it, and no const element: the refused
// twin of the slot door of a ring of Unkeyed binds to it.
template <class Body, class Element>
concept CyclicWritingBody =
    ::foundation::linear::LentCall<Body&&, Element&> && !::foundation::linear::LentCall<Body&&, Element const&>;

// A body of a door of a ring whose result holds a borrow: the refused twin of
// the door binds to it.
template <class Body, class Element>
concept CyclicBorrowGivingBody =
    ::foundation::linear::LentCall<Body&&, Element&>
    && !::foundation::core::HoldsNoBorrow<::foundation::linear::lent_result_t<Body&&, Element&>>;

// A body of a door of a held ring that reaches the key of the ring, so the
// ring or an object that holds it: the refused twin of the door binds to it,
// also when the body holds a linear value.  The test reads no call, as the
// twin of call_lent does.
template <class Body, class Element, class KeyBrand>
concept CyclicKeyReachingBody = !::foundation::core::ReachesNoLoanKey<Body, KeyBrand>;

// The body of a fresh claim of a held ring: an element that starts with no
// throw, and a body of a keyed element door.
template <class Body, class Element, class KeyBrand>
concept CyclicFreshBody =
    std::is_nothrow_default_constructible_v<Element> && ::foundation::core::KeyedElementBody<Body, Element, KeyBrand>;

// The ring (the definition below).  CyclicBufferFrameKeyDoor names it as a
// friend, so this declaration stands before the door.  The definition of the
// ring gives the default argument of its brand.
template <typename T, std::size_t N, ::foundation::brand::IsBrand HolderBrand>
    requires(N > 0 && (N & (N - 1)) == 0) && ::foundation::core::DroppablePayload<T>
class CyclicBuffer;

namespace detail {

// True when a held ring takes the element: the element reaches no erased
// object, as the element of a holder Keyed does not (the erased object of
// foundation/core/Frame.h).  A plain ring asks nothing, so its element costs
// no walk.
template <bool IsHeld, class T>
inline constexpr bool is_held_ring_element_ = true;
template <class T>
inline constexpr bool is_held_ring_element_<true, T> = ::foundation::core::ReachesNoErasedObject<T>;

}  // namespace detail

}  // namespace fixy

namespace foundation::core {

// The door of a CyclicBuffer to the key of the frame doors (the doors of the
// owners above foundation/core/Frame.h).  Its one member is private, and
// CyclicBuffer of fixy/CyclicBuffer.h is its friend.  The invariant: a ring
// reads the run of the FixedArray of its own storage only to write the slot of
// a door of the ring.  A home owner row of utils/rule-table.txt keeps this
// definition in this header.
class CyclicBufferFrameKeyDoor final : ::foundation::NoObject<CyclicBufferFrameKeyDoor> {
    template <typename T, std::size_t N, ::foundation::brand::IsBrand HolderBrand>
        requires(N > 0 && (N & (N - 1)) == 0) && ::foundation::core::DroppablePayload<T>
    friend class ::fixy::CyclicBuffer;

    // The key of the frame doors, for the storage of a ring.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

}  // namespace foundation::core

namespace fixy {

// The brand parameter has the name HolderBrand, and not the name Brand of Keyed,
// because its default Unkeyed is the plain ring and no erased identity.
template <typename T, std::size_t N, ::foundation::brand::IsBrand HolderBrand = ::foundation::core::Unkeyed>
    requires(N > 0 && (N & (N - 1)) == 0) && ::foundation::core::DroppablePayload<T>
class [[nodiscard]][[= ::foundation::core::loan_key_mark_when<::foundation::core::IsKeyBrand<HolderBrand>>]]
    CyclicBuffer {
public:
    using value_type = T;
    using size_type = std::size_t;

    static constexpr size_type capacity = N;

    static constexpr ::foundation::core::TextView wrapper_kind() noexcept {
        return ::foundation::core::TextView{"structural::CyclicBuffer"};
    }

private:
    static constexpr bool is_held_ = ::foundation::core::IsKeyBrand<HolderBrand>;

    static_assert(detail::is_held_ring_element_<is_held_, T>, CRUCIBLE_ERASED_ELEMENT_REFUSAL);

    // The brand of the key of a held ring (the holder key of
    // foundation/core/KeyedMint.h).  It is private, so no code outside the
    // ring names the type of the key.
    using key_brand = typename ::foundation::core::HolderKey<CyclicBuffer>::brand;

    // The slot of a masked cursor.  The mask of the cursor keeps it below N,
    // so the optimizer removes the check.
    [[nodiscard]] static constexpr Index<N> prove_slot_(size_type masked) noexcept {
        return Index<N>::check(masked).expect("a masked cursor of a CyclicBuffer is below its capacity");
    }

    FixedArray<T, N> storage_{};
    Cyclic<std::size_t, N> cursor_{};
    BoundedMonotonic<std::size_t, N> count_ = mint_bounded_monotonic<std::size_t, N>(std::size_t{0});
    // The one key of a held ring (the holder key), and nothing for a plain
    // ring.  It is empty, so it takes no byte.  It does not copy and does not
    // move, so a held ring does neither.
    [[no_unique_address]] std::conditional_t<is_held_, ::foundation::core::HolderKey<CyclicBuffer>,
                                             ::foundation::core::Unit> key_{};

    // The slot at a proven index, for a write.  The ring reaches its own
    // storage through the keyed run of a frame, because a FixedArray gives a
    // View that writes only through a frame.
    [[nodiscard]] constexpr T& slot_at_(Index<N> slot) noexcept {
        return frame_run_(::foundation::core::CyclicBufferFrameKeyDoor::key_(), storage_).at(slot);
    }

    // Claims the slot of the next claim and gives it.  The order is bind at
    // the current index, then advance.  The fill guard is load-bearing, not
    // defensive: bump() does not saturate, and its precondition is that the
    // count is below the bound.
    [[nodiscard]] constexpr Index<N> claim_slot_() noexcept {
        Index<N> const slot = prove_slot_(cursor_.index());
        cursor_.advance();
        if (count_.get() < N) count_.bump();
        return slot;
    }

    // Claims the slot of the next claim of a held ring and starts a
    // value-initialized element in it.  The claim ends the old element and
    // starts the new one in the same storage, so a ring of elements that refuse
    // an assignment, such as an element with a counter that only goes up,
    // recycles its slots.  Value initialization zeroes an element with no
    // user-provided default constructor first, so each padding byte of such an
    // element is zero.
    //
    // The end and the start of an element can be code that reaches the ring
    // through a second name.  No body of a door of a held ring reaches the ring,
    // and a held ring does not copy, so that code finds no open door of the
    // ring.  An element that is trivially copyable starts in a local object,
    // whose bytes go into the slot.  The local ends in this call, so the slot is
    // the one holder of the element, and the element can hold an address or a
    // byte with no name.
    [[nodiscard]] T& fresh_slot_() noexcept {
        T* const slot = __builtin_addressof(slot_at_(claim_slot_()));
        if constexpr (std::is_trivially_copyable_v<T>) {
            T const fresh = T();
            __builtin_memcpy(static_cast<void*>(slot), static_cast<void const*>(__builtin_addressof(fresh)), sizeof(T));
            return *__builtin_launder(slot);
        } else {
            slot->~T();
            return *::new(static_cast<void*>(slot)) T();
        }
    }

public:
    constexpr CyclicBuffer() = default;

    // A plain ring copies and moves.  A copy only reads the elements of the
    // source.  A held ring holds its key (the holder key), so its copy and its
    // move are deleted: a body of a frame of the ring could reach a second
    // name of it, and a move out of that name would end the element that the
    // body holds.  The counter of the fill refuses each assignment of a ring.
    constexpr CyclicBuffer(CyclicBuffer const&) = default;
    constexpr CyclicBuffer(CyclicBuffer&&) = default;
    constexpr CyclicBuffer& operator=(CyclicBuffer const&) = default;
    constexpr CyclicBuffer& operator=(CyclicBuffer&&) = default;
    ~CyclicBuffer() = default;

    [[nodiscard]] constexpr size_type size() const noexcept { return count_.get(); }
    [[nodiscard]] constexpr bool empty() const noexcept { return count_.get() == 0; }
    [[nodiscard]] constexpr bool full() const noexcept { return count_.get() == N; }

    // A copy, so no reference into the ring leaves it.  The cursor is one
    // word and trivially copyable, so the copy costs nothing.
    [[nodiscard]] constexpr Cyclic<std::size_t, N> cursor() const noexcept { return cursor_; }

    // The slot of the next claim, and the slot of the element back places
    // before the newest (the slots).
    [[nodiscard]] constexpr Index<N> next_slot() const noexcept { return prove_slot_(cursor_.index()); }
    [[nodiscard]] constexpr Index<N> slot_back(Index<N> back) const noexcept {
        return prove_slot_(cursor_.index_back(back.raw()));
    }

    // The slot of the next claim becomes value.  The claim comes first, and
    // the assignment runs on a live element of the inline storage.  Code of
    // the element that reaches the ring in the assignment finds each element
    // live, and a nested push claims the next slot and assigns a live element.
    // So push needs no guard and asks no AssignRunsCode (the code of an element
    // of foundation/core/Owner.h).  Complexity: O(1).
    constexpr void push(T const& value) noexcept(std::is_nothrow_copy_assignable_v<T>)
        requires std::is_copy_assignable_v<T>
    {
        slot_at_(claim_slot_()) = value;
    }

    constexpr void push(T&& value) noexcept(std::is_nothrow_move_assignable_v<T>)
        requires std::is_move_assignable_v<T>
    {
        slot_at_(claim_slot_()) = std::move(value);
    }

    // Claims the slot of the next claim and keeps its element, which then
    // reads as the newest.  The call writes no element.
    constexpr void pass_slot() noexcept { static_cast<void>(claim_slot_()); }

    // Doors of a ring of Unkeyed (the value doors)

    // The read of the element of a slot: body gets it as const, in place.
    // Complexity: O(1), and the cost of body.
    template <class Body>
        requires(!is_held_) && CyclicBody<Body, T const>
    [[= ::foundation::linear::borrow_match{}]] constexpr auto with_slot(Index<N> slot, Body&& body) const& noexcept {
        return ::foundation::core::call_arm(*this, static_cast<Body&&>(body), storage_.at(slot));
    }

    // Claims the slot of the next claim, and puts value in the place of its
    // element.  An element with a nothrow assignment takes it, so the slot holds
    // a live element at each step.  An element that refuses an assignment, such
    // as one with a counter that only goes up, ends, and the new element starts
    // in its place.  The end and the move of such an element are trivial
    // (PutBackElement).  So no code of an element, which could read the ring by
    // a second name, runs while the slot holds no element.  Complexity: O(1).
    constexpr void push_new(T&& value) & noexcept
        requires(!is_held_) && ::foundation::core::PutBackElement<T>
    {
        T* const slot = __builtin_addressof(slot_at_(claim_slot_()));
        if constexpr (std::is_nothrow_move_assignable_v<T>) {
            *slot = std::move(value);
        } else {
            slot->~T();
            ::new(static_cast<void*>(slot)) T(std::move(value));
        }
    }

    // Body changes a copy of the element of a slot, and the door then puts the
    // copy in the place of the element and gives the result of body.  No
    // reference of the door names the storage of the ring while body runs.
    // Complexity: O(1), and the cost of body, of one copy and of one move.
    template <class Body>
        requires(!is_held_) && ::foundation::core::UpdatableElement<T> && CyclicBody<Body, T>
    [[= ::foundation::linear::borrow_match{}]] constexpr auto update(Index<N> slot, Body&& body) & noexcept {
        ::foundation::core::admit_arm(*this, body);
        ::foundation::linear::lend_kept(body);
        return storage_.update(slot, static_cast<Body&&>(body));
    }

    // Doors of a held ring (the holder)

    // The claim door: body gets the element of the slot of the next claim in
    // place, as T&, and the door gives the result of body.  Complexity: O(1),
    // and the cost of body.
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedElementBody<Body, T, key_brand>
              && ::foundation::core::ReachesNoErasedObject<Body>
    constexpr auto with_claim(Body&& body) & noexcept {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), slot_at_(claim_slot_()));
    }

    // The fresh claim door: body gets a new value-initialized element in the
    // slot of the next claim, in place (fresh_slot_).  Complexity: O(1), and
    // the cost of body.
    template <class Body>
        requires is_held_ && CyclicFreshBody<Body, T, key_brand> && ::foundation::core::ReachesNoErasedObject<Body>
    auto with_fresh_claim(Body&& body) & noexcept {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), fresh_slot_());
    }

    // The slot door: body gets the element of a slot in place, as T&.
    // Complexity: O(1), and the cost of body.
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedElementBody<Body, T, key_brand>
              && ::foundation::core::ReachesNoErasedObject<Body>
    constexpr auto with_slot(Index<N> slot, Body&& body) & noexcept {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), slot_at_(slot));
    }

    // The read of the element of a slot of a const held ring: body gets it as
    // const, in place.  No code of the body, which reaches no key of the ring,
    // claims a slot.  Complexity: O(1), and the cost of body.
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedElementBody<Body, T const, key_brand>
              && ::foundation::core::ReachesNoErasedObject<Body>
    constexpr auto with_slot(Index<N> slot, Body&& body) const& noexcept {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), storage_.at(slot));
    }

    // A door of a ring of Unkeyed that lends an element that a body writes
    // binds to these overloads, so the refusal gives its reason (the value
    // doors).  The two claim doors do not exist on such a ring, so their twins
    // test no call and refuse each body.
    template <class Body>
        requires(!is_held_)
    void with_claim(Body&& body) & = delete(
        "a CyclicBuffer with no brand lends no slot that a body writes, because another name of the ring could claim "
        "the same slot: call push, push_new or update(slot, body), or make the ring with mint_keyed and call "
        "with_claim(body)");
    template <class Body>
        requires(!is_held_)
    void with_fresh_claim(Body&& body) & = delete(
        "a CyclicBuffer with no brand lends no slot that a body writes, because another name of the ring could claim "
        "the same slot: call push, push_new or update(slot, body), or make the ring with mint_keyed and call "
        "with_fresh_claim(body)");
    template <class Body>
        requires(!is_held_) && CyclicWritingBody<Body, T>
    void with_slot(Index<N> slot, Body&& body) & = delete(
        "a CyclicBuffer with no brand lends no slot that a body writes, because another name of the ring could claim "
        "the same slot: call push, push_new or update(slot, body), or make the ring with mint_keyed and call "
        "with_slot(slot, body)");

    // An update of an element that does not copy, or that can throw at a copy
    // or a move, binds to this overload.  An update of an element with no
    // nothrow assignment whose move or end is code binds to the next one, and
    // a push_new of an element that can throw at a move to the one after it.
    // So each refusal gives its reason.
    template <class Body>
        requires(!is_held_) && (!::foundation::core::CopiedOutElement<T>) && ::foundation::linear::LentCall<Body&&, T&>
    void update(Index<N> slot, Body&& body) & = delete(
        "update gives the body a copy of the element and moves the copy back, so the element copies and moves with no "
        "throw: start a new element with push_new, or make the ring with mint_keyed and call with_slot(slot, body)");
    template <class Body>
        requires(!is_held_) && ::foundation::core::CopiedOutElement<T> && (!::foundation::core::PutBackElement<T>)
                 && ::foundation::linear::LentCall<Body&&, T&>
    void update(Index<N> slot, Body&& body) & = delete(
        "update of an element with no nothrow assignment ends the element in its slot and starts the copy there, so "
        "the move and the end of the element run no code: give the element a nothrow assignment, or make the ring with "
        "mint_keyed and call with_slot(slot, body)");
    void push_new(T&& value) & noexcept
        requires(!is_held_) && (!::foundation::core::PutBackElement<T>)
    = delete("push_new of an element with no nothrow assignment ends the old element and starts the new one in its "
             "slot, so the move and the end of the element run no code: give the element a nothrow assignment, or "
             "make the ring with mint_keyed and call with_fresh_claim(body)");

    // A body of a door of a held ring that reaches the ring binds to these
    // overloads, so the refusal gives its reason.
    template <class Body>
        requires is_held_ && CyclicKeyReachingBody<Body, T, key_brand>
    void with_claim(Body&& body) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && std::is_nothrow_default_constructible_v<T> && CyclicKeyReachingBody<Body, T, key_brand>
    void with_fresh_claim(Body&& body) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && CyclicKeyReachingBody<Body, T, key_brand>
    void with_slot(Index<N> slot, Body&& body) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && CyclicKeyReachingBody<Body, T const, key_brand>
    void with_slot(Index<N> slot, Body&& body) const& = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);

    // A body of a door of a held ring that reaches an erased object binds to
    // these overloads.  The constraint of each names the gate of its door, so
    // it binds only to a body that the other gates admit.
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedElementBody<Body, T, key_brand>
                  && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_claim(Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && CyclicFreshBody<Body, T, key_brand> && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_fresh_claim(Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedElementBody<Body, T, key_brand>
                  && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_slot(Index<N> slot, Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedElementBody<Body, T const, key_brand>
                  && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_slot(Index<N> slot, Body&& body) const& = delete(CRUCIBLE_ERASED_BODY_REFUSAL);

    // A body that holds a linear value by value binds to these overloads, so
    // the refusal gives its reason.
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedLinearElementBody<Body, T const, key_brand>
    void with_slot(Index<N> slot, Body&& body) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires(!is_held_) && CyclicLinearBody<Body, T const>
    void with_slot(Index<N> slot, Body&& body) const& = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires(!is_held_) && CyclicLinearBody<Body, T>
    void update(Index<N> slot, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A body that stores a borrow of its element outside the door binds to
    // these overloads, so the refusal gives its reason (CyclicStoringBody).
    template <class Body>
        requires(!is_held_) && CyclicStoringBody<Body, T const>
    void with_slot(Index<N> slot, Body&& body) const& = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires(!is_held_) && CyclicStoringBody<Body, T>
    void update(Index<N> slot, Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedLinearElementBody<Body, T, key_brand>
    void with_claim(Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedLinearElementBody<Body, T, key_brand>
    void with_fresh_claim(Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Body>
        requires is_held_ && ::foundation::core::KeyedLinearElementBody<Body, T, key_brand>
    void with_slot(Index<N> slot, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A body whose result holds a borrow binds to these overloads, so the
    // refusal gives its reason.
    template <class Body>
        requires(!is_held_) && CyclicBorrowGivingBody<Body, T>
    void update(Index<N> slot, Body&& body) & =
        delete("a later claim reuses each slot of a CyclicBuffer, so the result of a door holds no reference and no "
               "address: give a plain value");
    template <class Body>
        requires is_held_ && CyclicBorrowGivingBody<Body, T>
    void with_claim(Body&& body) & =
        delete("a later claim reuses each slot of a CyclicBuffer, so the result of a door holds no reference and no "
               "address: give a plain value");

    template <class Body>
    void with_slot(Index<N> slot, Body&& body) && =
        delete("a door of a temporary CyclicBuffer lends an element that the full expression ends");
    template <class Body>
    void with_slot(Index<N> slot, Body&& body) const&& =
        delete("a door of a temporary CyclicBuffer lends an element that the full expression ends");
};

// The maker of a held CyclicBuffer of N value-initialized elements, for the
// mint of a holder of its own key of foundation/core/KeyedMint.h (the
// holder): auto ring = mint_keyed(cyclic_buffer_owner<T, N>).  The maker takes
// the proof of the brand of the mint, so it builds a ring only inside a mint.
// Complexity: O(N) for the value-initialization.
template <class T, std::size_t N>
    requires(N > 0 && (N & (N - 1)) == 0) && ::foundation::core::DroppablePayload<T>
struct CyclicBufferOwner final {
    template <::foundation::core::IsKeyBrand Brand>
        requires std::is_nothrow_default_constructible_v<T>
    [[nodiscard]] constexpr CyclicBuffer<T, N, Brand>
    operator()(::foundation::core::MintedBrand<Brand> /*proof*/) const noexcept {
        return CyclicBuffer<T, N, Brand>{};
    }
};

template <class T, std::size_t N>
    requires(N > 0 && (N & (N - 1)) == 0) && ::foundation::core::DroppablePayload<T>
inline constexpr CyclicBufferOwner<T, N> cyclic_buffer_owner{};

}  // namespace fixy
