#pragma once

// A word on which one consumer parks, and which each notifier reads with one
// load after it stores its condition.  The consumer of a stream that a hot
// path feeds parks on it, such as the drain stage of a Vigil, which the
// record of each op feeds.
//
// Protocol
//   The word is a WakeWord of foundation/os/WakeWord.h, which holds the
//   notify half: the load of a notifier and the cold wake.  This header holds
//   the consumer half (WordParker), which reaches the word through the one
//   definition of WakeWordDoor.  So the protocol has one copy, and a notifier
//   below fixy, such as a take of the allocator that finds no huge span,
//   wakes a consumer of fixy through the same word.
//   The word holds running or parked.  It is the store and the load of the
//   asymmetric fence of fixy/concurrent/AsymmetricFence.h:
//     notifier  stores its condition, runs light(), and loads the word
//               (notify).  A word that holds parked takes the cold wake: an
//               exchange to running, and a futex wake of the consumer.
//     consumer  stores parked, runs heavy(), and tests its condition
//               (park_unless).  A condition that holds takes the word back
//               with the exchange of the cold wake, and returns.  Otherwise
//               the consumer waits on the word, with no deadline, while it
//               holds parked.
//   So a notifier that stored its condition before the consumer ran heavy()
//   has a condition that the test of the consumer reads, or the notifier
//   reads parked after its light() and wakes the consumer.  No wake is lost,
//   and the consumer needs no deadline.  The word holds running after each
//   return of park_unless, so a later park, such as the park of a pipeline
//   that starts again, starts with no stale parked mark.
//
// Order of the two sides
//   Each side makes one store, then its fence, and then one load:
//     notifier  stores the condition, runs light(), and loads the word
//     consumer  stores parked, runs heavy(), and loads the condition
//   With the fenced kind, both fences are sequentially consistent, so all
//   threads agree on which of the two came first.  When the one of the notifier
//   came first, the store of the condition is before the load of the consumer,
//   so the consumer finds its work and does not sleep.  When the one of the
//   consumer came first, the store of parked is before the load of the
//   notifier, so the notifier wakes the consumer.  Without one of the two
//   fences, a processor can run the load of that side before its store.  Then
//   both loads can read the old value, and the consumer sleeps beside its work.
//   With the expedited kind, the call of the consumer puts that fence into each
//   running thread, so it takes the place of both.
//   A word whose notifiers are all rare takes the fenced kind
//   (ParkSeed::with_fenced_sides).  Its park makes one call of the kernel, the
//   wait, and each notify pays one fence of the processor.
//
// Race of a wake
//   A notifier that stores its condition while the consumer runs heavy()
//   can read parked, and then it pays the futex wake, although the test of
//   the consumer finds the condition and the consumer does not sleep.  The
//   heavy side can take microseconds, so the window is wide.  The exchange
//   of the consumer that takes the word back finds running in that case, and
//   the park ends with raced_a_wake in place of had_work.  So the owner of
//   the word can count each wake that a notifier paid.
//
// Wake from any thread
//   wake() wakes a parked consumer for a cause that no notify carries, such as
//   a stop.  The caller stores its cause first.  wake() runs a sequentially
//   consistent fence, then the exchange of the cold wake, so it needs no
//   light side of its own.
//
// Deadline
//   park_unless_until parks as park_unless does, and it also ends at a
//   deadline of the futex door (fixy/os/Futex.h), for a consumer that retries
//   its work at a time, such as a broker after a refused booking.  At the
//   deadline the consumer takes the word back with the exchange of the cold
//   wake.  A notifier whose exchange came first woke the consumer, and the
//   park ends with woken.  Otherwise it ends with deadline_passed, and a later
//   notifier reads running and issues no wake.  So many notifiers that race
//   one park issue at most one futex wake, with or without a deadline.
//
// Position
//   The consumer of a stream parks at a position with park_at, such as the
//   position at which a full batch waits, and the producer calls notify_at
//   with the position of each publish (the position of a park of
//   foundation/os/WakeWord.h).  A publish before that position issues no wake,
//   so a slow producer pays one wake for some items and not one for each.  The
//   items before the position wait until the park ends, so such a park takes a
//   deadline.  A cause that cannot wait, such as a flush, is stored first, and
//   wake() then ends the park.
//
// Brief park
//   The heavy side of the expedited kind interrupts each running thread of the
//   process, and the producer of the stream is one of them.  park_at_briefly
//   takes a fence of the processor of the consumer in its place, and a
//   BriefDeadline, which lies at most a millisecond after a read of the clock.
//     wake()       has a fence of its own.  With the fence of the consumer, that
//                  is the fenced kind of the two sides, so no wake is lost: the
//                  test of the consumer reads the cause, or the caller reads the
//                  mark.  A wake between the test and the wait changes the word,
//                  and the kernel then refuses the wait.
//     notify_at()  has a barrier of the compiler only.  So the processor of the
//                  producer can read the word before its publish is visible, the
//                  two sides miss each other, and the consumer sleeps.  The
//                  deadline ends that park.  In practice the next notify ends it
//                  sooner, because it finds the mark, but no order of the memory
//                  promises that.
//   So a brief park loses no item, and it delays one until a later notify or until
//   the kernel ends the sleep at the deadline.  The kernel can end the sleep later
//   than the deadline, and much later on a loaded host.  So a cause that cannot wait
//   calls wake(), and no caller takes the deadline for a bound of the delay.  A park
//   with no deadline, or with one further away, can sleep on beside an item, so it
//   takes the heavy side.  The type of the deadline holds the two apart.
//
// Word with a late fence
//   The fence of a seed can wait for the registration of the process on another
//   thread (the late registration of fixy/concurrent/AsymmetricFence.h).  Up to
//   its end no park can take the heavy side, and can_take_heavy_side() is false.
//   The consumer then takes brief parks one after another, and asks again before
//   each one.  A notify that misses such a park costs at most the time up to its
//   deadline, so no item is lost.  The answer never goes back to false, so a
//   consumer that read true can park with no deadline from then on.  A park that
//   takes the heavy side too early ends the process, and it loses no wake.
//
// Seed
//   A parked consumer waits on the address of the word, so the word does not
//   copy or move, and its owner builds it in place.  mint_park_seed takes the
//   key of the futex call from a context that may use the futex, with the
//   fence that the caller minted (mint_asymmetric_fence or mint_fenced_fence),
//   and gives a seed that copies.  The owner passes the seed to its
//   constructor, and the constructor of the word takes it.  The futex wait of
//   the consumer takes the key.  The futex wake of a notifier is the door of
//   the wake word, so a notifier on a hot path, whose context owns no Block,
//   needs no key.
//
// Word of another owner
//   WordParker is the consumer half alone.  A consumer that parks on a word of
//   another owner, such as the broker of huge pages on the demand word of the
//   span source of the allocator, holds a WordParker of its seed, and passes
//   the word to each call.  The owner of the word outlives the consumer.
//
// The word is mutable, because notify() and wake() run on a reference to
// const of the owner of the word.  The fence and the key do not change after
// the construction.

