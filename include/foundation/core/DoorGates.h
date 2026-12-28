#pragma once

// The gates of the body of a body door, each under one name.
//
// A body door is a door that calls a body of its caller: a frame door, an
// element door, a scope door or a match.  A door family states the concepts
// of this header, and it adds its own facts: the call of the body with the
// argument of the door, the result, a key, a brand or an arena.
//
// A concept of this header reads the captures of the body and no call of it.
// It takes the type of the body alone, so it names no brand and no argument
// of a door.  There are two reasons.  The compiler keeps the answer of a
// concept for its arguments.  A frame door and each of its twins have a fresh
// brand of their own, so a concept with a brand in its arguments gets one
// answer for each candidate of each call, and a concept on the body alone gets
// one answer for each body type.  And a call of a generic body makes an
// instance of the body, so a concept that reads no call makes none.
//
// Each refusal has one concept and one reason:
//
//   The body                             Concept       Reason of the twin
//   holds a linear value by value        LinearBody    CRUCIBLE_LINEAR_BODY_REFUSAL
//                                                      (foundation/Linear.h)
//   holds none, and stores a borrow      StoringBody   CRUCIBLE_STORING_BODY_REFUSAL
//   outside the door                                   (foundation/core/CaptureStore.h)
//   holds none, runs many times, and     StoringRepeatBody
//   keeps a borrow past one call                       CRUCIBLE_WAIT_BODY_REFUSAL
//                                                      (foundation/core/CaptureStore.h)
//   passes the two gates, and is no      FrameGates    CRUCIBLE_FRAME_BODY_REFUSAL
//   frame callable
//
// A door that lends an element for writing also asks the element (LentElement of
// foundation/core/CaptureStore.h).  The store twin gives the reason, and the twin
// of FrameGates names it too, for a door with a brand of its own.
//
// A refused twin is a written declaration of its door family.  It states one
// of these concepts and the call of its door, and it is deleted with the
// reason of the concept.  The twin of FrameGates states the gates alone, so
// it reads no call of the body (FrameBody of foundation/core/Region.h).
//
// The header also holds each reason that more than one door family gives for
// a fact of its own: a result that does not leave the frame
// (CRUCIBLE_FRAME_RESULT_REFUSAL), arms of a frame door of a sum that pass
// the gates and are no arms of the door (CRUCIBLE_SUM_FRAME_ARM_REFUSAL), a
// body that reaches its keyed holder (CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL),
// a body or an element that reaches an erased object
// (CRUCIBLE_ERASED_BODY_REFUSAL, CRUCIBLE_ERASED_ELEMENT_REFUSAL) and an owner
// that the caller did not move (CRUCIBLE_NAMED_OWNER_REFUSAL).
// It also holds the reason of a body of the read frame of a Box that reaches
// a writer of a Box of its type (CRUCIBLE_BOX_WRITER_BODY_REFUSAL).
//
// The arm door call_arm is the one door through which a borrow match calls an
// arm that gets a reference into its receiver.  Its gate refuses an arm that
// reaches a writer of an object of the class of the receiver, with the reason
// CRUCIBLE_ARM_WRITER_REFUSAL.  admit_arm states the same gate with no call,
// at the start of a frame door that calls its arm through a frame.

#include <foundation/Linear.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/TypeWalk.h>

#include <type_traits>

