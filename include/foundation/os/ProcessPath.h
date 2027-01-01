#pragma once

// The one door of the named files of the process, beneath the host roots of
// a root set (foundation/os/RootSet.h), and of each call that resolves a path
// from the root of the process.  No named open names the current directory:
// each one opens a part beneath the number of a root.  The opens of a caller
// path take an absolute path, and only this door names the current directory
// for them (kAtCurrentDirectory is a constant of
// src/foundation/os/ProcessPath.cpp only).  The door reads no status of a
// file: the kernel record of a status is a type of <asm/stat.h>, whose one
// door is src/fixy/os/Fs.cpp, so a status reads an opened descriptor there.
//
//   open_named(io, block, roots, file)   the open of a named file for a read
//   open_ptp_device(io, block, roots, number)
//                                        the open of ptpN beneath the dev
//                                        root for a read
//   link_through_proc(io, block, proc, file, directory, name)
//                                        the link of a file with no name to
//                                        name under directory, through the
//                                        link self/fd/N of file beneath a
//                                        proc root
//   detail::open_absolute_(key, path, flags)
//   detail::open_absolute_how_(key, path, how)
//                                        the opens of a path of a caller,
//                                        behind the key ProcessPathKey
//   detail::open_file_of_table_(key, thread, number)
//                                        a file of the table of another thread
//                                        of the process, behind the same key
//
// Named files
//   A named file is a host root and a fixed part beneath it: the own pagemap
//   and the own pid namespace beneath proc, and the null device beneath dev.
//   Its effect is fixed, so each holder of the tags and of a borrow of a set
//   opens it.  ptpN is a part of a root and a number, and its door builds it.
//   An open of a part is a plain openat relative to the number of its root.
//   The parts are literals of the base, so no part leaves its root.  A
//   resolve beneath the root (RESOLVE_BENEATH) would also refuse each magic
//   link, and self/ns/pid is a magic link.  A host root whose open failed
//   gives the error of its open.
//
// Caller paths
//   A path of a caller reaches the kernel only through a holder of
//   ProcessPathKey: the root door of fixy/os/Fs.h (RootOpenDoor), the file
//   reads of foundation/os/File.h (FileDoorKey of File.cpp), the path
//   listing of foundation/os/Directory.h (DirectoryDoorKey of Directory.cpp),
//   the event files of foundation/os/EventFiles.h (EventFilesKey of
//   EventFiles.cpp) and the report sink, which opens only a stream of the
//   process (ReportSinkKey of ReportSink.cpp).
//   So no holder of the IO and Block tags opens a path around the rights of
//   a root.  A new caller needs a change of the friends of the key, which is
//   its review.  An open of a caller path makes no file.  The key is the
//   authority of these forms, and they take no tag, because the file read
//   with no tag of foundation/os/File.h serves callers that hold no context,
//   such as the start-up hooks and the fatal path.  So they are floors of the
//   namespace detail, as that read is: each door of foundation::os that takes
//   a path takes the tags (the check file of foundation/os/File.h).
//
// Files of another table
//   A thread can have a table of descriptors of its own (foundation/os/EventFiles.h).
//   The kernel gives it a descriptor of the same open file as the one of the other
//   table (pidfd_getfd), and it asks for no right, because both threads belong to one
//   process.  So that way also serves a socket, and a process that changed its user.
//   The filter of a container often refuses the call, and a kernel before 6.9 names no
//   thread but the first one.  Then the door opens the magic link of the number under
//   /proc.  That open gives enxio for a socket and eacces after a change of the user,
//   and it needs /proc.  It makes a new open file, whose writes go to the end.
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
#include <foundation/os/RootSet.h>
#include <foundation/os/Syscall.h>

#include <cstdint>