#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/os/Futex.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/WakeWord.h>

#include <cstdint>
#include <meta>
#include <type_traits>

namespace fixy::concurrent {

class ParkSeed;

template <class Ctx>
    requires ::fixy::futex::CtxMayUseFutex<Ctx>
[[nodiscard]] ParkSeed mint_park_seed(Ctx const& ctx, AsymmetricFence fence) noexcept;

// A context that may park a consumer on a word: it may use the futex, and it
// owns Alloc, because a park flushes the outbox of the heap of the thread
// first (foundation/alloc/Outbox.h).  So a consumer that sleeps strands no
// envelope of a remote free.
template <class Ctx>
concept CtxMayParkOnWord = ::fixy::futex::CtxMayUseFutex<Ctx>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>;

// A part of a park: an object of the caller that the check gets by reference, such as the
// end of an input or a stop test.  A park calls its check one time, and the caller reads the
// part after the park or gives it to the next one.  So a part that can keep a View or a Ref
// is refused, at each depth (LentArgument of foundation/core/CaptureStore.h): the check
// could write a borrow of its own local there.  A private member counts too, because a
// function of the part can write it.  A check writes the captures of a lambda only through
// its call.  So a lambda is asked as a body that the caller names, and one whose call is
// const can hold a View by value (StoresNoBorrowOutside of that header).
//
// The question reads the type of the part, so it also refuses a part that no check writes.
// Three forms cure it.  The caller gives std::as_const(part) when the check only reads the
// part.  The class of the part holds its View as a const member when the check changes
// something else there.  Or the caller gives only the member that the check changes, as a
// stage gives the end of its input and not the input, which also names its owner.
//
// A class with a virtual function is no part.  A class that derives from it can hold a View,
// and the type of the part does not show it.
//
// Three limits stay, because no question of a type sees them:
//   A View of static storage that the body of a check names
//   A part that names an object with a virtual function by a reference
//   A write of a capture through the name that the compiler gives it, as in part.__kept
template <class Part>
concept ParkPart =
    ::foundation::core::StoresNoBorrowOutside<Part&> && (!std::is_polymorphic_v<std::remove_all_extents_t<Part>>)
    && (::foundation::core::detail::is_lambda_class_(std::meta::dealias(^^std::remove_cv_t<Part>))
        || ::foundation::core::LentArgument<Part&>);

// The store gates of a park: no capture of the check and no part can keep a borrow of a
// local of the check past the park.
template <class HasWork, class... Parts>
concept ParkKeepsNoBorrow = ::foundation::core::StoresNoBorrowOutside<HasWork> && (ParkPart<Parts> && ...);

// A check that can keep such a borrow in a capture, and a check that cannot, with a part
// that can.  Each one has a refused twin of its own at each park, so the reason names what is
// at fault.
template <class HasWork>
concept StoringParkCheck = !::foundation::core::StoresNoBorrowOutside<HasWork>;
template <class HasWork, class... Parts>
concept StoringParkPart = ::foundation::core::StoresNoBorrowOutside<HasWork> && (!(ParkPart<Parts> && ...));

// The test of a park: a call with the parts of the caller that gives a bool and does not
// throw, and that passes the store gates.
template <class HasWork, class... Parts>
concept ParkCheck = ParkKeepsNoBorrow<HasWork, Parts...> && requires(HasWork&& check, Parts&... parts) {
    { static_cast<HasWork&&>(check)(parts...) } noexcept;
    static_cast<bool>(static_cast<HasWork&&>(check)(parts...));
};

// The reason of the refused twin of each park for a part (StoringParkPart).  The cure comes
// first, because a caller reads the first sentence of an error.
#define CRUCIBLE_PARK_PART_REFUSAL                                                                                 \
    "give the part as std::as_const(part) when the check only reads it.  When the check changes something in the " \
    "part, make each View and each Ref of its class a const member, or give only the member that the check "       \
    "changes.  A lambda captures such an object as const, as in [&name = std::as_const(object)].  A class with a " \
    "virtual function does not show what it holds, so give the member that the check needs.  Without the cure, "   \
    "the check could leave a borrow of its own local in the part, and the caller reads the part after the park "   \
    "(ParkPart of fixy/concurrent/ParkWord.h)"

// How a park with a deadline ended (the deadline).
enum class ParkEnd : std::uint8_t {
    had_work,  // the condition held after the heavy side, and no wait ran
    woken,  // a notify or a wake ended the wait
    deadline_passed,  // the deadline passed, and no notify came first
    raced_a_wake,  // the condition held and no wait ran, but a notifier had paid a futex wake (race of a wake)
};

// A deadline at most kMostNanos after the read of the clock that made it (the brief park).
// Only after() makes one, and a read of the clock that fails gives none.  So the kernel gets
// a deadline near the start of the park, and it can end the sleep later than that.  A deadline
// that its owner kept for some time lies nearer still, or in the past, and the wait then ends
// at once.
class BriefDeadline final {
public:
    static constexpr std::int64_t kMostNanos = 1000000;
    // The time from the read of the clock to the deadline, in nanoseconds.
    using Bound = ::foundation::core::Ranged<1, kMostNanos>;

