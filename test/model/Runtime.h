#pragma once

// The model checker: it runs a small concurrent program in each order of its
// steps and with each value that the memory model permits, and it stops at the
// first execution that fails.
//
//   explore(name, limits, body)
//       body(run) in each execution.  A failure reports its reason, the text of
//       its choices and its steps, and ends the process
//   search(limits, body)
//       the same, and a failure is a value
//   replay(limits, choices, body)
//       the one execution of the choices of a failure
//   check_orders(name, file, range, limits, body)
//       the search with each atomic operation of a range of a file in a weaker order
//   run.threads(bodies...)
//       one thread for each body, and the end of all of them
//   run.pick(count)
//       a number below count, and the search takes each one
//   run.require(condition, what)
//       a failure when the condition does not hold
//
// A test, in the file test/model/test_model_box.cpp
//   #include "Runtime.h"
//   namespace model = crucible::test::model;
//   int main() {
//       model::explore("one put and one take", {}, [](model::Run run) noexcept {
//           Box box{};
//           run.threads([&]() noexcept { box.put(7); },
//                       [&]() noexcept { run.require(box.take_or(7) == 7, "a take gives the value"); });
//       });
//   }
//   The line model_test(test_model_box) in test/model/CMakeLists.txt builds it.  Build
//   the preset tsan, and run ctest --test-dir build-tsan -L model.
//
// A program for a protocol
//   Make the object in the body, and begin with two threads of few operations and no
//   bound.  Call the code of the product, so the answer holds for it and not for a copy.
//   When it starts threads or maps memory, copy its steps and name its functions.
//   expect_success, expect_failure and expect_orders of test/model/Litmus.h do the rest:
//   - Write a wrong form for each rule of the protocol, with a template parameter that
//     leaves the rule out (Missing of test_model_pool_tickets.cpp).  Each one must fail,
//     and for its own reason.
//   - Write no wrong form for a weaker order.  expect_orders gives each operation and each
//     fence that one source file writes every weaker order, one at a time.
//   - Let the reader read plain data that the writer published.  A store with no release
//     order is then a data race, also when each value is right.
//   - Give each thread an end that a correct program reaches.  A lost wake is then a
//     thread that can take no step.
//   - Three threads most often need a bound of one preemption, because a test has ten
//     seconds.  Put a larger bound behind is_large_run, with its result and the date.
//   - A wait with a time is a futex wait with a deadline, and no read of a clock.  For a
//     loop that counts its turns, idle_pauses of the limits is necessary (a spin with a
//     count).
//
// The program
//   A test and the libraries of the base compile with -fsanitize=thread, and the
//   test links this runtime in place of libtsan.  The compiler turns each plain
//   access, each atomic operation and each fence into a call, and the runtime
//   defines these calls.  So the test runs the code of the product as it is, and only
//   the pause of a spin knows the checker.
//   The futex door, the raw futex wake and wait of a word of the base, the expedited
//   barrier of the process, malloc and free, and the hooks for the end of a thread are
//   calls of the runtime too
//   (test/model/Doors.cpp).  So is the pause of a spin in the unit
//   of the test (CRUCIBLE_SPIN_PAUSE of foundation/Platform.h).  A spin inside a
//   library of the base has the pause of the core, and it ends an execution with too
//   many steps.
//   The compiler calls memcpy, memmove, memset and memcmp for an access of some bytes.
//   These are functions of the base with the same instrumentation
//   (src/foundation/os/Memory.cpp).  A different function of the C library that reads
//   or writes memory of the program, such as strlen, gives the runtime no access.
//   An end of the process in the program, such as a contract that does not hold, is a
//   failure of the execution.  So is each other call of the base that takes state from
//   outside the program, such as a map of memory, a different system call and a read
//   of a clock or of the counter of the core.  The report names the call.
//
// The threads
//   A thread of the program is a fiber on the one thread of the process.  Each
//   fiber has a stack and a block of thread-local storage of its own.  The block
//   is the one of a real thread that sleeps in the kernel for ever, so the C
//   library made each part of it, and a switch of the fiber sets the thread
//   pointer.  So thread_local gives each fiber its own objects, such as the
//   identity of the thread.
//
// The start of an execution
//   Before each execution the runtime puts back the writable data of the program
//   and the thread-local block of each fiber, as they were at the start of
//   explore.  Thus a static or a thread_local of an execution never reaches the
//   next one.  malloc and free of an execution come from the runtime, which starts
//   again with the same bytes and the same addresses (test/model/Storage.h).  A local
//   variable with no initializer has the fill of the build.  The other state of the C
//   library does not go back, so a body calls no function that keeps state there.
//
// The steps
//   The search chooses the next thread before each atomic operation, each fence,
//   each futex call and each pause.  It chooses the message of each load, the
//   place of each store, the waiter of each wake, and the failure of a weak
//   compare-and-swap.  A plain access is no choice: two plain accesses whose
//   order counts are a race, and the runtime reports each race.
//
//   No execution has load buffering.  test/model/Memory.h names the types of the
//   base whose green test has this limit.
//
// The end of a wait
//   A turn of a spin that ends in a pause and stored nothing did no work.  The
//   same execution without that turn is one more execution of the search.  So a
//   pause stops the thread, and the search leaves the execution out when the turn
//   read an old message.  A spin whose condition never comes true is a failure.
//   A pause with no load after the pause before it, as in a back-off, does nothing.
//   A turn that stored a value also goes on, when one of the cells that it read has a
//   new message.
//   A futex wait sleeps until a wake, or until its deadline when it has one: the
//   search can end such a wait at each step.  A wake gives the sleeper no
//   knowledge of the waker, because the manual of futex promises none.  When no
//   thread can take a step and one of them did not end, the execution fails.  That
//   is a deadlock or a lost wake.
//
// A spin with a count
//   A spin can also end because it counts its turns, such as one that polls a flag 32
//   times and then sleeps.  Its last turn does its work with no new message.  A pause that
//   waits for a message then hides each execution in which the thread gives up while the
//   others go on, and these are the ones that lose a wake.  So a test of such a program
//   gives a count: idle_pauses of the limits is the most pauses of one thread at one place
//   that go on at once, over its whole life.  Only a pause after an operation counts.
//   A test that forgets the count, or gives one that is too small, fails.  After the
//   search, the runtime lets the thread of each pause go on alone with no new message.
//   When the thread leaves its loop, the failure names the count that the limits need
//   (test/model/SpinProbe.h).
//
// The replay
//   After a failure the runtime runs the same execution again, and it prints each
//   step with its line in the source.  The text of the choices, in
//   CRUCIBLE_MODEL_REPLAY of the environment, does the same at a later time.

