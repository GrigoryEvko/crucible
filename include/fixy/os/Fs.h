#pragma once

// The file syscalls: open, the two syncs, the atomic commit, and the
// directory descriptor that flushes an entry.  The removal of a tree under a
// directory, the owner of a temporary directory that removes its tree at its
// end, and the sweep of the temporary trees of ended processes.  The durable
// replace of a file through a temporary file, a sync and a rename.
//
// An atom pack says how a file is opened — its mode, its flags, and the
// durability and commit it is opened for — and the pack is read twice.
// Once for the O_* word the syscall takes, and once for the effect row
// the calling context has to admit.
//
// The door file src/fixy/os/Fs.cpp holds the system calls, and it issues
// them with the raw primitive of foundation/os/Syscall.h.  The templates
// of this header read the atom packs at compile time and call the door.
//
// Design notes:
//
//  1. The atoms fixy::atom::fs::{mode, with_flag, durable, atomic_write}
//     carry the axis and the row.  The context gate reads the row off
//     the pack and does not name IO and Block by hand.  A check in the
//     check file of this header pins the derived row to IO and Block.
//
//  2. A tag exists only when it reaches an operation that works.  A mode
//     that the open gate refuses, a flag that nothing reads, a sync that
//     fails with EINVAL or a commit that fails with ENOSYS has no tag.
//
//  3. The open modes and the flags are closed tables, and the sync and
//     atomicity tags are closed lists.  A tag with no row has no bits, so
//     a read of its bits is a compile error and not O_RDONLY or zero.
//     The known-tag concepts that the gates read are the tables, and
//     walks over the fixy::fs namespaces check that each declared tag has
//     a row.
//
//  4. A file and a directory are Handles of fixy/os/Handle.h, with the
//     rights of their open in the type.  The Handle has a private
//     constructor, and FileDoor here makes each open of a path.  The members
//     of the door are private, and its friends are the gated mints that use
//     it.  So a file or a directory that is owned is a descriptor that the
//     kernel handed out to a gated mint.  A call takes the borrow of a
//     handle, and asks for the rights of its work in its constraint.  A file
//     is a regular file: an open of a path that names a directory, a device,
//     a FIFO or a socket gives eftype, or the error of the kernel.  A
//     character device has its own kind and its own mints.
//
//  5. open_directory takes a context and a sanitized path, so the path
//     discipline and the effect row reach it as they reach each other
//     call in the family.
//
//  6. The two durable mints carry a requires-clause of their own and do
//     not rely on the one inside mint_file.  A constraint failure a
//     layer down is a hard error at the call site.

#include <fixy/os/Path.h>
#include <fixy/Qtt.h>
#include <fixy/atoms/Os.h>
#include <fixy/os/AtomPack.h>
#include <fixy/os/Environment.h>
#include <fixy/os/Fd.h>
#include <fixy/os/Handle.h>
#include <fixy/os/Process.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Grow.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::fs {

namespace eff = ::foundation::effects;

// The O_* word of each open mode and the O_* bits of each flag, with the
// values of foundation/os/OpenFlags.h.  A tag reaches the open call only
// through a row of these tables, and fixy/os/AtomPack.h says why a table
// is closed.  O_RDONLY is zero, so a map that answers zero for an unknown
// mode opens it for reading.  A class template map also takes a
// specialization for a class of the caller, and that class can add
// O_TRUNC to an open whose mode is ReadOnly.
inline constexpr ::fixy::atom_pack::tag_row<int> open_mode_table[] = {
    {^^open_mode::ReadOnly, ::foundation::os::kOpenReadOnly},
    {^^open_mode::WriteCreate, ::foundation::os::kOpenWriteOnly | ::foundation::os::kOpenCreate},
    {^^open_mode::WriteAppend,
     ::foundation::os::kOpenWriteOnly | ::foundation::os::kOpenCreate | ::foundation::os::kOpenAppend},
    {^^open_mode::WriteTruncate,
     ::foundation::os::kOpenWriteOnly | ::foundation::os::kOpenCreate | ::foundation::os::kOpenTruncate},
    {^^open_mode::ReadWrite, ::foundation::os::kOpenReadWrite | ::foundation::os::kOpenCreate},
    {^^open_mode::WriteExclusive,
     ::foundation::os::kOpenWriteOnly | ::foundation::os::kOpenCreate | ::foundation::os::kOpenExclusive},
};

// The rights of the file of each open mode (the rights of fixy/os/Handle.h).
// A map reads its file, so only a mode that reads gives the map right.  An
// open for an append writes each byte at the end of the file, so it gives no
// seek right.
inline constexpr ::fixy::atom_pack::tag_row<::fixy::os::RightSet> open_mode_rights_table[] = {
    {^^open_mode::ReadOnly,
     ::fixy::os::RightSet::read | ::fixy::os::RightSet::seek | ::fixy::os::RightSet::sync | ::fixy::os::RightSet::map},
    {^^open_mode::WriteCreate, ::fixy::os::RightSet::write | ::fixy::os::RightSet::seek | ::fixy::os::RightSet::sync},
    {^^open_mode::WriteAppend, ::fixy::os::RightSet::write | ::fixy::os::RightSet::sync},
    {^^open_mode::WriteTruncate, ::fixy::os::RightSet::write | ::fixy::os::RightSet::seek | ::fixy::os::RightSet::sync},
    {^^open_mode::ReadWrite, ::fixy::os::RightSet::read | ::fixy::os::RightSet::write | ::fixy::os::RightSet::seek
                                 | ::fixy::os::RightSet::sync | ::fixy::os::RightSet::map},
    {^^open_mode::WriteExclusive,
     ::fixy::os::RightSet::write | ::fixy::os::RightSet::seek | ::fixy::os::RightSet::sync},
};

// The rights of a file with no name, which the door opens for reading and
// writing (the temporary file below).
inline constexpr ::fixy::os::RightSet temporary_file_rights = ::fixy::os::RightSet::read | ::fixy::os::RightSet::write
                                                            | ::fixy::os::RightSet::seek | ::fixy::os::RightSet::sync
                                                            | ::fixy::os::RightSet::map;

// The rights of a directory: a lookup of a path beneath it, a create and a
// remove of an entry, and the sync that flushes its entries.
inline constexpr ::fixy::os::RightSet directory_rights = ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::create
                                                       | ::fixy::os::RightSet::remove | ::fixy::os::RightSet::sync;

// The handle of a directory.
using DirectoryHandle = ::fixy::os::Handle<::fixy::os::kind::Directory, directory_rights>;

// The handle of a file with no name.
using TemporaryFile = ::fixy::os::Handle<::fixy::os::kind::File, temporary_file_rights>;

// The rights of sealed memory: a shared map, which reads and writes it.
inline constexpr ::fixy::os::RightSet sealed_memory_rights =
    ::fixy::os::RightSet::read | ::fixy::os::RightSet::write | ::fixy::os::RightSet::map;

// The handle of sealed memory (the sealed memory below).
using SealedMemory = ::fixy::os::Handle<::fixy::os::kind::SealedMemory, sealed_memory_rights>;

// What the open of a character device permits (the character device below).
enum class DeviceAccess : std::uint8_t {
    read_only,
    write_only,
    read_write,
};

namespace detail {

// The open flags and the rights of one access of a character device.
struct DeviceAccessRow final {
    int flags = 0;
    ::fixy::os::RightSet rights = ::fixy::os::RightSet::none;
};

// The row of each access.  An access that the enumeration does not name reads
// past the end, so it does not compile.
inline constexpr DeviceAccessRow device_access_table[] = {
    {::foundation::os::kOpenReadOnly, ::fixy::os::RightSet::read},
    {::foundation::os::kOpenWriteOnly, ::fixy::os::RightSet::write},
    {::foundation::os::kOpenReadWrite, ::fixy::os::RightSet::read | ::fixy::os::RightSet::write},
};

}  // namespace detail

// The rights of a character device of an access.  A device holds no right of a
// map, of a seek or of a sync, so no door of a file takes it.
[[nodiscard]] consteval ::fixy::os::RightSet device_rights(DeviceAccess access) noexcept {
    return detail::device_access_table[std::to_underlying(access)].rights;
}

// The handle of a character device of the access Access, and its borrow.
template <DeviceAccess Access>
using CharacterDevice = ::fixy::os::Handle<::fixy::os::kind::CharacterDevice, device_rights(Access)>;

template <::fixy::os::RightSet Rights>
using CharacterDeviceRef = ::fixy::os::HandleRef<::fixy::os::kind::CharacterDevice, Rights>;

inline constexpr ::fixy::atom_pack::tag_row<int> flag_table[] = {
    {^^flag::CloseOnExec, ::foundation::os::kOpenCloseOnExec}, {^^flag::NoFollow, ::foundation::os::kOpenNoFollow},
    {^^flag::DataSync, ::foundation::os::kOpenDataSync},       {^^flag::FullSync, ::foundation::os::kOpenFullSync},
    {^^flag::Direct, ::foundation::os::kOpenDirect},
};

// The sync and atomicity tags have no bits, so each is a closed list.
inline constexpr std::meta::info sync_op_tags[] = {^^sync_op::None, ^^sync_op::Fdatasync, ^^sync_op::Fsync,
                                                   ^^sync_op::FsyncParentDir};

inline constexpr std::meta::info atomicity_tags[] = {^^atomicity::None, ^^atomicity::Rename,
                                                     ^^atomicity::RenameAt2NoReplace};

// A tag is known when its table or its list names it.  The walks at the
// foot of this header read the fixy::fs namespaces and fail if a declared
// tag has no row.
template <typename Mode>
concept MappedOpenMode = ::fixy::atom_pack::has_row(open_mode_table, ^^Mode);

template <typename Flag>
concept MappedFlag = ::fixy::atom_pack::has_row(flag_table, ^^Flag);

template <typename SyncOp>
concept KnownSyncOp = ::fixy::atom_pack::names_tag(sync_op_tags, ^^SyncOp);

template <typename Atomicity>
concept KnownAtomicity = ::fixy::atom_pack::names_tag(atomicity_tags, ^^Atomicity);

// The bits of a tag that has a row.  Each lookup is a function and not a
// variable template, because a caller can specialize a variable template
// for one tag and give it bits of its own.  A function over a reflection
// takes no specialization.
[[nodiscard]] consteval int open_mode_flags_of(std::meta::info mode_tag) noexcept {
    return ::fixy::atom_pack::value_for(open_mode_table, mode_tag);
}

[[nodiscard]] consteval int flag_bits_of(std::meta::info flag_tag) noexcept {
    return ::fixy::atom_pack::value_for(flag_table, flag_tag);
}

