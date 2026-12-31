#pragma once

// The requests of a ring of io_uring: reads and writes of files that the kernel makes, each one with
// a completion that owns its buffer (fixy/concurrent/Completion.h).
//
//   using Ring = RingOf<engine<IoUring>, sq_entries<64>, ring_flag<SingleIssuer>, ring_flag<DeferTaskrun>>;
//   auto [value, ring_back] = mint_ring_requests(ctx, std::move(ring), [&](auto& requests) noexcept {
//       return mint_completion<Policy, TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
//           auto request = requests.read(std::move(source), file.ref(), offset, std::move(buffer)).expect("...");
//           auto [end, own_buffer] = requests.wait(ctx, std::move(request));
//           ...
//       });
//   });
//
// Scope
//   mint_ring_requests takes the ring and gives it back with the value of the body.  So one scope at a
//   time uses a ring.  The scope of a cell can stand inside of this one, or this one inside of it.
//
// Calls of the kernel
//   read and write put a request into the queue of the ring and make no call.  wait gives the queued
//   requests to the kernel and waits for an end, in one call.  So one request costs one call, and so
//   do many requests that a caller queues before its first wait.  A request whose end came with an
//   earlier call costs none.
//     wait(ctx, request)     the end of one request, with its buffer
//     wait_for_each(ctx)     returns when each request ended, with one call for all of them
//     start_queued(ctx)      gives the queued requests to the kernel and waits for none, for a thread
//                            that works while the kernel does
//
// Bytes in memory and bytes of a device
//   A ring gains its time from a device, which then has many requests at one time.  Eight or more reads
//   of one wait take a small part of the time of as many calls of read_full_at (fixy/os/Fs.h), and about
//   the time of eight threads that make these calls, with less CPU time than them.  One read alone takes
//   the same time in both forms.
//   For bytes that the kernel has in memory, a ring gains nothing.  Many reads take the time of plain
//   calls, and one read of some pages is slower.  Such a caller keeps read_full_at, or it divides the
//   copy over threads.  bench/bench_ring_requests.cpp measures each of these cases.
//
// Thread of a ring
//   The thread that waits for a request collects its end.  No second thread and no futex stand between
//   the kernel and the waiter.  So the ring has the flags SingleIssuer and DeferTaskrun: the kernel does
//   the work of an end only inside of a call of this thread.  The object of the scope belongs to
//   its thread (thread_bound), and so does the ring.
//
// End of the scope
//   A request holds its buffer until its end came, and the kernel uses the buffer in that time.  No
//   buffer ends before, for three reasons:
//     - A RingRequest and its completion are linear, and no result of the body holds one.  So the body
//       waits for each request.  A holder that ends with one does not compile, and the rule
//       must-consume counts a path that drops one.
//     - The destructor of a completion that is lost ends the process before the buffer ends (the lost
//       rights of fixy/concurrent/Completion.h).
//     - A raw thread can still hold a completion when the body returns.  So the scope waits for each
//       open request and fills its cell before the mint returns.
//   The scope cancels no request, because the end would then depend on the time.  Its wait ends,
//   because each request is a transfer of a regular file: the kind File of a handle states that.
//
// Waiter on another thread
//   leave() gives the completion alone, which a thread can wait for.  Only the thread of the ring
//   collects, so it calls wait_for_each while the other thread waits.
//
// File of a request
//   The kernel reads the number of the file when it takes the request, and not when the caller queues
//   it.  A file can close in between, and a later open can get its number.  So the request keeps the
//   stamp of the descriptor, and the call reads the number from it.  A stamp of a closed handle gives
//   ebadf as the end of the request, and the kernel touches no other file.  A handle stays on its
//   thread, so none closes between this read and the call.  After the call, the kernel holds the file.
//
// Refusals
//   The mint of the ring gives the error of a kernel that has no io_uring or forbids it, and the
//   caller then makes the plain calls (mint_io_uring_ring of fixy/os/Io.h).  A request does not start
//   when each entry of the ring has one, when its offset is negative, or in a child after a fork.  read
//   and write then give the source and the buffer back.
//   The kernel can also refuse a call that submits, for example with eagain when it has no memory.  It
//   then took none of the queued requests, and each one ends with this error.  A refusal of a call
//   that only waits ends the process, because the kernel still uses a buffer.
//
// Fork
//   A fork copies the ring and its requests, but the queues of the copy are the memory of the ring of the
//   parent.  An entry that the child writes would replace one of the parent, and an end that the child
//   takes would never reach the parent.  So each start and each wait asks first if the ring is of this
//   process, which is one acquire load and one comparison (is_of_this_process of fixy/os/Io.h).
//     In the parent, nothing changes, and the kernel writes only into the memory of the parent.
//     In the child, a new request does not start.  Each open request ends with ecanceled at the next
//     wait, at start_queued or at the end of the scope, and gives its copy of the buffer.  The child
//     makes no call for it.  The copy holds the bytes that the kernel wrote before the fork.  The end of
//     the ring unmaps and closes the copy of the child alone.
//   A child that needs a ring sets up its own.
//
// Whole end and short end
//   The value of an end states that the kernel moved each byte of the buffer.  Each other end is a
//   ShortTransfer of fixy/os/Io.h: the count of the bytes that moved, and the error if there is one.  A
//   read at the end of a file is short.  So is a write at a limit of the size of a file or on a full
//   device, and the kernel gives no error for it.  The next write from that place gives the error.