#include "Search.h"

#include <fixy/Core.h>
#include <foundation/core/CallRef.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::model {

// A part of a search with a bound of the preemptions.  A search that takes too long for one
// test splits into count parts, each in a test of its own.
//
// A place of an execution is a turn at which the thread of the last step can go on and a
// different thread can go too.  The places have the numbers 0, 1, 2 and so on.  The part
// index takes the executions whose first preemption is at a place with the rest index after
// the division by count.  Each part also takes the executions with no preemption.  So the
// parts together take each execution of the whole search, for each count, and they have
// nearly the same size.
struct SearchPart final {
    std::uint16_t index = 0;
    // The count 0 is the whole search.
    std::uint16_t count = 0;

    [[nodiscard]] constexpr bool is_whole() const noexcept { return count == 0; }
};

// The bounds of a search.  An explore that meets one of them ends the process,
// because its answer would hold for a part of the executions only.
struct Limits final {
    static constexpr std::uint32_t kNoBound = ~std::uint32_t{0};

    std::uint64_t executions = 1000000;
    // The preemptions of one execution: the turns that go to a different thread while the
    // thread of the last step can go on.  A search with a bound says something about the
    // executions with at most so many of them, and nothing about the others.  So a test
    // with a bound names it.  It takes each order of the steps, with no reduction.
    std::uint32_t preemptions = kNoBound;
    // The futex waits of one thread that a signal can end.
    std::uint32_t interrupted_waits = 0;
    // The weak compare-and-swaps of one thread that can fail for no reason.
    std::uint32_t weak_failures = 0;
    // The pauses of one thread at one place that go on at once (a spin with a count).
    std::uint32_t idle_pauses = 0;
    // False makes the search take each order of the steps (test/model/Operation.h).
    bool is_reduced = true;
    // True gives each read of the counter of the core the value zero, for a program whose
    // waits only count the signs of a lost core, such as a back-off.  The search then has
    // no execution in which a wait ends because of its time.  False makes such a read a
    // failure.
    bool is_counter_still = false;
    // True lets the deadline of a futex wait pass only when no thread can take a step and no
    // spin waits.  So a wait that ends at its deadline missed its wake, and a program can
    // refuse that end.  False lets each deadline pass at each step.
    bool has_far_deadlines = false;
    // True makes a block of the heap that is live at the end of an execution a failure, for a
    // program that ends each of its owners.
    bool refuses_lost_blocks = false;
    // The part of the search that runs.  It needs a bound of the preemptions, because a search
    // with no bound leaves out the executions that are equal to one before.
    SearchPart part{};
};

