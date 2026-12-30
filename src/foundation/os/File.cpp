// The file door of the base (foundation/os/File.h) and its scoped read
// (foundation/os/FileReads.h).  The open goes through the door of the paths
// of the process (foundation/os/ProcessPath.h), the read and the close issue
// the raw primitive, and foundation/os/OpenFlags.h gives the words of the
// open.  The two doors share one open, one read and one close.

#include <foundation/os/File.h>

#include <foundation/NoObject.h>
#include <foundation/os/FileReads.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/ProcessPath.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace detail {

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h).  The file door runs below each context, so no
// mint takes its keys from one.  The class is defined only in this file, so
// only this file makes its keys.  No object of the class exists.
class FileDoorKey final : ::foundation::NoObject<FileDoorKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }

    // The key of the open of a caller path (foundation/os/ProcessPath.h): the
    // file reads are one of its reviewed doors.
    [[nodiscard]] static constexpr ProcessPathKey path_key_() noexcept { return ProcessPathKey{}; }
};

}  // namespace detail

namespace {

// The flags of the open.  The close on exec keeps the descriptor out of a
// program that a thread of the process starts before the close.
constexpr int kReadOnly = kOpenReadOnly | kOpenCloseOnExec;

// The open of path for a read, through the door of the paths of the process.
// A kernel with OPENAT2_REGULAR opens a regular file only, and each other
// kernel opens the path with openat.
[[nodiscard]] core::Result<OpenNumber, Errno> open_read_only(AbsoluteCText path) noexcept {
    core::Option<FlagAdmitted<KernelFlag::open_regular_only>> const regular =
        mint_flag_admitted<KernelFlag::open_regular_only>(running_kernel());
    return regular.match(
        [path](FlagAdmitted<KernelFlag::open_regular_only> const& proof) noexcept {
            OpenHow const how{.flags = regular_only_word(OpenHowFlags{kReadOnly}, proof).raw()};
            return detail::open_absolute_how_(detail::FileDoorKey::path_key_(), path, how);
        },
        [path]() noexcept { return detail::open_absolute_(detail::FileDoorKey::path_key_(), path, kReadOnly); });
}

// One read of file into room: the count of the bytes, zero at the end of the
// file, or the error.  A read that a signal interrupts is issued again.
[[nodiscard]] core::Result<std::size_t, Errno> read_some(OpenNumber file, core::View<char> room) noexcept {
    char* const first = first_of_(core::detail::BaseLayerRead{}, room);
    return result_of_restarted([&file, first, &room] {
               return raw_syscall(detail::FileDoorKey::make_<Syscall::read>(), file.raw(), first, room.size());
           })
        .map([](std::uint64_t taken) noexcept { return static_cast<std::size_t>(taken); });
}

// The close of file.  The close of a file that a read opened has no error that
// the caller can act on, so the door does not report one.
void close_file(OpenNumber file) noexcept {
    static_cast<void>(raw_syscall(detail::FileDoorKey::make_<Syscall::close>(), file.raw()));
}

// Reads file into buffer, until the end of the file or a full buffer: the
// count of the bytes, or the error of the first read that failed.
[[nodiscard]] core::Result<std::size_t, Errno> read_to_the_end(OpenNumber file, core::View<char> buffer) noexcept {
    std::size_t const capacity = buffer.size();
    std::size_t total = 0;
    while (total < capacity) {
        core::View<char> const room = buffer.window(total, capacity - total).expect("the rest of the buffer");
        CRUCIBLE_TRY(taken, read_some(file, room));
        if (taken == 0) break;
        total += taken;
    }
    return total;
}

// The read of the whole file into buffer, and the close of file.
[[nodiscard]] core::Result<std::size_t, Errno> read_and_close(OpenNumber file, core::View<char> buffer) noexcept {
    core::Result<std::size_t, Errno> const total = read_to_the_end(file, buffer);
    close_file(file);
    return total;
}

}  // namespace

core::Result<std::size_t, Errno> detail::read_file_floor_(AbsoluteCText path, core::View<char> buffer) noexcept {
    return open_read_only(path).and_then([&buffer](OpenNumber file) noexcept { return read_and_close(file, buffer); });
}

core::Result<core::Unit, Errno> detail::with_file_reads_(AbsoluteCText path, ReadsCall const& call) noexcept {
    return open_read_only(path).map([&call](OpenNumber file) noexcept {
        FileReads reads{file};
        call(reads);
        return core::Unit{};
    });
}

FileReads::~FileReads() { close_file(file_); }

core::Result<std::size_t, Errno> FileReads::read_into(core::View<char> room) noexcept { return read_some(file_, room); }

core::Result<std::size_t, Errno> FileReads::fill_(core::View<std::uint8_t> room) noexcept {
    // The read writes characters, and each of them is one byte of the room.
    return read_to_the_end(file_, ::foundation::lifetime::start_as_array<char>(room));
}

}  // namespace foundation::os
