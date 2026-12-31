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
    // The log of the commits does not read whole: a read error, or more than
    // MAX_LOG_BYTES.
    log_unreadable,
    // The log of the commits has no header of the framed log of
    // fixy/os/Fs.h and holds no whole record: a store that predates the
    // framed form of the log, or a file of another kind at its name.  The open
    // changes no byte.
    log_not_framed,
    // The log of the commits has the version of an earlier or a later build
    // (kFramedLogVersion of fixy/os/Fs.h), so this build reads no record of it.
    // The open reports the two versions on the standard error, log_version() of
    // the refusal gives the one of the log, and no byte changes.  No door reads
    // such a store: give the store a new root.
    log_of_another_version,
    // A record of the log of the commits fails a check, and no stop of
    // the host in its append can leave the bytes from it to the end of
    // the log.  A damaged header before a whole record is such a damage
    // too.  The open changes no byte, and open_past_damage goes on.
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
    // The log is not the one of the refusal that the caller of
    // open_past_damage gave: another file, another first damage, or no
    // damage.  Or a process that does not take the lock of the root changed the
    // log or its rights before the exchange of the two names.  The names did not
    // change.  When a new log stays at the second name, the door reports it on the
    // standard error.
    log_changed,
    // open_past_damage exchanged the two names, and the file that came out is not
    // the log that it read, or the look at that file failed.  A process that does
    // not take the lock of the root changed it, so it can hold a commit that no other
    // file holds, or have other rights.  log is the new log now, and the next open
    // passes.  Read the second file, which the door reports on the standard error,
    // before you open the store again.
    log_changed_in_exchange,
    // The log belongs to another user, and this process may not give the new log
    // that owner.  With another owner, the new log would lock that user out.  This
    // holds also for a log that a shared group may write.  So the owner of the log or
    // root runs the door.  The door reports the user on the standard error, and
    // changes nothing.
    log_of_another_user,
    // A file stands at each second name of this damage, such as the new logs of 64
    // calls that a stop ended.  Read the files log.damaged-* of the root, because
    // one of them can hold a commit that log does not hold.  Then move them away.
    log_names_taken,
    // open_past_damage could not write the new log under the second name,
    // or could not exchange the two names.  The damaged log keeps its name
    // and each byte, and the call can run again.  The door reports the errno on the
    // standard error, and the second name when it cannot remove its new log.
    log_not_set_aside,
    // open_past_damage put the new log at the name of the log and the
    // damaged log at the second name, which it reports on the standard
    // error, but the sync of the root failed.  The next open reads the new
    // log, and after a stop of the host it can read the damaged log again.
    log_exchange_not_synced,
    // The host refused memory of the open: for the bytes or the lines of the log, for
    // the names of the root, for a log that is set aside, or for HEAD.  The store loses
    // no commit, and a later open can work.  After Cipher::open_past_damage, the new
    // log can already be at the name of the log.  The next Cipher::open tells.
    no_memory,
};

}  // namespace crucible
