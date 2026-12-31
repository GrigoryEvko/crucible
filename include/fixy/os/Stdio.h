#pragma once

// The doors of the standard streams of the process.
//
//   LineReader<Capacity>   reads standard input one line at a time, into a
//                          buffer of its own that holds a line of at most
//                          Capacity characters
//
// Lines
//   with_next_line(ctx, body) lends the next line of standard input to body
//   as a TextView, without its newline, and gives the value of body.  The
//   view borrows the buffer of the reader, and the next call moves the unread
//   bytes over that buffer.  So the line lives only in the call of body: the
//   value of body borrows only from calls, and body stores no borrow outside the
//   call (LineBody).  Body reaches no reader of the same capacity, so no call
//   inside body reads over the line (ReachesNoLineReader).  The end of the
//   input gives no value, and an empty line
//   gives an empty view, so the two differ.  A last line with no newline is a
//   line.
//
//   A line of more than Capacity characters gives the error LineTooLong,
//   and no part of the line.  The reader then drops the rest of that line
//   up to its newline, so the call after the error gives the line after it.
//   An error of the kernel gives its Errno.  A read that a signal
//   interrupts asks again, so eintr never comes out.  The reader keeps no
//   state outside its object, and each object reads with its own buffer.
//   Two readers of standard input in one process would share its bytes in
//   no order, so a program holds one.
//
//   The reads go through the door file src/fixy/os/Stdio.cpp, which issues
//   the raw read of foundation/os/Syscall.h on descriptor 0.  A read can
//   park the caller, so the call takes a context that owns IO and Block.
//   with_next_line_from_ takes a read step in the place of the door, as the
//   full transfers of fixy/os/Fs.h do, so a test gives the reader a step of
//   its own.  Complexity: one compare for each byte of the input, one copy of
//   the bytes after the last line when the buffer fills, and one read for
//   each part of the input that the kernel gives.

#include <fixy/atoms/Syscall.h>
#include <fixy/os/Fd.h>
#include <fixy/os/GrantKey.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::os {

// The error of a line that holds more characters than the buffer of its
// reader.  The reader gives no part of such a line.
struct LineTooLong final {};

// The error of a read of a line: the error of the kernel, or a line that
// does not fit.
using LineError = ::foundation::core::OneOf<::foundation::os::Errno, LineTooLong>;

// A body of a line: it takes the line by value with no throw, its value borrows only
// from calls, and it holds no linear value and stores no borrow outside the call
// (FrameGates of foundation/core/DoorGates.h).  The line borrows the buffer of
// the reader, so no part of it leaves the call.
template <class Body>
concept LineBody = ::foundation::linear::LentNothrowCall<Body&&, ::foundation::core::TextView>
                && ::foundation::core::BorrowsOnlyFromCalls<
                       ::foundation::linear::lent_result_t<Body&&, ::foundation::core::TextView>>
                && ::foundation::core::FrameGates<Body>;

// The answer of a door of a line: the value of the body on the line, or Unit
// for a body that gives nothing, none at the end of the input, or the error.
template <class Body>
using LineAnswer =
    ::foundation::core::Result<::foundation::core::Option<::foundation::core::body_value_t<
                                   ::foundation::linear::lent_result_t<Body&&, ::foundation::core::TextView>>>,
                               LineError>;

namespace detail {

// The key of the read of standard input (fixy/os/GrantKey.h).
using StdinReadKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::read>;

// One read of standard input into the count bytes at first.  It gives the
// count of the bytes that the kernel gave, zero at the end of the input, or
// the error of the kernel.  A read that a signal interrupts runs again.
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_standard_input_(StdinReadKey key, char* first, std::size_t count) noexcept;

}  // namespace detail

// The gate of a read of standard input: the file surface, and the row of the
// read, whose key the door mints from the context.
template <typename Ctx>
concept CtxAdmitsStdinRead =
    ::fixy::fs::CtxAdmitsFs<Ctx> && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::read, Ctx>;

template <std::size_t Capacity>
    requires(Capacity > 0 && Capacity < static_cast<std::size_t>(__PTRDIFF_MAX__))
class LineReader;

// True when no value of Root reaches a reader of lines of the capacity
// Capacity: no part of it, by value, through a reference, a pointer or a
// template argument, is such a reader (the walk of foundation/core/Frame.h,
// which finds the reader by its loan_key_mark).  A body or a step that
// reaches its reader could read the next line inside the call, and that read
// moves the unread bytes over the line that the outer body holds.  A class
// that the walk cannot read counts as a reach, so the gate fails closed.
template <class Root, std::size_t Capacity>
concept ReachesNoLineReader =
    !::foundation::core::detail::reaches_loan_key_(^^std::remove_cvref_t<Root>, ^^LineReader<Capacity>);

}  // namespace fixy::os

