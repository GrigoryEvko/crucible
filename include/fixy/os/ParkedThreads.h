#pragma once

// Threads that stay between the calls of a thread door, so a call whose bodies wait on
// each other starts no new thread.
//
//   ParkedThreads<8> threads = mint_parked_threads<8>(ctx, options);
//                       the owner of at most 8 threads.  It starts none of them
//   run_joined(ctx, threads, bodies...)
//   run_beside(ctx, threads, body, continuation)
//   run_beside_each(ctx, threads, count, body, continuation)
//   run_beside_rights(ctx, threads, rights, body, continuation)
//                       the doors of fixy/os/ThreadTasks.h on the threads of the owner
//   mint_permission_fork<Children...>(ctx, threads, parent, bodies...)
//                       the fork of fixy/concurrent/PermissionFork.h on them
//
// Seats
//   The owner has Max seats, and a seat holds one thread or none.  A call takes one free
//   seat for each of its bodies, from the first seat on.  It starts a thread for each of
//   these seats that has none.  When each seat has a thread, the call gives each thread its
//   body.  So a body never waits for a body that has no thread, and a start that fails runs
//   no body (the errors of fixy/os/ThreadTasks.h).  A thread that started for such a call
//   stays for the next one.
//
//   Two bodies of one call never share a thread, so bodies that wait on each other end.
//   This is the difference to the pool of fixy/concurrent/PoolHost.h.  A worker of that
//   pool takes the work of another one while it waits, and its two bodies then share a
//   stack.  The pool refuses bodies that can wait on each other for that reason.
//
//   A call that finds fewer free seats than bodies goes whole to new threads with the
//   options of the owner, as a call with these options does.  This occurs for a call that
//   the continuation of another call makes, and for a thread that ends itself at that
//   moment.  A call whose type states more bodies than Max does not compile.
//
// Why the caller states the owner
//   A thread keeps its thread storage between two bodies.  The base clears its own part,
//   but it cannot clear the part of other code, such as the grad mode of PyTorch or a
//   thread_local of a library.  A body could then compute with a mode that an earlier body
//   left, and no type and no test would show it.  So no door of the base keeps threads in
//   silence.  The caller mints the owner, and it knows which foreign code its bodies run.
//   A call with ThreadOptions starts new threads.
//
//   The owner saves the starts of each call after the first one.  Its first call starts the
//   threads, and its end wakes and joins them.  So one single call takes ThreadOptions.
//
// State of a thread at the start of a body
//   The floating-point control is the one of the caller at the call, and no exception flag is
//   set.  A thread whose body left another control in the register ends after the body.  When
//   the control of the caller is not the one of the thread, the body runs in a frame of the
//   register.  The end of the frame gives the thread its control back, so the thread stays.
//   The memory policy has no answer of an earlier body (fixy/os/LocalMemoryPolicy.h).
//   The heap, the thread slot, the record of the session watch and the thread cells of
//   foundation/ThreadLocalRef.h are those of a new thread.  The thread ends them after each
//   body, before the join returns, as a thread does at its end.
//   The scheduling policy, the nice value, the CPUs, the memory policy, the signal mask and
//   the name are those that a new thread would have.  The mark of fixy/os/ThreadMark.h shows
//   each change that a door of the base made.  When a body changed one of them, its thread
//   ends after the body, and the next call starts a new one.  When the calling thread changed
//   one of its own since it started the threads, a call ends the thread of each seat that it
//   takes, and it starts a new one.  So a call with no change makes no system call for this
//   state.  A change that foreign code makes with a call of its own is not seen.
//
//   The CPUs follow the options of the owner.  Under OneCpuEach, seat k takes the CPU k of
//   the mask, and the count starts again behind the last CPU.  So with more seats than CPUs,
//   a call that skips a busy seat can put two of its bodies on one CPU, while another CPU has
//   none.  With at most one seat for each CPU, each body has a CPU of its own.
//   A call of this owner claims no core for bodies that talk (the threads that
//   talk of fixy/os/ThreadTasks.h).  The threads begin near the caller, and each wake finds
//   a CPU near the last one.
//
// Park
//   A thread with no body spins for the time of a doze, and then it sleeps on the word of
//   its seat (fixy/os/SeatTurns.h).  The spin outlasts a call whose other threads slept, so
//   calls that follow each other find each thread awake.  With a spin shorter than the wake
//   of one thread, one late thread would send each other one to sleep, in each call again.
//
// Memory
//   A program with no owner holds nothing.  An owner holds six cache lines for each seat, with
//   the frame of the thread in them.  A parked thread holds its kernel stack and the pages of
//   its stack that its bodies touched.  It holds no heap, and its start and its join take
//   nothing from the heap.  After the time of the owner with no call, kKeptIdle as the
//   preset value, the thread ends itself.  It joins the thread that ended itself before it,
//   and the stack of that one goes back.  A call joins each ended thread of the seats that it
//   took, before it returns.  So an owner with no call holds at most one ended thread.  The
//   next call starts the threads again.
//
// End of a thread in a body
//   A body can end its thread itself, through pthread_exit or a cancel.  The end of the
//   thread then counts as the end of the body.  The call joins that thread before it returns,
//   as a call on new threads does, so each destructor of a thread key ran by then.  The seat
//   takes a new thread at its next call.  The thread of a seat keeps the one record of its
//   end for that (run_last_at_thread_exit of foundation/os/ThreadExit.h).  So a body on a
//   parked thread cannot keep a StartReport, and keep_to_the_end gives false there.
//
// Life
//   One thread uses the owner, which states thread_bound{} of foundation/Transfer.h.  So no
//   body of a door can capture it, and no two threads take one seat.  A body that makes
//   calls of its own uses new threads, or it mints an owner in its frame.  The owner does
//   not move, because its threads read their seats.  Its end tells each thread to leave and
//   joins it.  A call borrows the owner until its join, so no thread ends in a call.
//
// Fork of the process
//   A child of fork() has none of the threads.  Each call in the child starts new threads,
//   as a call with ThreadOptions does, and the end of the owner joins nothing there (the
//   fork of fixy/os/OwnedThread.h).  A child of a fork in a body holds only the thread of that
//   body.  The thread ends when the body returns, and the child ends with it, as on a new
//   thread.  A child of a fork in a continuation ends with the reason when the continuation
//   returns (the fork beside the threads of a call of fixy/os/ThreadTasks.h).
//
// This header is in the layer X3_os of utils/rule-table.txt.  The bodies are in
// src/fixy/os/ParkedThreads.cpp.

