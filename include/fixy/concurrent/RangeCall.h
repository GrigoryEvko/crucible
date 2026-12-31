#pragma once

// The ranges of a grain loop of a pool (fixy/concurrent/WorkerPool.h): a
// fixed map of the grains of a call to the members of the call, and the
// steal of whole grains from the back of a range.
//
//   GrainSpan            the grains [first, end) of one take
//   RangeWord            the grains of one range that no member took: the
//                        front and the back in one atomic word on a cache
//                        line of its own
//   word.open(span)      the caller: the grains of the range, before a member
//                        reads the word
//   word.take_front()    the owner of the range: the next grains of the front
//   word.take_back()     each other member: the last grains of the range
//   RangeCall            one call in the frame of its caller: the count of its
//                        ranges, its body and the word of each range
//   call.run_member(worker, own)
//                        a member of the call: the takes of its own range, then
//                        the takes of each other range
//   Ticket               one range of the call of one member, in one word
//   Mailbox              the one ticket that a member holds for the call of
//                        another member
//   RangeSlot<Arg>       the job of a call, the floating-point control that it
//                        runs in, and the count of its pending parts
//
// Map
//   A call of G grains in W ranges gives range r the grains
//   [shard_start(G, W, r), shard_start(G, W, r + 1)) of
//   foundation/core/Arithmetic.h.  The caller runs range 0, and the pool
//   posts the ticket of range r to the mailbox of the member that the map of
//   the caller names for r.  The map is a function of the caller, W and the
//   order of the call (MemberOrder of fixy/concurrent/CallShape.h), so two
//   calls with the same caller, G, W and order give each grain to the same
//   member first, and its data stays in the cache of that core, as the
//   affinity partitioner of oneTBB does.  A full mailbox sends the ticket to
//   the next members of the map.
//
// Takes
//   One word holds the front and the back of the grains of a range that no
//   member took.  The owner takes from the front, and each other member takes
//   from the back, each with a compare-and-swap of the whole word, so a grain
//   goes to one member.  The front only grows and the back only falls, so a
//   word never holds one value two times, and no compare-and-swap takes a
//   stale word for a fresh one.  The owner takes an eighth of the grains that
//   are left, and at least one: it calls its body a few times for its range,
//   and most of the range stays open for a thief while it runs.  A thief
//   takes half of the grains that are left, and at least one, as a split of
//   a range in two does.  No take splits a grain.
//
// No range blocks the call
//   A member that took a ticket runs its own range first, and then takes
//   from the back of each other range of the call.  So does the caller after
//   range 0.  A busy member that never takes its ticket blocks nothing: an
//   idle member of the pool can take the ticket from the mailbox, the caller
//   and the other members take each grain of its range, and the caller takes a
//   ticket that is left back from the mailbox at the end of the call.
//
// Line of a call
//   Before its first grain, a member that took a ticket reads the slot of the
//   call, the count of the ranges, the body and the word of its range.  The
//   caller wrote each of these lines for this call, so each line is a cache
//   miss of each member.  When one line holds the address of the next one, the
//   member also waits for the two misses one after the other.  So the count and
//   the body share one line: a call holds a small body by value when its copy is
//   a copy of its bytes (FitsCallLine).  The body of a loop holds a small body of
//   a grain in the same way (run_each_ of fixy/concurrent/WorkerPool.h).  A
//   larger body stays in the frame of the loop, and the call holds its address,
//   which costs each member one line more.
//
//   The caller writes the lines too, before its own first grain.  So a call
//   writes only the words of its ranges (HeadedRow of
//   foundation/core/SharedRow.h), and it builds the body in the line from the
//   parts of the body, with one copy of a small body of a grain.
//
// Life of a call
//   The slot of a call is a part of the pool, one for each member and each
//   depth.  Its pending count holds one part for each ticket of the call, and
//   the caller sets it one time before the first post.  A member settles its
//   ticket after the last grain that it took, so it steps on the line of the
//   count one time.  The caller settles each ticket that no mailbox took, and
//   each one that it takes back.
//
//   A grain needs no part of its own.  Before the caller waits, it saw each
//   word of the call empty, and no step fills a word again.  So each grain has
//   a taker: the caller, or a member whose ticket is a part of the count until
//   its grains end.  The call returns when the count is zero, so
//   each member ended its last read of the call, and only then the caller
//   binds the next job of the slot.  A member that settles the last part
//   wakes the caller (wake_one of fixy/concurrent/SleepRoster.h).
//
// Order
//   The caller opens each word and binds the job before the release post of
//   a ticket, and a member reads them after the acquire take of the ticket.
//   A take of a word is acq_rel.  A member settles its ticket with acq_rel
//   after the writes of its grains, so the acquire read of a zero count sees
//   each write of each grain of the call.
//   test/model/test_model_range_call.cpp searches small programs for a member
//   that still runs a grain after the call returned.