    template <::fixy::futex::MonotonicClockReader Clock>
    [[nodiscard]] static auto after(Clock const& clock, ::foundation::effects::cap::Nondet nondet,
                                    Bound bound) noexcept {
        return ::fixy::futex::Deadline::after(clock, nondet, bound.raw())
            .map([](::fixy::futex::Deadline deadline) noexcept { return BriefDeadline{deadline}; });
    }

private:
    explicit BriefDeadline(::fixy::futex::Deadline deadline) noexcept : deadline_{deadline} {}

    friend class WordParker;

    ::fixy::futex::Deadline deadline_;
};

// The fence and the futex key of a word (the seed).  It copies.
class ParkSeed final {
public:
    // The same key with a fence on both sides, for a word whose notifiers are
    // all rare (the order of the two sides).
    [[nodiscard]] ParkSeed with_fenced_sides() const noexcept { return ParkSeed{fence_.as_fenced(), key_}; }

private:
    ParkSeed(AsymmetricFence fence, ::fixy::futex::FutexKey key) noexcept : fence_{fence}, key_{key} {}

    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    friend ParkSeed mint_park_seed(Ctx const& ctx, AsymmetricFence fence) noexcept;
    friend class WordParker;

    AsymmetricFence fence_;
    ::fixy::futex::FutexKey key_;
};

// Gives the seed of a word, with the key of the futex call from the context.
template <class Ctx>
    requires ::fixy::futex::CtxMayUseFutex<Ctx>
[[nodiscard]] ParkSeed mint_park_seed(Ctx const& ctx, AsymmetricFence fence) noexcept {
    return ParkSeed{fence, ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx)};
}

