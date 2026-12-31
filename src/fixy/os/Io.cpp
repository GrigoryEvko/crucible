// The io_uring door of fixy (fixy/os/Io.h): the setup of a ring, its maps
// and its release, its two queues, and the two transfers between descriptors.  It issues
// the raw primitive of foundation/os/Syscall.h, and it is the one includer of
// <linux/io_uring.h>.  It includes no header of the C library, because some
// declarations of the two kinds of header conflict.

#include <fixy/os/Io.h>

#include <fixy/os/Fs.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/Errno.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/PipeSignal.h>
#include <foundation/os/RangeEnd.h>
#include <foundation/os/Syscall.h>

#include <linux/io_uring.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::io {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

// The bits of the ring flags of fixy/os/Io.h are the bits of the kernel
// header.
static_assert(detail::ring_setup_io_poll == IORING_SETUP_IOPOLL,
              "ring_setup_io_poll is not IORING_SETUP_IOPOLL of <linux/io_uring.h>");
static_assert(detail::ring_setup_sq_poll == IORING_SETUP_SQPOLL,
              "ring_setup_sq_poll is not IORING_SETUP_SQPOLL of <linux/io_uring.h>");
static_assert(detail::ring_setup_coop_taskrun == IORING_SETUP_COOP_TASKRUN,
              "ring_setup_coop_taskrun is not IORING_SETUP_COOP_TASKRUN of <linux/io_uring.h>");
static_assert(detail::ring_setup_single_issuer == IORING_SETUP_SINGLE_ISSUER,
              "ring_setup_single_issuer is not IORING_SETUP_SINGLE_ISSUER of <linux/io_uring.h>");
static_assert(detail::ring_setup_defer_taskrun == IORING_SETUP_DEFER_TASKRUN,
              "ring_setup_defer_taskrun is not IORING_SETUP_DEFER_TASKRUN of <linux/io_uring.h>");

// The protection and the flags of each map of a ring: the kernel and the
// process share the pages, and the kernel fills the page tables at the map.
constexpr int kRingProtection = os::kProtectReadWrite;
constexpr int kRingFlags = os::kMapShared | os::kMapPopulate;

// The address of a map of the part at OFFSET of the ring DESCRIPTOR, or the
// error of the map.
[[nodiscard]] core::Result<void*, os::Errno> map_part(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::mmap> key,
                                                      int descriptor, std::size_t bytes,
                                                      std::uint64_t offset) noexcept {
    CRUCIBLE_TRY(address, os::result_of(os::raw_syscall(::fixy::granted_call(key), os::Word{}, bytes, kRingProtection,
                                                        kRingFlags, descriptor, offset)));
    return __builtin_bit_cast(void*, address);
}

// Ends one map of a ring through the door of foundation/os/RangeEnd.h.  A range whose unmap
// the kernel refuses with enomem waits there.  Each other refusal names a range that the ring
// did not map, and it ends the process.
void unmap_part(detail::RingUnmapKey key, void* address, std::size_t bytes) noexcept {
    os::end_range(::fixy::granted_call(key), address, core::ByteCount{bytes}, os::RangeBacking::may_be_file,
                  "RingMaps");
}

// True when a word of four bytes at OFFSET lies inside the first BYTES bytes.
[[nodiscard]] constexpr bool holds_word(std::size_t bytes, std::uint32_t offset) noexcept {
    return static_cast<std::size_t>(offset) + sizeof(std::uint32_t) <= bytes;
}

// True when the layout of PARAMS is one that the ring reads: each count is
// the count of SHAPE, each field of the submission ring lies inside its map of
// SQ_MAP_BYTES bytes, and each field of the completion ring lies before its
// entries.  The layout comes from the kernel, so the setup checks it once.
[[nodiscard]] bool is_readable_layout(::io_uring_params const& params, RingShape shape,
                                      std::size_t sq_map_bytes) noexcept {
    ::io_sqring_offsets const& sq = params.sq_off;
    ::io_cqring_offsets const& cq = params.cq_off;
    return params.sq_entries == shape.sq_entries && params.cq_entries == shape.cq_entries
        && holds_word(sq_map_bytes, sq.head) && holds_word(sq_map_bytes, sq.tail)
        && holds_word(sq_map_bytes, sq.ring_mask) && holds_word(sq_map_bytes, sq.ring_entries)
        && holds_word(sq_map_bytes, sq.flags) && holds_word(sq_map_bytes, sq.dropped) && holds_word(cq.cqes, cq.head)
        && holds_word(cq.cqes, cq.tail) && holds_word(cq.cqes, cq.ring_mask) && holds_word(cq.cqes, cq.ring_entries)
        && holds_word(cq.cqes, cq.overflow) && holds_word(cq.cqes, cq.flags);
}