#include <fixy/concurrent/CallShape.h>
#include <fixy/concurrent/ErasedJob.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/PackedWord.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/SharedRow.h>
#include <foundation/os/FpControl.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent {

// The grains [first, end) of one take of a range (the takes).
class GrainSpan final {
public:
    constexpr GrainSpan(::foundation::core::GrainId first, ::foundation::core::GrainId end) noexcept
        : first_{first}, end_{end} {
        CRUCIBLE_PRE(first.raw() <= end.raw());
    }

    [[nodiscard]] constexpr ::foundation::core::GrainId first() const noexcept { return first_; }
    [[nodiscard]] constexpr ::foundation::core::GrainId end() const noexcept { return end_; }
    [[nodiscard]] constexpr std::size_t grain_count() const noexcept { return end_.raw() - first_.raw(); }

private:
    ::foundation::core::GrainId first_;
    ::foundation::core::GrainId end_;
};

// The most grains of one call: the front and the back of a range are 32-bit
// fields of one word.
inline constexpr std::size_t kMostCallGrains = std::size_t{0xFFFFFFFF};

// The fields of the word of a range.
struct RangeFront final {};
struct RangeBack final {};
using RangeBounds = ::foundation::core::PackedWord<std::uint64_t, ::foundation::core::BitField<RangeFront, 32>,
                                                   ::foundation::core::BitField<RangeBack, 32>>;

// The grains of one range that no member took (the takes).  The word holds a
// cache line of its own, because the owner writes it at each take.  Each step
// of the word is atomic, so the members of a call share it.
class alignas(64)[[= ::foundation::transfer::synchronized{}]] RangeWord : ::foundation::Pinned<RangeWord> {
public:
    constexpr RangeWord() noexcept = default;

    // The caller: the grains of the range, before the post of a ticket of the
    // call.
    void open(GrainSpan span) const noexcept {
        CRUCIBLE_PRE(span.end().raw() <= kMostCallGrains);
        // The test above proves that the high bits of both ends are zero.
        bounds_.store_release(bounds_of_(::foundation::core::wrapping_narrow<std::uint32_t>(span.first().raw()),
                                         ::foundation::core::wrapping_narrow<std::uint32_t>(span.end().raw())));
    }

    // The owner: an eighth of the grains that are left at the front, and at
    // least one, or no value when no grain is left.  Complexity: one
    // compare-and-swap for each take that no other member races.
    [[nodiscard]] ::foundation::core::Option<GrainSpan> take_front() const noexcept {
        RangeBounds seen = bounds_.load_acquire();
        while (true) {
            std::uint32_t const front = seen.get<RangeFront>();
            std::uint32_t const back = seen.get<RangeBack>();
            if (front == back) return ::foundation::core::none;
            std::uint32_t const taken = ::foundation::core::max(std::uint32_t{1}, (back - front) / 8);
            if (is_taken_(seen, bounds_of_(front + taken, back))) {
                return ::foundation::core::Option<GrainSpan>::some(span_of_(front, front + taken));
            }
        }
    }

    // Each other member: half of the grains that are left at the back, and at
    // least one, or no value when no grain is left.  Complexity: one
    // compare-and-swap for each take that no other member races.
    [[nodiscard]] ::foundation::core::Option<GrainSpan> take_back() const noexcept {
        RangeBounds seen = bounds_.load_acquire();
        while (true) {
            std::uint32_t const front = seen.get<RangeFront>();
            std::uint32_t const back = seen.get<RangeBack>();
            if (front == back) return ::foundation::core::none;
            std::uint32_t const taken = (back - front) - (back - front) / 2;
            if (is_taken_(seen, bounds_of_(front, back - taken))) {
                return ::foundation::core::Option<GrainSpan>::some(span_of_(back - taken, back));
            }
        }
    }

private:
    [[nodiscard]] static constexpr RangeBounds bounds_of_(std::uint32_t front, std::uint32_t back) noexcept {
        return RangeBounds{}.with_fitting<RangeFront>(front).with_fitting<RangeBack>(back);
    }

