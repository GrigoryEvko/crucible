// The page source door of the base (foundation/os/PageSource.h).  It issues
// the raw primitive of foundation/os/Syscall.h, and foundation/os/MapWords.h
// and foundation/os/MemoryPolicyWords.h give the words of its calls, so this
// file includes no system header.

#include <foundation/os/PageSource.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Report.h>
#include <foundation/os/File.h>
#include <foundation/os/FutexWords.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/MemoryPolicyWords.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/ProcessPath.h>
#include <foundation/os/RangeEnd.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Syscall.h>
#include <foundation/os/Vdso.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "PlaceMark.h"

#if !defined(__x86_64__)
#include <foundation/os/Auxiliary.h>
#endif

namespace foundation::os {

namespace detail {

struct PageSourceDoor {
    // The reservation of bytes at first, in a map that still holds the edges.
    [[nodiscard]] static Reservation build(std::uint8_t* first, std::size_t bytes, std::size_t page_bytes,
                                           MapEdges edges, ReserveAlignment alignment, ReserveAccess access) noexcept {
        Reservation reservation{first, bytes, page_bytes, alignment, access};
        reservation.edges_ = edges;
        return reservation;
    }

    [[nodiscard]] static CommittedRange committed(ReservedRange const& range) noexcept { return CommittedRange{range}; }

    [[nodiscard]] static SpanCensus census(CommittedRange const& range, SpanUnits units, SpanUnitSet huge) noexcept {
        return SpanCensus{range.reserved_.owner_, range.start(), units, huge};
    }

    [[nodiscard]] static BookedSpan booked(Reservation&& reservation, CommittedRange const& range, Placement placement,
                                           core::Result<SpanCensus, Errno>&& census) noexcept {
        return BookedSpan{std::move(reservation), range, placement, std::move(census)};
    }

    [[nodiscard]] static WipeOnForkRegion wiped_on_fork(Reservation&& reservation,
                                                        CommittedRange const& range) noexcept {
        return WipeOnForkRegion{std::move(reservation), range};
    }

    [[nodiscard]] static bool is_census_of(SpanCensus const& census, CommittedRange const& range) noexcept {
        RangeStart const start = range.start();
        bool const is_same_start = census.start_.value().raw() == start.value().raw();
        bool const is_same_size = census.units_.raw() * core::kHugePageBytes.raw() == range.size().raw();
        return census.owner_ == range.reserved_.owner_ && is_same_start && is_same_size;
    }

    // The first byte of a range of the reservation (first_of_ of Reservation).
    [[nodiscard]] static std::uint8_t* first_of(Reservation const& owner, CommittedRange const& range) noexcept {
        return owner.first_of_(range);
    }

    // The lock of a fresh reservation at the first touch of each page (lock_at_touch_ of Reservation).
    [[nodiscard]] static core::Result<core::Unit, Errno> lock_at_touch(Reservation& fresh) noexcept {
        return fresh.lock_at_touch_();
    }

    // False while a test refuses the decommits of the reservation.
    [[nodiscard]] static bool admits_decommits(Reservation const& owner) noexcept {
        return owner.decommit_admission_ == DecommitAdmission::admitted;
    }
};

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h).  The page source runs below each context, under
// the allocator, so no mint takes its keys from one.  The class is defined
// only in this file, so only this file makes its keys.  No object of the
// class exists.
class PageSourceKey final : ::foundation::NoObject<PageSourceKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }
};

// The bytes of the spans that the process reserved, with a span larger than a
// period as one period (the places of spans of foundation/os/PageSource.h).
// The libraries of a process share the one count (CRUCIBLE_PROCESS_WIDE of
// foundation/Platform.h), so the spans of two libraries take their places in
// one row.  The count passes 64 bits after 2^39 spans of a period, and a wrap
// would move one place.
CRUCIBLE_PROCESS_WIDE inline constinit core::Atomic<std::uint64_t> span_place_bytes_{0U};

// Whether process_madvise can work in the process (the fallbacks of
// foundation/os/PageSource.h).
enum class RangesCall : std::uint8_t {
    possible,
    refused,
    // Refused before, and the next list of ranges asks again.
    asked_again,
};

// The one fact of the process, which its libraries share.  A refusal makes it refused,
// ask_again_for_ranges makes it asked_again, and a list that the kernel then takes makes it
// possible.  A thread that reads an old value makes one more call that the kernel refuses.
CRUCIBLE_PROCESS_WIDE inline constinit core::Atomic<RangesCall> ranges_call_{RangesCall::possible};

}  // namespace detail

namespace {

// The key of the call Call of this file.
template <Syscall Call>
[[nodiscard]] constexpr SyscallKey<Call> key_of() noexcept {
    return detail::PageSourceKey::make_<Call>();
}

}  // namespace