namespace foundation::core {

// The door of a reader of lines to the raw constructor of a TextView (the
// doors of a text of foundation/core/Text.h).  Its one member is private, and
// LineReader of fixy/os/Stdio.h is its one friend.  The invariant: a line runs
// from first_ to an end at most last_, and last_ is at most the size of the
// buffer of the reader.  A home owner row of utils/rule-table.txt keeps this
// definition in this header.
class LineReaderTextDoor final : ::foundation::NoObject<LineReaderTextDoor> {
    template <std::size_t Capacity>
        requires(Capacity > 0 && Capacity < static_cast<std::size_t>(__PTRDIFF_MAX__))
    friend class ::fixy::os::LineReader;

    [[nodiscard]] static constexpr TextView text_(char const* first, std::size_t size) noexcept {
        return TextView{first, size};
    }
};

}  // namespace foundation::core

namespace fixy::os {

// A reader of the lines of standard input (see the lines).  It does not copy
// and does not move, because a line that it gave borrows its buffer.  It
// states loan_key_mark, so the gate of each door refuses a body and a step
// that reach the reader (ReachesNoLineReader), and the kind loan-key-static
// of the plugin refuses a reader with static storage in the base and the
// product.
template <std::size_t Capacity>
    requires(Capacity > 0 && Capacity < static_cast<std::size_t>(__PTRDIFF_MAX__))
class[[= ::foundation::core::loan_key_mark{}]] LineReader final {
    // The state of the input after the last read.
    enum class Input : std::uint8_t {
        open,
        ended
    };

    // One byte more than the longest line, for its newline.
    static constexpr std::size_t buffer_bytes = Capacity + 1;

    char bytes_[buffer_bytes]{};
    std::size_t first_ = 0;
    std::size_t last_ = 0;
    Input input_ = Input::open;
    bool is_dropping_ = false;

    using LineResult = ::foundation::core::Result<::foundation::core::Option<::foundation::core::TextView>, LineError>;

    // The line from first_ to end.  A newline at end is no part of the line,
    // and the unread bytes then start after it.
    [[nodiscard]] LineResult take_line_(std::size_t end) noexcept {
        ::foundation::core::TextView const line =
            ::foundation::core::LineReaderTextDoor::text_(bytes_ + first_, end - first_);
        first_ = end < last_ ? end + 1 : end;
        return LineResult{::foundation::core::Option<::foundation::core::TextView>::some(line)};
    }

    // Moves the bytes after the last line to the start of the buffer.
    void compact_() noexcept {
        std::size_t const count = last_ - first_;
        for (std::size_t index = 0; index < count; ++index)
            bytes_[index] = bytes_[first_ + index];
        first_ = 0;
        last_ = count;
    }

public:
    LineReader() noexcept = default;
    LineReader(LineReader const&) = delete("a line that the reader gave borrows its buffer");
    LineReader& operator=(LineReader const&) = delete("a line that the reader gave borrows its buffer");
    LineReader(LineReader&&) = delete("a line that the reader gave borrows its buffer");
    LineReader& operator=(LineReader&&) = delete("a line that the reader gave borrows its buffer");
    ~LineReader() = default;

    // The next line of standard input, lent to body (see the lines).
    template <::foundation::effects::IsCtx Ctx, class Body>
        requires CtxAdmitsStdinRead<Ctx> && LineBody<Body> && ReachesNoLineReader<Body, Capacity>
    [[nodiscard]] LineAnswer<Body> with_next_line(Ctx const& ctx, Body&& body) & noexcept {
        detail::StdinReadKey const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::read>(ctx);
        return with_next_line_from_(
            [key](::foundation::core::View<char> room) noexcept {
                return detail::read_standard_input_(key, first_of_(::foundation::core::detail::BaseLayerRead{}, room),
                                                    room.size());
            },
            static_cast<Body&&>(body));
    }

