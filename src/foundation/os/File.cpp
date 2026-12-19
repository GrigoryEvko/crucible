// The file door of the base (foundation/os/File.h) and its scoped read
// (foundation/os/FileReads.h).  It issues the raw primitive, and
// foundation/os/OpenFlags.h gives the words of the open.  The two doors share
// one open, one read and one close.

#include <foundation/os/File.h>

#include <foundation/NoObject.h>
#include <foundation/os/FileReads.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/OpenFlags.h>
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
};

}  // namespace detail

namespace {

// The flags of the open.  The close on exec keeps the descriptor out of a
// program that a thread of the process starts before the close.
constexpr int kReadOnly = kOpenReadOnly | kOpenCloseOnExec;

// The open of path for a read.  The path is absolute, so the open takes no
// resolve flag.  A kernel with OPENAT2_REGULAR opens a regular file only, and
// each other kernel opens the path with openat.  An open that a signal
// interrupts is issued again.
[[nodiscard]] core::Result<OpenNumber, Errno> open_read_only(AbsoluteCText path) noexcept {
    char const* const first = core::detail::c_text_first_(path.c_text());
    core::Option<FlagAdmitted<KernelFlag::open_regular_only>> const regular =
        mint_flag_admitted<KernelFlag::open_regular_only>(running_kernel());
    return result_of_restarted([first, &regular] {
               return regular.match(
                   [first](FlagAdmitted<KernelFlag::open_regular_only> const& proof) noexcept {
                       OpenHow const how{.flags = regular_only_word(OpenHowFlags{kReadOnly}, proof).raw()};
                       return raw_syscall(detail::FileDoorKey::make_<Syscall::openat2>(), kAtCurrentDirectory, first,
                                          static_cast<void const*>(&how), sizeof how);
                   },
                   [first]() noexcept {
                       return raw_syscall(detail::FileDoorKey::make_<Syscall::openat>(), kAtCurrentDirectory, first,
                                          kReadOnly);
                   });
           })
        .and_then([](std::uint64_t descriptor) noexcept { return OpenNumber::admit(static_cast<int>(descriptor)); });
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

// Reads file into buffer, until the end of the file or a full buffer, and
// closes it.
[[nodiscard]] core::Result<std::size_t, Errno> read_and_close(OpenNumber file, core::View<char> buffer) noexcept {
    std::size_t const capacity = buffer.size();
    std::size_t total = 0;
    bool is_at_end = false;
    bool has_failed = false;
    Errno failure = Errno::eio;
    while (!is_at_end && !has_failed && total < capacity) {
        core::View<char> const room = buffer.window(total, capacity - total).expect("the rest of the buffer");
        read_some(file, room)
            .match(
                [&](std::size_t taken) noexcept {
                    is_at_end = taken == 0;
                    total += taken;
                },
                [&](Errno error) noexcept {
                    failure = error;
                    has_failed = true;
                });
    }
    close_file(file);
    if (has_failed) {
        return core::err(failure);
    }
    return total;
}

}  // namespace

core::Result<std::size_t, Errno> detail::read_file_floor_(AbsoluteCText path, core::View<char> buffer) noexcept {
    return open_read_only(path).and_then([&buffer](OpenNumber file) noexcept { return read_and_close(file, buffer); });
}

core::Result<core::Unit, Errno> detail::with_file_reads_(AbsoluteCText path, ReadsCall call) noexcept {
    return open_read_only(path).map([call](OpenNumber file) noexcept {
        FileReads reads{file};
        call.call(call.body, reads);
        return core::Unit{};
    });
}

FileReads::~FileReads() { close_file(file_); }

core::Result<std::size_t, Errno> FileReads::read_into(core::View<char> room) noexcept { return read_some(file_, room); }

}  // namespace foundation::os