namespace {

// The file descriptor of a map with no file.
constexpr int kNoFile = -1;

[[nodiscard]] std::uintptr_t word_of(void const* address) noexcept {
    return __builtin_bit_cast(std::uintptr_t, address);
}

[[nodiscard]] std::uint8_t* bytes_at(std::uint64_t word) noexcept { return __builtin_bit_cast(std::uint8_t*, word); }

// The unit of the pages of the door.  x86_64 has pages of 4 KiB only, so the
// door reads no file there.  An aarch64 kernel can use pages of 4 KiB,
// 16 KiB or 64 KiB, and the auxiliary vector gives the size.  A process that
// cannot read the vector (foundation/os/Auxiliary.h), such as a process that is
// not dumpable on a kernel before 6.4.7, takes 64 KiB: a whole count of each of
// the three, so each range of the door is still a whole count of pages.
#if defined(__x86_64__)
[[nodiscard]] std::size_t read_page_bytes() noexcept { return std::size_t{4} << 10; }
#else
constexpr std::uint64_t kLargestPageBytes = std::uint64_t{64} << 10;

[[nodiscard]] std::size_t read_page_bytes() noexcept {
    return read_auxiliary(AuxiliaryEntry::page_size).value_or(kLargestPageBytes);
}
#endif

// The first byte of a map: offset bytes after a multiple of period, a power of
// two that is a whole count of pages.  The offset is a whole count of pages
// below the period.
struct StartRule final {
    std::size_t period = 0;
    std::size_t offset = 0;
};

// The offset of the next span in its period (the places of spans of
// foundation/os/PageSource.h).  The spans stand from the top down, so the depth
// of a span is the bytes of the spans before it, its own bytes, and the gaps.
// The count moves by whole units of 2 MiB, so each place is a unit after a
// reservation of any bytes.  The step takes no order from another thread: each
// caller gets its own part of the count.
[[nodiscard]] std::size_t next_span_offset(std::size_t bytes) noexcept {
    constexpr std::uint64_t kPeriod = kSpanPlacePeriod.raw();
    constexpr std::uint64_t kUnit = core::kHugePageBytes.raw();
    // A period is a whole count of units, so the bytes round up to at most one period.
    std::uint64_t const units = (core::min(std::uint64_t{bytes}, kPeriod) + (kUnit - 1)) / kUnit;
    std::uint64_t const counted = units * kUnit;
    std::uint64_t const filled = detail::span_place_bytes_.fetch_add_acq_rel(counted) + counted;
    std::uint64_t const depth = filled + filled / kPeriod * core::kHugePageBytes.raw();
    return (kPeriod - depth % kPeriod) % kPeriod;
}

// The start of a reservation of bytes at the alignment.  A huge page of 2 MiB
// is a whole count of pages of each size that the two architectures use.
[[nodiscard]] StartRule start_rule_of(ReserveAlignment alignment, std::size_t bytes, std::size_t page_bytes) noexcept {
    switch (alignment) {
        case ReserveAlignment::page:
            return StartRule{.period = page_bytes};
        case ReserveAlignment::huge_page:
            return StartRule{.period = core::kHugePageBytes.raw()};
        case ReserveAlignment::span_place:
            return StartRule{.period = kSpanPlacePeriod.raw(), .offset = next_span_offset(bytes)};
        default:
            break;
    }
    core::unreachable();
}

// A count of bytes rounded up to a whole count of pages, or none when the
// rounding does not fit in a std::size_t.
[[nodiscard]] core::Option<std::size_t> whole_pages(std::size_t bytes, std::size_t page_bytes) noexcept {
    return core::align_up(bytes, page_bytes);
}

// Whether the kernel counts the bytes of a map when they become writable.
enum class CommitCount : std::uint8_t {
    // MAP_NORESERVE: the kernel counts no byte.
    none,
    // The kernel counts them against the memory and the swap of the host.
    by_kernel,
};

// Maps bytes of address space with the protection and the count.  It stays in place in its two callers, so a take of a whole
// map runs no call for it.
[[nodiscard]] CRUCIBLE_INLINE core::Result<std::uint8_t*, Errno> map_with(std::size_t bytes, int protection,
                                                                          CommitCount count) noexcept {
    int const flags = count == CommitCount::none ? kMapPrivateAnonymous | kMapNoReserve : kMapPrivateAnonymous;
    CRUCIBLE_TRY(address,
                 result_of(raw_syscall(key_of<Syscall::mmap>(), Word{}, bytes, protection, flags, kNoFile, 0)));
    return bytes_at(address);
}

[[noreturn]] CRUCIBLE_COLD void die_refused_edge(std::size_t bytes, Errno error) noexcept {
    core::fatal("PageSource: the kernel refused the unmap of an edge of {} bytes that the door mapped, with the error "
                "{}.  The error names an address or a count that no map of the door has",
                bytes, static_cast<std::uint16_t>(error));
}

// The pages of an edge that stay after a refused unmap, which is each page of it while the
// process has its most mappings.  Each other refusal ends the process.
[[nodiscard]] CRUCIBLE_COLD std::uint16_t keep_edge(std::size_t bytes, std::size_t page_bytes, Errno refused) noexcept {
    if (refused != Errno::enomem) die_refused_edge(bytes, refused);
    return core::saturating_narrow<std::uint16_t>(bytes / page_bytes);
}

// Unmaps an edge of a map, and gives the pages of it that stay mapped.
[[nodiscard]] std::uint16_t unmap_edge(std::uint8_t* first, std::size_t bytes, std::size_t page_bytes) noexcept {
    if (bytes == 0) return 0;
    core::Result<core::Unit, Errno> const unmapped = unmap_range(key_of<Syscall::munmap>(), first, ByteCount{bytes});
    if (unmapped.is_ok()) [[likely]] {
        return 0;
    }
    return keep_edge(bytes, page_bytes, unmapped.err().value_or(Errno::einval));
}

}  // namespace

core::Result<core::Unit, Errno> Reservation::give_edges_back_() noexcept {
    std::size_t const head = edges_.head_pages * page_bytes_;
    edges_.head_pages = unmap_edge(first_ - head, head, page_bytes_);
    edges_.tail_pages = unmap_edge(first_ + bytes_, edges_.tail_pages * page_bytes_, page_bytes_);
    if (edges_.is_empty()) return core::Unit{};
    return core::err(Errno::enomem);
}

detail::MappedBytes Reservation::mapped_() const noexcept {
    if (edges_.is_empty()) [[likely]] {
        return detail::MappedBytes{.first = first_, .bytes = ByteCount{bytes_}};
    }
    std::size_t const head = edges_.head_pages * page_bytes_;
    return detail::MappedBytes{.first = first_ - head,
                               .bytes = ByteCount{head + bytes_ + edges_.tail_pages * page_bytes_}};
}

namespace {

// A reservation of bytes at the alignment, mapped with the access and the
// count: one map of the bytes and the period of the rule less one page, whose edges
// then go back.  A map of the kernel starts at a page, so the map holds exactly one
// start of the rule, and a period of one page takes no more bytes.  An edge whose unmap
// the kernel refuses stays with the reservation (the refused unmaps).
[[nodiscard]] core::Result<Reservation, Errno> reserve_with(ByteCount bytes, ReserveAlignment alignment,
                                                            ReserveAccess access, int protection,
                                                            CommitCount count) noexcept {
    if (bytes.raw() == 0) return core::err(Errno::einval);
    std::size_t const page_bytes = read_page_bytes();
    CRUCIBLE_TRY(size, whole_pages(bytes.raw(), page_bytes).ok_or(Errno::enomem));
    StartRule const start = start_rule_of(alignment, size, page_bytes);
    std::size_t const slack = start.period - page_bytes;
    CRUCIBLE_TRY(total, core::checked_add(size, slack).ok_or(Errno::enomem));
    CRUCIBLE_TRY(mapped, map_with(total, protection, count));
    std::size_t const head = (start.offset - word_of(mapped)) & (start.period - 1);
    detail::MapEdges const edges{.head_pages = unmap_edge(mapped, head, page_bytes),
                                 .tail_pages = unmap_edge(mapped + head + size, slack - head, page_bytes)};
    return detail::PageSourceDoor::build(mapped + head, size, page_bytes, edges, alignment, access);
}

}  // namespace

core::Result<Reservation, Errno> reserve(ByteCount bytes, ReserveAlignment alignment) noexcept {
    return reserve_with(bytes, alignment, ReserveAccess::none, kProtectNone, CommitCount::none);
}

core::Result<Reservation, Errno> reserve_counted(ByteCount bytes, ReserveAlignment alignment) noexcept {
    return reserve_with(bytes, alignment, ReserveAccess::none, kProtectNone, CommitCount::by_kernel);
}

core::Result<Reservation, Errno> reserve_read_write(ByteCount bytes, ReserveAlignment alignment) noexcept {
    return reserve_with(bytes, alignment, ReserveAccess::read_write, kProtectReadWrite, CommitCount::none);
}

