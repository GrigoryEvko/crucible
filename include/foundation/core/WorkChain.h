#pragma once

// A wait with no clock: a chain of multiplies, each one after the one before it.
//
//   WorkSteps                  a count of multiplies of a chain
//   WorkChain::after(word)     a chain that starts when the core knows word
//   chain.wait(steps)          makes the chain longer by steps multiplies
//   chain.hold(index)          the same index, which the core knows only at the end of the
//                              chain
//   chain.with_held(object, body)
//                              calls body with the same object, whose address the core knows
//                              only then, and gives the result of body
//
// Use
//   A side that waits for a line of the other core wants to ask for it at a chosen time.
//   The core starts an access when it knows the address.  So an access with a held index
//   starts at the end of the chain, and each instruction that reads no held value goes on
//   without a wait.  One side can thus start many looks, each at a time of its own, and
//   test them in order (fixy/concurrent/TurnWire.h).
//
// Value
//   The chain carries the number zero, and the compiler does not know that.  hold and
//   with_held add that zero to the index or to the address, so they give the index or the
//   object itself.  No door gives the length of a chain or a time, so a program with a chain
//   gives the same bits on each run.
//
// Length
//   A step is one integer multiply of the core: three cycles on each x86-64 core with AVX2,
//   and two to five cycles on aarch64.  So a count of steps is a time only for one core, and
//   its user learns its counts in steps.  A chain holds one place of the core for each
//   multiply, so a very long chain can hold back the instructions after it.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>

namespace foundation::core {

// The domain of a count of the multiplies of a chain.
struct WorkStepDomain final {};
using WorkSteps = CountOf<WorkStepDomain, std::uint64_t>;
// A chain with no multiply, and the work of a side that states none.
inline constexpr WorkSteps kNoWork{std::uint64_t{0}};

class WorkChain final {
    // Zero in each state.  Only the core and the empty places of the asm below know when.
    std::uint64_t zero_ = 0;

    constexpr explicit WorkChain(std::uint64_t zero) noexcept : zero_{zero} {}

public:
    // A chain that waits for nothing.
    constexpr WorkChain() noexcept = default;

    // A chain that starts when the core knows word, such as the last word of a send.  The
    // and with zero keeps the wait for word, and the core does not skip it as it skips the
    // difference of a register with itself.
    [[nodiscard, gnu::always_inline]] static WorkChain after(std::uint64_t word) noexcept {
#if defined(__x86_64__)
        __asm__("and $0, %0" : "+r"(word) : : "cc");
#elif defined(__aarch64__)
        __asm__("and %0, %0, xzr" : "+r"(word));
#else
#error "WorkChain: no body for this architecture"
#endif
        return WorkChain{word};
    }

    // Makes the chain longer by steps multiplies.  Complexity: linear in steps.
    [[gnu::always_inline]] void wait(WorkSteps steps) noexcept {
        for (std::uint64_t left = steps.raw(); left != 0; --left) {
#if defined(__x86_64__)
            __asm__("imul $3, %0, %0" : "+r"(zero_) : : "cc");
#elif defined(__aarch64__)
            __asm__("mul %0, %0, %1" : "+r"(zero_) : "r"(std::uint64_t{3}));
#endif
        }
    }

    // The same index, for an access that starts at the end of the chain.  The mask keeps the
    // proof of the index: the result is below Count for each word of the chain.  An index of
    // one element is the constant zero, which waits for nothing, so take with_held.
    template <std::size_t Count>
        requires(Count > 1 && (Count & (Count - 1)) == 0)
    [[nodiscard, gnu::always_inline]] Index<Count> hold(Index<Count> index) const noexcept {
        return Index<Count>::mask(index.raw() + zero_);
    }

    // Calls body with the same object, whose address the core knows only at the end of the
    // chain, and gives the result of body.  So each load of the object in body starts there.
    // The result borrows only from calls, so no reference to the object leaves the door.
    // Complexity: O(1), and the cost of body.
    template <class T, class Body>
        requires ::foundation::linear::LentCall<Body, T const&>
              && BorrowsOnlyFromCalls<detail::body_result_t<Body, T const&>> && FrameGates<Body>
    [[gnu::always_inline]] auto with_held(T const& object, Body&& body) const
        noexcept(::foundation::linear::LentNothrowCall<Body, T const&>) {
        T const* address = __builtin_addressof(object);
#if defined(__x86_64__)
        __asm__("add %1, %0" : "+r"(address) : "r"(zero_) : "cc");
#elif defined(__aarch64__)
        __asm__("add %0, %0, %1" : "+r"(address) : "r"(zero_));
#endif
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), *address);
    }
    template <class T, class Body>
        requires LinearBody<Body>
    void with_held(T const& object, Body&& body) const = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <class T, class Body>
        requires StoringBody<Body>
    void with_held(T const& object, Body&& body) const = delete(CRUCIBLE_STORING_BODY_REFUSAL);
};

}  // namespace foundation::core
