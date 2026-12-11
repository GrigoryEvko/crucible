#pragma once

// The count of the open lends of an owner.
//
//   LendCount<Word, Step>  the count of the doors that lend, at one time, what
//                          an owner holds.  Word is the unsigned word of the
//                          storage of the count, which the owner picks.  Step
//                          is LendCountStep::plain (the preset value) or
//                          LendCountStep::atomic (the step of a count)
//   count.lend()           a Lend, which counts as one open lend until its end
//   count.is_lent()        true while one lend of the count is open
//   count.refuse_while_lent<Report>()
//                          ends the process through Report while one lend is
//                          open: the check of a change door
//   count.open_code_lend()
//   count.close_code_lend()
//                          the one lend of the code of an element, which
//                          spans two doors of the owner (the code lend)
//   NoLendCount            the count of an owner that lends nothing
//
// A frame door lends what its owner holds to a body for the time of the call.
// A borrow match of a sum of foundation/core/Choice.h lends its payload to an
// arm in the same way.  The arm gate of the door (call_arm of
// foundation/core/DoorGates.h) refuses a body that reaches a writer of the
// owner, and the rule borrow-match refuses a write of a static owner in the
// body.  A function that the body calls can still change the
// owner, and so can a second name of it.  So a frame door opens a Lend around
// its body.  A door of the owner that moves or ends what a frame door lends is
// a change door: it calls refuse_while_lent first, and it ends the process
// while a lend is open.
//
// What the count proves
//   A change door that finds no open lend runs while no body of a frame door of
//   the owner runs on the thread of the call.  A frame door that opens in the
//   body of another one counts too.  The lends end in the reverse order of their
//   opens, so the count is zero only after the last body returned.
//
// What the count does not prove
//   - Nothing about a change on a second thread.  The check of a change door
//     reads the count with a plain load, so a change door and a frame door of
//     one owner on two threads race on the owner itself
//   - Nothing about a borrow that outlives its body.  The gates of the frame door
//     keep it in: HoldsNoBorrow of foundation/core/Choice.h and
//     StoresNoBorrowOutside of foundation/core/CaptureStore.h
//   - Nothing about a door that does not test it.  The end of an owner is a
//     change door too
//   - Nothing about a write of a value in its place, which moves and ends nothing
//   - Nothing at compile time.  A type or a key that keeps each change out of a
//     body makes the count unnecessary
//
// Step of a count
//   A plain count takes plain steps, for an owner with one owner thread.  Two
//   frame doors of such an owner on two threads race on the count.  An atomic
//   count takes relaxed atomic steps, so two threads can lend one owner at one
//   time.  The lend count of an owning sum of foundation/core/Choice.h is
//   plain, because one thread at a time matches such a sum.  Each atomic step
//   is a raw door of the Atomic family (foundation/core/AtomicWord.h), so a
//   model check of the family reaches the count.  A step in a constant
//   evaluation is plain for each kind.
//
// Width of the word
//   A count of one or two bytes ends the process at the lend past its largest
//   value.  A plain count tests the word before its step, and an atomic count
//   tests the value that its fetch gives.  A count of four bytes or more has no
//   such test.  Each open lend stands in a frame of one thread, and a stack of
//   2^32 frames takes at least 64 GiB.  So a lend of such a count costs two
//   steps of one word.
//
// Code lend
//   The move and the end of an element can run code of a caller, and that code
//   can reach its owner (the code of an element of foundation/core/Owner.h).  An
//   owner whose change spans two of its doors, as the take of an owning Option
//   does, holds one lend for that time: open_code_lend() sets the count to one,
//   and close_code_lend() sets it to zero.  The owner opens it only while no
//   lend is open, and no door of the owner lends during it, so the count holds
//   that lend alone.  The two writes are plain stores for each kind, because a
//   lend of a second thread during the change is a race on the owner itself.
//
// The count is trivially copyable, because the owner core of
// foundation/core/Owner.h copies the state of an owner by its bytes.  A state
// refuses a move while it is lent, so a copied count is zero.

#include <foundation/Platform.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/core/Fatal.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The word of a LendCount: an unsigned integer that is no bool.
template <class Word>
concept LendWord = std::is_integral_v<Word> && std::is_unsigned_v<Word> && !std::is_same_v<Word, bool>;

