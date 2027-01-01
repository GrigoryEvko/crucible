// The snapshot door of fixy/os/RangeSnapshot.h: the copy of a range, the end and
// the return of the right to write its pages, through the raw system call
// primitive of foundation/os/Syscall.h, and the copy of the open pages in both
// directions.  The words of the calls come from foundation/os/MapWords.h, so this
// file includes no header of the kernel and no header of the C library.

#include <fixy/os/RangeSnapshot.h>

#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Values.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/RangeEnd.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace fixy::snapshot {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
using enum ::fixy::atom::syscall::SyscallId;

// The file descriptor of a map with no file.
constexpr int kNoFile = -1;

// True for a range of whole pages with no wrap that does not hold frame (the
// range).  A process whose auxiliary vector gives no page size takes no
// snapshot.
[[nodiscard]] bool is_whole_pages_beside(std::uint64_t first, std::uint64_t size, std::uint64_t page,
                                         std::uint64_t frame) noexcept {
    if (page == 0 || size == 0 || first % page != 0 || size % page != 0) return false;
    if (first > ~std::uint64_t{0} - size) return false;
    return frame < first || frame - first >= size;
}

// Gives the pages of size bytes from first the access of words.
[[nodiscard]] core::Result<core::Unit, os::Errno> protect(::fixy::GrantKey<mprotect> key, std::uint64_t first,
                                                          std::uint64_t size, int words) noexcept {
    return os::unit_of(os::raw_syscall(::fixy::granted_call(key), first, size, words));
}

void copy_memory(std::uint64_t target, std::uint64_t source, std::size_t size) noexcept {
    __builtin_memcpy(__builtin_bit_cast(void*, target), __builtin_bit_cast(void const*, source), size);
}

void end_copy(::fixy::GrantKey<munmap> key, std::uint64_t copy, core::ByteCount size) noexcept {
    os::end_range(::fixy::granted_call(key), __builtin_bit_cast(void*, copy), size, os::RangeBacking::memory,
                  "RangeSnapshot");
}

}  // namespace

core::Result<RangeSnapshot, SnapshotRefusal> SnapshotDoor::prepare_(SnapshotKeys keys, PageRange range) noexcept {
    std::uint64_t const first = static_cast<std::uint64_t>(range.first);
    std::uint64_t const size = range.size.raw();
    std::uint64_t const page = os::read_auxiliary(os::AuxiliaryEntry::page_size).value_or(0);
    std::uint64_t const frame = __builtin_bit_cast(std::uint64_t, __builtin_frame_address(0));
    if (!is_whole_pages_beside(first, size, page, frame))
        return core::err(SnapshotRefusal{.step = SnapshotStep::range, .error = os::Errno::einval});
    CRUCIBLE_TRY(copy, os::result_of(os::raw_syscall(::fixy::granted_call(keys.key<mmap>()), 0, size,
                                                     os::kProtectReadWrite, os::kMapPrivateAnonymous, kNoFile, 0))
                           .map_err([](os::Errno error) noexcept {
                               return SnapshotRefusal{.step = SnapshotStep::memory, .error = error};
                           }));
    // The kernel refuses a range with a hole here, so the first keep() reads only pages that exist.
    core::Result<core::Unit, os::Errno> const probed =
        protect(keys.key<mprotect>(), first, size, os::kProtectReadWrite);
    if (probed.is_err()) {
        end_copy(keys.key<munmap>(), copy, range.size);
        return core::err(
            SnapshotRefusal{.step = SnapshotStep::protect, .error = probed.err().value_or(os::Errno::enomem)});
    }
    return RangeSnapshot{keys, range, core::ByteCount{page}, RangeAddress{copy}};
}

void RangeSnapshot::keep() const noexcept {
    std::uint64_t const first = static_cast<std::uint64_t>(range_.first);
    std::uint64_t const copy = static_cast<std::uint64_t>(copy_);
    if (range_ == PageRange{}) return;
    if (!is_closed_) {
        // The kernel closes the range before the copy, so no write of the program is between the two.
        is_closed_ = true;
        protect(keys_.key<mprotect>(), first, range_.size.raw(), os::kProtectRead)
            .expect("the snapshot door: the kernel closes the pages that the mint examined");
        copy_memory(copy, first, range_.size.raw());
        return;
    }
    for (std::uint32_t const page : open_pages_) {
        std::uint64_t const offset = page * page_bytes_.raw();
        copy_memory(copy + offset, first + offset, page_bytes_.raw());
    }
}

void RangeSnapshot::open_range() && noexcept {
    PageRange const range = core::exchange(range_, PageRange{});
    open_pages_.clear();
    if (range == PageRange{}) return;
    protect(keys_.key<mprotect>(), static_cast<std::uint64_t>(range.first), range.size.raw(), os::kProtectReadWrite)
        .expect("the snapshot door: the kernel opens the pages that it closed");
    end_copy(keys_.key<munmap>(), static_cast<std::uint64_t>(copy_), range.size);
}

bool RangeSnapshot::admit_write(RangeAddress address) const noexcept {
    std::uint64_t const first = static_cast<std::uint64_t>(range_.first);
    std::uint64_t const place = static_cast<std::uint64_t>(address);
    if (!is_closed_ || place < first || place - first >= range_.size.raw()) return false;
    std::uint32_t const page =
        core::narrow<std::uint32_t>((place - first) / page_bytes_.raw()).expect("a range has fewer than 2^32 pages");
    for (std::uint32_t const open : open_pages_) {
        if (open == page) return false;
    }
    if (open_pages_.append(page).is_err())
        core::fatal("the snapshot door: a program writes more than {} pages of one range.  Raise most_open_pages of "
                    "fixy/os/RangeSnapshot.h.",
                    most_open_pages);
    protect(keys_.key<mprotect>(), first + page * page_bytes_.raw(), page_bytes_.raw(), os::kProtectReadWrite)
        .expect("the snapshot door: the kernel opens a page that it closed");
    return true;
}

void RangeSnapshot::rewind() const noexcept {
    if (range_ == PageRange{}) return;
    CRUCIBLE_FATAL_INVARIANT(is_closed_);
    for (std::uint32_t const page : open_pages_) {
        std::uint64_t const offset = page * page_bytes_.raw();
        copy_memory(static_cast<std::uint64_t>(range_.first) + offset, static_cast<std::uint64_t>(copy_) + offset,
                    page_bytes_.raw());
    }
}

}  // namespace fixy::snapshot