#include <fixy/os/OwnedThread.h>
#include <fixy/os/SeatTurns.h>
#include <fixy/os/ThreadMark.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Id.h>
#include <foundation/core/List.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/FpControl.h>
#include <foundation/os/SleeperWord.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::thread {

// The time with no call after which a parked thread ends (the memory).
inline constexpr ::foundation::os::SleepMilliseconds kKeptIdle = ::foundation::os::SleepMilliseconds::constant<1000>();

namespace detail {

// Which part of the state of a thread counts for a compare: with its CPUs, or without them,
// when the options of the owner state the CPUs of the threads.
enum class CountsCpus : std::uint8_t {
    no,
    yes,
};

// The kernel state of the calling thread at one time, for a later compare on that thread
// (the state of a thread).
class KeptThreadState final {
public:
    // Complexity: one system call.
    KeptThreadState() noexcept = default;

    // Takes the state of now.
    void renew() noexcept;

    // True when no door of the base changed the state since then.  A start of threads takes
    // other CPUs for a moment and gives the earlier ones back, so a new pin event alone asks
    // the kernel for the CPUs.  Complexity: two loads, and one system call after a pin event.
    [[nodiscard]] bool still_holds(CountsCpus counts) noexcept;

    // Takes the mark behind a start that this owner made, which gave the CPUs back.
    void skip_own_start() noexcept { mark_ = read_thread_mark(); }