    [[nodiscard]] static constexpr GrainSpan span_of_(std::uint32_t first, std::uint32_t end) noexcept {
        return GrainSpan{::foundation::core::GrainId{first}, ::foundation::core::GrainId{end}};
    }

    // A compare-and-swap of the word from seen to desired.  A failure writes
    // the word that it read into seen.
    [[nodiscard]] bool is_taken_(RangeBounds& seen, RangeBounds desired) const noexcept {
        return bounds_.cas_weak_acq_rel(seen, desired)
            .match([](::foundation::core::Unit) noexcept { return true; },
                   [&seen](::foundation::core::CasRefusal<RangeBounds> refusal) noexcept {
                       seen = refusal.observed;
                       return false;
                   });
    }

    mutable ::foundation::core::Atomic<RangeBounds> bounds_{};
    // The rest of the cache line, so the word holds no padding byte.
    ::foundation::core::FixedArray<std::uint8_t, 64 - sizeof(::foundation::core::Atomic<RangeBounds>)> const pad_{};
};

// What a member gives the job of a call: its worker and the range of its
// ticket.
template <class Worker>
struct RangeArg {
    Worker& worker;
    std::uint32_t range = 0;
};

// The bytes of a cache line, which the count of the ranges and the body of a call share
// (the line of a call).
inline constexpr std::size_t kCallLineBytes = 64;

// A body that a call holds by value beside some other bytes, all in one cache line (the
// line of a call).  Its copy is a copy of its bytes, and its end runs no code.  The
// assignment is no part of the question, because a call assigns no body, and a body that
// holds a View has an assignment of its own.
template <class Body, std::size_t OtherBytes>
concept FitsCallLine = std::is_trivially_copy_constructible_v<Body> && std::is_trivially_destructible_v<Body>
                    && alignof(Body) <= alignof(void*) && sizeof(Body) + OtherBytes <= kCallLineBytes;

// One call, in the frame of its caller: the count of its ranges, its body and the word of
// each range (the map, the line of a call).  Range r holds the grains
// [shard_start(grains, ranges, r), shard_start(grains, ranges, r + 1)).  The members of
// the call share it, and it is the job that the slot of the call names.
template <std::size_t MaxRanges, class Body>
class RangeCall : ::foundation::Pinned<RangeCall<MaxRanges, Body>> {
public:
    // Opens the word of each range, and builds the body in the line of the call from its
    // parts, or from the body itself.  The caller keeps a body that does not fit the line of
    // the call alive until the call returned.  Complexity: O(ranges).
    template <class... Parts>
    RangeCall(std::size_t grains, std::uint32_t ranges, Parts&... parts) noexcept : row_{ranges, parts...} {
        CRUCIBLE_PRE(ranges >= 1 && grains <= kMostCallGrains);
        // Range r ends where range r + 1 starts, so the loop asks for one start of each range.
        ::foundation::core::ShardCut const cut{grains, ranges};
        ::foundation::core::GrainId first{0};
        for (std::uint32_t range = 0; range < ranges; ++range) {
            ::foundation::core::GrainId const end{cut.start(std::size_t{range} + 1)};
            word_(range).open(GrainSpan{first, end});
            first = end;
        }
    }

    // The takes of one member of the call (the takes): the front of its own range, then the
    // back of each other range, from the next range on.  body(worker, span) runs one time
    // for each take.  At its end each word of the call was empty at a read of this member.
    // Complexity: the grains that it takes, and O(ranges) for the empty ranges.
    template <class Worker>
    void run_member(Worker& worker, std::uint32_t own) const noexcept {
        auto const run = [this, &worker](GrainSpan span) noexcept {
            ::foundation::linear::call_lent(row_.peek(), worker, span);
            return true;
        };
        auto const empty = []() noexcept { return false; };
        while (word_(own).take_front().match(run, empty)) {}
        for (std::uint32_t step = 1; step < row_.size(); ++step) {
            RangeWord const& other = word_((own + step) % row_.size());
            while (other.take_back().match(run, empty)) {}
        }
    }

    // The job of the call: a member that took a ticket runs its takes.
    template <class Worker>
    void operator()(RangeArg<Worker>& arg) const noexcept {
        run_member(arg.worker, arg.range);
    }

private:
    [[nodiscard]] RangeWord const& word_(std::uint32_t range) const noexcept {
        return row_.at(::foundation::core::Index<MaxRanges>::check(range).expect("a range of a call has a word"));
    }