    // A body that reaches its reader, a body that holds a linear value by
    // value, a body that stores a borrow outside the call, and a body whose
    // value holds a borrow of the line bind to these overloads, so each
    // refusal gives its reason.
    template <::foundation::effects::IsCtx Ctx, class Body>
        requires CtxAdmitsStdinRead<Ctx> && LineBody<Body> && (!ReachesNoLineReader<Body, Capacity>)
    void with_next_line(Ctx const&, Body&& body) & = delete(
        "a body of a line reaches its reader, so code in the body could read the next line over the line that the "
        "body holds: capture only what the body reads, and read the next line after the call");
    template <::foundation::effects::IsCtx Ctx, class Body>
        requires CtxAdmitsStdinRead<Ctx> && ::foundation::core::LinearBody<Body>
    void with_next_line(Ctx const&, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <::foundation::effects::IsCtx Ctx, class Body>
        requires CtxAdmitsStdinRead<Ctx> && ::foundation::core::StoringBody<Body>
    void with_next_line(Ctx const&, Body&& body) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <::foundation::effects::IsCtx Ctx, class Body>
        requires CtxAdmitsStdinRead<Ctx> && ::foundation::linear::LentNothrowCall<Body&&, ::foundation::core::TextView>
                  && ::foundation::core::FrameGates<Body>
                  && (!::foundation::core::BorrowsOnlyFromCalls<
                      ::foundation::linear::lent_result_t<Body &&, ::foundation::core::TextView>>)
    void with_next_line(Ctx const&, Body&& body) & = delete(CRUCIBLE_FRAME_RESULT_REFUSAL);

    // The next line, lent to body, with step in the place of the read of
    // standard input: step(room) puts bytes at the start of the View room,
    // and gives their count, zero at the end of the input, or an Errno.  The
    // reader calls step many times with no consume, so step holds no linear
    // value by value (HoldsNoLinearValue of foundation/Linear.h).  The reader
    // calls step in the middle of its read, so step reaches no reader of its
    // capacity, as body does not.
    template <class Step, class Body>
        requires ::foundation::linear::HoldsNoLinearValue<Step> && LineBody<Body> && ReachesNoLineReader<Step, Capacity>
              && ReachesNoLineReader<Body, Capacity>
    [[nodiscard]] LineAnswer<Body> with_next_line_from_(Step step, Body&& body) & noexcept {
        using Value =
            ::foundation::core::body_value_t<::foundation::linear::lent_result_t<Body&&, ::foundation::core::TextView>>;
        CRUCIBLE_TRY(line, next_line_(step));
        return LineAnswer<Body>{std::move(line).match(
            [&body](::foundation::core::TextView text) noexcept {
                if constexpr (std::is_void_v<
                                  ::foundation::linear::lent_result_t<Body&&, ::foundation::core::TextView>>) {
                    ::foundation::linear::call_lent(static_cast<Body&&>(body), text);
                    return ::foundation::core::Option<Value>::some(::foundation::core::Unit{});
                } else {
                    return ::foundation::core::Option<Value>::some(
                        ::foundation::linear::call_lent(static_cast<Body&&>(body), text));
                }
            },
            []() noexcept { return ::foundation::core::Option<Value>{::foundation::core::none}; })};
    }

    // A step that holds a linear value by value, and a step or a body that
    // reaches its reader, bind to these overloads, so the refusal gives its
    // reason (LinearBody of foundation/core/DoorGates.h).
    template <class Step, class Body>
        requires ::foundation::core::LinearBody<Step>
    void with_next_line_from_(Step step, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class Step, class Body>
        requires ::foundation::linear::HoldsNoLinearValue<Step> && LineBody<Body>
                  && (!ReachesNoLineReader<Step, Capacity> || !ReachesNoLineReader<Body, Capacity>)
    void with_next_line_from_(Step step, Body&& body) & = delete(
        "a step or a body of a line reaches its reader, so code in it could read the next line over the line that "
        "the body holds: capture only what the step and the body read");

private:
    // The next line, with step in the place of the read.  The line borrows
    // the buffer, so only the two doors above see it, each in its frame.
    //
    // Each pass searches the unread bytes for a newline.  A newline ends a
    // line, or the dropped rest of a long line.  With no newline, the end of
    // the input ends the last line, a full buffer is a long line, and each
    // other case reads more bytes after the unread ones.
    template <class Step>
    [[nodiscard]] LineResult next_line_(Step& step) & noexcept {
        while (true) {
            std::size_t position = first_;
            while (position < last_ && bytes_[position] != '\n')
                ++position;
            if (position < last_) {
                if (!is_dropping_) return take_line_(position);
                is_dropping_ = false;
                first_ = position + 1;
                continue;
            }
            if (input_ == Input::ended) {
                bool const has_last_line = !is_dropping_ && first_ < last_;
                bool const is_too_long = last_ - first_ > Capacity;
                is_dropping_ = false;
                if (has_last_line && !is_too_long) return take_line_(last_);
                first_ = last_;
                if (has_last_line) return LineResult{::foundation::core::err(LineError{LineTooLong{}})};
                return LineResult{::foundation::core::Option<::foundation::core::TextView>{::foundation::core::none}};
            }
            compact_();
            // After this test the room after last_ holds at least one byte,
            // so a read of zero bytes means the end of the input.
            if (last_ >= buffer_bytes) {
                last_ = 0;
                if (!is_dropping_) {
                    is_dropping_ = true;
                    return LineResult{::foundation::core::err(LineError{LineTooLong{}})};
                }
            }
            CRUCIBLE_TRY(count, ::foundation::linear::call_lent(
                                    step, ::foundation::core::detail::view_of_array_(bytes_).suffix_after(last_))
                                    .map_err([](::foundation::os::Errno error) noexcept { return LineError{error}; }));
            if (count == 0) {
                input_ = Input::ended;
            } else {
                last_ += count <= buffer_bytes - last_ ? count : buffer_bytes - last_;
            }
        }
    }
};

}  // namespace fixy::os