    // False in a child of a fork that came after the constructor.  Complexity: one load.
    [[nodiscard]] bool is_in_its_process() const noexcept { return ::foundation::os::current_fork_epoch() == epoch_; }

private:
    ::foundation::algebra::lattices::AffinityMask cpus_{read_starter_cpus()};
    ThreadMark mark_{read_thread_mark()};
    ::foundation::os::ForkEpoch const epoch_{::foundation::os::current_fork_epoch()};
};

// The bodies of a call that have not ended.
struct BodiesLeft final {
    std::uint32_t raw = 0;

    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw != 0; }
};

// One call on parked threads, in the frame of its door.  The door waits for the last body,
// so each thread that counts its end finds the call.  Its doors are atomics, and the control
// has one value from the constructor on, so two threads can use the call at the same time.
// Each thread writes the count of the bodies, and the caller spins on it.  So the call has a
// cache line of its own, whatever else stands in the frame of the door.
class alignas(64)[[= ::foundation::transfer::synchronized{}]] ParkedCall final : ::foundation::Pinned<ParkedCall> {
public:
    // The calling thread builds the call, so the control is the one of the caller.
    ParkedCall() noexcept = default;

    // Sets the count of the bodies, before the first one can end.
    void expect_bodies(std::uint32_t count) const noexcept { left_.restart(BodiesLeft{count}); }

    // The end of one body as a call.  It is the last use of this object by the thread of the
    // body.
    [[nodiscard]] ::foundation::core::ErasedCall count_end() const noexcept { return count_end_; }

    // Waits for the end of the last body.  The caller posts the open envelopes of its heap
    // before it sleeps, as a join does.
    void wait(::foundation::core::Alloc alloc) const noexcept;

    [[nodiscard]] ::foundation::os::FpControlWord control() const noexcept { return control_; }

private:
    static void step_down_(ParkedCall& call) noexcept { static_cast<void>(call.left_.step_down()); }

    // Mutable, because each door is const: the caller and the threads share the call.
    mutable ::foundation::os::SleeperWord<BodiesLeft> left_{};
    std::uint32_t const pad_ = 0;
    ::foundation::os::FpControlWord const control_{::foundation::os::FpControlWord::read_control()};
    ::foundation::core::ErasedCall const count_end_{::foundation::core::ErasedCall::of<&ParkedCall::step_down_>(*this)};
};

class ParkedSeat;

// The number of a state of the calling thread, from which the threads of an owner start.  Each
// change of that state gives the next number.
using StarterNumber = ::foundation::core::Id<struct StarterNumberTag, std::uint32_t>;

// The name of one thread of an owner: the position of its seat, and the count of the starts
// on that seat with its own.  No start has the count 0, so the empty value names no thread.
struct ThreadOfSeat final {
    std::uint32_t position = 0;
    std::uint32_t start = 0;

    [[nodiscard]] constexpr bool names_no_thread() const noexcept { return start == 0; }
    [[nodiscard]] friend constexpr bool operator==(ThreadOfSeat const&, ThreadOfSeat const&) noexcept = default;
};

// The thread of an owner that ended itself last (the memory).  Each thread that ends itself
// puts its name here and joins the thread whose name it finds.  So at most one of them waits
// for a join, also when all of them end at the same time, and the stack of each other one goes
// back.
//
// The name holds the count of the starts, because a call can join the thread found and start a
// younger one on the same seat.  That one can end itself too, and it can join this thread at
// the same time.  A thread joins only the thread of the name that it found.  That thread put
// its name here before, so no two threads wait for each other.
class[[= ::foundation::transfer::synchronized{}]] LastRetired final : ::foundation::Pinned<LastRetired> {
public:
    LastRetired() noexcept = default;

    // Puts the name of a thread that ended itself here, and gives the name before it.
    // Complexity: one exchange.
    [[nodiscard]] ThreadOfSeat replace(ThreadOfSeat own) const noexcept { return last_.exchange_acq_rel(own); }

private:
    // Mutable, because the door is const: each thread of the owner calls it.
    mutable ::foundation::core::Atomic<ThreadOfSeat> last_{ThreadOfSeat{}};
};

