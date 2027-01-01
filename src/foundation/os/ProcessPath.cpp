// The door of the named files of the process and of each call that resolves a
// path from the root of the process (foundation/os/ProcessPath.h).  A named
// open is a call relative to the number of a host root, and the link through
// proc is a call relative to the number of a proc root.  The opens of a
// caller path, openat and openat2, are the only calls of the base that take
// the current directory as their directory.  Each one gives the kernel an
// absolute path, so the kernel never reads that directory.  The calls go
// through the raw primitive of foundation/os/Syscall.h, so this file includes
// no system header.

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
// directory of the process (AT_FDCWD).  Each open of a caller path gives an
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

// The open of first with flags relative to the directory at: the number of a
// root for a part, or the current directory for an absolute path.
[[nodiscard]] core::Result<OpenNumber, Errno> open_at(int at, char const* first, int flags) noexcept {
    return result_of_restarted([at, first, flags] {
               return raw_syscall(detail::ProcessPathDoorKey::make_<Syscall::openat>(), at, first, flags);
           })
        .and_then(number_of);
}

// The open of the part part beneath the host root root of roots for a read.
[[nodiscard]] core::Result<OpenNumber, Errno> open_part(RootSetRef const& roots, HostRoot root,
                                                        core::CText part) noexcept {
    CRUCIBLE_TRY(at, roots.number_of(slot_of(root)));
    return open_at(at.raw(), core::detail::c_text_first_(part), kReadOnly);
}

// The descriptor of the same open file as the one of number in the table of thread (files of
// another table).  The kernel sets the close on exec of both descriptors.
[[nodiscard]] core::Result<OpenNumber, Errno> copy_file_of_table(detail::TableOfThread thread,
                                                                 std::uint32_t number) noexcept {
    using Key = detail::ProcessPathDoorKey;
    bool const is_first = thread == detail::TableOfThread::first;
    std::uint64_t const named = is_first ? core::bit_cast<std::uint64_t>(raw_syscall(Key::make_<Syscall::getpid>()))
                                         : core::widen<std::uint64_t>(static_cast<std::uint32_t>(thread));
    CRUCIBLE_TRY(process,
                 result_of(raw_syscall(Key::make_<Syscall::pidfd_open>(), named, is_first ? 0 : kProcessIsOneThread)));
    core::Result<OpenNumber, Errno> const copied =
        result_of(raw_syscall(Key::make_<Syscall::pidfd_getfd>(), process, number, 0)).and_then(number_of);
    static_cast<void>(raw_syscall(Key::make_<Syscall::close>(), process));
    return copied;
}

// The part ptpN of number beneath the dev root.
[[nodiscard]] PathText<8> ptp_part_of(PtpDeviceNumber number) noexcept {
    // "ptp", at most three digits for a number of 255 or less, and the zero at
    // the end: 7 bytes, in a text of 8.
    PathText<8> part{};
    bool const is_built = part.append(core::TextView{"ptp"}).is_ok()
                       && part.append_decimal(core::widen<std::uint64_t>(number.raw())).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_built);
    return part;
}

}  // namespace

core::Result<OpenNumber, Errno> open_named(core::IO, core::Block, RootSetRef const& roots, NamedFile file) noexcept {
    return open_part(roots, root_of(file), part_of(file));
}

core::Result<OpenNumber, Errno> open_ptp_device(core::IO, core::Block, RootSetRef const& roots,
                                                PtpDeviceNumber number) noexcept {
    PathText<8> const part = ptp_part_of(number);
    return open_part(roots, HostRoot::dev, part.c_text());
}

core::Result<core::Unit, Errno> link_through_proc(core::IO, core::Block, OpenNumber proc, OpenNumber file,
                                                  OpenNumber directory, EntryName name) noexcept {
    // The magic link of the descriptor names its file with no name.
    PathText<24> source{};
    bool const is_named =
        source.append(core::TextView{"self/fd/"}).is_ok()
        && core::narrow<std::uint64_t>(file.raw()).is_some_and([&source](std::uint64_t const& open_number) {
               return source.append_decimal(open_number).is_ok();
           });
    if (!is_named) return core::err(Errno::enametoolong);
    char const* const path = core::detail::c_text_first_(source.c_text());
    char const* const entry = core::detail::c_text_first_(name.c_text());
    int const from = proc.raw();
    int const at = directory.raw();
    return unit_of(result_of_restarted([from, path, at, entry] {
        return raw_syscall(detail::ProcessPathDoorKey::make_<Syscall::linkat>(), from, path, at, entry,
                           kAtSymlinkFollow);
    }));
}

// The check of the flags ends the process in each build.  A contract check
// here would link the handler that a violation can throw from, and the
// sources of the base link no part of the C++ runtime.
core::Result<OpenNumber, Errno> detail::open_absolute_(ProcessPathKey, AbsoluteCText path, int flags) noexcept {
    CRUCIBLE_FATAL_INVARIANT(makes_no_file(core::bit_cast<unsigned int>(flags)));
    return open_at(kAtCurrentDirectory, core::detail::c_text_first_(path.c_text()), flags);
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

core::Result<OpenNumber, Errno> detail::open_file_of_table_(ProcessPathKey key, TableOfThread thread,
                                                            std::uint32_t number) noexcept {
    bool const is_first = thread == TableOfThread::first;
    core::Result<OpenNumber, Errno> copied = copy_file_of_table(thread, number);
    if (copied.is_ok()) return copied;
    // "/proc/self/task/", ten digits, "/fd/" and ten digits are 40 bytes.
    AbsolutePathText<48> path =
        is_first ? AbsolutePathText<48>{"/proc/self"} : AbsolutePathText<48>{"/proc/self/task/"};
    if (!is_first) CRUCIBLE_FATAL_INVARIANT(path.append_decimal(static_cast<std::uint32_t>(thread)).is_ok());
    CRUCIBLE_FATAL_INVARIANT(path.append(core::CText{"/fd/"}).is_ok() && path.append_decimal(number).is_ok());
    return open_absolute_(key, path.c_text(),
                          kOpenWriteOnly | kOpenAppend | kOpenCloseOnExec | kOpenNoControllingTerminal | kOpenNonBlock);
}

}  // namespace foundation::os