// The address of the byte at OFFSET of a map of a ring.
[[nodiscard]] void* part_at(void* map, std::uint32_t offset) noexcept { return static_cast<std::byte*>(map) + offset; }

// The words at ADDRESS in a map of a ring.  The kernel and the ring share them.
[[nodiscard]] std::uint32_t* words_at(void* address) noexcept { return __builtin_bit_cast(std::uint32_t*, address); }

// The entry of the request REQUEST.  The mask keeps the place inside of the map.
[[nodiscard]] ::io_uring_sqe& entry_of(detail::RingParts const& parts, std::uint32_t mask,
                                       std::size_t request) noexcept {
    return __builtin_bit_cast(::io_uring_sqe*, parts.sqes)[request & mask];
}

// The most bytes of one request.  The length of an entry has 32 bits, and one call of the kernel
// moves at most this count, less than 2 GiB.
constexpr std::size_t kLargestTransfer = 0x7FFFF000;

[[nodiscard]] constexpr std::uint8_t operation_of(detail::RingTransfer transfer) noexcept {
    switch (transfer) {
        case detail::RingTransfer::read_file:
            return IORING_OP_READ;
        case detail::RingTransfer::write_file:
        case detail::RingTransfer::write_file_synced:
            return IORING_OP_WRITE;
        case detail::RingTransfer::sync_directory:
            return IORING_OP_FSYNC;
        default:
            break;
    }
    core::unreachable();
}

// One step of a transfer: the count that it moved, zero at the end of the
// source, or the error of the kernel.
using Step = core::Result<std::uint64_t, os::Errno>;

// The loop that the two transfers share: the loop of a full read of
// fixy/os/Fs.h, which stops at the length or at the end of the source.  STEP
// moves at most the count that it takes.  Complexity: one call of STEP for
// each part that the kernel moves, and one more call at the end of the source.
template <typename MakeStep>
[[nodiscard]] core::Result<std::size_t, os::Errno> transfer(std::size_t length, MakeStep make_step) noexcept {
    return ::fixy::fs::detail::read_full_steps_(
        length, [&make_step](std::size_t, std::size_t remaining) -> Step { return make_step(remaining); });
}

}  // namespace

core::Result<IoRingDoor::Resources, os::Errno> IoRingDoor::set_up_(detail::RingSetupKeys keys,
                                                                   RingShape shape) noexcept {
    ::io_uring_params params{};
    params.flags = shape.flag_bits;
    // With no flag, the kernel gives twice the submission count.
    if (shape.cq_entries != 2 * shape.sq_entries) {
        params.cq_entries = shape.cq_entries;
        params.flags |= IORING_SETUP_CQSIZE;
    }
    // The handle owns the descriptor from here on, so each error path below
    // closes it at the end of the handle.
    CRUCIBLE_TRY(ring, ::fixy::fs::detail::OpenedDescriptorDoor::admit<::fixy::fs::OpenedType::of_call>(
                           os::result_of(os::raw_syscall(::fixy::granted_call(keys.setup), shape.sq_entries,
                                                         static_cast<void const*>(&params)))
                               .map([](std::uint64_t made) noexcept { return static_cast<int>(made); }),
                           [](::fixy::fs::OpenedDescriptor<::fixy::fs::OpenedType::of_call> opened) noexcept {
                               return IoRingHandle{std::move(opened)};
                           }));
    int const descriptor = ::fixy::os::detail::HandleDoor::owned_descriptor_of(ring);

    std::size_t const sq_ring_bytes = static_cast<std::size_t>(params.sq_off.array)
                                    + static_cast<std::size_t>(params.sq_entries) * sizeof(std::uint32_t);
    std::size_t const cq_ring_bytes = static_cast<std::size_t>(params.cq_off.cqes)
                                    + static_cast<std::size_t>(params.cq_entries) * sizeof(::io_uring_cqe);
    std::size_t const sqes_bytes = static_cast<std::size_t>(params.sq_entries) * sizeof(::io_uring_sqe);

    // Linux 5.4 and later hand back one map that the two rings live in
    // (IORING_FEAT_SINGLE_MMAP).  The map then holds the larger of the two
    // rings, as liburing maps it.  The sq array of a ring with flags 0 lies
    // after the completion entries, so the submission ring is the larger one.
    // Without the array (IORING_SETUP_NO_SQARRAY) the submission ring is 32
    // bytes of a map whose completion ring is 320 bytes at 8 entries.
    CompletionMap const cq_map =
        (params.features & IORING_FEAT_SINGLE_MMAP) != 0 ? CompletionMap::in_submission_map : CompletionMap::own_map;
    std::size_t const sq_map_bytes =
        cq_map == CompletionMap::in_submission_map && cq_ring_bytes > sq_ring_bytes ? cq_ring_bytes : sq_ring_bytes;
    if (!is_readable_layout(params, shape, sq_map_bytes)) {
        return core::err(os::Errno::eproto);
    }

    // Each map goes into the owner of the maps at once, so a failed map
    // returns, and the maps before it end with the owner.
    RingMaps maps{keys.unmap};
    maps.parts_.cq_map = cq_map;
    CRUCIBLE_TRY(sq_address, map_part(keys.map, descriptor, sq_map_bytes, IORING_OFF_SQ_RING));
    maps.parts_.sq_ring = sq_address;
    maps.parts_.sq_size = sq_map_bytes;

    maps.parts_.cq_size = cq_ring_bytes;
    if (cq_map == CompletionMap::own_map) {
        CRUCIBLE_TRY(cq_address, map_part(keys.map, descriptor, cq_ring_bytes, IORING_OFF_CQ_RING));
        maps.parts_.cq_ring = cq_address;
    } else {
        maps.parts_.cq_ring = sq_address;
    }

    CRUCIBLE_TRY(sqes_address, map_part(keys.map, descriptor, sqes_bytes, IORING_OFF_SQES));
    maps.parts_.sqes = sqes_address;
    maps.parts_.sqes_size = sqes_bytes;

    maps.parts_.sq_tail = part_at(maps.parts_.sq_ring, params.sq_off.tail);
    maps.parts_.sq_order = part_at(maps.parts_.sq_ring, params.sq_off.array);
    maps.parts_.cq_head = part_at(maps.parts_.cq_ring, params.cq_off.head);
    maps.parts_.cq_tail = part_at(maps.parts_.cq_ring, params.cq_off.tail);
    maps.parts_.cqes = part_at(maps.parts_.cq_ring, params.cq_off.cqes);

    return Resources{std::move(ring), std::move(maps)};
}