// What the seats of one owner share.  It has one value from the mint on, apart from the name
// in last_retired, and it lives as long as the seats.
struct SeatsInCommon final {
    // The tag for the posts of the joins, from the context of the mint.
    [[no_unique_address]] ::foundation::core::Alloc const alloc;
    ThreadOptions const options;
    ::foundation::os::SleepMilliseconds const keep;
    // The seats of the owner, where the position of a name counts.
    ::foundation::core::View<ParkedSeat> const seats;
    LastRetired const last_retired{};
};

// The place of one thread.  The turns of fixy/os/SeatTurns.h order the call and the thread,
// and the plain fields belong to the side whose turn it is:
//   1. The call writes the work, the count of its end and its control, and then it gives the
//      body.
//   2. The thread reads the three, runs the body, and ends its turn.  It then counts the end
//      of the body, and it reads the fields no more.
//   3. The call waits for the count, and it gives the seat back.
// So the class states synchronized{} (foundation/Transfer.h), and each other thread writes a
// plain field only through a Claim, which is the proof of the right.  The thread is the last
// member, so it ends before each other part.
class alignas(64)[[= ::foundation::transfer::synchronized{}]] ParkedSeat final : ::foundation::Pinned<ParkedSeat> {
public:
    // The right of one call to one seat, from the claim to the end of the call.  It is linear
    // and owes its consume, so each path of a door gives the seat back, and it gives it back
    // one time.
    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                       [[= ::foundation::transfer::thread_bound{}]] Claim final {
    public:
        Claim(Claim const&) = delete("a seat has one holder.  A copy would give it back two times");
        Claim& operator=(Claim const&) = delete("a seat has one holder.  A copy would give it back two times");
        constexpr Claim(Claim&& source) noexcept : seat_{source.seat_}, position_{source.position_} {
            source.seat_ = nullptr;
        }
        Claim& operator=(Claim&&) = delete("an assignment over a claim would lose the seat that it holds");
        constexpr ~Claim() {}

        // The position of the seat in its owner, from 0.
        [[nodiscard]] constexpr std::uint32_t position() const noexcept { return position_; }

        // True when the seat has no thread that can take a body, or one that started from an
        // earlier state of its starter.
        [[nodiscard]] bool needs_thread(StarterNumber starter) const noexcept;

        // True when the thread of the name ended itself and waits for its join.
        [[nodiscard]] bool holds_ended_thread(ThreadOfSeat name) const noexcept;

        // Starts a thread for a seat that needs one, after the end and the join of the one
        // before it.  The seat keeps the borrow of what the seats share.  Complexity: one
        // start, and one join for a thread before it.
        [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
        start_thread(SeatsInCommon const& common CRUCIBLE_LIFETIMEBOUND, StarterNumber starter) const noexcept;
        void start_thread(SeatsInCommon const&&, StarterNumber) const =
            delete("the seat keeps a borrow of what the seats share, and a temporary ends with the full expression");

        // Ends the thread of the seat, and joins it.  A seat with no thread stays as it is.
        void end_thread() const noexcept;

        // Gives the thread of the seat its body: the work, in the control of the caller, and
        // then the count of its end.  The objects of the two calls live until the wait of the
        // call returned.  Complexity: one exchange, and one system call for a thread that
        // sleeps.
        void call(::foundation::core::ErasedCall work CRUCIBLE_LIFETIMEBOUND,
                  ::foundation::core::ErasedCall count_end CRUCIBLE_LIFETIMEBOUND,
                  ::foundation::os::FpControlWord control) const noexcept;

        // Gives the seat back after a call, also after one that did not use it.  A thread of
        // the seat that ended is joined first.  So a call leaves no ended thread behind, and
        // each destructor of the keys of that thread ran before the call returns.  Complexity:
        // one load and one exchange, and one join for an ended thread.
        void join_and_give_back() && noexcept;

        // Gives the seat back with no join.  A thread that ends itself uses it, because it joins
        // by the name alone (LastRetired), and so does the end of the owner behind its join.
        void give_back() && noexcept;

    private:
        friend class ParkedSeat;
        constexpr Claim(ParkedSeat& seat, std::uint32_t position) noexcept
            : seat_{__builtin_addressof(seat)}, position_{position} {}

        ParkedSeat* seat_ = nullptr;
        std::uint32_t position_ = 0;
    };

    ParkedSeat() noexcept = default;
    ~ParkedSeat() = default;

    // The right to the seat, or no value when a call or the thread itself holds it.  The
    // position is the one of the seat in its owner.  The one atomic step gives the right to
    // one thread, which holds it until it gives the claim back.  Complexity: one
    // compare-and-swap.
    [[nodiscard]] ::foundation::core::Option<Claim> try_claim(std::uint32_t position) noexcept;

    // The same right for the end of the owner, which waits while a thread that ended itself
    // joins the thread of this seat.
    [[nodiscard]] Claim claim(std::uint32_t position) noexcept;

    // Tells the thread to end, with no wait for it.  Only the end of the owner calls it.
    void ask_to_leave() const noexcept { turns_.ask_to_leave(); }

private:
    // The last act of a thread that ended itself and that holds the right to its seat.  It
    // gives the right back, and then it leaves its name in last_retired, so the thread that
    // finds the name finds the right free.  A call can hold the seat found, and then that call
    // joins the thread.  Complexity: some atomic operations and at most one join.
    void retire_() noexcept;

    // The life of the thread: it serves the calls until it has to leave, until its time with
    // no call passed, or until a body changed its state.
    static void serve_(ParkedSeat& seat) noexcept;

    // Runs the body of a call and ends what it left, and tells whether the thread stays.
    [[nodiscard]] SeatTurn run_body_(KeptThreadState& state_of_start) noexcept;

    // The end of the thread, also through a call of the C library in a body.
    static void tell_the_end_(ParkedSeat& seat) noexcept;

    // The stop hook of the OwnerThread, which then joins.
    void request_stop_() noexcept { turns_.ask_to_leave(); }

    // Mutable, because the one public door is const: two threads can call it.
    mutable SeatTurns turns_{};
    // The body that a call gave.
    ::foundation::core::ErasedCall work_{};
    ::foundation::core::ErasedCall count_end_{};
    ::foundation::os::FpControlWord control_{::foundation::os::FpControlWord::read_control()};
    // Only the thread reads and writes it.
    bool is_in_body_ = false;
    // The state of its starter that the thread took.  The holder of the right uses it.
    StarterNumber starter_{0};
    ::foundation::core::ErasedCall const end_{::foundation::core::ErasedCall::of<&ParkedSeat::tell_the_end_>(*this)};
    // The start of a thread sets it.
    SeatsInCommon const* common_ = nullptr;
    // The name of the thread.  Only a holder of the right writes it, after the join of the
    // thread before, so the thread reads its own name at each time of its life.
    ThreadOfSeat name_{};
    // The frame of the thread.  So a thread that ends itself and joins the one before it
    // touches no heap (the memory).
    PlacedFrame frame_{};
    OwnerThread<ParkedSeat> thread_{};
};

// The two claims are inline, so a call takes its seats with no call of a function.
inline ::foundation::core::Option<ParkedSeat::Claim> ParkedSeat::try_claim(std::uint32_t position) noexcept {
    if (!turns_.try_claim()) return ::foundation::core::none;
    return ::foundation::core::Option<Claim>::some(Claim{*this, position});
}

inline ParkedSeat::Claim ParkedSeat::claim(std::uint32_t position) noexcept {
    turns_.claim(::foundation::os::kShortSpin);
    return Claim{*this, position};
}

// The parts of an owner that do not depend on the count of its seats.
class ParkedSource final {
public:
    // The seats are those of the owner that holds this object.
    ParkedSource(::foundation::core::Alloc alloc, ThreadOptions const& options,
                 ::foundation::os::SleepMilliseconds keep, ::foundation::core::View<ParkedSeat> seats) noexcept
        : common_{.alloc = alloc, .options = options, .keep = keep, .seats = seats} {}