namespace detail {

// The file calls of the door file src/fixy/os/Fs.cpp.  Each call takes a
// descriptor or a path that a zero ends, and it gives the error of the
// kernel in its Result.  A call that a signal interrupts starts again, and
// each other error returns.  A descriptor is an open number (the open number
// of foundation/os/Errno.h): the door of a call reads the number of its borrow
// one time (HandleDoor::number_of of fixy/os/Handle.h), and the borrow of a
// closed handle gives EBADF there with no system call.  The directory is the
// descriptor of a directory, and a call reads path relative to it, or
// relative to the current directory for kAtCurrentDirectory.

// Flushes the data of descriptor, with the metadata that a read of the data
// needs (fdatasync).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync_data_(::foundation::os::OpenNumber descriptor) noexcept;

// Flushes the data and all the metadata of descriptor (fsync).  On a
// descriptor of a directory, the flush writes the entries of the directory.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync_all_(::foundation::os::OpenNumber descriptor) noexcept;

// Renames from to to under directory, and replaces a file at to (renameat).
// The kernel reads an absolute path and a ".." part with no limit, so only
// commit_atomic, which takes the current directory and full paths, calls
// this and the rename below.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
rename_replacing_at_(int directory, char const* from, char const* to) noexcept;

// Renames from to to under directory, and gives eexist when a file is at to
// (renameat2 with RENAME_NOREPLACE).  A file system with no such rename gives
// einval, and a kernel older than renameat2 gives enosys.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
rename_no_replace_at_(int directory, char const* from, char const* to) noexcept;

// Opens path beneath directory with the open flags of
// foundation/os/OpenFlags.h, and gives the descriptor (openat2 with
// RESOLVE_BENEATH and RESOLVE_NO_MAGICLINKS).  A path that leaves the
// directory gives exdev, and a magic link of procfs gives eloop.  The door
// gives mode to the kernel only when flags holds kOpenCreate.  It tries again
// after eagain, as open_beneath_steps_ tells.  FileDoor is the one caller
// that keeps the descriptor.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
open_beneath_(int directory, char const* path, int flags, std::uint32_t mode) noexcept;

// The count of the tries of an open beneath a directory.  The kernel gives
// eagain for RESOLVE_BENEATH when a rename or a mount on the host races the
// lookup of a ".." part.  A path with no ".." part gets no eagain.
inline constexpr std::size_t kBeneathTries = 32;

// Opens with step until a step gives a descriptor or an error other than
// eintr and eagain: step() gives the descriptor or the error of the kernel.
// A step that a signal interrupts runs again with no bound, as each call of
// the door file does.  A step that gives eagain runs again, and the open gives
// eagain after kBeneathTries steps that gave it.  Complexity: at most
// kBeneathTries steps, and one more step for each signal.
template <class Step>
[[nodiscard]] constexpr ::foundation::core::Result<int, ::foundation::os::Errno>
open_beneath_steps_(Step step) noexcept {
    std::size_t raced = 0;
    bool is_open = false;
    bool has_failed = false;
    int descriptor = -1;
    ::foundation::os::Errno failure = ::foundation::os::Errno::eagain;
    while (!is_open && !has_failed) {
        step().match(
            [&](std::uint64_t opened) {
                descriptor = static_cast<int>(opened);
                is_open = true;
            },
            [&](::foundation::os::Errno error) {
                if (error == ::foundation::os::Errno::eagain) {
                    raced += 1;
                    has_failed = raced == kBeneathTries;
                } else if (error != ::foundation::os::Errno::eintr) {
                    failure = error;
                    has_failed = true;
                }
            });
    }
    if (has_failed) {
        return ::foundation::core::err(failure);
    }
    return descriptor;
}

// True when path names an entry under directory, and false when no entry has
// the name (newfstatat with kAtSymlinkNoFollow).  A symbolic link is an
// entry, and the call does not follow it.  The kernel reads an absolute path
// and a ".." part with no limit, so only has_entry, which takes the current
// directory and a full path, calls this.
[[nodiscard]] ::foundation::core::Result<bool, ::foundation::os::Errno> has_entry_at_(int directory,
                                                                                      char const* path) noexcept;

// Final name
//   unlinkat, mkdirat and renameat take no resolve flags.  So the door of
//   each of them opens the directory part of its path beneath the directory
//   (open_beneath_, with O_PATH), and it gives the call one final name under
//   that directory.  The final name is the last part of the path, with the
//   slashes after it, so the call keeps the meaning of a slash at the end.
//   A path with no slash before its last part has no directory part, and
//   the call takes the directory itself.  A last part "." or "..", and a path
//   of slashes only, name a directory and no entry of one.  For such a path
//   the door opens the whole path beneath the directory, and the final name
//   is ".".
//   So no final name holds a slash before its end, and no final name is
//   "..".

// The split of a path for a call of one final name (the final name).
struct FinalSplit {
    // The characters of the directory part, with the slash after them.  The
    // text is empty when the final name is under the directory itself, and it is
    // the whole path when is_whole is true.
    ::foundation::core::TextView parent{};
    // The offset of the final name in the path.
    std::size_t final_at = 0;
    // True when the door opens the whole path, and the final name is ".".
    bool is_whole = false;
};

// The split of path (the final name).  An empty path has no directory part,
// and the kernel gives enoent for its empty final name.  Complexity: linear
// in the size of the path.
[[nodiscard]] constexpr FinalSplit split_final_name_(::foundation::core::TextView path) noexcept {
    std::size_t index = 0;
    std::size_t start = 0;
    std::size_t end = 0;
    bool is_after_slash = true;
    for (char const character : path) {
        if (character != '/') {
            if (is_after_slash) start = index;
            end = index + 1;
        }
        is_after_slash = character == '/';
        index += 1;
    }
    if (end == 0) return FinalSplit{.parent = path, .final_at = 0, .is_whole = path.size() != 0};
    ::foundation::core::TextView const last = path.suffix_after(start).prefix_up_to(end - start);
    if (last == ::foundation::core::TextView{"."} || last == ::foundation::core::TextView{".."}) {
        return FinalSplit{.parent = path, .final_at = 0, .is_whole = true};
    }
    return FinalSplit{
        .parent = path.prefix_up_to(start),
        .final_at = start,
        .is_whole = false,
    };
}

// Removes the entry path beneath directory, which is no directory (unlinkat
// of the final name).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
unlink_beneath_(int directory, ::foundation::core::CText path) noexcept;

// Makes the directory path beneath directory with the permission bits mode
// (mkdirat of the final name).  An entry at path gives eexist.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
make_directory_beneath_(int directory, ::foundation::core::CText path, std::uint32_t mode) noexcept;

// Renames from to to, the two beneath directory, and replaces a file at to
// (renameat of the two final names).  When the two directory parts are the
// same text, the door opens that directory one time.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
rename_replacing_beneath_(int directory, ::foundation::core::CText from, ::foundation::core::CText to) noexcept;

// The rename of rename_replacing_beneath_, which gives eexist when a file is
// at to (renameat2 with RENAME_NOREPLACE).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
rename_no_replace_beneath_(int directory, ::foundation::core::CText from, ::foundation::core::CText to) noexcept;

// True when path names an entry beneath directory, and false when no entry
// has the name.  The door opens the whole path with O_PATH and O_NOFOLLOW
// beneath the directory, and it closes the descriptor.  So it reads no data,
// and a symbolic link at the last part is an entry that the door does not
// follow.
[[nodiscard]] ::foundation::core::Result<bool, ::foundation::os::Errno>
has_entry_beneath_(int directory, ::foundation::core::CText path) noexcept;

// Reads each byte of descriptor from its offset to the end of the file, and
// puts the bytes after the characters of text.  It gives the count of the
// bytes, efbig when they do not fit below the maximum of text, or enomem when
// the host gives no storage for a growth of text (GrowText::try_append).
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_all_into_(::foundation::os::OpenNumber descriptor, ::foundation::core::Alloc allocation,
               ::foundation::core::GrowText& text) noexcept;

// Reads into the count bytes at first until they are full or the file ends,
// and gives the count of the bytes that it read (read_full_steps_).
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_full_(::foundation::os::OpenNumber descriptor, void* first, std::size_t count) noexcept;

// Writes the count bytes at first (write_full_steps_).  For a descriptor whose
// write can_raise SIGPIPE, the signal is blocked for the call: a write to a
// socket with no reader gives epipe, and the thread gets no SIGPIPE (the pipe
// signal of foundation/os/PipeSignal.h).  For a descriptor whose write
// raises_none, the door makes the writes alone.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full_(::foundation::os::OpenNumber descriptor, void const* first, std::size_t count,
            ::fixy::os::detail::PipeSignal signal) noexcept;

// Writes the count bytes at first as write_full_ does, under the write fault
// of the calling thread when the thread holds one (the write fault of a test).
// Only the write of write_full for a context of the test source calls it.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full_test_(::foundation::os::OpenNumber descriptor, void const* first, std::size_t count,
                 ::fixy::os::detail::PipeSignal signal) noexcept;

// Gives the error of the rename fault of the calling thread when the fault is
// due, and spends the fault, or gives Unit (the rename fault of a test).  Only
// commit_atomic and commit_atomic_at for a context of the test source call
// it, before their rename.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
take_rename_fault_() noexcept;

// Full transfers
//   The loops of read_full_ and write_full_.  The step moves at most remaining
//   bytes at offset, and gives the count that the kernel moved or the error of
//   the kernel: step(offset, remaining).  The door file gives a step that
//   issues read or write, and a test gives a step of its own.  A step that a
//   signal interrupts runs again, and each other error ends the loop.

// Reads with step until count bytes are in, or until a step gives zero at the
// end of the file.  It gives the count of the bytes.  Complexity: one step
// for each part that the kernel fills, and one more step at the end of the
// file.
template <class Step>
[[nodiscard]] constexpr ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_full_steps_(std::size_t count, Step step) noexcept {
    std::size_t total = 0;
    bool is_at_end = false;
    bool has_failed = false;
    ::foundation::os::Errno failure = ::foundation::os::Errno::eio;
    while (!is_at_end && !has_failed && total < count) {
        step(total, count - total)
            .match(
                [&](std::uint64_t taken) {
                    is_at_end = taken == 0;
                    total += static_cast<std::size_t>(taken);
                },
                [&](::foundation::os::Errno error) {
                    if (error != ::foundation::os::Errno::eintr) {
                        failure = error;
                        has_failed = true;
                    }
                });
    }
    if (has_failed) {
        return ::foundation::core::err(failure);
    }
    return total;
}

// Writes with step until count bytes are out.  A step that takes no byte of a
// part that is not empty gives eio, as write_all of Rust gives WriteZero.  The
// kernel gave no error, so the next step can also take no byte, and a loop
// that asks again does not end.  Complexity: one step for each part that the
// kernel takes.
template <class Step>
[[nodiscard]] constexpr ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full_steps_(std::size_t count, Step step) noexcept {
    std::size_t total = 0;
    bool has_failed = false;
    ::foundation::os::Errno failure = ::foundation::os::Errno::eio;
    while (!has_failed && total < count) {
        step(total, count - total)
            .match(
                [&](std::uint64_t taken) {
                    has_failed = taken == 0;
                    total += static_cast<std::size_t>(taken);
                },
                [&](::foundation::os::Errno error) {
                    if (error != ::foundation::os::Errno::eintr) {
                        failure = error;
                        has_failed = true;
                    }
                });
    }
    if (has_failed) {
        return ::foundation::core::err(failure);
    }
    return ::foundation::core::Unit{};
}

// The size in bytes of the file of descriptor (fstat).
[[nodiscard]] ::foundation::core::Result<std::int64_t, ::foundation::os::Errno>
file_size_(::foundation::os::OpenNumber descriptor) noexcept;

// Reads into the count bytes at first from the byte offset of the file of
// descriptor, until they are full or the file ends, and gives the count of the
// bytes that it read (pread64 in the loop of read_full_steps_).  The read does
// not move the offset of the descriptor.  A negative offset gives einval.
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_full_at_(::foundation::os::OpenNumber descriptor, void* first, std::size_t count, std::int64_t offset) noexcept;

// Sets the size of the file of descriptor to length bytes (ftruncate).  The
// file loses each byte at length or after it, and a file shorter than length
// gets zero bytes up to it.  A negative length gives einval.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
set_size_(::foundation::os::OpenNumber descriptor, std::int64_t length) noexcept;

// Makes sealed memory of length bytes, which are zero, and gives its
// descriptor (the sealed memory).  A length that is not above zero gives
// einval.  Each error closes the descriptor.  FileDoor is the one caller that
// keeps the descriptor.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
make_sealed_memory_(std::int64_t length) noexcept;

}  // namespace detail

// The count of the directories that the walk of a tree removal holds open at
// one time, from the top down (the tree removal below).
inline constexpr std::size_t kRemoveTreeDepth = 128;

namespace detail {

// Removes each entry below the directory of directory, which stays (the tree
// removal).  The walk lists a new open of directory, so the offset of
// directory does not move.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_entries_below_(::foundation::os::OpenNumber directory) noexcept;

// Removes the entry path beneath directory, and first each entry below it when
// it is a directory (the tree removal).  A path whose final name is the
// directory itself gives einval and removes nothing.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_tree_beneath_(int directory, ::foundation::core::CText path) noexcept;

// Removes the empty directory path beneath directory (unlinkat of the final
// name with AT_REMOVEDIR).  A directory that holds an entry gives enotempty.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_empty_directory_beneath_(int directory, ::foundation::core::CText path) noexcept;

}  // namespace detail

class FileDoor;

namespace detail {

template <typename A>
inline constexpr bool is_mode_atom_v = ::fixy::atom_pack::IsAtomOf<A, ^^::fixy::atom::fs::mode>;
template <typename A>
inline constexpr bool is_flag_atom_v = ::fixy::atom_pack::IsAtomOf<A, ^^::fixy::atom::fs::with_flag>;
template <typename A>
inline constexpr bool is_durable_atom_v = ::fixy::atom_pack::IsAtomOf<A, ^^::fixy::atom::fs::durable>;
template <typename A>
inline constexpr bool is_atomic_write_atom_v = ::fixy::atom_pack::IsAtomOf<A, ^^::fixy::atom::fs::atomic_write>;

template <typename A>
struct extract_mode {
    using type = void;
};
template <typename Mode>
struct extract_mode<::fixy::atom::fs::mode<Mode>> {
    using type = Mode;
};
template <typename A>
using extract_mode_t = typename extract_mode<std::remove_cvref_t<A>>::type;

template <typename A>
struct extract_flag {
    using type = void;
};
template <typename Flag>
struct extract_flag<::fixy::atom::fs::with_flag<Flag>> {
    using type = Flag;
};
template <typename A>
using extract_flag_t = typename extract_flag<std::remove_cvref_t<A>>::type;

template <typename A>
struct extract_sync_op {
    using type = void;
};
template <typename SyncOp>
struct extract_sync_op<::fixy::atom::fs::durable<SyncOp>> {
    using type = SyncOp;
};
template <typename A>
using extract_sync_op_t = typename extract_sync_op<std::remove_cvref_t<A>>::type;

template <typename A>
struct extract_atomicity {
    using type = void;
};
template <typename Atomicity>
struct extract_atomicity<::fixy::atom::fs::atomic_write<Atomicity>> {
    using type = Atomicity;
};
template <typename A>
using extract_atomicity_t = typename extract_atomicity<std::remove_cvref_t<A>>::type;

// A durable or atomic_write atom declares intent for a later sync or
// commit call and adds nothing to the open flags, so those two fold to
// zero here on purpose rather than by omission.
//
// The branches are discarded statements, not a conditional expression.
// A conditional instantiates the bits of each arm, and a mode atom has
// no flag, so the closed map refuses the arm that the atom does not take.
template <typename A>
[[nodiscard]] consteval int atom_open_flags() noexcept {
    if constexpr (is_mode_atom_v<A>) {
        return open_mode_flags_of(^^extract_mode_t<A>);
    } else if constexpr (is_flag_atom_v<A>) {
        return flag_bits_of(^^extract_flag_t<A>);
    } else {
        return 0;
    }
}

template <typename A>
inline constexpr int atom_open_flags_v = atom_open_flags<A>();

// The rights that an atom gives the file: the rights of a mode atom, and no
// right for each other atom.
template <typename A>
[[nodiscard]] consteval ::fixy::os::RightSet atom_rights() noexcept {
    if constexpr (is_mode_atom_v<A>) {
        return ::fixy::atom_pack::value_for(open_mode_rights_table, ^^extract_mode_t<A>);
    } else {
        return ::fixy::os::RightSet::none;
    }
}

// The rights of the file of a pack, which holds one mode atom.
template <typename... Atoms>
[[nodiscard]] consteval ::fixy::os::RightSet fold_rights() noexcept {
    ::fixy::os::RightSet rights = ::fixy::os::RightSet::none;
    ((rights = rights | atom_rights<Atoms>()), ...);
    return rights;
}

// O_CLOEXEC is folded in unconditionally.  A descriptor that survives
// execve leaks into every child process.  O_NOCTTY is folded in too, because
// the open comes before the refusal of a terminal (the opened descriptor of
// fixy/os/Fd.h).
template <typename... Atoms>
[[nodiscard]] consteval int fold_open_flags() noexcept {
    int acc = ::foundation::os::kOpenCloseOnExec | ::foundation::os::kOpenNoControllingTerminal;
    ((acc |= atom_open_flags_v<Atoms>), ...);
    return acc;
}

// The open flags of a character device of the access Access.  No flag makes a
// file.
template <DeviceAccess Access>
[[nodiscard]] consteval int device_open_flags() noexcept {
    return device_access_table[std::to_underlying(Access)].flags | ::foundation::os::kOpenCloseOnExec
         | ::foundation::os::kOpenNoControllingTerminal;
}

// The rights that an open of a pack under a directory needs of the
// directory: a lookup, and a create when the mode makes a missing file.
template <typename... Atoms>
[[nodiscard]] consteval ::fixy::os::RightSet open_at_needs() noexcept {
    bool const is_create = (fold_open_flags<Atoms...>() & ::foundation::os::kOpenCreate) != 0;
    return is_create ? ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::create : ::fixy::os::RightSet::lookup;
}

// An atom of another kind answers true, so the fold is a conjunction
// over the whole pack.
template <typename A>
inline constexpr bool atom_tag_is_known_v =
    (!is_mode_atom_v<A> || MappedOpenMode<extract_mode_t<A>>) && (!is_flag_atom_v<A> || MappedFlag<extract_flag_t<A>>)
    && (!is_durable_atom_v<A> || KnownSyncOp<extract_sync_op_t<A>>)
    && (!is_atomic_write_atom_v<A> || KnownAtomicity<extract_atomicity_t<A>>);

template <typename... Atoms>
inline constexpr bool all_atom_tags_known_v = (atom_tag_is_known_v<Atoms> && ... && true);

}  // namespace detail

