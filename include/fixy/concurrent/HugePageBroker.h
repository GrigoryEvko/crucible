#pragma once

// The broker of huge pages: the one owner of the bookings of spans of huge
// pages of the process.
//
// Booking
//   A booking (book_span of foundation/os/PageSource.h) compacts on its
//   thread, and a store of the booking past the memory.max of the cgroup ends
//   the process.  So a booking takes a BookingKey, and the one definition of
//   its door BookingDoor is in this header.  The broker books on its own
//   thread, inside the headroom of its cgroup (fixy/os/Cgroup.h).  A test
//   books through book_test_span, with a context that owns Test, Alloc, IO
//   and Block.  The home row of BookingDoor in utils/rule-table.txt names
//   this header as its one home.
//
// Span of huge pages
//   A HugeSpan is a booked span whose census measured its own range and holds
//   each unit huge.  admit_huge_span is its one door: it checks the census,
//   and it gives the span under the band PageBacking at the tier Huge
//   (fixy/Bands.h), whose key comes from the one definition of
//   PageBackingKeyDoor in this header.  A span that the check refuses comes
//   back as it was.  A HugeSpan moves to the thread that takes it, and its
//   end unmaps the span.
//
// Broker
//   mint_huge_page_broker starts the one broker of the process, in a Box.
//   Its thread books spans through a source (HugePageSource) for the
//   standing demand of each node, and it fills the slots of the stash of the
//   node.  A thread declares a demand with a DemandLease, and it takes a
//   span with take, which issues no system call when it finds one.  The
//   stash and the demand words live in a box that a child of fork() reads
//   empty (foundation/os/WipeOnForkBox.h).  A refused booking waits a
//   backoff, and a booking that would pass the headroom of the cgroup waits
//   too.  The THP mode never ends the thread at its start.
//
// Feed of the allocator
//   The broker also feeds the span source of the process, the source of
//   mint_node_span (foundation/alloc/Spans.h).  A take of the source that
//   finds a huge stack empty raises a demand word and wakes the broker through
//   the wake word of the source.  The broker parks on that word, so a miss of
//   the allocator and a notify of the broker reach it through one word.  It
//   books a span of the class of each demand on its node and feeds it onto
//   the huge stack, through the one definition of SpanFeedDoor in this
//   header.  The source keeps the census of each span, so the taker reads the
//   kind of its pages.
//
// This header is in the layer X4_concurrent of utils/rule-table.txt.

#include <fixy/Bands.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/concurrent/ParkWord.h>
#include <fixy/os/Cgroup.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Membarrier.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Pages.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/NoObject.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Backoff.h>
#include <foundation/core/Choice.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/core/Index.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/WipeOnForkBox.h>
#include <foundation/permissions/SingletonClaim.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::concurrent {

// A context of a test that books a span: it owns Test, and the tags of a
// booking, Alloc, IO and Block (booking).
template <class Ctx>
concept CtxBooksTestSpan = ::foundation::effects::IsCtx<Ctx>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::IO>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Block>;

template <class Ctx>
    requires CtxBooksTestSpan<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::os::BookedSpan, ::foundation::os::Errno>
book_test_span(Ctx const& ctx, ::foundation::os::RootSetRef const& roots, ::foundation::os::BookingFloor const& floor,
               ::foundation::os::SpanUnits units, ::foundation::os::Placement placement) noexcept;

// A context of a test that holds a take of a slot (the held take of
// foundation/core/HandoffSlot.h): it owns Test.
template <class Ctx>
concept CtxHoldsTake = ::foundation::effects::IsCtx<Ctx>
                    && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Test>;

// The key of a held take, for a context of a test.
template <class Ctx>
    requires CtxHoldsTake<Ctx>
[[nodiscard]] ::foundation::core::HeldTakeKey mint_held_take_key(Ctx const& ctx) noexcept;

}  // namespace fixy::concurrent

// The one definition of the door of a test to a held take.  The home row of
// utils/rule-table.txt names this header as its one home.  Its member is
// private, and its one friend is the mint of the key below.  No object of the
// class exists.
class foundation::core::HeldTakeDoor final : ::foundation::NoObject<HeldTakeDoor> {
    template <class Ctx>
        requires ::fixy::concurrent::CtxHoldsTake<Ctx>
    friend ::foundation::core::HeldTakeKey fixy::concurrent::mint_held_take_key(Ctx const& ctx) noexcept;

    [[nodiscard]] static constexpr HeldTakeKey make_() noexcept { return HeldTakeKey{}; }
};

namespace fixy::concurrent {

template <class Ctx>
    requires CtxHoldsTake<Ctx>
[[nodiscard]] ::foundation::core::HeldTakeKey mint_held_take_key(Ctx const& /*ctx*/) noexcept {
    return ::foundation::core::HeldTakeDoor::make_();
}

class KernelHugePageSource;

// The builder of a span of huge pages.  Its member is private, and its one
// friend is admit_huge_span.
class HugeSpanDoor;

// A booked span whose census measured its own range and holds each unit huge
// (span of huge pages).  Only admit_huge_span makes one.
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] HugeSpan final {
public:
    HugeSpan(HugeSpan&&) noexcept = default;
    HugeSpan(HugeSpan const&) = delete("a span has one owner, because its reservation unmaps it");
    HugeSpan& operator=(HugeSpan const&) = delete("a span has one owner, because its reservation unmaps it");
    HugeSpan& operator=(HugeSpan&&) = delete("a span owns one map for its life and takes no other map");
    ~HugeSpan() = default;

    // The bytes of the span.  The View borrows this span.
    [[nodiscard]] ::foundation::core::View<std::uint8_t> bytes() & noexcept { return span_.bytes(); }
    void bytes() && = delete("a View of a temporary span points into an unmapped range");

    // The address of the first byte, as a number, for a probe of the kernel.
    [[nodiscard]] std::uintptr_t address() const noexcept { return span_.address(); }

    // The count of the units, each of which a huge page maps.
    [[nodiscard]] ::foundation::os::SpanUnits units() const noexcept { return census_.units(); }

    // The placement that the bind of the booking gave.
    [[nodiscard]] ::foundation::os::Placement placement() const noexcept { return span_.placement(); }

    // The census that admitted the span.
    [[nodiscard]] ::foundation::os::SpanCensus census() const noexcept { return census_; }

private:
    friend class HugeSpanDoor;

    HugeSpan(::foundation::os::BookedSpan&& span, ::foundation::os::SpanCensus census) noexcept
        : span_{static_cast<::foundation::os::BookedSpan&&>(span)}, census_{census} {}

    ::foundation::os::BookedSpan span_;
    ::foundation::os::SpanCensus census_;
};