    // Compares the calling thread with its state at the call before.  After a change, each
    // seat gets a new thread at the next call that takes it (the state of a thread), also a
    // seat that another call holds now.  False in a child of a fork, where the threads of the
    // seats do not run.  Complexity: two loads for a thread with no change, and one system
    // call for one that set its CPUs.
    [[nodiscard]] bool try_begin_call() noexcept;

    // Starts new threads for a call that takes no seat, with the options of the owner.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start_new_threads(::foundation::core::View<thread_task> tasks) const noexcept {
        return start_thread_tasks(tasks, common_.options, common_.alloc);
    }

    // Starts the thread of a claimed seat that needs one.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    fill_seat(ParkedSeat::Claim const& claim) noexcept;

    // Ends each thread and joins it, at the end of the owner.  All of them get the word before
    // the first join, so they end at the same time.  Nothing happens in a child of a fork.
    void end_threads() const noexcept;

private:
    SeatsInCommon const common_;
    // The state that a new thread takes from the thread that uses the owner, and its number.
    KeptThreadState starter_{};
    StarterNumber starter_number_{0};
};

}  // namespace detail

template <std::size_t Max>
    requires ParkedCount<Max>
class ParkedThreads;

// The authority to keep threads: a context that starts threads and joins them, and a count
// of the seats.
template <typename Ctx, std::size_t Max>
concept CtxParksThreads = CtxStartsThreads<Ctx> && ParkedCount<Max>;