    using HeldBody = std::conditional_t<FitsCallLine<Body, sizeof(void*)>, Body, Body const&>;

    // The count of the ranges, the body and the words of the ranges.  The constructor starts
    // only the words of its ranges: a pool of 64 members has 64 words of a line, and a call of
    // two ranges writes two of them.
    ::foundation::core::HeadedRow<HeldBody, RangeWord, MaxRanges> const row_;
};

// The fields of a ticket: the member that called, the depth of the call on
// that member, and the range.
struct TicketCaller final {};
struct TicketDepth final {};
struct TicketRange final {};
struct TicketHeld final {};
using TicketBits = ::foundation::core::PackedWord<
    std::uint64_t, ::foundation::core::BitField<TicketCaller, 16>, ::foundation::core::BitField<TicketDepth, 8>,
    ::foundation::core::BitField<TicketRange, 16>, ::foundation::core::BitField<TicketHeld, 1>>;

// One range of the call of one member at one depth (the map).  The held bit
// tells a ticket from the empty word of a mailbox.  The seal refuses each byte
// route, so only of() and a mailbox build a ticket, and no copy of bytes names
// the slot of a call.
class Ticket final {
public:
    [[nodiscard]] static constexpr Ticket of(std::size_t caller, std::size_t depth, std::size_t range) noexcept {
        CRUCIBLE_PRE(caller <= 0xFFFF && depth <= 0xFF && range <= 0xFFFF);
        // The check above holds each value to the width of its field, and the
        // held field of one bit takes the value 1.
        return Ticket{TicketBits{}
                          .with_low_bits<TicketCaller>(caller)
                          .with_low_bits<TicketDepth>(depth)
                          .with_low_bits<TicketRange>(range)
                          .with_low_bits<TicketHeld>(std::size_t{1})};
    }

    [[nodiscard]] constexpr std::uint32_t caller() const noexcept { return bits_.get<TicketCaller>(); }
    [[nodiscard]] constexpr std::uint32_t depth() const noexcept { return bits_.get<TicketDepth>(); }
    [[nodiscard]] constexpr std::uint32_t range() const noexcept { return bits_.get<TicketRange>(); }

private:
    friend class Mailbox;

    constexpr explicit Ticket(TicketBits bits) noexcept : bits_{bits} {}

