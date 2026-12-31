#pragma once

// The holder of the laps of N sealed objects.
//
//   LapSealed<T, N> laps{};
//                       N slots, each with the Sealed<T> of a
//                       value-initialized T (foundation/core/Sealed.h)
//   laps.with_next_lap(slot, build, body, arguments...)
//                       ends the Sealed of the slot, builds the next Sealed in
//                       its storage from build, and gives body the Ref of the
//                       new Sealed and the arguments.  The door gives the
//                       result of body
//   laps.copy_run(start, out)
//                       copies the objects of out.size() slots from the slot
//                       start into out
//   laps.copy_at(slot)  the copy of the object of one slot
//   laps.prefetch_slot<Access, Locality>(slot)
//                       asks the cache for the line of a slot
//
// Lap
//   A slot holds one Sealed<T> at a time, and each Sealed is const from its
//   start to its end.  The door of the next lap ends the Sealed of a slot and
//   starts the next Sealed in the same storage, so one slot holds one object
//   for each lap.  The build gives the object as a prvalue, so the object
//   starts in the storage of the slot, with no copy and no move (the build
//   constructor of a Sealed).  The end and the start of an object stay in the
//   door of this header.
//
//   The storage of the slots is a FixedArray that is not const, and each Sealed
//   is a member of a slot.  So no Sealed is a const complete object or a
//   potentially-overlapping subobject, and the new Sealed replaces the old one
//   transparently ([basic.life]).  An access through the array after the door
//   names the new object.
//
// Holder and key
//   The holder keeps the one key of its frames (the holder key of
//   foundation/core/KeyedMint.h), as a held CyclicBuffer of
//   fixy/CyclicBuffer.h does.  The door refuses a body, a build and an
//   argument that reach the holder, also through a reference to const or a
//   member of a captured object.  The door holds the key for the time of the
//   body, and the key comes back to the holder only when the body returns.
//   So no code ends a lap while the door lends the Ref of that lap: a second
//   lap of a slot needs the holder, and no code in the body reaches it.  A
//   holder does not copy and does not move, so a body finds no second name of
//   its storage.
//
// Borrow of a lap
//   The door gives the Ref only to the body, through call_lent of
//   foundation/Linear.h.  The body holds no linear value by value, it stores
//   no borrow outside the door (FrameGates of foundation/core/DoorGates.h),
//   and its result borrows only from calls.  So the Ref of a lap does not outlive
//   the lap.
//
// Readers
//   copy_run and copy_at copy objects out of the slots, and they lend no Ref.  A
//   holder that two threads use, such as the ring of crucible/TraceRing.h,
//   orders each lap of a slot before each copy of that slot by its own
//   protocol: the writer starts a lap only in a slot that the reader released,
//   and the reader copies a slot only after the acquire of its publish.
//
// Complexity: the door of the next lap is O(1), and the cost of build and of
// body.  copy_run is O(out.size()).

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/Sealed.h>

#include <cstddef>
#include <new>
#include <type_traits>

namespace foundation::core {

// An object that a holder of laps takes: an object that a Sealed holds.  The
// constructor of a holder also asks that the object starts with no throw and
// no argument, so each slot holds a first object.  The class does not ask it,
// so a class can hold a holder of its own nested type, whose default member
// initializers the compiler reads only at the end of the class.
template <class T>
concept LapObject = SealableObject<T>;

// The count of the slots of a holder of laps: at least one, and a count that
// an index of a FixedArray takes.
template <std::size_t N>
concept LapSlotCount = N > 0 && IndexCount<N>;

// The holder (the definition below).  LapSealedFrameKeyDoor names it as a
// friend, so this declaration stands before the door.
template <LapObject T, std::size_t N>
    requires LapSlotCount<N>
class LapSealed;

// The door of a holder of laps to the key of the frame doors (the doors of
// the owners above foundation/core/Frame.h).  Its one member is private, and
// LapSealed is its friend.  The invariant: a holder reads the slot of its own
// FixedArray with the key only to end the Sealed of the slot and to start the
// next one there, in the door of the next lap.  A home owner row of
// utils/rule-table.txt keeps this definition in this header.
class LapSealedFrameKeyDoor final : ::foundation::NoObject<LapSealedFrameKeyDoor> {
    template <LapObject T, std::size_t N>
        requires LapSlotCount<N>
    friend class LapSealed;