class WordParker;

}  // namespace fixy::concurrent

// The one definition of the door of the consumer half to a wake word
// (foundation/os/WakeWord.h).  Its members are private, and its one friend is
// WordParker, the consumer half.  No object of the class exists.
class foundation::os::WakeWordDoor final : ::foundation::NoObject<WakeWordDoor> {
    friend class ::fixy::concurrent::WordParker;

    // Marks the word for a park at the position, and gives the mark for the
    // futex wait.
    [[nodiscard]] static std::uint32_t mark_parked_(WakeWord const& word, WakePosition position) noexcept {
        std::uint32_t const mark = WakeWord::mark_of_(position);
        word.word_.store_release(mark);
        return mark;
    }

    // Counts one sleep: the test of the consumer failed, and the consumer
    // waits next (the parked and asleep of foundation/os/WakeWord.h).
    static void count_sleep_(WakeWord const& word) noexcept { static_cast<void>(word.sleeps_.fetch_add_acq_rel(1U)); }

    // The word for the futex wait of the consumer, which takes no const word.
    [[nodiscard]] static ::fixy::futex::FutexWord& futex_word_(WakeWord const& word CRUCIBLE_LIFETIMEBOUND) noexcept {
        return word.word_;
    }
    static void futex_word_(WakeWord const&& word) =
        delete("the futex word borrows its wake word, so a temporary word ends before the wait");

    // The exchange of the cold wake by the consumer, after a test that found
    // its condition or at its deadline: true when the word still held parked,
    // so no notifier took the word and paid a futex wake.
    [[nodiscard]] static bool take_back_(WakeWord const& word) noexcept {
        return word.word_.exchange_acq_rel(WakeWord::kRunning) != WakeWord::kRunning;
    }
};

namespace fixy::concurrent {

// The consumer half over a wake word of foundation/os/WakeWord.h (the
// protocol): the fence and the futex key of a seed.  It copies.  A consumer
// that parks on a word of another owner, such as the broker of huge pages on
// the demand word of the span source of the allocator, holds one beside that
// word.  ParkWord holds one beside its own word.
class WordParker final {
public:
    explicit WordParker(ParkSeed seed) noexcept : fence_{seed.fence_}, key_{seed.key_} {}

