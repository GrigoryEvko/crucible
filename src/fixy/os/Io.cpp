// The io_uring door of fixy (fixy/os/Io.h): the setup of a ring, its maps
// and its release, and the two transfers between descriptors.  It issues
// the raw primitive of foundation/os/Syscall.h, and it is the one includer of
// <linux/io_uring.h>.  It includes no header of the C library, because some
// declarations of the two kinds of header conflict.

#include <fixy/os/Io.h>

#include <foundation/core/Choice.h>
#include <foundation/os/Errno.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/PipeSignal.h>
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
[[nodiscard]] core::Result<void*, os::Errno> map_part(int descriptor, std::size_t bytes,
                                                      std::uint64_t offset) noexcept {
    CRUCIBLE_TRY(address, os::result_of(os::raw_syscall(os::Syscall::mmap, os::Word{}, bytes, kRingProtection,
                                                        kRingFlags, descriptor, offset)));
    return __builtin_bit_cast(void*, address);
}

void unmap_part(void* address, std::size_t bytes) noexcept {
    static_cast<void>(os::raw_syscall(os::Syscall::munmap, address, bytes));
}

void close_ring(int descriptor) noexcept { static_cast<void>(os::raw_syscall(os::Syscall::close, descriptor)); }

// True when a word of four bytes at OFFSET lies inside the first BYTES bytes.
[[nodiscard]] constexpr bool holds_word(std::size_t bytes, std::uint32_t offset) noexcept {
    return static_cast<std::size_t>(offset) + sizeof(std::uint32_t) <= bytes;
}

// True when the layout of PARAMS is one that the ring reads: each count is
// not zero, each field of the submission ring lies inside its map of
// SQ_MAP_BYTES bytes, and each field of the completion ring lies before its
// entries.  The layout comes from the kernel, so the setup checks it once.
[[nodiscard]] bool is_readable_layout(::io_uring_params const& params, std::size_t sq_map_bytes) noexcept {
    ::io_sqring_offsets const& sq = params.sq_off;
    ::io_cqring_offsets const& cq = params.cq_off;
    return params.sq_entries != 0 && params.cq_entries != 0 && holds_word(sq_map_bytes, sq.head)
        && holds_word(sq_map_bytes, sq.tail) && holds_word(sq_map_bytes, sq.ring_mask)
        && holds_word(sq_map_bytes, sq.ring_entries) && holds_word(sq_map_bytes, sq.flags)
        && holds_word(sq_map_bytes, sq.dropped) && holds_word(cq.cqes, cq.head) && holds_word(cq.cqes, cq.tail)
        && holds_word(cq.cqes, cq.ring_mask) && holds_word(cq.cqes, cq.ring_entries) && holds_word(cq.cqes, cq.overflow)
        && holds_word(cq.cqes, cq.flags);
}

// One step of a transfer: the count that it moved, zero at the end of the
// source, or the error of the kernel.
using Step = core::Result<std::uint64_t, os::Errno>;

// The loop that the two transfers share.  STEP moves at most the count that
// it takes.  Complexity: one call of STEP for each part that the kernel
// moves, and one more call at the end of the source.
template <typename MakeStep>
[[nodiscard]] core::Result<std::size_t, os::Errno> transfer(std::size_t length, MakeStep make_step) noexcept {
    std::size_t moved = 0;
    bool is_at_end = false;
    bool has_failed = false;
    os::Errno failure = os::Errno::eio;
    while (!is_at_end && !has_failed && moved < length) {
        make_step(length - moved)
            .match(
                [&](std::uint64_t taken) {
                    is_at_end = taken == 0;
                    moved += static_cast<std::size_t>(taken);
                },
                [&](os::Errno error) {
                    if (error != os::Errno::eintr) {
                        failure = error;
                        has_failed = true;
                    }
                });
    }
    if (has_failed) {
        return core::err(failure);
    }
    return moved;
}

}  // namespace