// A span of huge pages under the band of its measured backing.
using BackedHugeSpan = ::fixy::page_backing::Huge<HugeSpan>;

// The answer of an admission: the admitted span, or the span as it was.
using AdmittedSpan = ::foundation::core::OneOf<BackedHugeSpan, ::foundation::os::BookedSpan>;

[[nodiscard]] AdmittedSpan admit_huge_span(::foundation::os::BookedSpan&& span,
                                           ::foundation::os::SpanCensus census) noexcept;

// No object of the class exists.
class HugeSpanDoor final : ::foundation::NoObject<HugeSpanDoor> {
    friend AdmittedSpan fixy::concurrent::admit_huge_span(::foundation::os::BookedSpan&& span,
                                                          ::foundation::os::SpanCensus census) noexcept;

    [[nodiscard]] static HugeSpan build_(::foundation::os::BookedSpan&& span,
                                         ::foundation::os::SpanCensus census) noexcept {
        return HugeSpan{static_cast<::foundation::os::BookedSpan&&>(span), census};
    }
};

}  // namespace fixy::concurrent

// The one definition of the door to the key of a band of huge pages (span of
// huge pages).  Its member is private, and its one friend is
// admit_huge_span, beside the census of its span.  No object of the class
// exists.
class fixy::PageBackingKeyDoor final : ::foundation::NoObject<PageBackingKeyDoor> {
    friend ::fixy::concurrent::AdmittedSpan
    fixy::concurrent::admit_huge_span(::foundation::os::BookedSpan&& span,
                                      ::foundation::os::SpanCensus census) noexcept;

    [[nodiscard]] static constexpr PageBackingKey make_() noexcept { return PageBackingKey{}; }
};

namespace fixy::concurrent {

// Admits the span as a span of huge pages, under the band of the tier Huge,
// when the census measured its range and holds each unit huge (span of huge
// pages).  Each other span comes back as it was.  Complexity: O(1).
[[nodiscard]] inline AdmittedSpan admit_huge_span(::foundation::os::BookedSpan&& span,
                                                  ::foundation::os::SpanCensus census) noexcept {
    if (!census.is_census_of(span.range()) || !census.is_all_huge()) {
        return AdmittedSpan{static_cast<::foundation::os::BookedSpan&&>(span)};
    }
    return AdmittedSpan{::fixy::mint_band<BackedHugeSpan>(
        ::fixy::PageBackingKeyDoor::make_(),
        HugeSpanDoor::build_(static_cast<::foundation::os::BookedSpan&&>(span), census))};
}

}  // namespace fixy::concurrent

// The one definition of the door to the key of a booking (booking).  Its
// member is private, and its friends are the doors that book.  No object of
// the class exists.
class foundation::os::BookingDoor final : ::foundation::NoObject<BookingDoor> {
    template <class Ctx>
        requires ::fixy::concurrent::CtxBooksTestSpan<Ctx>
    friend ::foundation::core::Result<::foundation::os::BookedSpan, ::foundation::os::Errno>
    fixy::concurrent::book_test_span(Ctx const& ctx, ::foundation::os::RootSetRef const& roots,
                                     ::foundation::os::BookingFloor const& floor, ::foundation::os::SpanUnits units,
                                     ::foundation::os::Placement placement) noexcept;
    friend class ::fixy::concurrent::KernelHugePageSource;

    [[nodiscard]] static constexpr BookingKey make_() noexcept { return BookingKey{}; }
};

namespace fixy::concurrent {

// Books a span for a test (booking): book_span with the key of the door, the
// tags of the context, the borrow of the root set of the test and the proofs
// of the floor that the test minted.
template <class Ctx>
    requires CtxBooksTestSpan<Ctx>
[[nodiscard]] ::foundation::core::Result<::foundation::os::BookedSpan, ::foundation::os::Errno>
book_test_span(Ctx const& ctx, ::foundation::os::RootSetRef const& roots, ::foundation::os::BookingFloor const& floor,
               ::foundation::os::SpanUnits units, ::foundation::os::Placement placement) noexcept {
    namespace eff = ::foundation::effects;
    return ::foundation::os::book_span(
        ::foundation::os::BookingDoor::make_(), eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx),
        eff::extract_bare_from_ctx<eff::Effect::IO>(ctx), eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), roots,
        floor, units, placement);
}

// ── Source ──────────────────────────────────────────────────────────

// The brand of the thread of the broker.
struct BrokerThread final {};

// The context of the thread of the broker: the load row of a background
// thread.  It books, reads files, waits on a futex and reads the clock.
using BrokerCtx = ::foundation::effects::child_context_t<::fixy::BgLoadCtx, BrokerThread>;

// The key of a booking of a source (source key).  Its constructors are
// private, and the broker is its one friend, so only the thread of a broker
// books through a source.
class SourceKey;

