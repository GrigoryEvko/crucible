// The door of each call that resolves a path from the root of the process
// (foundation/os/ProcessPath.h).  The three calls of this file, openat,
// openat2 and linkat, are the only calls of the base that take the current
// directory as their directory.  Each one gives the kernel an absolute path,
// so the kernel never reads that directory.  The calls go through the raw
// primitive of foundation/os/Syscall.h, so this file includes no system
// header.

#include <foundation/os/ProcessPath.h>

#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/Text.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/Syscall.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

// The source of the keys of the calls of this file (SyscallKey of
// foundation/os/Syscall.h).  The door runs below each context, so no mint
// takes its keys from one.  The class is defined only in this file, so only
// this file makes its keys.  No object of the class exists.
class ProcessPathDoorKey final : ::foundation::NoObject<ProcessPathDoorKey> {
public:
    template <Syscall Call>
    [[nodiscard]] static constexpr SyscallKey<Call> make_() noexcept {
        return SyscallKey<Call>{};
    }
};

}  // namespace foundation::os::detail

namespace foundation::os {

namespace {

// The directory of a relative path of a call of the *at family: the current
// directory of the process (AT_FDCWD).  Each call of this file gives an
// absolute path, so the kernel never reads the directory, and no other file
// of the base names it.  src/foundation/os/Syscall.cpp, the door of
// <linux/fcntl.h>, checks the word against AT_FDCWD.
constexpr int kAtCurrentDirectory = -100;

// The flags of an open for a read.  The close on exec keeps the descriptor out
// of a program that a thread of the process starts before the close.
constexpr int kReadOnly = kOpenReadOnly | kOpenCloseOnExec;

// The bits of an open that makes a file, which an open of a caller path
// refuses: O_CREAT, and the bit of O_TMPFILE that is not O_DIRECTORY.
constexpr int kMakeBits = kOpenCreate | (kOpenTemporary & ~kOpenDirectory);

// True when the open flags flags make no file.
[[nodiscard]] constexpr bool makes_no_file(std::uint64_t flags) noexcept {
    return (flags & core::bit_cast<unsigned int>(kMakeBits)) == 0;
}

// The open number of a descriptor that a call of the kernel gave.
[[nodiscard]] core::Result<OpenNumber, Errno> number_of(std::uint64_t descriptor) noexcept {
    return OpenNumber::admit(core::wrapping_narrow<int>(descriptor));
}

// The open of the absolute path first with flags.
[[nodiscard]] core::Result<OpenNumber, Errno> open_path(char const* first, int flags) noexcept {
    return result_of_restarted([first, flags] {
               return raw_syscall(detail::ProcessPathDoorKey::make_<Syscall::openat>(), kAtCurrentDirectory, first,
                                  flags);
           })
        .and_then(number_of);
}

// The text of the path /dev/ptpN of number.
[[nodiscard]] AbsolutePathText<16> ptp_path_of(PtpDeviceNumber number) noexcept {
    // "/dev/ptp", at most three digits for a number of 255 or less, and the
    // zero at the end: 12 bytes, in a text of 16.
    AbsolutePathText<16> path{"/dev/ptp"};
    bool const is_built = path.append_decimal(core::widen<std::uint64_t>(number.raw())).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_built);
    return path;
}

}  // namespace

core::Result<OpenNumber, Errno> open_named(core::IO, core::Block, NamedFile file) noexcept {
    return open_path(core::detail::c_text_first_(path_of(file).c_text()), kReadOnly);
}

core::Result<OpenNumber, Errno> open_ptp_device(core::IO, core::Block, PtpDeviceNumber number) noexcept {
    AbsolutePathText<16> const path = ptp_path_of(number);
    return open_path(core::detail::c_text_first_(path.c_text().c_text()), kReadOnly);
}

core::Result<core::Unit, Errno> link_through_proc(core::IO, core::Block, OpenNumber file, OpenNumber directory,
                                                  EntryName name) noexcept {
    // The magic link of the descriptor names its file with no name.
    AbsolutePathText<32> source{"/proc/self/fd/"};
    bool const is_named =
        core::narrow<std::uint64_t>(file.raw()).is_some_and([&source](std::uint64_t const& open_number) {
            return source.append_decimal(open_number).is_ok();
        });
    if (!is_named) return core::err(Errno::enametoolong);
    char const* const path = core::detail::c_text_first_(source.c_text().c_text());
    char const* const entry = core::detail::c_text_first_(name.c_text());
    int const at = directory.raw();
    return unit_of(result_of_restarted([path, at, entry] {
        return raw_syscall(detail::ProcessPathDoorKey::make_<Syscall::linkat>(), kAtCurrentDirectory, path, at, entry,
                           kAtSymlinkFollow);
    }));
}

// The check of the flags ends the process in each build.  A contract check
// here would link the handler that a violation can throw from, and the
// sources of the base link no part of the C++ runtime.
core::Result<OpenNumber, Errno> detail::open_absolute_(ProcessPathKey, AbsoluteCText path, int flags) noexcept {
    CRUCIBLE_FATAL_INVARIANT(makes_no_file(core::bit_cast<unsigned int>(flags)));
    return open_path(core::detail::c_text_first_(path.c_text()), flags);
}

core::Result<OpenNumber, Errno> detail::open_absolute_how_(ProcessPathKey, AbsoluteCText path, OpenHow how) noexcept {
    CRUCIBLE_FATAL_INVARIANT(makes_no_file(how.flags));
    char const* const first = core::detail::c_text_first_(path.c_text());
    return result_of_restarted([first, &how] {
               return raw_syscall(detail::ProcessPathDoorKey::make_<Syscall::openat2>(), kAtCurrentDirectory, first,
                                  static_cast<void const*>(&how), sizeof how);
           })
        .and_then(number_of);
}

}  // namespace foundation::os
