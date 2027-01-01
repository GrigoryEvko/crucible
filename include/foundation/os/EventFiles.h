#pragma once

// The sleep of one thread on some files of the kernel that tell of events.
//
//   EventFiles files{};             watches no file
//   files.start(io, block)          gives the calling thread a table of descriptors of its own
//   files.watch(io, block, path)    opens a file, and the later sleeps watch it
//   files.sleep(block, nanoseconds, places)
//                                   sleeps up to that time, to an event of a file at one of these
//                                   places, or to a wake
//   files.waker()                   the numbers with which another thread wakes this one
//   wake_event_sleeper(io, block, waker)
//                                   ends the sleep of that thread, or its next one
//
// Event
//   Some files of the kernel tell EPOLLPRI when their text changed since the last read through the
//   same descriptor.  Such a file is memory.events.local of a cgroup, which counts each time that the use
//   of memory hits the limit of the level.  watch reads the file one time, and sleep reads it again before
//   it gives the event.  So a change that comes after that read is the next event.
//   The kernel keeps the set of the files between two sleeps (epoll), so a sleep that ends at its time costs
//   one system call.  A sleep with other places than the one before it changes the set first.
//   The kernel tells no removal of a file to a set that holds it.  Such a file tells no event any more, and it
//   leaves the watch when a later sleep adds it to the set again.
//
// Table of descriptors
//   A thread that keeps a file open shares its number with the process.  The program can close each number,
//   as some libraries for daemons do, and then it opens a file of its own with that number.  So start asks
//   the kernel for a table of the calling thread alone (close_range with the flag to unshare) and closes
//   each number in it.  The files of the program stay open in its own table.
//     - The program can neither close nor reuse a file of this thread, and /proc/self/fd does not show it.
//       A walk of /proc/self/task/TID/fd finds the two ends of a pipe there, the set and the watched files.
//     - The thread keeps no file of the program open.  So a reader of a pipe gets the end of the stream when
//       the program closes its end, as it does without this thread.
//     - A fork gives the child a copy of the table of the thread that forks, so no child gets a file of this
//       thread, unless this thread forks.  The files close at an exec.
//     - The limit of the open files of a process bounds the numbers of each table.  So a program with no free
//       number does not stop this thread, and this thread takes no number of the program.
//   The thread has no standard output and no standard error.  The report sink then takes the stream out of
//   the table of the program (src/foundation/os/ReportSink.cpp).
//   Each later open and close of the thread is in its own table, also a read of read_file
//   (foundation/os/File.h).  The base keeps a generation for each number of the table of the program
//   (fixy/os/Fd.h), so this thread must own no Handle.  For the same reason a build with ThreadSanitizer,
//   which keeps a state for each number, gives no table: start gives eopnotsupp there.
//
// Copies of the program
//   The kernel copies the files of the program below the number 64 into the table of the thread, and start
//   closes these copies.  For most files, that is the same as a dup and a close of the program.  But some file
//   systems act at the close of each copy by a thread of the process, and also at the end of a thread that
//   holds one.  A message queue ends the request for a notice (mq_notify).  NFS, SMB, Lustre and FUSE write
//   their data, and they can give an error to that close which the program then never sees.  So start asks for
//   the file system of each of these numbers first (is_copy_harmless).  With one file of another kind, it gives
//   ebusy, and the thread keeps the table of the process.
//   Another thread can open such a file between the question and the copy.  Then start leaves that copy open and
//   gives ebusy too.  The copy lasts to the end of the thread.
//   An overlay counts as harmless, although it gives a close to the file of its layer.  NFS and SMB cannot hold
//   the layer that takes the writes, and a layer that takes none has nothing to write.  An upper layer of FUSE
//   still gets the close of the copy.
//   The question to a file of NFS or of FUSE waits for its server, as each call of the program on that file does.
//
// Wake
//   The waker names the thread and the write end of a pipe in its table.  Another thread takes that end out of
//   the table (files of another table of foundation/os/ProcessPath.h), writes one byte and closes it.  The byte
//   stays until the next sleep.  A host can refuse both ways to that end, for example a kernel before 6.9 after
//   the process changed its user.  So a caller gives each sleep an end.
//
// Owner
//   One thread starts, uses and ends the object.  The waker is a plain value that each thread can use while
//   the sleeping thread lives.
//
// The door takes the tags IO and Block of foundation/core/IoTag.h, as the file door does.  The door file is
// src/foundation/os/EventFiles.cpp.

#include <foundation/Pinned.h>
#include <foundation/core/Array.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/IoTag.h>
#include <foundation/core/Index.h>
#include <foundation/os/Errno.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// The words of the calls.  test/foundation/test_os_event_files.cpp compares them with the headers of the
// kernel, which the rule table keeps out of the doors.
// The flag of close_range that gives the calling thread a table of its own (CLOSE_RANGE_UNSHARE).
inline constexpr std::uint32_t kCloseRangeUnshare = 2;
// The events of a file: bytes to read (EPOLLIN), and a change of an event file (EPOLLPRI).
inline constexpr std::uint32_t kEventBytes = 1;
inline constexpr std::uint32_t kEventChange = 2;
// The changes of the set: a file more (EPOLL_CTL_ADD), and a file less (EPOLL_CTL_DEL).
inline constexpr std::int32_t kSetAdd = 1;
inline constexpr std::int32_t kSetRemove = 2;
// The flag of a set that closes at an exec (EPOLL_CLOEXEC).
inline constexpr std::int32_t kSetCloseOnExec = 02000000;