// A source of spans for the broker (source): the host as the broker reads
// it.  It gives the THP mode of the system and the memory headroom of the
// cgroup, it books a span at a placement with the context of the thread of
// the broker, and it gives the census of a span that it booked.  Each door
// takes the key of a source, so only a broker calls it.  The kernel source
// reads the files of the kernel, books through the door of the booking, and
// gives the census of the booking.  A test source states each answer, so a
// test runs each arm of the broker on a host with no huge page free.
template <class Source>
concept HugePageSource = requires(Source& source, SourceKey const& key, BrokerCtx const& ctx,
                                  ::foundation::os::BookingFloor const& floor, ::foundation::os::SpanUnits units,
                                  ::foundation::os::Placement placement, ::foundation::os::BookedSpan const& span) {
    {
        source.thp_mode(key, ctx)
    } noexcept -> std::same_as<::foundation::core::Result<::fixy::pages::ThpMode, ::foundation::os::Errno>>;
    {
        source.memory_headroom(key, ctx)
    } noexcept -> std::same_as<
        ::foundation::core::Result<::foundation::core::Option<::foundation::core::ByteCount>, ::foundation::os::Errno>>;
    {
        source.book(key, ctx, floor, units, placement)
    } noexcept -> std::same_as<::foundation::core::Result<::foundation::os::BookedSpan, ::foundation::os::Errno>>;
    {
        source.census_of(key, span)
    } noexcept -> std::same_as<::foundation::core::Result<::foundation::os::SpanCensus, ::foundation::os::Errno>>;
};

template <HugePageSource Source>
class HugePageBroker;

}  // namespace fixy::concurrent

// The one definition of the door of a broker to the span source of the
// process (foundation/alloc/Spans.h): the demand words, the wake word and the
// feed of a booked span.  Its members are private, and its one friend is the
// broker, so only the thread of a broker feeds the source.  The source lives
// for the process, so the broker holds no borrow of it.  No object of the
// class exists.
class foundation::alloc::SpanFeedDoor final : ::foundation::NoObject<SpanFeedDoor> {
    template <::fixy::concurrent::HugePageSource Source>
    friend class ::fixy::concurrent::HugePageBroker;

    // The demand of the huge class on the node, with acquire order.
    [[nodiscard]] static std::uint32_t demand_(NodeStackIndex node, HugeSpanClass huge_class) noexcept {
        return detail::process_span_source_().huge_demand_(node, huge_class);
    }

    // The word on which the broker parks, which a miss of the source wakes.
    [[nodiscard]] static ::foundation::os::WakeWord const& wake_word_() noexcept {
        return detail::process_span_source_().demand_wake_;
    }

    // The feed of an admitted span onto its huge stack, or the span back.
    [[nodiscard]] static ::foundation::core::Option<::foundation::os::BookedSpan>
    feed_(::foundation::os::BookedSpan&& span, ::foundation::os::SpanCensus census) noexcept {
        return detail::process_span_source_().feed_(static_cast<::foundation::os::BookedSpan&&>(span), census);
    }
};

namespace fixy::concurrent {

// The constructors are user-provided, so no byte route builds a key.
class [[nodiscard]] SourceKey final {
    template <HugePageSource Source>
    friend class HugePageBroker;

    constexpr SourceKey() noexcept {}
    constexpr SourceKey(SourceKey const&) noexcept {}

public:
    SourceKey& operator=(SourceKey const&) = delete("a key of a source lives for the call of its broker");
};

// The source of the kernel (source): the THP mode of the system file, the
// headroom of the cgroup of the process, and book_span with the key of the
// door, the tags of the context of the thread of the broker and the borrow of
// a root set.  Its census is the census of the booking.  It holds the borrow
// that the owner of the broker gave at its make, and no other state.  The
// thread of the broker reads the borrow, and the set ends only after the
// broker: the end of the set ends the process while the borrow lives.
class KernelHugePageSource final {
public:
    // The source of the roots of roots.
    explicit KernelHugePageSource(::foundation::os::RootSetRef const& roots) noexcept : roots_{roots} {}

    [[nodiscard]] ::foundation::core::Result<::fixy::pages::ThpMode, ::foundation::os::Errno>
    thp_mode(SourceKey const& /*key*/, BrokerCtx const& ctx) noexcept {
        return ::fixy::pages::read_thp_mode(ctx);
    }

    [[nodiscard]] ::foundation::core::Result<::foundation::core::Option<::foundation::core::ByteCount>,
                                             ::foundation::os::Errno>
    memory_headroom(SourceKey const& /*key*/, BrokerCtx const& ctx) noexcept {
        return ::fixy::cgroup::read_memory_headroom(ctx);
    }

    [[nodiscard]] ::foundation::core::Result<::foundation::os::BookedSpan, ::foundation::os::Errno>
    book(SourceKey const& /*key*/, BrokerCtx const& ctx, ::foundation::os::BookingFloor const& floor,
         ::foundation::os::SpanUnits units, ::foundation::os::Placement placement) noexcept {
        namespace eff = ::foundation::effects;
        return ::foundation::os::book_span(
            ::foundation::os::BookingDoor::make_(), eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx),
            eff::extract_bare_from_ctx<eff::Effect::IO>(ctx), eff::extract_bare_from_ctx<eff::Effect::Block>(ctx),
            roots_, floor, units, placement);
    }

    [[nodiscard]] ::foundation::core::Result<::foundation::os::SpanCensus, ::foundation::os::Errno>
    census_of(SourceKey const& /*key*/, ::foundation::os::BookedSpan const& span) noexcept {
        return span.census();
    }

private:
    // Const, so the broker that holds the source stays Synchronized: a const
    // member that is Shareable takes a shared write (foundation/Transfer.h).
    ::foundation::os::RootSetRef const roots_;
};

// ── Stash and demand ────────────────────────────────────────────────

// The nodes of a stash, and the slots of each node.
inline constexpr std::size_t kStashNodes = 8;
inline constexpr std::size_t kSlotsPerNode = 4;

// The node of a stash.
using StashNode = ::foundation::core::Index<kStashNodes>;

// The count of spans that one lease of a demand asks for.
using DemandCount = ::foundation::core::Ranged<1, kSlotsPerNode>;

// The role of the filler of the slots of a stash.
struct StashRole final {};

// The one filler of the slots of a stash: the thread of a broker.  It makes
// the proof of the filler, and only a broker calls it.  The owner of the
// slots is this class and not the broker, so the walks of the transfer
// properties do not read the broker again through the type of a slot.
class StashFiller final : ::foundation::NoObject<StashFiller> {
    template <HugePageSource Source>
    friend class HugePageBroker;

    [[nodiscard]] static ::foundation::SoleWriterProof<StashFiller, StashRole> prove_() noexcept {
        return ::foundation::SoleWriterProof<StashFiller, StashRole>{};
    }
};