#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/SlotScope.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Futex.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Handle.h>
#include <fixy/os/Io.h>

#include <foundation/Brand.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/Graded.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Array.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/Record.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

namespace detail::ring_requests {

// The flags that the requests need, and the flags that change who reads the queues.
inline constexpr std::uint32_t needed_flags =
    ::fixy::io::detail::ring_setup_single_issuer | ::fixy::io::detail::ring_setup_defer_taskrun;
inline constexpr std::uint32_t refused_flags =
    ::fixy::io::detail::ring_setup_io_poll | ::fixy::io::detail::ring_setup_sq_poll;

// True for a HeapArray, of each element, each place and each alignment.  A function of a reflection and
// not a template, because a caller can specialize a template for a class of its own.
[[nodiscard]] consteval bool is_heap_array(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(type);
    return std::meta::has_template_arguments(bare) && std::meta::template_of(bare) == ^^::foundation::core::HeapArray;
}

// The keys of a call that enters a ring and fills the cells of the requests that ended.
using CallKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::io_uring_enter, ::fixy::atom::syscall::SyscallId::futex>;

// The ring of a scope, for the constructor of its requests.
template <::fixy::io::RingShape Shape>
struct RingLoan final {
    ::fixy::io::IoUringRing<Shape>& ring;
};

}  // namespace detail::ring_requests

// A ring whose own thread collects the ends (the thread of a ring), with at most max_slots entries.
template <::fixy::io::RingShape Shape>
concept RequestRing =
    (Shape.flag_bits & detail::ring_requests::needed_flags) == detail::ring_requests::needed_flags
    && (Shape.flag_bits & detail::ring_requests::refused_flags) == 0 && detail::slot_scope::SlotCount<Shape.sq_entries>;

// A context that can wait for the end of a request: it can enter a ring, wake the waiter of a cell on
// another thread, and post the envelopes of the thread before it sleeps.
template <class Ctx>
concept CtxFitsRingWait = ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::io_uring_enter, Ctx>
                       && ::fixy::futex::CtxMayUseFutex<Ctx>
                       && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>;

// The buffer of a request: the owner of a run of bytes behind a pointer.
template <class Held>
concept RequestBuffer = HeldByRequest<Held> && detail::ring_requests::is_heap_array(^^Held)
                     && std::same_as<typename Held::element_type, std::byte>;

// A cell whose value is the end of a transfer.
template <class Cell>
concept TransferCell = CellOfARequest<Cell> && std::same_as<typename Cell::value_type, ::fixy::io::TransferEnd>;

