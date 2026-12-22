// The snapshot door of fixy/os/RangeSnapshot.h: the copy of a range into a file
// in memory, the private map of that file over the range, and the drop of the
// changed pages, through the raw system call primitive of
// foundation/os/Syscall.h.  The words of the calls come from
// foundation/os/MapWords.h and foundation/os/OpenFlags.h, so this file includes
// no header of the kernel and no header of the C library.

#include <fixy/os/RangeSnapshot.h>

#include <foundation/core/Fatal.h>
#include <foundation/os/Auxiliary.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/Syscall.h>

#include <cstdint>
#include <utility>

namespace fixy::snapshot::detail {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
using enum ::fixy::atom::syscall::SyscallId;
using KeepResult = core::Result<core::Unit, SnapshotRefusal>;

// The name of the file, which /proc shows for its map.
constexpr char kFileName[] = "crucible-range-snapshot";

[[nodiscard]] SnapshotRefusal refusal_of(SnapshotStep step, os::Errno error) noexcept {
    return SnapshotRefusal{.step = step, .error = error};
}

// True for a range of whole pages with no wrap that does not hold frame (the
// range).  A process whose auxiliary vector gives no page size takes no
// snapshot.
[[nodiscard]] bool is_whole_pages_beside(std::uint64_t first, std::uint64_t size, std::uint64_t frame) noexcept {
    std::uint64_t const page = os::read_auxiliary(os::AuxiliaryEntry::page_size).value_or(0);
    if (page == 0 || size == 0 || first % page != 0 || size % page != 0) return false;
    if (first > ~std::uint64_t{0} - size) return false;
    return frame < first || frame - first >= size;
}

// Writes the bytes of the range into the file.  The kernel writes at most
// some gigabytes with one call, so the loop goes on after a part.
[[nodiscard]] core::Result<core::Unit, os::Errno> write_range(::fixy::GrantKey<write> key, std::uint64_t file,
                                                              std::uint64_t first, std::uint64_t size) noexcept {
    for (std::uint64_t written = 0; written < size;) {
        CRUCIBLE_TRY(count, os::result_of_restarted([&]() noexcept {
                         return os::raw_syscall(::fixy::granted_call(key), file, first + written, size - written);
                     }));
        // A file in memory takes a byte or gives an error.
        if (count == 0) return core::err(os::Errno::eio);
        written += count;
    }
    return core::Unit{};
}

}  // namespace

KeepResult keep_range(SnapshotKeys keys, PageRange range) noexcept {
    std::uint64_t const first = static_cast<std::uint64_t>(range.first);
    std::uint64_t const size = range.size.raw();
    std::uint64_t const frame = __builtin_bit_cast(std::uint64_t, __builtin_frame_address(0));
    if (!is_whole_pages_beside(first, size, frame))
        return core::err(refusal_of(SnapshotStep::range, os::Errno::einval));

    CRUCIBLE_TRY(file, os::result_of(os::raw_syscall(::fixy::granted_call(keys.key<memfd_create>()), kFileName,
                                                     os::kMemoryFileCloseOnExec))
                           .map_err([](os::Errno error) noexcept { return refusal_of(SnapshotStep::file, error); }));
    core::Result<core::Unit, os::Errno> copied = write_range(keys.key<write>(), file, first, size);
    if (copied.is_ok()) {
        long const mapped = os::raw_syscall(::fixy::granted_call(keys.key<mmap>()), first, size, os::kProtectReadWrite,
                                            os::kMapPrivate | os::kMapFixed, file, 0);
        if (os::result_of(mapped).is_err())
            core::fatal("the snapshot door: the kernel refused the map over the range, so the range can be gone");
    }
    // The map keeps the file.  An error of the close leaves no descriptor.
    static_cast<void>(os::raw_syscall(::fixy::granted_call(keys.key<close>()), file));
    return std::move(copied).map_err([](os::Errno error) noexcept { return refusal_of(SnapshotStep::copy, error); });
}

core::Result<core::Unit, os::Errno> rewind_range(RewindKey key, PageRange range) noexcept {
    return os::unit_of(os::raw_syscall(::fixy::granted_call(key), static_cast<std::uint64_t>(range.first),
                                       range.size.raw(), os::kAdviseDontNeed));
}

}  // namespace fixy::snapshot::detail