// The slot of a stash that holds one span.
using StashSlot = ::foundation::core::HandoffSlot<BackedHugeSpan, StashFiller, StashRole>;

// The cells of a stash that a child of fork() reads empty
// (foundation/os/WipeOnForkBox.h): a slot of a handoff for each span, and the
// standing demand of each node.  Each cell is alone on its cache line.
struct StashCells final {
    ::foundation::core::CacheLine<StashSlot> slots[kStashNodes][kSlotsPerNode]{};
    ::foundation::core::CacheLine<::foundation::core::Atomic<std::uint32_t>> demand[kStashNodes]{};
};

// The standing demand of a taker for spans of one node (demand).  The lease
// adds its count to the demand of its node, and its end takes the count
// back.  It moves, and it does not copy.  It refers to a cell of its broker,
// so it ends before the broker ends.
class [[nodiscard]] DemandLease final {
public:
    DemandLease(DemandLease&& other) noexcept : cell_{other.cell_}, count_{other.count_} { other.cell_ = nullptr; }
    DemandLease(DemandLease const&) = delete("a lease adds its count one time and takes it back one time");
    DemandLease& operator=(DemandLease const&) = delete("a lease adds its count one time and takes it back one time");
    DemandLease& operator=(DemandLease&&) = delete("a lease holds the demand of one node for its life");

    ~DemandLease() {
        if (cell_ != nullptr) static_cast<void>(cell_->fetch_sub_acq_rel(count_));
    }

private:
    template <HugePageSource Source>
    friend class HugePageBroker;

    DemandLease(::foundation::core::Atomic<std::uint32_t>& cell, std::uint32_t count) noexcept
        : cell_{&cell}, count_{count} {}

    ::foundation::core::Atomic<std::uint32_t>* cell_ = nullptr;
    std::uint32_t count_ = 0;
};

// ── Broker ──────────────────────────────────────────────────────────

// The state of a broker, which only its thread writes (broker).
enum class BrokerStatus : std::uint8_t {
    running = 0,
    stopped = 1,
    thp_never = 2,
};

// The delay of the next try after a refused booking, in milliseconds.
using RetryBackoff = ::foundation::core::Backoff<::foundation::core::unit::Millisecond, 100, 30000>;

// The bytes that a booking leaves below the headroom of its cgroup.
inline constexpr std::uint64_t kHeadroomMarginBytes = std::uint64_t{512} << 20;

// The tag of the one broker of the process (the singleton claim).
struct HugePageBrokerTag final {};

// A context that starts a broker: it starts threads, allocates, waits on a
// futex and calls membarrier.
template <class Ctx>
concept CtxStartsBroker = ::fixy::thread::CtxStartsThreads<Ctx> && ::fixy::futex::CtxMayUseFutex<Ctx>
                       && ::fixy::membarrier::CtxAdmitsMembarrier<Ctx>
                       && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>;

// The gate of mint_huge_page_broker: a context that starts a broker, and a
// source of spans that moves.
template <class Ctx, class Source>
concept CtxStartsBrokerOf =
    CtxStartsBroker<Ctx> && HugePageSource<Source> && std::is_nothrow_move_constructible_v<Source>;

// The refused rounds of a broker and the delay of its next try, read as one
// word, so a test reads a pair that one round wrote.  The count of the rounds
// stays at its maximum, and the delay comes from RetryBackoff, which doubles
// up to its cap: neither wraps.
struct RetryState final {
    std::uint32_t refused_rounds = 0;
    std::uint32_t delay_ms = 0;
};

// The one broker of huge pages of the process (broker).  Its thread books
// spans for the standing demand of each node, inside the headroom of its
// cgroup, and fills the slots of the stash.  It also books for the demand
// words of the span source of the process, and feeds each booked span onto
// the huge stack of the source (foundation/alloc/Spans.h).  Each thread takes
// a span of its node with take, which issues no system call.  A miss counts
// and wakes the thread of the broker with at most one futex wake.  A refused
// round waits a backoff before its next try.  The THP mode never stops the
// thread at its start.  The broker does not move, so mint_huge_page_broker
// builds it in a Box.  Its constructor takes the singleton claim of the
// broker of the process and the box of its cells, which only their mints
// make.
//
// The thread parks on the wake word of the span source, so a miss of the
// allocator and a notify of the broker wake it through one word.  With no
// demand of either kind, it parks with no deadline, so an idle broker wakes
// for no timer.  The span source lives for the process, so the broker holds
// no borrow of it.
//
// The source is a plain part that only the thread of the broker writes, and
// each public door is const, so the class is synchronized{}.
template <HugePageSource Source>
class[[= ::foundation::transfer::synchronized{}]] HugePageBroker final {
public:
    // Starts the thread of the broker.  A thread that does not start leaves
    // the broker with no thread (holds_thread).
    template <class Ctx>
        requires CtxStartsBroker<Ctx>
    HugePageBroker(Ctx const& ctx, Source&& source, ::foundation::os::SpanUnits units,
                   ::foundation::os::BookingFloor const& floor,
                   ::foundation::permissions::SingletonClaim<HugePageBrokerTag>&& claim,
                   ::foundation::os::WipeOnForkBox<StashCells>&& cells, ParkSeed seed) noexcept
        : source_{static_cast<Source&&>(source)},
          units_{units},
          floor_{floor},
          claim_{static_cast<::foundation::permissions::SingletonClaim<HugePageBrokerTag>&&>(claim)},
          cells_{static_cast<::foundation::os::WipeOnForkBox<StashCells>&&>(cells)},
          parker_{seed} {
        auto started = ::fixy::thread::mint_owner_thread<&HugePageBroker::thread_, &HugePageBroker::request_stop_>(
            ctx, ::fixy::thread::ThreadOptions{}, *this, [](HugePageBroker& broker) noexcept {
                BrokerCtx const broker_ctx{
                    ::foundation::effects::host::BackgroundOwner::mint_background_context<BrokerThread>()};
                set_normal_policy_(broker_ctx);
                broker.run_(broker_ctx);
            });
        static_cast<void>(started);
    }