// One event of the set, in the layout of struct epoll_event.  The kernel gives the word of the caller back
// with each event, and mark is its lower half.
struct KernelEventRecord final {
    std::uint32_t events = 0;
#if !defined(__x86_64__)
    // Only on x86_64 the word of the caller follows the events with no padding.
    std::uint32_t padding = 0;
#endif
    std::uint32_t mark = 0;
    std::uint32_t upper_half = 0;
};

// True for a file system whose files do nothing at the close of a copy (the copies of the program).  Each other
// type gives false, also one that this list does not know.
[[nodiscard]] constexpr bool is_copy_harmless(FileSystemType type) noexcept {
    switch (type) {
        case FileSystemType::hugetlbfs:
        case FileSystemType::tmpfs:
        case FileSystemType::xfs:
        case FileSystemType::ext4:
        case FileSystemType::btrfs:
        case FileSystemType::f2fs:
        case FileSystemType::overlay:
        case FileSystemType::zfs:
        case FileSystemType::pipes:
        case FileSystemType::sockets:
        case FileSystemType::anonymous:
        case FileSystemType::terminals:
        case FileSystemType::proc:
        case FileSystemType::sysfs:
        case FileSystemType::cgroup2:
            return true;
        default:
            return false;
    }
}

// The most files that one thread watches.
inline constexpr std::size_t kMostEventFiles = 8;

// The place of a watched file, in the order of the calls of watch.
using EventPlace = core::Index<kMostEventFiles>;

// The places of some watched files.
using EventPlaces = core::BitSet<kMostEventFiles>;

// The numbers of a sleeping thread for a wake.  A waker with the thread zero wakes nobody.
struct EventWaker final {
    std::uint32_t thread = 0;
    std::uint32_t descriptor = 0;

    [[nodiscard]] friend constexpr bool operator==(EventWaker, EventWaker) noexcept = default;
};

// How a sleep ended.
enum class EventSleepEnd : std::uint8_t {
    time_over,
    // Another thread woke the sleeper, or a watched file went away and leaves the watch.
    woken,
    event,
    // The kernel refuses the call, because of a filter of the program for example.  No time went by, and each later
    // sleep ends in the same way, so the caller has to sleep in another way.
    refused,
};

struct EventSleep final {
    // The file of the event.  When more than one has one, the next sleep ends at once with the next one.
    EventPlace place{core::StaticIndex<0>{}};
    EventSleepEnd end = EventSleepEnd::time_over;
};

class EventFiles final : public ::foundation::Pinned<EventFiles> {
public:
    constexpr EventFiles() noexcept = default;
    ~EventFiles() noexcept;

    // Takes a table of descriptors for the calling thread and closes each number in it.  Without a success,
    // the thread shares the table of the process as before, or it has a table of its own with no file or with
    // some copies, and this object watches nothing.  A file of the program that feels the close of a copy gives
    // ebusy (the copies of the program).  Complexity: two questions for each number below 64.
    [[nodiscard]] core::Result<core::Unit, Errno> start(core::IO io, core::Block block) noexcept;

    // Opens the file at path, reads it one time and adds it to the set.  An object that did not start gives
    // ebadf, a file past kMostEventFiles gives emfile, and a file that tells no events gives eperm.
    // Complexity: O(1).
    [[nodiscard]] core::Result<EventPlace, Errno> watch(core::IO io, core::Block block, AbsoluteCText path) noexcept;

    // Sleeps until the time is over, a wake or an event.  The time counts in milliseconds and rounds up.  A signal ends the
    // sleep too, as the time does.  Complexity: O(1) beside the sleep.
    [[nodiscard]] EventSleep sleep(core::Block block, std::uint64_t nanoseconds, EventPlaces const& places) noexcept;

    [[nodiscard]] bool has_started() const noexcept { return wake_read_ != kNoDescriptor; }
    [[nodiscard]] EventWaker waker() const noexcept { return waker_; }

private:
    static constexpr std::int32_t kNoDescriptor = -1;

    [[nodiscard]] core::Result<core::Unit, Errno> add_to_set_(EventPlace place) noexcept;
    void change_set_(EventPlaces const& places) noexcept;

    // The numbers of the watched files, of which the places of open_ have one.
    core::FixedArray<std::int32_t, kMostEventFiles> files_{};
    // The places with an open file, and the ones whose file is in the set of the kernel.
    EventPlaces open_{};
    EventPlaces in_set_{};
    EventWaker waker_{};
    std::int32_t wake_read_ = kNoDescriptor;
    std::uint32_t count_ = 0;
};

namespace detail {

// The wake with no tag, for the end of the memory helper, whose caller can own no IO.
[[nodiscard]] core::Result<core::Unit, Errno> wake_event_sleeper_(EventWaker waker) noexcept;

}  // namespace detail

// Ends the present sleep of the thread of the waker, or its next one.  Only while that thread lives: the kernel
// can give its number to another thread later, and the byte then goes into a file of the program.  The error is
// the one of the open or of the write.  Complexity: at most seven system calls.
[[nodiscard]] inline core::Result<core::Unit, Errno> wake_event_sleeper(core::IO, core::Block,
                                                                        EventWaker waker) noexcept {
    return detail::wake_event_sleeper_(waker);
}

}  // namespace foundation::os