namespace {

// A closed map of the bytes.  A kernel of version 6.7 or a subsequent version starts a map of whole huge pages at a huge
// page by itself.  So the first map of such a count has no slack, and there is no edge to give back.  With another start,
// that map goes back, and the map with the slack comes.
[[nodiscard]] core::Result<Reservation, Errno> map_closed(ByteCount bytes, ReserveAlignment alignment) noexcept {
    std::size_t const huge_bytes = core::kHugePageBytes.raw();
    if (alignment == ReserveAlignment::huge_page && bytes.raw() % huge_bytes == 0) {
        CRUCIBLE_TRY(mapped, map_with(bytes.raw(), kProtectNone, CommitCount::none));
        std::size_t const page_bytes = read_page_bytes();
        if (word_of(mapped) % huge_bytes == 0) {
            return detail::PageSourceDoor::build(mapped, bytes.raw(), page_bytes, detail::MapEdges{}, alignment,
                                                 ReserveAccess::read_write);
        }
        // A map that the kernel does not end stays closed, so it costs only addresses.
        static_cast<void>(unmap_edge(mapped, bytes.raw(), page_bytes));
    }
    return reserve_with(bytes, alignment, ReserveAccess::read_write, kProtectNone, CommitCount::none);
}

}  // namespace

// A refusal of the lock ends the reservation, which unmaps its range.
core::Result<Reservation, Errno> reserve_closed(ByteCount bytes, ReserveAlignment alignment) noexcept {
    CRUCIBLE_TRY(reserved, map_closed(bytes, alignment));
    CRUCIBLE_TRY(locked, detail::PageSourceDoor::lock_at_touch(reserved));
    static_cast<void>(locked);
    return reserved;
}

core::Result<Reservation, Errno> reserve(ByteCount bytes, ReserveAlignment alignment, ReserveCap cap) noexcept {
    if (bytes.raw() > cap.raw()) return core::err(Errno::enomem);
    return reserve(bytes, alignment);
}

core::Option<ByteCount> read_host_memory() noexcept {
    KernelMemoryRecord record{};
    if (unit_of(raw_syscall(key_of<Syscall::sysinfo>(), static_cast<void const*>(&record))).is_err()) return core::none;
    return core::checked_add(record.memory, record.swap)
        .and_then([unit = std::uint64_t{record.unit}](std::uint64_t units) noexcept {
            return core::checked_mul(units, unit);
        })
        .map([](std::uint64_t bytes) noexcept { return ByteCount{bytes}; });
}

ByteCount host_page_bytes() noexcept { return ByteCount{read_page_bytes()}; }

bool admits_commit(ByteCount bytes) noexcept {
    // A page with no access at each end keeps the committed part apart from each
    // neighbor map, so the end of the trial unmaps no range inside one mapping.
    std::size_t const page_bytes = read_page_bytes();
    CRUCIBLE_LET_ELSE(asked, whole_pages(bytes.raw(), page_bytes), false);
    std::size_t const size = core::max(asked, 3 * page_bytes);
    CRUCIBLE_LET_ELSE(trial, reserve_counted(ByteCount{size}, ReserveAlignment::span_place), false);
    CRUCIBLE_LET_ELSE(
        inner, trial.range(core::side_as<side::RangeStart>(ByteCount{page_bytes}), ByteCount{size - 2 * page_bytes}),
        false);
    return trial.commit(inner).is_ok();
}

core::Result<NumaNodeId, Errno> current_node() noexcept {
    CRUCIBLE_TRY(place, read_current_cpu_place());
    CRUCIBLE_LET_ELSE(found, NumaNodeId::check(place.node), core::err(Errno::eoverflow));
    return found;
}

// move_pages of the calling process with no target nodes writes the node of
// each page, or the negative error of a page with no frame, into its status.
core::Result<NumaNodeId, Errno> node_of_first_page(core::View<std::uint8_t const> run) noexcept {
    if (run.is_empty()) return core::err(Errno::einval);
    constexpr int kCallingProcess = 0;
    constexpr unsigned kNoFlags = 0;
    void const* const page = first_of_(core::detail::BaseLayerRead{}, run);
    int status = 0;
    CRUCIBLE_TRY(queried, result_of(raw_syscall(key_of<Syscall::move_pages>(), kCallingProcess, 1,
                                                static_cast<void const*>(&page), Word{},
                                                static_cast<void const*>(&status), kNoFlags)));
    static_cast<void>(queried);
    CRUCIBLE_TRY(node, result_of(static_cast<long>(status)));
    CRUCIBLE_LET_ELSE(found, NumaNodeId::check(node), core::err(Errno::eoverflow));
    return found;
}

MonotonicStamp monotonic_nanoseconds() noexcept {
    return read_kernel_clock(core::bit_cast<std::int32_t>(kClockMonotonic))
        .match(
            [](KernelTimespec now) noexcept {
                // The monotonic clock counts from the boot, so the sum fits and
                // is not negative.  The clamp keeps a zero for a value that
                // breaks that rule.
                return MonotonicStamp{
                    core::saturating_narrow<std::uint64_t>(now.seconds * 1000000000LL + now.nanoseconds)};
            },
            [](Errno) noexcept { return MonotonicStamp{}; });
}

core::Result<core::Unit, Errno> sleep_for(RefusalSleepKey /*key*/, Nanoseconds duration) noexcept {
    constexpr std::uint64_t kSecond = 1000000000;
    KernelTimespec const request{.seconds = core::saturating_narrow<std::int64_t>(duration.raw() / kSecond),
                                 .nanoseconds = core::saturating_narrow<std::int64_t>(duration.raw() % kSecond)};
    return unit_of(raw_syscall(key_of<Syscall::clock_nanosleep>(), core::bit_cast<std::int32_t>(kClockMonotonic), 0,
                               Word{static_cast<void const*>(&request)}, Word{}));
}

void Reservation::end_() noexcept {
    detail::MappedBytes const mapped = mapped_();
    end_range(key_of<Syscall::munmap>(), mapped.first, mapped.bytes, RangeBacking::memory, "PageSource");
}

core::Result<core::Unit, Errno> Reservation::try_unmap() noexcept {
    if (first_ == nullptr) return core::Unit{};
    detail::MappedBytes const mapped = mapped_();
    CRUCIBLE_TRY(unmapped, unmap_range(key_of<Syscall::munmap>(), mapped.first, mapped.bytes));
    static_cast<void>(unmapped);
    first_ = nullptr;
    bytes_ = 0;
    return core::Unit{};
}

ReservedRange Reservation::range_at_(std::size_t offset, std::size_t bytes) const noexcept {
    return ReservedRange{identity_, word_of(first_), offset, bytes};
}