// The handle of a file that an open of the pack Atoms gives: a File with the
// rights of the mode of the pack.
template <typename... Atoms>
using FileOf = ::fixy::os::Handle<::fixy::os::kind::File, detail::fold_rights<Atoms...>()>;

// The borrow of a directory with the rights Rights, and the borrow of a file.
template <::fixy::os::RightSet Rights>
using DirectoryRef = ::fixy::os::HandleRef<::fixy::os::kind::Directory, Rights>;

template <::fixy::os::RightSet Rights>
using FileRef = ::fixy::os::HandleRef<::fixy::os::kind::File, Rights>;

// The first clause reads the row off the pack, and the mode clause asks
// for exactly one mode atom.
template <typename Ctx, typename... Atoms>
concept CtxFitsFileMint = ::fixy::atom_pack::CtxAdmitsAtomRow<Ctx, Atoms...> && detail::all_atom_tags_known_v<Atoms...>
                       && ::fixy::atom_pack::HasOneAtomOf<^^::fixy::atom::fs::mode, Atoms...>;

// The open of a pack under a directory with the rights Held: the gate of
// mint_file, and the rights of the open on the directory.
template <typename Ctx, ::fixy::os::RightSet Held, typename... Atoms>
concept CtxFitsFileMintAt =
    CtxFitsFileMint<Ctx, Atoms...> && ::fixy::os::HoldsRights<Held, detail::open_at_needs<Atoms...>()>;

// A call that needs the rights Needed of a handle with the rights Held.
template <typename Ctx, ::fixy::os::RightSet Held, ::fixy::os::RightSet Needed>
concept CtxFitsHandleCall = CtxAdmitsFs<Ctx> && ::fixy::os::HoldsRights<Held, Needed>;

// The source of the context is the test source: the source permits the atom
// Test.  A narrowed context keeps its source, so a test context narrowed to
// a row with no Test still has the test source.  Only the testing door of
// foundation/effects/Effect.h mints the test source, and the rule owners
// refuses that door in a unit that ships.  write_full reads the write fault
// of a test only for a context of the test source.
template <typename Ctx>
concept CtxHasTestSource =
    eff::IsExecCtx<Ctx> && eff::row_contains(^^eff::cap_permitted_row_t<eff::cap_type_of_t<Ctx>>, eff::Effect::Test);

// The open of a file with no name under a directory with the rights Held,
// which needs the create right.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsTemporaryMint = CtxFitsHandleCall<Ctx, Held, ::fixy::os::RightSet::create>;

// sync_op::None is refused.  A caller that needs no durability does not
// call sync at all, and a tag with no syscall behind it must not reach
// the switch below and fall out of it.
template <typename Ctx, typename SyncOp>
concept CtxFitsSync = CtxAdmitsFs<Ctx> && KnownSyncOp<SyncOp> && !std::is_same_v<SyncOp, sync_op::None>;

// The sync of a file and the sync of a directory.  FsyncParentDir flushes
// the entries of a directory, so it takes a directory and no file.  An fsync
// of a file flushes that file and no entry of its directory.  Each other op
// takes a file.  Each needs the sync right of the handle.
template <typename Ctx, typename SyncOp, ::fixy::os::RightSet Held>
concept CtxFitsDescriptorSync = CtxFitsSync<Ctx, SyncOp> && !std::is_same_v<SyncOp, sync_op::FsyncParentDir>
                             && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::sync>;

template <typename Ctx, typename SyncOp, ::fixy::os::RightSet Held>
concept CtxFitsDirectorySync = CtxFitsSync<Ctx, SyncOp> && std::is_same_v<SyncOp, sync_op::FsyncParentDir>
                            && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::sync>;

// atomicity::None is refused.  It renames nothing, so a success from it
// would say that a commit was made when none was.  A caller that needs
// no commit does not call commit_atomic.
template <typename Ctx, typename Atomicity>
concept CtxFitsCommitAtomic =
    CtxAdmitsFs<Ctx> && KnownAtomicity<Atomicity> && !std::is_same_v<Atomicity, atomicity::None>;

// Each call below that takes a sanitized path gives the kernel the CText of
// its PathText, so the kernel reads each character and the zero after them.
//
// The Atoms pack precedes Ctx because every explicit template argument
// fills the pack and Ctx deduces from the first function argument.
//
// Declared here and defined below FileDoor, because FileDoor names it as
// a friend, and a friend must already have been declared.  The default
// argument belongs to this declaration.
template <typename... Atoms, eff::IsExecCtx Ctx>
    requires CtxFitsFileMint<Ctx, Atoms...>
[[nodiscard]] inline ::foundation::core::Result<Linear<FileOf<Atoms...>>, ::foundation::os::Errno>
mint_file(Ctx const&, Path<tags::source::Sanitized> const& sanitized_path,
          FileMode perms = FileMode::owner_read_write_others_read) noexcept;

// Declared here and defined below FileDoor for the same reason.
template <eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] ::foundation::core::Result<DirectoryHandle, ::foundation::os::Errno>
open_directory(Ctx const&, Path<tags::source::Sanitized> const& dir) noexcept;

// The directory at an absolute path: the one door from a path of the process
// tree to a directory handle.  The path is absolute by type, so the open reads
// no current directory.  Each other open goes under the handle that it gives.
// Declared here and defined below FileDoor for the same reason.
template <eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] ::foundation::core::Result<DirectoryHandle, ::foundation::os::Errno>
open_root_directory(Ctx const&, AbsolutePath const& root) noexcept;

// The opens of a path under a directory (the calls under a directory below),
// declared here and defined below FileDoor for the same reason.
template <typename... Atoms, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsFileMintAt<Ctx, Rights, Atoms...>
[[nodiscard]] inline ::foundation::core::Result<Linear<FileOf<Atoms...>>, ::foundation::os::Errno>
mint_file_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path,
             FileMode perms = FileMode::owner_read_write_others_read) noexcept;

template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::lookup>
[[nodiscard]] ::foundation::core::Result<DirectoryHandle, ::foundation::os::Errno>
open_directory_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept;

// The open of a file with no name under a directory (the temporary file
// below), declared here and defined below FileDoor for the same reason.
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsTemporaryMint<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<TemporaryFile>, ::foundation::os::Errno>
mint_temporary_file_at(Ctx const&, DirectoryRef<Rights> dir, FileMode perms = FileMode::owner_read_write) noexcept;

// The mint of sealed memory (below), declared here and defined below FileDoor
// for the same reason.
template <eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<SealedMemory>, ::foundation::os::Errno>
mint_sealed_memory(Ctx const&, FileOffset length) noexcept;

// The opens of a character device (below), declared here and defined below
// FileDoor for the same reason.
template <DeviceAccess Access, eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<CharacterDevice<Access>>, ::foundation::os::Errno>
mint_character_device(Ctx const&, Path<tags::source::Sanitized> const& sanitized_path) noexcept;

template <DeviceAccess Access, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::lookup>
[[nodiscard]] inline ::foundation::core::Result<Linear<CharacterDevice<Access>>, ::foundation::os::Errno>
mint_character_device_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept;

// The door to the open of a path and to a new memory file.  No object of it
// exists.  Its members are private, and its friends are the gated mints that
// open a path, mint_file, open_directory, mint_file_at, open_directory_at,
// mint_temporary_file_at, mint_character_device and mint_character_device_at,
// and the mint of sealed memory.  A Handle befriends this class, so a handle
// over a path or over sealed memory comes only from one of those mints, after
// their gates.
//
// Each member that makes a handle gives the door of the opened descriptor the
// type of the kind of the handle (opened_type_of of fixy/os/Handle.h).  So a
// File is a regular file and a CharacterDevice a character device, and a path
// of another type gives eftype.
//
// The trailing return types are necessary: fixy/os/CpuPinned.h gives the
// parse reason.
class FileDoor final : ::foundation::NoObject<FileDoor> {
    template <typename... FriendAtoms, eff::IsExecCtx FriendCtx>
        requires CtxFitsFileMint<FriendCtx, FriendAtoms...>
    friend auto mint_file(FriendCtx const&, Path<tags::source::Sanitized> const&, FileMode) noexcept
        -> ::foundation::core::Result<Linear<FileOf<FriendAtoms...>>, ::foundation::os::Errno>;

    template <eff::IsExecCtx FriendCtx>
        requires ::fixy::fs::CtxAdmitsFs<FriendCtx>
    friend auto open_directory(FriendCtx const&, Path<tags::source::Sanitized> const&) noexcept
        -> ::foundation::core::Result<DirectoryHandle, ::foundation::os::Errno>;

    template <eff::IsExecCtx FriendCtx>
        requires ::fixy::fs::CtxAdmitsFs<FriendCtx>
    friend auto open_root_directory(FriendCtx const&, AbsolutePath const&) noexcept
        -> ::foundation::core::Result<DirectoryHandle, ::foundation::os::Errno>;

    template <typename... FriendAtoms, ::fixy::os::RightSet FriendRights, eff::IsExecCtx FriendCtx>
        requires CtxFitsFileMintAt<FriendCtx, FriendRights, FriendAtoms...>
    friend auto mint_file_at(FriendCtx const&, DirectoryRef<FriendRights>, ::foundation::core::CText, FileMode) noexcept
        -> ::foundation::core::Result<Linear<FileOf<FriendAtoms...>>, ::foundation::os::Errno>;

    template <::fixy::os::RightSet FriendRights, eff::IsExecCtx FriendCtx>
        requires CtxFitsHandleCall<FriendCtx, FriendRights, ::fixy::os::RightSet::lookup>
    friend auto open_directory_at(FriendCtx const&, DirectoryRef<FriendRights>, ::foundation::core::CText) noexcept
        -> ::foundation::core::Result<DirectoryHandle, ::foundation::os::Errno>;

    template <::fixy::os::RightSet FriendRights, eff::IsExecCtx FriendCtx>
        requires CtxFitsTemporaryMint<FriendCtx, FriendRights>
    friend auto mint_temporary_file_at(FriendCtx const&, DirectoryRef<FriendRights>, FileMode) noexcept
        -> ::foundation::core::Result<Linear<TemporaryFile>, ::foundation::os::Errno>;

    template <eff::IsExecCtx FriendCtx>
        requires ::fixy::fs::CtxAdmitsFs<FriendCtx>
    friend auto mint_sealed_memory(FriendCtx const&, FileOffset) noexcept
        -> ::foundation::core::Result<Linear<SealedMemory>, ::foundation::os::Errno>;

    template <DeviceAccess FriendAccess, eff::IsExecCtx FriendCtx>
        requires ::fixy::fs::CtxAdmitsFs<FriendCtx>
    friend auto mint_character_device(FriendCtx const&, Path<tags::source::Sanitized> const&) noexcept
        -> ::foundation::core::Result<Linear<CharacterDevice<FriendAccess>>, ::foundation::os::Errno>;