    TicketBits bits_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The one ticket that a member holds for the call of another member (the
// map).  The word holds a cache line of its own, because callers post to it
// and its member reads it in each search.  Each step of the word is atomic,
// so the members of a pool share it.  The word gives one ticket to one taker:
// its member, another member of the pool, or the caller that takes it back.
class alignas(64)[[= ::foundation::transfer::synchronized{}]] Mailbox : ::foundation::Pinned<Mailbox> {
public:
    constexpr Mailbox() noexcept = default;

    // The caller: posts the ticket when the mailbox is empty.  True when it
    // posted.  A full mailbox keeps the ticket of another call.
    [[nodiscard]] bool try_post(Ticket ticket) noexcept {
        return word_.cas_acq_rel(TicketBits{}, ticket.bits_).is_ok();
    }

    // A member of the pool: takes the ticket, or no value for an empty mailbox.
    // An empty mailbox costs one acquire load.
    [[nodiscard]] ::foundation::core::Option<Ticket> take() noexcept {
        if (word_.load_acquire() == TicketBits{}) return ::foundation::core::none;
        TicketBits const taken = word_.exchange_acq_rel(TicketBits{});
        if (taken == TicketBits{}) return ::foundation::core::none;
        return ::foundation::core::Option<Ticket>::some(Ticket{taken});
    }

    // The mark of the member: it runs work, so it does not come to its mailbox
    // before the end of that work.  Only the member writes it, and callers read
    // it after a post (the tickets of others of fixy/concurrent/WorkerPool.h).
    void mark_running() noexcept { is_running_.store_release(true); }
    void clear_running() noexcept { is_running_.store_release(false); }
    [[nodiscard]] bool is_marked_running() const noexcept { return is_running_.load_acquire(); }

    // True when the mailbox held a ticket, or this ticket, at the read.  A taker
    // can empty the mailbox after it.
    [[nodiscard]] bool has_ticket() const noexcept { return word_.load_acquire() != TicketBits{}; }
    [[nodiscard]] bool holds(Ticket ticket) const noexcept { return word_.load_acquire() == ticket.bits_; }

    // The caller at the end of its call: takes its ticket back when no member
    // took it.  True when it took the ticket back.  Most tickets are gone by
    // then, so a load comes first: the loads of the mailboxes of a call overlap,
    // and each compare-and-swap waits for its line.  No other thread posts this
    // ticket, so a load that sees another word means that a member took it.
    [[nodiscard]] bool try_take_back(Ticket ticket) noexcept {
        return holds(ticket) && word_.cas_acq_rel(ticket.bits_, TicketBits{}).is_ok();
    }

private:
    ::foundation::core::Atomic<TicketBits> word_{};
    // The mark lies in the line of the word, which a post and a take move
    // anyway.
    ::foundation::core::Atomic<bool> is_running_{false};
    // The rest of the cache line, so the mailbox holds no padding byte.
    ::foundation::core::FixedArray<std::uint8_t, 64 - sizeof(::foundation::core::Atomic<TicketBits>)
                                                     - sizeof(::foundation::core::Atomic<bool>)> const pad_{};
};

// The role of the caller of a call, which opens the slot of the call.
struct CallOpener final {};

// The job of one call and the count of its pending parts (the life of a
// call).  The pool holds one slot for each member and each depth, so a
// member reaches the call of a ticket through the pool and not through an
// address in the mailbox.  The job is a plain part, so the door that binds
// it takes the key of the opener, which only the proof of the member of the
// slot opens.  Owner mints the proof, and only Owner builds a key from it
// (the doors of a synchronized class of foundation/Transfer.h).  Each other
// door reads the job or steps the atomic count.
template <class Arg, class Owner>
class alignas(64)[[= ::foundation::transfer::synchronized{}]] RangeSlot : ::foundation::Pinned<RangeSlot<Arg, Owner>> {
public:
    // The key of the opener, for one call of the member of the slot.
    class[[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]] OpenKey final {
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        friend Owner;
        explicit constexpr OpenKey(::foundation::SoleWriterProof<Owner, CallOpener> const& /*proof*/) noexcept {}

    public:
        OpenKey(OpenKey const&) = delete("a key of the opener lives for one call of its slot");
        OpenKey& operator=(OpenKey const&) = delete("a key of the opener lives for one call of its slot");
        ~OpenKey() = default;
    };

    constexpr RangeSlot() noexcept = default;

    // The caller: binds the job of its call with the control of the register of
    // the caller, and counts the tickets of the call, before the first post.
    template <class Body>
        requires SharedJobBody<Body, Arg>
    void open(OpenKey const& /*key*/, Body& body, std::uint64_t tickets,
              ::foundation::os::FpControlWord const& control) noexcept {
        job_.bind(body);
        control_ = control;
        pending_.store_release(tickets);
    }

    // A member that took a ticket of the call: the control that the job of the
    // call runs in (the mode of a job of fixy/concurrent/WorkerPool.h).
    [[nodiscard]] ::foundation::os::FpControlWord control() const noexcept { return control_; }

    // Settles tickets of the call: true when they were the last ones.
    [[nodiscard]] bool settle(std::uint64_t tickets) const noexcept {
        std::uint64_t const before = pending_.fetch_sub_acq_rel(tickets);
        CRUCIBLE_FATAL_INVARIANT(before >= tickets);
        return before == tickets;
    }

    // True when each ticket of the call settled.
    [[nodiscard]] bool is_settled() const noexcept { return pending_.load_acquire() == 0; }

    // A member that took a ticket of the call: runs the job of the call.
    void run(Arg& arg) const noexcept { job_.run(arg); }

private:
    SharedJobSlot<Arg> job_{};
    ::foundation::os::FpControlWord control_ = ::foundation::os::FpControlWord::at_process_start();
    // The bytes before the count, which starts a cache line of its own, and
    // the bytes after it, so the slot holds no padding byte.
    ::foundation::core::FixedArray<std::uint8_t, 64 - sizeof(SharedJobSlot<Arg>)
                                                     - sizeof(::foundation::os::FpControlWord)> const head_pad_{};
    mutable ::foundation::core::Atomic<std::uint64_t> pending_{0};
    ::foundation::core::FixedArray<std::uint8_t, 64 - sizeof(::foundation::core::Atomic<std::uint64_t>)> const
        tail_pad_{};
};

}  // namespace fixy::concurrent