// A range holds the Identity of the reservation that made it, and no two
// reservations of the process have one Identity.  So a range of an ended
// reservation does not reach a new reservation at the same address.  The
// size of a reservation only grows, so a range of this reservation lies
// inside it.  A grow that moved the first byte, and a move of the
// reservation, which leaves the source with no first byte, change the
// origin.  Each compare is its own test, one for each branch.
std::uint8_t* Reservation::first_of_(ReservedRange const& range) const noexcept {
    if (!(range.owner_ == identity_)) [[unlikely]] {
        core::fatal("PageSource: a range of a different reservation reached the reservation at {}.  A range applies "
                    "only to the reservation that made it, also when an ended reservation had the same address",
                    word_of(first_));
    }
    if (range.origin_ != word_of(first_)) [[unlikely]] {
        core::fatal("PageSource: a range of the reservation at {} reached the reservation at {}.  A grow that moved "
                    "the reservation ends each range of the old place, and a move ends each range of the source",
                    range.origin_, word_of(first_));
    }
    return first_ + range.offset_;
}

std::uint8_t* Reservation::first_of_(CommittedRange const& range) const noexcept { return first_of_(range.reserved_); }

core::Option<ReservedRange> Reservation::range(RangeStart start, ByteCount bytes) const noexcept {
    std::size_t const offset = start.value().raw();
    std::size_t const count = bytes.raw();
    bool const is_whole_pages = offset % page_bytes_ == 0 && count % page_bytes_ == 0;
    bool const is_inside = count != 0 && offset <= bytes_ && count <= bytes_ - offset;
    if (!is_whole_pages || !is_inside) return core::none;
    return core::Option<ReservedRange>::some(range_at_(offset, count));
}

ReservedRange Reservation::whole() const noexcept { return range_at_(0, bytes_); }

std::uintptr_t Reservation::address_of(ReservedRange const& range) const noexcept { return word_of(first_of_(range)); }

core::View<std::uint8_t> Reservation::bytes_of(CommittedRange const& range) & noexcept {
    std::uint8_t* const first = first_of_(range);
    return core::CommittedRangeDoor::committed_bytes_(first, range.size().raw());
}

// A reservation with read and write access checks the range and issues no call.
core::Result<CommittedRange, Errno> Reservation::commit(ReservedRange const& range) noexcept {
    std::uint8_t* const first = first_of_(range);
    if (access_ == ReserveAccess::read_write) return detail::PageSourceDoor::committed(range);
    CRUCIBLE_TRY(opened, result_of(raw_syscall(key_of<Syscall::mprotect>(), first, range.bytes_, kProtectReadWrite)));
    static_cast<void>(opened);
    return detail::PageSourceDoor::committed(range);
}

bool Reservation::holds_frame(CommittedRange const& range) const noexcept {
    std::uint8_t state = 0;
    bool const is_told =
        unit_of(raw_syscall(key_of<Syscall::mincore>(), first_of_(range), page_bytes_, static_cast<void*>(&state)))
            .is_ok();
    return !is_told || (state & 1U) != 0;
}

// The kernel gives efault for a growth of a range in more than one mapping, and it looks for that first.  The page behind a
// range inside of the reservation has a map, so no growth of it comes true.  Behind the last page, the kernel can have room,
// and then the page that came goes back.
bool Reservation::lies_in_one_mapping(CommittedRange const& range) const noexcept {
    std::uint8_t* const first = first_of_(range);
    std::size_t const bytes = range.size().raw();
    return result_of(raw_syscall(key_of<Syscall::mremap>(), first, bytes, bytes + page_bytes_, 0))
        .match(
            [this, first, bytes](std::uint64_t) noexcept {
                static_cast<void>(unmap_edge(first + bytes, page_bytes_, page_bytes_));
                return true;
            },
            [](Errno refused) noexcept { return refused != Errno::efault; });
}

core::Result<core::Unit, Errno> Reservation::open_part(ReservedRange const& range) noexcept {
    std::uint8_t* const first = first_of_(range);
    CRUCIBLE_FATAL_INVARIANT(access_ == ReserveAccess::read_write);
    return unit_of(raw_syscall(key_of<Syscall::mprotect>(), first, range.bytes_, kProtectReadWrite));
}

// The kernel drops the pages of a locked range only with the second advice of a decommit, and each kernel refuses the
// first one with einval.  The reservation has no page yet, so the decommit is only this question.
core::Result<core::Unit, Errno> Reservation::lock_at_touch_() noexcept {
    CommittedRange const first_page = detail::PageSourceDoor::committed(range_at_(0, page_bytes_));
    bool const is_locked = decommit(first_page, PurgeKind::dont_need)
                               .match([](PurgeKind ran) noexcept { return ran == PurgeKind::dont_need_locked; },
                                      [](DecommitRefusal refusal) noexcept { return refusal.error == Errno::einval; });
    if (!is_locked) return core::Unit{};
    return unit_of(raw_syscall(key_of<Syscall::mlock2>(), first_, bytes_, kLockOnFault));
}

core::Result<CommittedRange, Errno> Reservation::commit_whole_() noexcept {
    core::Result<CommittedRange, Errno> committed = commit(whole());
    if (committed.is_ok()) access_ = ReserveAccess::read_write;
    return committed;
}

// The kernel refuses MADV_DONTNEED with einval for a range that a lock holds
// (VM_LOCKED, mm/madvise.c), and each map is locked after a call of
// mlockall(MCL_FUTURE).  MADV_DONTNEED_LOCKED drops the frames of such a
// range too.  A range of this door is mapped, so each other refusal comes
// from outside the door, and the refusal gives it to the caller.
core::Result<PurgeKind, DecommitRefusal> Reservation::decommit(CommittedRange const& range, PurgeKind kind) noexcept {
    using Decommitted = core::Result<PurgeKind, DecommitRefusal>;
    std::uint8_t* const first = first_of_(range);
    std::size_t const bytes = range.size().raw();
    // A test refuses each decommit of this reservation, with no call.
    if (decommit_admission_ == DecommitAdmission::refused_by_test) [[unlikely]] {
        return Decommitted{core::err(DecommitRefusal{Errno::einval})};
    }
    if (kind == PurgeKind::lazy_free) {
        if (unit_of(raw_syscall(key_of<Syscall::madvise>(), first, bytes, kAdviseFree)).is_ok()) {
            return PurgeKind::lazy_free;
        }
    }
    core::Result<core::Unit, Errno> const released =
        unit_of(raw_syscall(key_of<Syscall::madvise>(), first, bytes, kAdviseDontNeed));
    if (released.is_ok()) return PurgeKind::dont_need;
    Errno const refused = released.err().value_or(Errno::einval);
    DecommitStep const next = mint_flag_admitted<KernelFlag::advise_dont_need_locked>(running_kernel())
                                  .match(
                                      [refused](FlagAdmitted<KernelFlag::advise_dont_need_locked> locked) noexcept {
                                          return step_with_locked_advice(refused, locked);
                                      },
                                      []() noexcept { return DecommitStep::give_refusal; });
    if (next == DecommitStep::give_refusal) {
        return Decommitted{core::err(DecommitRefusal{refused})};
    }
    core::Result<core::Unit, Errno> const released_locked =
        unit_of(raw_syscall(key_of<Syscall::madvise>(), first, bytes, kAdviseDontNeedLocked));
    if (released_locked.is_ok()) return PurgeKind::dont_need_locked;
    return Decommitted{core::err(DecommitRefusal{released_locked.err().value_or(Errno::einval)})};
}