    // The light side of a notifier of the word, after the store of its
    // condition.  Complexity: the light side of the fence and one load, and
    // the cold wake only when the consumer parks.
    CRUCIBLE_INLINE void notify(::foundation::os::WakeWord const& word) const noexcept {
        fence_.light();
        word.wake_if_parked();
    }

    // The light side of the producer of a stream, after the publish that moved
    // the stream to the position (the position).  Complexity: the light side
    // of the fence, one load, one compare of two positions while the consumer
    // parks, and the cold wake only when the stream reached the position of
    // the park.
    CRUCIBLE_INLINE void notify_at(::foundation::os::WakeWord const& word,
                                   ::foundation::os::WakePosition position) const noexcept {
        fence_.light();
        word.wake_if_reached(position);
    }

    // The consumer: parks on the word until a notify or a wake, unless
    // has_work(parts...) holds after the heavy side of the fence (the
    // protocol).  The park ends with had_work when the condition held and no
    // notifier read the mark, with raced_a_wake when the condition held and a
    // notifier paid a futex wake first (race of a wake), and with woken after
    // a wait.  The parts are the state that the check reads and that the
    // caller owns, such as the end of a channel, so the check captures no such
    // end.
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && ParkCheck<HasWork, Parts...>
    [[nodiscard]] ParkEnd park_unless(Ctx const& ctx, ::foundation::os::WakeWord const& word, HasWork&& has_work,
                                      Parts&... parts) const noexcept {
        return park_at(ctx, word, ::foundation::os::WakePosition{0}, ::foundation::core::none,
                       static_cast<HasWork&&>(has_work), parts...);
    }

    // The consumer: parks on the word as park_unless does, until a notify, a
    // wake or the deadline (the deadline).
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && ParkCheck<HasWork, Parts...>
    [[nodiscard]] ParkEnd park_unless_until(Ctx const& ctx, ::foundation::os::WakeWord const& word,
                                            ::fixy::futex::Deadline deadline, HasWork&& has_work,
                                            Parts&... parts) const noexcept {
        return park_at(ctx, word, ::foundation::os::WakePosition{0}, ::foundation::core::some(deadline),
                       static_cast<HasWork&&>(has_work), parts...);
    }

    // The consumer of a stream: parks on the word as park_unless does, until
    // notify_at gives a position at or past the position, a wake, or the
    // deadline when there is one (the position).  The check reads the stream
    // too, and it holds when the stream reached the position.  The word holds
    // running after each return.  A handler of a signal does not move the
    // deadline.  The futex door gives no other error for a word of the process
    // and a deadline of its clock, so an error ends the process.
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && ParkCheck<HasWork, Parts...>
    [[nodiscard]] ParkEnd park_at(Ctx const& ctx, ::foundation::os::WakeWord const& word,
                                  ::foundation::os::WakePosition position,
                                  ::foundation::core::Option<::fixy::futex::Deadline> deadline, HasWork&& has_work,
                                  Parts&... parts) const noexcept {
        post_open_envelopes_(ctx);
        std::uint32_t const mark = ::foundation::os::WakeWordDoor::mark_parked_(word, position);
        fence_.heavy();
        return wait_marked_(ctx, word, mark, deadline, static_cast<HasWork&&>(has_work), parts...);
    }

    // The consumer of a stream: parks on the word as park_at does, with a fence of its own
    // processor in place of the heavy side (the brief park).  So it makes no call of the kernel
    // before its wait, and it interrupts no thread.  A notifier of the stream can miss the
    // mark, and the park then ends at the deadline or at a later notify.  A wake() misses no
    // park.
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && ParkCheck<HasWork, Parts...>
    [[nodiscard]] ParkEnd park_at_briefly(Ctx const& ctx, ::foundation::os::WakeWord const& word,
                                          ::foundation::os::WakePosition position, BriefDeadline deadline,
                                          HasWork&& has_work, Parts&... parts) const noexcept {
        post_open_envelopes_(ctx);
        std::uint32_t const mark = mark_briefly_(word, position);
        return wait_marked_(ctx, word, mark, ::foundation::core::some(deadline.deadline_),
                            static_cast<HasWork&&>(has_work), parts...);
    }