    HugePageBroker(HugePageBroker const&) = delete("the thread of a broker borrows it at one address");
    HugePageBroker& operator=(HugePageBroker const&) = delete("the thread of a broker borrows it at one address");
    ~HugePageBroker() = default;

    // True when the thread of the broker runs or has not joined.
    [[nodiscard]] bool holds_thread() const noexcept { return thread_.holds_thread(); }

    // A span of huge pages of the node, or no value when the stash of the node
    // holds none.  A take that finds a span issues no system call.  A miss
    // counts and wakes the thread of the broker, with at most one futex wake.
    // Complexity: kSlotsPerNode takes at most.
    [[nodiscard]] ::foundation::core::Option<BackedHugeSpan> take(StashNode node) const noexcept {
        for (auto& slot : cells_->slots[node.raw()]) {
            ::foundation::core::Option<BackedHugeSpan> taken = slot->take();
            if (taken.is_some()) return taken;
        }
        misses_.add(1);
        parker_.notify(wake_word_());
        return ::foundation::core::Option<BackedHugeSpan>{};
    }

    // The take of a test: take, with the held take of each slot, so body runs
    // while the slot of the span holds the state taking, as when a taker loses
    // its CPU inside take (the held take of foundation/core/HandoffSlot.h).
    template <class Body>
        requires ::foundation::linear::LentNothrowCall<Body&> && ::foundation::linear::HoldsNoLinearValue<Body>
    [[nodiscard]] ::foundation::core::Option<BackedHugeSpan> take_held(::foundation::core::HeldTakeKey const& key,
                                                                       StashNode node, Body&& body) const noexcept {
        ::foundation::linear::lend_kept(body);
        for (auto& slot : cells_->slots[node.raw()]) {
            ::foundation::core::Option<BackedHugeSpan> taken = slot->take_held(key, body);
            if (taken.is_some()) return taken;
        }
        misses_.add(1);
        parker_.notify(wake_word_());
        return ::foundation::core::Option<BackedHugeSpan>{};
    }

    // Declares a standing demand of count spans of the node, which holds
    // while the lease lives, and wakes the thread of the broker.
    [[nodiscard]] DemandLease declare(StashNode node, DemandCount count) const noexcept {
        ::foundation::core::Atomic<std::uint32_t>& cell = *cells_->demand[node.raw()];
        static_cast<void>(cell.fetch_add_acq_rel(count.raw()));
        parker_.notify(wake_word_());
        return DemandLease{cell, count.raw()};
    }

    // True when the thread of the broker marked the wake word parked, for a
    // test.  The thread can still find work in its test and run on, so only a
    // rise of count_sleeps tells that it waits (the parked and asleep of
    // foundation/os/WakeWord.h).
    [[nodiscard]] bool is_parked() const noexcept { return wake_word_().is_parked(); }

    // The futex wakes that the wake word issued, for a test: a miss while the
    // broker runs issues none.
    [[nodiscard]] std::uint32_t count_wakes() const noexcept { return wake_word_().count_wakes(); }

    // The parks on the wake word that passed their test and waited, for a
    // test.  The word is the word of the span source of the process, and one
    // broker of the process parks on it, so a test reads the count before it
    // mints the broker, and a rise tells that this broker waits.
    [[nodiscard]] static std::uint32_t count_sleeps() noexcept {
        return ::foundation::alloc::SpanFeedDoor::wake_word_().count_sleeps();
    }

    // The refused rounds and the delay of the next try, as the last round
    // wrote them.
    [[nodiscard]] RetryState retry_state() const noexcept {
        std::uint64_t const word = retry_.load_acquire();
        return RetryState{static_cast<std::uint32_t>(word >> 32U), static_cast<std::uint32_t>(word)};
    }

    // The count of the spans that the stash of the node holds.  A take on
    // another thread can lower it at once.  Complexity: kSlotsPerNode loads.
    [[nodiscard]] std::uint32_t held(StashNode node) const noexcept { return held_spans_(node.raw()); }

    // The state of the broker, which its thread sets.
    [[nodiscard]] BrokerStatus status() const noexcept { return status_.load_acquire(); }

    // The count of the takes that found no span.
    [[nodiscard]] std::uint64_t misses() const noexcept { return misses_.read(); }

    // The count of the rounds in which the headroom, the source, the census or
    // the admission refused a booking.
    [[nodiscard]] std::uint64_t refusals() const noexcept { return retry_state().refused_rounds; }

private:
    // The stop hook of the thread: the body reads the stop at its next round.
    void request_stop_() noexcept {
        should_stop_.store_release(true);
        wake_word_().wake();
    }

    // The word on which the thread parks: the wake word of the span source.
    [[nodiscard]] ::foundation::os::WakeWord const& wake_word_() const noexcept {
        return ::foundation::alloc::SpanFeedDoor::wake_word_();
    }

    // The policy of a thread that may wait in the kernel: SCHED_OTHER at nice
    // 0.  A start inherits the policy and the nice value of its starter, and a
    // starved broker that holds a lock of the kernel stalls each other thread.
    // A refused call keeps the inherited value: a raise of the nice value back
    // to 0 needs a privilege.
    static void set_normal_policy_(BrokerCtx const& ctx) noexcept {
        namespace sc = ::fixy::atom::syscall;
        static_cast<void>(::fixy::sched::mint_scheduler_policy<::fixy::SchedulerPolicy_v::Other>(
            ctx, ::fixy::mint_grant_key<sc::SyscallId::sched_setscheduler>(ctx), [](auto /*proof*/) noexcept {}));
        static_cast<void>(::fixy::sched::mint_priority<0>(ctx, ::fixy::mint_grant_key<sc::SyscallId::setpriority>(ctx),
                                                          [](auto /*proof*/) noexcept {}));
    }

    // True when a demand word of the span source asks for a span.  Complexity:
    // kNodeStackCount × kHugeSpanClassCount loads.
    [[nodiscard]] bool has_feed_demand_() const noexcept {
        for (std::size_t node = 0; node < ::foundation::alloc::kNodeStackCount; ++node) {
            for (std::size_t huge = 0; huge < ::foundation::alloc::kHugeSpanClassCount; ++huge) {
                if (feed_demand_(node, huge) != 0) return true;
            }
        }
        return false;
    }