    template <DeviceAccess FriendAccess, ::fixy::os::RightSet FriendRights, eff::IsExecCtx FriendCtx>
        requires CtxFitsHandleCall<FriendCtx, FriendRights, ::fixy::os::RightSet::lookup>
    friend auto mint_character_device_at(FriendCtx const&, DirectoryRef<FriendRights>,
                                         ::foundation::core::CText) noexcept
        -> ::foundation::core::Result<Linear<CharacterDevice<FriendAccess>>, ::foundation::os::Errno>;

    // The open flags of a file with no name: it reads and writes, and it
    // closes when a thread starts a program.
    static constexpr int temporary_flags_ =
        ::foundation::os::kOpenTemporary | ::foundation::os::kOpenReadWrite | ::foundation::os::kOpenCloseOnExec;

    // The open flags of a directory: O_DIRECTORY refuses anything else,
    // O_NOFOLLOW refuses a symlink that stands in for the directory.
    static constexpr int directory_flags_ = ::foundation::os::kOpenDirectory | ::foundation::os::kOpenNoFollow
                                          | ::foundation::os::kOpenCloseOnExec | ::foundation::os::kOpenReadOnly;

    // The type of the opened number of the handle Owned.
    template <class Owned>
    static constexpr OpenedType type_of_ = ::fixy::os::opened_type_of<typename Owned::kind_type>();

    // The handle Owned of a descriptor that the open gave, or the error of
    // the open, or the refusal of its number or of its file (the opened
    // descriptor of fixy/os/Fd.h).
    template <class Owned>
    [[nodiscard]] static ::foundation::core::Result<Owned, ::foundation::os::Errno>
    own_(::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept {
        return detail::OpenedDescriptorDoor::admit<type_of_<Owned>>(
            opened, [](OpenedDescriptor<type_of_<Owned>> descriptor) noexcept { return Owned{std::move(descriptor)}; });
    }

    // The handle Owned of the open, in a Linear, or an error of own_.
    template <class Owned>
    [[nodiscard]] static ::foundation::core::Result<Linear<Owned>, ::foundation::os::Errno>
    own_linear_(::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept {
        return detail::OpenedDescriptorDoor::admit<type_of_<Owned>>(
            opened, [](OpenedDescriptor<type_of_<Owned>> descriptor) noexcept {
                return mint_linear<Owned>(Owned{std::move(descriptor)});
            });
    }

    // The file Owned of an open with Flags, in a Linear, or an error of own_.
    // An open that makes its file needs no read of the type.
    template <class Owned, int Flags>
    [[nodiscard]] static ::foundation::core::Result<Linear<Owned>, ::foundation::os::Errno>
    own_file_(::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept {
        if constexpr (MakesItsFile<Flags>) {
            return detail::OpenedDescriptorDoor::admit_new_file<Flags>(
                opened, [](OpenedDescriptor<OpenedType::regular_file> descriptor) noexcept {
                    return mint_linear<Owned>(Owned{std::move(descriptor)});
                });
        } else {
            return own_linear_<Owned>(opened);
        }
    }

    // Opens path with Flags and gives the file Owned.  The open reads perms
    // only when Flags holds O_CREAT and ignores it otherwise, so it is passed
    // in each case.
    template <class Owned, int Flags>
    [[nodiscard]] static ::foundation::core::Result<Linear<Owned>, ::foundation::os::Errno>
    open_file_(const char* path, FileMode perms) noexcept {
        return own_file_<Owned, Flags>(detail::open_descriptor_(path, Flags, std::to_underlying(perms)));
    }

    // The descriptor is what a later fsync flushes the entry through.
    [[nodiscard]] static ::foundation::core::Result<int, ::foundation::os::Errno>
    open_directory_(const char* dir_path) noexcept {
        return detail::open_descriptor_(dir_path, directory_flags_, 0);
    }

    // Opens path beneath the directory of the descriptor directory with Flags
    // and gives the file Owned.
    template <class Owned, int Flags>
    [[nodiscard]] static ::foundation::core::Result<Linear<Owned>, ::foundation::os::Errno>
    open_file_at_(int directory, const char* path, FileMode perms) noexcept {
        return own_file_<Owned, Flags>(detail::open_beneath_(directory, path, Flags, std::to_underlying(perms)));
    }

    [[nodiscard]] static ::foundation::core::Result<int, ::foundation::os::Errno>
    open_directory_at_(int directory, const char* path) noexcept {
        return detail::open_beneath_(directory, path, directory_flags_, 0);
    }

    // The opens of a character device of the access Access.
    template <DeviceAccess Access>
    [[nodiscard]] static ::foundation::core::Result<Linear<CharacterDevice<Access>>, ::foundation::os::Errno>
    open_device_(const char* path) noexcept {
        return own_linear_<CharacterDevice<Access>>(
            detail::open_descriptor_(path, detail::device_open_flags<Access>(), 0));
    }

    template <DeviceAccess Access>
    [[nodiscard]] static ::foundation::core::Result<Linear<CharacterDevice<Access>>, ::foundation::os::Errno>
    open_device_at_(int directory, const char* path) noexcept {
        constexpr int flags = detail::device_open_flags<Access>() | ::foundation::os::kOpenNoFollow;
        return own_linear_<CharacterDevice<Access>>(detail::open_beneath_(directory, path, flags, 0));
    }
};

template <typename... Atoms, eff::IsExecCtx Ctx>
    requires CtxFitsFileMint<Ctx, Atoms...>
[[nodiscard]] inline ::foundation::core::Result<Linear<FileOf<Atoms...>>, ::foundation::os::Errno>
mint_file(Ctx const&, Path<tags::source::Sanitized> const& sanitized_path, FileMode perms) noexcept {
    constexpr int flags = detail::fold_open_flags<Atoms...>();
    return FileDoor::open_file_<FileOf<Atoms...>, flags>(
        ::foundation::core::detail::c_text_first_(sanitized_path.value().c_text()), perms);
}

// Fdatasync or Fsync of a file.  The gate refuses FsyncParentDir, which
// takes a directory, and a file with no sync right.  The door gives EBADF for
// the borrow of an empty handle.  Not a mint: this acts on an existing handle
// and synthesizes nothing.
template <typename SyncOp, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsDescriptorSync<Ctx, SyncOp, Rights>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync(Ctx const&, FileRef<Rights> file) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    return std::is_same_v<SyncOp, sync_op::Fdatasync> ? detail::sync_data_(descriptor) : detail::sync_all_(descriptor);
}

// FsyncParentDir: the fsync of a directory, which flushes its entries.  It
// takes the borrow of a directory by its own kind, so a file cannot be
// handed in where an entry flush was meant.  The door gives EBADF for the
// borrow of an empty handle.
template <typename SyncOp, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsDirectorySync<Ctx, SyncOp, Rights>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync(Ctx const&, DirectoryRef<Rights> dir) noexcept {
    CRUCIBLE_TRY(directory, ::fixy::os::detail::HandleDoor::number_of(dir));
    return detail::sync_all_(directory);
}

// Rename uses renameat, where the last writer wins.  RenameAt2NoReplace
// uses renameat2(RENAME_NOREPLACE), which fails with EEXIST when the
// target exists instead of overwriting it.  A filesystem without that
// flag reports EINVAL, and that is passed through rather than replaced
// by a plain rename: the caller chose the no-replace semantics, and a
// silent fallback would be a commit that overwrote what it promised not
// to.  The gate refuses None.  A context of the test source takes the
// rename fault of its thread first (the rename fault of a test).
//
// Not a mint: this renames existing paths and synthesizes nothing.
template <typename Atomicity, eff::IsExecCtx Ctx>
    requires CtxFitsCommitAtomic<Ctx, Atomicity>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
commit_atomic(Ctx const&, Path<tags::source::Sanitized> const& tmp,
              Path<tags::source::Sanitized> const& target) noexcept {
    if constexpr (CtxHasTestSource<Ctx>) {
        CRUCIBLE_TRY(_, detail::take_rename_fault_());
    }
    constexpr int here = ::foundation::os::kAtCurrentDirectory;
    char const* const source = ::foundation::core::detail::c_text_first_(tmp.value().c_text());
    char const* const destination = ::foundation::core::detail::c_text_first_(target.value().c_text());
    return std::is_same_v<Atomicity, atomicity::Rename> ? detail::rename_replacing_at_(here, source, destination)
                                                        : detail::rename_no_replace_at_(here, source, destination);
}

template <eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] ::foundation::core::Result<DirectoryHandle, ::foundation::os::Errno>
open_directory(Ctx const&, Path<tags::source::Sanitized> const& dir) noexcept {
    return FileDoor::own_<DirectoryHandle>(
        FileDoor::open_directory_(::foundation::core::detail::c_text_first_(dir.value().c_text())));
}

template <eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] ::foundation::core::Result<DirectoryHandle, ::foundation::os::Errno>
open_root_directory(Ctx const&, AbsolutePath const& root) noexcept {
    return FileDoor::own_<DirectoryHandle>(
        FileDoor::open_directory_(::foundation::core::detail::c_text_first_(root.value().c_text().c_text())));
}

// Calls under a directory
//   Each call below takes the borrow of a directory and the path of an entry
//   under it, as a CText: a literal, or the c_text() of a
//   foundation::os::PathText.  Each call asks for the rights of its work on
//   the directory: an open asks for lookup, and also for create when its mode
//   makes a missing file.  A remove asks for remove, a make for create, a
//   rename for create and remove, and a check of an entry for lookup.  The
//   kernel reads the path relative to the directory.  Each open folds in
//   O_NOFOLLOW and O_CLOEXEC, so a symbolic link at the last part of the
//   path gives eloop.  A call that a signal interrupts runs again, and each
//   other error returns in the Result.  Each call takes the context that the
//   other calls of this header take, because each can park the caller on
//   the disk.
//
//   Each call reads its path beneath the directory.  An open gives the path
//   to detail::open_beneath_.  A remove, a make, a rename and a check of an
//   entry open the directory part of the path beneath the directory, and the
//   kernel acts on one final name under it (the final name of the detail
//   calls).  A path that leaves the directory gives exdev: an absolute path,
//   a ".." part that climbs above the directory, or a symbolic link whose
//   target is outside it.  A magic link of procfs, such as /proc/self/root,
//   gives eloop.  A ".." part and a symbolic link in a middle part that stay
//   inside the directory are permitted.
//
//   The borrow of a directory handle that holds no descriptor, such as a
//   handle that a move emptied, and a borrow that is not open, give ebadf,
//   and the call makes no system call.  The kernel reads an absolute path
//   with no regard to the descriptor, so the descriptor -1 of such a borrow
//   must not reach it.  Each call reads the descriptor of the borrow one
//   time, so no close between two reads gives the kernel -1.

// Opens path under dir with the mode and the flags of Atoms, as mint_file
// does.  The kernel reads perms only for a mode that creates the file.  A path
// that names no regular file gives eftype, or eisdir for a directory and a mode
// that creates.
template <typename... Atoms, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsFileMintAt<Ctx, Rights, Atoms...>
[[nodiscard]] inline ::foundation::core::Result<Linear<FileOf<Atoms...>>, ::foundation::os::Errno>
mint_file_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path, FileMode perms) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    constexpr int flags = detail::fold_open_flags<Atoms...>() | ::foundation::os::kOpenNoFollow;
    return FileDoor::open_file_at_<FileOf<Atoms...>, flags>(directory, ::foundation::core::detail::c_text_first_(path),
                                                            perms);
}

// Opens the directory at path under dir.
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::lookup>
[[nodiscard]] ::foundation::core::Result<DirectoryHandle, ::foundation::os::Errno>
open_directory_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return FileDoor::own_<DirectoryHandle>(
        FileDoor::open_directory_at_(directory, ::foundation::core::detail::c_text_first_(path)));
}

// Temporary file
//   mint_temporary_file_at opens a regular file with no name in the
//   directory of dir (O_TMPFILE), for reading and writing, with the
//   permission bits perms.  No other process can open the file by a path,
//   and the kernel frees it at the last close of its descriptor, also when
//   the process ends with no close.  The file system of the directory must
//   give O_TMPFILE: a file system that does not gives eopnotsupp.  The borrow
//   of an empty handle gives ebadf, and the call makes no system call.
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsTemporaryMint<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<TemporaryFile>, ::foundation::os::Errno>
mint_temporary_file_at(Ctx const&, DirectoryRef<Rights> dir, FileMode perms) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return FileDoor::open_file_at_<TemporaryFile, FileDoor::temporary_flags_>(directory, ".", perms);
}

// Sealed memory
//   mint_sealed_memory makes a memory file of length bytes, which are zero,
//   for a shared map (the end of a shared file of fixy/os/OwnedMmap.h).  No
//   path names it.  The seal F_SEAL_SHRINK keeps each holder of a descriptor
//   of it from a decrease of its size, in this process and in each other one,
//   and the seal F_SEAL_SEAL keeps each of them from a change of the seals.
//   The size can increase, because an increase takes no page from a map.
//
//   The mint takes each page of the memory at once (fallocate), so a first
//   access of a page in a map needs no new memory.  A shortage of memory is
//   then an error of the mint and not a SIGBUS at an access.  This is the
//   price of a map that cannot fault: the cost of each page at the mint, also
//   of a page that no access reads.  Use a length that the program needs.
//
//   A length that is not above zero gives einval, and a kernel with no memory
//   files gives enosys.  On Linux 6.3 or a subsequent version no program of
//   the memory can start (MFD_NOEXEC_SEAL).
template <eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<SealedMemory>, ::foundation::os::Errno>
mint_sealed_memory(Ctx const&, FileOffset length) noexcept {
    return FileDoor::own_linear_<SealedMemory>(detail::make_sealed_memory_(length.raw()));
}