core::Result<detail::RingParts, os::Errno> detail::set_up_ring_(std::uint32_t sq_entries, std::uint32_t cq_entries,
                                                                std::uint32_t flags) noexcept {
    ::io_uring_params params{};
    params.flags = flags;
    if (cq_entries != 0) {
        params.cq_entries = cq_entries;
        params.flags |= IORING_SETUP_CQSIZE;
    }
    CRUCIBLE_TRY(made, os::result_of(os::raw_syscall(os::Syscall::io_uring_setup, sq_entries,
                                                     static_cast<void const*>(&params))));
    int const descriptor = static_cast<int>(made);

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
    if (!is_readable_layout(params, sq_map_bytes)) {
        close_ring(descriptor);
        return core::err(os::Errno::eproto);
    }

    // A failed map closes each part that the setup made before it, and then
    // the error goes up.
    CRUCIBLE_TRY(sq_address,
                 map_part(descriptor, sq_map_bytes, IORING_OFF_SQ_RING).map_err([descriptor](os::Errno error) noexcept {
                     close_ring(descriptor);
                     return error;
                 }));

    void* cq_address = sq_address;
    if (cq_map == CompletionMap::own_map) {
        CRUCIBLE_TRY(cq_mapped, map_part(descriptor, cq_ring_bytes, IORING_OFF_CQ_RING)
                                    .map_err([descriptor, sq_address, sq_map_bytes](os::Errno error) noexcept {
                                        unmap_part(sq_address, sq_map_bytes);
                                        close_ring(descriptor);
                                        return error;
                                    }));
        cq_address = cq_mapped;
    }

    CRUCIBLE_TRY(sqes_address, map_part(descriptor, sqes_bytes, IORING_OFF_SQES)
                                   .map_err([descriptor, sq_address, sq_map_bytes, cq_address, cq_ring_bytes,
                                             cq_map](os::Errno error) noexcept {
                                       if (cq_map == CompletionMap::own_map) {
                                           unmap_part(cq_address, cq_ring_bytes);
                                       }
                                       unmap_part(sq_address, sq_map_bytes);
                                       close_ring(descriptor);
                                       return error;
                                   }));

    return RingParts{.descriptor = descriptor,
                     .sq_ring = sq_address,
                     .sq_size = sq_map_bytes,
                     .cq_ring = cq_address,
                     .cq_size = cq_ring_bytes,
                     .sqes = sqes_address,
                     .sqes_size = sqes_bytes,
                     .sq_entries = params.sq_entries,
                     .cq_entries = params.cq_entries,
                     .cq_map = cq_map};
}

void IoUringRing::release_() noexcept {
    if (parts_.sqes != nullptr) {
        unmap_part(parts_.sqes, parts_.sqes_size);
    }
    if (parts_.cq_map == detail::CompletionMap::own_map && parts_.cq_ring != nullptr) {
        unmap_part(parts_.cq_ring, parts_.cq_size);
    }
    if (parts_.sq_ring != nullptr) {
        unmap_part(parts_.sq_ring, parts_.sq_size);
    }
    if (parts_.descriptor >= 0) {
        close_ring(parts_.descriptor);
    }
    parts_ = detail::RingParts{};
}

namespace detail {

core::Result<std::size_t, os::Errno> send_file_(int destination, int source, std::int64_t source_offset,
                                                std::size_t length) noexcept {
    std::int64_t offset = source_offset;
    // The destination can be a socket or a pipe with no reader, and sendfile
    // has no MSG_NOSIGNAL.  The block of the signal holds for the whole loop
    // (the pipe signal of foundation/os/PipeSignal.h), as in write_full_.
    os::PipeSignalBlock block = os::PipeSignalBlock::block_calling_thread();
    core::Result<std::size_t, os::Errno> moved = transfer(length, [&](std::size_t rest) -> Step {
        return os::result_of(
            os::raw_syscall(os::Syscall::sendfile, destination, source, static_cast<void const*>(&offset), rest));
    });
    if (moved.err().value_or(os::Errno{}) == os::Errno::epipe) {
        block.mark_broken_pipe();
    }
    return moved;
}

core::Result<std::size_t, os::Errno> copy_file_range_(int source, std::int64_t source_offset, int destination,
                                                      std::int64_t destination_offset, std::size_t length) noexcept {
    std::int64_t in_offset = source_offset;
    std::int64_t out_offset = destination_offset;
    return transfer(length, [&](std::size_t rest) -> Step {
        return os::result_of(os::raw_syscall(os::Syscall::copy_file_range, source, static_cast<void const*>(&in_offset),
                                             destination, static_cast<void const*>(&out_offset), rest, 0));
    });
}

}  // namespace detail

}  // namespace fixy::io