// Gives the owner of at most Max parked threads with the options (the seats).  It starts no
// thread, so it cannot fail, and the first call pays its starts.  A thread ends after the
// time keep with no call.  Complexity: linear in Max, and one system call.
template <std::size_t Max, typename Ctx>
    requires CtxParksThreads<Ctx, Max>
[[nodiscard]] ParkedThreads<Max> mint_parked_threads(Ctx const& ctx, ThreadOptions const& options,
                                                     ::foundation::os::SleepMilliseconds keep = kKeptIdle) noexcept;

namespace detail {

template <std::size_t Max>
class SeatedThreads;

}  // namespace detail

// The owner of some parked threads (the life).
template <std::size_t Max>
    requires ParkedCount<Max>
class [[nodiscard]][[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]]
    ParkedThreads final : ::foundation::Pinned<ParkedThreads<Max>> {
public:
    // The threads of one call on the owner (the threads of a call of fixy/os/ThreadTasks.h).
    using CallThreads = detail::SeatedThreads<Max>;
    // The most bodies of one call.
    static constexpr std::size_t most_bodies = Max;

    ParkedThreads(ParkedThreads const&) = delete("each parked thread reads its seat at one address");
    ParkedThreads& operator=(ParkedThreads const&) = delete("each parked thread reads its seat at one address");

    ~ParkedThreads() { source_.end_threads(); }

private:
    friend class detail::SeatedThreads<Max>;
    template <std::size_t Count, typename Ctx>
        requires CtxParksThreads<Ctx, Count>
    friend ParkedThreads<Count> mint_parked_threads(Ctx const& ctx, ThreadOptions const& options,
                                                    ::foundation::os::SleepMilliseconds keep) noexcept;

    template <typename Ctx>
    ParkedThreads(Ctx const& ctx, ThreadOptions const& options, ::foundation::os::SleepMilliseconds keep) noexcept
        : source_{::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx), options,
                  keep, ::foundation::core::detail::view_of_array_(seats_)} {}

    detail::ParkedSource source_;
    detail::ParkedSeat seats_[Max]{};
};

template <std::size_t Max, typename Ctx>
    requires CtxParksThreads<Ctx, Max>
ParkedThreads<Max> mint_parked_threads(Ctx const& ctx, ThreadOptions const& options,
                                       ::foundation::os::SleepMilliseconds keep) noexcept {
    return ParkedThreads<Max>{ctx, options, keep};
}

