#pragma once

// The reason that the open of a store gives no store (Cipher::open of
// crucible/Cipher.h).  A header that keeps the reason and no store, such as
// crucible/Vigil.h, includes this header and not the store.

#include <cstdint>

namespace crucible {

// The reason that open gives no store: the error of the slot of the root
// in its set.  A root is configuration that an operator gives, so a wrong
// root can occur, and the caller reports the reason.
enum class StoreOpenError : std::uint8_t {
    // A part of the root does not exist, and the mint of the set did not
    // make it: the plan holds the root with add and not with add_made.
    missing,
    // A part of the root is no directory or is a link, or the root itself
    // is a link.
    not_a_directory,
    // The process may not make or open a part of the root.
    no_permission,
    // The make or the open of a part fails for another reason.
    open_failed,
    // The log of the commits does not read whole: a read error, no
    // memory of the host for it, or more than MAX_LOG_BYTES.
    log_unreadable,
    // The log of the commits has no header of the framed log of
    // fixy/os/Fs.h: a store that predates the framed form of the log, or
    // a file of another kind at its name.  The open changes no byte.
    log_not_framed,
    // A record of the log of the commits fails a check, and no stop of
    // the host in its append can leave the bytes from it to the end of
    // the log.  The open changes no byte.
    log_damaged,
    // A failed sync of the log in this process poisoned its file.  Linux
    // marks the pages of a failed writeback clean, so the open could
    // read a record as whole while its bytes are not on the disk.
    log_poisoned,
    // The proc root of the set did not open, so the store has no proc
    // root for the link of a durable file that the kernel refuses by its
    // descriptor.
    no_proc_root,
    // Another store holds the root, in another process or in this one.  The open
    // does not wait for its end, so a caller can open again after it.
    store_in_use,
    // The root is on a file system that other machines can share, or that
    // the base does not know (is_local_file_system of
    // fixy/os/DirectoryLock.h), and the caller did not state one machine and one
    // mount.
    root_not_local,
    // The lock of the root fails for another reason, such as a file system
    // that gives no lock.  The open reports the errno on the standard error.
    root_not_lockable,
};

}  // namespace crucible