    // The demand word of the huge class on the node of the span source.
    [[nodiscard]] std::uint32_t feed_demand_(std::size_t node, std::size_t huge) const noexcept {
        return ::foundation::alloc::SpanFeedDoor::demand_(
            ::foundation::alloc::NodeStackIndex::check(node).expect("a node with stacks"),
            ::foundation::alloc::HugeSpanClass::check(huge).expect("a huge class"));
    }

    // The count of the full slots of the node.
    [[nodiscard]] std::uint32_t held_spans_(std::size_t node) const noexcept {
        std::uint32_t held = 0;
        for (auto const& slot : cells_->slots[node])
            held += slot->is_full() ? 1U : 0U;
        return held;
    }

    // The spans that the demand of the node asks its slots to hold: at most
    // the count of the slots of a node.
    [[nodiscard]] std::uint32_t wanted_spans_(std::size_t node) const noexcept {
        return ::foundation::core::min(cells_->demand[node]->load_acquire(), std::uint32_t{kSlotsPerNode});
    }

    // True when the demand of a node passes the spans that its slots hold.
    // Complexity: kStashNodes × kSlotsPerNode loads.
    [[nodiscard]] bool lacks_spans_() const noexcept {
        for (std::size_t node = 0; node < kStashNodes; ++node) {
            if (held_spans_(node) < wanted_spans_(node)) return true;
        }
        return false;
    }

    // True when a node has a standing demand of the stash or of the span
    // source.  Complexity: the loads of has_feed_demand_.
    [[nodiscard]] bool has_demand_() const noexcept {
        for (std::size_t node = 0; node < kStashNodes; ++node) {
            if (wanted_spans_(node) != 0) return true;
        }
        return has_feed_demand_();
    }

    // How a round of the thread ended.
    enum class RoundEnd : std::uint8_t {
        // No booking of the round was refused.
        booked,
        // The headroom, the source, the census or the admission refused a
        // booking of the round.
        refused,
        // A node lacked spans and found no empty slot, because a taker holds
        // a slot in the middle of its take.
        slot_held,
    };

    // How one booking for a node of the stash ended.
    enum class BookEnd : std::uint8_t {
        // The span went into a slot of the node.
        booked,
        // The headroom, the source, the census or the admission refused the
        // booking.
        refused,
        // No slot of the node was empty: a taker holds a slot in the middle of
        // its take, so the node reads fewer spans than its demand.  The span
        // stays the spare of the node.
        no_free_slot,
    };