bool has_call_for_ranges() noexcept {
    return mint_flag_admitted<KernelFlag::advise_ranges>(running_kernel()).is_some()
        && detail::ranges_call_.load_acquire() == detail::RangesCall::possible;
}

void ask_again_for_ranges() noexcept {
    if (detail::ranges_call_.load_acquire() == detail::RangesCall::refused)
        detail::ranges_call_.store_release(detail::RangesCall::asked_again);
}

namespace {

// The answer of one process_madvise: the bytes that it went through from the first byte
// of the first range, and the reach of its refusal when it went through none.
struct RangesAnswer final {
    std::uint64_t bytes = 0;
    RefusalReach reach = RefusalReach::one_call;
};

// What the kernel does with the frames of the ranges of a list: it takes them now, or when it needs memory.
enum class RangesUse : std::uint8_t {
    decommit,
    offer
};

// The answer for the ranges.  A process that has no such call gets the answer of zero
// bytes, with no call.
[[nodiscard]] RangesAnswer release_in_one_call(KernelRange const* ranges, std::size_t count, RangesUse use) noexcept {
    detail::RangesCall const state = detail::ranges_call_.load_acquire();
    bool const can_ask = mint_flag_admitted<KernelFlag::advise_ranges>(running_kernel()).is_some()
                      && state != detail::RangesCall::refused;
    if (!can_ask) return RangesAnswer{};
    RangesAnswer const answer =
        result_of(raw_syscall(key_of<Syscall::process_madvise>(), kCallingThread, static_cast<void const*>(ranges),
                              count, use == RangesUse::offer ? kAdviseFree : kAdviseDontNeedLocked, 0))
            .match([](std::uint64_t bytes) noexcept { return RangesAnswer{.bytes = bytes}; },
                   [](Errno refused) noexcept { return RangesAnswer{.reach = reach_of_ranges_refusal(refused)}; });
    if (answer.bytes != 0 && state == detail::RangesCall::asked_again)
        detail::ranges_call_.store_release(detail::RangesCall::possible);
    return answer;
}

// The one body of decommit_each and of offer_all.  One range takes a call of its own, which costs less than a
// call with a list.
[[nodiscard]] DecommitRangeSet release_each(DecommitRanges const& ranges, DecommitOwners const& owners,
                                            RangesUse use) noexcept {
    using detail::PageSourceDoor;
    KernelRange words[kMaxDecommitRanges]{};
    std::size_t count = 0;
    bool is_admitted = true;
    for (CommittedRange const& range : ranges) {
        KernelRange& word = words[count];
        auto note = [&range, &word, &is_admitted](Reservation& owner) noexcept {
            word = KernelRange{.first = word_of(PageSourceDoor::first_of(owner, range)), .bytes = range.size().raw()};
            is_admitted = is_admitted && PageSourceDoor::admits_decommits(owner);
        };
        owners(count, DecommitUse{note});
        // No range is empty, so a word with no byte tells that owners gave no reservation.
        CRUCIBLE_FATAL_INVARIANT(word.bytes != 0);
        ++count;
    }
    bool const is_one_call = count > 1 && is_admitted;
    RangesAnswer const answer = is_one_call ? release_in_one_call(words, count, use) : RangesAnswer{};
    std::uint64_t bytes_left = answer.bytes;
    DecommitRangeSet refused{};
    std::size_t position = 0;
    for (CommittedRange const& range : ranges) {
        core::Index<kMaxDecommitRanges> const place = core::Index<kMaxDecommitRanges>::mask(position);
        ++position;
        if (range.size().raw() <= bytes_left) {
            bytes_left -= range.size().raw();
            continue;
        }
        // The call stopped in this range or before it.
        bytes_left = 0;
        bool is_returned = false;
        auto give_back = [&range, &is_returned, use](Reservation& owner) noexcept {
            is_returned = use == RangesUse::offer ? owner.offer(range).is_ok()
                                                  : owner.decommit(range, PurgeKind::dont_need).is_ok();
        };
        owners(place.raw(), DecommitUse{give_back});
        if (!is_returned) {
            refused.set(place);
        } else if (place.raw() == 0 && answer.reach == RefusalReach::each_call) {
            // The first range goes back alone, so the call for all of them was the cause.
            detail::ranges_call_.store_release(detail::RangesCall::refused);
        }
    }
    return refused;
}

}  // namespace

DecommitRangeSet decommit_each(DecommitRanges const& ranges, DecommitOwners const& owners) noexcept {
    return release_each(ranges, owners, RangesUse::decommit);
}

core::Result<core::Unit, DecommitRefusal> Reservation::offer(CommittedRange const& range) noexcept {
    std::uint8_t* const first = first_of_(range);
    if (decommit_admission_ == DecommitAdmission::refused_by_test) [[unlikely]]
        return core::err(DecommitRefusal{Errno::einval});
    return unit_of(raw_syscall(key_of<Syscall::madvise>(), first, range.size().raw(), kAdviseFree))
        .map_err([](Errno refused) noexcept { return DecommitRefusal{refused}; });
}

DecommitRangeSet Reservation::offer_all(DecommitRanges const& ranges) noexcept {
    auto owner = [this](std::size_t /*place*/, DecommitUse const& use) noexcept { use(*this); };
    return release_each(ranges, DecommitOwners{owner}, RangesUse::offer);
}

namespace {

// The nodes of a policy, as mbind reads them.
struct PolicyNodes final {
    static constexpr std::size_t kWords = (kMaxNumaNodes + 63) / 64;
    std::uint64_t words[kWords]{};

    void add(NumaNodeId node) noexcept { words[node.raw() / 64] |= std::uint64_t{1} << (node.raw() % 64); }
};

// mbind reads maxnode - 1 bits of the mask, so a mask of kWords words takes their bits + 1.  No flag of the call: the
// policy applies to each page at its first touch, and no page of a new range has a frame to move.
[[nodiscard]] core::Result<core::Unit, Errno> ask_for_policy(std::uint8_t* first, ByteCount bytes, int word,
                                                             PolicyNodes const& nodes) noexcept {
    return unit_of(raw_syscall(key_of<Syscall::mbind>(), first, bytes.raw(), word,
                               static_cast<void const*>(nodes.words), std::uint64_t{PolicyNodes::kWords * 64} + 1, 0));
}

}  // namespace