using ReasonText = ::fixy::FixedText<256>;

// An execution that failed: the reason, and the choices that run it again.
struct Failure final {
    ReasonText reason{};
    ChoiceText choices{};
};

// What a search did, and its failure when it met one.  repeats counts the
// executions that stopped because the search ran them before in a different order.
struct Explored final {
    std::uint64_t executions = 0;
    std::uint64_t repeats = 0;
    std::uint64_t steps = 0;
    ::fixy::Option<Failure> failure{};
};

// The orders with no failure of a check of the orders, one line for each.
using OrderText = ::fixy::FixedText<4096>;

// The functions of a source file whose orders a check takes, in the sequence of the file:
// from the function `from` up to the function `until`, which is not a part of it.  With no
// name, the check begins with the first function or ends after the last one.  Two tests
// that share one name take each order of the file together.
struct OrderRange final {
    ::fixy::TextView from{};
    ::fixy::TextView until{};
};

// How a wait on a futex word ended.
enum class SleepEnd : std::uint8_t {
    woken,
    word_changed,
    interrupted,
    deadline_passed,
};

// The place of an operation in the program: the return address of its call.
struct SiteTag final {};
using Site = ::fixy::Id<SiteTag, std::uint64_t>;

// A place in the memory of the program, as a number (test/model/ProgramMemory.h).
struct AddressTag final {};
using Address = ::fixy::Id<AddressTag, std::uint64_t>;

// A function that runs at the end of a thread, and its argument.
struct ExitHook final {
    Address call{std::uint64_t{0}};
    Address argument{std::uint64_t{0}};
};

using BodyRef = ::foundation::core::CallRef<void() noexcept>;

// The most threads that a body starts at one time.
inline constexpr std::size_t kStartedThreads = 4;

namespace detail {

#define CRUCIBLE_MODEL_EXPORT [[gnu::visibility("default")]]

[[nodiscard]] CRUCIBLE_MODEL_EXPORT Explored search_(Limits limits, BodyRef const& body) noexcept;
[[nodiscard]] CRUCIBLE_MODEL_EXPORT ::fixy::Option<Failure> replay_(Limits limits, ::fixy::TextView choices,
                                                                    BodyRef const& body) noexcept;
CRUCIBLE_MODEL_EXPORT Explored explore_(::fixy::TextView name, Limits limits, BodyRef const& body) noexcept;
[[nodiscard]] CRUCIBLE_MODEL_EXPORT OrderText check_orders_(::fixy::TextView name, ::fixy::TextView file,
                                                            OrderRange range, Limits limits,
                                                            BodyRef const& body) noexcept;
[[nodiscard]] CRUCIBLE_MODEL_EXPORT std::uint32_t pick_(std::uint32_t count) noexcept;

// Starts a thread of the execution that runs body.  body lives until the
// join_threads_ that follows, which waits for the end of each started thread.
CRUCIBLE_MODEL_EXPORT void start_thread_(BodyRef const& body) noexcept;
CRUCIBLE_MODEL_EXPORT void join_threads_() noexcept;

// Ends the execution with a failure.
[[noreturn]] CRUCIBLE_MODEL_EXPORT void fail_(::fixy::TextView reason) noexcept;

[[nodiscard]] CRUCIBLE_MODEL_EXPORT bool is_running_() noexcept;

// The two calls of a futex word, whose address names it (test/model/Doors.cpp).
[[nodiscard]] CRUCIBLE_MODEL_EXPORT SleepEnd futex_wait_(Address word, std::uint32_t expected, bool has_deadline,
                                                         Site site) noexcept;
[[nodiscard]] CRUCIBLE_MODEL_EXPORT std::uint32_t futex_wake_(Address word, std::uint32_t count, Site site) noexcept;

// The expedited barrier of the process, which the fence of fixy/concurrent/AsymmetricFence.h
// takes from the kernel.
CRUCIBLE_MODEL_EXPORT void run_process_barrier_(Site site) noexcept;

// malloc and free of an execution.  release_block_ gives false for a block that the
// runtime did not give.
[[nodiscard]] CRUCIBLE_MODEL_EXPORT Address take_block_(std::size_t size, std::size_t alignment) noexcept;
[[nodiscard]] CRUCIBLE_MODEL_EXPORT bool release_block_(Address block, Site site) noexcept;

// Runs hook at the end of the thread, in place of an earlier one.
CRUCIBLE_MODEL_EXPORT void set_exit_hook_(ExitHook hook) noexcept;

// Fails the execution, because the program calls a function that the runtime does
// not model.
[[noreturn]] CRUCIBLE_MODEL_EXPORT void refuse_call_(::fixy::TextView call) noexcept;

}  // namespace detail

