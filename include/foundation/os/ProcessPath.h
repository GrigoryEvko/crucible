#pragma once

// The one door of each call that resolves a path from the root of the
// process: the open of a path, the open of a regular file only, and the link
// of a file with no name through /proc.  Each call takes an absolute path, so
// the kernel reads no current directory, and no other file of the base names
// the current directory (kAtCurrentDirectory is a constant of
// src/foundation/os/ProcessPath.cpp only).  The door reads no status of a
// file: the kernel record of a status is a type of <asm/stat.h>, whose one
// door is src/fixy/os/Fs.cpp, so a status reads an opened descriptor there.
//
//   open_named(io, block, file)          the open of a named file for a read
//   open_ptp_device(io, block, number)   the open of /dev/ptpN for a read
//   link_through_proc(io, block, file, directory, name)
//                                        the link of a file with no name to
//                                        name under directory, through the
//                                        link /proc/self/fd/N of file
//   detail::open_absolute_(key, path, flags)
//   detail::open_absolute_how_(key, path, how)
//                                        the opens of a path of a caller,
//                                        behind the key ProcessPathKey
//
// Named files
//   A named file is a fixed path, a root and a part beneath it: the own
//   pagemap and the own pid namespace beneath /proc, and the null device
//   beneath /dev.  Its effect is fixed, so each holder of the tags opens it.
//   /dev/ptpN and /proc/self/fd/N are paths of a root and a number, and their
//   doors build them.
//
// Caller paths
//   A path of a caller reaches the kernel only through a holder of
//   ProcessPathKey: the root door of fixy/os/Fs.h (RootOpenDoor), the file
//   reads of foundation/os/File.h (FileDoorKey of File.cpp) and the path
//   listing of foundation/os/Directory.h (DirectoryDoorKey of Directory.cpp).
//   So no holder of the IO and Block tags opens a path around the rights of
//   a root.  A new caller needs a change of the friends of the key, which is
//   its review.  An open of a caller path makes no file.  The key is the
//   authority of these forms, and they take no tag, because the file read
//   with no tag of foundation/os/File.h serves callers that hold no context,
//   such as the start-up hooks and the fatal path.  So they are floors of the
//   namespace detail, as that read is: each door of foundation::os that takes
//   a path takes the tags (the check file of foundation/os/File.h).
//
// Each call that a signal interrupts is issued again, and each other error
// returns.  The named forms take the tags IO and Block of
// foundation/core/IoTag.h from the caller, because a resolve of a path can
// park the caller on the disk.

#include <foundation/ByteSeal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/IoTag.h>
#include <foundation/os/EntryName.h>
#include <foundation/os/Errno.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/PathText.h>
#include <foundation/os/Syscall.h>

#include <cstdint>

namespace foundation::os {

// The root of a named file (named files).
enum class ProcessRoot : std::uint8_t {
    proc,
    dev,
};

// A fixed path of the process (named files).
enum class NamedFile : std::uint8_t {
    // /proc/self/pagemap, the page table of the process.
    own_pagemap,
    // /proc/self/ns/pid, the pid namespace of the process.
    own_pid_namespace,
    // /dev/null.
    null_device,
};

// The root of file.
[[nodiscard]] constexpr ProcessRoot root_of(NamedFile file) noexcept {
    return file == NamedFile::null_device ? ProcessRoot::dev : ProcessRoot::proc;
}

// The absolute path of file: its root and the part beneath it.
[[nodiscard]] constexpr AbsoluteCText path_of(NamedFile file) noexcept {
    switch (file) {
        case NamedFile::own_pagemap:
            return AbsoluteCText{"/proc/self/pagemap"};
        case NamedFile::own_pid_namespace:
            return AbsoluteCText{"/proc/self/ns/pid"};
        case NamedFile::null_device:
        default:
            return AbsoluteCText{"/dev/null"};
    }
}

// The number N of a clock /dev/ptpN.
using PtpDeviceNumber = core::Ranged<0, 255>;

// The door of the root door of fixy/os/Fs.h to the key.  fixy/os/Fs.h defines
// it, and FileDoor of that header is its one friend.  No object of the class
// exists.
class RootOpenDoor;

// The key of an open of a caller path (caller paths).  Only its friends make
// one: the three reviewed doors of caller paths.
class ProcessPathKey final {
    friend class detail::FileDoorKey;
    friend class detail::DirectoryDoorKey;
    friend class RootOpenDoor;

    constexpr ProcessPathKey() noexcept = default;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Opens file for a read, with O_CLOEXEC.  The open follows the link of the
// last part of the path, so the descriptor of own_pid_namespace is a
// descriptor of the namespace.
[[nodiscard]] core::Result<OpenNumber, Errno> open_named(core::IO io, core::Block block, NamedFile file) noexcept;

// Opens /dev/ptpN of number for a read, with O_CLOEXEC.
[[nodiscard]] core::Result<OpenNumber, Errno> open_ptp_device(core::IO io, core::Block block,
                                                              PtpDeviceNumber number) noexcept;

// Links the file with no name of file to name under directory, through the
// link /proc/self/fd/N of file with AT_SYMLINK_FOLLOW.  An entry at name
// gives eexist, so a link never replaces an entry.  name is one final name by
// its type.
[[nodiscard]] core::Result<core::Unit, Errno> link_through_proc(core::IO io, core::Block block, OpenNumber file,
                                                                OpenNumber directory, EntryName name) noexcept;

namespace detail {

// Opens the caller path path with flags (caller paths).  flags makes no file:
// the caller gives no O_CREAT and no O_TMPFILE.
[[nodiscard]] core::Result<OpenNumber, Errno> open_absolute_(ProcessPathKey key, AbsoluteCText path,
                                                             int flags) noexcept;

// Opens the caller path path with how, for openat2 (caller paths).  how makes
// no file.
[[nodiscard]] core::Result<OpenNumber, Errno> open_absolute_how_(ProcessPathKey key, AbsoluteCText path,
                                                                 OpenHow how) noexcept;

}  // namespace detail

}  // namespace foundation::os