// Why a request did not start (the refusals).
enum class StartRefusal : std::uint8_t {
    each_entry_has_a_request,
    offset_is_negative,
    // The ring is of the process that forked this one (the fork).
    ring_is_of_the_parent,
};

// The reason, the source and the buffer of a request that did not start.
template <class Cell, class Held>
using RefusedRequest = ::foundation::core::Record<StartRefusal, CompletionSource<Cell>, Held>;

// The right to the end of one request of the scope Requests.  It owns the buffer (the end of the
// scope).
template <class Requests, class Cell, class Held>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::thread_bound{}]]
    RingRequest final {
    RequestCompletion<Cell, Held> completion_;

public:
    [[nodiscard]] constexpr RingRequest(RequestCompletion<Cell, Held>&& completion,
                                        ::foundation::algebra::grade_key<Requests> const& /*key*/) noexcept
        : completion_{std::move(completion)} {}
    RingRequest(RingRequest const&) = delete("one right owns the buffer of a request");
    RingRequest& operator=(RingRequest const&) = delete("one right owns the buffer of a request");
    [[nodiscard]] constexpr RingRequest(RingRequest&&) noexcept = default;
    RingRequest& operator=(RingRequest&&) = delete("a request binds one cell for its life");
    ~RingRequest() = default;

    // The completion alone, for a waiter on another thread.  Its wait collects nothing, so the wait of
    // this completion on the thread of the ring can have no end.
    [[nodiscard]] RequestCompletion<Cell, Held> leave() && noexcept { return std::move(completion_); }
};