bool Reservation::bind_to_node(ReservedRange const& range, NumaNodeId node, NodePolicyForm form) noexcept {
    std::uint8_t* const first = first_of_(range);
    int const flag = form == NodePolicyForm::static_nodes ? kMemoryPolicyStaticNodes : 0;
    PolicyNodes nodes{};
    nodes.add(node);
    core::Result<core::Unit, Errno> bound =
        ask_for_policy(first, range.size(), kMemoryPolicyPreferredMany | flag, nodes);
    if (bound.is_ok()) return true;
    // A kernel before 5.15 does not know the word MPOL_PREFERRED_MANY.
    return std::move(bound).err().value_or(Errno::eio) == Errno::einval
        && ask_for_policy(first, range.size(), kMemoryPolicyPreferred | flag, nodes).is_ok();
}

Placement Reservation::bind(ReservedRange const& range, Placement placement) noexcept {
    std::uint8_t* const first = first_of_(range);
    if (placement.kind() == PlacementKind::unknown) return Placement::unknown();
    if (placement.kind() == PlacementKind::node)
        return bind_to_node(range, placement.node(), NodePolicyForm::plain) ? placement : Placement::unknown();
    // MPOL_LOCAL asks for the empty set, and the placement of each first touch has no nodes.
    PolicyNodes nodes{};
    NumaNodeSet const wanted = placement.nodes();
    wanted.with_keys([&nodes](auto const& keys) noexcept {
        for (NumaNodeId const node : keys)
            nodes.add(node);
    });
    int const word = placement.kind() == PlacementKind::first_touch ? kMemoryPolicyLocal : kMemoryPolicyInterleave;
    return ask_for_policy(first, range.size(), word, nodes).is_ok() ? placement : Placement::unknown();
}

HugePageAdvice Reservation::advise_no_huge(ReservedRange const& range) noexcept {
    std::uint8_t* const first = first_of_(range);
    return unit_of(raw_syscall(key_of<Syscall::madvise>(), first, range.bytes_, kAdviseNoHugePage)).is_ok()
             ? HugePageAdvice::advised
             : HugePageAdvice::refused;
}

core::Result<core::Unit, Errno> Reservation::advise_wipe_on_fork(ReservedRange const& range) noexcept {
    std::uint8_t* const first = first_of_(range);
    return unit_of(raw_syscall(key_of<Syscall::madvise>(), first, range.bytes_, kAdviseWipeOnFork));
}

// The scan gives at most one run for each unit, because a run is a stretch of
// units of one category.  The runs of huge pages start and end at a unit,
// because a huge page maps one whole unit.
core::Result<SpanCensus, Errno> Reservation::census(core::IO io, core::Block block, RootSetRef const& roots,
                                                    CommittedRange const& range,
                                                    FlagAdmitted<KernelFlag::pagemap_scan> const& /*scan*/) noexcept {
    std::uint8_t* const first = first_of_(range);
    std::uintptr_t const start = word_of(first);
    std::size_t const bytes = range.size().raw();
    bool const is_whole_units = start % core::kHugePageBytes.raw() == 0 && bytes % core::kHugePageBytes.raw() == 0;
    if (!is_whole_units) return core::err(Errno::einval);
    CRUCIBLE_LET_ELSE(units, SpanUnits::check(bytes / core::kHugePageBytes.raw()), core::err(Errno::einval));
    CRUCIBLE_TRY(pagemap, open_named(io, block, roots, NamedFile::own_pagemap));
    int const descriptor = pagemap.raw();
    KernelPageRegion runs[kMaxSpanUnits]{};
    KernelPagemapScan scan{
        .size = sizeof(KernelPagemapScan),
        .start = start,
        .end = start + bytes,
        .vec = word_of(static_cast<void const*>(runs)),
        .vec_len = kMaxSpanUnits,
        .category_mask = kPageIsHuge,
        .return_mask = kPageIsHuge,
    };
    long const answer =
        raw_syscall(key_of<Syscall::ioctl>(), descriptor, kPagemapScan, static_cast<void const*>(&scan));
    static_cast<void>(raw_syscall(key_of<Syscall::close>(), descriptor));
    CRUCIBLE_TRY(count, result_of(answer));
    SpanUnitSet huge{};
    for (std::uint64_t run = 0; run < count && run < kMaxSpanUnits; ++run) {
        std::uint64_t const run_first =
            (runs[run].start - start + core::kHugePageBytes.raw() - 1) / core::kHugePageBytes.raw();
        std::uint64_t const run_end = (runs[run].end - start) / core::kHugePageBytes.raw();
        for (std::uint64_t unit = run_first; unit < run_end && unit < units.raw(); ++unit) {
            CRUCIBLE_LET_ELSE(index, SpanUnitIndex::check(unit), core::err(Errno::einval));
            huge.set(index);
        }
    }
    return detail::PageSourceDoor::census(range, units, huge);
}

bool SpanCensus::is_census_of(CommittedRange const& range) const noexcept {
    return detail::PageSourceDoor::is_census_of(*this, range);
}

core::Option<SpanCensus> state_census(StatedCensusKey, CommittedRange const& range, SpanUnitSet huge) noexcept {
    RangeStart const start = range.start();
    std::size_t const offset = start.value().raw();
    std::size_t const bytes = range.size().raw();
    bool const is_whole_units = offset % core::kHugePageBytes.raw() == 0 && bytes % core::kHugePageBytes.raw() == 0;
    if (!is_whole_units) return core::none;
    CRUCIBLE_LET_ELSE(units, SpanUnits::check(bytes / core::kHugePageBytes.raw()), core::none);
    for (std::size_t unit = units.raw(); unit < kMaxSpanUnits; ++unit) {
        CRUCIBLE_LET_ELSE(index, SpanUnitIndex::check(unit), core::none);
        if (huge.test(index)) return core::none;
    }
    return core::some(detail::PageSourceDoor::census(range, units, huge));
}

HugePageAdvice Reservation::advise_huge(ReservedRange const& range, Placement placement) noexcept {
    std::uint8_t* const first = first_of_(range);
    if (placement.kind() == PlacementKind::node) {
        PolicyNodes nodes{};
        nodes.add(placement.node());
        // A refused policy leaves the range with the one that it has.
        static_cast<void>(ask_for_policy(first, range.size(), kMemoryPolicyPreferred, nodes));
    }
    return unit_of(raw_syscall(key_of<Syscall::madvise>(), first, range.bytes_, kAdviseHugePage)).is_ok()
             ? HugePageAdvice::advised
             : HugePageAdvice::refused;
}