// The tail of the submission queue and the head of the completion queue belong to the thread of the
// ring, so it reads them with no order.  Each store that the kernel reads has release order, and the
// tail of the completion queue is read with acquire order.

void RingQueueDoor::queue_entry_(detail::RingParts const& parts, std::uint32_t mask, detail::RingTransfer transfer,
                                 std::size_t request, core::View<std::byte const> bytes,
                                 ::fixy::fs::FileOffset offset) noexcept {
    std::size_t const length = bytes.size() < kLargestTransfer ? bytes.size() : kLargestTransfer;
    ::io_uring_sqe& entry = entry_of(parts, mask, request);
    entry = ::io_uring_sqe{};
    entry.opcode = operation_of(transfer);
    entry.fd = -1;
    entry.user_data = request;
    // The kernel refuses a sync whose entry names bytes, and a length of zero syncs the whole file.
    if (transfer != detail::RingTransfer::sync_directory) {
        entry.off = __builtin_bit_cast(std::uint64_t, offset.raw());
        entry.addr = __builtin_bit_cast(std::uint64_t, first_of_(core::detail::BaseLayerRead{}, bytes));
        entry.len = core::wrapping_narrow<std::uint32_t>(length);
    }
    // A synced write sleeps for the disk.  The flag gives it to a thread of the kernel at once, so the
    // requests of one call sleep at the same time.  A sync of a directory always goes to such a thread.
    if (transfer == detail::RingTransfer::write_file_synced) {
        entry.rw_flags = RWF_DSYNC;
        entry.flags = IOSQE_ASYNC;
    }
    std::uint32_t const tail = __atomic_load_n(words_at(parts.sq_tail), __ATOMIC_RELAXED);
    words_at(parts.sq_order)[tail & mask] = core::wrapping_narrow<std::uint32_t>(request);
    __atomic_store_n(words_at(parts.sq_tail), tail + 1U, __ATOMIC_RELEASE);
}

std::uint32_t RingQueueDoor::unqueue_entry_(detail::RingParts const& parts, std::uint32_t mask) noexcept {
    std::uint32_t const last = __atomic_load_n(words_at(parts.sq_tail), __ATOMIC_RELAXED) - 1U;
    __atomic_store_n(words_at(parts.sq_tail), last, __ATOMIC_RELEASE);
    return words_at(parts.sq_order)[last & mask];
}