// The requests of one ring in one scope.  Only its mint builds one.
//
// Its waits sleep, so it states parks_its_caller{} of foundation/Transfer.h.
template <::fixy::io::RingShape Shape, ::foundation::brand::IsBrand Brand>
class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::parks_its_caller{}]] RingRequests final
    : public ::foundation::Pinned<RingRequests<Shape, Brand>> {
    static constexpr std::size_t slots = Shape.sq_entries;
    using Slot = ::foundation::core::Index<slots>;
    using Ring = ::fixy::io::IoUringRing<Shape>;
    using Door = ::fixy::io::RingQueueDoor;
    // The key of the door, which only this class makes.
    using Key = ::foundation::algebra::grade_key<RingRequests>;
    using Count = ::fixy::io::RingEntryCount;
    using Errno = ::foundation::os::Errno;
    using Keys = detail::ring_requests::CallKeys;
    using Transfer = ::fixy::io::detail::RingTransfer;
    using TransferEnd = ::fixy::io::TransferEnd;
    using ShortTransfer = ::fixy::io::ShortTransfer;

    // The filler of the cell of a request, and the count of the bytes of its buffer.
    struct OpenRequest final {
        FillerPlace<TransferEnd> filler{};
        ::foundation::core::ByteCount asked{0};
    };

public:
    using brand_type = Brand;
    // The body gets the object alone (the object of a scope of fixy/concurrent/SlotScope.h).
    using Rights = detail::slot_scope::RightList<>;
    template <class Cell, class Held>
    using Request = RingRequest<RingRequests, Cell, Held>;
    template <class Cell, class Held>
    using Started = ::foundation::core::Result<Request<Cell, Held>, RefusedRequest<Cell, Held>>;

    RingRequests(detail::slot_scope::ScopeKey const& /*key*/,
                 detail::ring_requests::RingLoan<Shape> const& loan) noexcept
        : ring_{loan.ring} {}

    [[nodiscard]] ::foundation::core::Record<>
    rights_of_each_slot(detail::slot_scope::ScopeKey const& /*key*/) noexcept {
        return {};
    }

    // Queues the read of the file from the offset into the buffer.  A read that reaches the end of the
    // file is short (the whole end).  Complexity: O(1) in the bytes, and O(entries / 64).
    template <class Cell, RequestBuffer Held, ::fixy::os::RightSet Rights_>
        requires TransferCell<Cell>
              && ::fixy::os::HoldsRights<Rights_, ::fixy::os::RightSet::read | ::fixy::os::RightSet::seek>
    [[nodiscard]] Started<Cell, Held> read(CompletionSource<Cell> source, ::fixy::fs::FileRef<Rights_> file,
                                           ::fixy::fs::FileOffset offset, Held buffer) & noexcept {
        return start_(Transfer::read_file, std::move(source), ::fixy::os::detail::HandleDoor::stamp_of(file), offset,
                      std::move(buffer));
    }

    // Queues the write of the buffer into the file from the offset.  After a whole end, each byte is in
    // the file, and a sync of the file puts them on the device.
    template <class Cell, RequestBuffer Held, ::fixy::os::RightSet Rights_>
        requires TransferCell<Cell>
              && ::fixy::os::HoldsRights<Rights_, ::fixy::os::RightSet::write | ::fixy::os::RightSet::seek>
    [[nodiscard]] Started<Cell, Held> write(CompletionSource<Cell> source, ::fixy::fs::FileRef<Rights_> file,
                                            ::fixy::fs::FileOffset offset, Held buffer) & noexcept {
        return start_(Transfer::write_file, std::move(source), ::fixy::os::detail::HandleDoor::stamp_of(file), offset,
                      std::move(buffer));
    }

    // Waits until the request ended, and gives its end and its buffer (the calls of the kernel).
    template <class Ctx, class Cell, class Held>
        requires CtxFitsRingWait<Ctx>
    [[nodiscard]] typename RequestCompletion<Cell, Held>::Ended wait(Ctx const& ctx,
                                                                     Request<Cell, Held> request) & noexcept {
        return std::move(request).leave().wait_by([this, &ctx]() noexcept { collect_some_(ctx, Count{1}); });
    }

    // Returns when each request ended.
    template <class Ctx>
        requires CtxFitsRingWait<Ctx>
    void wait_for_each(Ctx const& ctx) & noexcept {
        while (open_ != 0) {
            collect_some_(ctx, Count{open_});
        }
    }

    // Gives the queued requests to the kernel, and waits for none.
    template <class Ctx>
        requires CtxFitsRingWait<Ctx>
    void start_queued(Ctx const& ctx) & noexcept {
        Keys const keys = keys_of_(ctx);
        if (!ring_.is_of_this_process()) [[unlikely]]
            return end_copies_(keys);
        while (queued_ != 0) {
            enter_(keys, Count{0});
        }
    }

private:
    template <class Ctx>
    [[nodiscard]] static Keys keys_of_(Ctx const& ctx) noexcept {
        return Keys{::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::io_uring_enter>(ctx),
                    ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx)};
    }

    template <class Cell, class Held>
    [[nodiscard]] Started<Cell, Held> start_(Transfer transfer, CompletionSource<Cell>&& source,
                                             ::fixy::fs::DescriptorStamp file, ::fixy::fs::FileOffset offset,
                                             Held&& buffer) noexcept {
        using Refused = RefusedRequest<Cell, Held>;
        if (!ring_.is_of_this_process()) [[unlikely]] {
            return ::foundation::core::err(
                Refused{StartRefusal::ring_is_of_the_parent, std::move(source), std::move(buffer)});
        }
        // The kernel reads the offset -1 as the position of the file.
        if (offset.raw() < 0) [[unlikely]] {
            return ::foundation::core::err(
                Refused{StartRefusal::offset_is_negative, std::move(source), std::move(buffer)});
        }
        ::foundation::core::Option<Slot> free = take_slot_();
        if (free.is_none()) [[unlikely]] {
            return ::foundation::core::err(
                Refused{StartRefusal::each_entry_has_a_request, std::move(source), std::move(buffer)});
        }
        Slot const slot = std::move(free).expect("the test for no slot returned");
        // The entry takes the address of the elements, which stay in their place while the owner moves.
        Door::queue(Key{}, ring_, transfer, slot, buffer.view(), offset);
        files_.set(slot, file);
        ++queued_;
        ++open_;
        OpenRequest& request = requests_[slot.raw()];
        request.asked = ::foundation::core::ByteCount{buffer.size()};
        auto [completion, filler] = std::move(source).hold(std::move(buffer));
        request.filler.put(std::move(filler));
        return Request<Cell, Held>{std::move(completion), Key{}};
    }

    // A slot with no request: one that ended first, and then one that had none yet.
    [[nodiscard]] ::foundation::core::Option<Slot> take_slot_() noexcept {
        ::foundation::core::Option<Slot> ended = ended_.take_lowest();
        if (ended.is_some() || used_ == slots) return ended;
        return Slot::check(used_++);
    }

    // Fills the cells of the ends that came.  With none, it gives the queued requests to the kernel,
    // waits until WAITS ends came, and fills their cells.  In a child after a fork, it ends each request.
    template <class Ctx>
    void collect_some_(Ctx const& ctx, Count waits) noexcept {
        Keys const keys = keys_of_(ctx);
        if (!ring_.is_of_this_process()) [[unlikely]]
            return end_copies_(keys);
        if (fill_ended_(keys)) return;
        ::foundation::alloc::OutboxFlushed const flushed = ::foundation::alloc::flush_thread_outbox(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
        static_cast<void>(flushed);
        enter_(keys, waits);
        static_cast<void>(fill_ended_(keys));
    }

    // Gives the queued requests to the kernel, and waits until WAITS ends came, or until a signal
    // interrupts the wait.
    void enter_(Keys keys, Count waits) noexcept {
        Door::enter(Key{}, keys.template key<::fixy::atom::syscall::SyscallId::io_uring_enter>(), ring_, files_.view(),
                    Count{queued_}, waits)
            .match([this](Count taken) noexcept { queued_ -= taken.raw(); },
                   [this, keys](Errno error) noexcept {
                       if (error != Errno::eintr) refuse_queued_(keys, error);
                   });
    }

    // Ends each queued request with the error of the call that the kernel refused (the refusals).
    CRUCIBLE_COLD void refuse_queued_(Keys keys, Errno error) noexcept {
        if (queued_ == 0) {
            ::foundation::core::fatal("the kernel refused the wait for a request of a ring that uses its buffer");
        }
        while (queued_ != 0) {
            std::uint32_t const request = Door::unqueue(Key{}, ring_);
            --queued_;
            end_request_(keys, request, ::foundation::core::err(error));
        }
    }

    // Ends each open request of the copy that a child has, with ecanceled (the fork).  It touches no
    // queue, because the queues are the ones of the parent.
    CRUCIBLE_COLD void end_copies_(Keys keys) noexcept {
        for (std::uint32_t request = 0; request != used_; ++request) {
            if (!requests_[request].filler.is_empty())
                end_request_(keys, request, ::foundation::core::err(Errno::ecanceled));
        }
        queued_ = 0;
    }

    // Fills the cell of each end that the completion queue holds.  True when it held one.
    [[nodiscard]] bool fill_ended_(Keys keys) noexcept {
        bool has_any = false;
        for (;;) {
            ::foundation::core::Option<::fixy::io::detail::RingReport> report = Door::take_end(Key{}, ring_);
            if (report.is_none()) return has_any;
            has_any = true;
            ::fixy::io::detail::RingReport const ended = std::move(report).expect("the test for no report returned");
            end_request_(keys, ended.request, ended.moved);
        }
    }

    // Fills the cell of a request with its end, and frees its slot.  The kernel gives back the number of
    // an entry that this object wrote, and a place that holds no filler ends the process.
    void end_request_(Keys keys, std::uint64_t request,
                      ::foundation::core::Result<::foundation::core::ByteCount, Errno> moved) noexcept {
        Slot const slot =
            Slot::check(request).expect("the kernel gave the end of a request that the ring did not queue");
        OpenRequest& ended = requests_[slot.raw()];
        ended.filler.fill(keys.template key<::fixy::atom::syscall::SyscallId::futex>(), end_of_(ended.asked, moved));
        ended_.set(slot);
        --open_;
    }

    // The end of a transfer that moved this count of the bytes of its buffer (the whole end).
    [[nodiscard]] static TransferEnd
    end_of_(::foundation::core::ByteCount asked,
            ::foundation::core::Result<::foundation::core::ByteCount, Errno> const& moved) noexcept {
        return moved.match(
            [asked](::foundation::core::ByteCount count) noexcept -> TransferEnd {
                if (count == asked) [[likely]]
                    return count;
                return ::foundation::core::err(ShortTransfer{.moved = count});
            },
            [](Errno error) noexcept -> TransferEnd {
                return ::foundation::core::err(ShortTransfer{.error = ::foundation::core::some(error)});
            });
    }

    Ring& ring_;
    // The slots whose request ended, and the count of the slots that had a request at some time.
    ::foundation::core::BitSet<slots> ended_{};
    std::uint32_t used_ = 0;
    // The requests with no end yet, and those of them that the kernel did not take yet.
    std::uint32_t open_ = 0;
    std::uint32_t queued_ = 0;
    ::foundation::core::FixedArray<::fixy::fs::DescriptorStamp, slots> files_{};
    OpenRequest requests_[slots]{};
};