namespace detail {

// The threads of one call on the seats of an owner, with the doors of NewThreads of
// fixy/os/ThreadTasks.h.  A call with no claim went to new threads.
template <std::size_t Max>
class SeatedThreads final {
public:
    SeatedThreads() noexcept = default;
    SeatedThreads(SeatedThreads const&) = delete("the threads of a call read it at one address");
    SeatedThreads& operator=(SeatedThreads const&) = delete("the threads of a call read it at one address");
    // The end of a call drops no claim: a claim that no path gave back ends the process.
    [[= ::foundation::linear::drop_door{}]] ~SeatedThreads() {
        std::move(claims_).expect_empty("each path of a thread door gives its seats back");
    }

    void join_one(thread_task& task, ::foundation::core::Alloc alloc) noexcept {
        join(::foundation::core::detail::view_of_object_(task), alloc);
    }

    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start(::foundation::core::View<thread_task> tasks, ParkedThreads<Max>& threads,
          ::foundation::core::Alloc /*alloc*/) noexcept {
        ::foundation::core::View<ParkedSeat> const seats = ::foundation::core::detail::view_of_array_(threads.seats_);
        if (!threads.source_.try_begin_call() || !try_claim_(seats, tasks.size()))
            return threads.source_.start_new_threads(tasks);
        for (ParkedSeat::Claim const& claim : claims_) {
            ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const filled =
                threads.source_.fill_seat(claim);
            if (filled.is_err()) [[unlikely]] {
                give_back();
                return filled;
            }
        }
        call_.expect_bodies(static_cast<std::uint32_t>(claims_.size()));
        // The first body can end before the last one starts, and its count takes the line of the
        // call from this thread.  So the two values are read before the first body starts.
        ::foundation::core::ErasedCall const count_end = call_.count_end();
        ::foundation::os::FpControlWord const control = call_.control();
        std::size_t position = 0;
        for (ParkedSeat::Claim const& claim : claims_) {
            for (auto const task : tasks.get(position))
                claim.call(task->work, count_end, control);
            ++position;
        }
        return ::foundation::core::Unit{};
    }

    void join(::foundation::core::View<thread_task> tasks, ::foundation::core::Alloc alloc) noexcept {
        if (claims_.size() == 0) {
            join_thread_tasks(tasks, alloc);
            return;
        }
        call_.wait(alloc);
    }

    // Gives the seats back, after the join or when no body ran.
    void give_back() noexcept {
        while (claims_.size() != 0)
            claims_.take_last().expect("the test above found a claim").join_and_give_back();
    }

private:
    // Claims the first free seats, one for each body.  False when there are fewer, and the
    // call then holds none.
    [[nodiscard]] bool try_claim_(::foundation::core::View<ParkedSeat> seats, std::size_t bodies) noexcept {
        std::uint32_t position = 0;
        for (ParkedSeat& seat : seats) {
            if (claims_.size() == bodies) break;
            seat.try_claim(position).match(
                [this](ParkedSeat::Claim claim) noexcept {
                    static_cast<void>(claims_.append(std::move(claim)).expect("an owner has at most Max seats"));
                },
                []() noexcept {});
            ++position;
        }
        if (claims_.size() == bodies) return true;
        give_back();
        return false;
    }

    ParkedCall call_{};
    ::foundation::core::FixedList<ParkedSeat::Claim, Max> claims_{};
};

}  // namespace detail