core::Result<RingEntryCount, os::Errno> RingQueueDoor::enter_queue_(RingEnterKey key, IoRingHandle const& ring,
                                                                    detail::RingParts const& parts,
                                                                    core::View<::fixy::fs::DescriptorStamp const> files,
                                                                    RingEntryCount queued,
                                                                    RingEntryCount waits) noexcept {
    std::uint32_t const mask = core::wrapping_narrow<std::uint32_t>(files.size()) - 1U;
    std::uint32_t const tail = __atomic_load_n(words_at(parts.sq_tail), __ATOMIC_RELAXED);
    for (std::uint32_t back = queued.raw(); back != 0; --back) {
        std::uint32_t const request = words_at(parts.sq_order)[(tail - back) & mask] & mask;
        entry_of(parts, mask, request).fd =
            files.get(request).expect("a request has a number below the count of the entries")->current_number();
    }
    return os::result_of(os::raw_syscall(::fixy::granted_call(key),
                                         ::fixy::os::detail::HandleDoor::owned_descriptor_of(ring), queued.raw(),
                                         waits.raw(), waits.raw() == 0 ? 0U : IORING_ENTER_GETEVENTS))
        .map([](std::uint64_t taken) noexcept { return RingEntryCount{core::wrapping_narrow<std::uint32_t>(taken)}; });
}

core::Option<detail::RingReport> RingQueueDoor::take_report_(detail::RingParts const& parts,
                                                             std::uint32_t mask) noexcept {
    std::uint32_t const head = __atomic_load_n(words_at(parts.cq_head), __ATOMIC_RELAXED);
    if (head == __atomic_load_n(words_at(parts.cq_tail), __ATOMIC_ACQUIRE)) return core::none;
    ::io_uring_cqe const& entry = __builtin_bit_cast(::io_uring_cqe const*, parts.cqes)[head & mask];
    detail::RingReport const report{
        .request = entry.user_data,
        .moved = os::result_of(entry.res).map([](std::uint64_t moved) noexcept { return core::ByteCount{moved}; })};
    __atomic_store_n(words_at(parts.cq_head), head + 1U, __ATOMIC_RELEASE);
    return core::some(report);
}

void RingMaps::unmap_() noexcept {
    if (parts_.sqes != nullptr) {
        unmap_part(unmap_key_, parts_.sqes, parts_.sqes_size);
    }
    if (parts_.cq_map == CompletionMap::own_map && parts_.cq_ring != nullptr) {
        unmap_part(unmap_key_, parts_.cq_ring, parts_.cq_size);
    }
    if (parts_.sq_ring != nullptr) {
        unmap_part(unmap_key_, parts_.sq_ring, parts_.sq_size);
    }
}

namespace detail {

core::Result<std::size_t, os::Errno> send_file_(SendfileKey key, DestinationNumberOf destination, SourceNumberOf source,
                                                SourceOffsetOf source_offset, std::size_t length,
                                                ::fixy::os::detail::PipeSignal signal) noexcept {
    auto const call = ::fixy::granted_call(key);
    int const to = destination.value().raw();
    int const from = source.value().raw();
    std::int64_t offset = source_offset.value().raw();
    auto const step = [&](std::size_t rest) -> Step {
        return os::result_of(os::raw_syscall(call, to, from, static_cast<void const*>(&offset), rest));
    };
    if (signal == ::fixy::os::detail::PipeSignal::raises_none) {
        return transfer(length, step);
    }
    // The destination can be a socket with no reader, and sendfile has no
    // MSG_NOSIGNAL.  The block of the signal holds for the whole loop (the pipe
    // signal of foundation/os/PipeSignal.h), as in write_full_.
    os::PipeSignalBlock block = os::PipeSignalBlock::block_calling_thread();
    core::Result<std::size_t, os::Errno> moved = transfer(length, step);
    if (moved.err().value_or(os::Errno{}) == os::Errno::epipe) {
        block.mark_broken_pipe();
    }
    return moved;
}

core::Result<std::size_t, os::Errno> copy_file_range_(CopyRangeKey key, SourceNumberOf source,
                                                      SourceOffsetOf source_offset, DestinationNumberOf destination,
                                                      DestinationOffsetOf destination_offset,
                                                      std::size_t length) noexcept {
    auto const call = ::fixy::granted_call(key);
    int const from = source.value().raw();
    int const to = destination.value().raw();
    std::int64_t in_offset = source_offset.value().raw();
    std::int64_t out_offset = destination_offset.value().raw();
    return transfer(length, [&](std::size_t rest) -> Step {
        return os::result_of(os::raw_syscall(call, from, static_cast<void const*>(&in_offset), to,
                                             static_cast<void const*>(&out_offset), rest, 0));
    });
}

}  // namespace detail

}  // namespace fixy::io