// Character device
//   mint_character_device opens the device node at a sanitized path, and
//   mint_character_device_at opens one beneath a directory.  The template
//   argument gives the access, and the handle holds the read and the write
//   rights of the access and no other right.  So read_full and write_full take
//   the device, and no door of a file, no sync and no map takes it.  A path
//   that names no character device gives eftype.  No open makes a node, and no
//   terminal becomes the controlling terminal of the process.  The open runs
//   the driver of the node and can wait for the device.

// Opens the character device at sanitized_path.
template <DeviceAccess Access, eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<CharacterDevice<Access>>, ::foundation::os::Errno>
mint_character_device(Ctx const&, Path<tags::source::Sanitized> const& sanitized_path) noexcept {
    return FileDoor::open_device_<Access>(::foundation::core::detail::c_text_first_(sanitized_path.value().c_text()));
}

// Opens the character device at path under dir (the calls under a directory).
template <DeviceAccess Access, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::lookup>
[[nodiscard]] inline ::foundation::core::Result<Linear<CharacterDevice<Access>>, ::foundation::os::Errno>
mint_character_device_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return FileDoor::open_device_at_<Access>(directory, ::foundation::core::detail::c_text_first_(path));
}

// A rename under a directory with the rights Held.  The rename makes the
// entry of the target and removes the entry of the source, so it needs the
// create and the remove rights.
template <typename Ctx, typename Atomicity, ::fixy::os::RightSet Held>
concept CtxFitsCommitAtomicAt =
    CtxFitsCommitAtomic<Ctx, Atomicity>
    && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::create | ::fixy::os::RightSet::remove>;

// Renames from to to, the two under dir, with the atomicity of
// commit_atomic.  A context of the test source takes the rename fault of its
// thread before the rename (the rename fault of a test).  Not a mint.
template <typename Atomicity, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsCommitAtomicAt<Ctx, Atomicity, Rights>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
commit_atomic_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText from,
                 ::foundation::core::CText to) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    if constexpr (CtxHasTestSource<Ctx>) {
        CRUCIBLE_TRY(_, detail::take_rename_fault_());
    }
    return std::is_same_v<Atomicity, atomicity::Rename> ? detail::rename_replacing_beneath_(directory, from, to)
                                                        : detail::rename_no_replace_beneath_(directory, from, to);
}

// Removes the file at path under dir.  A directory at path gives eisdir.
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::remove>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
unlink_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return detail::unlink_beneath_(directory, path);
}

// Makes the directory at path under dir, with the permission bits perms.
// An entry at path gives eexist.
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::create>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
make_directory_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path,
                  FileMode perms = FileMode::owner_all_others_read_execute) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return detail::make_directory_beneath_(directory, path, std::to_underlying(perms));
}

// True when an entry is at path under dir, and false when no entry is
// there.  A symbolic link is an entry, and the call does not follow it.
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::lookup>
[[nodiscard]] inline ::foundation::core::Result<bool, ::foundation::os::Errno>
has_entry_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return detail::has_entry_beneath_(directory, path);
}

// True when an entry is at path, and false when no entry is there.  The
// kernel reads a relative path from the current directory.  The status read
// judges each directory of the path with the effective ids and the
// capabilities of the process, as an open does.  A symbolic link at the last
// part of path is an entry, and the call does not follow it.
template <eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] inline ::foundation::core::Result<bool, ::foundation::os::Errno>
has_entry(Ctx const&, ::foundation::core::CText path) noexcept {
    return detail::has_entry_at_(::foundation::os::kAtCurrentDirectory,
                                 ::foundation::core::detail::c_text_first_(path));
}

// Tree removal
//   remove_tree_at removes the entry at a path under a directory.  When the
//   entry is a directory, the door first removes each entry below it.
//   remove_entries_below removes each entry below a directory, and the
//   directory stays, empty.  Each door needs the lookup right, for the opens of
//   the directories of its walk, and the remove right.
//
//   The walk goes down one directory at a time.  In each directory it lists the
//   entries, unlinks each entry that is no directory, and removes each empty
//   directory.  At the first directory that holds an entry, it stops the
//   listing and goes down into that directory.  When a directory is empty, the
//   walk goes back up.  A new open of the directory above then lists it again
//   from its first entry, and that listing removes the directory that the walk
//   emptied.  So the walk removes each directory after each entry below it.
//
//   The walk follows no symbolic link.  An unlink removes a link itself, and
//   each open of a directory of the walk has O_NOFOLLOW and O_DIRECTORY and
//   resolves its name beneath the directory above.  So a link to a directory
//   outside the tree goes, and each entry of its target stays.
//
//   An entry that a listing names and that is gone at its removal counts as
//   removed, because another process can remove it between the two calls.
//   Each other error of a removal, a listing or an open ends the walk, and the
//   Result holds that first Errno.  The entries that the walk removed before
//   the error stay removed.  The walk holds one descriptor for each directory
//   from the top down to the directory that it lists, so a tree with more than
//   kRemoveTreeDepth directories on one path gives enametoolong.  A
//   path ".", "..", or of slashes only, names the directory itself and no entry
//   of it, so remove_tree_at gives einval for it and removes nothing.
//
//   Complexity: one removal for each entry.  A directory with s directories
//   that hold entries has at most s + 1 listings, and each listing reads the
//   entries that are left.

// Removes the entry at path under dir, and first each entry below it when it
// is a directory (the tree removal).
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::remove>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_tree_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return detail::remove_tree_beneath_(directory, path);
}

// Removes each entry below dir, and dir stays as an empty directory (the tree
// removal).
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::remove>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_entries_below(Ctx const&, DirectoryRef<Rights> dir) noexcept {
    CRUCIBLE_TRY(directory, ::fixy::os::detail::HandleDoor::number_of(dir));
    return detail::remove_entries_below_(directory);
}

// Temporary directory
//   mint_temporary_directory makes a new directory under the temporary
//   directory of the host, and gives its owner in a Linear.  The temporary
//   directory of the host is the checked path of TMPDIR in the start-up record
//   of fixy/os/Environment.h, or /tmp when the record holds no value.  The name
//   of the new directory is crucible-NAMESPACE-PROCESS-COUNT: the id of the pid
//   namespace of the process (read_pid_namespace), the id of the process in
//   that namespace, and a count that each mint of the process takes one time.
//   So two mints of one process, and two processes that live at one time, get
//   two names, also when the two processes are in two pid namespaces.  An error
//   of the read of the namespace is the error of the mint, so each name of the
//   mint holds a namespace.
//
//   An entry can hold the name already, such as a directory that an ended
//   process of the same id left.  The mint then takes the next count, and
//   after kTemporaryDirectoryTries names that are in use it gives eexist.  The
//   new directory has the permission bits owner_all, so no other user can read
//   it.  The temporary directory of the host opens with O_NOFOLLOW, so a TMPDIR
//   whose last part is a symbolic link gives eloop.
//
//   The end of the owner removes each entry below the directory through the
//   descriptor of the owner (the tree removal), and then the empty directory by
//   its name under the temporary directory of the host.  The end reports no
//   error, as the end of a handle does.  A process that ends with no end of the
//   owner, such as a process that aborts, leaves the directory.
//
//   The mint reads the ids of the namespace and of the process, which change
//   from run to run, so its context admits the row of an identity read of
//   fixy/os/Process.h as well as the file calls.

// The count of the names that a mint tries.
inline constexpr std::size_t kTemporaryDirectoryTries = 64;

// The bytes of the name of a temporary directory: "crucible-", the decimal
// digits of a namespace id, of a process id and of a count, and the two dashes
// between them.
inline constexpr std::size_t kTemporaryNameBytes = 64;

// The name of a temporary directory under the temporary directory of the host.
using TemporaryName = ::foundation::os::PathText<kTemporaryNameBytes>;

// The count of the name of a temporary directory.
enum class TemporaryCount : std::uint64_t {
};

namespace detail {

// The count that the next mint of a temporary directory takes.  One count for
// the process, whatever shared library makes the directory, so two libraries
// do not try one name.  Only mint_temporary_directory changes it.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Atomic<std::uint64_t> temporary_directory_count{0};

// The name crucible-NAMESPACE-PROCESS-COUNT of the three numbers, each in
// decimal digits with no zero before a digit.  The name of the largest three
// numbers has 61 characters, and the join proves that each name fits in
// kTemporaryNameBytes.
[[nodiscard]] constexpr TemporaryName make_temporary_name_(::fixy::process::PidNamespaceId space,
                                                           ::fixy::process::ProcessId process,
                                                           TemporaryCount count) noexcept {
    namespace core = ::foundation::core;
    return ::foundation::os::join_path<kTemporaryNameBytes>(
        core::TextLiteral{"crucible-"}, core::DecimalText{std::to_underlying(space)}, core::TextLiteral{"-"},
        core::DecimalText{std::to_underlying(process)}, core::TextLiteral{"-"},
        core::DecimalText{std::to_underlying(count)});
}

// The pid namespace and the process of a name of the mint.
struct TemporaryOrigin {
    ::fixy::process::PidNamespaceId space{};
    ::fixy::process::ProcessId process{};
};

// The parts of a text before and after its first dash.
struct DashSplit {
    ::foundation::core::TextView head{};
    ::foundation::core::TextView tail{};
};

// The parts of text at its first dash, or no value when text holds no dash.
[[nodiscard]] constexpr ::foundation::core::Option<DashSplit>
split_at_dash_(::foundation::core::TextView text) noexcept {
    namespace core = ::foundation::core;
    std::size_t const dash = core::find(text, '-').value_or(text.size());
    if (dash == text.size()) return core::none;
    return core::Option<DashSplit>::some(DashSplit{
        .head = text.window(0, dash).value_or(core::TextView{}),
        .tail = text.window(dash + 1, text.size() - dash - 1).value_or(core::TextView{}),
    });
}

// The namespace and the process of the name, when the name has the form
// crucible-NAMESPACE-PROCESS-COUNT of the mint, or no value.  The name has the
// form when make_temporary_name_ gives the same text for the three numbers of
// the name.  So a sign, a prefix 0x, a zero before a digit, a part too few or
// too many, and a number out of the range of its type give no value.  A name
// crucible-PROCESS-COUNT of two numbers has a part too few.  Complexity:
// linear in the size of the name.
[[nodiscard]] constexpr ::foundation::core::Option<TemporaryOrigin>
parse_temporary_name_(::foundation::core::TextView name) noexcept {
    namespace core = ::foundation::core;
    constexpr core::TextView prefix{"crucible-"};
    if (!core::starts_with(name, prefix)) return core::none;
    core::TextView const rest = name.window(prefix.size(), name.size() - prefix.size()).value_or(core::TextView{});
    core::Option<DashSplit> outer = split_at_dash_(rest);
    if (outer.is_none()) return core::none;
    DashSplit const first = std::move(outer).value_or(DashSplit{});
    core::Option<DashSplit> inner = split_at_dash_(first.tail);
    if (inner.is_none()) return core::none;
    DashSplit const second = std::move(inner).value_or(DashSplit{});
    core::Option<std::uint64_t> space = core::parse<std::uint64_t>(first.head).ok();
    core::Option<std::uint32_t> process = core::parse<std::uint32_t>(second.head).ok();
    core::Option<std::uint64_t> count = core::parse<std::uint64_t>(second.tail).ok();
    if (space.is_none() || process.is_none() || count.is_none()) return core::none;
    TemporaryOrigin const origin{
        .space = ::fixy::process::PidNamespaceId{std::move(space).value_or(0)},
        .process = ::fixy::process::ProcessId{std::move(process).value_or(0)},
    };
    TemporaryName const rebuilt =
        make_temporary_name_(origin.space, origin.process, TemporaryCount{std::move(count).value_or(0)});
    if (rebuilt.c_text().view() != name) return core::none;
    return core::Option<TemporaryOrigin>::some(origin);
}

// The temporary directory of the host in the switches: the checked path of
// TMPDIR, or /tmp.  The text borrows the switches.
[[nodiscard]] inline ::foundation::core::TextView host_temporary_text_(::fixy::env::Switches const& switches) noexcept {
    return switches.temporary_directory.match(
        [](::fixy::env::TemporaryDirectoryPath const& checked) noexcept { return checked.c_text().view(); },
        [] noexcept { return ::foundation::core::TextView{"/tmp"}; });
}
::foundation::core::TextView host_temporary_text_(::fixy::env::Switches const&& switches) =
    delete("the text of temporary switches dangles at the end of the full expression");

// The owner of the directory name under the directory.  The door opens
// name beneath directory with O_PATH, O_DIRECTORY and O_NOFOLLOW, reads the
// owner of the open directory with fstat, and closes it.  A file and a
// symbolic link give enotdir, and no entry gives enoent.  The name is one final
// name, with no slash.
[[nodiscard]] ::foundation::core::Result<::fixy::process::UserId, ::foundation::os::Errno>
directory_owner_beneath_(int directory, ::foundation::core::CText name) noexcept;

// The inode number of /proc/self/ns/pid (newfstatat), which follows the link
// of the namespace file to the namespace.
[[nodiscard]] ::foundation::core::Result<::fixy::process::PidNamespaceId, ::foundation::os::Errno>
read_pid_namespace_() noexcept;

}  // namespace detail