// run_joined of fixy/os/ThreadTasks.h on the threads of an owner.  The bodies, their
// contexts, the values and the errors are those of that door.
template <typename Ctx, std::size_t Max, typename... Bodies, ::foundation::brand::IsBrand Site = CRUCIBLE_SCOPE_BRAND>
    requires(!NamesABodyAsAnLvalue<Bodies...>) && CtxStartsThreads<Ctx> && (sizeof...(Bodies) > 0)
         && JoinedBodies<Ctx, Site, Bodies...>
         && ((!StoringThreadBody<Bodies, joined_policy_v<sizeof...(Bodies)>>) && ...)
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, ::foundation::core::Result<joined_values_t<Ctx, Site, Bodies...>, start_error_t<Bodies...>>>
run_joined(Ctx const& ctx, ParkedThreads<Max>& threads, Bodies&&... bodies) noexcept {
    static_assert(sizeof...(Bodies) <= Max, CRUCIBLE_MORE_BODIES_THAN_SEATS_REFUSAL);
    (detail::check_joined_body_<joined_policy_v<sizeof...(Bodies)>, Bodies>(), ...);
    static_assert(::foundation::core::EndNoChannelOfAnother<Bodies...>,
                  "run_joined: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
    return detail::run_joined_<Ctx, Site>(ctx, threads, std::index_sequence_for<Bodies...>{},
                                          static_cast<Bodies&&>(bodies)...);
}

// run_beside of fixy/os/ThreadTasks.h on a thread of an owner.
template <typename Ctx, std::size_t Max, typename Body, typename Continuation, typename... Refused,
          ::foundation::brand::IsBrand Site = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (!NamesABodyAsAnLvalue<Body>)
         && CtxStartsThreads<Ctx> && JoinedBody<Body, body_context_t<Ctx, Site, 0>> && BesideContinuation<Continuation>
         && BesidePartsStoreNoBorrow<Body, beside_caller_policy, Continuation>
[[nodiscard]] ::foundation::core::scope_result_t<
    Site, ::foundation::core::Result<beside_values_t<Ctx, Site, Body, Continuation>, start_error_t<Body, Continuation>>>
run_beside(Ctx const& ctx, ParkedThreads<Max>& threads, Body&& body, Continuation continuation) noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, beside_caller_policy, "run_beside");
    static_assert(verdict.is_admitted(), verdict);
    static_assert(::foundation::core::EndNoChannelOfAnother<Body, Continuation>,
                  "run_beside: " CRUCIBLE_CHANNEL_OF_ANOTHER_BODY_REFUSAL);
    return detail::run_beside_<Ctx, Site>(ctx, threads, static_cast<Body&&>(body),
                                          static_cast<Continuation&&>(continuation));
}

// run_beside_each of fixy/os/ThreadTasks.h on the threads of an owner.
template <typename Ctx, std::size_t Max, std::size_t Bound, typename Body, typename Continuation>
    requires CtxStartsThreads<Ctx> && BesideEachBody<Body> && BesideContinuation<Continuation>
          && BesidePartsStoreNoBorrow<Body, beside_each_policy, Continuation>
[[nodiscard]] ::foundation::core::Result<detail::beside_result_t_<Continuation>, start_error_t<Continuation>>
run_beside_each(Ctx const& ctx, ParkedThreads<Max>& threads, ::foundation::core::Index<Bound> count, Body body,
                Continuation continuation) noexcept {
    static_assert(Bound <= Max + 1, CRUCIBLE_MORE_BODIES_THAN_SEATS_REFUSAL);
    return detail::run_beside_each_(ctx, threads, count, static_cast<Body&&>(body),
                                    static_cast<Continuation&&>(continuation));
}

// run_beside_rights of fixy/os/ThreadTasks.h on the threads of an owner.
template <typename Ctx, std::size_t Max, ThreadRight Right, std::size_t MostRights, typename Body,
          typename Continuation>
    requires CtxStartsThreads<Ctx> && BesideRightBody<Body, Right, Ctx> && BesideContinuation<Continuation>
          && BesidePartsStoreNoBorrow<Body, beside_each_policy, Continuation>
[[nodiscard]] ::foundation::core::Result<detail::beside_result_t_<Continuation>,
                                         RefusedStart<::foundation::core::FixedList<Right, MostRights>, Continuation>>
run_beside_rights(Ctx const& ctx, ParkedThreads<Max>& threads,
                  ::foundation::core::FixedList<Right, MostRights>&& rights, Body body,
                  Continuation continuation) noexcept {
    static_assert(MostRights <= Max, CRUCIBLE_MORE_BODIES_THAN_SEATS_REFUSAL);
    return detail::run_beside_rights_(ctx, threads, std::move(rights), static_cast<Body&&>(body),
                                      static_cast<Continuation&&>(continuation));
}

}  // namespace fixy::thread