namespace foundation::core {

// The gates of a body of a frame door that read the captures of the body and
// no call of it: the body holds no linear value by value (HoldsNoLinearValue of
// foundation/Linear.h), and it stores no borrow outside the frame
// (StoresNoBorrowOutside of foundation/core/CaptureStore.h).
template <class Body>
concept FrameGates = ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body>;

// The arms of a match or of a frame door of a sum hold no linear value by
// value (HoldsNoLinearValue of foundation/Linear.h).  The door calls one arm,
// and a call is no consume, so a linear capture of an arm would end with the
// arm after the call, where no rule reads it.  An arm that only reads a
// linear value of its caller captures it by const reference, and the caller
// consumes it after the match, by the result of the arm.  A capture by a
// reference that is not const is refused too, because the arm could consume
// the value through it.  Each match and each frame door has a deleted twin
// that refuses such arms, and the twin reads this gate first.
template <class... Arms>
concept ArmsHoldNoLinearValue = (::foundation::linear::HoldsNoLinearValue<Arms> && ...);

// The arms of a match or of a frame door of a sum store no borrow outside the
// frame (StoresNoBorrowOutside of foundation/core/CaptureStore.h).  It is the
// store gate of the arms beside the linear gate above.
template <class... Arms>
concept ArmsStoreNoBorrowOutside = (StoresNoBorrowOutside<Arms> && ...);

// A body that holds a linear value by value.  The linear twin of a body door
// states it before the call of the door, so the twin reads no call of a body
// that holds no linear value.
template <class Body>
concept LinearBody = !::foundation::linear::HoldsNoLinearValue<Body>;

// A body that holds no linear value by value and stores a borrow outside the
// door.  The store twin of a body door states it before the call of the door,
// so the twin reads no call of an admitted body.  The test of the linear
// value keeps the store twin apart from the linear twin, so a body with the
// two faults gets the reason of the linear twin alone.
template <class Body>
concept StoringBody = (!StoresNoBorrowOutside<Body>) && ::foundation::linear::HoldsNoLinearValue<Body>;

// The gates of a body that a door calls many times, such as the condition of a
// wait.  A call that is not const can store a borrow of its own local in the body
// itself, and the next call reads it.  So the store gate reads the body as one that
// the caller names, also when the caller gives an rvalue.
template <class Body>
concept RepeatGates = ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body&>;

// A body that holds no linear value by value and does not pass RepeatGates.  The
// store twin of a door that calls its body many times states it.
template <class Body>
concept StoringRepeatBody = (!StoresNoBorrowOutside<Body&>) && ::foundation::linear::HoldsNoLinearValue<Body>;

// A body that holds no linear value by value, and that stores a borrow outside
// the door or gets an element that can keep one (LentElement).  The store twin of
// a door that lends an Element for writing states it.
template <class Body, class Element>
concept StoringElementOf =
    ::foundation::linear::HoldsNoLinearValue<Body> && (!StoresNoBorrowOutside<Body> || !LentElement<Element>);

// True when a caller names no template argument of a door.  Each frame door
// has a pack that takes such an argument, and the door then does not bind.  A
// door and its refused twin state this concept, and not the bare comparison,
// so the compiler orders the two by their constraints.
template <class... Named>
concept NamesNoArgument = sizeof...(Named) == 0;

// An owner that the caller gives to a free frame door by move: an rvalue that
// is not const.  It is a concept for the same reason.
template <class Owner>
concept MovedOwner = (!std::is_reference_v<Owner>) && (!std::is_const_v<Owner>);

// The reason of the result twin of a frame door: the result does not leave
// the frame (FrameResult of foundation/core/Choice.h).  The window doors of
// foundation/core/WindowStack.h and of foundation/AlignedBytes.h give it.
// The two reasons below end with this text, so one place holds it.
#define CRUCIBLE_FRAME_RESULT_REFUSAL                                                                              \
    "the result of a frame door leaves the frame, so it holds no reference and no address, and it names no brand " \
    "of the frame: give a plain value"

// The reason of the refused twin of a frame door: the body does not take the
// ViewMut, it can throw, or its result does not leave the frame.
#define CRUCIBLE_FRAME_BODY_REFUSAL                                                                                  \
    "the body of a frame door takes the ViewMut and throws nothing, no element of the frame can keep a borrow of a " \
    "local of the body (LentElement of foundation/core/CaptureStore.h), and " CRUCIBLE_FRAME_RESULT_REFUSAL

// The reason of the gates-alone twin of the frame door of a sum: the arms pass
// the gates, and an arm does not take the RefMut of its part, an arm can
// throw, the arms give two types, or the result does not leave the frame.
// The frame doors of an Option, a Result and a OneOf give it.
#define CRUCIBLE_SUM_FRAME_ARM_REFUSAL                                                                        \
    "an arm of the frame door of a sum takes the RefMut of its part and throws nothing, the arms give one "   \
    "type, no part can keep a borrow of a local of the arm (LentElement of foundation/core/CaptureStore.h), " \
    "and " CRUCIBLE_FRAME_RESULT_REFUSAL

// The reason of the erasure twin of a door of a keyed holder: the body reaches
// an erased object (ReachesNoErasedObject of foundation/core/Frame.h).
#define CRUCIBLE_ERASED_BODY_REFUSAL                                                                                 \
    "a body of a door of a keyed holder reaches an erased object, such as a CallRef, an ErasedAddress or a pointer " \
    "to void, so the gate cannot read what the body reaches through it, and code behind it could open a second "     \
    "frame of the owner: capture the typed object, or call the erased object before the door"

// The reason of the key twin of a door of the holder template Keyed
// (foundation/core/Keyed.h): the body reaches the key of the holder, so it
// reaches the holder or an object that holds it.
#define CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL                                                                        \
    "a body of a door of a keyed holder reaches the holder or an object that holds it, so code in the body could "   \
    "open a second frame of the owner or give it new storage: capture only what the body reads, and call the other " \
    "doors of the holder before or after this door"

// The reason of the copy twins of a keyed holder: a value read and a value
// write copy an element by its bytes (PlainPayload of foundation/core/Choice.h).
#define CRUCIBLE_HOLDER_COPY_REFUSAL                                                                            \
    "a value read and a value write of a keyed holder copy an element by its bytes, and this element does not " \
    "copy by its bytes: read it through with_view, and write it through the element door of the holder"

// The reason of the element check of a keyed holder: the element reaches an
// erased object.
#define CRUCIBLE_ERASED_ELEMENT_REFUSAL                                                                            \
    "the element of a keyed holder reaches an erased object, such as a CallRef, an ErasedAddress or a pointer to " \
    "void, so a body could get the holder back from the element that its door lends: keep an erased object "       \
    "outside a keyed holder"

// The reason of the twin of a free frame door for an owner that the caller
// names or holds as const (MovedOwner).
#define CRUCIBLE_NAMED_OWNER_REFUSAL                                                                                 \
    "with_mut takes the owner into its frame and gives it back: pass std::move(owner), and keep the owner that the " \
    "call returns"

// The reason of the writer twin of the read frame of a Box: the body or an
// argument reaches a writer of a Box of the type of the frame, or an erased
// object (ReachesNoBoxWriter of foundation/core/Ref.h).
#define CRUCIBLE_BOX_WRITER_BODY_REFUSAL                                                                             \
    "a body of the read frame of a Box reaches a writer of a Box of the type of the frame, or an erased object, "    \
    "through a capture or an argument, so code in the body could end the object that the body reads: give the body " \
    "the other Box as const, and write the Box before or after the frame.  An argument also keeps no borrow of a "   \
    "local of the body: " CRUCIBLE_LENT_ARGUMENT_CURE

// The reason of the twin of call_arm: the arm reaches a writer of an object of
// the class of the receiver of a borrow match.
#define CRUCIBLE_ARM_WRITER_REFUSAL                                                                     \
    "an arm of a borrow match reaches a writer of an object of the type of the sum, so it can end the " \
    "payload that it borrows: capture by name only the parts that the arm writes, as const where it "   \
    "reads, or copy a small payload out of the sum before the write"

// An argument of a frame door with arguments that gives the body no writer of
// an object of the class of the receiver and no erased object.  The body gets
// the argument by reference.  So an argument that is not const is itself a
// place that the body can write (HoldsNoWriterOf), and a const argument gives
// what it reaches alone (ReachesNoWriterOf).  It judges by type, as the arm
// gate does.  The argument also keeps no borrow of a local of the body
// (LentArgument of foundation/core/CaptureStore.h).
template <class Arg, class Receiver>
concept GivesNoWriterOf =
    ReachesNoErasedObject<Arg> && LentArgument<Arg>
    && ((std::is_const_v<std::remove_reference_t<Arg>> && ReachesNoWriterOf<std::remove_cvref_t<Arg>, Receiver>)
        || (!std::is_const_v<std::remove_reference_t<Arg>> && HoldsNoWriterOf<std::remove_cvref_t<Arg>, Receiver>));

// The reason of the argument twin of a frame door with arguments: an argument
// is a writer of an object of the class of the receiver (GivesNoWriterOf).
#define CRUCIBLE_ARGUMENT_WRITER_REFUSAL                                                                         \
    "an argument of a frame door is a writer of an object of the type of the receiver, or it reaches an erased " \
    "object, or it can keep a borrow of a local of the body: write that object before or after the frame, "      \
    "or " CRUCIBLE_LENT_ARGUMENT_CURE

// The arm door.  A borrow match calls each arm that gets a reference into its
// receiver through this function.  The gate refuses an arm that reaches a
// writer of an object of the class of the receiver: through a capture by
// reference, a pointer, a borrow or this.  It judges by type, so it also
// refuses an arm that writes a second sum of that class, the alias route.  A
// static sum is outside the gate.  The call goes on through call_with_arguments_
// of foundation/core/CaptureStore.h, which refuses an arm that holds a linear
// value.  The receiver names the object that the match lends, and the door reads
// no byte of it.
template <class Receiver, class Arm, class... Arguments>
    requires ReachesNoWriterOf<std::remove_cvref_t<Arm>, std::remove_cvref_t<Receiver>>
[[= ::foundation::linear::arm_door{}]] CRUCIBLE_INLINE constexpr decltype(auto)
    call_arm(Receiver const& /*receiver*/, Arm&& arm,
             Arguments&&... arguments) noexcept(::foundation::linear::LentNothrowCall<Arm&&, Arguments&&...>) {
    return detail::call_with_arguments_(static_cast<Arm&&>(arm), static_cast<Arguments&&>(arguments)...);
}

// An arm that reaches a writer of the sum binds to this overload, so the
// refusal gives its reason.
template <class Receiver, class Arm, class... Arguments>
    requires(!ReachesNoWriterOf<std::remove_cvref_t<Arm>, std::remove_cvref_t<Receiver>>)
constexpr void call_arm(Receiver const& receiver, Arm&& arm,
                        Arguments&&... arguments) = delete(CRUCIBLE_ARM_WRITER_REFUSAL);

// The gate of call_arm with no call.  A frame door calls its arm through a
// frame, such as the update frame of an array, so it states the gate at its
// start.  The function reads no byte of the receiver or of the arm.
template <class Receiver, class Arm>
    requires ReachesNoWriterOf<std::remove_cvref_t<Arm>, std::remove_cvref_t<Receiver>>
[[= ::foundation::linear::arm_door{}]]
    CRUCIBLE_INLINE constexpr void admit_arm(Receiver const& /*receiver*/, Arm const& /*arm*/) noexcept {}

template <class Receiver, class Arm>
    requires(!ReachesNoWriterOf<std::remove_cvref_t<Arm>, std::remove_cvref_t<Receiver>>)
constexpr void admit_arm(Receiver const& receiver, Arm const& arm) = delete(CRUCIBLE_ARM_WRITER_REFUSAL);

}  // namespace foundation::core