// A context that can make a temporary directory.
template <typename Ctx>
concept CtxFitsTemporaryDirectoryMint = CtxAdmitsFs<Ctx> && ::fixy::process::CtxFitsIdentityRead<Ctx>;

// The id of the pid namespace of the process (the identity door of
// fixy/os/Process.h).  The door reads the status of the namespace file
// /proc/self/ns/pid, so its context admits the file calls as well as an
// identity read.  A host with no /proc gives enoent.
template <eff::IsExecCtx Ctx>
    requires CtxAdmitsFs<Ctx> && ::fixy::process::CtxFitsIdentityRead<Ctx>
[[nodiscard]] inline ::foundation::core::Result<::fixy::process::PidNamespaceId, ::foundation::os::Errno>
read_pid_namespace(Ctx const&) noexcept {
    return detail::read_pid_namespace_();
}

class TemporaryDirectoryDoor;

// The owner of a temporary directory (the temporary directory).
class [[nodiscard]] TemporaryDirectory final {
public:
    // The empty owner holds no directory, and its end removes nothing.
    TemporaryDirectory() noexcept = default;

    TemporaryDirectory(TemporaryDirectory const&) = delete("a directory has one owner, and its end removes the tree");
    TemporaryDirectory&
    operator=(TemporaryDirectory const&) = delete("a directory has one owner, and its end removes the tree");

    // A move takes the directory, and the source holds none.
    TemporaryDirectory(TemporaryDirectory&&) noexcept = default;

    // A move assignment removes the tree that this owner holds, and then takes
    // the directory of the source.
    TemporaryDirectory& operator=(TemporaryDirectory&& other) noexcept {
        if (this != &other) {
            remove_();
            parent_ = std::move(other.parent_);
            directory_ = std::move(other.directory_);
            path_ = other.path_;
            name_ = other.name_;
        }
        return *this;
    }

    ~TemporaryDirectory() noexcept { remove_(); }

    // False for the empty owner, such as one that a move emptied.
    [[nodiscard]] bool is_open() const noexcept { return directory_.is_open(); }

    // The borrow of the directory, for the calls under a directory.
    [[nodiscard]] DirectoryRef<directory_rights> ref() const& noexcept { return directory_.ref(); }
    void ref() const&& = delete("the borrow of a temporary owner dangles at the end of the full expression");

    // The absolute path of the directory, for a door that takes a path.
    [[nodiscard]] ::foundation::core::CText path() const& noexcept { return path_.c_text(); }
    void path() const&& = delete("the path of a temporary owner dangles at the end of the full expression");

private:
    friend class TemporaryDirectoryDoor;

    // Removes the entries below the directory, then the directory, and leaves
    // the owner empty.
    void remove_() noexcept {
        if (!directory_.is_open()) return;
        static_cast<void>(
            ::foundation::os::OpenNumber::admit(::fixy::os::detail::HandleDoor::owned_descriptor_of(directory_))
                .and_then([](::foundation::os::OpenNumber directory) noexcept {
                    return detail::remove_entries_below_(directory);
                }));
        directory_ = DirectoryHandle{};
        static_cast<void>(detail::remove_empty_directory_beneath_(
            ::fixy::os::detail::HandleDoor::owned_descriptor_of(parent_), name_.c_text()));
        parent_ = DirectoryHandle{};
    }

    // The temporary directory of the host, and the new directory under it.
    DirectoryHandle parent_{};
    DirectoryHandle directory_{};
    // The absolute path of the new directory, and its name under the parent.
    ::foundation::os::PathText<kPathBytes> path_{};
    TemporaryName name_{};
};

// Declared here and defined below TemporaryDirectoryDoor, because the door
// names it as a friend, and a friend must already have been declared.
template <eff::IsExecCtx Ctx>
    requires CtxFitsTemporaryDirectoryMint<Ctx>
[[nodiscard]] ::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>
mint_temporary_directory(Ctx const& ctx) noexcept;

// The door to the parts of a TemporaryDirectory.  No object of it exists.  Its
// member is private, and its friend is mint_temporary_directory, so an owner
// that holds a directory comes only from the mint, after its gate.
class TemporaryDirectoryDoor final : ::foundation::NoObject<TemporaryDirectoryDoor> {
    template <eff::IsExecCtx FriendCtx>
        requires CtxFitsTemporaryDirectoryMint<FriendCtx>
    friend auto mint_temporary_directory(FriendCtx const& ctx) noexcept
        -> ::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>;

    // The body of the mint (the temporary directory).
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>
    make_(Ctx const& ctx) noexcept;
};

template <eff::IsExecCtx Ctx>
    requires CtxFitsTemporaryDirectoryMint<Ctx>
[[nodiscard]] ::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>
mint_temporary_directory(Ctx const& ctx) noexcept {
    return TemporaryDirectoryDoor::make_(ctx);
}

template <class Ctx>
::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>
TemporaryDirectoryDoor::make_(Ctx const& ctx) noexcept {
    using ::foundation::os::Errno;
    ::fixy::env::Switches const& switches = *::fixy::env::switches();
    ::foundation::core::TextView const host = detail::host_temporary_text_(switches);
    CRUCIBLE_TRY(host_path,
                 sanitize_path(mint_tagged<tags::source::External>(host)).map_err([](PathTraversalError) noexcept {
                     return Errno::einval;
                 }));
    CRUCIBLE_TRY(space, read_pid_namespace(ctx));
    CRUCIBLE_TRY(parent, open_directory(ctx, host_path));
    ::fixy::process::ProcessId const process = ::fixy::process::current_process(ctx);
    TemporaryDirectory owner{};
    // The state of the tries: a name is made, a name is in use, or the make
    // failed with another error.
    bool is_made = false;
    ::foundation::core::Option<Errno> failure{};
    for (std::size_t tried = 0; tried < kTemporaryDirectoryTries && !is_made && failure.is_none(); ++tried) {
        std::uint64_t const count = detail::temporary_directory_count.fetch_add_acq_rel(std::uint64_t{1});
        owner.name_ = detail::make_temporary_name_(space, process, TemporaryCount{count});
        owner.path_ = ::foundation::os::PathText<kPathBytes>{};
        // The path comes before the make, so a path that does not fit makes no
        // directory.
        CRUCIBLE_TRY(_, owner.path_.append(host));
        CRUCIBLE_TRY(_, owner.path_.append('/'));
        CRUCIBLE_TRY(_, owner.path_.append(owner.name_.c_text()));
        make_directory_at(ctx, parent.ref(), owner.name_.c_text(), FileMode::owner_all)
            .match([&is_made](::foundation::core::Unit) noexcept { is_made = true; },
                   [&failure](Errno error) noexcept {
                       if (error != Errno::eexist) failure = ::foundation::core::Option<Errno>::some(error);
                   });
    }
    if (failure.is_some()) return ::foundation::core::err(std::move(failure).value_or(Errno::eio));
    if (!is_made) return ::foundation::core::err(Errno::eexist);
    return open_directory_at(ctx, parent.ref(), owner.name_.c_text())
        .match(
            [&](DirectoryHandle directory) noexcept -> ::foundation::core::Result<Linear<TemporaryDirectory>, Errno> {
                owner.parent_ = std::move(parent);
                owner.directory_ = std::move(directory);
                return mint_linear<TemporaryDirectory>(std::move(owner));
            },
            [&](Errno error) noexcept -> ::foundation::core::Result<Linear<TemporaryDirectory>, Errno> {
                // The directory is made and holds no entry, so the mint removes
                // it before it gives the error.
                static_cast<void>(detail::remove_empty_directory_beneath_(
                    ::fixy::os::detail::HandleDoor::owned_descriptor_of(parent), owner.name_.c_text()));
                return ::foundation::core::err(error);
            });
}

// Sweep
//   sweep_temporary_directories removes each tree under the temporary
//   directory of the host that a process left with no end of its owner, such
//   as a process that aborted.  The door lists the temporary directory of the
//   host one time.  It removes the tree of an entry with remove_tree_at only
//   when each of these conditions holds:
//     - The name of the entry has the form crucible-NAMESPACE-PROCESS-COUNT of
//       the mint: the builder of the mint gives the same text for the three
//       numbers of the name.  A name of another form stays, such as a name
//       crucible-PROCESS-COUNT of two numbers.
//     - The namespace of the name is the pid namespace of the caller.  The
//       probe reads an id in the namespace of the caller, so a tree of another
//       namespace stays, whatever the probe answers for its id.
//     - The entry is a directory, and the effective user id of the process
//       owns it.  An open with O_DIRECTORY and O_NOFOLLOW refuses a file and a
//       symbolic link, and the owner is the owner of the open directory.
//     - The probe of the process of the name answers gone (the process probe
//       of fixy/os/Process.h).  An answer alive or unknown keeps the tree.
//   The removal follows no symbolic link (the tree removal).
//
//   The report counts the trees that the sweep removed, and the trees of ended
//   processes whose removal failed.  Other processes can make, remove and
//   sweep their trees at the time of the sweep.  So an entry that is gone at a
//   step counts in no count, and the error of one entry stops no sweep.  Only
//   an error of the read of the namespace of the caller, and of the open or of
//   the listing of the temporary directory of the host, is the error of the
//   sweep.
//
//   The checks and the removal are two steps.  Between them, only the owner of
//   an entry can replace it in a temporary directory with the sticky bit, such
//   as /tmp, and the removal has only the rights of the caller.
//
//   Complexity: one listing of the temporary directory of the host, an open,
//   a status read and a probe for each entry of the form and of the namespace
//   of the caller, and the tree removal of each tree of an ended process.

// What a sweep did (the sweep).
struct SweepReport {
    // The count of the trees that the sweep removed.
    std::size_t removed = 0;
    // The count of the trees of ended processes whose removal failed.
    std::size_t failed = 0;
};

namespace detail {

// The caller of a sweep: its pid namespace and its effective user id.
struct SweepCaller {
    ::fixy::process::PidNamespaceId space{};
    ::fixy::process::UserId user{};
};

// True when the entry name of the directory of the descriptor directory is a
// tree of an ended process of the namespace of the caller, and the user of the
// caller owns it (the sweep).  An error of the owner read, such as enotdir for
// a file or a symbolic link, keeps the entry.
template <class Ctx>
[[nodiscard]] bool is_stale_tree_(Ctx const& ctx, int directory, ::foundation::core::CText name,
                                  SweepCaller caller) noexcept {
    using ::fixy::process::UserId;
    return parse_temporary_name_(name.view())
        .match(
            [&ctx, directory, name, caller](TemporaryOrigin origin) noexcept {
                if (origin.space != caller.space) return false;
                bool const is_owned = directory_owner_beneath_(directory, name)
                                          .match([caller](UserId owner) noexcept { return owner == caller.user; },
                                                 [](::foundation::os::Errno) noexcept { return false; });
                return is_owned
                    && ::fixy::process::probe_process(ctx, origin.process) == ::fixy::process::ProcessState::gone;
            },
            [] noexcept { return false; });
}

}  // namespace detail

// Removes each tree of an ended process under the temporary directory of the
// host (the sweep).  Not a mint: the door makes nothing.
template <eff::IsExecCtx Ctx>
    requires CtxFitsTemporaryDirectoryMint<Ctx>
[[nodiscard]] ::foundation::core::Result<SweepReport, ::foundation::os::Errno>
sweep_temporary_directories(Ctx const& ctx) noexcept {
    using ::foundation::os::Errno;
    ::fixy::env::Switches const& switches = *::fixy::env::switches();
    CRUCIBLE_TRY(host_path, sanitize_path(mint_tagged<tags::source::External>(detail::host_temporary_text_(switches)))
                                .map_err([](PathTraversalError) noexcept { return Errno::einval; }));
    CRUCIBLE_TRY(space, read_pid_namespace(ctx));
    CRUCIBLE_TRY(host, open_directory(ctx, host_path));
    detail::SweepCaller const caller{.space = space, .user = ::fixy::process::current_user(ctx)};
    int const listed = ::fixy::os::detail::HandleDoor::owned_descriptor_of(host);
    SweepReport report{};
    auto visit = [&ctx, &host, &report, listed, caller](::foundation::core::CText name) noexcept {
        if (!detail::is_stale_tree_(ctx, listed, name, caller)) return ::foundation::os::Visit::proceed;
        remove_tree_at(ctx, host.ref(), name)
            .match([&report](::foundation::core::Unit) noexcept { report.removed += 1; },
                   [&report](Errno error) noexcept {
                       if (error != Errno::enoent) report.failed += 1;
                   });
        return ::foundation::os::Visit::proceed;
    };
    CRUCIBLE_TRY(number, ::foundation::os::OpenNumber::admit(listed));
    CRUCIBLE_TRY(
        _, ::foundation::os::detail::list_open_directory_(number, ::foundation::os::detail::erase_visitor_(visit)));
    return report;
}