// A ring, a context and a body that fit the scope of the requests.
template <::fixy::io::RingShape Shape, class Ctx, class Body, class Brand>
concept RingRequestBody =
    RequestRing<Shape> && CtxFitsRingWait<Ctx> && detail::slot_scope::BodyLeavesScope<Body, RingRequests<Shape, Brand>>;

// The value of the body and the ring.
template <::fixy::io::RingShape Shape, class Body, class Brand>
using ring_scope_value_t = ::foundation::core::scope_result_t<
    Brand, ::foundation::core::Record<detail::slot_scope::scope_value_t<Body, RingRequests<Shape, Brand>>,
                                      ::fixy::Linear<::fixy::io::IoUringRing<Shape>>>>;

// Calls body(requests) one time with the requests of the ring, waits for each request that is still
// open, and gives the value of the body, or Unit, and the ring (the scope).
template <class... Refused, ::fixy::io::RingShape Shape, class Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && RingRequestBody<Shape, Ctx, Body, Fresh>
[[nodiscard]] CRUCIBLE_INLINE ring_scope_value_t<Shape, Body, Fresh>
mint_ring_requests(Ctx const& ctx, ::fixy::Linear<::fixy::io::IoUringRing<Shape>> ring, Body&& body) noexcept {
    ::fixy::io::IoUringRing<Shape> owned = std::move(ring).consume();
    auto value = detail::slot_scope::ScopeDoor::run<RingRequests<Shape, Fresh>>(
        detail::ring_requests::RingLoan<Shape>{owned}, static_cast<Body&&>(body),
        [&ctx](auto& requests, detail::slot_scope::ScopeKey const& /*key*/) noexcept { requests.wait_for_each(ctx); });
    return {std::move(value), ::fixy::mint_linear<::fixy::io::IoUringRing<Shape>>(std::move(owned))};
}

// The refusals of the mint, one for the ring and one for the body.
template <class... Refused, ::fixy::io::RingShape Shape, class Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && (!RequestRing<Shape>)
void mint_ring_requests(Ctx const& ctx, ::fixy::Linear<::fixy::io::IoUringRing<Shape>> ring, Body&& body) = delete(
    "mint_ring_requests: the thread that waits collects the ends of its ring.  Set the ring up with the ring flags "
    "SingleIssuer and DeferTaskrun, with no SqPoll and no IoPoll, and with at most 1024 submission entries");
template <class... Refused, ::fixy::io::RingShape Shape, class Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && RequestRing<Shape> && CtxFitsRingWait<Ctx>
              && (!detail::slot_scope::BodyLeavesScope<Body, RingRequests<Shape, Fresh>>)
void mint_ring_requests(Ctx const& ctx, ::fixy::Linear<::fixy::io::IoUringRing<Shape>> ring,
                        Body&& body) = delete("mint_ring_requests: " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL);

}  // namespace fixy::concurrent