    // The key of the frame doors, for the slots of a holder.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

// The Ref that the door of the next lap gives its body.  It has the erased
// identity, because the trust ladder of crucible/ValidatedOp.h takes the
// Ref of a sealed entry of each source with one type.
template <class T>
using LapRef = Ref<Sealed<T> const, ::foundation::brand::DefaultBrand>;

// A body of the door of the next lap: it takes the Ref of the lap and the
// arguments, with no throw.  The door lends it through call_lent, so it holds
// no linear value.
template <class Body, class T, class... Arguments>
concept LapCallable = ::foundation::linear::LentNothrowCall<Body&&, LapRef<T>, Arguments&...>;

// The result of a body of the door of the next lap.
template <class Body, class T, class... Arguments>
using lap_result_t = ::foundation::linear::lent_result_t<Body&&, LapRef<T>, Arguments&...>;

// The result of a body leaves the door: it is void, or it borrows only from calls.
template <class Body, class T, class... Arguments>
concept LapResultLeaves =
    std::is_void_v<lap_result_t<Body, T, Arguments...>> || BorrowsOnlyFromCalls<lap_result_t<Body, T, Arguments...>>;

// The body, the build and each argument reach no key of the brand of a holder.
template <class Brand, class Body, class Build, class... Arguments>
concept LapReachesNoKey =
    ReachesNoLoanKey<Body, Brand> && ReachesNoLoanKey<Build, Brand> && (ReachesNoLoanKey<Arguments, Brand> && ...);

// The body, the build and each argument reach no erased object, such as a
// CallRef, through which the gate of the key cannot read.
template <class Body, class Build, class... Arguments>
concept LapReachesNoErasedObject =
    ReachesNoErasedObject<Body> && ReachesNoErasedObject<Build> && (ReachesNoErasedObject<Arguments> && ...);

// A call of the door of the next lap that the door takes: the build gives the
// object, the body takes the Ref and the arguments, the three reach no key of
// the holder and no erased object, the body passes the gates of a frame body,
// and its result leaves the door.
template <class Brand, class T, class Build, class Body, class... Arguments>
concept LapCall =
    SealedBuild<Build, T> && LapCallable<Body, T, Arguments...> && LapReachesNoKey<Brand, Body, Build, Arguments...>
    && LapReachesNoErasedObject<Body, Build, Arguments...> && FrameGates<Body>
    && LapResultLeaves<Body, T, Arguments...>;

// The calls that a twin of the door refuses.  The twins are disjoint, so each
// refusal gives one reason.  The twins of a reach and the linear twin test no
// call, as the twin of call_lent does, because the call test refuses a linear
// body.  The twins of the gates take a call whose build and body have the
// shape of the door.
template <class T, class Build, class Body, class... Arguments>
concept LapShapedCall = SealedBuild<Build, T> && LapCallable<Body, T, Arguments...>;

// The body, the build or an argument reaches the holder.
template <class Brand, class T, class Build, class Body, class... Arguments>
concept LapKeyReachingCall = !LapReachesNoKey<Brand, Body, Build, Arguments...>;

// The three reach no key, and one of them reaches an erased object.
template <class Brand, class T, class Build, class Body, class... Arguments>
concept LapErasedCall =
    LapReachesNoKey<Brand, Body, Build, Arguments...> && (!LapReachesNoErasedObject<Body, Build, Arguments...>);

// The three reach no key and no erased object: the base of the linear twin.
template <class Brand, class Build, class Body, class... Arguments>
concept LapClearReach =
    LapReachesNoKey<Brand, Body, Build, Arguments...> && LapReachesNoErasedObject<Body, Build, Arguments...>;

// A clear reach of a call with the shape of the door: the base of the twins
// of the gates.
template <class Brand, class T, class Build, class Body, class... Arguments>
concept LapClearCall = LapShapedCall<T, Build, Body, Arguments...> && LapClearReach<Brand, Build, Body, Arguments...>;

// The holder owns its objects alone, and its const doors only read them.  So
// two threads can read it through a reference to const when they can read a T
// (foundation/Transfer.h).
template <LapObject T, std::size_t N>
    requires LapSlotCount<N>
class [[nodiscard]][[= ::foundation::transfer::by_arguments{}]] LapSealed final {
    // The brand of the key of the holder (the holder key).  It is private, so
    // no code outside the holder names the type of the key.
    using key_brand = typename HolderKey<LapSealed>::brand;

    // The build of the first lap of a slot: a value-initialized object.
    struct FirstLap final {
        [[nodiscard]] constexpr T operator()() const noexcept { return T(); }
    };

    // One slot: the Sealed of its lap.  The member is not const and not
    // [[no_unique_address]], so a new Sealed in its storage replaces the old
    // one transparently.
    struct Slot final {
        Sealed<T> sealed{build_sealed, FirstLap{}};
    };

    // The copy of the object of a slot, the op of the copy of a run.
    struct CopyOut final {
        [[nodiscard]] constexpr T operator()(Slot const& slot) const noexcept { return *slot.sealed; }
    };