// The calls below read and write through a handle that is open.  A signal
// that interrupts a read or a write restarts it, and every other error
// returns.  read_full stops at the end of the file, so it returns fewer
// bytes than the run holds only there.  A write_full to a pipe or a socket
// with no reader gives epipe, and the process gets no SIGPIPE.  A read
// writes into the ViewMut of a frame.  A write reads a View of the base, or
// the characters of a TextView.
//
// Each takes the borrow of a file, and the context that the other calls in
// this header take, because each call can park the caller on the disk.  A
// read asks for the read right of the file, and a write for the write right.
// The door gives EBADF for the borrow of an empty handle.
//
// Not mints: these act on an existing handle and synthesize nothing.
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires ::fixy::fs::CtxAdmitsFs<Ctx>
[[nodiscard]] inline ::foundation::core::Result<FileOffset, ::foundation::os::Errno>
file_size(Ctx const&, FileRef<Rights> file) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    return detail::file_size_(descriptor).map([](std::int64_t bytes) noexcept { return FileOffset{bytes}; });
}

// Reads into the run of a frame from the byte offset of the file, until the
// run is full or the file ends.  It gives the count of the bytes.  The door
// takes the ViewMut of the frame by value, as fill does, so the read is the
// one writer of the run.  The read does not move the offset of the file, so
// a reader of one part of a file needs no state of its position.  A read at
// an offset is a positioned access, so it asks for the read and the seek
// rights.  A file of an append open holds no seek right, and a reader of
// such a file opens it again for reading.
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx, class Brand, std::size_t Extent>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::read | ::fixy::os::RightSet::seek>
[[nodiscard]] inline ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_full_at(Ctx const&, FileRef<Rights> file, ::foundation::core::ViewMut<std::byte, Brand, Extent> buffer,
             FileOffset offset) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    return detail::read_full_at_(descriptor, first_of_(::foundation::core::detail::BaseLayerRead{}, buffer),
                                 buffer.size(), offset.raw());
}

// Sets the size of the file to length bytes: the file loses each byte at
// length or after it, and a shorter file gets zero bytes up to length.  The
// call changes the bytes of the file, so it asks for the write right.  A file
// of an append open holds it, and the next append writes at the new end.
template <::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::write>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
set_file_size(Ctx const&, FileRef<Rights> file, FileOffset length) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    return detail::set_size_(descriptor, length.raw());
}

// A read and a write take the borrow of a handle of each kind that holds the
// right: a file, a socket or a perf event.  A directory holds neither right.
// The read takes the ViewMut of a frame by value, as fill does, so the read
// is the one writer of the run.
template <class Kind, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx, class Brand, std::size_t Extent>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::read>
[[nodiscard]] inline ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_full(Ctx const&, ::fixy::os::HandleRef<Kind, Rights> handle,
          ::foundation::core::ViewMut<std::byte, Brand, Extent> buffer) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(handle));
    return detail::read_full_(descriptor, first_of_(::foundation::core::detail::BaseLayerRead{}, buffer),
                              buffer.size());
}

namespace detail {

// The write of write_full for a context of the type Ctx on a handle of the kind
// Kind: the write under the write fault of a test for a context of the test
// source, and write_full_ for each other context.  The row of the kind states
// if its write can raise SIGPIPE.  The two choices are constants of the types,
// so a context of each other source compiles write_full_ alone, with no read
// of the fault, and a regular file gets no block of the signal.
template <class Ctx, class Kind>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full_of_(::foundation::os::OpenNumber descriptor, void const* first, std::size_t count) noexcept {
    constexpr ::fixy::os::detail::PipeSignal signal = ::fixy::os::detail::pipe_signal_of_(^^Kind);
    if constexpr (CtxHasTestSource<Ctx>) {
        return write_full_test_(descriptor, first, count, signal);
    } else {
        return write_full_(descriptor, first, count, signal);
    }
}

}  // namespace detail

template <class Kind, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::write>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full(Ctx const&, ::fixy::os::HandleRef<Kind, Rights> handle,
           ::foundation::core::View<std::byte const> buffer) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(handle));
    return detail::write_full_of_<Ctx, Kind>(descriptor, first_of_(::foundation::core::detail::BaseLayerRead{}, buffer),
                                             buffer.size());
}

template <class Kind, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::write>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full(Ctx const&, ::fixy::os::HandleRef<Kind, Rights> handle, ::foundation::core::TextView text) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(handle));
    return detail::write_full_of_<Ctx, Kind>(descriptor, ::foundation::core::detail::text_first_(text), text.size());
}

// Write fault of a test
//   A test makes the writes of its thread fail, as a full disk or an error of
//   the device does, so it can test the path of a failed write: the cut back
//   of an append, the remove of a temporary file, and the report of the
//   error.  WriteFaultScope::arm(test, budget, failure) starts the fault on
//   the calling thread, and the end of the scope ends it.  Under the fault,
//   the writes of write_full pass until budget bytes are out.  The write that
//   crosses the budget takes the bytes up to it (a short write), and each
//   later write gives the errno of failure, until the scope ends.  A budget of
//   zero fails the next write with no byte.
//
//   Only a context of the test source reaches the fault (CtxHasTestSource).
//   write_full reads the fault only for such a context, under if constexpr,
//   so a context of each other source compiles its write with no read of the
//   fault.  The arm takes a context that owns Test.  A thread holds one fault
//   at a time, and a second arm while a scope lives ends the process.  The
//   scope does not copy or move, so it ends on the thread that armed it.  The
//   fault covers the writes of write_full and no other call: a sync and a
//   truncate run as before, and a rename has a fault of its own (the rename
//   fault of a test).

// The error of a write under the write fault of a test.
enum class WriteFailure : std::uint8_t {
    // ENOSPC: the file system has no room for the bytes.
    no_space,
    // EIO: the device gave an error.
    device_error,
};

namespace detail {

// Starts the write fault of the calling thread with budget and failure.  A
// thread that holds a fault ends the process.
void arm_write_fault_(::foundation::core::ByteCount budget, WriteFailure failure) noexcept;

// Ends the write fault of the calling thread.
void end_write_fault_() noexcept;

}  // namespace detail

// The write fault of the calling thread, from its arm to its end (the write
// fault of a test).
class [[nodiscard]] WriteFaultScope {
public:
    // Starts the write fault of the calling thread.  A thread that holds a
    // fault ends the process.
    template <eff::IsExecCtx Ctx>
        requires eff::CtxOwnsCapability<Ctx, eff::Effect::Test>
    [[nodiscard]] static WriteFaultScope arm(Ctx const&, ::foundation::core::ByteCount budget,
                                             WriteFailure failure) noexcept {
        detail::arm_write_fault_(budget, failure);
        return WriteFaultScope{};
    }

    WriteFaultScope(WriteFaultScope const&) = delete("a scope is the one write fault of its thread: keep it where "
                                                     "the arm made it");
    WriteFaultScope(WriteFaultScope&&) = delete("a scope is the one write fault of its thread: keep it where the "
                                                "arm made it");
    WriteFaultScope& operator=(WriteFaultScope const&) = delete("a scope is the one write fault of its thread");
    WriteFaultScope& operator=(WriteFaultScope&&) = delete("a scope is the one write fault of its thread");
    ~WriteFaultScope() { detail::end_write_fault_(); }

private:
    constexpr WriteFaultScope() noexcept = default;
};

// Rename fault of a test
//   A test makes the next rename of its thread fail with a stated errno, so it
//   can test the path of a failed rename: the error of a file system with no
//   RENAME_NOREPLACE, a full disk, or an error of the device.
//   RenameFaultScope::arm(test, failure) starts the fault on the calling
//   thread.  The next rename of commit_atomic or commit_atomic_at gives the
//   errno of failure and makes no system call, and the fault is then spent, so
//   a rename after it runs as before.  The end of the scope ends a fault that
//   no rename spent.
//
//   Only a context of the test source reaches the fault (CtxHasTestSource), as
//   for the write fault of a test: the two rename doors read the fault only
//   for such a context, under if constexpr.  The arm takes a context that owns
//   Test.  A thread holds one rename fault at a time, and a second arm while a
//   scope lives ends the process.  The scope does not copy or move.  The
//   durable replace renames through commit_atomic_at, so the fault reaches it.

// The error of the next rename under the rename fault of a test.
enum class RenameFailure : std::uint8_t {
    // EINVAL: the file system has no RENAME_NOREPLACE.
    not_supported,
    // ENOSPC: the file system has no room for the new entry.
    no_space,
    // EIO: the device gave an error.
    device_error,
};

namespace detail {

// Starts the rename fault of the calling thread with failure.  A thread that
// holds a rename fault ends the process.
void arm_rename_fault_(RenameFailure failure) noexcept;

// Ends the rename fault of the calling thread.
void end_rename_fault_() noexcept;

}  // namespace detail

// The rename fault of the calling thread, from its arm to its end (the rename
// fault of a test).
class [[nodiscard]] RenameFaultScope {
public:
    // Starts the rename fault of the calling thread.  A thread that holds a
    // rename fault ends the process.
    template <eff::IsExecCtx Ctx>
        requires eff::CtxOwnsCapability<Ctx, eff::Effect::Test>
    [[nodiscard]] static RenameFaultScope arm(Ctx const&, RenameFailure failure) noexcept {
        detail::arm_rename_fault_(failure);
        return RenameFaultScope{};
    }

    RenameFaultScope(RenameFaultScope const&) = delete("a scope is the one rename fault of its thread: keep it "
                                                       "where the arm made it");
    RenameFaultScope(RenameFaultScope&&) = delete("a scope is the one rename fault of its thread: keep it where "
                                                  "the arm made it");
    RenameFaultScope& operator=(RenameFaultScope const&) = delete("a scope is the one rename fault of its thread");
    RenameFaultScope& operator=(RenameFaultScope&&) = delete("a scope is the one rename fault of its thread");
    ~RenameFaultScope() { detail::end_rename_fault_(); }

private:
    constexpr RenameFaultScope() noexcept = default;
};

// The read-only open, spelled once.
using read_only = ::fixy::atom::fs::mode<open_mode::ReadOnly>;

// Reads the whole file at path under dir, and puts its bytes after the
// characters of text.  It gives the count of the bytes, efbig when they do
// not fit below the maximum of text, or enomem when the host gives no storage
// for a growth of text.  The file comes from outside the program, so a size
// that the host cannot hold is an error of the read, and never the end of the
// process.  The allocation capability shows the growth of text at the call.
// A failed read leaves the bytes that it put before the failure in text, and
// a caller treats them as no file.  Complexity: linear in the size of the
// file.
template <class Marker, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsHandleCall<Ctx, Rights, ::fixy::os::RightSet::lookup>
          && ::foundation::core::AllocationCapability<Marker>
[[nodiscard]] inline ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_whole_at(Ctx const& ctx, Marker allocation, DirectoryRef<Rights> dir, ::foundation::core::CText path,
              ::foundation::core::GrowText& text) noexcept {
    return mint_file_at<read_only>(ctx, dir, path)
        .and_then([allocation, &text](Linear<FileOf<read_only>> opened) noexcept
                      -> ::foundation::core::Result<std::size_t, ::foundation::os::Errno> {
            FileOf<read_only> const file = std::move(opened).consume();
            CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file.ref()));
            return detail::read_all_into_(descriptor, allocation, text);
        });
}

// Durable replace
//   replace_file_at puts new bytes in place of the file name under dir in four
//   steps.  It writes the bytes to a temporary file of its own under dir, it
//   syncs the data of that file, it renames that file onto name, and it syncs
//   dir.  So a reader of name sees the whole old file or the whole new file,
//   also after a crash at each step.  A crash before the rename leaves the old
//   file whole, and the temporary file stays.  A step that gives an error
//   removes the temporary file and gives that error, and the old file stays
//   whole.  An error of the last sync comes after the rename: the new file is
//   at name, but its entry is not sure to be on the disk.  The sync of dir is
//   part of the commit, because the rename returns before its entry reaches
//   the disk.  A truncate and a write of the file in place is no alternative:
//   a crash between them leaves the file empty or cut.
//
//   The commit of the door is a tag of fixy::fs::atomicity.  With Rename,
//   the rename replaces each entry at name, and the door gives Unit.  With
//   RenameAt2NoReplace, the rename keeps an entry at name: the door then
//   removes its own temporary file and gives ReplaceOutcome::kept_entry, and
//   it gives ReplaceOutcome::written when it made the entry.  A file system
//   with no RENAME_NOREPLACE gives einval, and the door passes it through
//   with no plain rename in its place, as commit_atomic_at does: the caller
//   chose the keep, and a rename that replaces would break it.
//
//   The temporary name is name, ".tmp-" and two hexadecimal digits.  The open
//   of a temporary name is exclusive, so a name that another writer or a crash
//   holds gives eexist, and the door tries the next name.  So each writer has
//   a temporary file of its own, and two writers of one name cannot cut the
//   file of each other.  After
//   kReplaceTries names in use, the door gives eexist.  So name and seven
//   characters must fit in one entry of the file system.  name is one final
//   name: a name that is empty, that holds a slash, or that is "." or ".."
//   gives einval.  The new file has the permission bits
//   owner_read_write_others_read.  The bytes are a View of bytes or the
//   characters of a TextView, the buffers that write_full takes.
//
//   replace_file takes the sanitized path of the file.  It opens the
//   directory part of the path with the slash after it, so a symbolic link at
//   the last part of the directory part opens as the directory of its target.
//   A path with no directory part takes the current directory.  A path whose
//   final name is a directory, such as "/", gives eisdir.
//
//   Complexity: one open for each temporary name in use, then one write, two
//   syncs and one rename.

// The count of the temporary names that a replace tries (the durable replace).
inline constexpr std::uint64_t kReplaceTries = 64;

// What the keep commit of a durable replace did at the name (the durable
// replace).
enum class ReplaceOutcome : std::uint8_t {
    // The new file is at the name.
    written,
    // An entry was at the name, and the door kept it.  The door removed its
    // own temporary file.
    kept_entry,
};