    // The deadline of the delay of the backoff, on the monotonic clock.
    [[nodiscard]] static ::fixy::futex::Deadline deadline_of_(BrokerCtx const& ctx, RetryBackoff backoff) noexcept {
        return ::fixy::futex::Deadline::after(
                   ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx),
                   ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
                   backoff.delay().raw() * kNanosecondsPerMillisecond)
            .expect("the monotonic clock gives a reading");
    }

    // Parks the thread after a round.  After a refused round, the thread waits
    // the whole delay of its backoff (wait_out_delay_).  After a round that
    // booked, it parks until a demand, a miss or a stop.  With a standing
    // demand, that park also ends at the deadline of the backoff, so the
    // thread refills a slot that a take emptied with no wake from the take.
    void wait_for_work_(BrokerCtx const& ctx, RetryBackoff backoff, RoundEnd end) noexcept {
        if (end == RoundEnd::refused) {
            wait_out_delay_(ctx, deadline_of_(ctx, backoff));
            return;
        }
        if (end == RoundEnd::slot_held) {
            // The node still lacks spans while the taker holds its slot, so a
            // test of the lack would end the park at once.  The park ends at a
            // notify: a miss, a demand or a stop.  The next round then puts
            // the spare in the slot that the take emptied, with no booking.
            auto const has_notice = [](HugePageBroker const& broker) noexcept {
                return broker.should_stop_.load_acquire() || broker.has_feed_demand_();
            };
            static_cast<void>(parker_.park_unless(ctx, wake_word_(), has_notice, std::as_const(*this)));
            return;
        }
        auto const has_work = [](HugePageBroker const& broker) noexcept {
            return broker.should_stop_.load_acquire() || broker.lacks_spans_() || broker.has_feed_demand_();
        };
        if (!has_demand_()) {
            static_cast<void>(parker_.park_unless(ctx, wake_word_(), has_work, std::as_const(*this)));
            return;
        }
        static_cast<void>(
            parker_.park_unless_until(ctx, wake_word_(), deadline_of_(ctx, backoff), has_work, std::as_const(*this)));
    }

    // Parks the thread until the deadline or a stop.  The refused demand still
    // stands, so a park that ended at that demand would book again at once,
    // with no delay.  A miss or a new demand wakes the park, and the thread
    // parks again until the same deadline.  So the refused booking runs again
    // only after its delay.  Complexity: one park, and one more for each wake
    // before the deadline.
    void wait_out_delay_(BrokerCtx const& ctx, ::fixy::futex::Deadline until) noexcept {
        auto const should_stop = [](HugePageBroker const& broker) noexcept {
            return broker.should_stop_.load_acquire();
        };
        ParkEnd ended = ParkEnd::woken;
        while (ended == ParkEnd::woken) {
            ended = parker_.park_unless_until(ctx, wake_word_(), until, should_stop, std::as_const(*this));
        }
    }

    // True when the headroom of the cgroup holds one more span of units units
    // and the margin.  A host with no limit, or a cgroup that the source cannot
    // read, gives true.
    [[nodiscard]] bool has_headroom_(SourceKey const& key, BrokerCtx const& ctx, std::size_t units) noexcept {
        std::uint64_t const needed = units * ::foundation::core::kHugePageBytes.raw() + kHeadroomMarginBytes;
        return source_.memory_headroom(key, ctx).match(
            [needed](::foundation::core::Option<::foundation::core::ByteCount> room) noexcept {
                return room.match(
                    [needed](::foundation::core::ByteCount bytes) noexcept { return bytes.raw() >= needed; },
                    []() noexcept { return true; });
            },
            [](::foundation::os::Errno) noexcept { return true; });
    }

    // Books one span of units units on the node, inside the headroom: no
    // value when the headroom or the source refuses it.
    [[nodiscard]] ::foundation::core::Option<::foundation::os::BookedSpan>
    book_one_(SourceKey const& key, BrokerCtx const& ctx, std::size_t node,
              ::foundation::os::SpanUnits units) noexcept {
        using Answer = ::foundation::core::Option<::foundation::os::BookedSpan>;
        if (!has_headroom_(key, ctx, units.raw())) return Answer{};
        ::foundation::os::Placement const placement = ::foundation::os::NumaNodeId::check(node).match(
            [](::foundation::os::NumaNodeId id) noexcept { return ::foundation::os::Placement::on_node(id); },
            []() noexcept { return ::foundation::os::Placement::unknown(); });
        return source_.book(key, ctx, floor_, units, placement).ok();
    }

    // Books one span of the huge class on the node for the span source, and
    // feeds it onto the huge stack of the source.  False when the headroom,
    // the source or the census refuses the booking, or when the source gives
    // the span back because its census holds a unit of base pages.  The span
    // then ends.
    [[nodiscard]] bool feed_one_(BrokerCtx const& ctx, std::size_t node, std::size_t huge) noexcept {
        SourceKey const key{};
        ::foundation::os::SpanUnits const units =
            ::foundation::os::SpanUnits::check(std::int64_t{1} << huge).expect("a huge class holds at most 64 units");
        ::foundation::core::Option<::foundation::os::BookedSpan> booked = book_one_(key, ctx, node, units);
        CRUCIBLE_LET_ELSE(span, std::move(booked), false);
        ::foundation::core::Result<::foundation::os::SpanCensus, ::foundation::os::Errno> counted =
            source_.census_of(key, span);
        CRUCIBLE_LET_ELSE(census, std::move(counted).ok(), false);
        ::foundation::core::Option<::foundation::os::BookedSpan> back =
            ::foundation::alloc::SpanFeedDoor::feed_(std::move(span), census);
        return back.is_none();
    }

    // Puts a span in a slot of the node (BookEnd).  The spare of the node goes
    // first, with no booking.  With no spare, the thread books one span, and
    // the headroom, the source, the census or the admission can refuse it.  A
    // span that finds no empty slot stays the spare of the node, so a taker
    // that holds a slot costs one booking and no more.  The spares are locals
    // of the body of the thread (run_), so no other thread reaches them.
    [[nodiscard]] BookEnd book_for_(BrokerCtx const& ctx, std::size_t node,
                                    ::foundation::core::Option<BackedHugeSpan>& spare) noexcept {
        ::foundation::SoleWriterProof<StashFiller, StashRole> const proof = StashFiller::prove_();
        ::foundation::core::Option<BackedHugeSpan> held = spare.take();
        if (held.is_some()) return place_(proof, node, std::move(held).expect("the spare of the node"), spare);
        SourceKey const key{};
        ::foundation::core::Option<::foundation::os::BookedSpan> booked = book_one_(key, ctx, node, units_);
        CRUCIBLE_LET_ELSE(span, std::move(booked), BookEnd::refused);
        ::foundation::core::Result<::foundation::os::SpanCensus, ::foundation::os::Errno> counted =
            source_.census_of(key, span);
        CRUCIBLE_LET_ELSE(census, std::move(counted).ok(), BookEnd::refused);
        AdmittedSpan admitted = admit_huge_span(std::move(span), census);
        if (!admitted.template is<BackedHugeSpan>()) return BookEnd::refused;
        return place_(proof, node, std::move(admitted).template expect<BackedHugeSpan>("an admitted span"), spare);
    }

    // Puts span in the first empty slot of the node, or keeps it as spare when
    // no slot is empty.
    [[nodiscard]] BookEnd place_(::foundation::SoleWriterProof<StashFiller, StashRole> const& proof, std::size_t node,
                                 BackedHugeSpan&& span, ::foundation::core::Option<BackedHugeSpan>& spare) noexcept {
        ::foundation::core::Option<BackedHugeSpan> back = fill_from_(proof, node, 0, std::move(span));
        if (back.is_none()) return BookEnd::booked;
        spare = std::move(back);
        return BookEnd::no_free_slot;
    }

    // Puts the span in the first empty slot of the node at or after the slot,
    // and gives the span back when no such slot is empty.  A span does not
    // assign, so each slot that gives it back hands it to the next call.
    // Complexity: kSlotsPerNode fills at most.
    [[nodiscard]] ::foundation::core::Option<BackedHugeSpan>
    fill_from_(::foundation::SoleWriterProof<StashFiller, StashRole> const& proof, std::size_t node, std::size_t slot,
               BackedHugeSpan&& span) noexcept {
        ::foundation::core::Option<BackedHugeSpan> back = cells_->slots[node][slot]->fill(proof, std::move(span));
        if (back.is_none() || slot + 1 == kSlotsPerNode) return back;
        return fill_from_(proof, node, slot + 1,
                          std::move(back).expect("a slot that is not empty gives the span back"));
    }

    // One round of the feed of the span source: a booking for each span of
    // demand of each huge class on each node, while no booking is refused.
    // True when no booking was refused.  Complexity: one booking for each span
    // of demand, and the loads of has_feed_demand_.
    [[nodiscard]] bool feed_round_(BrokerCtx const& ctx) noexcept {
        for (std::size_t node = 0; node < ::foundation::alloc::kNodeStackCount; ++node) {
            for (std::size_t huge = 0; huge < ::foundation::alloc::kHugeSpanClassCount; ++huge) {
                while (feed_demand_(node, huge) != 0 && !should_stop_.load_acquire()) {
                    if (!feed_one_(ctx, node, huge)) return false;
                }
            }
        }
        return true;
    }

    // Writes the refused rounds and the delay of the next try as one word.
    void publish_retry_(std::uint32_t refused_rounds, RetryBackoff backoff) noexcept {
        std::uint64_t const delay = backoff.delay().raw();
        retry_.store_release((std::uint64_t{refused_rounds} << 32U) | delay);
    }

    // The body of the thread (broker).  The THP mode never ends it at its
    // start.  Each round books for each node of the stash that lacks spans and
    // for the demand of the span source, then parks.  A round with a refused
    // booking doubles the backoff, and the thread waits the whole delay
    // before the next round.  Each other round starts the backoff again at
    // its first delay.  A node that finds no empty slot books no more in the
    // round, and the thread parks until a notify (RoundEnd).  A node with no
    // demand ends its spare.
    void run_(BrokerCtx const& ctx) noexcept {
        SourceKey const key{};
        bool const is_thp_never = source_.thp_mode(key, ctx).match(
            [](::fixy::pages::ThpMode mode) noexcept { return mode == ::fixy::pages::ThpMode::never; },
            [](::foundation::os::Errno) noexcept { return false; });
        if (is_thp_never) {
            status_.store_release(BrokerStatus::thp_never);
            return;
        }
        RetryBackoff backoff = RetryBackoff::first();
        std::uint32_t refused_rounds = 0;
        // The span of each node that found no empty slot (BookEnd).
        ::foundation::core::Option<BackedHugeSpan> spares[kStashNodes]{};
        while (!should_stop_.load_acquire()) {
            bool is_refused = false;
            bool is_slot_held = false;
            for (std::size_t node = 0; node < kStashNodes && !is_refused; ++node) {
                if (wanted_spans_(node) == 0) spares[node] = ::foundation::core::Option<BackedHugeSpan>{};
                BookEnd ended = BookEnd::booked;
                while (ended == BookEnd::booked && held_spans_(node) < wanted_spans_(node)
                       && !should_stop_.load_acquire()) {
                    ended = book_for_(ctx, node, spares[node]);
                }
                is_refused = ended == BookEnd::refused;
                is_slot_held = is_slot_held || ended == BookEnd::no_free_slot;
            }
            if (!is_refused) is_refused = !feed_round_(ctx);
            if (is_refused) refused_rounds = ::foundation::core::saturating_add(refused_rounds, std::uint32_t{1});
            backoff = is_refused ? backoff.doubled() : RetryBackoff::first();
            publish_retry_(refused_rounds, backoff);
            RoundEnd const end =
                is_refused ? RoundEnd::refused : (is_slot_held ? RoundEnd::slot_held : RoundEnd::booked);
            wait_for_work_(ctx, backoff, end);
        }
        status_.store_release(BrokerStatus::stopped);
    }

    static constexpr std::uint64_t kNanosecondsPerMillisecond = 1000000U;

    Source source_;
    ::foundation::os::SpanUnits const units_;
    // The proofs that the broker was minted with: each booking takes them.
    ::foundation::os::BookingFloor const floor_;
    ::foundation::permissions::SingletonClaim<HugePageBrokerTag> const claim_;
    ::foundation::os::WipeOnForkBox<StashCells> const cells_;
    // Each waker of the word is rare and outside of the record path: a take that finds no span, a demand of
    // the owner, and the stop.  So the word can take the fence on both sides (fixy/concurrent/ParkWord.h).
    // It keeps the expedited kind, because the broker parks rarely too.
    WordParker const parker_;
    mutable ::foundation::core::Tally misses_{};
    // The refused rounds in the high half and the delay of the next try in
    // milliseconds in the low half (publish_retry_).
    ::foundation::core::Atomic<std::uint64_t> retry_{std::uint64_t{RetryBackoff::first().delay().raw()}};
    ::foundation::core::Atomic<bool> should_stop_{false};
    ::foundation::core::Atomic<BrokerStatus> status_{BrokerStatus::running};
    ::fixy::thread::OwnerThread<HugePageBroker> thread_{};
};