// The execution that a body runs in.
class Run final {
public:
    // Runs each of bodies in a thread of its own, and returns when all of them
    // ended.  Each write of a body happens before the return.
    template <class... Bodies>
        requires(sizeof...(Bodies) >= 1 && sizeof...(Bodies) <= kStartedThreads)
    void threads(Bodies&&... bodies) const noexcept {
        // One full expression holds each BodyRef until the join.
        ((detail::start_thread_(BodyRef{bodies}), ...), detail::join_threads_());
    }

    // A number below count.  The search takes each one, so one body can hold some
    // programs.
    [[nodiscard]] std::uint32_t pick(std::uint32_t count) const noexcept { return detail::pick_(count); }

    // Fails the execution when the condition does not hold.
    void require(bool condition, ::fixy::TextView what) const noexcept {
        if (!condition) detail::fail_(what);
    }

private:
    template <class Body>
    friend Explored explore(::fixy::TextView name, Limits limits, Body const& body) noexcept;
    template <class Body>
    friend Explored search(Limits limits, Body const& body) noexcept;
    template <class Body>
    friend ::fixy::Option<Failure> replay(Limits limits, ::fixy::TextView choices, Body const& body) noexcept;
    template <class Body>
    friend OrderText check_orders(::fixy::TextView name, ::fixy::TextView file, OrderRange range, Limits limits,
                                  Body const& body) noexcept;
    Run() noexcept = default;
};

// Runs body(run) in each execution.  A failure ends the process, with its report.
template <class Body>
Explored explore(::fixy::TextView name, Limits limits, Body const& body) noexcept {
    auto call = [&body]() noexcept { body(Run{}); };
    return detail::explore_(name, limits, BodyRef{call});
}

// Runs body(run) in each execution up to the first failure, and gives it.
template <class Body>
[[nodiscard]] Explored search(Limits limits, Body const& body) noexcept {
    auto call = [&body]() noexcept { body(Run{}); };
    return detail::search_(limits, BodyRef{call});
}

// Runs the one execution of choices, and gives its failure.
template <class Body>
[[nodiscard]] ::fixy::Option<Failure> replay(Limits limits, ::fixy::TextView choices, Body const& body) noexcept {
    auto call = [&body]() noexcept { body(Run{}); };
    return detail::replay_(limits, choices, BodyRef{call});
}

// Gives each atomic operation of the range of the source file a weaker order, one at a time,
// and searches body with it.  A failure shows that body needs the order.  The text has a
// line for each operation with a weaker order that gives no failure, such as
// "take: load acquire: relaxed".  Such a line is a question and no permission: body is
// small, and a larger program or a different use can need the order.
template <class Body>
[[nodiscard]] OrderText check_orders(::fixy::TextView name, ::fixy::TextView file, OrderRange range, Limits limits,
                                     Body const& body) noexcept {
    auto call = [&body]() noexcept { body(Run{}); };
    return detail::check_orders_(name, file, range, limits, BodyRef{call});
}

}  // namespace crucible::test::model