// A commit of a durable replace: Rename replaces the entry at the name, and
// RenameAt2NoReplace keeps it.
template <typename Commit>
concept ReplaceCommit =
    std::is_same_v<Commit, atomicity::Rename> || std::is_same_v<Commit, atomicity::RenameAt2NoReplace>;

// The gate of a replace with the commit Commit under a directory with the
// rights Held (the durable replace): the exclusive open of the temporary file
// under the directory, the rename onto the name and the remove after an
// error, and the sync of the directory.
template <typename Ctx, typename Commit, ::fixy::os::RightSet Held>
concept CtxFitsReplaceAt =
    ReplaceCommit<Commit> && CtxFitsFileMintAt<Ctx, Held, ::fixy::atom::fs::mode<open_mode::WriteExclusive>>
    && CtxFitsCommitAtomicAt<Ctx, Commit, Held> && CtxFitsDirectorySync<Ctx, sync_op::FsyncParentDir, Held>;

// The gate of a replace of a path: a replace that replaces, under the
// directory of the path.
template <typename Ctx>
concept CtxFitsReplace = CtxFitsReplaceAt<Ctx, atomicity::Rename, directory_rights>;

// The result of a durable replace with the commit Commit: Unit for Rename,
// and the ReplaceOutcome for RenameAt2NoReplace.
template <ReplaceCommit Commit>
using ReplaceResult = ::foundation::core::Result<
    std::conditional_t<std::is_same_v<Commit, atomicity::Rename>, ::foundation::core::Unit, ReplaceOutcome>,
    ::foundation::os::Errno>;

namespace detail {

// True when name is one final name: it is not empty, it holds no slash, and it
// is not "." or "..".
[[nodiscard]] constexpr bool is_one_final_name_(::foundation::core::TextView name) noexcept {
    return name.size() != 0 && ::foundation::core::find(name, '/').is_none()
        && name != ::foundation::core::TextView{"."} && name != ::foundation::core::TextView{".."};
}

// Durable replace with the commit Commit, with the write of the temporary
// file in write.  write(file) writes the bytes to file, the borrow of the
// temporary file, and gives the result of the write.  replace_file_at gives a
// write that calls write_full.  A test gives a write of its own, such as one
// that stops after a part of the bytes.  The keep commit gives kept_entry for
// an entry at name, and the replace commit never gives it.
template <ReplaceCommit Commit, class Ctx, ::fixy::os::RightSet Rights, class Write>
[[nodiscard]] ::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno>
replace_file_steps_(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name, Write&& write) noexcept {
    namespace core = ::foundation::core;
    using ::foundation::os::Errno;
    using Exclusive = ::fixy::atom::fs::mode<open_mode::WriteExclusive>;
    using Step = core::Result<core::Unit, Errno>;
    using Placed = core::Result<ReplaceOutcome, Errno>;
    if (!is_one_final_name_(name.view())) return core::err(Errno::einval);
    core::Option<Placed> ended{};
    for (std::uint64_t attempt = 0; attempt < kReplaceTries && ended.is_none(); ++attempt) {
        ::foundation::os::PathText<kPathBytes> temporary{};
        bool const is_named = temporary.append(name).is_ok() && temporary.append(core::TextView{".tmp-"}).is_ok()
                           && temporary.append_hex<2>(attempt).is_ok();
        if (!is_named) return core::err(Errno::enametoolong);
        // No value: another writer or a crash holds the name, and the door tries the next one.
        ended = mint_file_at<Exclusive>(ctx, dir, temporary.c_text())
                    .match(
                        [&](Linear<FileOf<Exclusive>> opened) noexcept -> core::Option<Placed> {
                            Step done{core::Unit{}};
                            {
                                // The scope closes the temporary file before the rename.
                                FileOf<Exclusive> const file = std::move(opened).consume();
                                done = write(file.ref());
                                if (done.is_ok()) {
                                    done = sync<sync_op::Fdatasync>(ctx, file.ref());
                                }
                            }
                            // An entry at name refuses the rename of the keep
                            // commit with eexist.  Only that error of that rename
                            // keeps the entry: an error of the write or of the
                            // sync, and each error of the replace commit, is the
                            // error of the door.
                            bool is_kept = false;
                            if (done.is_ok()) {
                                done = commit_atomic_at<Commit>(ctx, dir, temporary.c_text(), name);
                                if constexpr (std::is_same_v<Commit, atomicity::RenameAt2NoReplace>) {
                                    is_kept = done.is_err_and(
                                        [](Errno const& error) noexcept { return error == Errno::eexist; });
                                }
                            }
                            if (done.is_err()) {
                                static_cast<void>(unlink_at(ctx, dir, temporary.c_text()).is_ok());
                                if (is_kept) {
                                    return core::Option<Placed>::some(Placed{ReplaceOutcome::kept_entry});
                                }
                                return core::Option<Placed>::some(Placed{core::err(done.err().value_or(Errno::eio))});
                            }
                            return core::Option<Placed>::some(sync<sync_op::FsyncParentDir>(ctx, dir).map(
                                [](core::Unit) noexcept { return ReplaceOutcome::written; }));
                        },
                        [](Errno error) noexcept -> core::Option<Placed> {
                            if (error == Errno::eexist) return core::none;
                            return core::Option<Placed>::some(Placed{core::err(error)});
                        });
    }
    // The first try that ends the replace gives its end.  With no end, each
    // name of the tries was held, and the door gives eexist.
    return std::move(ended).value_or(Placed{core::err(Errno::eexist)});
}

// The result of a durable replace with the commit Commit from the placement
// of its steps.  The replace commit gives Unit, because it never keeps an
// entry.
template <ReplaceCommit Commit>
[[nodiscard]] constexpr ReplaceResult<Commit>
replace_result_(::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno> placed) noexcept {
    if constexpr (std::is_same_v<Commit, atomicity::Rename>) {
        return std::move(placed).map([](ReplaceOutcome) noexcept { return ::foundation::core::Unit{}; });
    } else {
        return placed;
    }
}

}  // namespace detail

// Puts bytes in place of the file name under dir with the commit Commit (the
// durable replace).  Not a mint: the door writes and renames files, and it
// gives no handle.
template <ReplaceCommit Commit, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsReplaceAt<Ctx, Commit, Rights>
[[nodiscard]] inline ReplaceResult<Commit> replace_file_at(Ctx const& ctx, DirectoryRef<Rights> dir,
                                                           ::foundation::core::CText name,
                                                           ::foundation::core::View<std::byte const> bytes) noexcept {
    return detail::replace_result_<Commit>(detail::replace_file_steps_<Commit>(
        ctx, dir, name, [&ctx, bytes](auto file) noexcept { return write_full(ctx, file, bytes); }));
}

// Puts the characters of text in place of the file name under dir with the
// commit Commit (the durable replace).
template <ReplaceCommit Commit, ::fixy::os::RightSet Rights, eff::IsExecCtx Ctx>
    requires CtxFitsReplaceAt<Ctx, Commit, Rights>
[[nodiscard]] inline ReplaceResult<Commit> replace_file_at(Ctx const& ctx, DirectoryRef<Rights> dir,
                                                           ::foundation::core::CText name,
                                                           ::foundation::core::TextView text) noexcept {
    return detail::replace_result_<Commit>(detail::replace_file_steps_<Commit>(
        ctx, dir, name, [&ctx, text](auto file) noexcept { return write_full(ctx, file, text); }));
}

// Puts bytes in place of the file at path (the durable replace).  The parts of
// a sanitized path hold no ".." part and no zero, so the directory part passes
// the check of sanitize_path.
template <eff::IsExecCtx Ctx>
    requires CtxFitsReplace<Ctx>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
replace_file(Ctx const& ctx, Path<tags::source::Sanitized> const& path,
             ::foundation::core::View<std::byte const> bytes) noexcept {
    namespace core = ::foundation::core;
    core::TextView const text = path.value().c_text().view();
    detail::FinalSplit const split = detail::split_final_name_(text);
    if (split.is_whole) return core::err(::foundation::os::Errno::eisdir);
    core::TextView const parent = split.parent.size() == 0 ? core::TextView{"."} : split.parent;
    ::foundation::os::PathText<kPathBytes> name{};
    name.append(text.window(split.final_at, text.size() - split.final_at).expect("the final name is in the path"))
        .expect("a part of a path fits a path");
    CRUCIBLE_TRY(directory,
                 open_directory(ctx, sanitize_path(mint_tagged<tags::source::External>(parent))
                                         .expect("the directory part of a sanitized path passes the check")));
    return replace_file_at<atomicity::Rename>(ctx, directory.ref(), name.c_text(), bytes);
}

// The durable and atomic_write atoms only declare intent.  The mint
// opens the file.  The caller still calls sync<Fsync> after writing and
// then commit_atomic<Rename> to move the result into place.
template <eff::IsExecCtx Ctx>
    requires CtxFitsFileMint<Ctx, ::fixy::atom::fs::mode<open_mode::WriteTruncate>,
                             ::fixy::atom::fs::durable<sync_op::Fsync>,
                             ::fixy::atom::fs::atomic_write<atomicity::Rename>>
[[nodiscard]] inline ::foundation::core::Result<Linear<FileOf<::fixy::atom::fs::mode<open_mode::WriteTruncate>>>,
                                                ::foundation::os::Errno>
mint_durable_truncate_file(Ctx const& ctx, Path<tags::source::Sanitized> const& path,
                           FileMode perms = FileMode::owner_read_write_others_read) noexcept {
    return mint_file<::fixy::atom::fs::mode<open_mode::WriteTruncate>, ::fixy::atom::fs::durable<sync_op::Fsync>,
                     ::fixy::atom::fs::atomic_write<atomicity::Rename>>(ctx, path, perms);
}

// O_DSYNC makes each write(2) return only once the data is on stable
// storage, but not the metadata.  The durable<Fdatasync> atom declares
// that the caller still calls sync<Fdatasync> between batches to cover
// the metadata.
//
// There is no atomic_write atom.  An append-only file has no
// tmp-to-target rename phase.  The file is the target.
template <eff::IsExecCtx Ctx>
    requires CtxFitsFileMint<Ctx, ::fixy::atom::fs::mode<open_mode::WriteAppend>,
                             ::fixy::atom::fs::durable<sync_op::Fdatasync>, ::fixy::atom::fs::with_flag<flag::DataSync>>
[[nodiscard]] inline ::foundation::core::Result<Linear<FileOf<::fixy::atom::fs::mode<open_mode::WriteAppend>>>,
                                                ::foundation::os::Errno>
mint_durable_append_file(Ctx const& ctx, Path<tags::source::Sanitized> const& path,
                         FileMode perms = FileMode::owner_read_write_others_read) noexcept {
    return mint_file<::fixy::atom::fs::mode<open_mode::WriteAppend>, ::fixy::atom::fs::durable<sync_op::Fdatasync>,
                     ::fixy::atom::fs::with_flag<flag::DataSync>>(ctx, path, perms);
}

}  // namespace fixy::fs

namespace fixy::fs::detail::fs_surface_invariants {

// Every tag the four fixy::fs namespaces declare is known to the concept
// that gates it.  Each concept reads a closed table or a closed list, so
// this walk is the check that each declared tag has a row.
//
// These five walks stay in this header, and the other checks are in its
// check file.  Each walk calls the lookup of its table or its list in each
// translation unit that includes this header.  fixy/os/AtomPack.h says
// why that call must come before the code of the includer.
static_assert(::fixy::atom_pack::every_tag_in_satisfies<^^::fixy::fs::open_mode,
                                                        [](std::meta::info mode_tag) consteval {
                                                          return ::fixy::atom_pack::has_row(open_mode_table, mode_tag);
                                                        }>(),
              "fixy/os/Fs.h: a tag in fixy::fs::open_mode has no row in open_mode_table.");
static_assert(::fixy::atom_pack::every_tag_in_satisfies<^^::fixy::fs::open_mode,
                                                        [](std::meta::info mode_tag) consteval {
                                                          return ::fixy::atom_pack::has_row(open_mode_rights_table,
                                                                                            mode_tag);
                                                        }>(),
              "fixy/os/Fs.h: a tag in fixy::fs::open_mode has no row in open_mode_rights_table.");
static_assert(::fixy::atom_pack::every_tag_in_satisfies<^^::fixy::fs::flag,
                                                        [](std::meta::info flag_tag) consteval {
                                                          return ::fixy::atom_pack::has_row(flag_table, flag_tag);
                                                        }>(),
              "fixy/os/Fs.h: a tag in fixy::fs::flag has no row in flag_table.");
static_assert(::fixy::atom_pack::every_tag_in_satisfies<^^::fixy::fs::sync_op,
                                                        [](std::meta::info sync_tag) consteval {
                                                          return ::fixy::atom_pack::names_tag(sync_op_tags, sync_tag);
                                                        }>(),
              "fixy/os/Fs.h: a tag in fixy::fs::sync_op is missing from sync_op_tags.");
static_assert(::fixy::atom_pack::every_tag_in_satisfies<^^::fixy::fs::atomicity,
                                                        [](std::meta::info commit_tag) consteval {
                                                          return ::fixy::atom_pack::names_tag(atomicity_tags,
                                                                                              commit_tag);
                                                        }>(),
              "fixy/os/Fs.h: a tag in fixy::fs::atomicity is missing from atomicity_tags.");

}  // namespace fixy::fs::detail::fs_surface_invariants
