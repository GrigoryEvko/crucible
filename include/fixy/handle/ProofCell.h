#pragma once

// A value that only the holder of one thread proof reaches.
//
//   ProofCell<T, Proof>       the value T, which the thread that holds Proof owns
//   cell.with(proof, body)    lends the value to body, for the holder of the proof
//
// Owner thread
//   The owner thread of the value is the thread that holds the one object of
//   Proof.  Proof is a token of one thread: it states thread_bound{} and
//   not_shareable{}, and it is closed, so only the mint of its owner builds
//   one, and no other thread reads it (the build of a token of
//   foundation/Transfer.h).  Each door of the cell takes the proof.  So no
//   door reaches the value on a second thread, and a lend count or a borrow
//   match in the value takes the plain steps of one thread.  The class
//   states synchronized{}: its value is a plain private part, and each door
//   takes the proof, which the alias proof_type ties to the cell (the doors
//   of a synchronized class).  The constructor checks this for each instance,
//   so the class states proven_cell{} too.  A class that states synchronized{} holds
//   state of one thread in such a cell, such as the region store of the
//   publish stage of crucible/BackgroundThread.h.  The cell does not state
//   synchronized_by_proof{} of foundation/core/TypeParts.h: a body can write
//   a borrow that its caller gives into the value (the door), and that mark
//   states that no door keeps such a borrow.
//
// The build
//   The constructor takes no proof.  The owner builds the cell before any
//   thread can reach it, as the owner builds an Atomic of its own
//   (foundation/core/Atomic.h).  The cell does not copy and does not move,
//   so its value stays in its place for its life.
//
// The door
//   A body gets the value by reference for the time of the call, through
//   call_lent of foundation/Linear.h, so it holds no linear value by value.
//   No reference to the value or to a part of it leaves the door, by either
//   route:
//     - the result borrows no part of the value (BorrowsNoPart of
//       foundation/core/Choice.h)
//     - a capture of the body reaches no slot of a borrow whose target can be
//       a part of the value (StoresNoBorrowOfPart of foundation/core/Choice.h).
//       So `captured.slot = &value.part` does not compile
//   The body can still write the value with data of its caller, such as a
//   link into an arena that the value then holds, and it can write each
//   capture with a borrow of an object outside the value.  The full store
//   check of a frame door (StoresNoBorrowOutside of
//   foundation/core/CaptureStore.h) refuses each such store, so the door
//   takes the check of the parts of the value only.  Each door takes an
//   lvalue cell.
//   A body that calls the door of its own cell again would get a second writer
//   of the value, and it could end a part that the outer body reads.  The proof
//   does not stop that, because the thread holds it for the whole call.  So a
//   body that reaches a writer of a cell of this class finds no door
//   (ReachesNoWriterOf of foundation/core/TypeWalk.h).  A const cell lends the
//   value as const, so a body can read a const cell again.  The gate judges by
//   type, and it reads the captures of the body.  It does not see a cell with
//   static storage, and it does not see into an erased call that the body
//   makes, such as a CallRef.  The owner of a cell that makes an erased call in
//   the door closes its own routes back to the cell.  The publish stage of
//   crucible/BackgroundThread.h makes one, the region callback, and with_owner
//   there ends the process on the thread that holds the stage.
//   The door has no deleted twin: the check of a synchronized class refuses
//   a deleted member function template, because it cannot read its
//   parameters (the doors of a synchronized class of foundation/Transfer.h).
//   So a body that fails a gate finds no door, and the diagnostic names the
//   concept that failed.  Complexity: the cost of the body.

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>
#include <foundation/core/TypeParts.h>
#include <foundation/core/TypeWalk.h>

#include <type_traits>
#include <utility>