// The kind of the steps of a LendCount (the step of a count).
enum class LendCountStep : std::uint8_t {
    // Plain steps, for an owner with one owner thread.
    plain = 0,
    // Relaxed atomic steps, for an owner that two threads can lend at one time.
    atomic = 1,
};

namespace detail {

// The fatal exit of a lend past the largest value of the word of a count, for
// each kind of step.  The call takes no argument, so the test of a lend adds
// one compare and one branch.
[[noreturn]] CRUCIBLE_COLD inline void report_lend_count_overflow_() noexcept {
    fatal("more frame doors lend what one owner holds at one time than the word of its LendCount can count");
}

}  // namespace detail

template <class Word, LendCountStep Step = LendCountStep::plain>
    requires LendWord<Word>
class LendCount final {
    Word open_ = 0;

    // True when the word is narrow enough that a stack of frames can count past
    // its largest value (the width of the word).
    static constexpr bool tests_largest_ = sizeof(Word) < sizeof(std::uint32_t);
    static constexpr Word largest_ = static_cast<Word>(~Word{0});

    // One plain step up, with the test of the word before the step.
    static constexpr void add_plainly_(Word& open) noexcept {
        if constexpr (tests_largest_) {
            if (open == largest_) [[unlikely]] {
                detail::report_lend_count_overflow_();
            }
        }
        ++open;
    }

    // One step up, of the kind of the count.  An atomic step tests the value
    // that its fetch gives.
    static constexpr void add_(Word& open) noexcept {
        if constexpr (Step == LendCountStep::atomic) {
            if consteval {
                add_plainly_(open);
            } else {
                if constexpr (tests_largest_) {
                    if (detail::fetch_add_word<detail::WordOrder::relaxed>(open, Word{1}) == largest_) [[unlikely]] {
                        detail::report_lend_count_overflow_();
                    }
                } else {
                    static_cast<void>(detail::fetch_add_word<detail::WordOrder::relaxed>(open, Word{1}));
                }
            }
        } else {
            add_plainly_(open);
        }
    }

    // One step down, of the kind of the count.
    static constexpr void drop_(Word& open) noexcept {
        if constexpr (Step == LendCountStep::atomic) {
            if consteval {
                --open;
            } else {
                static_cast<void>(detail::fetch_sub_word<detail::WordOrder::relaxed>(open, Word{1}));
            }
        } else {
            --open;
        }
    }

public:
    // One open lend of a count, until its end.  It lives in one frame door.
    class [[nodiscard]] Lend final {
        Word& open_;

        friend class LendCount;
        constexpr explicit Lend(Word& open) noexcept : open_{open} { add_(open_); }

    public:
        constexpr ~Lend() { drop_(open_); }

        Lend(Lend const&) = delete("a lend lives in one frame door, so no copy of it counts a second one");
        Lend& operator=(Lend const&) = delete("a lend lives in one frame door, so no copy of it counts a second one");
    };

    // No open lend.
    constexpr LendCount() noexcept = default;

    // Opens one lend, which the caller keeps for the time of one body.  The lend
    // refers to the count, so a lend of a temporary count is refused.
    [[nodiscard]] constexpr Lend lend() & noexcept { return Lend{open_}; }
    Lend lend() && = delete("a lend of a temporary LendCount counts in an object that the full expression ends");

    // True while one lend is open.  The read is a plain load for each kind.
    [[nodiscard]] constexpr bool is_lent() const noexcept { return open_ != 0; }

    // The check of a change door: Report, the fatal exit of the owner, runs
    // while one lend is open.  The read is a plain load for each kind, as
    // is_lent() is.
    template <void (*Report)() noexcept>
    constexpr void refuse_while_lent() const noexcept {
        if (open_ != 0) [[unlikely]] {
            Report();
        }
    }

    // Opens the code lend of a change that spans two doors of the owner.  The
    // owner calls it only while no lend is open (the code lend).
    constexpr void open_code_lend() noexcept { open_ = 1; }

    // Closes the code lend, so the count is zero again.
    constexpr void close_code_lend() noexcept { open_ = 0; }
};

// The count of an owner that lends nothing, as a sum with no destructor.  It
// holds no byte, its lend is empty, and it is never lent.
struct NoLendCount final {
    // The lend of such an owner, which counts nothing.
    struct [[nodiscard]] Lend final {};

    [[nodiscard]] static constexpr Lend lend() noexcept { return Lend{}; }
    [[nodiscard]] static constexpr bool is_lent() noexcept { return false; }
};

}  // namespace foundation::core