PageKind Reservation::collapse(CommittedRange const& range) noexcept {
    std::uint8_t* const first = first_of_(range);
    std::uintptr_t const start = word_of(first);
    CRUCIBLE_LET_ELSE(aligned, core::align_up(start, std::uintptr_t{core::kHugePageBytes.raw()}), PageKind::base);
    std::size_t const head = aligned - start;
    std::size_t const bytes = range.size().raw();
    if (head >= bytes) return PageKind::base;
    std::size_t const whole = (bytes - head) & ~(core::kHugePageBytes.raw() - 1);
    if (whole == 0) return PageKind::base;
    return unit_of(raw_syscall(key_of<Syscall::madvise>(), aligned, whole, kAdviseCollapse)).is_ok() ? PageKind::huge
                                                                                                     : PageKind::base;
}

namespace {

// The meaning of an einval of MADV_POPULATE_WRITE on the running kernel: a
// refusal of the range where the kernel has the advice, and the name of an
// old kernel otherwise.  The release of running_kernel() is read once in the
// process, so the mint issues no system call.
[[nodiscard]] PopulateEinval meaning_of_populate_einval() noexcept {
    return mint_flag_admitted<KernelFlag::advise_populate_write>(running_kernel())
        .match(
            [](FlagAdmitted<KernelFlag::advise_populate_write> populate) noexcept {
                return einval_with_populate(populate);
            },
            []() noexcept { return PopulateEinval::names_an_old_kernel; });
}

}  // namespace

// Only a kernel that does not know the advice takes the fallback of the row.
// A kernel that knows it and gives einval refuses this range, such as a range
// that the process cannot write, and a touch there would fault.
core::Result<PopulateKind, Errno> Reservation::populate(CommittedRange const& range) noexcept {
    std::uint8_t* const first = first_of_(range);
    std::size_t const bytes = range.size().raw();
    core::Result<core::Unit, Errno> const populated =
        unit_of(raw_syscall(key_of<Syscall::madvise>(), first, bytes, kAdvisePopulateWrite));
    if (populated.is_ok()) return PopulateKind::kernel;
    Errno const refusal = populated.err().value_or(Errno::einval);
    if (refusal != Errno::einval || meaning_of_populate_einval() == PopulateEinval::refuses_the_range) {
        return core::err(refusal);
    }
    // An atomic or of zero faults in the page for a write, and a write of
    // another thread to the same byte at the same time is not lost.
    // Complexity: one write for each page of the range.
    for (std::size_t offset = 0; offset < bytes; offset += page_bytes_) {
        static_cast<void>(__atomic_fetch_or(first + offset, std::uint8_t{0}, __ATOMIC_RELAXED));
    }
    return PopulateKind::touched;
}

core::Option<CommittedRange> Reservation::part_of(CommittedRange const& range, RangeStart start,
                                                  ByteCount bytes) const noexcept {
    static_cast<void>(first_of_(range));
    std::size_t const offset = start.value().raw();
    std::size_t const count = bytes.raw();
    RangeStart const outer_start = range.start();
    std::size_t const outer_offset = outer_start.value().raw();
    std::size_t const outer_bytes = range.size().raw();
    bool const is_whole_pages = offset % page_bytes_ == 0 && count % page_bytes_ == 0;
    bool const is_inside = count != 0 && offset >= outer_offset && offset - outer_offset <= outer_bytes
                        && count <= outer_bytes - (offset - outer_offset);
    if (!is_whole_pages || !is_inside) return core::none;
    return core::Option<CommittedRange>::some(detail::PageSourceDoor::committed(range_at_(offset, count)));
}

core::Result<PopulateKind, Errno> Reservation::populate_by_kernel(CommittedRange const& range) noexcept {
    std::uint8_t* const first = first_of_(range);
    std::size_t const bytes = range.size().raw();
    core::Result<core::Unit, Errno> const populated =
        unit_of(raw_syscall(key_of<Syscall::madvise>(), first, bytes, kAdvisePopulateWrite));
    if (populated.is_ok()) return PopulateKind::kernel;
    Errno const refusal = populated.err().value_or(Errno::einval);
    if (refusal == Errno::einval && meaning_of_populate_einval() == PopulateEinval::names_an_old_kernel) {
        return PopulateKind::deferred;
    }
    return core::err(refusal);
}

core::Result<NumaNodeId, Errno> Reservation::node_of_first_page(CommittedRange const& range) noexcept {
    return os::node_of_first_page(bytes_of(range));
}

core::Result<core::Unit, Errno> Reservation::grow(ByteCount bytes) noexcept {
    // A reservation that holds no range has no edge, whatever its count tells.
    if (first_ == nullptr) return core::err(Errno::einval);
    CRUCIBLE_TRY(size, whole_pages(bytes.raw(), page_bytes_).ok_or(Errno::enomem));
    if (size < bytes_) return core::err(Errno::einval);
    if (size == bytes_) return core::Unit{};
    if (alignment_ == ReserveAlignment::page) {
        CRUCIBLE_TRY(moved, result_of(raw_syscall(key_of<Syscall::mremap>(), first_, bytes_, size, kRemapMayMove)));
        first_ = bytes_at(moved);
        bytes_ = size;
        return core::Unit{};
    }
    // The move takes the range and no edge of it, so the edges go back first.
    CRUCIBLE_TRY(trimmed, give_edges_back_());
    static_cast<void>(trimmed);
    // A move of the kernel keeps only the alignment of a page.  So the door
    // maps an aligned place of the new size, and the move replaces that place
    // with the map of the reservation, which keeps its own count.  The place goes
    // back at each return before the move.
    CRUCIBLE_TRY(place, reserve(ByteCount{size}, alignment_));
    // A process with no mapping left for an edge has none left for the move.
    if (!place.edges_.is_empty()) return core::err(Errno::enomem);
    // The mark needs one page with access.  No huge page fits in it, so its
    // write takes one page of the base size.
    CRUCIBLE_TRY(opened,
                 unit_of(raw_syscall(key_of<Syscall::mprotect>(), place.first_, page_bytes_, kProtectReadWrite)));
    static_cast<void>(opened);
    PlaceMark const mark{*this, word_of(place.first_)};
    mark.write();
    core::Result<std::uint64_t, Errno> moved = result_of(
        raw_syscall(key_of<Syscall::mremap>(), first_, bytes_, size, kRemapMayMove | kRemapFixed, place.first_));
    if (moved.is_err()) [[unlikely]] {
        // A refused move leaves the reservation as it was.  The kernel can have
        // ended the map of the place, and another thread can have a map there
        // since.  So the door unmaps only a place that holds its mark.
        if (!mark.is_there()) place.first_ = nullptr;
        return core::err(moved.err().value_or(Errno::enomem));
    }
    // The map at the place belongs to this reservation now.
    first_ = place.first_;
    place.first_ = nullptr;
    bytes_ = size;
    return core::Unit{};
}