namespace fixy::handle {

// A token of one thread: a class that states thread_bound{} and that no two
// threads read (the owner thread).
//
// A closed token is not enough (is_closed_token of foundation/Transfer.h).  Only
// a mint builds a closed class, but a mint can run on each thread, as the mint of
// a source of a context does.  So each source of a context is closed, and two
// threads can hold one each.  The statement thread_bound{} is the word of the
// author that one thread holds the proof.  A source states no_static_storage{}
// and no thread_bound{}, so it is no proof.
template <class Proof>
concept ThreadProof =
    std::is_class_v<Proof> && ::foundation::transfer::detail::states(^^Proof, ^^::foundation::transfer::thread_bound)
    && !::foundation::transfer::Shareable<Proof>;

// The value of a cell: an object that is not const, not volatile and no
// array, and that ends with no exception.
template <class T>
concept ProofCellValue = std::is_object_v<T> && !std::is_array_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>
                      && std::is_nothrow_destructible_v<T>;

// A result of a door of the cell over a value of T: none, or a value that
// borrows no part of T (BorrowsNoPart of foundation/core/Choice.h).  So no
// reference to the value or to a part of it leaves the door.  A borrow of an
// object outside the value passes, such as a link to a node in an arena that
// the value holds through a pointer.
template <class Result, class T>
concept ProofCellResult = std::is_void_v<Result> || ::foundation::core::BorrowsNoPart<Result, T>;

// A body of a door of the cell that gets Value, a reference to a value of T:
// it holds no linear value by value, it ends with no exception, it stores no
// borrow of T or of a part of T into a capture, and its result borrows no
// part of T (the door).  The door does not ask whether the value can keep a
// borrow of a local of body (LentElement of foundation/core/CaptureStore.h): a
// cell can hold a whole owner that body fills, such as a map of regions.
template <class Body, class Value>
concept ProofCellBody = ::foundation::linear::LentNothrowCall<Body&&, Value>
                     && ProofCellResult<::foundation::linear::lent_result_t<Body&&, Value>, std::remove_cvref_t<Value>>
                     && ::foundation::linear::HoldsNoLinearValue<Body>
                     && ::foundation::core::StoresNoBorrowOfPart<Body, std::remove_cvref_t<Value>>;

template <ProofCellValue T, ThreadProof Proof>
class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::transfer::proven_cell{}]] ProofCell final
    : ::foundation::Pinned<ProofCell<T, Proof>> {
    T value_;

    // The cell holds its value as its one member, and states synchronized{}
    // and proven_cell{}: the fact by which the member check of a class reads a
    // member of the cell as its value (holds_one_proven_value_ of
    // foundation/core/TypeParts.h).  The rule brand-arena-member of the
    // quarantine plugin reads the one member and synchronized{}.  Each door asks
    // the fact, when the class is complete.
    static constexpr bool holds_its_one_value_ =
        ::foundation::core::detail::holds_one_proven_value_(^^ProofCell<T, Proof>);

public:
    using value_type = T;
    using proof_type = Proof;

    // Takes the value, before any thread can reach the cell (the build).  The
    // constructor is no template, because the check of a synchronized class
    // reads each member function template as a door.  It is the one constructor
    // of the cell, so its assertion holds the statement of proven_cell{}: a
    // program builds no cell with a door that takes no proof, or with a proof
    // that each thread can build.
    constexpr explicit ProofCell(T&& value) noexcept
        requires std::is_nothrow_move_constructible_v<T>
        : value_(std::move(value)) {
        static_assert(::foundation::transfer::is_synchronized(^^ProofCell<T, Proof>),
                      "ProofCell: each door of the cell takes a proof that only the owner thread of the value holds");
    }

    // Lends the value to body, for the holder of the proof, and gives the
    // result of body by value.  The door reads no byte of the proof.
    template <class Body>
        requires ProofCellBody<Body, T&> && holds_its_one_value_
              && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, ProofCell>
    constexpr auto with(Proof const& /*proof*/, Body&& body) & noexcept {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), value_);
    }

    // Lends the value as const to body, for the holder of the proof, and gives
    // the result of body by value.
    template <class Body>
        requires ProofCellBody<Body, T const&> && holds_its_one_value_
              && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, ProofCell>
    constexpr auto with(Proof const& /*proof*/, Body&& body) const& noexcept {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), std::as_const(value_));
    }
};

}  // namespace fixy::handle