// The broker of the process, with spans of units units for its stash, which
// feeds the span source of the process, in a Box (broker).  The proofs tell
// that the kernel faults a fresh mapping under the lock of the mapping and
// gives the census of a span.  No value when the base page is not 4 KiB, when
// another broker lives, when the cells do not map, or when the thread does
// not start.  Complexity: two system calls of the map and one start of a
// thread.
template <class Ctx, class Source>
    requires CtxStartsBrokerOf<Ctx, Source>
[[nodiscard]] ::foundation::core::Option<::foundation::core::Box<HugePageBroker<Source>>>
mint_huge_page_broker(Ctx const& ctx, Source source, ::foundation::os::SpanUnits units,
                      ::foundation::os::FlagAdmitted<::foundation::os::KernelFlag::per_vma_anonymous_fault> fault,
                      ::foundation::os::FlagAdmitted<::foundation::os::KernelFlag::pagemap_scan> census) noexcept {
    namespace eff = ::foundation::effects;
    using Broker = HugePageBroker<Source>;
    using Minted = ::foundation::core::Option<::foundation::core::Box<Broker>>;
    std::uint64_t const page =
        ::foundation::os::read_auxiliary(::foundation::os::AuxiliaryEntry::page_size).value_or(0);
    if (page != ::foundation::os::kHugeUnitPageBytes) return Minted{};
    CRUCIBLE_LET_ELSE(claim, ::foundation::permissions::mint_singleton_claim<HugePageBrokerTag>(), Minted{});
    ::foundation::core::Result<::foundation::os::WipeOnForkBox<StashCells>, ::foundation::os::Errno> mapped =
        ::foundation::os::map_wipe_on_fork_box<StashCells>(eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx));
    CRUCIBLE_LET_ELSE(cells, std::move(mapped).ok(), Minted{});
    ParkSeed const seed = mint_park_seed(ctx, mint_asymmetric_fence(ctx));
    ::foundation::os::BookingFloor const floor{fault, census};
    ::foundation::core::Box<Broker> broker = ::foundation::core::mint_box_built<Broker>(
        eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx),
        [&ctx, &source, units, &floor, &claim, &cells, seed]() noexcept {
            return Broker{ctx, std::move(source), units, floor, std::move(claim), std::move(cells), seed};
        });
    if (!broker->holds_thread()) return Minted{};
    return Minted::some(std::move(broker));
}

}  // namespace fixy::concurrent