namespace {

// True when the process has no limit for the resource.  A refused question counts as a limit.
[[nodiscard]] bool has_no_process_limit(unsigned resource) noexcept {
    KernelLimit limit{};
    bool const is_told =
        unit_of(raw_syscall(key_of<Syscall::getrlimit>(), resource, static_cast<void const*>(&limit))).is_ok();
    return is_told && limit.soft == ~std::uint64_t{0};
}

// Maps the place of a refused move again, whose map the kernel ended.  A place that another map took since then, and a
// refusal of the kernel, end the process.
CRUCIBLE_COLD void map_lost_place(std::uint8_t* place, std::size_t bytes, Errno refused) noexcept {
    constexpr int kFlags = kMapPrivateAnonymous | kMapNoReserve | kMapFixedNoReplace;
    core::Result<std::uint64_t, Errno> mapped =
        result_of(raw_syscall(key_of<Syscall::mmap>(), place, bytes, kProtectReadWrite, kFlags, kNoFile, 0));
    if (std::move(mapped).ok().value_or(0) == word_of(place)) return;
    core::fatal(
        "PageSource: a move of {} bytes met the refusal {}, the kernel ended the map of its place, and the place "
        "has no map of the reservation any more.  Raise vm.max_map_count or the memory limit of the process",
        bytes, core::enum_name_text(refused));
}

}  // namespace

// The mode is one digit and a newline: 0 and 1 admit a commit with no limit of all commits, and 2 does not.
HostCommit read_host_commit() noexcept {
    core::FixedText<8> mode{};
    if (detail::read_file_floor_("/proc/sys/vm/overcommit_memory", mode).is_err()) return HostCommit::limited;
    bool const has_no_limit = mode.view() == core::TextView{"0\n"} || mode.view() == core::TextView{"1\n"};
    return has_no_limit ? HostCommit::has_no_limit : HostCommit::limited;
}

HostCommit read_process_commit() noexcept {
    return has_no_process_limit(kLimitOfData) ? read_host_commit() : HostCommit::limited;
}

core::Result<core::Unit, Errno> Reservation::move_pages_from(Reservation const& source, CommittedRange const& from,
                                                             CommittedRange const& to, HostCommit host) noexcept {
    std::uint8_t* const taken = source.first_of_(from);
    std::uint8_t* const place = first_of_(to);
    std::size_t const bytes = to.size().raw();
    CRUCIBLE_FATAL_INVARIANT(from.size() == to.size());
    // Each of the three limits can refuse to map a place again whose map the kernel just ended.
    if (host != HostCommit::has_no_limit || !has_no_process_limit(kLimitOfAddressSpace)
        || !has_no_process_limit(kLimitOfData))
        return core::err(Errno::enomem);
    // This advice only makes one page the first one that the kernel would swap, and the kernel refuses it for a locked map.
    CRUCIBLE_TRY(is_unlocked, unit_of(raw_syscall(key_of<Syscall::madvise>(), taken, page_bytes_, kAdviseCold)));
    static_cast<void>(is_unlocked);
    if (!source.lies_in_one_mapping(from)) return core::err(Errno::efault);
    PlaceMark const mark{*this, word_of(place)};
    mark.write();
    core::Result<core::Unit, Errno> const moved = unit_of(raw_syscall(
        key_of<Syscall::mremap>(), taken, bytes, bytes, kRemapMayMove | kRemapFixed | kRemapDontUnmap, place));
    if (moved.is_ok()) [[likely]]
        return core::Unit{};
    Errno const refused = moved.err().value_or(Errno::enomem);
    if (mark.is_there()) {
        mark.erase();
    } else {
        map_lost_place(place, bytes, refused);
    }
    return core::err(refused);
}

namespace {

// Writes one byte of each step of the span with an atomic store of zero.  The
// compiler keeps each store, and each page reads zero after it as before.
// Complexity: one write for each step.
void store_zero_each(core::View<std::uint8_t> span, std::size_t step) noexcept {
    for (std::size_t offset = 0; offset < span.size(); offset += step) {
        __atomic_store_n(&*span.get(offset).expect("each step lies in the span"), std::uint8_t{0}, __ATOMIC_RELAXED);
    }
}

}  // namespace

Placement Reservation::take_huge_units(core::Block, CommittedRange const& range, Placement placement) noexcept {
    bool const is_whole_units = word_of(first_of_(range)) % core::kHugePageBytes.raw() == 0
                             && range.size().raw() % core::kHugePageBytes.raw() == 0;
    CRUCIBLE_FATAL_INVARIANT(is_whole_units);
    bool const is_unit_one_huge_page = page_bytes_ == kHugeUnitPageBytes;
    // A refused advice is no error: the units then hold pages of the base size.
    if (is_unit_one_huge_page && advise_huge(range.reserved(), placement) == HugePageAdvice::advised) {
        store_zero_each(bytes_of(range), core::kHugePageBytes.raw());
    }
    return take_base_pages(range.reserved(), placement);
}

Placement Reservation::take_base_pages(ReservedRange const& range, Placement placement) noexcept {
    static_cast<void>(advise_no_huge(range));
    return bind(range, placement);
}

// The booking fills the span with stores and not with MADV_POPULATE_WRITE.  A
// populate holds the mmap lock of the process for reading until its last page,
// so each thread that maps or unmaps waits for the whole populate.  A store
// faults under the lock of its own mapping: the floor of the booking proves
// Linux 6.10 or later.
core::Result<BookedSpan, Errno> book_span(BookingKey, core::Alloc, core::IO io, core::Block block,
                                          RootSetRef const& roots, BookingFloor const& floor, SpanUnits units,
                                          Placement placement) noexcept {
    std::size_t const bytes = units.raw() * core::kHugePageBytes.raw();
    CRUCIBLE_TRY(reservation, reserve(ByteCount{bytes}, ReserveAlignment::span_place));
    ReservedRange const whole = reservation.whole();
    CRUCIBLE_TRY(range, reservation.commit(whole));
    bool const is_huge_arm = booking_arm_of(reservation.page_size(), floor.fault()) == BookingArm::huge_units;
    Placement const placed = is_huge_arm ? reservation.take_huge_units(block, range, placement)
                                         : reservation.take_base_pages(whole, placement);
    store_zero_each(reservation.bytes_of(range), reservation.page_size().raw());
    core::Result<SpanCensus, Errno> census = reservation.census(io, block, roots, range, floor.census());
    return detail::PageSourceDoor::booked(std::move(reservation), range, placed, std::move(census));
}

core::Result<WipeOnForkRegion, Errno> map_wipe_on_fork_region(core::Alloc, ByteCount bytes) noexcept {
    CRUCIBLE_TRY(reservation, reserve_read_write(bytes, ReserveAlignment::page));
    ReservedRange const whole = reservation.whole();
    CRUCIBLE_TRY(advised, reservation.advise_wipe_on_fork(whole));
    static_cast<void>(advised);
    CRUCIBLE_TRY(range, reservation.commit(whole));
    return detail::PageSourceDoor::wiped_on_fork(std::move(reservation), range);
}

}  // namespace foundation::os