namespace foundation::os {

// A fixed file of the process beneath a host root (named files).
enum class NamedFile : std::uint8_t {
    // self/pagemap beneath proc, the page table of the process.
    own_pagemap,
    // self/ns/pid beneath proc, the pid namespace of the process.
    own_pid_namespace,
    // null beneath dev.
    null_device,
};

// The host root of file.
[[nodiscard]] constexpr HostRoot root_of(NamedFile file) noexcept {
    return file == NamedFile::null_device ? HostRoot::dev : HostRoot::proc;
}

// The part of file beneath its host root.
[[nodiscard]] constexpr core::CText part_of(NamedFile file) noexcept {
    switch (file) {
        case NamedFile::own_pagemap:
            return core::CText{"self/pagemap"};
        case NamedFile::own_pid_namespace:
            return core::CText{"self/ns/pid"};
        case NamedFile::null_device:
        default:
            return core::CText{"null"};
    }
}

// The number N of a clock /dev/ptpN.
using PtpDeviceNumber = core::Ranged<0, 255>;

// The door of the root door of fixy/os/Fs.h to the key.  fixy/os/Fs.h defines
// it, and FileDoor of that header is its one friend.  No object of the class
// exists.
class RootOpenDoor;

// The key of an open of a caller path (caller paths).  Only its friends make
// one: the five reviewed doors of caller paths.
class ProcessPathKey final {
    friend class detail::FileDoorKey;
    friend class detail::DirectoryDoorKey;
    friend class detail::EventFilesKey;
    friend class detail::ReportSinkKey;
    friend class RootOpenDoor;

    constexpr ProcessPathKey() noexcept = default;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Opens file beneath its host root of roots for a read, with O_CLOEXEC.  The
// open follows the link of the last part, so the descriptor of
// own_pid_namespace is a descriptor of the namespace.
[[nodiscard]] core::Result<OpenNumber, Errno> open_named(core::IO io, core::Block block, RootSetRef const& roots,
                                                         NamedFile file) noexcept;

// Opens ptpN of number beneath the dev root of roots for a read, with
// O_CLOEXEC.
[[nodiscard]] core::Result<OpenNumber, Errno> open_ptp_device(core::IO io, core::Block block, RootSetRef const& roots,
                                                              PtpDeviceNumber number) noexcept;

// Links the file with no name of file to name under directory, through the
// link self/fd/N of file beneath proc, with AT_SYMLINK_FOLLOW.  proc is the
// number of a proc root, such as a duplicate of the proc root of a set, and
// the caller holds it open for the call.  The part is a literal of the base
// and a number, so it does not leave proc.  An entry at name gives eexist, so
// a link never replaces an entry.  name is one final name by its type.
[[nodiscard]] core::Result<core::Unit, Errno> link_through_proc(core::IO io, core::Block block, OpenNumber proc,
                                                                OpenNumber file, OpenNumber directory,
                                                                EntryName name) noexcept;

namespace detail {

// Opens the caller path path with flags (caller paths).  flags makes no file:
// the caller gives no O_CREAT and no O_TMPFILE.
[[nodiscard]] core::Result<OpenNumber, Errno> open_absolute_(ProcessPathKey key, AbsoluteCText path,
                                                             int flags) noexcept;

// Opens the caller path path with how, for openat2 (caller paths).  how makes
// no file.
[[nodiscard]] core::Result<OpenNumber, Errno> open_absolute_how_(ProcessPathKey key, AbsoluteCText path,
                                                                 OpenHow how) noexcept;

// The thread whose table of descriptors a call reads.  The number zero names the
// first thread of the process, which has the table of the program.
enum class TableOfThread : std::uint32_t {
    first = 0,
};

// Gives the calling thread a descriptor of the file that number names in the table
// of thread, for writes (files of another table).  The caller closes it.  The error is
// the one of the open.  Complexity: at most five system calls.
[[nodiscard]] core::Result<OpenNumber, Errno> open_file_of_table_(ProcessPathKey key, TableOfThread thread,
                                                                  std::uint32_t number) noexcept;

}  // namespace detail

}  // namespace foundation::os