    // A check that stores a borrow outside its call binds to the first overload of its
    // park, and a part that can keep one to the second, so each refusal gives its reason.
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkCheck<HasWork>
    void park_unless(Ctx const&, ::foundation::os::WakeWord const&, HasWork&&,
                     Parts&...) const = delete(CRUCIBLE_WAIT_CAPTURE_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkPart<HasWork, Parts...>
    void park_unless(Ctx const&, ::foundation::os::WakeWord const&, HasWork&&,
                     Parts&...) const = delete(CRUCIBLE_PARK_PART_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkCheck<HasWork>
    void park_unless_until(Ctx const&, ::foundation::os::WakeWord const&, ::fixy::futex::Deadline, HasWork&&,
                           Parts&...) const = delete(CRUCIBLE_WAIT_CAPTURE_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkPart<HasWork, Parts...>
    void park_unless_until(Ctx const&, ::foundation::os::WakeWord const&, ::fixy::futex::Deadline, HasWork&&,
                           Parts&...) const = delete(CRUCIBLE_PARK_PART_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkCheck<HasWork>
    void park_at(Ctx const&, ::foundation::os::WakeWord const&, ::foundation::os::WakePosition,
                 ::foundation::core::Option<::fixy::futex::Deadline>, HasWork&&,
                 Parts&...) const = delete(CRUCIBLE_WAIT_CAPTURE_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkPart<HasWork, Parts...>
    void park_at(Ctx const&, ::foundation::os::WakeWord const&, ::foundation::os::WakePosition,
                 ::foundation::core::Option<::fixy::futex::Deadline>, HasWork&&,
                 Parts&...) const = delete(CRUCIBLE_PARK_PART_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkCheck<HasWork>
    void park_at_briefly(Ctx const&, ::foundation::os::WakeWord const&, ::foundation::os::WakePosition, BriefDeadline,
                         HasWork&&, Parts&...) const = delete(CRUCIBLE_WAIT_CAPTURE_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkPart<HasWork, Parts...>
    void park_at_briefly(Ctx const&, ::foundation::os::WakeWord const&, ::foundation::os::WakePosition, BriefDeadline,
                         HasWork&&, Parts&...) const = delete(CRUCIBLE_PARK_PART_REFUSAL);

    // The kind of the fence of the parker.
    [[nodiscard]] FenceKind fence_kind() const noexcept { return fence_.kind(); }

    // True when a park other than a brief one can run (the word with a late
    // fence).  Complexity: at most one load.
    [[nodiscard]] bool can_take_heavy_side() const noexcept { return fence_.is_ready(); }

    // The seed of the parker: its fence and its key, for a second word of the
    // same owner, such as a second consumer that parks.
    [[nodiscard]] ParkSeed seed() const noexcept { return ParkSeed{fence_, key_}; }

private:
    // The consumer posts its open envelopes before it can park, so no remote free waits in
    // its outbox while it sleeps (foundation/alloc/Outbox.h).
    template <class Ctx>
    static void post_open_envelopes_(Ctx const& ctx) noexcept {
        ::foundation::alloc::OutboxFlushed const flushed = ::foundation::alloc::flush_thread_outbox(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
        static_cast<void>(flushed);
    }

    // Marks the word for a brief park.  The fence stands between the mark and the test of the
    // consumer, against the fence of a wake().
    [[nodiscard]] static std::uint32_t mark_briefly_(::foundation::os::WakeWord const& word,
                                                     ::foundation::os::WakePosition position) noexcept {
        std::uint32_t const mark = ::foundation::os::WakeWordDoor::mark_parked_(word, position);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return mark;
    }

    // The test of a park whose word holds the mark, after the fence of its side, and then the
    // wait.
    template <class Ctx, class HasWork, class... Parts>
    [[nodiscard]] static ParkEnd wait_marked_(Ctx const& ctx, ::foundation::os::WakeWord const& word,
                                              std::uint32_t mark,
                                              ::foundation::core::Option<::fixy::futex::Deadline> deadline,
                                              HasWork&& has_work, Parts&... parts) noexcept {
        using Door = ::foundation::os::WakeWordDoor;
        if (static_cast<bool>(::foundation::linear::call_lent(static_cast<HasWork&&>(has_work), parts...))) {
            return Door::take_back_(word) ? ParkEnd::had_work : ParkEnd::raced_a_wake;
        }
        Door::count_sleep_(word);
        while (word.is_parked()) {
            bool const has_passed =
                ::fixy::futex::wait(ctx, Door::futex_word_(word), mark, deadline)
                    .match(
                        [](::fixy::futex::WaitEnd end) noexcept {
                            return end == ::fixy::futex::WaitEnd::deadline_passed;
                        },
                        [](::foundation::os::Errno) noexcept -> bool {
                            ::foundation::core::fatal("a futex wait of a park word failed: the word belongs to the "
                                                      "process and the deadline to its clock, so the kernel gives "
                                                      "no error");
                        });
            // The consumer takes the word back at its deadline with the
            // exchange of the cold wake.  A word that held running tells that
            // a notifier took it first and woke the consumer.
            if (has_passed) return Door::take_back_(word) ? ParkEnd::deadline_passed : ParkEnd::woken;
        }
        return ParkEnd::woken;
    }

    AsymmetricFence fence_;
    ::fixy::futex::FutexKey key_;
};

// The word of a parked consumer and its parker (the protocol).  The word does
// not copy or move, because the consumer waits on its address.
class ParkWord final {
public:
    explicit ParkWord(ParkSeed seed) noexcept : parker_{seed} {}

    ParkWord(ParkWord const&) = delete("a parked consumer waits on the address of one word");
    ParkWord& operator=(ParkWord const&) = delete("a parked consumer waits on the address of one word");

    // The light side of a notifier, after the store of its condition.
    // Complexity: the light side of the fence and one load, and the cold wake
    // only when the consumer parks.
    CRUCIBLE_INLINE void notify() const noexcept { parker_.notify(word_); }

    // The light side of the producer of a stream, after the publish that moved
    // the stream to the position (WordParker::notify_at).
    CRUCIBLE_INLINE void notify_at(::foundation::os::WakePosition position) const noexcept {
        parker_.notify_at(word_, position);
    }

    // Wakes a parked consumer for a cause that the caller stored first, from
    // any thread (wake from any thread).
    void wake() const noexcept { word_.wake(); }

    // The consumer: parks until a notify or a wake, unless has_work(parts...)
    // holds after the heavy side of the fence (WordParker::park_unless).
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && ParkCheck<HasWork, Parts...>
    [[nodiscard]] ParkEnd park_unless(Ctx const& ctx, HasWork&& has_work, Parts&... parts) const noexcept {
        return parker_.park_unless(ctx, word_, static_cast<HasWork&&>(has_work), parts...);
    }

    // The consumer: parks as park_unless does, until a notify, a wake or the
    // deadline (WordParker::park_unless_until).
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && ParkCheck<HasWork, Parts...>
    [[nodiscard]] ParkEnd park_unless_until(Ctx const& ctx, ::fixy::futex::Deadline deadline, HasWork&& has_work,
                                            Parts&... parts) const noexcept {
        return parker_.park_unless_until(ctx, word_, deadline, static_cast<HasWork&&>(has_work), parts...);
    }

    // The consumer of a stream: parks until the stream reaches the position, a
    // wake, or the deadline when there is one (WordParker::park_at).
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && ParkCheck<HasWork, Parts...>
    [[nodiscard]] ParkEnd park_at(Ctx const& ctx, ::foundation::os::WakePosition position,
                                  ::foundation::core::Option<::fixy::futex::Deadline> deadline, HasWork&& has_work,
                                  Parts&... parts) const noexcept {
        return parker_.park_at(ctx, word_, position, deadline, static_cast<HasWork&&>(has_work), parts...);
    }

    // The consumer of a stream: parks as park_at does, up to a brief deadline and with no
    // call of the kernel before the wait (WordParker::park_at_briefly).
    template <class Ctx, class HasWork, class... Parts>
        requires CtxMayParkOnWord<Ctx> && ParkCheck<HasWork, Parts...>
    [[nodiscard]] ParkEnd park_at_briefly(Ctx const& ctx, ::foundation::os::WakePosition position,
                                          BriefDeadline deadline, HasWork&& has_work, Parts&... parts) const noexcept {
        return parker_.park_at_briefly(ctx, word_, position, deadline, static_cast<HasWork&&>(has_work), parts...);
    }

    // The overloads of a check and of a part that can keep a borrow, as in WordParker.
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkCheck<HasWork>
    void park_unless(Ctx const&, HasWork&&, Parts&...) const = delete(CRUCIBLE_WAIT_CAPTURE_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkPart<HasWork, Parts...>
    void park_unless(Ctx const&, HasWork&&, Parts&...) const = delete(CRUCIBLE_PARK_PART_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkCheck<HasWork>
    void park_unless_until(Ctx const&, ::fixy::futex::Deadline, HasWork&&,
                           Parts&...) const = delete(CRUCIBLE_WAIT_CAPTURE_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkPart<HasWork, Parts...>
    void park_unless_until(Ctx const&, ::fixy::futex::Deadline, HasWork&&,
                           Parts&...) const = delete(CRUCIBLE_PARK_PART_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkCheck<HasWork>
    void park_at(Ctx const&, ::foundation::os::WakePosition, ::foundation::core::Option<::fixy::futex::Deadline>,
                 HasWork&&, Parts&...) const = delete(CRUCIBLE_WAIT_CAPTURE_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkPart<HasWork, Parts...>
    void park_at(Ctx const&, ::foundation::os::WakePosition, ::foundation::core::Option<::fixy::futex::Deadline>,
                 HasWork&&, Parts&...) const = delete(CRUCIBLE_PARK_PART_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkCheck<HasWork>
    void park_at_briefly(Ctx const&, ::foundation::os::WakePosition, BriefDeadline, HasWork&&,
                         Parts&...) const = delete(CRUCIBLE_WAIT_CAPTURE_REFUSAL);
    template <class Ctx, class HasWork, class... Parts>
        requires StoringParkPart<HasWork, Parts...>
    void park_at_briefly(Ctx const&, ::foundation::os::WakePosition, BriefDeadline, HasWork&&,
                         Parts&...) const = delete(CRUCIBLE_PARK_PART_REFUSAL);

    // The futex wakes that the word issued, for a test.
    [[nodiscard]] std::uint32_t count_wakes() const noexcept { return word_.count_wakes(); }

    // The parks that passed their test and waited, for a test (the parked and
    // asleep of foundation/os/WakeWord.h).
    [[nodiscard]] std::uint32_t count_sleeps() const noexcept { return word_.count_sleeps(); }

    // The kind of the fence of the word.
    [[nodiscard]] FenceKind fence_kind() const noexcept { return parker_.fence_kind(); }

    // True when a park other than a brief one can run
    // (WordParker::can_take_heavy_side).
    [[nodiscard]] bool can_take_heavy_side() const noexcept { return parker_.can_take_heavy_side(); }

    // The seed of the word: its fence and its key, for a second word of the
    // same owner, such as a second consumer that parks.
    [[nodiscard]] ParkSeed seed() const noexcept { return parker_.seed(); }

private:
    ::foundation::os::WakeWord word_{};
    WordParker parker_;
};

}  // namespace fixy::concurrent