    FixedArray<Slot, N> slots_{};
    // The one key of the holder (the holder key).  It is empty, so it takes no
    // byte.  It does not copy and does not move, so the holder does neither.
    [[no_unique_address]] HolderKey<LapSealed> key_{};

    // Ends the Sealed of a slot and starts the next one in its storage from
    // build.  The build reaches no key of the holder, so no code of it reads
    // the slot while the slot holds no object.
    template <class Build>
    constexpr Sealed<T> const& start_lap_(Index<N> slot, Build&& build) noexcept {
        Slot& held = frame_element_(LapSealedFrameKeyDoor::key_(), slots_, slot);
        held.sealed.~Sealed<T>();
        ::new(static_cast<void*>(__builtin_addressof(held.sealed)))
            Sealed<T>(build_sealed, static_cast<Build&&>(build));
        return held.sealed;
    }

public:
    using element_type = T;

    static constexpr std::size_t capacity = N;

    // Each slot holds the Sealed of a value-initialized object.
    constexpr LapSealed() noexcept
        requires std::is_nothrow_default_constructible_v<T>
    = default;

    // The door of the next lap.  It gives the result of body as a value.  One limit
    // stays: a body that puts a View of its own array into an object of the caller,
    // such as a class with a View that comes in as an argument, compiles, and the caller
    // then reads an ended array.  The door cannot ask LentArgument of
    // foundation/core/CaptureStore.h, because the replay passes the scope of a context
    // here, and that scope takes addresses on purpose.
    // Complexity: O(1), and the cost of build and of body.
    template <class Build, class Body, class... Arguments>
        requires LapCall<key_brand, T, Build, Body, Arguments...>
    constexpr auto with_next_lap(Index<N> slot, Build&& build, Body&& body, Arguments&... arguments) & noexcept {
        // The build goes to the build constructor of a Sealed, which calls it
        // through call_lent.
        ::foundation::linear::lend_kept(build);
        Sealed<T> const& lap = start_lap_(slot, static_cast<Build&&>(build));
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), erase_brand(to(lap)), arguments...);
    }

    // A call whose body, build or argument reaches the holder binds to this
    // overload, and the other twins below give the other reasons.
    template <class Build, class Body, class... Arguments>
        requires LapKeyReachingCall<key_brand, T, Build, Body, Arguments...>
    void with_next_lap(Index<N> slot, Build&& build, Body&& body,
                       Arguments&... arguments) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Build, class Body, class... Arguments>
        requires LapErasedCall<key_brand, T, Build, Body, Arguments...>
    void with_next_lap(Index<N> slot, Build&& build, Body&& body,
                       Arguments&... arguments) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Build, class Body, class... Arguments>
        requires LapClearReach<key_brand, Build, Body, Arguments...> && LinearBody<Body>
    void with_next_lap(Index<N> slot, Build&& build, Body&& body,
                       Arguments&... arguments) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Build, class Body, class... Arguments>
        requires LapClearCall<key_brand, T, Build, Body, Arguments...> && StoringBody<Body>
    void with_next_lap(Index<N> slot, Build&& build, Body&& body,
                       Arguments&... arguments) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Build, class Body, class... Arguments>
        requires LapClearCall<key_brand, T, Build, Body, Arguments...> && FrameGates<Body>
                  && (!LapResultLeaves<Body, T, Arguments...>)
    void with_next_lap(Index<N> slot, Build&& build, Body&& body,
                       Arguments&... arguments) & = delete(CRUCIBLE_FRAME_RESULT_REFUSAL);

    // Copies the objects of out.size() slots from the slot start into out.
    // The door gives LengthMismatch when the run passes the last slot, and it
    // then writes nothing.  Complexity: O(out.size()).
    template <class Brand, std::size_t Extent>
    [[nodiscard]] constexpr Result<Unit, LengthMismatch> copy_run(std::size_t start,
                                                                  ViewMut<T, Brand, Extent> out) const noexcept {
        std::size_t const count = out.size();
        return slots_.view()
            .window(start, count)
            .match([&out](View<Slot const> run) noexcept { return write_each(std::move(out), CopyOut{}, run); },
                   []() noexcept -> Result<Unit, LengthMismatch> { return err(LengthMismatch{}); });
    }

    // The copy of the object of a slot, for a reader that builds each element
    // of its own storage in place, such as a column of a HeapColumns.
    // Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE constexpr T copy_at(Index<N> slot) const noexcept {
        return CopyOut{}(slots_.at(slot));
    }

    // Asks the cache for the line of a slot, such as the slot of the next lap.
    // The hint changes no value.
    template <PrefetchAccess Access, int Locality>
    CRUCIBLE_INLINE void prefetch_slot(Index<N> slot) const noexcept {
        ::foundation::core::prefetch<Access, Locality>(slots_.at(slot));
    }
};

}  // namespace foundation::core
