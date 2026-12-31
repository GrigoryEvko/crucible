#pragma once

// The file syscalls: open, the two syncs, the atomic commit, and the
// directory descriptor that flushes an entry.  The typed face of the root set
// of foundation/os/RootSet.h: its plan, its mints, the keys of its roots and
// the location of a path of a caller beneath one of them.  The removal of a
// tree under a directory, the owner of a temporary directory that removes its
// tree at its end, and the sweep of the temporary trees of ended processes.
// The durable replace of a file through a temporary file, a sync and a
// rename.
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
//     character device has its own kind and its own mints.  The error is
//     outside data, so it depends on the release of the kernel.  A kernel
//     with OPENAT2_REGULAR (7.2) refuses in the open with eftype, also for a
//     symbolic link at the last part, where an older kernel gives eloop.  An
//     older kernel also opens a FIFO before the refusal, so the open of a FIFO
//     with no peer waits for its peer (the opened descriptor of
//     fixy/os/Fd.h).  A mode that writes also makes a file, so a directory
//     gives eisdir on each kernel.
//
//  5. open_directory takes a context and a sanitized path, so the path
//     discipline and the effect row reach it as they reach each other
//     call in the family.
//
//  6. The two durable mints carry a requires-clause of their own and do
//     not rely on the one inside mint_file_at.  A constraint failure a
//     layer down is a hard error at the call site.

#include <fixy/os/Path.h>
#include <fixy/Qtt.h>
#include <fixy/atoms/Os.h>
#include <fixy/os/AtomPack.h>
#include <fixy/os/Args.h>
#include <fixy/os/Fd.h>
#include <fixy/os/ForeignDescriptor.h>
#include <fixy/os/Handle.h>
#include <fixy/os/Process.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/algebra/Graded.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Grow.h>
#include <foundation/core/Heap.h>
#include <foundation/core/KeyedHash.h>
#include <foundation/core/Parse.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/PathText.h>
#include <foundation/os/ProcessPath.h>
#include <foundation/os/RootSet.h>
#include <foundation/reflect/Members.h>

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
// remove of an entry, the sync that flushes its entries, and a listing of
// its entries.
inline constexpr ::fixy::os::RightSet directory_rights = ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::create
                                                       | ::fixy::os::RightSet::remove | ::fixy::os::RightSet::sync
                                                       | ::fixy::os::RightSet::list;

// The handle of a directory with the rights Rights.  A directory that
// open_directory_at opens beneath a directory holds the rights of that
// directory and no other right, so a child never holds more than its parent.
template <::fixy::os::RightSet Rights>
using DirectoryHandleOf = ::fixy::os::Handle<::fixy::os::kind::Directory, Rights>;

// The handle of a directory with each right of a directory.
using DirectoryHandle = DirectoryHandleOf<directory_rights>;

// The rights of a root that a reader opens: a lookup of a path beneath it
// and a listing of its entries, and no create, no remove and no sync (the
// root set).
inline constexpr ::fixy::os::RightSet read_root_rights = ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::list;

// True when Rights names one right of a directory or more, and no right that
// a directory lacks: the rights that a root of a set can hold (the root set).
template <::fixy::os::RightSet Rights>
concept RootRights = Rights != ::fixy::os::RightSet::none && ::fixy::os::HoldsRights<directory_rights, Rights>;

// The handle of a directory with the rights Rights, which open_root of the
// root set gives.
template <::fixy::os::RightSet Rights>
    requires RootRights<Rights>
using RootHandle = ::fixy::os::Handle<::fixy::os::kind::Directory, Rights>;

// The handle of a root that a reader opens.
using ReadRootHandle = RootHandle<read_root_rights>;

// The rights of the temporary directory of the host as a root of a set: the
// lookup and the listing of its entries, the make of a temporary directory
// under it, the remove of the tree of an ended process, and the sync of a
// durable file beneath it.  A directory that a door opens beneath the root
// holds these rights and no other, so a temporary directory under it holds
// each right of a directory.
inline constexpr ::fixy::os::RightSet tmp_root_rights = ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::create
                                                      | ::fixy::os::RightSet::remove | ::fixy::os::RightSet::sync
                                                      | ::fixy::os::RightSet::list;

// The rights of the host root Root in each set (the root set): the rights of a
// reader for proc, dev and sys, and tmp_root_rights for tmp.
template <::foundation::os::HostRoot Root>
inline constexpr ::fixy::os::RightSet host_root_rights =
    Root == ::foundation::os::HostRoot::tmp ? tmp_root_rights : read_root_rights;

// The word of the rights rights in a set (RootRightsWord of
// foundation/os/RootSet.h).
[[nodiscard]] constexpr ::foundation::os::RootRightsWord rights_word_of(::fixy::os::RightSet rights) noexcept {
    return ::foundation::os::RootRightsWord{std::to_underlying(rights)};
}

// The handle of a file with no name.
using TemporaryFile = ::fixy::os::Handle<::fixy::os::kind::File, temporary_file_rights>;

// The rights of sealed memory: a shared map, which reads and writes it.
inline constexpr ::fixy::os::RightSet sealed_memory_rights =
    ::fixy::os::RightSet::read | ::fixy::os::RightSet::write | ::fixy::os::RightSet::map;

// The handle of sealed memory (the sealed memory below).
using SealedMemory = ::fixy::os::Handle<::fixy::os::kind::SealedMemory, sealed_memory_rights>;

// The rights of a file with fs-verity: a read, a positioned read and a map.
// No right writes, and the kernel refuses each write of such a file.
inline constexpr ::fixy::os::RightSet verity_file_rights =
    ::fixy::os::RightSet::read | ::fixy::os::RightSet::seek | ::fixy::os::RightSet::map;

// The handle of a file with fs-verity (the file with fs-verity below).
using VerityFile = ::fixy::os::Handle<::fixy::os::kind::VerityFile, verity_file_rights>;

// The rights of immutable memory: a read and a map.  The seals refuse each
// write.
inline constexpr ::fixy::os::RightSet immutable_memory_rights = ::fixy::os::RightSet::read | ::fixy::os::RightSet::map;

// The handle of immutable memory (the immutable memory below).
using ImmutableMemory = ::fixy::os::Handle<::fixy::os::kind::ImmutableMemory, immutable_memory_rights>;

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

// The keys of the calls under a directory (the keys of the file calls of
// fixy/os/Fd.h).  Each call opens the directory part of its path beneath the
// directory, so each set holds the key of openat2.
using UnlinkKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::unlinkat>;
using MakeDirectoryKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::mkdirat>;
// The keys of the make of a root of a set from / (the root set): the open of
// each part beneath its parent, the make of a missing part, and the sync of
// the parent of a part that the make made, with its identity (DirectorySyncKeys).
using MadeRootKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::mkdirat,
                        ::fixy::atom::syscall::SyscallId::fsync, ::fixy::atom::syscall::SyscallId::fstat>;
// The keys of the sync of a directory: the sync, and the read of the identity that a
// failed sync leaves in the set of the process (the failed sync of a directory).
using DirectorySyncKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::fsync, ::fixy::atom::syscall::SyscallId::fstat>;
using RenameKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::renameat>;
using RenameFlagKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::renameat2>;
using FileRightsKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::fchown, ::fixy::atom::syscall::SyscallId::fchmod>;
using OwnerReadKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::fstat>;
// The keys of the exclusive name of a durable file (make_exclusive_name_): the open and
// the read of the file of the kernel that gives a random name.
using ExclusiveNameKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::read>;

// The keys of the calls on an open descriptor: the syncs, the read, the
// write, the read at an offset, the status read and the change of the size,
// and the link of a file with no name.
using SyncDataKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::fdatasync>;
using SyncAllKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::fsync>;
using ReadKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::read>;
using WriteKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::write>;
using ReadAtKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::pread>;
using StatusReadKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::fstat>;
using FileSystemKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::fstatfs>;
using SizeSetKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::ftruncate>;
using LinkKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::linkat>;

// The rights of the duplicate of the proc root of a set (ProcRoot): the lookup of
// self/fd/N and of the random name of the kernel beneath it, and no other right.
inline constexpr ::fixy::os::RightSet proc_root_rights = ::fixy::os::RightSet::lookup;

// The borrow of the directory of a proc root, with the lookup right alone.
using ProcRootDirectoryRef = ::fixy::os::HandleRef<::fixy::os::kind::Directory, proc_root_rights>;

class RootDoor;
class ProcRoot;

// The borrow of a proc root (ProcRoot), which the mint and the commit doors of a
// durable file take.  Only ProcRoot::ref makes one, so no other directory stands in
// for the proc root.  The borrow fails closed when its ProcRoot ends, as each
// HandleRef does.
class ProcRootRef final {
public:
    // The borrow of the directory of the proc root.
    [[nodiscard]] constexpr ProcRootDirectoryRef directory() const noexcept { return directory_; }

private:
    friend class ProcRoot;

    explicit constexpr ProcRootRef(ProcRootDirectoryRef directory) noexcept : directory_{directory} {}

    ProcRootDirectoryRef directory_;
};

// The duplicate of the proc root of a set, close on exec, with the lookup
// right alone (open_proc_root).  The link of a file with no name falls back
// to the magic link self/fd/N of its descriptor beneath it (link_through_proc
// of foundation/os/ProcessPath.h), and the exclusive name of a durable file comes from
// sys/kernel/random/uuid beneath it.  An owner that commits durable files and
// holds no set, such as the Cipher, keeps one.  Only open_proc_root makes one,
// from the proc root of a set, so the duplicate names that root and no other
// directory.
class ProcRoot final {
public:
    ProcRoot(ProcRoot&&) noexcept = default;
    ProcRoot& operator=(ProcRoot&&) noexcept = default;
    ProcRoot(ProcRoot const&) = delete("a proc root owns its descriptor, so a copy would close it twice");
    ProcRoot& operator=(ProcRoot const&) = delete("a proc root owns its descriptor, so a copy would close it twice");
    ~ProcRoot() = default;

    // The borrow of the proc root.  Complexity: one acquire load.
    [[nodiscard]] ProcRootRef ref() const& noexcept { return ProcRootRef{directory_.ref()}; }
    void ref() const&& = delete("the borrow of a temporary proc root dangles at the end of the full expression");

private:
    friend class RootDoor;

    explicit ProcRoot(RootHandle<proc_root_rights>&& directory) noexcept : directory_{std::move(directory)} {}

    RootHandle<proc_root_rights> directory_;
};

// The key of the link of a file with no name, the tags of its fallback, and
// the borrow of the proc root that the fallback links beneath through the
// magic link of the descriptor (link_through_proc of
// foundation/os/ProcessPath.h).  The commit of a durable file makes them from
// its context and the proc root of its caller.
struct LinkKeys {
    LinkKey key;
    ::foundation::core::IO io;
    ::foundation::core::Block block;
    ProcRootRef proc;
};

// The keys of the make of sealed memory: the memory file, its pages and its
// seals.
using SealedMemoryKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::memfd_create, ::fixy::atom::syscall::SyscallId::fallocate,
                        ::fixy::atom::syscall::SyscallId::fcntl>;

// The keys of the make of immutable memory: the memory file, the write of its
// bytes, and its seals.
using ImmutableMemoryKeys =
    ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::memfd_create, ::fixy::atom::syscall::SyscallId::write,
                        ::fixy::atom::syscall::SyscallId::fcntl>;

// The key of the adopt of immutable memory: the read of the seals and the
// second number.
using ImmutableAdoptKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::fcntl>;

// The seals of immutable memory: no write, no decrease and no increase of the
// size, and no later seal (the immutable memory below).
inline constexpr unsigned int immutable_memory_seals = ::foundation::os::kSealWrite | ::foundation::os::kSealShrink
                                                     | ::foundation::os::kSealGrow | ::foundation::os::kSealSeal;

// The verdict of the seals of a memory file as immutable memory: the unit when
// they hold each seal of immutable_memory_seals, and eperm when they lack one.
// F_SEAL_FUTURE_WRITE does not stand for F_SEAL_WRITE, because it leaves an
// earlier writable map.  Complexity: one compare.
[[nodiscard]] constexpr ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
judge_immutable_seals(unsigned int seals) noexcept {
    if ((seals & immutable_memory_seals) != immutable_memory_seals) {
        return ::foundation::core::err(::foundation::os::Errno::eperm);
    }
    return ::foundation::core::Unit{};
}

// The call that a rename fault of a test refuses: the call that makes the entry
// of a commit, the last look at the log before the exchange of set_log_aside_at, or
// that exchange of two names.
enum class RenameCall : std::uint8_t {
    entry,
    last_look,
    exchange,
};

// The call that a sync fault of a test refuses: the sync of a durable file, the
// sync of the directory after the entry of its commit, or the sync of the
// directory after the exchange of set_log_aside_at.
enum class SyncCall : std::uint8_t {
    file,
    entry,
    exchange,
};

namespace detail {

// The file calls of the door file src/fixy/os/Fs.cpp.  Each call takes a
// descriptor or a path that a zero ends, and it gives the error of the
// kernel in its Result.  A call that a signal interrupts starts again, and
// each other error returns.  A descriptor is an open number (the open number
// of foundation/os/Errno.h): the door of a call reads the number of its borrow
// one time (HandleDoor::number_of of fixy/os/Handle.h), and the borrow of a
// closed handle gives EBADF there with no system call.  The directory is the
// descriptor of a directory, and a call reads path relative to it.  No call
// here reads a path relative to the current directory: an absolute path goes
// through foundation/os/ProcessPath.h.

// Flushes the data of descriptor, with the metadata that a read of the data
// needs (fdatasync).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync_data_(SyncDataKey key, ::foundation::os::OpenNumber descriptor) noexcept;

// Flushes the data and all the metadata of descriptor (fsync).  On a
// descriptor of a directory, the flush writes the entries of the directory.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync_all_(SyncAllKey key, ::foundation::os::OpenNumber descriptor) noexcept;

// Opens path beneath directory with the flags word of openat2 of
// foundation/os/OpenFlags.h, and gives the descriptor (openat2 with
// RESOLVE_BENEATH and RESOLVE_NO_MAGICLINKS).  A path that leaves the
// directory gives exdev, and a magic link of procfs gives eloop.  The door
// gives mode to the kernel only when flags holds kOpenCreate or
// kOpenTemporary.  It tries again after eagain, as open_beneath_steps_ tells.
// FileDoor is the one caller that keeps the descriptor.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
open_beneath_(BeneathOpenKey key, int directory, char const* path, ::foundation::os::OpenHowFlags flags,
              std::uint32_t mode) noexcept;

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
        ::foundation::linear::call_lent(step).match(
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
unlink_beneath_(UnlinkKeys keys, int directory, ::foundation::core::CText path) noexcept;

// Makes the directory path beneath directory with the permission bits mode
// (mkdirat of the final name).  An entry at path gives eexist.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
make_directory_beneath_(MakeDirectoryKeys keys, int directory, ::foundation::core::CText path,
                        std::uint32_t mode) noexcept;

// The number of the root at the parts root beneath top, made part by part
// beneath top, the number of the longest existing prefix of the path of the
// root, which the call takes and ends (the made root of the root set).  Each
// part opens beneath its parent with O_NOFOLLOW, so no part is a link, also a
// part that appears as a link after the open of top: a part in the middle
// opens with O_PATH, and needs only the search right, and the root opens for a
// read.  A missing part is made with the permission bits mode, and its parent
// is synced, so the new entry is on the disk.  A failure between the make and
// the end of the sync counts as a failed sync of the parent.  A part that is
// there under a parent whose sync failed gives eio, and so does a top with such
// a directory above it.  An empty root gives top.  The
// first error ends the make, and the parts that it made stay.  Complexity: one
// open for each part, and one make, one open and one sync more for each part
// that the make makes.
[[nodiscard]] ::foundation::core::Result<::foundation::os::OpenNumber, ::foundation::os::Errno>
make_root_beneath_(MadeRootKeys keys, ::foundation::os::OpenNumber top, ::foundation::core::TextView root,
                   std::uint32_t mode) noexcept;

// Renames from to to, the two beneath directory, and replaces a file at to
// (renameat of the two final names).  When the two directory parts are the
// same text, the door opens that directory one time.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
rename_replacing_beneath_(RenameKeys keys, int directory, ::foundation::core::CText from,
                          ::foundation::core::CText to) noexcept;

// The sync call of the op SyncOp: fdatasync for Fdatasync, and fsync for
// Fsync and FsyncParentDir.
template <class SyncOp>
inline constexpr ::fixy::atom::syscall::SyscallId sync_call_v =
    std::is_same_v<SyncOp, sync_op::Fdatasync> ? ::fixy::atom::syscall::SyscallId::fdatasync
                                               : ::fixy::atom::syscall::SyscallId::fsync;

// The rename call of the atomicity Atomicity: renameat for Rename, and
// renameat2 for RenameAt2NoReplace.
template <class Atomicity>
inline constexpr ::fixy::atom::syscall::SyscallId rename_call_v =
    std::is_same_v<Atomicity, atomicity::Rename> ? ::fixy::atom::syscall::SyscallId::renameat
                                                 : ::fixy::atom::syscall::SyscallId::renameat2;

// The keys of the rename of the atomicity Atomicity beneath a directory.
template <class Atomicity>
using RenameKeysOf = ::fixy::GrantKeySet<::fixy::atom::syscall::SyscallId::openat2, rename_call_v<Atomicity>>;

// The rename of rename_replacing_beneath_, which gives eexist when a file is
// at to (renameat2 with RENAME_NOREPLACE).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
rename_no_replace_beneath_(RenameFlagKeys keys, int directory, ::foundation::core::CText from,
                           ::foundation::core::CText to) noexcept;

// Exchanges the names of the entries first and second beneath directory in one
// step (renameat2 with RENAME_EXCHANGE).  Each of the two files keeps a name at
// each time.  A name with no entry gives enoent, and a file system with no
// exchange gives einval.  An error changes nothing.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
exchange_names_beneath_(RenameFlagKeys keys, int directory, ::foundation::core::CText first,
                        ::foundation::core::CText second) noexcept;

// True when path names an entry beneath directory, and false when no entry
// has the name.  The door opens the whole path with O_PATH and O_NOFOLLOW
// beneath the directory, and it closes the descriptor.  So it reads no data,
// and a symbolic link at the last part is an entry that the door does not
// follow.
[[nodiscard]] ::foundation::core::Result<bool, ::foundation::os::Errno>
has_entry_beneath_(BeneathOpenKey key, int directory, ::foundation::core::CText path) noexcept;

// Reads each byte of descriptor from its offset to the end of the file, and
// puts the bytes after the characters of text.  It gives the count of the
// bytes, efbig when they do not fit below the maximum of text, or enomem when
// the host gives no storage for a growth of text (GrowText::try_append).
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_all_into_(ReadKey key, ::foundation::os::OpenNumber descriptor, ::foundation::core::Alloc allocation,
               ::foundation::core::GrowText& text) noexcept;

// Reads into the count bytes at first until they are full or the file ends,
// and gives the count of the bytes that it read (read_full_steps_).
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_full_(ReadKey key, ::foundation::os::OpenNumber descriptor, void* first, std::size_t count) noexcept;

// Writes the count bytes at first (write_full_steps_).  For a descriptor whose
// write can_raise SIGPIPE, the signal is blocked for the call: a write to a
// socket with no reader gives epipe, and the thread gets no SIGPIPE (the pipe
// signal of foundation/os/PipeSignal.h).  For a descriptor whose write
// raises_none, the door makes the writes alone.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full_(WriteKey key, ::foundation::os::OpenNumber descriptor, void const* first, std::size_t count,
            ::fixy::os::detail::PipeSignal signal) noexcept;

// Writes the count bytes at first as write_full_ does, under the write fault
// of the calling thread when the thread holds one (the write fault of a test).
// Only the write of write_full for a context of the test source calls it.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full_test_(WriteKey key, ::foundation::os::OpenNumber descriptor, void const* first, std::size_t count,
                 ::fixy::os::detail::PipeSignal signal) noexcept;

// Gives the error of the rename fault of the calling thread on call when the
// fault is due, and spends the fault, or gives Unit (the rename fault of a
// test).  Only commit_atomic_at_, the commit of a durable file and the exchange
// of set_log_aside_at, for a context of the test source, call it, before their
// call.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
take_rename_fault_(RenameCall call) noexcept;

// Gives the error of the sync fault of the calling thread on call when the
// fault is due, and spends the fault, or gives Unit (the sync fault of a test).
// Only the sync of a durable file and the sync after the exchange of
// set_log_aside_at, for a context of the test source, call it, before their
// call.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
take_sync_fault_(SyncCall call) noexcept;

// Links the file of descriptor, a file with no name, to the entry name under
// directory (linkat with AT_EMPTY_PATH).  The kernel refuses the empty path
// with enoent to a process with no CAP_DAC_READ_SEARCH on a kernel before
// 6.10.  The door then links through the magic link of the descriptor beneath
// the proc root of keys (link_through_proc of foundation/os/ProcessPath.h).
// A proc root whose ProcRoot ended gives ebadf.  An entry at name gives
// eexist, so a link never replaces an entry.  name is one final name by its
// type, so the link makes no entry in another directory.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
link_beneath_(LinkKeys keys, ::foundation::os::OpenNumber descriptor, int directory,
              ::foundation::os::EntryName name) noexcept;

}  // namespace detail

// The identity of a file: the number of its device and the number of its
// inode.  Each path and each descriptor of one file give the same identity.
// The inode number is the InodeNumber of foundation/os/Directory.h, the type
// of the inode number of an entry of a listing.
struct FileIdentity {
    std::uint64_t device = 0;
    ::foundation::os::InodeNumber inode{std::uint64_t{0}};

    [[nodiscard]] friend constexpr bool operator==(FileIdentity const&, FileIdentity const&) noexcept = default;
};

// The id of a group of users.  Each file has one beside its owner.
enum class GroupId : std::uint32_t {
};

// The permission bits of a file, as chmod counts them: three bits for the owner,
// three for the group and three for each other user.
enum class FilePermissions : std::uint32_t {
};

// What the kernel tells of a file (file_status): its identity, its size, its
// owner and its group, and its permission bits.
struct FileStatus {
    FileIdentity identity{};
    FileOffset size{0};
    ::fixy::process::UserId owner{};
    GroupId group{};
    FilePermissions permissions{};
    std::uint32_t pad_to_end = 0;
};

// True when two files have the same owner, group and permission bits.
[[nodiscard]] constexpr bool has_same_rights(FileStatus const& first, FileStatus const& second) noexcept {
    return first.owner == second.owner && first.group == second.group && first.permissions == second.permissions;
}

// What set_file_rights gave a file.
enum class GivenRights : std::uint8_t {
    // The owner, the group and the permission bits of the other file.
    each_right,
    // The owner and the bits.  The process may not give the group of the other file,
    // so the file keeps another group, which gets no permission.
    without_group,
};

// The change of the rights that a rights fault of a test makes (the rights fault of a
// test).
enum class RightsFailure : std::uint8_t {
    // The other file belongs to a user whose file only root may make.
    other_user,
    // The other file belongs to a group that only root may give.
    other_group,
    // The change gives EIO, and the kernel gets no call.
    device_error,
};

namespace detail {

// The permission bits of a mode, and the part of them for the group.
inline constexpr std::uint32_t kPermissionBits = 0777;
inline constexpr std::uint32_t kGroupPermissionBits = 0070;

// The status of the file of descriptor (fstat).
[[nodiscard]] ::foundation::core::Result<FileStatus, ::foundation::os::Errno>
file_status_(StatusReadKey key, ::foundation::os::OpenNumber descriptor) noexcept;

// The identity of the file of descriptor (file_status_).
[[nodiscard]] ::foundation::core::Result<FileIdentity, ::foundation::os::Errno>
file_identity_(StatusReadKey key, ::foundation::os::OpenNumber descriptor) noexcept;

// The status of the entry path beneath directory (file_status_at).
[[nodiscard]] ::foundation::core::Result<FileStatus, ::foundation::os::Errno>
file_status_beneath_(OwnerReadKeys keys, int directory, ::foundation::core::CText path) noexcept;

// True when the file of descriptor is the entry path beneath directory: the two have
// one identity.  A path with no entry gives false.
[[nodiscard]] ::foundation::core::Result<bool, ::foundation::os::Errno>
names_file_(OwnerReadKeys keys, ::foundation::os::OpenNumber descriptor, int directory,
            ::foundation::core::CText path) noexcept;

// The start of each exclusive name of a durable file (the durable file).
inline constexpr ::foundation::core::TextView kExclusivePrefix{".durable-"};

// An exclusive name: the 9 characters of the prefix, the 36 characters of a UUID, and room for the
// zero.  Each durable file holds one, and a batch of them stands in one frame.
using ExclusiveName = ::foundation::os::PathText<48>;

// An exclusive name that no other writer makes: kExclusivePrefix and a random UUID of the
// kernel, from sys/kernel/random/uuid beneath proc.  The kernel makes another UUID at each
// read, with 122 random bits, so two writers of two hosts get two names too.  A text of
// another form gives eio.  Complexity: one open, one read and one close.
[[nodiscard]] ::foundation::core::Result<ExclusiveName, ::foundation::os::Errno>
make_exclusive_name_(ExclusiveNameKeys keys, ProcRootRef proc) noexcept;

// The most directories below a directory that the walk of remove_left_names goes down.
// Each level holds the buffer of its listing on the stack.
inline constexpr std::size_t kLeftNameDepth = 8;

// Removes each exclusive name of a durable file in directory and in the directories below
// it (remove_left_names of fixy/os/DirectoryLock.h).  An error at one entry does not end
// the walk, and the first error is the result.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_exclusive_names_below_(UnlinkKeys keys, ::foundation::os::OpenNumber directory) noexcept;

// The type of the file system of the file of descriptor, from one fstatfs.
[[nodiscard]] ::foundation::core::Result<::foundation::os::FileSystemType, ::foundation::os::Errno>
file_system_type_(FileSystemKey key, ::foundation::os::OpenNumber descriptor) noexcept;

// Gives the file of descriptor the owner, the group and the permission bits of
// from (set_file_rights).
[[nodiscard]] ::foundation::core::Result<GivenRights, ::foundation::os::Errno>
set_file_rights_(FileRightsKeys keys, ::foundation::os::OpenNumber descriptor, FileStatus const& from) noexcept;

// Puts identity in the poison set of the process (the durable log).  The set
// holds a bounded count of files.  When it is full, it poisons each file, so
// a log never leaves the set.
void poison_log_(FileIdentity identity) noexcept;

// True when identity is in the poison set of the process, or when the set is
// full (the durable log).  Complexity: linear in the count of the poisoned
// files, at most kPoisonedLogs.
[[nodiscard]] bool is_log_poisoned_(FileIdentity identity) noexcept;

// The count of the files that the poison set holds before it poisons each
// file.
inline constexpr std::uint32_t kPoisonedLogs = 64;

// The count of the directories that the set of the failed syncs holds before each
// directory counts as one of them (the failed sync of a directory).  A store of regions
// has 256 directories of objects and some more.
inline constexpr std::uint32_t kFailedDirectories = 512;

// Syncs directory for a caller that wrote its entries after each earlier failed sync,
// and keeps the identity of directory in the set of the process when the sync fails
// (the failed sync of a directory).
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync_written_entries_(DirectorySyncKeys keys, ::foundation::os::OpenNumber directory) noexcept;

// Syncs directory for a caller that found an entry there.  A directory of the set gives
// eio with no sync, because an earlier failed sync can have lost the entry.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync_found_entries_(DirectorySyncKeys keys, ::foundation::os::OpenNumber directory) noexcept;

// Puts directory in the set of the directories whose sync failed.  A directory that
// gives no identity puts each directory in it, so the set fails closed.
void remember_failed_sync_(StatusReadKey key, ::foundation::os::OpenNumber directory) noexcept;

// True when directory is in the set.  With an empty set the call reads one word and makes
// no system call.  Complexity: linear in the count of the directories of the set.
[[nodiscard]] bool has_failed_sync_(StatusReadKey key, ::foundation::os::OpenNumber directory) noexcept;

// Gives eio when a directory above directory is in the set, up to the top of the file tree:
// the failed sync can have lost an entry of the path.  With an empty set the call reads one
// word and makes no system call.  Complexity: one open and one read of a status for each
// directory above, and for each a walk of the set.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
refuse_failed_sync_above_(MadeRootKeys keys, ::foundation::os::OpenNumber directory) noexcept;

// The soft limit of the open files of the process (open_file_limit).
[[nodiscard]] ::foundation::core::Result<::foundation::core::ElementCount, ::foundation::os::Errno>
open_file_limit_(::fixy::GrantKey<::fixy::atom::syscall::SyscallId::getrlimit> key) noexcept;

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
        ::foundation::linear::call_lent(step, total, count - total)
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
        ::foundation::linear::call_lent(step, total, count - total)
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
file_size_(StatusReadKey key, ::foundation::os::OpenNumber descriptor) noexcept;

// Reads into the count bytes at first from the byte offset of the file of
// descriptor, until they are full or the file ends, and gives the count of the
// bytes that it read (pread64 in the loop of read_full_steps_).  The read does
// not move the offset of the descriptor.  A negative offset gives einval.
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_full_at_(ReadAtKey key, ::foundation::os::OpenNumber descriptor, void* first, std::size_t count,
              std::int64_t offset) noexcept;

// Sets the size of the file of descriptor to length bytes (ftruncate).  The
// file loses each byte at length or after it, and a file shorter than length
// gets zero bytes up to it.  A negative length gives einval.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
set_size_(SizeSetKey key, ::foundation::os::OpenNumber descriptor, std::int64_t length) noexcept;

// Makes sealed memory of length bytes, which are zero, and gives its
// descriptor (the sealed memory).  A length that is not above zero gives
// einval.  Each error closes the descriptor.  FileDoor is the one caller that
// keeps the descriptor.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
make_sealed_memory_(SealedMemoryKeys keys, std::int64_t length) noexcept;

// Opens path beneath directory for a read, and gives the descriptor (the file
// with fs-verity).  On a kernel with OPENAT2_REGULAR the open asks for a
// regular file, so the open of a FIFO does not wait.  The caller reads the
// type and the attribute of verity.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
open_verity_beneath_(BeneathOpenKey key, int directory, char const* path) noexcept;

// Makes immutable memory of the count bytes at first, and gives its
// descriptor (the immutable memory).  A count of zero gives einval.  Each
// error closes the descriptor.  FileDoor is the one caller that keeps the
// descriptor.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno>
make_immutable_memory_(ImmutableMemoryKeys keys, void const* first, std::size_t count) noexcept;

// Gives a second number of the memory file of descriptor when it holds the
// seals of immutable memory (the immutable memory).  A file that takes no
// seal gives einval, and a file that lacks one of the seals gives eperm.  The
// descriptor of the caller stays open.
[[nodiscard]] ::foundation::core::Result<int, ::foundation::os::Errno> adopt_immutable_memory_(ImmutableAdoptKey key,
                                                                                               int descriptor) noexcept;

}  // namespace detail

// The count of the directories that the walk of a tree removal holds open at
// one time, from the top down (the tree removal below).
inline constexpr std::size_t kRemoveTreeDepth = 128;

namespace detail {

// Removes each entry below the directory of directory, which stays (the tree
// removal).  The walk lists a new open of directory, so the offset of
// directory does not move.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_entries_below_(UnlinkKeys keys, ::foundation::os::OpenNumber directory) noexcept;

// Removes the entry path beneath directory, and first each entry below it when
// it is a directory (the tree removal).  A path whose final name is the
// directory itself gives einval and removes nothing.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_tree_beneath_(UnlinkKeys keys, int directory, ::foundation::core::CText path) noexcept;

// Removes the empty directory path beneath directory (unlinkat of the final
// name with AT_REMOVEDIR).  A directory that holds an entry gives enotempty.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_empty_directory_beneath_(UnlinkKeys keys, int directory, ::foundation::core::CText path) noexcept;

}  // namespace detail

class FileDoor;

namespace detail {
// The doors of a durable file (the durable file below), which open a file
// through FileDoor.
class DurableFileDoor;
}  // namespace detail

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
// the pack (CtxFitsFileMint), and the rights of the open on the directory.
// The open issues openat2.  An open that makes no file also issues statx,
// for the check of the type on a kernel that cannot check it in the open.
template <typename Ctx, ::fixy::os::RightSet Held, typename... Atoms>
concept CtxFitsFileMintAt =
    CtxFitsFileMint<Ctx, Atoms...> && ::fixy::os::HoldsRights<Held, detail::open_at_needs<Atoms...>()>
    && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::openat2>
    && (MakesItsFile<detail::fold_open_flags<Atoms...>() | ::foundation::os::kOpenNoFollow>
        || CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::statx>);

// A call that needs the rights Needed of a handle with the rights Held.
template <typename Ctx, ::fixy::os::RightSet Held, ::fixy::os::RightSet Needed>
concept CtxFitsHandleCall = CtxAdmitsFs<Ctx> && ::fixy::os::HoldsRights<Held, Needed>;

// A call under a directory with the rights Held that needs the rights Needed
// and issues the system calls Calls.
template <typename Ctx, ::fixy::os::RightSet Held, ::fixy::os::RightSet Needed,
          ::fixy::atom::syscall::SyscallId... Calls>
concept CtxFitsFileCallWith = CtxFitsFileCall<Ctx, Calls...> && ::fixy::os::HoldsRights<Held, Needed>;

// The source of the context is the test source: the source permits the atom
// Test.  A narrowed context keeps its source, so a test context narrowed to
// a row with no Test still has the test source.  Only the testing door of
// foundation/effects/Effect.h mints the test source, and the rule owners
// refuses that door in a unit that ships.  write_full reads the write fault
// of a test only for a context of the test source.
template <typename Ctx>
concept CtxHasTestSource =
    eff::IsCtx<Ctx> && eff::row_contains(^^eff::cap_permitted_row_t<eff::cap_type_of_t<Ctx>>, eff::Effect::Test);

// The open of a file with no name under a directory with the rights Held,
// which needs the create right.  The open makes its file, so it reads no type.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsTemporaryMint =
    CtxFitsFileCallWith<Ctx, Held, ::fixy::os::RightSet::create, ::fixy::atom::syscall::SyscallId::openat2>;

// sync_op::None is refused.  A caller that needs no durability does not
// call sync at all, and a tag with no syscall behind it must not reach
// the switch below and fall out of it.
template <typename Ctx, typename SyncOp>
concept CtxFitsSync =
    KnownSyncOp<SyncOp> && !std::is_same_v<SyncOp, sync_op::None> && CtxFitsFileCall<Ctx, detail::sync_call_v<SyncOp>>;

// The sync of a file and the sync of a directory.  FsyncParentDir flushes
// the entries of a directory, so it takes a directory and no file.  An fsync
// of a file flushes that file and no entry of its directory.  Each other op
// takes a file.  Each needs the sync right of the handle.
template <typename Ctx, typename SyncOp, ::fixy::os::RightSet Held>
concept CtxFitsDescriptorSync = CtxFitsSync<Ctx, SyncOp> && !std::is_same_v<SyncOp, sync_op::FsyncParentDir>
                             && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::sync>;

template <typename Ctx, typename SyncOp, ::fixy::os::RightSet Held>
concept CtxFitsDirectorySync = CtxFitsSync<Ctx, SyncOp> && std::is_same_v<SyncOp, sync_op::FsyncParentDir>
                            && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat>
                            && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::sync>;

// atomicity::None is refused.  It renames nothing, so a success from it
// would say that a commit was made when none was.  A caller that needs
// no commit does not call commit_atomic_at_.
template <typename Ctx, typename Atomicity>
concept CtxFitsCommitAtomic =
    KnownAtomicity<Atomicity> && !std::is_same_v<Atomicity, atomicity::None>
    && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::openat2, detail::rename_call_v<Atomicity>>;

// The open of a directory under a directory with the rights Held (openat2).
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsDirectoryOpenAt =
    CtxFitsFileCallWith<Ctx, Held, ::fixy::os::RightSet::lookup, ::fixy::atom::syscall::SyscallId::openat2>;

// The open of a character device under a directory with the rights Held:
// the open, and the read of the type of the opened file.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsDeviceOpenAt =
    CtxFitsFileCallWith<Ctx, Held, ::fixy::os::RightSet::lookup, ::fixy::atom::syscall::SyscallId::openat2,
                        ::fixy::atom::syscall::SyscallId::statx>;

// The make of sealed memory: the memory file, its pages and its seals.
template <typename Ctx>
concept CtxFitsSealedMemoryMint =
    CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::memfd_create, ::fixy::atom::syscall::SyscallId::fallocate,
                    ::fixy::atom::syscall::SyscallId::fcntl>;

// The open of a file with fs-verity under a directory with the rights Held:
// the open, and the status read of its type and its attributes.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsVerityOpenAt =
    CtxFitsFileCallWith<Ctx, Held, ::fixy::os::RightSet::lookup, ::fixy::atom::syscall::SyscallId::openat2,
                        ::fixy::atom::syscall::SyscallId::statx>;

// The make of immutable memory: the memory file, the write of its bytes and
// its seals.
template <typename Ctx>
concept CtxFitsImmutableMemoryMint =
    CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::memfd_create, ::fixy::atom::syscall::SyscallId::write,
                    ::fixy::atom::syscall::SyscallId::fcntl>;

// The adopt of immutable memory: the read of its seals and its second number.
template <typename Ctx>
concept CtxFitsImmutableMemoryAdopt = CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fcntl>;

// Root set
//   The typed face of the root set of foundation/os/RootSet.h.
//
//   RootPlan              the roots that a set holds after its host roots:
//                         plan.add<Rights>(path) gives the RootKey<Rights> of
//                         an existing root, and plan.add_made<Rights>(path)
//                         the key of a root that the mint makes when a part
//                         of its path is missing
//   RootKey<Rights>       the key of one root of one plan, with its rights in
//                         its type.  host_root_key<Root>() gives the key of a
//                         host root, which each set holds
//   mint_root_set(ctx, plan)
//                         the set of an Init context: the host roots and the
//                         roots of the plan, each opened one time
//   mint_test_root_set(ctx, plan)
//                         the same set, for a context of the Test effect at
//                         any time
//   open_root<Fewer>(ctx, roots, key)
//                         a Handle of the root of key with the rights Fewer,
//                         a duplicate of the number of the set
//                         (F_DUPFD_CLOEXEC).  A thread-bound owner, such as a
//                         temporary directory, holds it
//   open_proc_root(ctx, roots)
//                         the ProcRoot of the set: the duplicate of its proc
//                         root with the lookup right, which the commit doors
//                         of a durable file take
//   locate<Needed>(roots, path)
//                         the RootedPath of a path of a caller: the root that
//                         holds the most parts of the path, and the part
//                         beneath it.  mint_file_at and open_directory_at of a
//                         RootedPath open the part beneath the number of its
//                         root.  A directory that open_directory_at gives
//                         holds the rights of the root and no other
//
//   The host roots are /proc, /dev and /sys with read_root_rights, and the
//   temporary directory of the host with tmp_root_rights.  That directory is
//   the path that the plan names (RootPlan::name_temporary_root).  With no
//   such path, mint_root_set takes /tmp, and mint_test_root_set takes the
//   reserved argument --crucible-temporary-directory of the test launcher
//   (the reserved arguments of fixy/os/Args.h), or /tmp with no argument.
//   The base reads no environment, so no TMPDIR names the directory.  The mint
//   opens each root one time, with openat2 and O_DIRECTORY, through the root
//   door of foundation/os/ProcessPath.h.  The open follows each ordinary link
//   of the path of the root, so a root under a linked directory opens the
//   directory that the user names, and no magic link of proc
//   (RESOLVE_NO_MAGICLINKS).  The set holds the number of that directory, and
//   each open beneath it follows the rules of the calls under a directory.  A
//   root whose open fails keeps the error in its slot, and each door of that
//   root gives the error.  The mint makes each path canonical first, so a
//   locate compares the parts of the text of the user.
//
//   The mint opens the longest existing prefix of the path of a made root as
//   it opens a root, and makes each missing part beneath it part by part
//   (make_root_beneath_ of the detail calls).  It opens each part that it
//   walks beneath the prefix with O_NOFOLLOW, so a part that appears as a link
//   during the make is refused.  It makes each missing part with the
//   permission bits rwxr-xr-x, and syncs the parent of each part that it
//   makes.  So only the root set resolves a path from /, and the owner of a
//   store makes its root through its plan.  The set compares no two roots: two
//   roots of one directory are two slots.
//
//   A key names one root of one plan.  The set keeps the id of its plan, so a
//   key of another plan gives ebadf at a door of the set.  The key of a host
//   root names no plan, and it works with each set.  A RootedPath holds a
//   borrow of the set that gave it, so its open reads the number of that set
//   and of no other.  A locate takes the borrow and gives the RootedPath a
//   copy of it, so the set cannot end while a RootedPath lives.

// The largest count of the roots of a plan.
inline constexpr std::size_t kMaxPlannedRoots = ::foundation::os::kMaxPlannedRoots;

// The key of one root of one plan, with the rights Rights (the root set).
template <::fixy::os::RightSet Rights>
    requires RootRights<Rights>
class RootKey final {
public:
    // The key of the host root Root, whose rights are Rights.
    template <::foundation::os::HostRoot Root>
        requires(host_root_rights<Root> == Rights)
    [[nodiscard]] static constexpr RootKey of_host() noexcept {
        return RootKey{::foundation::os::slot_of(Root), ::foundation::os::RootPlanId{}};
    }

    // The slot of the root in its set.
    [[nodiscard]] constexpr ::foundation::os::RootSlot slot() const noexcept { return slot_; }

    // The plan of the root, or no plan for a host root.
    [[nodiscard]] constexpr ::foundation::os::RootPlanId plan() const noexcept { return plan_; }

private:
    friend class RootPlan;

    constexpr RootKey(::foundation::os::RootSlot slot, ::foundation::os::RootPlanId plan) noexcept
        : slot_{slot}, plan_{plan} {}

    ::foundation::os::RootSlot slot_{::foundation::core::index<0>()};
    ::foundation::os::RootPlanId plan_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The key of the host root Root.
template <::foundation::os::HostRoot Root>
[[nodiscard]] constexpr RootKey<host_root_rights<Root>> host_root_key() noexcept {
    return RootKey<host_root_rights<Root>>::template of_host<Root>();
}

class RootDoor;

namespace detail {

// The count that the next plan takes as its id.  One count for the process,
// whatever shared library makes the plan, so two plans of two libraries get
// two ids.  The id zero names no plan, so the count starts at one.  Only the
// constructor of RootPlan changes it.
CRUCIBLE_PROCESS_WIDE inline constinit ::foundation::core::Atomic<std::uint64_t> root_plan_count{1};

// The canonical form of the absolute path text: one slash between two parts,
// no part ".", and no slash at the end.  The path holds no part "..", because
// each source of a root path checks it.  It gives enametoolong when the
// canonical form does not fit Capacity.  Complexity: linear in the size of
// text.
template <std::size_t Capacity>
[[nodiscard]] ::foundation::core::Result<::foundation::os::AbsolutePathText<Capacity>, ::foundation::os::Errno>
canonical_path_(::foundation::core::TextView text) noexcept {
    namespace traversal = ::fixy::sanitize::path_traversal;
    ::foundation::os::AbsolutePathText<Capacity> canonical{};
    bool is_first = true;
    for (traversal::PathPart next = traversal::next_part_(text); next.part.size() != 0;
         next = traversal::next_part_(next.rest)) {
        if (!is_first) {
            CRUCIBLE_TRY(_, canonical.append('/'));
        }
        CRUCIBLE_TRY(_, canonical.append(next.part));
        is_first = false;
    }
    return canonical;
}

}  // namespace detail

// How the mint of a set reaches a root of a plan (the made root).  The mint
// opens an existing root at its path, and a root that the open does not find
// stays absent.  For a made root, the mint first makes each missing part of
// its path from /.
enum class RootMake : std::uint8_t {
    open_existing,
    make_missing,
};

// One root of a plan: its canonical path, the word of its rights, and how the
// mint reaches it.
struct PlannedRoot {
    ::foundation::os::RootPath path{};
    ::foundation::os::RootRightsWord rights{};
    RootMake make{RootMake::open_existing};
    std::uint8_t pad_after_make = 0;
    std::uint16_t pad_before_word = 0;
    std::uint32_t pad_to_word = 0;
};

// The roots that a set holds after its host roots (the root set).  A plan
// takes a new id at its make, so a key of the plan names a root of the sets
// of this plan only.  A plan does not copy and does not move, so no two
// plans hold one id.
class RootPlan final {
public:
    // The plan of no root, with a new id.
    RootPlan() noexcept : id_{detail::root_plan_count.fetch_add_acq_rel(std::uint64_t{1})} {}

    RootPlan(RootPlan const&) = delete("two plans of one id would give each key two roots");
    RootPlan& operator=(RootPlan const&) = delete("two plans of one id would give each key two roots");

    // Adds the existing root at path with the rights Rights, and gives its
    // key.  It gives enametoolong for a path whose canonical form does not fit
    // kRootPathBytes, and enospc when the plan holds kMaxPlannedRoots roots.
    template <::fixy::os::RightSet Rights>
        requires RootRights<Rights>
    [[nodiscard]] ::foundation::core::Result<RootKey<Rights>, ::foundation::os::Errno>
    add(AbsolutePath const& path) noexcept {
        return add_<Rights>(path, RootMake::open_existing);
    }

    // Adds the root at path with the rights Rights, which the mint of a set
    // makes when a part of its path is missing (the made root), and gives its
    // key.  It gives the errors of add.
    template <::fixy::os::RightSet Rights>
        requires RootRights<Rights>
    [[nodiscard]] ::foundation::core::Result<RootKey<Rights>, ::foundation::os::Errno>
    add_made(AbsolutePath const& path) noexcept {
        return add_<Rights>(path, RootMake::make_missing);
    }

    // Names path as the temporary directory of the host of the set, its host
    // root tmp, in place of /tmp (the root set).  A later call names a later
    // path.
    void name_temporary_root(AbsolutePath const& path) noexcept {
        temporary_root_ = ::foundation::core::Option<AbsolutePath>::some(path);
    }

    // The id of the plan.
    [[nodiscard]] ::foundation::os::RootPlanId id() const noexcept { return id_; }

private:
    friend class RootDoor;

    template <::fixy::os::RightSet Rights>
    [[nodiscard]] ::foundation::core::Result<RootKey<Rights>, ::foundation::os::Errno> add_(AbsolutePath const& path,
                                                                                            RootMake make) noexcept {
        CRUCIBLE_TRY(canonical,
                     detail::canonical_path_<::foundation::os::kRootPathBytes>(path.value().c_text().view()));
        CRUCIBLE_TRY(index,
                     roots_.append(PlannedRoot{.path = canonical, .rights = rights_word_of(Rights), .make = make})
                         .map_err([](auto) noexcept { return ::foundation::os::Errno::enospc; }));
        return RootKey<Rights>{::foundation::os::RootSlot::check(::foundation::os::kHostRoots + index.raw())
                                   .expect("a root of a plan has a slot after the host roots"),
                               id_};
    }

    ::foundation::os::RootPlanId id_{};
    ::foundation::core::FixedList<PlannedRoot, kMaxPlannedRoots> roots_{};
    // The temporary directory that the plan names, or no value for the
    // directory of the mint of the set.
    ::foundation::core::Option<AbsolutePath> temporary_root_{};
};

// A path of a caller beneath one root of a set, whose root holds the rights
// Rights (the root set).  Only locate makes one.  It holds a borrow of its
// set, the slot of its root, and the part beneath the root, which is "." for
// the root itself.
template <::fixy::os::RightSet Rights>
    requires RootRights<Rights>
class RootedPath final {
public:
    // The slot of the root in its set.
    [[nodiscard]] ::foundation::os::RootSlot slot() const noexcept { return slot_; }

    // The part beneath the root, with no slash at its start.
    [[nodiscard]] ::foundation::core::CText part() const& noexcept { return part_.c_text(); }
    void part() const&& = delete("the part of a temporary RootedPath dangles at the end of the full expression");

private:
    friend class RootDoor;

    RootedPath(::foundation::os::RootSetRef const& roots, ::foundation::os::RootSlot slot,
               ::foundation::os::PathText<kPathBytes> const& part) noexcept
        : roots_{roots}, slot_{slot}, part_{part} {}

    ::foundation::os::RootSetRef roots_;
    ::foundation::os::RootSlot slot_{::foundation::core::index<0>()};
    ::foundation::os::PathText<kPathBytes> part_{};
};

// The calls of a mint of a set: the open of each root and of each prefix of a
// made root, and the open, the make and the sync of each part of a made root.
template <typename Ctx>
concept CtxFitsRootSetCalls =
    CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::mkdirat,
                    ::fixy::atom::syscall::SyscallId::fsync>;

// The mint of a set of an Init context: the Init effect, and the calls of a
// mint.
template <typename Ctx>
concept CtxFitsRootSetMint = eff::CtxOwnsCapability<Ctx, eff::Effect::Init> && CtxFitsRootSetCalls<Ctx>;

// The mint of a set of a test: the Test effect, and the calls of a mint.
template <typename Ctx>
concept CtxFitsTestRootSetMint = eff::CtxOwnsCapability<Ctx, eff::Effect::Test> && CtxFitsRootSetCalls<Ctx>;

// The duplicate of the number of a root with the rights Held as a Handle with
// the rights Fewer, a part of Held.
template <typename Ctx, ::fixy::os::RightSet Held, ::fixy::os::RightSet Fewer>
concept CtxFitsRootDuplicate = RootRights<Fewer> && ::fixy::os::HoldsRights<Held, Fewer>
                            && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fcntl>;

// The doors of the root set, declared here and defined below RootDoor, because
// RootDoor names them as friends.
template <eff::IsCtx Ctx>
    requires CtxFitsRootSetMint<Ctx>
[[nodiscard]] ::foundation::os::RootSet mint_root_set(Ctx const& ctx, RootPlan const& plan) noexcept;

template <eff::IsCtx Ctx>
    requires CtxFitsTestRootSetMint<Ctx>
[[nodiscard]] ::foundation::os::RootSet mint_test_root_set(Ctx const& ctx, RootPlan const& plan) noexcept;

template <::fixy::os::RightSet Fewer, ::fixy::os::RightSet Held, eff::IsCtx Ctx>
    requires CtxFitsRootDuplicate<Ctx, Held, Fewer>
[[nodiscard]] ::foundation::core::Result<RootHandle<Fewer>, ::foundation::os::Errno>
open_root(Ctx const& ctx, ::foundation::os::RootSetRef const& roots, RootKey<Held> key) noexcept;

// The duplicate of the proc root of a set as a ProcRoot, with the lookup
// right alone.
template <typename Ctx>
concept CtxFitsProcRootOpen =
    CtxFitsRootDuplicate<Ctx, host_root_rights<::foundation::os::HostRoot::proc>, proc_root_rights>;

template <eff::IsCtx Ctx>
    requires CtxFitsProcRootOpen<Ctx>
[[nodiscard]] ::foundation::core::Result<ProcRoot, ::foundation::os::Errno>
open_proc_root(Ctx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept;

template <::fixy::os::RightSet Needed>
    requires RootRights<Needed>
[[nodiscard]] ::foundation::core::Result<RootedPath<Needed>, ::foundation::os::RootRefusal>
locate(::foundation::os::RootSetRef const& roots, AbsolutePath const& path) noexcept;

template <typename... Atoms, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileMintAt<Ctx, Rights, Atoms...>
[[nodiscard]] ::foundation::core::Result<Linear<FileOf<Atoms...>>, ::foundation::os::Errno>
mint_file_at(Ctx const& ctx, RootedPath<Rights> const& path,
             FileMode perms = FileMode::owner_read_write_others_read) noexcept;

template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDirectoryOpenAt<Ctx, Rights>
[[nodiscard]] ::foundation::core::Result<DirectoryHandleOf<Rights>, ::foundation::os::Errno>
open_directory_at(Ctx const& ctx, RootedPath<Rights> const& path) noexcept;

// The opens of a path under a directory (the calls under a directory below),
// declared here and defined below FileDoor for the same reason.  The Atoms
// pack precedes Ctx because every explicit template argument fills the pack
// and Ctx deduces from the first function argument.  The default argument
// belongs to this declaration.
template <typename... Atoms, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileMintAt<Ctx, Rights, Atoms...>
[[nodiscard]] inline ::foundation::core::Result<Linear<FileOf<Atoms...>>, ::foundation::os::Errno>
mint_file_at(Ctx const&, DirectoryRef<Rights> dir, ::foundation::core::CText path,
             FileMode perms = FileMode::owner_read_write_others_read) noexcept;

template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDirectoryOpenAt<Ctx, Rights>
[[nodiscard]] ::foundation::core::Result<DirectoryHandleOf<Rights>, ::foundation::os::Errno>
open_directory_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept;

// The open of a file with no name under a directory (the temporary file
// below), declared here and defined below FileDoor for the same reason.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsTemporaryMint<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<TemporaryFile>, ::foundation::os::Errno>
mint_temporary_file_at(Ctx const&, DirectoryRef<Rights> dir, FileMode perms = FileMode::owner_read_write) noexcept;

// The mint of sealed memory (below), declared here and defined below FileDoor
// for the same reason.
template <eff::IsCtx Ctx>
    requires CtxFitsSealedMemoryMint<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<SealedMemory>, ::foundation::os::Errno>
mint_sealed_memory(Ctx const& ctx, FileOffset length) noexcept;

// The open of a character device (below), declared here and defined below
// FileDoor for the same reason.
template <DeviceAccess Access, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDeviceOpenAt<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<CharacterDevice<Access>>, ::foundation::os::Errno>
mint_character_device_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept;

// The open of a file with fs-verity, the mint of immutable memory and its
// adopt (below), declared here and defined below FileDoor for the same
// reason.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsVerityOpenAt<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<VerityFile>, ::foundation::os::Errno>
mint_verity_file_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept;

template <eff::IsCtx Ctx>
    requires CtxFitsImmutableMemoryMint<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<ImmutableMemory>, ::foundation::os::Errno>
mint_immutable_memory(Ctx const& ctx, ::foundation::core::View<std::byte const> bytes) noexcept;

template <eff::IsCtx Ctx>
    requires CtxFitsImmutableMemoryAdopt<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<ImmutableMemory>, ::foundation::os::Errno>
adopt_immutable_memory(Ctx const& ctx, ::fixy::mmap::ForeignDescriptor descriptor) noexcept;

}  // namespace fixy::fs

// The one definition of the root door to the open of a caller path
// (foundation/os/ProcessPath.h).  The home row of utils/rule-table.txt names
// this header as its one home.  Its member is private, and its one friend is
// FileDoor, whose open of a root runs only for RootDoor, in the mint of a
// root set after its gate.  No object of the class exists.
class foundation::os::RootOpenDoor final : ::foundation::NoObject<RootOpenDoor> {
    friend class ::fixy::fs::FileDoor;

    [[nodiscard]] static constexpr ProcessPathKey key_() noexcept { return ProcessPathKey{}; }
};

namespace fixy::fs {

// A handle whose kind states only the call of its open (the table of the kinds of
// fixy/os/Handle.h), so the door of its number reads no type.  The gate reads a
// function of a reflection, and no template that a unit can specialize.
template <class Owned>
concept OwnsNumberOfItsCall = ::fixy::os::HandleKind<typename Owned::kind_type>
                           && ::fixy::os::detail::opened_type_at_(^^typename Owned::kind_type) == OpenedType::of_call;

// The door to the open of a path and to a new memory file.  No object of it
// exists.  Its members are private, and its friends are the gated mints that
// open a path, mint_file_at, open_directory_at,
// mint_temporary_file_at, mint_character_device_at and mint_verity_file_at,
// the mints of sealed and of immutable memory, the adopt of immutable memory,
// and RootDoor, the door of the root set.  A Handle befriends this class, so a
// handle over a path or over a memory file comes only from one of those
// doors, after their gates.
//
// Each member that makes a handle gives the door of the opened descriptor the
// type of the kind of the handle (opened_type_of of fixy/os/Handle.h).  So a
// File is a regular file and a CharacterDevice a character device, and a path
// of another type gives eftype.
//
// The trailing return types are necessary: fixy/os/CpuPinned.h gives the
// parse reason.
class FileDoor final : ::foundation::NoObject<FileDoor> {
    template <typename... FriendAtoms, ::fixy::os::RightSet FriendRights, eff::IsCtx FriendCtx>
        requires CtxFitsFileMintAt<FriendCtx, FriendRights, FriendAtoms...>
    friend auto mint_file_at(FriendCtx const&, DirectoryRef<FriendRights>, ::foundation::core::CText, FileMode) noexcept
        -> ::foundation::core::Result<Linear<FileOf<FriendAtoms...>>, ::foundation::os::Errno>;

    template <::fixy::os::RightSet FriendRights, eff::IsCtx FriendCtx>
        requires CtxFitsDirectoryOpenAt<FriendCtx, FriendRights>
    friend auto open_directory_at(FriendCtx const&, DirectoryRef<FriendRights>, ::foundation::core::CText) noexcept
        -> ::foundation::core::Result<DirectoryHandleOf<FriendRights>, ::foundation::os::Errno>;

    template <::fixy::os::RightSet FriendRights, eff::IsCtx FriendCtx>
        requires CtxFitsTemporaryMint<FriendCtx, FriendRights>
    friend auto mint_temporary_file_at(FriendCtx const&, DirectoryRef<FriendRights>, FileMode) noexcept
        -> ::foundation::core::Result<Linear<TemporaryFile>, ::foundation::os::Errno>;

    template <eff::IsCtx FriendCtx>
        requires CtxFitsSealedMemoryMint<FriendCtx>
    friend auto mint_sealed_memory(FriendCtx const&, FileOffset) noexcept
        -> ::foundation::core::Result<Linear<SealedMemory>, ::foundation::os::Errno>;

    template <DeviceAccess FriendAccess, ::fixy::os::RightSet FriendRights, eff::IsCtx FriendCtx>
        requires CtxFitsDeviceOpenAt<FriendCtx, FriendRights>
    friend auto mint_character_device_at(FriendCtx const&, DirectoryRef<FriendRights>,
                                         ::foundation::core::CText) noexcept
        -> ::foundation::core::Result<Linear<CharacterDevice<FriendAccess>>, ::foundation::os::Errno>;

    template <::fixy::os::RightSet FriendRights, eff::IsCtx FriendCtx>
        requires CtxFitsVerityOpenAt<FriendCtx, FriendRights>
    friend auto mint_verity_file_at(FriendCtx const&, DirectoryRef<FriendRights>, ::foundation::core::CText) noexcept
        -> ::foundation::core::Result<Linear<VerityFile>, ::foundation::os::Errno>;

    template <eff::IsCtx FriendCtx>
        requires CtxFitsImmutableMemoryMint<FriendCtx>
    friend auto mint_immutable_memory(FriendCtx const&, ::foundation::core::View<std::byte const>) noexcept
        -> ::foundation::core::Result<Linear<ImmutableMemory>, ::foundation::os::Errno>;

    template <eff::IsCtx FriendCtx>
        requires CtxFitsImmutableMemoryAdopt<FriendCtx>
    friend auto adopt_immutable_memory(FriendCtx const&, ::fixy::mmap::ForeignDescriptor) noexcept
        -> ::foundation::core::Result<Linear<ImmutableMemory>, ::foundation::os::Errno>;

    friend class detail::DurableFileDoor;
    friend class RootDoor;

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
    // the open, or the refusal of its number (the opened descriptor of
    // fixy/os/Fd.h).  The call of the open gives no file of another kind, so
    // the door reads no type.
    template <OwnsNumberOfItsCall Owned>
    [[nodiscard]] static ::foundation::core::Result<Owned, ::foundation::os::Errno>
    own_(::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept {
        return detail::OpenedDescriptorDoor::admit<type_of_<Owned>>(
            opened, [](OpenedDescriptor<type_of_<Owned>> descriptor) noexcept { return Owned{std::move(descriptor)}; });
    }

    // The handle Owned of the open, in a Linear, or an error of own_.
    template <OwnsNumberOfItsCall Owned>
    [[nodiscard]] static ::foundation::core::Result<Linear<Owned>, ::foundation::os::Errno>
    own_linear_(::foundation::core::Result<int, ::foundation::os::Errno> opened) noexcept {
        return detail::OpenedDescriptorDoor::admit<type_of_<Owned>>(
            opened, [](OpenedDescriptor<type_of_<Owned>> descriptor) noexcept {
                return mint_linear<Owned>(Owned{std::move(descriptor)});
            });
    }

    // Opens the directory at the absolute path root as the number of a root of
    // a set (the root set), through the root door of
    // foundation/os/ProcessPath.h.  The open follows each ordinary link of the
    // path, also at its last part, so the root is the directory that the user
    // names, such as a root under /home where /home is a link.  It follows no
    // magic link of proc (RESOLVE_NO_MAGICLINKS), so no root comes from a
    // descriptor of another name space, such as /proc/self/fd/N.  RootDoor, in
    // the mint of a set, is its one caller, so no other door opens a directory
    // at an absolute path.
    [[nodiscard]] static ::foundation::core::Result<::foundation::os::OpenNumber, ::foundation::os::Errno>
    open_root_path_(::foundation::os::AbsoluteCText root) noexcept {
        return ::foundation::os::detail::open_absolute_how_(::foundation::os::RootOpenDoor::key_(), root, root_how_);
    }

    // The open of a root: a read, so the number takes an fsync, of a directory
    // only, closed on exec, with each ordinary link and no magic link.
    static constexpr ::foundation::os::OpenHow root_how_{
        .flags = ::foundation::os::OpenHowFlags{::foundation::os::kOpenReadOnly | ::foundation::os::kOpenDirectory
                                                | ::foundation::os::kOpenCloseOnExec}
                     .raw(),
        .mode = 0,
        .resolve = ::foundation::os::kResolveNoMagicLinks,
    };

    // Opens path beneath the directory of the descriptor directory with Flags,
    // which make the file, and gives the file Owned.  The open reads perms, and
    // it needs no check of the type.
    template <class Owned, int Flags>
        requires MakesItsFile<Flags>
    [[nodiscard]] static ::foundation::core::Result<Linear<Owned>, ::foundation::os::Errno>
    open_file_at_(BeneathOpenKey key, int directory, const char* path, FileMode perms) noexcept {
        return detail::OpenedDescriptorDoor::admit_new_file<Flags>(
            detail::open_beneath_(key, directory, path, ::foundation::os::OpenHowFlags{Flags},
                                  std::to_underlying(perms)),
            [](OpenedDescriptor<OpenedType::regular_file> descriptor) noexcept {
                return mint_linear<Owned>(Owned{std::move(descriptor)});
            });
    }

    // The open above for Flags that make no file.  The open checks that its
    // file is a regular file (open_regular_beneath_).  The kernel reads perms
    // only when Flags holds O_CREAT, so it is passed in each case.
    template <class Owned, int Flags>
        requires(!MakesItsFile<Flags>)
    [[nodiscard]] static ::foundation::core::Result<Linear<Owned>, ::foundation::os::Errno>
    open_file_at_(RegularOpenKeys keys, int directory, const char* path, FileMode perms) noexcept {
        return detail::open_regular_beneath_(keys, directory, path, Flags, std::to_underlying(perms))
            .map([](OpenedDescriptor<OpenedType::regular_file> descriptor) noexcept {
                return mint_linear<Owned>(Owned{std::move(descriptor)});
            });
    }

    [[nodiscard]] static ::foundation::core::Result<int, ::foundation::os::Errno>
    open_directory_at_(BeneathOpenKey key, int directory, const char* path) noexcept {
        return detail::open_beneath_(key, directory, path, ::foundation::os::OpenHowFlags{directory_flags_}, 0);
    }

    // The open of a character device of the access Access.
    template <DeviceAccess Access>
    [[nodiscard]] static ::foundation::core::Result<Linear<CharacterDevice<Access>>, ::foundation::os::Errno>
    open_device_at_(RegularOpenKeys keys, int directory, const char* path) noexcept {
        using Device = CharacterDevice<Access>;
        constexpr int flags = detail::device_open_flags<Access>() | ::foundation::os::kOpenNoFollow;
        return detail::OpenedDescriptorDoor::admit<type_of_<Device>>(
            keys.key<::fixy::atom::syscall::SyscallId::statx>(),
            detail::open_beneath_(keys.key<::fixy::atom::syscall::SyscallId::openat2>(), directory, path,
                                  ::foundation::os::OpenHowFlags{flags}, 0),
            [](OpenedDescriptor<type_of_<Device>> descriptor) noexcept {
                return mint_linear<Device>(Device{std::move(descriptor)});
            });
    }

    // The open of a file with fs-verity: the open for a read, and one status
    // read of its type and of the attribute of verity.
    [[nodiscard]] static ::foundation::core::Result<Linear<VerityFile>, ::foundation::os::Errno>
    open_verity_at_(RegularOpenKeys keys, int directory, const char* path) noexcept {
        return detail::OpenedDescriptorDoor::admit<type_of_<VerityFile>>(
            keys.key<::fixy::atom::syscall::SyscallId::statx>(),
            detail::open_verity_beneath_(keys.key<::fixy::atom::syscall::SyscallId::openat2>(), directory, path),
            [](OpenedDescriptor<type_of_<VerityFile>> descriptor) noexcept {
                return mint_linear<VerityFile>(VerityFile{std::move(descriptor)});
            });
    }
};

}  // namespace fixy::fs

// The one definition of the door to the make of a root set
// (foundation/os/RootSet.h).  The home row of utils/rule-table.txt names this
// header as its one home.  Its member is private, and its one friend is
// RootDoor, whose make of a set runs after the gate of a mint of a set.  No
// object of the class exists.
class foundation::os::RootSetDoor final : ::foundation::NoObject<RootSetDoor> {
    friend class ::fixy::fs::RootDoor;

    [[nodiscard]] static RootSet make_(RootPlanId plan, RootEntries&& entries) noexcept {
        return RootSet{plan, static_cast<RootEntries&&>(entries)};
    }
};

namespace fixy::fs {

// The door to the parts of a root set, a plan and a RootedPath (the root set).
// No object of it exists.  Its members are private, and its friends are the
// doors of the root set, so a set comes only from a mint, after its gate, and
// a RootedPath only from locate.
class RootDoor final : ::foundation::NoObject<RootDoor> {
    template <eff::IsCtx FriendCtx>
        requires CtxFitsRootSetMint<FriendCtx>
    friend auto mint_root_set(FriendCtx const&, RootPlan const&) noexcept -> ::foundation::os::RootSet;

    template <eff::IsCtx FriendCtx>
        requires CtxFitsTestRootSetMint<FriendCtx>
    friend auto mint_test_root_set(FriendCtx const&, RootPlan const&) noexcept -> ::foundation::os::RootSet;

    template <::fixy::os::RightSet FriendFewer, ::fixy::os::RightSet FriendHeld, eff::IsCtx FriendCtx>
        requires CtxFitsRootDuplicate<FriendCtx, FriendHeld, FriendFewer>
    friend auto open_root(FriendCtx const&, ::foundation::os::RootSetRef const&, RootKey<FriendHeld>) noexcept
        -> ::foundation::core::Result<RootHandle<FriendFewer>, ::foundation::os::Errno>;

    template <eff::IsCtx FriendCtx>
        requires CtxFitsProcRootOpen<FriendCtx>
    friend auto open_proc_root(FriendCtx const&, ::foundation::os::RootSetRef const&) noexcept
        -> ::foundation::core::Result<ProcRoot, ::foundation::os::Errno>;

    template <::fixy::os::RightSet FriendNeeded>
        requires RootRights<FriendNeeded>
    friend auto locate(::foundation::os::RootSetRef const&, AbsolutePath const&) noexcept
        -> ::foundation::core::Result<RootedPath<FriendNeeded>, ::foundation::os::RootRefusal>;

    template <typename... FriendAtoms, ::fixy::os::RightSet FriendRights, eff::IsCtx FriendCtx>
        requires CtxFitsFileMintAt<FriendCtx, FriendRights, FriendAtoms...>
    friend auto mint_file_at(FriendCtx const&, RootedPath<FriendRights> const&, FileMode) noexcept
        -> ::foundation::core::Result<Linear<FileOf<FriendAtoms...>>, ::foundation::os::Errno>;

    template <::fixy::os::RightSet FriendRights, eff::IsCtx FriendCtx>
        requires CtxFitsDirectoryOpenAt<FriendCtx, FriendRights>
    friend auto open_directory_at(FriendCtx const&, RootedPath<FriendRights> const&) noexcept
        -> ::foundation::core::Result<DirectoryHandleOf<FriendRights>, ::foundation::os::Errno>;

    // The entry of the root at the canonical path of text with rights, with the
    // number of its open or the error of its make or of its open.
    [[nodiscard]] static ::foundation::os::RootEntry open_entry_(::foundation::core::TextView text,
                                                                 ::foundation::os::RootRightsWord rights) noexcept {
        ::foundation::os::RootEntry entry{.rights = rights};
        detail::canonical_path_<::foundation::os::kRootPathBytes>(text).match(
            [&entry](::foundation::os::RootPath canonical) noexcept {
                entry.path = canonical;
                entry.opened = FileDoor::open_root_path_(entry.path.c_text());
            },
            [&entry](::foundation::os::Errno error) noexcept { entry.opened = ::foundation::core::err(error); });
        return entry;
    }

    // The size of the parent of the prefix of the canonical path of the size
    // end: the part before its last slash, or 1 for "/".  Complexity: linear in
    // end.
    [[nodiscard]] static constexpr std::size_t end_of_parent_(::foundation::core::TextView path,
                                                              std::size_t end) noexcept {
        std::size_t last_slash = 0;
        std::size_t index = 0;
        for (char const character : path.prefix_up_to(end)) {
            if (character == '/') last_slash = index;
            ++index;
        }
        return last_slash == 0 ? 1 : last_slash;
    }

    // The number of the root of planned: the open of its path, or for a made
    // root the open of the longest existing prefix of its path and the make of
    // each missing part beneath it (make_root_beneath_).  Each open of a path
    // is the open of a root (open_root_path_), so it follows each ordinary
    // link and no magic link.  Only a missing part, enoent, shortens the
    // prefix, and each other error of a try is the error of the root.  The
    // walk makes each missing part with no follow of a link, so a part that
    // appears as a link between the tries is refused.  Complexity: one open
    // for each missing part, and for each a walk of the text of the path.
    [[nodiscard]] static ::foundation::core::Result<::foundation::os::OpenNumber, ::foundation::os::Errno>
    reach_planned_(MadeRootKeys keys, PlannedRoot const& planned) noexcept {
        if (planned.make == RootMake::open_existing) return FileDoor::open_root_path_(planned.path.c_text());
        ::foundation::core::TextView const path = planned.path.c_text().view();
        std::size_t end = path.size();
        for (;;) {
            ::foundation::os::RootPath prefix{};
            CRUCIBLE_TRY(_, prefix.append(path.prefix_up_to(end).suffix_after(1)));
            ::foundation::core::Result<::foundation::os::OpenNumber, ::foundation::os::Errno> opened =
                FileDoor::open_root_path_(prefix.c_text());
            bool const is_missing = opened.is_err_and(
                [](::foundation::os::Errno const& error) noexcept { return error == ::foundation::os::Errno::enoent; });
            if (!is_missing || end == 1) {
                return std::move(opened).and_then([keys, path, end](::foundation::os::OpenNumber top) noexcept {
                    return detail::make_root_beneath_(keys, top, path.suffix_after(end),
                                                      std::to_underlying(FileMode::owner_all_others_read_execute));
                });
            }
            end = end_of_parent_(path, end);
        }
    }

    // The path of the temporary directory that plan names, or fallback.  The
    // text borrows the plan or the fallback.
    [[nodiscard]] static ::foundation::core::TextView temporary_of_(RootPlan const& plan,
                                                                    ::foundation::core::TextView fallback) noexcept {
        return plan.temporary_root_.match(
            [](AbsolutePath const& path) noexcept { return path.value().c_text().view(); },
            [fallback] noexcept { return fallback; });
    }
    static ::foundation::core::TextView temporary_of_(RootPlan const&&, ::foundation::core::TextView) =
        delete("the text of a temporary plan dangles at the end of the full expression");

    // The set of the host roots and of the roots of plan (the root set), with
    // temporary as the path of the host root tmp.  An entry that does not fit
    // cannot occur: the set has a slot for each host root and for each root of
    // a full plan.  Complexity: one open for each root, and the walk of
    // make_root_beneath_ for each made root.
    [[nodiscard]] static ::foundation::os::RootSet make_(RootPlan const& plan, MadeRootKeys keys,
                                                         ::foundation::core::TextView temporary) noexcept {
        using ::foundation::os::HostRoot;
        ::foundation::os::RootEntries entries{};
        auto const append = [&entries](::foundation::os::RootEntry const& entry) noexcept {
            bool const is_kept = entries.append(entry);
            CRUCIBLE_FATAL_INVARIANT(is_kept);
        };
        append(open_entry_("/proc", rights_word_of(host_root_rights<HostRoot::proc>)));
        append(open_entry_("/dev", rights_word_of(host_root_rights<HostRoot::dev>)));
        append(open_entry_("/sys", rights_word_of(host_root_rights<HostRoot::sys>)));
        append(open_entry_(temporary, rights_word_of(host_root_rights<HostRoot::tmp>)));
        for (PlannedRoot const& planned : plan.roots_) {
            ::foundation::os::RootEntry entry{.path = planned.path, .rights = planned.rights};
            entry.opened = reach_planned_(keys, planned);
            append(entry);
        }
        return ::foundation::os::RootSetDoor::make_(plan.id(), std::move(entries));
    }

    // The number of the root of key in roots, or ebadf for a key of another
    // plan.  A key of the plan of the set names a root with its rights.
    template <::fixy::os::RightSet Held>
    [[nodiscard]] static ::foundation::core::Result<::foundation::os::OpenNumber, ::foundation::os::Errno>
    number_of_key_(::foundation::os::RootSetRef const& roots, RootKey<Held> key) noexcept {
        bool const is_of_set = key.plan() == ::foundation::os::RootPlanId{} || key.plan() == roots.plan();
        if (!is_of_set) return ::foundation::core::err(::foundation::os::Errno::ebadf);
        CRUCIBLE_FATAL_INVARIANT(::foundation::os::holds_rights(roots.rights_of(key.slot()), rights_word_of(Held)));
        return roots.number_of(key.slot());
    }

    // A Handle with the rights Fewer of the duplicate of number.
    template <::fixy::os::RightSet Fewer>
    [[nodiscard]] static ::foundation::core::Result<RootHandle<Fewer>, ::foundation::os::Errno>
    duplicate_(DuplicateKey key, ::foundation::os::OpenNumber number) noexcept {
        return FileDoor::own_<RootHandle<Fewer>>(detail::duplicate_descriptor_(key, number.raw()));
    }

    // The ProcRoot of directory, a duplicate of the proc root of a set.
    [[nodiscard]] static ProcRoot proc_root_(RootHandle<proc_root_rights>&& directory) noexcept {
        return ProcRoot{std::move(directory)};
    }

    // The RootedPath of the canonical path text and of the match found in
    // roots.
    template <::fixy::os::RightSet Needed>
    [[nodiscard]] static RootedPath<Needed> rooted_(::foundation::os::RootSetRef const& roots,
                                                    ::foundation::os::RootMatch found,
                                                    ::foundation::core::TextView text) noexcept {
        ::foundation::core::TextView const beneath = text.suffix_after(found.part_offset);
        ::foundation::os::PathText<kPathBytes> part{};
        bool const is_copied = part.append(beneath.size() == 0 ? ::foundation::core::TextView{"."} : beneath).is_ok();
        CRUCIBLE_FATAL_INVARIANT(is_copied);
        return RootedPath<Needed>{roots, found.slot, part};
    }

    // The number of the root of path and the characters of its part.
    template <::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<::foundation::os::OpenNumber, ::foundation::os::Errno>
    number_of_path_(RootedPath<Rights> const& path) noexcept {
        return path.roots_.number_of(path.slot_);
    }

    template <class Owned, int Flags, class Keys>
    [[nodiscard]] static ::foundation::core::Result<Linear<Owned>, ::foundation::os::Errno>
    open_file_(Keys keys, ::foundation::os::OpenNumber directory, ::foundation::core::CText part,
               FileMode perms) noexcept {
        return FileDoor::open_file_at_<Owned, Flags>(keys, directory.raw(),
                                                     ::foundation::core::detail::c_text_first_(part), perms);
    }

    // The directory at part beneath the number of a root with the rights
    // Rights, with those rights and no other.
    template <::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<DirectoryHandleOf<Rights>, ::foundation::os::Errno>
    open_directory_(BeneathOpenKey key, ::foundation::os::OpenNumber directory,
                    ::foundation::core::CText part) noexcept {
        return FileDoor::own_<DirectoryHandleOf<Rights>>(
            FileDoor::open_directory_at_(key, directory.raw(), ::foundation::core::detail::c_text_first_(part)));
    }
};

template <eff::IsCtx Ctx>
    requires CtxFitsRootSetMint<Ctx>
[[nodiscard]] ::foundation::os::RootSet mint_root_set(Ctx const& ctx, RootPlan const& plan) noexcept {
    namespace sc = ::fixy::atom::syscall;
    return RootDoor::make_(plan,
                           ::fixy::mint_grant_keys<sc::SyscallId::openat2, sc::SyscallId::mkdirat, sc::SyscallId::fsync,
                                                   sc::SyscallId::fstat>(ctx),
                           RootDoor::temporary_of_(plan, ::foundation::core::TextView{"/tmp"}));
}

template <eff::IsCtx Ctx>
    requires CtxFitsTestRootSetMint<Ctx>
[[nodiscard]] ::foundation::os::RootSet mint_test_root_set(Ctx const& ctx, RootPlan const& plan) noexcept {
    namespace sc = ::fixy::atom::syscall;
    ::foundation::core::Option<::fixy::os::DirectoryPath> const reserved = ::fixy::os::reserved_temporary_directory();
    ::foundation::core::TextView const fallback =
        reserved.match([](::fixy::os::DirectoryPath const& path) noexcept { return path.c_text().view(); },
                       [] noexcept { return ::foundation::core::TextView{"/tmp"}; });
    return RootDoor::make_(plan,
                           ::fixy::mint_grant_keys<sc::SyscallId::openat2, sc::SyscallId::mkdirat, sc::SyscallId::fsync,
                                                   sc::SyscallId::fstat>(ctx),
                           RootDoor::temporary_of_(plan, fallback));
}

template <::fixy::os::RightSet Fewer, ::fixy::os::RightSet Held, eff::IsCtx Ctx>
    requires CtxFitsRootDuplicate<Ctx, Held, Fewer>
[[nodiscard]] ::foundation::core::Result<RootHandle<Fewer>, ::foundation::os::Errno>
open_root(Ctx const& ctx, ::foundation::os::RootSetRef const& roots, RootKey<Held> key) noexcept {
    CRUCIBLE_TRY(number, RootDoor::number_of_key_(roots, key));
    return RootDoor::duplicate_<Fewer>(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fcntl>(ctx), number);
}

template <eff::IsCtx Ctx>
    requires CtxFitsProcRootOpen<Ctx>
[[nodiscard]] ::foundation::core::Result<ProcRoot, ::foundation::os::Errno>
open_proc_root(Ctx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept {
    CRUCIBLE_TRY(directory, open_root<proc_root_rights>(ctx, roots, host_root_key<::foundation::os::HostRoot::proc>()));
    return RootDoor::proc_root_(std::move(directory));
}

template <::fixy::os::RightSet Needed>
    requires RootRights<Needed>
[[nodiscard]] ::foundation::core::Result<RootedPath<Needed>, ::foundation::os::RootRefusal>
locate(::foundation::os::RootSetRef const& roots, AbsolutePath const& path) noexcept {
    // A canonical form is never longer than its path, so it fits.
    ::foundation::os::AbsolutePathText<kPathBytes> const canonical =
        detail::canonical_path_<kPathBytes>(path.value().c_text().view())
            .expect("the canonical form of a path is no longer than the path");
    ::foundation::core::TextView const text = canonical.c_text().view();
    CRUCIBLE_TRY(found, roots.match(text, rights_word_of(Needed)));
    return RootDoor::rooted_<Needed>(roots, found, text);
}

// Opens the part of path beneath the number of its root, as mint_file_at of a
// directory does.
template <typename... Atoms, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileMintAt<Ctx, Rights, Atoms...>
[[nodiscard]] ::foundation::core::Result<Linear<FileOf<Atoms...>>, ::foundation::os::Errno>
mint_file_at(Ctx const& ctx, RootedPath<Rights> const& path, FileMode perms) noexcept {
    CRUCIBLE_TRY(directory, RootDoor::number_of_path_(path));
    constexpr int flags = detail::fold_open_flags<Atoms...>() | ::foundation::os::kOpenNoFollow;
    if constexpr (MakesItsFile<flags>) {
        return RootDoor::open_file_<FileOf<Atoms...>, flags>(
            ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::openat2>(ctx), directory, path.part(), perms);
    } else {
        return RootDoor::open_file_<FileOf<Atoms...>, flags>(
            ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::statx>(
                ctx),
            directory, path.part(), perms);
    }
}

// Opens the part of path beneath the number of its root as a directory, with
// the rights of its root and no other.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDirectoryOpenAt<Ctx, Rights>
[[nodiscard]] ::foundation::core::Result<DirectoryHandleOf<Rights>, ::foundation::os::Errno>
open_directory_at(Ctx const& ctx, RootedPath<Rights> const& path) noexcept {
    CRUCIBLE_TRY(directory, RootDoor::number_of_path_(path));
    return RootDoor::open_directory_<Rights>(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::openat2>(ctx),
                                             directory, path.part());
}

namespace detail {

// Fdatasync or Fsync of a file.  The gate refuses FsyncParentDir, which
// takes a directory, and a file with no sync right.  The door gives EBADF for
// the borrow of an empty handle.  The door is in detail: a sync that a caller
// can call again after a failed sync would report success for bytes that are
// not on the disk.  A writer outside the base syncs through the durable file
// or the durable log, whose types end a file after a failed sync.
template <typename SyncOp, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDescriptorSync<Ctx, SyncOp, Rights>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync_file_(Ctx const& ctx, FileRef<Rights> file) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    if constexpr (std::is_same_v<SyncOp, sync_op::Fdatasync>) {
        return sync_data_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fdatasync>(ctx), descriptor);
    } else {
        return sync_all_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fsync>(ctx), descriptor);
    }
}

}  // namespace detail

// Failed sync of a directory
//   Linux tells the error of a failed writeback one time, and then the entries of the
//   directory look healthy in memory.  So a later sync of the directory passes, also on
//   a new descriptor, while an entry that the failed one lost is not on the disk.  A
//   caller that finds the entry and syncs again would take it as durable.
//
//   So the process keeps the identity of each directory whose sync failed, its device and
//   its inode, in a set, as it does for a durable log.  sync<FsyncParentDir> then gives
//   eio for that directory each time, in each store and each thread of the process, and
//   has_failed_sync tells a caller why.  The key is the directory and not its path.
//
//   A durable file makes its own entry before the sync of its commit.  That sync puts the
//   new entry on the disk, also after an earlier failed one, so commit_at and sync_entry
//   pass there.  A caller that cannot take an entry as durable writes it again: a new
//   file, a new name and a new sync.
//
//   A directory stays in the set after its delete, and a full set counts each directory
//   as one of them, so the set fails closed.  It ends with its process.  A failed sync of
//   a process that ended is a limit of Linux, as for a durable log.

// FsyncParentDir: the fsync of a directory, which flushes its entries.  After it, each
// entry that the directory has is on the disk.  It
// takes the borrow of a directory by its own kind, so a file cannot be
// handed in where an entry flush was meant.  The door gives EBADF for the
// borrow of an empty handle, and EIO for a directory whose earlier sync failed in this
// process (the failed sync of a directory).
template <typename SyncOp, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDirectorySync<Ctx, SyncOp, Rights>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
sync(Ctx const& ctx, DirectoryRef<Rights> dir) noexcept {
    namespace sc = ::fixy::atom::syscall;
    CRUCIBLE_TRY(directory, ::fixy::os::detail::HandleDoor::number_of(dir));
    return detail::sync_found_entries_(::fixy::mint_grant_keys<sc::SyscallId::fsync, sc::SyscallId::fstat>(ctx),
                                       directory);
}

// True when a sync of dir failed in this process (the failed sync of a directory), and
// for the borrow of an empty handle.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat>
[[nodiscard]] inline bool has_failed_sync(Ctx const& ctx, DirectoryRef<Rights> dir) noexcept {
    StatusReadKey const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx);
    return ::fixy::os::detail::HandleDoor::number_of(dir).match(
        [key](::foundation::os::OpenNumber directory) noexcept { return detail::has_failed_sync_(key, directory); },
        [](::foundation::os::Errno) noexcept { return true; });
}

// The most open files of the process: its soft limit (getrlimit of RLIMIT_NOFILE).  Each
// new descriptor gets the lowest free number, and an open with no free number below the
// limit gives emfile.
template <eff::IsCtx Ctx>
    requires CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::getrlimit>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::ElementCount, ::foundation::os::Errno>
open_file_limit(Ctx const& ctx) noexcept {
    return detail::open_file_limit_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::getrlimit>(ctx));
}

// Calls under a directory
//   Each call below takes the borrow of a directory and the path of an entry
//   under it, as a CText: a literal, or the c_text() of a
//   foundation::os::PathText.  Each call asks for the rights of its work on
//   the directory: an open asks for lookup, and also for create when its mode
//   makes a missing file.  A remove asks for remove, a make for create, a
//   rename for create and remove, and a check of an entry for lookup.  The
//   open of a directory gives a handle with the rights of the directory that
//   it opens beneath, and no other right.  So a call that a directory lacks
//   the right for stays out of reach beneath it too.  The kernel reads the
//   path relative to the directory.  Each open folds in O_NOFOLLOW and
//   O_CLOEXEC, so a symbolic link at the last part of the path gives eloop.
//   A call that a signal interrupts runs again, and each other error returns
//   in the Result.  Each call takes the context that the other calls of this
//   header take, because each can park the caller on the disk.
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

// Opens path under dir with the mode and the flags of Atoms.  The kernel reads
// perms only for a mode that creates the file.  A path
// that names no regular file gives eftype, or eisdir for a directory and a mode
// that creates.
template <typename... Atoms, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileMintAt<Ctx, Rights, Atoms...>
[[nodiscard]] inline ::foundation::core::Result<Linear<FileOf<Atoms...>>, ::foundation::os::Errno>
mint_file_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path, FileMode perms) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    constexpr int flags = detail::fold_open_flags<Atoms...>() | ::foundation::os::kOpenNoFollow;
    char const* const text = ::foundation::core::detail::c_text_first_(path);
    if constexpr (MakesItsFile<flags>) {
        return FileDoor::open_file_at_<FileOf<Atoms...>, flags>(
            ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::openat2>(ctx), directory, text, perms);
    } else {
        return FileDoor::open_file_at_<FileOf<Atoms...>, flags>(
            ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::statx>(
                ctx),
            directory, text, perms);
    }
}

// Opens the directory at path under dir, with the rights of dir and no other.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDirectoryOpenAt<Ctx, Rights>
[[nodiscard]] ::foundation::core::Result<DirectoryHandleOf<Rights>, ::foundation::os::Errno>
open_directory_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return FileDoor::own_<DirectoryHandleOf<Rights>>(
        FileDoor::open_directory_at_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::openat2>(ctx), directory,
                                     ::foundation::core::detail::c_text_first_(path)));
}

// Temporary file
//   mint_temporary_file_at opens a regular file with no name in the
//   directory of dir (O_TMPFILE), for reading and writing, with the
//   permission bits perms.  No other process can open the file by a path,
//   and the kernel frees it at the last close of its descriptor, also when
//   the process ends with no close.  The file system of the directory must
//   give O_TMPFILE: a file system that does not gives eopnotsupp.  The borrow
//   of an empty handle gives ebadf, and the call makes no system call.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsTemporaryMint<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<TemporaryFile>, ::foundation::os::Errno>
mint_temporary_file_at(Ctx const& ctx, DirectoryRef<Rights> dir, FileMode perms) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return FileDoor::open_file_at_<TemporaryFile, FileDoor::temporary_flags_>(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::openat2>(ctx), directory, ".", perms);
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
template <eff::IsCtx Ctx>
    requires CtxFitsSealedMemoryMint<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<SealedMemory>, ::foundation::os::Errno>
mint_sealed_memory(Ctx const& ctx, FileOffset length) noexcept {
    return FileDoor::own_linear_<SealedMemory>(detail::make_sealed_memory_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::memfd_create,
                                ::fixy::atom::syscall::SyscallId::fallocate, ::fixy::atom::syscall::SyscallId::fcntl>(
            ctx),
        length.raw()));
}

// Character device
//   mint_character_device_at opens the device node at a path beneath a
//   directory, such as "null" under the root directory "/dev".  The template
//   argument gives the access, and the handle holds the read and the write
//   rights of the access and no other right.  So read_full and write_full take
//   the device, and no door of a file, no sync and no map takes it.  A path
//   that names no character device gives eftype.  No open makes a node, and no
//   terminal becomes the controlling terminal of the process.  The open runs
//   the driver of the node and can wait for the device.

// Opens the character device at path under dir (the calls under a directory).
template <DeviceAccess Access, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDeviceOpenAt<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<CharacterDevice<Access>>, ::foundation::os::Errno>
mint_character_device_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return FileDoor::open_device_at_<Access>(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::statx>(
            ctx),
        directory, ::foundation::core::detail::c_text_first_(path));
}

// File with fs-verity
//   mint_verity_file_at opens the regular file at a path beneath a directory
//   for a read, and admits it only when fs-verity guards it.  The status read
//   of the type gives the attribute STATX_ATTR_VERITY in the same call, so the
//   check is one call.  The kernel refuses each write and each truncate of
//   such a file, also of root, and no call takes fs-verity off a file.  So the
//   bytes and the size of the file never change for the life of the handle,
//   and a rename or an unlink of its path does not touch the opened file.  A
//   map of it is a FrozenMmap of fixy/os/Mmap.h, whose View has no race.
//
//   A path of another type gives eftype.  A file system with no fs-verity,
//   such as tmpfs, gives eopnotsupp, and a file with no fs-verity on a file
//   system that has it gives enodata.  On a kernel with OPENAT2_REGULAR the
//   open asks for a regular file, so the open of a FIFO does not wait.
//
//   fs-verity checks each page against the Merkle tree of the file when the
//   page comes from the disk.  A read error or a page that fails its hash
//   gives EIO to a read, and ends the process with SIGBUS at the access of a
//   map, as for each map of a device page.  The producer of the file enables
//   fs-verity (FS_IOC_ENABLE_VERITY, the tool fsverity enable), on ext4 and
//   f2fs since Linux 5.4 and on btrfs since 5.15.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsVerityOpenAt<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<Linear<VerityFile>, ::foundation::os::Errno>
mint_verity_file_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return FileDoor::open_verity_at_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::statx>(
            ctx),
        directory, ::foundation::core::detail::c_text_first_(path));
}

// Immutable memory
//   mint_immutable_memory makes a memory file that holds the bytes, and seals
//   it against each write (F_SEAL_WRITE), each decrease and each increase of
//   its size (F_SEAL_SHRINK, F_SEAL_GROW) and each later seal (F_SEAL_SEAL).
//   No path names it.  The mint writes the bytes with write, one copy, then
//   adds the four seals in one call, and reads the seals back.  No writable
//   map of the file exists at any time, so the seal of the writes cannot fail
//   with ebusy.  F_SEAL_WRITE also refuses a later writable shared map, which
//   F_SEAL_FUTURE_WRITE would refuse too, but F_SEAL_FUTURE_WRITE leaves an
//   earlier writable map, so the mint takes F_SEAL_WRITE.  The bytes and the
//   size then never change, in this process and in each process that gets a
//   number of the file.  A map of it is a FrozenMmap of fixy/os/Mmap.h.
//
//   An empty View gives einval.  On Linux 6.3 or a subsequent version no
//   program of the memory can start (MFD_NOEXEC_SEAL).
//
//   adopt_immutable_memory takes a descriptor that a C library or another
//   process gave, and gives a handle of a second number of its file only when
//   the file holds the four seals.  A file that takes no seal, such as a
//   regular file, gives einval (F_GET_SEALS).  A memory file that lacks one of
//   the seals gives eperm, also one with F_SEAL_FUTURE_WRITE in place of
//   F_SEAL_WRITE.  A negative descriptor gives ebadf.  The number of the caller
//   stays open, and its owner closes it.
template <eff::IsCtx Ctx>
    requires CtxFitsImmutableMemoryMint<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<ImmutableMemory>, ::foundation::os::Errno>
mint_immutable_memory(Ctx const& ctx, ::foundation::core::View<std::byte const> bytes) noexcept {
    return FileDoor::own_linear_<ImmutableMemory>(detail::make_immutable_memory_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::memfd_create, ::fixy::atom::syscall::SyscallId::write,
                                ::fixy::atom::syscall::SyscallId::fcntl>(ctx),
        first_of_(::foundation::core::detail::BaseLayerRead{}, bytes), bytes.size()));
}

template <eff::IsCtx Ctx>
    requires CtxFitsImmutableMemoryAdopt<Ctx>
[[nodiscard]] inline ::foundation::core::Result<Linear<ImmutableMemory>, ::foundation::os::Errno>
adopt_immutable_memory(Ctx const& ctx, ::fixy::mmap::ForeignDescriptor descriptor) noexcept {
    if (!descriptor.is_open()) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return FileDoor::own_linear_<ImmutableMemory>(detail::adopt_immutable_memory_(
        ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fcntl>(ctx), descriptor.abi_descriptor()));
}

// A rename under a directory with the rights Held.  The rename makes the
// entry of the target and removes the entry of the source, so it needs the
// create and the remove rights.
template <typename Ctx, typename Atomicity, ::fixy::os::RightSet Held>
concept CtxFitsCommitAtomicAt =
    CtxFitsCommitAtomic<Ctx, Atomicity>
    && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::create | ::fixy::os::RightSet::remove>;

namespace detail {

// Renames from to to, the two under dir.  Rename uses renameat, where the
// last writer wins.  RenameAt2NoReplace uses renameat2(RENAME_NOREPLACE),
// which fails with EEXIST when the target exists instead of overwriting it.
// A filesystem without that flag reports EINVAL, and that is passed through
// rather than replaced by a plain rename: the caller chose the no-replace
// semantics, and a silent fallback would be a commit that overwrote what it
// promised not to.  The gate refuses None.  A context of the test source
// takes the rename fault of its thread before the rename (the rename fault
// of a test).  The door is in detail: a rename checks no sync of the file at
// from, so a writer outside the base commits through the durable file, whose
// commit takes only a synced file.
template <typename Atomicity, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsCommitAtomicAt<Ctx, Atomicity, Rights>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
commit_atomic_at_(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText from,
                  ::foundation::core::CText to) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    if constexpr (CtxHasTestSource<Ctx>) {
        CRUCIBLE_TRY(_, take_rename_fault_(RenameCall::entry));
    }
    auto const keys = ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, rename_call_v<Atomicity>>(ctx);
    if constexpr (std::is_same_v<Atomicity, atomicity::Rename>) {
        return rename_replacing_beneath_(keys, directory, from, to);
    } else {
        return rename_no_replace_beneath_(keys, directory, from, to);
    }
}

}  // namespace detail

// Removes the file at path under dir.  A directory at path gives eisdir.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::remove, ::fixy::atom::syscall::SyscallId::openat2,
                                 ::fixy::atom::syscall::SyscallId::unlinkat>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
unlink_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return detail::unlink_beneath_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::unlinkat>(
            ctx),
        directory, path);
}

// Makes the directory at path under dir, with the permission bits perms.
// An entry at path gives eexist.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::create, ::fixy::atom::syscall::SyscallId::openat2,
                                 ::fixy::atom::syscall::SyscallId::mkdirat>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
make_directory_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path,
                  FileMode perms = FileMode::owner_all_others_read_execute) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return detail::make_directory_beneath_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::mkdirat>(
            ctx),
        directory, path, std::to_underlying(perms));
}

// True when an entry is at path under dir, and false when no entry is
// there.  A symbolic link is an entry, and the call does not follow it.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::lookup, ::fixy::atom::syscall::SyscallId::openat2>
[[nodiscard]] inline ::foundation::core::Result<bool, ::foundation::os::Errno>
has_entry_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return detail::has_entry_beneath_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::openat2>(ctx), directory,
                                      path);
}

// The status of the entry at path under dir.  The door opens the entry with
// O_PATH and O_NOFOLLOW, so it reads no data, and a symbolic link at the last
// part gives the status of the link.  A name with no entry gives enoent.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::lookup, ::fixy::atom::syscall::SyscallId::openat2,
                                 ::fixy::atom::syscall::SyscallId::fstat>
[[nodiscard]] inline ::foundation::core::Result<FileStatus, ::foundation::os::Errno>
file_status_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    CRUCIBLE_TRY(directory, ::fixy::os::detail::HandleDoor::number_of(dir));
    return detail::file_status_beneath_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::fstat>(
            ctx),
        directory.raw(), path);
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
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::remove,
                                 ::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::unlinkat>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_tree_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText path) noexcept {
    int const directory = ::fixy::os::detail::HandleDoor::descriptor_of(dir);
    if (directory < 0) {
        return ::foundation::core::err(::foundation::os::Errno::ebadf);
    }
    return detail::remove_tree_beneath_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::unlinkat>(
            ctx),
        directory, path);
}

// Removes each entry below dir, and dir stays as an empty directory (the tree
// removal).
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::remove,
                                 ::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::unlinkat>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
remove_entries_below(Ctx const& ctx, DirectoryRef<Rights> dir) noexcept {
    CRUCIBLE_TRY(directory, ::fixy::os::detail::HandleDoor::number_of(dir));
    return detail::remove_entries_below_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::unlinkat>(
            ctx),
        directory);
}

// Listings
//   for_each_entry and list_entries give the entries of the directory of a
//   borrow, as the doors of foundation/os/Directory.h give the entries of the
//   directory of a path.  for_each_entry gives them in the order of the
//   kernel, which changes from host to host, so its context owns Nondet.
//   list_entries gives at most a bound of them in the byte order of their
//   names, in storage of the allocation door, so its context owns Alloc.  The
//   read of the records can park the caller on the disk, so each context
//   owns IO and Block, and each door asks for the right list.
//
//   Each listing opens "." relative to the directory one more time and reads
//   the new descriptor, so the offset of the handle does not move, and two
//   listings of one handle each give each entry.  The borrow of a handle that
//   holds no descriptor gives the open step with ebadf, and the door makes no
//   system call.  The other errors, and the rules of a visitor, are the ones
//   of foundation/os/Directory.h.

// A context that can list a directory in the order of the kernel.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsEntryListing =
    eff::IsCtx<Ctx> && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::list>
    && eff::CtxOwnsCapability<Ctx, eff::Effect::IO> && eff::CtxOwnsCapability<Ctx, eff::Effect::Block>
    && eff::CtxOwnsCapability<Ctx, eff::Effect::Nondet>;

// A context that can list a directory in the byte order of the names, into storage of
// an allocation door that the caller gives.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsListingInto =
    eff::IsCtx<Ctx> && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::list>
    && eff::CtxOwnsCapability<Ctx, eff::Effect::IO> && eff::CtxOwnsCapability<Ctx, eff::Effect::Block>;

// A context that can list a directory in the byte order of the names.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsSortedListing = CtxFitsListingInto<Ctx, Held> && eff::CtxOwnsCapability<Ctx, eff::Effect::Alloc>;

namespace detail {

// The open number of the borrow dir of a listing, or the open step with the
// error of the borrow, such as ebadf for a handle that holds no descriptor.
template <::fixy::os::RightSet Rights>
[[nodiscard]] inline ::foundation::core::Result<::foundation::os::OpenNumber, ::foundation::os::ListingError>
listing_number_(DirectoryRef<Rights> dir) noexcept {
    return ::fixy::os::detail::HandleDoor::number_of(dir).map_err([](::foundation::os::Errno error) noexcept {
        return ::foundation::os::ListingError{.step = ::foundation::os::ListingStep::open, .error = error};
    });
}

}  // namespace detail

// Gives each entry of the directory of dir to visit, in the order of the
// kernel (the listings).  The cost is one open, one getdents64 call for each
// buffer of records, one call of visit for each entry, and one close.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, ::foundation::os::EntryVisitor Visitor>
    requires CtxFitsEntryListing<Ctx, Rights>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::ListingError>
for_each_entry(Ctx const& ctx, DirectoryRef<Rights> dir, Visitor&& visit) noexcept {
    ::foundation::linear::lend_kept(visit);
    CRUCIBLE_TRY(directory, detail::listing_number_(dir));
    return ::foundation::os::detail::list_directory_at_(eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                                                        eff::extract_bare_from_ctx<eff::Effect::Block>(ctx),
                                                        eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx), directory,
                                                        ::foundation::os::detail::erase_visitor_(visit));
}

// A visitor that holds a linear value by value binds to this overload, so the
// refusal gives its reason.  The overload tests no call, as the twin of
// call_lent does.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Visitor>
    requires CtxFitsEntryListing<Ctx, Rights> && (!::foundation::linear::HoldsNoLinearValue<Visitor>)
void for_each_entry(Ctx const& ctx, DirectoryRef<Rights> dir, Visitor&& visit) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A visitor that can store an entry outside the listing binds to this
// overload, so the refusal gives its reason.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Visitor>
    requires CtxFitsEntryListing<Ctx, Rights>
              && ::foundation::linear::LentCallTo<::foundation::os::Visit, Visitor&,
                                                  ::foundation::os::DirectoryEntry const&>
              && ::foundation::core::StoringRepeatBody<Visitor, ::foundation::os::DirectoryEntry const&>
void for_each_entry(Ctx const& ctx, DirectoryRef<Rights> dir, Visitor&& visit) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// The entries of the directory of dir in the byte order of their names (the
// listings), with at most bound entries.  A directory with more entries gives
// the capacity step, and an error gives no list.  Complexity: one open, one
// getdents64 call for each buffer of records, one append for each entry, a
// sort of n log n compares of names, and one close.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsSortedListing<Ctx, Rights>
[[nodiscard]] ::foundation::core::Result<::foundation::os::EntryList, ::foundation::os::ListingError>
list_entries(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::os::EntryBound bound) noexcept {
    CRUCIBLE_TRY(directory, detail::listing_number_(dir));
    return ::foundation::os::detail::list_entries_at_(
        eff::extract_bare_from_ctx<eff::Effect::Alloc>(ctx), eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
        eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), directory, bound);
}

// The entries of the directory of dir, as the door list_entries above gives them, for
// a caller whose context owns no Alloc and that holds the allocation door apart.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsListingInto<Ctx, Rights>
[[nodiscard]] ::foundation::core::Result<::foundation::os::EntryList, ::foundation::os::ListingError>
list_entries(Ctx const& ctx, eff::Alloc allocation, DirectoryRef<Rights> dir,
             ::foundation::os::EntryBound bound) noexcept {
    CRUCIBLE_TRY(directory, detail::listing_number_(dir));
    return ::foundation::os::detail::list_entries_at_(allocation, eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                                                      eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), directory,
                                                      bound);
}

// Temporary directory
//   mint_temporary_directory makes a new directory under the temporary
//   directory of the host, and gives its owner in a Linear.  The temporary
//   directory of the host is the tmp root of a root set (the root set), /tmp
//   with no plan and no reserved argument that names another.  The owner holds a duplicate of the
//   number of that root, so it outlives the set that it came from.  The name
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
//   it.  The mint of a set opens the temporary directory of the host with
//   O_NOFOLLOW, so a temporary directory whose last part is a symbolic link
//   gives eloop.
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

// The owner of the directory name under the directory.  The door opens
// name beneath directory with O_PATH, O_DIRECTORY and O_NOFOLLOW, reads the
// owner of the open directory with fstat, and closes it.  A file and a
// symbolic link give enotdir, and no entry gives enoent.  The name is one final
// name, with no slash.
[[nodiscard]] ::foundation::core::Result<::fixy::process::UserId, ::foundation::os::Errno>
directory_owner_beneath_(OwnerReadKeys keys, int directory, ::foundation::core::CText name) noexcept;

// The inode number of self/ns/pid beneath the proc root of roots, the named
// file own_pid_namespace of foundation/os/ProcessPath.h: the open of the
// named file, which follows the link of the namespace file to the namespace,
// fstat and the close.
[[nodiscard]] ::foundation::core::Result<::fixy::process::PidNamespaceId, ::foundation::os::Errno>
read_pid_namespace_(StatusReadKey key, ::foundation::core::IO io, ::foundation::core::Block block,
                    ::foundation::os::RootSetRef const& roots) noexcept;

}  // namespace detail

// The read of the id of the pid namespace of the process: the open of the
// namespace file, the status read of its descriptor, and the row of an
// identity read of fixy/os/Process.h.  The door gives the id to its caller,
// and the id changes from host to host, so the row of the identity read
// gives the gate its Nondet.
template <typename Ctx>
concept CtxFitsPidNamespaceRead =
    CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::openat, ::fixy::atom::syscall::SyscallId::fstat>
    && ::fixy::process::CtxFitsIdentityRead<Ctx>;

// A context that can make a temporary directory and sweep the trees of
// ended processes: the read of the namespace, the duplicate and the listing
// of the tmp root of a set, the make and the open of a directory under it,
// the read of the owner of an entry, and the removal of a tree.
template <typename Ctx>
concept CtxFitsTemporaryDirectoryMint =
    CtxFitsPidNamespaceRead<Ctx>
    && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fcntl, ::fixy::atom::syscall::SyscallId::openat2,
                       ::fixy::atom::syscall::SyscallId::mkdirat, ::fixy::atom::syscall::SyscallId::unlinkat,
                       ::fixy::atom::syscall::SyscallId::fstat>
    && CtxFitsEntryListing<Ctx, directory_rights>;

// The id of the pid namespace of the process (the identity door of
// fixy/os/Process.h).  The door opens the namespace file self/ns/pid beneath
// the proc root of roots and reads the status of its descriptor, so its
// context admits the file calls as well as an identity read.  A set whose
// proc root did not open gives the error of that open.
template <eff::IsCtx Ctx>
    requires CtxFitsPidNamespaceRead<Ctx>
[[nodiscard]] inline ::foundation::core::Result<::fixy::process::PidNamespaceId, ::foundation::os::Errno>
read_pid_namespace(Ctx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept {
    return detail::read_pid_namespace_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx),
                                       eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                                       eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), roots);
}

class TemporaryDirectoryDoor;

// The rights of the root of a temporary directory, the temporary directory of
// the host: the lookup that opens the new directory, the create that makes
// it, and the remove that removes it at the end of its owner.  The new
// directory holds the rights of the root that opens it (open_directory_at),
// and its owner fills, syncs and lists it, so the root holds the sync and the
// listing too: each right of a directory.
inline constexpr ::fixy::os::RightSet temporary_parent_rights = directory_rights;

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
            removal_keys_ = other.removal_keys_;
            process_ = other.process_;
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
    [[nodiscard]] ::foundation::os::AbsoluteCText path() const& noexcept { return path_.c_text(); }
    void path() const&& = delete("the path of a temporary owner dangles at the end of the full expression");

private:
    friend class TemporaryDirectoryDoor;

    // Removes the entries below the directory, then the directory, and leaves
    // the owner empty.  The removal takes the keys that the mint made from its
    // context, so the end of the owner needs no context.  A child of a fork holds a
    // copy of the owner, and its parent uses the directory, so the end in a child
    // closes the two numbers and removes nothing.
    void remove_() noexcept {
        if (!directory_.is_open()) return;
        for (UnlinkKeys const keys : removal_keys_) {
            if (!process_.is_caller()) [[unlikely]] {
                break;
            }
            static_cast<void>(
                ::foundation::os::OpenNumber::admit(::fixy::os::detail::HandleDoor::owned_descriptor_of(directory_))
                    .and_then([keys](::foundation::os::OpenNumber directory) noexcept {
                        return detail::remove_entries_below_(keys, directory);
                    }));
            directory_ = DirectoryHandle{};
            static_cast<void>(detail::remove_empty_directory_beneath_(
                keys, ::fixy::os::detail::HandleDoor::owned_descriptor_of(parent_), name_.c_text()));
        }
        directory_ = DirectoryHandle{};
        parent_ = RootHandle<temporary_parent_rights>{};
    }

    // The temporary directory of the host, and the new directory under it.
    RootHandle<temporary_parent_rights> parent_{};
    DirectoryHandle directory_{};
    // The absolute path of the new directory, and its name under the parent.
    ::foundation::os::AbsolutePathText<kPathBytes> path_{};
    TemporaryName name_{};
    // The keys of the removal, from the context of the mint.  An owner that
    // holds a directory holds them.
    ::foundation::core::Option<UnlinkKeys> removal_keys_{};
    // The process of the mint, which alone removes the directory.
    ::foundation::os::OwnerProcess process_{};
};

// Declared here and defined below TemporaryDirectoryDoor, because the door
// names it as a friend, and a friend must already have been declared.
template <eff::IsCtx Ctx>
    requires CtxFitsTemporaryDirectoryMint<Ctx>
[[nodiscard]] ::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>
mint_temporary_directory(Ctx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept;

// The door to the parts of a TemporaryDirectory.  No object of it exists.  Its
// member is private, and its friend is mint_temporary_directory, so an owner
// that holds a directory comes only from the mint, after its gate.
class TemporaryDirectoryDoor final : ::foundation::NoObject<TemporaryDirectoryDoor> {
    template <eff::IsCtx FriendCtx>
        requires CtxFitsTemporaryDirectoryMint<FriendCtx>
    friend auto mint_temporary_directory(FriendCtx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept
        -> ::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>;

    // The body of the mint (the temporary directory).
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>
    make_(Ctx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept;
};

template <eff::IsCtx Ctx>
    requires CtxFitsTemporaryDirectoryMint<Ctx>
[[nodiscard]] ::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>
mint_temporary_directory(Ctx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept {
    return TemporaryDirectoryDoor::make_(ctx, roots);
}

template <class Ctx>
::foundation::core::Result<Linear<TemporaryDirectory>, ::foundation::os::Errno>
TemporaryDirectoryDoor::make_(Ctx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept {
    using ::foundation::os::Errno;
    CRUCIBLE_TRY(owner_process, ::foundation::os::OwnerProcess::try_begin());
    constexpr auto tmp_key = host_root_key<::foundation::os::HostRoot::tmp>();
    CRUCIBLE_TRY(host_path, ::foundation::os::AbsolutePathText<kPathBytes>::copy_of(roots.path_of(tmp_key.slot())));
    CRUCIBLE_TRY(space, read_pid_namespace(ctx, roots));
    CRUCIBLE_TRY(parent, open_root<temporary_parent_rights>(ctx, roots, tmp_key));
    ::fixy::process::ProcessId const process = ::fixy::process::current_process(ctx);
    TemporaryDirectory owner{};
    // The state of the tries: a name is made, a name is in use, or the make
    // failed with another error.
    bool is_made = false;
    ::foundation::core::Option<Errno> failure{};
    for (std::size_t tried = 0; tried < kTemporaryDirectoryTries && !is_made && failure.is_none(); ++tried) {
        std::uint64_t const count = detail::temporary_directory_count.fetch_add_acq_rel(std::uint64_t{1});
        owner.name_ = detail::make_temporary_name_(space, process, TemporaryCount{count});
        owner.path_ = host_path;
        // The path comes before the make, so a path that does not fit makes no
        // directory.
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
    UnlinkKeys const keys =
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::unlinkat>(
            ctx);
    return open_directory_at(ctx, parent.ref(), owner.name_.c_text())
        .match(
            [&](DirectoryHandle directory) noexcept -> ::foundation::core::Result<Linear<TemporaryDirectory>, Errno> {
                owner.parent_ = std::move(parent);
                owner.directory_ = std::move(directory);
                owner.removal_keys_ = ::foundation::core::Option<UnlinkKeys>::some(keys);
                owner.process_ = owner_process;
                return mint_linear<TemporaryDirectory>(std::move(owner));
            },
            [&](Errno error) noexcept -> ::foundation::core::Result<Linear<TemporaryDirectory>, Errno> {
                // The directory is made and holds no entry, so the mint removes
                // it before it gives the error.
                static_cast<void>(detail::remove_empty_directory_beneath_(
                    keys, ::fixy::os::detail::HandleDoor::owned_descriptor_of(parent), owner.name_.c_text()));
                return ::foundation::core::err(error);
            });
}

// Sweep
//   sweep_temporary_directories removes each tree under the temporary
//   directory of the host that a process left with no end of its owner, such
//   as a process that aborted.  The door lists the temporary directory of the
//   host one time, with for_each_entry (the listings), so the listing needs
//   no bound and no allocation at any count of entries.  It removes the tree
//   of an entry with remove_tree_at only when each of these conditions holds:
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
//   The listing gives the entries in the order of the kernel, and the order
//   changes no result.  The sweep removes only an entry that it visits, and a
//   listing gives each entry that no one removes during the listing exactly
//   one time (readdir(3)).  So the sweep visits each tree of an ended process
//   that stays through the listing, in any order, and the report counts the
//   same trees.  The context owns Nondet for the order, as the gate of the
//   namespace read asks.
//
//   The checks and the removal are two steps.  Between them, only the owner of
//   an entry can replace it in a temporary directory with the sticky bit, such
//   as /tmp, and the removal has only the rights of the caller.
//
//   Complexity: one listing of the temporary directory of the host, an open,
//   a status read and a probe for each entry of the form and of the namespace
//   of the caller, and the tree removal of each tree of an ended process.

// The rights of the root of a sweep, the temporary directory of the host: the
// listing of its entries, the lookup of the owner of an entry beneath it,
// and the remove of a tree.  The sweep makes nothing and syncs nothing, so
// its root holds no create and no sync.
inline constexpr ::fixy::os::RightSet sweep_root_rights =
    ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::list | ::fixy::os::RightSet::remove;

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
                // The owner only admits or refuses the entry, and no output
                // reads it, so the read lifts no Nondet.
                OwnerReadKeys const keys = ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2,
                                                                   ::fixy::atom::syscall::SyscallId::fstat>(ctx);
                bool const is_owned = directory_owner_beneath_(keys, directory, name)
                                          .match([caller](UserId owner) noexcept { return owner == caller.user; },
                                                 [](::foundation::os::Errno) noexcept { return false; });
                return is_owned
                    && ::fixy::process::probe_process(ctx, origin.process) == ::fixy::process::ProcessState::gone;
            },
            [] noexcept { return false; });
}

}  // namespace detail

// Removes each tree of an ended process under the temporary directory of the
// host, the tmp root of roots (the sweep).  Not a mint: the door makes
// nothing.
template <eff::IsCtx Ctx>
    requires CtxFitsTemporaryDirectoryMint<Ctx>
[[nodiscard]] ::foundation::core::Result<SweepReport, ::foundation::os::Errno>
sweep_temporary_directories(Ctx const& ctx, ::foundation::os::RootSetRef const& roots) noexcept {
    using ::foundation::os::Errno;
    CRUCIBLE_TRY(space, read_pid_namespace(ctx, roots));
    CRUCIBLE_TRY(host, open_root<sweep_root_rights>(ctx, roots, host_root_key<::foundation::os::HostRoot::tmp>()));
    detail::SweepCaller const caller{.space = space, .user = ::fixy::process::current_user(ctx)};
    int const host_number = ::fixy::os::detail::HandleDoor::owned_descriptor_of(host);
    SweepReport report{};
    auto visit = [&ctx, &host, &report, host_number, caller](::foundation::os::DirectoryEntry const& entry) noexcept {
        ::foundation::core::CText const name = entry.name().c_text();
        if (!detail::is_stale_tree_(ctx, host_number, name, caller)) return ::foundation::os::Visit::proceed;
        remove_tree_at(ctx, host.ref(), name)
            .match([&report](::foundation::core::Unit) noexcept { report.removed += 1; },
                   [&report](Errno error) noexcept {
                       if (error != Errno::enoent) report.failed += 1;
                   });
        return ::foundation::os::Visit::proceed;
    };
    CRUCIBLE_TRY(_, ::fixy::fs::for_each_entry(ctx, host.ref(), visit)
                        .map_err([](::foundation::os::ListingError error) noexcept { return error.error; }));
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
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat>
[[nodiscard]] inline ::foundation::core::Result<FileOffset, ::foundation::os::Errno>
file_size(Ctx const& ctx, FileRef<Rights> file) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    return detail::file_size_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx), descriptor)
        .map([](std::int64_t bytes) noexcept { return FileOffset{bytes}; });
}

// The status of the file.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat>
[[nodiscard]] inline ::foundation::core::Result<FileStatus, ::foundation::os::Errno>
file_status(Ctx const& ctx, FileRef<Rights> file) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    return detail::file_status_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx), descriptor);
}

// Gives the file the owner, the group and the permission bits of from, the
// status of another file.  The owner comes first (fchown) and the bits after it
// (fchmod), because a change of the owner clears bits.  A process that may not
// give the file that owner gets the error of the call, such as eperm, and the file
// keeps its rights.  A process that may not set the group gives the file no
// permission for its group, which would be another group than that of from, and the
// result is without_group.  An error of the bits is the error of the call.  An access
// control list of the other file does not go over.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::write, ::fixy::atom::syscall::SyscallId::fchown,
                                 ::fixy::atom::syscall::SyscallId::fchmod>
[[nodiscard]] inline ::foundation::core::Result<GivenRights, ::foundation::os::Errno>
set_file_rights(Ctx const& ctx, FileRef<Rights> file, FileStatus const& from) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    return detail::set_file_rights_(
        ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::fchown, ::fixy::atom::syscall::SyscallId::fchmod>(
            ctx),
        descriptor, from);
}

// Reads into the run of a frame from the byte offset of the file, until the
// run is full or the file ends.  It gives the count of the bytes.  The door
// takes the ViewMut of the frame by value, as fill does, so the read is the
// one writer of the run.  The read does not move the offset of the file, so
// a reader of one part of a file needs no state of its position.  A read at
// an offset is a positioned access, so it asks for the read and the seek
// rights.  A file of an append open holds no seek right, and a reader of
// such a file opens it again for reading.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Brand, std::size_t Extent>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::read | ::fixy::os::RightSet::seek,
                                 ::fixy::atom::syscall::SyscallId::pread>
[[nodiscard]] inline ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_full_at(Ctx const& ctx, FileRef<Rights> file, ::foundation::core::ViewMut<std::byte, Brand, Extent> buffer,
             FileOffset offset) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    return detail::read_full_at_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::pread>(ctx), descriptor,
                                 first_of_(::foundation::core::detail::BaseLayerRead{}, buffer), buffer.size(),
                                 offset.raw());
}

// Sets the size of the file to length bytes: the file loses each byte at
// length or after it, and a shorter file gets zero bytes up to length.  The
// call changes the bytes of the file, so it asks for the write right.  A file
// of an append open holds it, and the next append writes at the new end.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::write, ::fixy::atom::syscall::SyscallId::ftruncate>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
set_file_size(Ctx const& ctx, FileRef<Rights> file, FileOffset length) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file));
    return detail::set_size_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::ftruncate>(ctx), descriptor,
                             length.raw());
}

// Sets the size of sealed memory to length bytes.  The seal of the shrink
// lives on the memory, so the kernel refuses a decrease with eperm through
// each descriptor, this one too.  An increase adds zero bytes.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::write, ::fixy::atom::syscall::SyscallId::ftruncate>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
set_file_size(Ctx const& ctx, ::fixy::os::HandleRef<::fixy::os::kind::SealedMemory, Rights> memory,
              FileOffset length) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(memory));
    return detail::set_size_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::ftruncate>(ctx), descriptor,
                             length.raw());
}

// A read and a write take the borrow of a handle of each kind that holds the
// right: a file, a socket or a perf event.  A directory holds neither right.
// The read takes the ViewMut of a frame by value, as fill does, so the read
// is the one writer of the run.
template <class Kind, ::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Brand, std::size_t Extent>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::read, ::fixy::atom::syscall::SyscallId::read>
[[nodiscard]] inline ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_full(Ctx const& ctx, ::fixy::os::HandleRef<Kind, Rights> handle,
          ::foundation::core::ViewMut<std::byte, Brand, Extent> buffer) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(handle));
    return detail::read_full_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::read>(ctx), descriptor,
                              first_of_(::foundation::core::detail::BaseLayerRead{}, buffer), buffer.size());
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
write_full_of_(WriteKey key, ::foundation::os::OpenNumber descriptor, void const* first, std::size_t count) noexcept {
    constexpr ::fixy::os::detail::PipeSignal signal = ::fixy::os::detail::pipe_signal_of_(^^Kind);
    if constexpr (CtxHasTestSource<Ctx>) {
        return write_full_test_(key, descriptor, first, count, signal);
    } else {
        return write_full_(key, descriptor, first, count, signal);
    }
}

}  // namespace detail

template <class Kind, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::write, ::fixy::atom::syscall::SyscallId::write>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full(Ctx const& ctx, ::fixy::os::HandleRef<Kind, Rights> handle,
           ::foundation::core::View<std::byte const> buffer) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(handle));
    return detail::write_full_of_<Ctx, Kind>(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::write>(ctx),
                                             descriptor, first_of_(::foundation::core::detail::BaseLayerRead{}, buffer),
                                             buffer.size());
}

template <class Kind, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileCallWith<Ctx, Rights, ::fixy::os::RightSet::write, ::fixy::atom::syscall::SyscallId::write>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
write_full(Ctx const& ctx, ::fixy::os::HandleRef<Kind, Rights> handle, ::foundation::core::TextView text) noexcept {
    CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(handle));
    return detail::write_full_of_<Ctx, Kind>(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::write>(ctx),
                                             descriptor, ::foundation::core::detail::text_first_(text), text.size());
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
    template <eff::IsCtx Ctx>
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
//   A test makes the next entry step of its thread fail with a stated errno,
//   so it can test the path of a failed commit: the error of a file system
//   with no RENAME_NOREPLACE, a full disk, or an error of the device.
//   RenameFaultScope::arm(test, failure) starts the fault on the calling
//   thread.  The next commit of a durable file gives the errno of failure
//   before its link or its rename, and makes no system call.  The fault is
//   then spent, so a commit after it runs as before.  The end of the scope
//   ends a fault that no commit spent.  RenameFaultScope::arm(test, failure,
//   RenameCall::exchange) lets each commit pass, and refuses the next exchange
//   of two names (set_log_aside_at).
//
//   Only a context of the test source reaches the fault (CtxHasTestSource), as
//   for the write fault of a test: the commit reads the fault only for such a
//   context, under if constexpr.  The arm takes a context that owns Test.  A
//   thread holds one commit fault at a time, the rename fault or the sync
//   fault, and a second arm while a scope lives ends the process.  The scope
//   does not copy or move.  The durable replace commits through the durable
//   file, so the fault reaches it.

// The error of the next rename under the rename fault of a test.
enum class RenameFailure : std::uint8_t {
    // EINVAL: the file system has no RENAME_NOREPLACE and no RENAME_EXCHANGE.
    not_supported,
    // ENOSPC: the file system has no room for the new entry.
    no_space,
    // EIO: the device gave an error.
    device_error,
    // EOPNOTSUPP: the file system refuses the call.
    call_refused,
};

namespace detail {

// Starts the rename fault of the calling thread on call with failure.  A thread
// that holds a rename fault ends the process.
void arm_rename_fault_(RenameFailure failure, RenameCall call) noexcept;

// Ends the rename fault of the calling thread.
void end_rename_fault_() noexcept;

}  // namespace detail

// The rename fault of the calling thread, from its arm to its end (the rename
// fault of a test).
class [[nodiscard]] RenameFaultScope {
public:
    // Starts the rename fault of the calling thread.  A thread that holds a
    // rename fault ends the process.
    template <eff::IsCtx Ctx>
        requires eff::CtxOwnsCapability<Ctx, eff::Effect::Test>
    [[nodiscard]] static RenameFaultScope arm(Ctx const&, RenameFailure failure,
                                              RenameCall call = RenameCall::entry) noexcept {
        detail::arm_rename_fault_(failure, call);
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

// Sync fault of a test
//   A test makes the next sync of a durable file on its thread fail with
//   EIO, as an error of the writeback does, so it can test the end of a
//   durable file after a failed sync.  SyncFaultScope::arm(test) starts the
//   fault on the calling thread.  The next sync of a durable file gives eio
//   and makes no system call, and the fault is then spent.  The end of the
//   scope ends a fault that no sync spent.  SyncFaultScope::arm(test,
//   SyncCall::entry) lets each sync of a durable file pass, and refuses the next
//   sync of the directory after the entry of a commit.  SyncCall::exchange refuses
//   the next sync of the directory after an exchange (set_log_aside_at).
//
//   The fault and the rename fault of a test share one cell of the thread, so
//   a thread holds one of the two at a time, and a second arm while a scope
//   lives ends the process.  Only a context of the test source reaches the
//   fault, as for the rename fault.  The scope does not copy or move.

namespace detail {

// Starts the sync fault of the calling thread on call.  A thread that holds a
// rename fault or a sync fault ends the process.
void arm_sync_fault_(SyncCall call) noexcept;

// Ends the sync fault of the calling thread.
void end_sync_fault_() noexcept;

}  // namespace detail

// The sync fault of the calling thread, from its arm to its end (the sync
// fault of a test).
class [[nodiscard]] SyncFaultScope {
public:
    // Starts the sync fault of the calling thread.  A thread that holds a
    // rename fault or a sync fault ends the process.
    template <eff::IsCtx Ctx>
        requires eff::CtxOwnsCapability<Ctx, eff::Effect::Test>
    [[nodiscard]] static SyncFaultScope arm(Ctx const&, SyncCall call = SyncCall::file) noexcept {
        detail::arm_sync_fault_(call);
        return SyncFaultScope{};
    }

    SyncFaultScope(SyncFaultScope const&) = delete("a scope is the one sync fault of its thread: keep it where the "
                                                   "arm made it");
    SyncFaultScope(SyncFaultScope&&) = delete("a scope is the one sync fault of its thread: keep it where the arm "
                                              "made it");
    SyncFaultScope& operator=(SyncFaultScope const&) = delete("a scope is the one sync fault of its thread");
    SyncFaultScope& operator=(SyncFaultScope&&) = delete("a scope is the one sync fault of its thread");
    ~SyncFaultScope() { detail::end_sync_fault_(); }

private:
    constexpr SyncFaultScope() noexcept = default;
};

// Rights fault of a test
//   RightsFaultScope::arm(test, failure) changes the next change of the rights of a
//   durable file on its thread.  With other_user and other_group, the file must get an
//   owner or a group that no process but root may give, and the kernel refuses the
//   call as it does for a log of another user.  With device_error, the change gives
//   EIO.  The fault shares the cell of the rename fault and of the sync fault, so a
//   thread holds one of the three at a time.

namespace detail {

// Starts the rights fault of the calling thread with failure.  A thread that holds a
// commit fault ends the process.
void arm_rights_fault_(RightsFailure failure) noexcept;

// Ends the rights fault of the calling thread.
void end_rights_fault_() noexcept;

// The status whose rights a durable file gets in place of from, or the error of the
// change, when the rights fault of the calling thread is due, and spends the fault.
// With no fault, it gives from.  Only the change of the rights of a durable file, for
// a context of the test source, calls it, before its call.
[[nodiscard]] ::foundation::core::Result<FileStatus, ::foundation::os::Errno>
take_rights_fault_(FileStatus from) noexcept;

}  // namespace detail

// The rights fault of the calling thread, from its arm to its end (the rights fault
// of a test).
class [[nodiscard]] RightsFaultScope {
public:
    template <eff::IsCtx Ctx>
        requires eff::CtxOwnsCapability<Ctx, eff::Effect::Test>
    [[nodiscard]] static RightsFaultScope arm(Ctx const&, RightsFailure failure) noexcept {
        detail::arm_rights_fault_(failure);
        return RightsFaultScope{};
    }

    RightsFaultScope(RightsFaultScope const&) = delete("a scope is the one rights fault of its thread");
    RightsFaultScope(RightsFaultScope&&) = delete("a scope is the one rights fault of its thread");
    RightsFaultScope& operator=(RightsFaultScope const&) = delete("a scope is the one rights fault of its thread");
    RightsFaultScope& operator=(RightsFaultScope&&) = delete("a scope is the one rights fault of its thread");
    ~RightsFaultScope() { detail::end_rights_fault_(); }

private:
    constexpr RightsFaultScope() noexcept = default;
};

// Plain file system of a test
//   While a PlainFileSystemScope lives, the durable files of its thread find neither
//   O_TMPFILE nor RENAME_NOREPLACE, as on NFS: the open of a file with no name gives
//   eopnotsupp, and the keep rename gives einval, each with no system call.  So a test
//   reaches the fallback of the durable file on each file system.  The scope spends
//   nothing, and it is no commit fault, so a thread can hold one beside it.  Only a
//   context of the test source reaches it, as for the rename fault.  A child of a fork
//   keeps the scope of the thread that made it.

// What a hard link gives on the plain file system of a test.
enum class PlainLinks : std::uint8_t {
    // The answer of the real file system.
    real,
    // EPERM: the file system has no hard links.
    absent,
};

namespace detail {

// Starts the plain file system of the calling thread with links.  A thread that holds
// one ends the process.
void arm_plain_file_system_(PlainLinks links) noexcept;

// Ends the plain file system of the calling thread.
void end_plain_file_system_() noexcept;

// True while the calling thread holds a plain file system of a test.  Only the open and
// the commit of a durable file, for a context of the test source, call it.
[[nodiscard]] bool is_plain_file_system_() noexcept;

// True while the plain file system of the calling thread has no hard links.  Only the
// commit of a durable file, for a context of the test source, calls it.
[[nodiscard]] bool has_no_plain_links_() noexcept;

}  // namespace detail

// The plain file system of the calling thread, from its arm to its end (the plain file
// system of a test).
class [[nodiscard]] PlainFileSystemScope {
public:
    template <eff::IsCtx Ctx>
        requires eff::CtxOwnsCapability<Ctx, eff::Effect::Test>
    [[nodiscard]] static PlainFileSystemScope arm(Ctx const&, PlainLinks links = PlainLinks::real) noexcept {
        detail::arm_plain_file_system_(links);
        return PlainFileSystemScope{};
    }

    PlainFileSystemScope(PlainFileSystemScope const&) = delete("a scope is the one plain file system of its thread");
    PlainFileSystemScope(PlainFileSystemScope&&) = delete("a scope is the one plain file system of its thread");
    PlainFileSystemScope&
    operator=(PlainFileSystemScope const&) = delete("a scope is the one plain file system of its thread");
    PlainFileSystemScope&
    operator=(PlainFileSystemScope&&) = delete("a scope is the one plain file system of its thread");
    ~PlainFileSystemScope() { detail::end_plain_file_system_(); }

private:
    constexpr PlainFileSystemScope() noexcept = default;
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
template <class Marker, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileMintAt<Ctx, Rights, read_only> && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::read>
          && ::foundation::core::AllocationCapability<Marker>
[[nodiscard]] inline ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
read_whole_at(Ctx const& ctx, Marker allocation, DirectoryRef<Rights> dir, ::foundation::core::CText path,
              ::foundation::core::GrowText& text) noexcept {
    ReadKey const read_key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::read>(ctx);
    return mint_file_at<read_only>(ctx, dir, path)
        .and_then([read_key, allocation, &text](Linear<FileOf<read_only>> opened) noexcept
                      -> ::foundation::core::Result<std::size_t, ::foundation::os::Errno> {
            FileOf<read_only> const file = std::move(opened).consume();
            CRUCIBLE_TRY(descriptor, ::fixy::os::detail::HandleDoor::number_of(file.ref()));
            return detail::read_all_into_(read_key, descriptor, allocation, text);
        });
}

// Durable replace
//   replace_file_at puts new bytes in place of the file name under dir with
//   the steps of a durable file (the durable file below): it writes the bytes
//   to a durable file under dir, it syncs the data of that file, it puts the
//   file at name, and it syncs dir.  So a reader of name sees the whole old
//   file or the whole new file, also after a crash at each step.  A step that
//   gives an error ends the durable file and gives the errno of its fault, and
//   the old file stays whole.  An error of the last sync comes after the entry
//   is at name: the new file is there, but its entry is not sure to be on the
//   disk.  A truncate and a write of the file in place is no alternative: a
//   crash between them leaves the file empty or cut.
//
//   The commit of the door is a tag of fixy::fs::atomicity.  With Rename, the
//   door replaces each entry at name, and it gives Unit.  With
//   RenameAt2NoReplace, the door keeps an entry at name and gives
//   ReplaceOutcome::kept_entry, and it gives ReplaceOutcome::written when it
//   made the entry.  A file system with neither RENAME_NOREPLACE nor hard links
//   has no call that keeps an entry.  The door then gives eopnotsupp and makes no
//   entry, and it never replaces one: the caller chose the keep.  Another step
//   can give eopnotsupp too.  So an error of RenameAt2NoReplace is the whole
//   DurableFault, and its step DurableStep::keep tells that case from the others.
//
//   name and seven characters must fit in one entry of the file system, for
//   the temporary name of the replace commit, else the door gives
//   enametoolong.  name is one final name (EntryName::try_from of
//   foundation/os/EntryName.h): a name that is empty, that holds more than 255
//   bytes, a slash or a zero, or that is "." or ".." gives einval.
//   The new file has the permission bits owner_read_write_others_read.  The
//   bytes are a View of bytes or the characters of a TextView, the buffers
//   that write_full takes.
//
//   Complexity: one open of the directory and one of the file, then one
//   write, one sync of the file, one link and one rename for the replace
//   commit or one link for the keep commit, and one sync of the directory.

// The count of the temporary names that a replace commit of a durable file
// tries (the durable replace).
inline constexpr std::uint64_t kReplaceTries = 64;

// The count of the exclusive names that the fallback of the mint of a durable file
// tries.  No other writer makes such a name, so only a server that lost the answer to an
// open that passed gives eexist.
inline constexpr std::uint64_t kExclusiveTries = 4;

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

// Durable file
//   A durable file is a file that a writer fills and then puts at a name
//   under a directory, so a reader of the name sees the whole old file or the
//   whole new file, also after a crash at each step.  Its state is in its
//   type, so the order of the steps holds by type:
//
//     mint_durable_file_at<Commit>(ctx, proc, dir)   DurableFile<Open, Commit>
//     write_full(ctx, file, bytes)                   DurableFile<Written, Commit>
//     sync(ctx, file)                                DurableFile<Synced, Commit>
//     commit_at(ctx, proc, file, name)               DurableCommitted<Commit>
//
//   commit_at is two steps in one door: the entry at the name, and the sync of
//   the directory.  A writer of many files takes the two apart, so it can sync the
//   directories of all of them at one time (fixy/os/DurableBatch.h):
//
//     name_at(ctx, proc, file, name)                 DurableFile<Named, Commit>
//     sync_entry(ctx, file)                          Unit
//
//   Each door consumes the file, and DurableFile is linear, so each path
//   gives the file to the next door or to abandon.  write_full takes a file
//   that is Open or Written, sync takes only a Written file, and commit_at and
//   name_at take only a Synced file.  So no name comes before a sync.  sync_entry
//   takes only a Named file.  So no writer calls an entry durable that no sync of
//   its directory follows.
//
//   The mint opens a file with no name in the directory (O_TMPFILE), so no
//   two writers share a name, and no reader sees the file before its commit.
//   A file system with no O_TMPFILE, such as NFS, gives eopnotsupp, and the mint
//   then opens a file of its own with an exclusive name: ".durable-" and a random
//   UUID, which the kernel gives beneath the proc root of the caller.  The file
//   holds a second handle of the directory, so the commit puts the file in the
//   directory of the mint, and no caller gives another.
//
//   No writer makes the exclusive name of another writer, also on another host and
//   after a restart.  So a late call of a client for the name of an ended writer
//   meets no live file, and a writer needs no lock and no look at its name.  A lock
//   proves less: a network file system can keep it inside one host, and a client can
//   answer a look from its cache of names.
//
//   A writer that stops leaves its exclusive name, which costs its bytes and hides no
//   entry.  No writer removes the name of another one, because nothing here proves
//   that the other writer ended.  The owner of the lock of a directory has that proof,
//   and remove_left_names of fixy/os/DirectoryLock.h removes the names for it.
//
//   A step that gives an error ends the file and gives a DurableFault: the
//   step and the errno.  The fault holds no file.  So after a failed sync, no
//   second sync of the same descriptor can report success: Linux marks the
//   pages of a failed writeback clean, and a second fdatasync gives zero with
//   no byte on the disk.  The caller writes the data again from its source,
//   into a new durable file.  The end removes the exclusive name of a file of
//   the fallback, and the kernel frees a file with no name at its close.
//
//   The commit with Rename replaces each entry at the name, and the commit
//   with RenameAt2NoReplace keeps one.  A file with no name links to the name
//   with linkat for the keep, and an entry at the name gives
//   ReplaceOutcome::kept_entry.  For the replace, it links to a temporary
//   name, the name and ".tmp-" and two hexadecimal digits, and renames that
//   name onto the name.  A link that the kernel refuses by the descriptor
//   goes through the magic link of the descriptor beneath the proc root that
//   the commit takes (ProcRoot).  A file of the fallback renames its
//   exclusive name.  A file system with no RENAME_NOREPLACE, such as NFS, gives
//   einval for the keep.  The commit then links the file to the name, and
//   removes the exclusive name.  A server can lose the answer to a link that
//   passed, and the second try of the client then gives eexist.  So after eexist
//   the commit compares the entry at the name with its own file, and its own file
//   is written and not kept.  A file system with no hard links refuses the link too,
//   and the commit then gives the step keep with eopnotsupp and makes no entry.
//   Then the commit syncs the directory, because the link and the rename
//   return before the entry reaches the disk.  An error of that sync comes
//   after the entry is at the name: the new file is there, but its entry is
//   not sure to be on the disk.  A context of the test source takes the
//   rename fault of a test before the call that makes the entry, and the sync
//   fault of a test before the sync of the file.

// The states of a durable file (the durable file).
namespace durable_state {

// Open: the mint gave the file, and it holds no byte of the writer.
struct Open final {};

// Written: a write put bytes in the file.
struct Written final {};

// Synced: the bytes of the file are on the disk.
struct Synced final {};

// Named: the file has its entry, and the entry can still be only in memory.
struct Named final {};

}  // namespace durable_state

// A state of a durable file.
template <class State>
concept DurableState = std::is_same_v<State, durable_state::Open> || std::is_same_v<State, durable_state::Written>
                    || std::is_same_v<State, durable_state::Synced> || std::is_same_v<State, durable_state::Named>;

// A state in which a durable file takes a write.
template <class State>
concept DurableWritable = std::is_same_v<State, durable_state::Open> || std::is_same_v<State, durable_state::Written>;

// The step of a durable file or of a durable log that gave an error.  cut is
// the cut of a log, and poisoned is the refusal of the file of a log that a
// failed sync of the process poisoned (the durable log).  format, corrupt,
// frame_size and log_size are the refusals of a framed log (the framed log).
// format gives ebadmsg for a file of another form, and eopnotsupp for a log of an
// earlier or a later version (framed_log_version_at).  log_size is the refusal of a read
// past damage for a log above the bound of its caller, and of an append that would take a
// log past it.  keep gives eopnotsupp: the file system has neither a rename that keeps an
// entry nor hard links, so no keep commit passes on it.
enum class DurableStep : std::uint8_t {
    open,
    owner,
    rights,
    write,
    sync,
    link,
    rename,
    directory_sync,
    cut,
    poisoned,
    format,
    corrupt,
    frame_size,
    log_size,
    keep,
};

// The end of a durable file that a step refused: the step, the errno of the
// kernel, and the offset of the frame that a read of a framed log refused,
// or zero.  The fault holds no file, so no step runs again on the descriptor
// of the file.
struct DurableFault {
    DurableStep step = DurableStep::open;
    ::foundation::os::Errno error = ::foundation::os::Errno::eio;
    FileOffset offset{0};
};

// The result of the commit of a durable file with the commit Commit: Unit for
// Rename, and the ReplaceOutcome for RenameAt2NoReplace.
template <ReplaceCommit Commit>
using DurableCommitted =
    std::conditional_t<std::is_same_v<Commit, atomicity::Rename>, ::foundation::core::Unit, ReplaceOutcome>;

// The result of a durable replace with the commit Commit: Unit or an errno for Rename,
// and the ReplaceOutcome or the whole fault for RenameAt2NoReplace.
template <ReplaceCommit Commit>
using ReplaceResult =
    ::foundation::core::Result<DurableCommitted<Commit>, std::conditional_t<std::is_same_v<Commit, atomicity::Rename>,
                                                                            ::foundation::os::Errno, DurableFault>>;

// The rights of a directory under which a door puts a durable file: the
// lookup and the create of the file, the remove of a file of a failed step,
// and the sync of the entry.  A root of a writer of durable files asks for
// this set.
inline constexpr ::fixy::os::RightSet durable_directory_rights =
    ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::create | ::fixy::os::RightSet::remove
    | ::fixy::os::RightSet::sync;

// The second handle of the directory of a durable file, with the rights of a
// durable directory and no other.
using DurableDirectory = DirectoryHandleOf<durable_directory_rights>;

// The gate of a durable file with the commit Commit under a directory with
// the rights Held: the open of a file with no name under the directory, the
// second handle of the directory, the link or the rename of the commit and
// the remove of a name after an error, and the sync of the directory.  A file of
// the fallback also needs the read of its random name.
// The mint makes the keys of the remove of a name after an error from its
// context, and the file holds them, so the end of the file needs no context.
template <typename Ctx, typename Commit, ::fixy::os::RightSet Held>
concept CtxFitsDurableFileAt =
    ReplaceCommit<Commit> && CtxFitsTemporaryMint<Ctx, Held>
    && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::unlinkat, ::fixy::atom::syscall::SyscallId::read>
    && ::fixy::os::HoldsRights<Held, durable_directory_rights>;

// The commit of a durable file with the commit Commit: the rename of the
// commit beneath the directory of the file, or the link that stands in for it, and
// the compare of the entry at the name with the file.
template <typename Ctx, typename Commit>
concept CtxFitsDurableCommit =
    ReplaceCommit<Commit>
    && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::openat2, detail::rename_call_v<Commit>,
                       ::fixy::atom::syscall::SyscallId::linkat, ::fixy::atom::syscall::SyscallId::fstat,
                       ::fixy::atom::syscall::SyscallId::fsync>;

template <DurableState State, ReplaceCommit Commit>
class DurableFile;

namespace detail {
class DurableFileDoor;
}  // namespace detail

// A durable file in the state State with the commit Commit (the durable
// file).  Only the doors of the durable file make one.
template <DurableState State, ReplaceCommit Commit>
class [[nodiscard]][[= ::foundation::linear::linear{}]] DurableFile final {
public:
    using state_type = State;
    using commit_type = Commit;

    DurableFile(DurableFile const&) = delete("a durable file is the one writer of its descriptor: a copy would let two "
                                             "doors write or sync it");
    DurableFile& operator=(DurableFile const&) = delete("a durable file is the one writer of its descriptor");
    DurableFile(DurableFile&&) noexcept = default;
    DurableFile& operator=(DurableFile&&) = delete("an assignment over a durable file would drop the file that it "
                                                   "holds: give the file to a door of the durable file");
    ~DurableFile() = default;

    // True for a file of the fallback, whose file system has no O_TMPFILE.  Only there can
    // a stopped writer leave an exclusive name.  So an owner learns from its own write if
    // remove_left_names of fixy/os/DirectoryLock.h has work, with no call of the kernel.
    [[nodiscard]] bool has_exclusive_name() const noexcept { return fallback_name_.is_some(); }

private:
    friend class detail::DurableFileDoor;

    template <DurableState OtherState, ReplaceCommit OtherCommit>
    friend class DurableFile;

    // The exclusive name of a file of the fallback.
    using FallbackName = detail::ExclusiveName;

    DurableFile(TemporaryFile&& file, DurableDirectory&& directory,
                ::foundation::core::Option<FallbackName> fallback_name, UnlinkKeys removal_keys,
                ::foundation::os::OwnerProcess process) noexcept
        : file_{std::move(file)},
          directory_{std::move(directory)},
          fallback_name_{fallback_name},
          removal_keys_{removal_keys},
          process_{process} {}

    // The file of previous in the state State: the door of the step that
    // advances the file consumes previous here.
    template <DurableState Previous>
        requires(!std::is_same_v<Previous, State>)
    explicit DurableFile(DurableFile<Previous, Commit>&& previous) noexcept
        : file_{std::move(previous.file_)},
          directory_{std::move(previous.directory_)},
          fallback_name_{previous.fallback_name_},
          removal_keys_{previous.removal_keys_},
          process_{previous.process_} {}

    TemporaryFile file_{};
    DurableDirectory directory_{};
    // No value for a file with no name.
    ::foundation::core::Option<FallbackName> fallback_name_{};
    // The keys of the remove of the name of a file of the fallback, from the
    // context of the mint.
    [[no_unique_address]] UnlinkKeys removal_keys_;
    // The process of the mint, whose end alone removes the exclusive name.
    ::foundation::os::OwnerProcess process_{};
};

namespace detail {

// The errno of a step that failed, or the errno zero for a step that passed:
// the kernel gives no error zero.  A door of a linear file reads the result of
// a step here, because an arm of a match takes no linear value.
template <class T>
[[nodiscard]] constexpr ::foundation::os::Errno
failure_of_(::foundation::core::Result<T, ::foundation::os::Errno> const& result) noexcept {
    return result.match([](T const&) noexcept { return ::foundation::os::Errno{}; },
                        [](::foundation::os::Errno const& error) noexcept { return error; });
}

// The errno zero, which failure_of_ gives for a step that passed.
inline constexpr ::foundation::os::Errno kStepPassed{};

// The class whose key settles the durable files of a batch: a class of the base.  The
// batch of fixy/os/DurableBatch.h is the one that makes its key for the door below.
template <class Batch>
concept BatchOfDurableFiles = std::is_class_v<Batch> && ::foundation::reflect::is_class_of_the_base_(^^Batch);

// How a request of a batch ended: the count of the bytes that it moved or its error, or
// no value for a request that the kernel did not take.
using RequestEnd =
    ::foundation::core::Option<::foundation::core::Result<::foundation::core::ByteCount, ::foundation::os::Errno>>;

// The doors of the durable file.  Each door takes the file by an rvalue, and
// it gives the file to the next state or ends it at end_.
class DurableFileDoor final : ::foundation::NoObject<DurableFileDoor> {
public:
    // The open of the mint of a durable file under dir (the durable file).  A file of
    // the fallback takes its random name beneath proc.
    template <ReplaceCommit Commit, class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<DurableFile<durable_state::Open, Commit>, DurableFault>
    open_(Ctx const& ctx, ProcRootRef proc, DirectoryRef<Rights> dir, FileMode perms) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        using Opened = core::Result<DurableFile<durable_state::Open, Commit>, DurableFault>;
        CRUCIBLE_TRY(process, ::foundation::os::OwnerProcess::try_begin().map_err(
                                  [](Errno error) noexcept { return DurableFault{DurableStep::open, error}; }));
        ExclusiveNameKeys const name_keys =
            ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::read>(
                ctx);
        UnlinkKeys const removal_keys = ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2,
                                                                ::fixy::atom::syscall::SyscallId::unlinkat>(ctx);
        // The second handle holds the rights of a durable directory, the part
        // of the rights of dir that each step of the file uses.
        return open_directory_at(ctx, dir.template restrict<durable_directory_rights>(), ".")
            .match(
                [name_keys, removal_keys, process, proc, perms](DurableDirectory directory) noexcept -> Opened {
                    int const at = ::fixy::os::detail::HandleDoor::descriptor_of(directory.ref());
                    return open_unnamed_<Ctx>(name_keys.template key<::fixy::atom::syscall::SyscallId::openat2>(), at,
                                              perms)
                        .match(
                            [&directory, removal_keys, process](Linear<TemporaryFile> opened) noexcept -> Opened {
                                return DurableFile<durable_state::Open, Commit>{std::move(opened).consume(),
                                                                                std::move(directory), core::none,
                                                                                removal_keys, process};
                            },
                            [&directory, name_keys, removal_keys, process, proc,
                             perms](Errno refusal) noexcept -> Opened {
                                if (refusal != Errno::eopnotsupp) {
                                    return core::err(DurableFault{DurableStep::open, refusal});
                                }
                                return open_fallback_<Commit>(name_keys, removal_keys, process, proc,
                                                              std::move(directory), perms);
                            });
                },
                [](Errno error) noexcept -> Opened { return core::err(DurableFault{DurableStep::open, error}); });
    }

    // True when the directory of number takes a file with no name, so no durable file
    // under it has an exclusive name.  The open makes a file that ends at once.
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<bool, ::foundation::os::Errno>
    has_unnamed_files_(BeneathOpenKey key, ::foundation::os::OpenNumber number) noexcept {
        using ::foundation::os::Errno;
        using Asked = ::foundation::core::Result<bool, Errno>;
        return open_unnamed_<Ctx>(key, number.raw(), FileMode::owner_read_write)
            .match(
                [](Linear<TemporaryFile> opened) noexcept -> Asked {
                    TemporaryFile const ended = std::move(opened).consume();
                    return ended.is_open();
                },
                [](Errno refusal) noexcept -> Asked {
                    if (refusal == Errno::eopnotsupp) return false;
                    return ::foundation::core::err(refusal);
                });
    }

    // Gives file the owner, the group and the permission bits of from
    // (set_file_rights), and puts what the file got into given.  Or it ends the file
    // with a fault: the step owner when the process may not give the file the owner of
    // from, and the step rights for each other error.  The file is open and holds no
    // byte, so no reader takes a byte under other rights.
    template <ReplaceCommit Commit, class Ctx>
    [[nodiscard]] static ::foundation::core::Result<DurableFile<durable_state::Open, Commit>, DurableFault>
    take_rights_(Ctx const& ctx, DurableFile<durable_state::Open, Commit>&& file, FileStatus const& from,
                 GivenRights& given) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        DurableFile<durable_state::Open, Commit> held{std::move(file)};
        core::Result<FileStatus, Errno> wanted{from};
        if constexpr (CtxHasTestSource<Ctx>) wanted = take_rights_fault_(from);
        FileStatus const rights = core::Result<FileStatus, Errno>{wanted}.value_or(from);
        Errno failure = failure_of_(wanted);
        if (failure == kStepPassed) {
            core::Result<GivenRights, Errno> const changed = set_file_rights(ctx, held.file_.ref(), rights);
            failure = failure_of_(changed);
            given = core::Result<GivenRights, Errno>{changed}.value_or(GivenRights::each_right);
        }
        if (failure == kStepPassed) return held;
        // A full quota and an error of the device are no change of the user.
        bool const is_refused = failure == Errno::eperm || failure == Errno::einval;
        bool const is_other_owner =
            is_refused && file_status(ctx, held.file_.ref()).is_ok_and([&rights](FileStatus const& now) noexcept {
                return now.owner != rights.owner;
            });
        DurableStep const step = is_other_owner ? DurableStep::owner : DurableStep::rights;
        return core::err(end_(std::move(held), DurableFault{step, failure}));
    }

    // The write of bytes, a View of bytes or a TextView, into file.
    template <class State, ReplaceCommit Commit, class Ctx, class Bytes>
    [[nodiscard]] static ::foundation::core::Result<DurableFile<durable_state::Written, Commit>, DurableFault>
    write_(Ctx const& ctx, DurableFile<State, Commit>&& file, Bytes bytes) noexcept {
        DurableFile<State, Commit> held{std::move(file)};
        ::foundation::os::Errno const failure = failure_of_(::fixy::fs::write_full(ctx, held.file_.ref(), bytes));
        if (failure != kStepPassed) {
            return ::foundation::core::err(end_(std::move(held), DurableFault{DurableStep::write, failure}));
        }
        return advance_<durable_state::Written>(std::move(held));
    }

    // The sync of the data of file (fdatasync), with the sync fault of a test
    // for a context of the test source.
    template <ReplaceCommit Commit, class Ctx>
    [[nodiscard]] static ::foundation::core::Result<DurableFile<durable_state::Synced, Commit>, DurableFault>
    sync_(Ctx const& ctx, DurableFile<durable_state::Written, Commit>&& file) noexcept {
        DurableFile<durable_state::Written, Commit> held{std::move(file)};
        ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> synced{
            ::foundation::core::Unit{}};
        if constexpr (CtxHasTestSource<Ctx>) {
            synced = take_sync_fault_(SyncCall::file);
        }
        if (synced.is_ok()) {
            SyncDataKey const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fdatasync>(ctx);
            synced =
                ::fixy::os::detail::HandleDoor::number_of(held.file_.ref())
                    .and_then([key](::foundation::os::OpenNumber number) noexcept { return sync_data_(key, number); });
        }
        ::foundation::os::Errno const failure = failure_of_(synced);
        if (failure != kStepPassed) {
            return ::foundation::core::err(end_(std::move(held), DurableFault{DurableStep::sync, failure}));
        }
        return advance_<durable_state::Synced>(std::move(held));
    }

    // The commit of file at name: the entry, then the sync of the directory.
    template <ReplaceCommit Commit, class Ctx>
    [[nodiscard]] static ::foundation::core::Result<DurableCommitted<Commit>, DurableFault>
    commit_(Ctx const& ctx, ProcRootRef proc, DurableFile<durable_state::Synced, Commit>&& file,
            ::foundation::core::CText name) noexcept {
        CRUCIBLE_TRY(named, name_(ctx, proc, std::move(file), name));
        return outcome_of_<Commit>(std::move(named), [&ctx](DurableFile<durable_state::Named, Commit> entry) noexcept {
            return sync_entry_(ctx, std::move(entry));
        });
    }

    // The result of a commit whose entry step gave named.  sync(file) puts the entry on
    // the disk and ends the file.  No value is an entry that the keep commit kept.
    template <ReplaceCommit Commit, class Sync>
    [[nodiscard]] static ::foundation::core::Result<DurableCommitted<Commit>, DurableFault>
    outcome_of_(::foundation::core::Option<DurableFile<durable_state::Named, Commit>>&& named,
                Sync const& sync) noexcept {
        namespace core = ::foundation::core;
        using Committed = core::Result<DurableCommitted<Commit>, DurableFault>;
        return std::move(named).match(
            [&sync](DurableFile<durable_state::Named, Commit> entry) noexcept -> Committed {
                return ::foundation::linear::call_lent(sync, std::move(entry)).map([](core::Unit) noexcept {
                    if constexpr (std::is_same_v<Commit, atomicity::Rename>) {
                        return core::Unit{};
                    } else {
                        return ReplaceOutcome::written;
                    }
                });
            },
            []() noexcept -> Committed {
                if constexpr (std::is_same_v<Commit, atomicity::Rename>) {
                    core::unreachable();
                } else {
                    return ReplaceOutcome::kept_entry;
                }
            });
    }

    // The entry of file at name.  No value: the keep commit found an entry at the
    // name and kept it, and the file ended.  The link of a file with no name falls
    // back to its magic link beneath proc.
    template <ReplaceCommit Commit, class Ctx>
    [[nodiscard]] static ::foundation::core::Result<
        ::foundation::core::Option<DurableFile<durable_state::Named, Commit>>, DurableFault>
    name_(Ctx const& ctx, ProcRootRef proc, DurableFile<durable_state::Synced, Commit>&& file,
          ::foundation::core::CText name) noexcept {
        namespace core = ::foundation::core;
        using MaybeNamed = core::Option<DurableFile<durable_state::Named, Commit>>;
        using ::foundation::os::Errno;
        DurableFile<durable_state::Synced, Commit> held{std::move(file)};
        RenameKeysOf<Commit> const rename_keys =
            ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, rename_call_v<Commit>>(ctx);
        LinkKeys const link_keys{
            .key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::linkat>(ctx),
            .io = eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
            .block = eff::extract_bare_from_ctx<eff::Effect::Block>(ctx),
            .proc = proc,
        };
        bool const is_named = held.fallback_name_.is_some();
        DurableStep const entry_step = is_named ? DurableStep::rename : DurableStep::link;
        // A name of a caller is one final name only after its check, which
        // gives einval for each other text.
        core::Option<::foundation::os::EntryName> const entry = ::foundation::os::EntryName::try_from(name);
        core::Result<ReplaceOutcome, Errno> placed{ReplaceOutcome::written};
        if (entry.is_none()) placed = core::err(Errno::einval);
        if constexpr (CtxHasTestSource<Ctx>) {
            if (placed.is_ok()) {
                placed = take_rename_fault_(RenameCall::entry).map([](core::Unit) noexcept {
                    return ReplaceOutcome::written;
                });
            }
        }
        OwnerReadKeys const look_keys =
            ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2, ::fixy::atom::syscall::SyscallId::fstat>(
                ctx);
        for (::foundation::os::EntryName const& checked : entry) {
            if (placed.is_ok()) {
                placed = is_named ? place_named_<Ctx>(rename_keys, link_keys, look_keys, held, checked)
                                  : place_unnamed_(rename_keys, link_keys, held, checked);
            }
        }
        Errno const failure = failure_of_(placed);
        if (failure != kStepPassed) {
            // Only link_named_ gives eopnotsupp here.
            bool const has_no_keep =
                std::is_same_v<Commit, atomicity::RenameAt2NoReplace> && is_named && failure == Errno::eopnotsupp;
            DurableStep const step = has_no_keep ? DurableStep::keep : entry_step;
            return core::err(end_(std::move(held), DurableFault{step, failure}));
        }
        if (std::move(placed).value_or(ReplaceOutcome::written) == ReplaceOutcome::kept_entry) {
            static_cast<void>(end_(std::move(held), DurableFault{}));
            return MaybeNamed{core::none};
        }
        // A renamed name of the fallback is the name of the entry now, so the
        // end removes no name.
        held.fallback_name_ = core::none;
        return core::some(advance_<durable_state::Named>(std::move(held)));
    }

    // The sync of the directory of file, whose entry is there, and the end of the
    // file.  A context of the test source takes the sync fault of a test first.
    template <ReplaceCommit Commit, class Ctx>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, DurableFault>
    sync_entry_(Ctx const& ctx, DurableFile<durable_state::Named, Commit>&& file) noexcept {
        DurableFile<durable_state::Named, Commit> held{std::move(file)};
        ::foundation::os::Errno const error = sync_directory_of_(ctx, held, RequestEnd{});
        return end_entry_(std::move(held), error);
    }

    // The identity of the directory of file.  The files of a batch in one directory share
    // one sync.
    template <BatchOfDurableFiles Batch, ReplaceCommit Commit, class Ctx>
    [[nodiscard]] static ::foundation::core::Result<FileIdentity, ::foundation::os::Errno>
    identity_of_directory_(::foundation::algebra::grade_key<Batch> const& /*key*/, Ctx const& ctx,
                           DurableFile<durable_state::Named, Commit> const& file) noexcept {
        StatusReadKey const key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx);
        CRUCIBLE_TRY(directory, ::fixy::os::detail::HandleDoor::number_of(file.directory_.ref()));
        return file_identity_(key, directory);
    }

    // The errno of the one sync of the directory of file for a batch, or the errno zero for
    // a sync that passed.  end is the end of its request.
    template <BatchOfDurableFiles Batch, ReplaceCommit Commit, class Ctx>
    [[nodiscard]] static ::foundation::os::Errno
    settle_directory_(::foundation::algebra::grade_key<Batch> const& /*key*/, Ctx const& ctx,
                      DurableFile<durable_state::Named, Commit> const& file, RequestEnd const& end) noexcept {
        return sync_directory_of_(ctx, file, end);
    }

    // The stamp of the file that a request of a batch writes.
    template <BatchOfDurableFiles Batch, ReplaceCommit Commit>
    [[nodiscard]] static DescriptorStamp stamp_of_file_(::foundation::algebra::grade_key<Batch> const& /*key*/,
                                                        DurableFile<durable_state::Open, Commit> const& file) noexcept {
        return ::fixy::os::detail::HandleDoor::stamp_of(file.file_.ref());
    }

    // The stamp of the directory that a request of a batch syncs.
    template <BatchOfDurableFiles Batch, ReplaceCommit Commit>
    [[nodiscard]] static DescriptorStamp
    stamp_of_directory_(::foundation::algebra::grade_key<Batch> const& /*key*/,
                        DurableFile<durable_state::Named, Commit> const& file) noexcept {
        return ::fixy::os::detail::HandleDoor::stamp_of(file.directory_.ref());
    }

    // The file after a request that wrote bytes at the offset 0, and that ends after
    // these bytes are on the disk.  Only the count of all of them gives the file back at
    // once.  An error of the request ends the file: its bytes can be lost, and no second
    // sync could show it.
    //
    // After a shorter count, and for a request that the kernel did not take, the plain
    // write and the plain sync put the whole file on the disk.  The request has its own
    // offset, so the position of the file is still 0.  The write starts there again and
    // not at the count, because the kernel can hide an error behind a shorter count.  It
    // writes each page again, so its sync covers each byte of the file and gives the error
    // that stopped the kernel.  An empty file has no byte for a request, so it goes through
    // the plain sync too.
    template <BatchOfDurableFiles Batch, ReplaceCommit Commit, class Ctx>
    [[nodiscard]] static ::foundation::core::Result<DurableFile<durable_state::Synced, Commit>, DurableFault>
    settle_write_(::foundation::algebra::grade_key<Batch> const& /*key*/, Ctx const& ctx,
                  DurableFile<durable_state::Open, Commit>&& file, ::foundation::core::View<std::byte const> bytes,
                  RequestEnd const& end) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        DurableFile<durable_state::Open, Commit> held{std::move(file)};
        core::Result<core::ByteCount, Errno> const moved =
            end.match([](core::Result<core::ByteCount, Errno> const& taken) noexcept { return taken; },
                      []() noexcept { return core::Result<core::ByteCount, Errno>{core::ByteCount{0}}; });
        Errno failure = failure_of_(moved);
        if (failure != kStepPassed) return core::err(end_(std::move(held), DurableFault{DurableStep::write, failure}));
        std::size_t const written = core::Result<core::ByteCount, Errno>{moved}.value_or(core::ByteCount{0}).raw();
        if (written != bytes.size() || written == 0) {
            return write_(ctx, std::move(held), bytes)
                .and_then([&ctx](DurableFile<durable_state::Written, Commit> whole) noexcept {
                    return sync_(ctx, std::move(whole));
                });
        }
        if constexpr (CtxHasTestSource<Ctx>) failure = failure_of_(take_sync_fault_(SyncCall::file));
        if (failure != kStepPassed) return core::err(end_(std::move(held), DurableFault{DurableStep::sync, failure}));
        return advance_<durable_state::Synced>(std::move(held));
    }

    // The end of file after the one sync of its directory, which gave error
    // (settle_directory_).
    template <BatchOfDurableFiles Batch, ReplaceCommit Commit>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, DurableFault>
    settle_entry_(::foundation::algebra::grade_key<Batch> const& /*key*/,
                  DurableFile<durable_state::Named, Commit>&& file, ::foundation::os::Errno error) noexcept {
        return end_entry_(std::move(file), error);
    }

    // True when the descriptors of file have numbers below bound (has_numbers_below).
    template <class State, ReplaceCommit Commit>
    [[nodiscard]] static bool has_numbers_below_(DurableFile<State, Commit> const& file,
                                                 ::foundation::core::ElementCount bound) noexcept {
        auto const is_below = [bound](::foundation::os::OpenNumber number) noexcept {
            return ::foundation::core::saturating_narrow<std::size_t>(number.raw()) < bound.raw();
        };
        return ::fixy::os::detail::HandleDoor::number_of(file.file_.ref()).is_ok_and(is_below)
            && ::fixy::os::detail::HandleDoor::number_of(file.directory_.ref()).is_ok_and(is_below);
    }

    // The end of file with no commit.  It removes the exclusive name of a file
    // of the fallback, and the close of its descriptor frees a file with no
    // name.  It gives fault back, so a door ends the file and gives its fault
    // in one expression.  In a child of a fork the name is the one of the parent, so
    // the end leaves it.
    template <class State, ReplaceCommit Commit>
    [[= ::foundation::linear::drop_door{}]] static DurableFault end_(DurableFile<State, Commit>&& file,
                                                                     DurableFault fault) noexcept {
        DurableFile<State, Commit> const ended{std::move(file)};
        if (!ended.process_.is_caller()) [[unlikely]] {
            return fault;
        }
        for (ExclusiveName const& name : ended.fallback_name_) {
            int const at = ::fixy::os::detail::HandleDoor::descriptor_of(ended.directory_.ref());
            static_cast<void>(unlink_beneath_(ended.removal_keys_, at, name.c_text()).is_ok());
        }
        return fault;
    }

private:
    // The errno of a sync of the directory of file, whose entry is there, or the errno zero
    // for a sync that passed.  end is the end of a request that synced the directory, and
    // no value asks for the plain sync.  A context of the test source takes the sync fault
    // of a test first.  Each error puts the directory in the set of the process (the failed
    // sync of a directory).
    template <ReplaceCommit Commit, class Ctx>
    [[nodiscard]] static ::foundation::os::Errno
    sync_directory_of_(Ctx const& ctx, DurableFile<durable_state::Named, Commit> const& file,
                       RequestEnd const& end) noexcept {
        using ::foundation::os::Errno;
        using Moved = ::foundation::core::Result<::foundation::core::ByteCount, Errno>;
        DirectorySyncKeys const keys =
            ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::fsync, ::fixy::atom::syscall::SyscallId::fstat>(
                ctx);
        Errno fault = kStepPassed;
        if constexpr (CtxHasTestSource<Ctx>) fault = failure_of_(take_sync_fault_(SyncCall::entry));
        return ::fixy::os::detail::HandleDoor::number_of(file.directory_.ref())
            .match(
                [&end, keys, fault](::foundation::os::OpenNumber directory) noexcept {
                    if (fault == kStepPassed && end.is_none()) {
                        return failure_of_(sync_written_entries_(keys, directory));
                    }
                    Errno const error = fault != kStepPassed
                                          ? fault
                                          : end.match([](Moved const& taken) noexcept { return failure_of_(taken); },
                                                      []() noexcept { return kStepPassed; });
                    if (error != kStepPassed) {
                        remember_failed_sync_(keys.template key<::fixy::atom::syscall::SyscallId::fstat>(), directory);
                    }
                    return error;
                },
                [](Errno error) noexcept { return error; });
    }

    // The end of file after the sync of its directory, which gave the errno error,
    // or the errno zero for a sync that passed.
    template <ReplaceCommit Commit>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, DurableFault>
    end_entry_(DurableFile<durable_state::Named, Commit>&& file, ::foundation::os::Errno error) noexcept {
        DurableFault const fault = end_(std::move(file), DurableFault{DurableStep::directory_sync, error});
        if (error != kStepPassed) return ::foundation::core::err(fault);
        return ::foundation::core::Unit{};
    }

    // The open of a file with no name in the directory at.  For a context of the test
    // source on a plain file system of a test, it gives eopnotsupp with no call.
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<Linear<TemporaryFile>, ::foundation::os::Errno>
    open_unnamed_(BeneathOpenKey key, int at, FileMode perms) noexcept {
        if constexpr (CtxHasTestSource<Ctx>) {
            if (is_plain_file_system_()) return ::foundation::core::err(::foundation::os::Errno::eopnotsupp);
        }
        return FileDoor::open_file_at_<TemporaryFile, FileDoor::temporary_flags_>(key, at, ".", perms);
    }

    // The open of a file of the fallback: an exclusive name under directory that no
    // other writer makes (make_exclusive_name_).  A server can lose the answer to an open
    // that passed, and the second try of the client then gives eexist.  The door takes
    // another name then, and the file of the first open stays as the file of a writer
    // that stopped.  Complexity: at most kExclusiveTries names.
    template <ReplaceCommit Commit>
    [[nodiscard]] static ::foundation::core::Result<DurableFile<durable_state::Open, Commit>, DurableFault>
    open_fallback_(ExclusiveNameKeys name_keys, UnlinkKeys removal_keys, ::foundation::os::OwnerProcess process,
                   ProcRootRef proc, DurableDirectory&& directory, FileMode perms) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        constexpr int kFallbackFlags = ::foundation::os::kOpenReadWrite | ::foundation::os::kOpenCreate
                                     | ::foundation::os::kOpenExclusive | ::foundation::os::kOpenCloseOnExec;
        using OpenedFile = core::Result<Linear<TemporaryFile>, DurableFault>;
        using Tried = core::Option<OpenedFile>;
        BeneathOpenKey const open_key = name_keys.key<::fixy::atom::syscall::SyscallId::openat2>();
        int const at = ::fixy::os::detail::HandleDoor::descriptor_of(directory.ref());
        for (std::uint64_t attempt = 0; attempt < kExclusiveTries; ++attempt) {
            CRUCIBLE_TRY(name, make_exclusive_name_(name_keys, proc).map_err([](Errno error) noexcept {
                return DurableFault{DurableStep::open, error};
            }));
            // No value: the name is there already, and the door takes another one.
            Tried tried =
                FileDoor::open_file_at_<TemporaryFile, kFallbackFlags>(
                    open_key, at, core::detail::c_text_first_(name.c_text()), perms)
                    .match(
                        [](Linear<TemporaryFile> opened) noexcept -> Tried {
                            return Tried::some(OpenedFile{std::move(opened)});
                        },
                        [](Errno refusal) noexcept -> Tried {
                            if (refusal == Errno::eexist) return core::none;
                            return Tried::some(OpenedFile{core::err(DurableFault{DurableStep::open, refusal})});
                        });
            if (tried.is_some()) {
                return std::move(tried)
                    .expect("the try ended the open")
                    .map([&directory, &name, removal_keys, process](Linear<TemporaryFile> opened) noexcept {
                        return DurableFile<durable_state::Open, Commit>{
                            std::move(opened).consume(), std::move(directory), core::Option<ExclusiveName>::some(name),
                            removal_keys, process};
                    });
            }
        }
        return core::err(DurableFault{DurableStep::open, Errno::eexist});
    }

    // The file of held in the state Next.
    template <class Next, class State, ReplaceCommit Commit>
    [[nodiscard]] static DurableFile<Next, Commit> advance_(DurableFile<State, Commit>&& held) noexcept {
        return DurableFile<Next, Commit>{std::move(held)};
    }

    // The entry at name of a file of the fallback: the rename of its exclusive
    // name.  The keep commit gives kept_entry for an entry at name.  A file system
    // with no RENAME_NOREPLACE gives einval for the keep, and the link stands in for
    // the rename (link_named_).
    template <class Ctx, ReplaceCommit Commit>
    [[nodiscard]] static ::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno>
    place_named_(RenameKeysOf<Commit> keys, LinkKeys link_keys, OwnerReadKeys look_keys,
                 DurableFile<durable_state::Synced, Commit> const& held, ::foundation::os::EntryName name) noexcept {
        using ::foundation::os::Errno;
        int const at = ::fixy::os::detail::HandleDoor::descriptor_of(held.directory_.ref());
        ::foundation::core::Result<ReplaceOutcome, Errno> placed = ::foundation::core::err(Errno::einval);
        for (ExclusiveName const& from : held.fallback_name_) {
            if constexpr (std::is_same_v<Commit, atomicity::Rename>) {
                static_cast<void>(link_keys);
                static_cast<void>(look_keys);
                placed = rename_replacing_beneath_(keys, at, from.c_text(), name.c_text())
                             .map([](::foundation::core::Unit) noexcept { return ReplaceOutcome::written; });
            } else {
                bool has_flag = true;
                if constexpr (CtxHasTestSource<Ctx>) has_flag = !is_plain_file_system_();
                if (has_flag) {
                    placed = kept_or_written_(rename_no_replace_beneath_(keys, at, from.c_text(), name.c_text()));
                }
                if (placed.is_err_and([](Errno const& error) noexcept { return error == Errno::einval; })) {
                    placed = link_named_<Ctx>(link_keys, look_keys, held, from.c_text(), name);
                }
            }
        }
        return placed;
    }

    // The entry at name of a file of the fallback on a file system with no
    // RENAME_NOREPLACE: a link of the file to name, and then the remove of its
    // exclusive name from.  An entry at name that is the file itself is written: the
    // link passed, and its answer got lost.  Each other entry gives kept_entry, and
    // the end of the file then removes from.  The remove after the link can fail, or a
    // stop can come before it.  The entry at name is whole then, and from stays as a
    // second name of the same file.  A file system with no hard links gives eperm, or
    // enosys from some file servers, and the door gives eopnotsupp for each of them.
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno>
    link_named_(LinkKeys link_keys, OwnerReadKeys look_keys,
                DurableFile<durable_state::Synced, atomicity::RenameAt2NoReplace> const& held,
                ::foundation::core::CText from, ::foundation::os::EntryName name) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        int const at = ::fixy::os::detail::HandleDoor::descriptor_of(held.directory_.ref());
        CRUCIBLE_TRY(number, ::fixy::os::detail::HandleDoor::number_of(held.file_.ref()));
        bool has_links = true;
        if constexpr (CtxHasTestSource<Ctx>) has_links = !has_no_plain_links_();
        core::Result<core::Unit, Errno> linked = core::err(Errno::eperm);
        if (has_links) linked = link_beneath_(link_keys, number, at, name);
        Errno const failure = failure_of_(linked);
        if (failure == Errno::eperm || failure == Errno::enosys) return core::err(Errno::eopnotsupp);
        if (failure != kStepPassed && failure != Errno::eexist) return core::err(failure);
        if (failure == Errno::eexist) {
            CRUCIBLE_TRY(is_own_file, names_file_(look_keys, number, at, name.c_text()));
            if (!is_own_file) return ReplaceOutcome::kept_entry;
        }
        static_cast<void>(unlink_beneath_(held.removal_keys_, at, from).is_ok());
        return ReplaceOutcome::written;
    }

    // The entry at name of a file with no name: a link to name for the keep
    // commit, and for the replace commit a link to a temporary name and the
    // rename of that name onto name.
    template <ReplaceCommit Commit>
    [[nodiscard]] static ::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno>
    place_unnamed_(RenameKeysOf<Commit> keys, LinkKeys link_keys,
                   DurableFile<durable_state::Synced, Commit> const& held, ::foundation::os::EntryName name) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        int const at = ::fixy::os::detail::HandleDoor::descriptor_of(held.directory_.ref());
        UnlinkKeys const removal_keys = held.removal_keys_;
        return ::fixy::os::detail::HandleDoor::number_of(held.file_.ref())
            .and_then([keys, link_keys, removal_keys, at, name](::foundation::os::OpenNumber descriptor) noexcept {
                return place_number_<Commit>(keys, link_keys, removal_keys, descriptor, at, name);
            });
    }

    // The entry at name of the file of descriptor under the directory at, as
    // place_unnamed_ tells.  A replace commit tries kReplaceTries temporary
    // names, and a temporary name that an entry holds gives the next one.
    template <ReplaceCommit Commit>
    [[nodiscard]] static ::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno>
    place_number_(RenameKeysOf<Commit> keys, LinkKeys link_keys, UnlinkKeys removal_keys,
                  ::foundation::os::OpenNumber descriptor, int at, ::foundation::os::EntryName name) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        using Placed = core::Result<ReplaceOutcome, Errno>;
        if constexpr (std::is_same_v<Commit, atomicity::RenameAt2NoReplace>) {
            static_cast<void>(keys);
            static_cast<void>(removal_keys);
            return kept_or_written_(link_beneath_(link_keys, descriptor, at, name));
        } else {
            for (std::uint64_t attempt = 0; attempt < kReplaceTries; ++attempt) {
                ::foundation::os::PathText<kPathBytes> temporary{};
                bool const is_named = temporary.append(name.view()).is_ok()
                                   && temporary.append(core::TextView{".tmp-"}).is_ok()
                                   && temporary.append_hex<2>(attempt).is_ok();
                if (!is_named) return core::err(Errno::enametoolong);
                // The temporary name is a name of one entry only when it fits
                // the bound of a name, so the check gives enametoolong for a
                // name of the caller that is too long for its suffix.
                CRUCIBLE_LET_ELSE(linked_name, ::foundation::os::EntryName::try_from(temporary.c_text()),
                                  core::err(Errno::enametoolong));
                Placed const placed =
                    link_beneath_(link_keys, descriptor, at, linked_name)
                        .match(
                            [keys, removal_keys, at, name, &temporary](core::Unit) noexcept -> Placed {
                                return rename_temporary_(keys, removal_keys, at, temporary.c_text(), name.c_text());
                            },
                            [](Errno error) noexcept -> Placed { return core::err(error); });
                bool const is_taken =
                    placed.is_err_and([](Errno const& error) noexcept { return error == Errno::eexist; });
                if (!is_taken) return placed;
            }
            return core::err(Errno::eexist);
        }
    }

    // The rename of the linked temporary name onto name under the directory
    // at.  A failed rename removes the temporary name.
    [[nodiscard]] static ::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno>
    rename_temporary_(RenameKeys keys, UnlinkKeys removal_keys, int at, ::foundation::core::CText temporary,
                      ::foundation::core::CText name) noexcept {
        using Placed = ::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno>;
        return rename_replacing_beneath_(keys, at, temporary, name)
            .match([](::foundation::core::Unit) noexcept -> Placed { return ReplaceOutcome::written; },
                   [removal_keys, at, temporary](::foundation::os::Errno error) noexcept -> Placed {
                       static_cast<void>(unlink_beneath_(removal_keys, at, temporary).is_ok());
                       return ::foundation::core::err(error);
                   });
    }

    // The outcome of a call that makes an entry and refuses one at the name with
    // eexist: kept_entry for eexist, written for Unit, and each other error.
    [[nodiscard]] static ::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno>
    kept_or_written_(::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> made) noexcept {
        using Placed = ::foundation::core::Result<ReplaceOutcome, ::foundation::os::Errno>;
        return std::move(made).match(
            [](::foundation::core::Unit) noexcept -> Placed { return ReplaceOutcome::written; },
            [](::foundation::os::Errno error) noexcept -> Placed {
                if (error == ::foundation::os::Errno::eexist) return ReplaceOutcome::kept_entry;
                return ::foundation::core::err(error);
            });
    }
};

}  // namespace detail

// Opens a durable file with the commit Commit under dir (the durable file).
// The file has the permission bits perms.  A file system with no O_TMPFILE needs an
// exclusive name, which the door reads beneath proc.
template <ReplaceCommit Commit, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDurableFileAt<Ctx, Commit, Rights>
[[nodiscard]] inline ::foundation::core::Result<DurableFile<durable_state::Open, Commit>, DurableFault>
mint_durable_file_at(Ctx const& ctx, ProcRootRef proc, DirectoryRef<Rights> dir,
                     FileMode perms = FileMode::owner_read_write_others_read) noexcept {
    return detail::DurableFileDoor::open_<Commit>(ctx, proc, dir, perms);
}

// Writes the bytes at the end of the bytes of file (the durable file).  An
// error ends the file and gives its fault.
template <DurableWritable State, ReplaceCommit Commit, eff::IsCtx Ctx>
    requires CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::write>
[[nodiscard]] inline ::foundation::core::Result<DurableFile<durable_state::Written, Commit>, DurableFault>
write_full(Ctx const& ctx, DurableFile<State, Commit>&& file,
           ::foundation::core::View<std::byte const> bytes) noexcept {
    return detail::DurableFileDoor::write_(ctx, std::move(file), bytes);
}

// Writes the characters of text at the end of the bytes of file (the durable
// file).  An error ends the file and gives its fault.
template <DurableWritable State, ReplaceCommit Commit, eff::IsCtx Ctx>
    requires CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::write>
[[nodiscard]] inline ::foundation::core::Result<DurableFile<durable_state::Written, Commit>, DurableFault>
write_full(Ctx const& ctx, DurableFile<State, Commit>&& file, ::foundation::core::TextView text) noexcept {
    return detail::DurableFileDoor::write_(ctx, std::move(file), text);
}

// Syncs the data of file (fdatasync, the durable file).  An error ends the
// file and gives its fault, and no door syncs its descriptor again.
template <ReplaceCommit Commit, eff::IsCtx Ctx>
    requires CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fdatasync>
[[nodiscard]] inline ::foundation::core::Result<DurableFile<durable_state::Synced, Commit>, DurableFault>
sync(Ctx const& ctx, DurableFile<durable_state::Written, Commit>&& file) noexcept {
    return detail::DurableFileDoor::sync_(ctx, std::move(file));
}

// Puts file at name under the directory of its mint, and syncs the directory
// (the durable file).  name is one final name (EntryName::try_from of
// foundation/os/EntryName.h): a name that is empty, that holds more than 255
// bytes, a slash or a zero, or that is "." or ".." gives einval.  The link of
// a file with no name falls back to its magic link beneath proc.
template <ReplaceCommit Commit, eff::IsCtx Ctx>
    requires CtxFitsDurableCommit<Ctx, Commit>
[[nodiscard]] inline ::foundation::core::Result<DurableCommitted<Commit>, DurableFault>
commit_at(Ctx const& ctx, ProcRootRef proc, DurableFile<durable_state::Synced, Commit>&& file,
          ::foundation::core::CText name) noexcept {
    return detail::DurableFileDoor::commit_(ctx, proc, std::move(file), name);
}

// Puts file at name under the directory of its mint, with no sync of the directory
// (the durable file).  The rules of the name are those of commit_at.  No value
// tells that the commit RenameAt2NoReplace found an entry at the name and kept it,
// and the file ended.  The commit Rename gives a file in each case.
template <ReplaceCommit Commit, eff::IsCtx Ctx>
    requires CtxFitsDurableCommit<Ctx, Commit>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Option<DurableFile<durable_state::Named, Commit>>,
                                                DurableFault>
name_at(Ctx const& ctx, ProcRootRef proc, DurableFile<durable_state::Synced, Commit>&& file,
        ::foundation::core::CText name) noexcept {
    return detail::DurableFileDoor::name_(ctx, proc, std::move(file), name);
}

// Syncs the directory of file, whose entry is there, and ends the file (the
// durable file).  After Unit, the entry is on the disk.
template <ReplaceCommit Commit, eff::IsCtx Ctx>
    requires CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fsync, ::fixy::atom::syscall::SyscallId::fstat>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, DurableFault>
sync_entry(Ctx const& ctx, DurableFile<durable_state::Named, Commit>&& file) noexcept {
    return detail::DurableFileDoor::sync_entry_(ctx, std::move(file));
}

// True when each descriptor of file has a number below bound.  A new descriptor gets the
// lowest free number, so a writer of many files that ends at such a bound below
// open_file_limit leaves the numbers above it to the rest of the process.
template <DurableState State, ReplaceCommit Commit>
[[nodiscard]] inline bool has_numbers_below(DurableFile<State, Commit> const& file,
                                            ::foundation::core::ElementCount bound) noexcept {
    return detail::DurableFileDoor::has_numbers_below_(file, bound);
}

// Ends file with no commit (the durable file).  A writer whose source failed
// gives its file here.
template <DurableState State, ReplaceCommit Commit, eff::IsCtx Ctx>
    requires CtxAdmitsFs<Ctx>
inline void abandon(Ctx const&, DurableFile<State, Commit>&& file) noexcept {
    static_cast<void>(detail::DurableFileDoor::end_(std::move(file), DurableFault{}));
}

// Durable log
//   A durable log is a file that grows only at its end, one record at a time,
//   and a record is on the disk when its append gives the log back:
//
//     mint_durable_log_at(ctx, dir, name)      DurableLog
//     log_size(ctx, log)                       FileOffset
//     cut_log(ctx, log, size)                  DurableLog
//     append(ctx, log, record)                 DurableLog
//     close_log(ctx, log)
//
//   The mint opens or makes the file name under dir for appends, and syncs
//   dir, so the entry of the log is on the disk before its first record.  An
//   append is one write with O_APPEND and one fdatasync.  A failed write cuts
//   the file back to its size before the write, and syncs the cut.  The cut
//   of a torn last record is the work of the caller, which knows the form of a
//   record: log_size gives the size, and cut_log cuts and syncs.
//
//   A failed sync poisons the file of the log for the process.  Linux marks
//   the pages of a failed writeback clean, so a sync on a new descriptor of
//   the file gives zero while the bytes are not on the disk.  A reader of the
//   process would then take a record as durable that is not.  So the process
//   keeps the identity of the file, its device and its inode, in a set of the
//   process.  The mint, each append and each cut of that file then give the
//   step poisoned, in each store and each thread of the process.  The key is
//   the file and not its path, so a second path to the file gets the same
//   refusal.  check_durable_log_at tells a reader if the file at a name is
//   poisoned.
//
//   A poisoned file stays in the set after its delete.  A new file can get
//   the device and the inode of the deleted file, and the set then refuses
//   the new file too.  So the set fails closed: it refuses a file that is
//   sound, and it never admits a file that a failed sync left.
//
//   The set ends with its process.  A failed sync of a process that ended is a
//   limit of Linux: the pages are clean, so no later process can see that their
//   bytes are not on the disk.
//
//   A store with three file contexts compiles each door of the durable file
//   and the durable log one time for each context.  The context of a door
//   only selects the fault of a test, so a later change can erase it to that
//   one bit and compile two forms.
//
//   DurableLog is linear.  A door that gives a DurableFault closes the file,
//   so no step runs again on its descriptor.  A context of the test source
//   takes the sync fault of a test before each sync of a log.

// The gate of a durable log under a directory with the rights Held: the open
// or the make of the file of the log, and the sync of the directory.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsDurableLogAt =
    CtxFitsFileMintAt<Ctx, Held, ::fixy::atom::fs::mode<open_mode::WriteAppend>>
    && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat, ::fixy::atom::syscall::SyscallId::fsync>
    && ::fixy::os::HoldsRights<Held, ::fixy::os::RightSet::lookup | ::fixy::os::RightSet::create
                                         | ::fixy::os::RightSet::sync>;

// The append to a durable log: the size before the write, the write, the cut
// after a failed write, and the sync.
template <typename Ctx>
concept CtxFitsLogAppend =
    CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat, ::fixy::atom::syscall::SyscallId::write,
                    ::fixy::atom::syscall::SyscallId::ftruncate, ::fixy::atom::syscall::SyscallId::fdatasync>;

// The cut of a durable log and its sync.
template <typename Ctx>
concept CtxFitsLogCut =
    CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::ftruncate, ::fixy::atom::syscall::SyscallId::fdatasync>;

namespace detail {
class DurableLogDoor;
}  // namespace detail

// An open durable log (the durable log).  Only the doors of the durable log
// make one.
class [[nodiscard]][[= ::foundation::linear::linear{}]] DurableLog final {
public:
    DurableLog(DurableLog const&) = delete("a durable log is the one writer of its descriptor: a copy would let two "
                                           "doors append to it or sync it");
    DurableLog& operator=(DurableLog const&) = delete("a durable log is the one writer of its descriptor");
    DurableLog(DurableLog&&) noexcept = default;
    DurableLog& operator=(DurableLog&&) = delete("an assignment over a durable log would drop the log that it holds: "
                                                 "give the log to a door of the durable log");
    ~DurableLog() = default;

private:
    friend class detail::DurableLogDoor;

    // The file of the appends.
    using AppendFile = FileOf<::fixy::atom::fs::mode<open_mode::WriteAppend>>;

    DurableLog(AppendFile&& file, FileIdentity identity) noexcept : file_{std::move(file)}, identity_{identity} {}

    AppendFile file_{};
    // The key of the file in the poison set of the process.
    FileIdentity identity_{};
};

namespace detail {

// The doors of the durable log.  Each door takes the log by an rvalue, and it
// gives the log back or ends it at close_.
class DurableLogDoor final : ::foundation::NoObject<DurableLogDoor> {
public:
    // The open of the mint of a durable log at name under dir: the open of its
    // file, and the sync of its entry.
    template <class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<DurableLog, DurableFault>
    open_(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name, FileMode perms) noexcept {
        return open_file_(ctx, dir, name, perms).and_then([&ctx, dir](DurableLog log) noexcept {
            return sync_entry_(ctx, dir, std::move(log));
        });
    }

    // The open or the make of the file of a durable log at name under dir.  Its
    // entry is not sure to be on the disk before sync_entry_.
    template <class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<DurableLog, DurableFault>
    open_file_(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name, FileMode perms) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        using Opened = core::Result<DurableLog, DurableFault>;
        using AppendMode = ::fixy::atom::fs::mode<open_mode::WriteAppend>;
        StatusReadKey const identity_key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx);
        return mint_file_at<AppendMode>(ctx, dir, name, perms)
            .match(
                [identity_key](Linear<DurableLog::AppendFile> file) noexcept -> Opened {
                    return log_of_(identity_key, std::move(file).consume());
                },
                [](Errno error) noexcept -> Opened { return core::err(DurableFault{DurableStep::open, error}); });
    }

    // The sync of dir, the directory of the entry of log.
    template <class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<DurableLog, DurableFault>
    sync_entry_(Ctx const& ctx, DirectoryRef<Rights> dir, DurableLog&& log) noexcept {
        DurableLog held{std::move(log)};
        ::foundation::os::Errno const failure = failure_of_(sync<sync_op::FsyncParentDir>(ctx, dir));
        if (failure != kStepPassed) {
            return ::foundation::core::err(close_(std::move(held), DurableFault{DurableStep::directory_sync, failure}));
        }
        return held;
    }

    // The size of the file of log.
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<FileOffset, ::foundation::os::Errno>
    size_(Ctx const& ctx, DurableLog const& log) noexcept {
        return file_size(ctx, log.file_.ref());
    }

    // The cut of the file of log to size, and its sync.
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<DurableLog, DurableFault> cut_(Ctx const& ctx, DurableLog&& log,
                                                                                   FileOffset size) noexcept {
        using ::foundation::os::Errno;
        DurableLog held{std::move(log)};
        if (is_log_poisoned_(held.identity_)) {
            return ::foundation::core::err(close_(std::move(held), DurableFault{DurableStep::poisoned, Errno::eio}));
        }
        ::foundation::core::Result<::foundation::core::Unit, Errno> cut = set_file_size(ctx, held.file_.ref(), size);
        if (cut.is_ok())
            cut = sync_<Ctx>(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fdatasync>(ctx), held);
        Errno const failure = failure_of_(cut);
        if (failure != kStepPassed) {
            return ::foundation::core::err(close_(std::move(held), DurableFault{DurableStep::cut, failure}));
        }
        return held;
    }

    // The sync of the data of the file of log, for the bytes that a writer
    // before this one left.
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<DurableLog, DurableFault> sync_log_(Ctx const& ctx,
                                                                                        DurableLog&& log) noexcept {
        DurableLog held{std::move(log)};
        ::foundation::os::Errno const failure =
            failure_of_(sync_<Ctx>(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fdatasync>(ctx), held));
        if (failure != kStepPassed) {
            return ::foundation::core::err(close_(std::move(held), DurableFault{DurableStep::sync, failure}));
        }
        return held;
    }

    // The append of bytes, a View of bytes or a TextView, to log.  A failed
    // write cuts the file to its size before the write.
    template <class Ctx, class Bytes>
    [[nodiscard]] static ::foundation::core::Result<DurableLog, DurableFault> append_(Ctx const& ctx, DurableLog&& log,
                                                                                      Bytes bytes) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        DurableLog held{std::move(log)};
        if (is_log_poisoned_(held.identity_)) {
            return core::err(close_(std::move(held), DurableFault{DurableStep::poisoned, Errno::eio}));
        }
        core::Result<FileOffset, Errno> before = file_size(ctx, held.file_.ref());
        Errno const failure = failure_of_(before);
        if (failure != kStepPassed) {
            return core::err(close_(std::move(held), DurableFault{DurableStep::write, failure}));
        }
        return write_and_sync_<Ctx>(ctx, std::move(held), bytes, std::move(before).value_or(FileOffset{0}));
    }

    // The end of log: the close of its file.  It gives fault, so a door ends
    // the log and gives its fault in one expression.
    [[= ::foundation::linear::drop_door{}]] static DurableFault close_(DurableLog&& log, DurableFault fault) noexcept {
        DurableLog const closed{std::move(log)};
        static_cast<void>(closed);
        return fault;
    }

private:
    // The write of bytes at the end of the file of log, whose whole records end
    // at whole, and the sync of the write.  A failed write cuts the file to
    // whole: the cut removes a part of the record that the write left.  The
    // sync of the cut is the first sync after the write, so a success holds.
    template <class Ctx, class Bytes>
    [[nodiscard]] static ::foundation::core::Result<DurableLog, DurableFault>
    write_and_sync_(Ctx const& ctx, DurableLog&& log, Bytes bytes, FileOffset whole) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        DurableLog held{std::move(log)};
        SyncDataKey const sync_key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fdatasync>(ctx);
        Errno const write_failure = failure_of_(::fixy::fs::write_full(ctx, held.file_.ref(), bytes));
        if (write_failure != kStepPassed) {
            if (set_file_size(ctx, held.file_.ref(), whole).is_ok()) {
                static_cast<void>(sync_<Ctx>(sync_key, held).is_ok());
            }
            return core::err(close_(std::move(held), DurableFault{DurableStep::write, write_failure}));
        }
        Errno const sync_failure = failure_of_(sync_<Ctx>(sync_key, held));
        if (sync_failure != kStepPassed) {
            return core::err(close_(std::move(held), DurableFault{DurableStep::sync, sync_failure}));
        }
        return held;
    }

    // The log of the file of a new open: its identity, and the refusal of a
    // poisoned file.
    [[nodiscard]] static ::foundation::core::Result<DurableLog, DurableFault>
    log_of_(StatusReadKey identity_key, DurableLog::AppendFile&& file) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        using Logged = core::Result<DurableLog, DurableFault>;
        DurableLog::AppendFile held{std::move(file)};
        // The identity is only the key of the poison set of the process, and
        // no output reads it, so the read lifts no Nondet.
        return ::fixy::os::detail::HandleDoor::number_of(held.ref())
            .and_then([identity_key](::foundation::os::OpenNumber number) noexcept {
                return file_identity_(identity_key, number);
            })
            .match(
                [&held](FileIdentity key) noexcept -> Logged {
                    if (is_log_poisoned_(key)) return core::err(DurableFault{DurableStep::poisoned, Errno::eio});
                    return DurableLog{std::move(held), key};
                },
                [](Errno error) noexcept -> Logged { return core::err(DurableFault{DurableStep::open, error}); });
    }

    // The sync of the data of the file of log (fdatasync), with the sync
    // fault of a test for a context of the test source.  A failed sync
    // poisons the file for the process.
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    sync_(SyncDataKey key, DurableLog const& log) noexcept {
        ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> synced{
            ::foundation::core::Unit{}};
        if constexpr (CtxHasTestSource<Ctx>) {
            synced = take_sync_fault_(SyncCall::file);
        }
        if (synced.is_ok()) {
            synced =
                ::fixy::os::detail::HandleDoor::number_of(log.file_.ref())
                    .and_then([key](::foundation::os::OpenNumber number) noexcept { return sync_data_(key, number); });
        }
        if (synced.is_err()) poison_log_(log.identity_);
        return synced;
    }
};

}  // namespace detail

// Opens or makes the durable log name under dir, and syncs dir (the durable
// log).  The file has the permission bits perms when the mint makes it.  A
// file that a failed sync of this process poisoned gives the step poisoned.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDurableLogAt<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<DurableLog, DurableFault>
mint_durable_log_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                    FileMode perms = FileMode::owner_read_write_others_read) noexcept {
    return detail::DurableLogDoor::open_(ctx, dir, name, perms);
}

// The size in bytes of the file of log (the durable log).
template <eff::IsCtx Ctx>
    requires CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat>
[[nodiscard]] inline ::foundation::core::Result<FileOffset, ::foundation::os::Errno>
log_size(Ctx const& ctx, DurableLog const& log) noexcept {
    return detail::DurableLogDoor::size_(ctx, log);
}

// Cuts the file of log to size bytes, and syncs it (the durable log).  An
// error ends the log and gives its fault.
template <eff::IsCtx Ctx>
    requires CtxFitsLogCut<Ctx>
[[nodiscard]] inline ::foundation::core::Result<DurableLog, DurableFault> cut_log(Ctx const& ctx, DurableLog&& log,
                                                                                  FileOffset size) noexcept {
    return detail::DurableLogDoor::cut_(ctx, std::move(log), size);
}

// Appends bytes to log, and syncs its data (the durable log).  An error ends
// the log and gives its fault.
template <eff::IsCtx Ctx>
    requires CtxFitsLogAppend<Ctx>
[[nodiscard]] inline ::foundation::core::Result<DurableLog, DurableFault>
append(Ctx const& ctx, DurableLog&& log, ::foundation::core::View<std::byte const> bytes) noexcept {
    return detail::DurableLogDoor::append_(ctx, std::move(log), bytes);
}

// Appends the characters of text to log, and syncs its data (the durable
// log).  An error ends the log and gives its fault.
template <eff::IsCtx Ctx>
    requires CtxFitsLogAppend<Ctx>
[[nodiscard]] inline ::foundation::core::Result<DurableLog, DurableFault>
append(Ctx const& ctx, DurableLog&& log, ::foundation::core::TextView text) noexcept {
    return detail::DurableLogDoor::append_(ctx, std::move(log), text);
}

// Closes log (the durable log).
template <eff::IsCtx Ctx>
    requires CtxAdmitsFs<Ctx>
inline void close_log(Ctx const&, DurableLog&& log) noexcept {
    static_cast<void>(detail::DurableLogDoor::close_(std::move(log), DurableFault{}));
}

// Unit when the file at name under dir is no poisoned log of the process (the
// durable log).  A poisoned file gives the step poisoned, and an open that
// fails gives the step open with its errno, enoent for a missing file.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileMintAt<Ctx, Rights, read_only> && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Unit, DurableFault>
check_durable_log_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name) noexcept {
    namespace core = ::foundation::core;
    using ::foundation::os::Errno;
    using Checked = core::Result<core::Unit, DurableFault>;
    // The identity is only the key of the poison set of the process, and no
    // output reads it, so the read lifts no Nondet.
    StatusReadKey const identity_key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx);
    return mint_file_at<read_only>(ctx, dir, name)
        .match(
            [identity_key](Linear<FileOf<read_only>> opened) noexcept -> Checked {
                FileOf<read_only> const file = std::move(opened).consume();
                return ::fixy::os::detail::HandleDoor::number_of(file.ref())
                    .and_then([identity_key](::foundation::os::OpenNumber number) noexcept {
                        return detail::file_identity_(identity_key, number);
                    })
                    .match(
                        [](FileIdentity key) noexcept -> Checked {
                            if (detail::is_log_poisoned_(key)) {
                                return core::err(DurableFault{DurableStep::poisoned, Errno::eio});
                            }
                            return core::Unit{};
                        },
                        [](Errno error) noexcept -> Checked {
                            return core::err(DurableFault{DurableStep::open, error});
                        });
            },
            [](Errno error) noexcept -> Checked { return core::err(DurableFault{DurableStep::open, error}); });
}

// Framed log
//   A framed log is a durable log whose records are frames, so a reader finds
//   the end of each record and finds a torn or a damaged one.  Each word is
//   little-endian:
//
//     header, 16 bytes   the magic "FIXYFLG1", the u32 version 2, the u32 zero
//     frame              the u32 length L of the payload, the L bytes of the
//                        payload, the u32 L again, and the u64 checksum
//
//   The version covers the frames and also the payloads that the Cipher puts
//   into them, so the one number tells a reader if it knows each byte of the
//   file.  In the version 2, a frame of the log of the commits has a line for each
//   commit of a group.  In the version 1, it has one commit.  A reader takes the
//   version kFramedLogVersion alone.  It refuses a file of an earlier or a later
//   version with the step format and eopnotsupp, and it gives no payload of it.
//
//   The checksum is word 0 of the keyed BLAKE3 hash of
//   foundation/core/KeyedHash.h over the u64 offset of the frame in the
//   file, the u32 L and the payload, under the constant key kFrameChecksumKey.
//   Each arm of that hash gives the bits of its scalar form, so the checksum
//   is the same on each host and at each ISA level.  The offset in the hash
//   refuses a whole frame at a place where no append put it.  The trailing L
//   lets a reader find the last frame from the end of the file.  A payload
//   holds 1 to kMaxFramePayload bytes, and an append of another size gives
//   the step frame_size with no write.
//
//   An append is one frame, as one append of the durable log: one write with
//   O_APPEND and one fdatasync.  A failed write cuts the file back to its size
//   before the write, and a failed sync poisons the file for the process (the
//   durable log).
//
//   Recovery.  A stop of the host can damage only the last frame, because each
//   byte before a frame is on the disk before its append writes.  An append
//   syncs its frame before it gives the log back.  A writer that ended can
//   leave a frame with no sync, so the mint syncs the log that it opens.  The
//   host writes the sectors of a frame in any order, so a stop can keep each
//   set of them.  A lost sector keeps the bytes of the frames before, and its
//   part of the last frame reads zero.  The mint finds the end of the whole
//   frames before it admits an append:
//   1. A last frame that ends at the end of the file and passes each check
//      is whole, and the mint reads no other frame.  Thus the mint finds no
//      damage in the middle of the file.  read_frames_at reads each frame,
//      and a load finds such damage there.
//   2. Else the mint reads each frame from the header.  The bytes from the
//      first frame that fails a check to the end of the file are the rest.  The
//      rest is a torn tail when one stopped append can leave it (is_cut_append
//      of src/fixy/os/FramedLog.cpp), or when each of its bytes after a length word in
//      range, or each of its bytes, is zero.  A stop can leave zero blocks at
//      the end of a file.  The mint cuts a torn tail (cut_log).
//   3. Else the frame is damage with data after it.  The mint refuses the log
//      with the step corrupt and the offset of the frame, and it cuts no
//      byte, so a person can read the evidence.  A rest with a whole frame in
//      it is always such damage: the append of that frame started after the
//      damaged frame was on the disk.
//   A file that holds a prefix of the header, or only zeros, is torn, and the
//   mint cuts it to zero and writes the header.  A file with another header is
//   no framed log: the mint refuses it with the step format and does not touch
//   it.  The mint syncs dir before it writes a header, so the entry of each file
//   with a header is on the disk, and the mint of such a file does not sync dir
//   again.  A caller that puts a whole log at name with a rename syncs dir
//   itself, as replace_file_at does.
//
//   One writer appends to a framed log at a time.  The log holds the offset
//   of its next frame, which is the size of its file.  An append first reads
//   the size, and a size other than that offset shows a second writer: the
//   append refuses the file with the step corrupt and writes nothing.  Two
//   writers that append at the same time can still pass that check, so the
//   rule of one writer stays.

// The bytes of the header of a framed log.
inline constexpr std::size_t kFramedLogHeaderBytes = 16;

// The bytes of a frame other than its payload: the two lengths and the
// checksum.
inline constexpr std::size_t kFrameOverheadBytes = 16;

// The version of the form of a framed log.
enum class FramedLogVersion : std::uint32_t {
};

// The version that each writer writes and that each reader takes.
inline constexpr FramedLogVersion kFramedLogVersion{2};

// The largest payload of a frame.  The largest record of the Cipher is the
// record of a group of 64 commits, at most 3,775 bytes.
inline constexpr std::size_t kMaxFramePayload = 4096;

// The largest frame.
inline constexpr std::size_t kMaxFrameBytes = kMaxFramePayload + kFrameOverheadBytes;

// The bound of an append of a caller that bounds no log (append_frame).
inline constexpr ::foundation::core::ByteCount kNoLogBound{::foundation::core::max_of<std::size_t>};

// What a read of a framed log found: the end of the last whole frame that it
// gave to its visit, and the count of the bytes of the torn tail after it.  The
// count is zero for a log with no torn tail and for a read that its visit
// stopped.
struct [[nodiscard]] FramesRead {
    FileOffset whole_end{0};
    ::foundation::core::ByteCount torn_bytes{0};
};

// A mark of the file of a log, made from the device and the inode of the file
// (log_mark_of).
enum class LogMark : std::uint64_t {
};

// The mark of the file with identity.  The number of a device has 32 bits, so
// two files with inode numbers below 2^32 have two marks.
[[nodiscard]] constexpr LogMark log_mark_of(FileIdentity identity) noexcept {
    return LogMark{identity.inode.raw() ^ ::foundation::core::rotl(identity.device, 32)};
}

// The first damage of a framed log: the mark of its file, and the offset of the
// first damaged byte.  So the damage of one log is no damage of another log with
// a damage at the same offset.
struct LogDamage {
    LogMark log{};
    FileOffset offset{0};
};

// What a read past the damage of a framed log found (read_frames_past_damage_at):
// the count of the bytes of the torn tail, the count of the bytes before it that
// are in no whole frame, and the first damage, or no value for a log with none.
// A torn frame with a damage directly before it is a part of that damage, because
// no whole frame tells where the damage ends.  A last frame that rotted can look
// like a torn one, so the torn bytes of a log with a damage can be damage too.
// Zeros at the end of a log with a damage are in zero_bytes and in none of the other
// counts: a stop of the host can leave them, and no frame starts in them.  A frame
// whose bytes all turned into zeros stands there too, and nothing tells it from them.
struct [[nodiscard]] FramesPastDamage {
    ::foundation::core::ByteCount torn_bytes{0};
    ::foundation::core::ByteCount damaged_bytes{0};
    // The bytes behind the last whole frame: the torn bytes, or the last damage when
    // no whole frame follows it.
    ::foundation::core::ByteCount tail_bytes{0};
    // The zeros at the end of a log with a damage, behind the bytes of the counts.
    ::foundation::core::ByteCount zero_bytes{0};
    ::foundation::core::Option<LogDamage> first_damage{};
};

// The second name of a log (log_aside_name).
using LogAsideName = ::foundation::os::PathText<::foundation::os::kMaxEntryNameBytes>;

// The second name of the log name with its first damage at damaged_at: name,
// ".damaged-", the sixteen hexadecimal digits of the offset, "-" and the two
// digits of number.  A name that does not fit one entry gives enametoolong.
[[nodiscard]] constexpr ::foundation::core::Result<LogAsideName, ::foundation::os::Errno>
log_aside_name(::foundation::core::CText name, FileOffset damaged_at, std::uint8_t number) noexcept {
    LogAsideName aside{};
    bool const is_named =
        aside.append(name.view()).is_ok() && aside.append(::foundation::core::TextView{".damaged-"}).is_ok()
        && aside.append_hex<16>(::foundation::core::bit_cast<std::uint64_t>(damaged_at.raw())).is_ok()
        && aside.append(::foundation::core::TextView{"-"}).is_ok() && aside.append_hex<2>(number).is_ok();
    if (!is_named) return ::foundation::core::err(::foundation::os::Errno::enametoolong);
    return aside;
}

// What set_log_aside_at of fixy/os/DirectoryLock.h did: the name that keeps the
// damaged file, the count of its bytes that are in no whole frame, and the count of
// the bytes of its torn tail.  The new log holds none of the two.
struct [[nodiscard]] SetAsideLog {
    LogAsideName name{};
    ::foundation::core::ByteCount damaged_bytes{0};
    ::foundation::core::ByteCount torn_bytes{0};
    // The part of the two counts that is behind the last whole frame.
    ::foundation::core::ByteCount tail_bytes{0};
    // The zeros at the end of the damaged log, which are in none of the counts.
    ::foundation::core::ByteCount zero_bytes{0};
    // The group of the damaged log, when the process may not give it to the new log.
    // The new log then has no permission for its group.
    ::foundation::core::Option<GroupId> lost_group{};
};

// The reason that set_log_aside_at refused its call.  With each reason, each byte
// of the log keeps a name: name, or the second name of the fault.
enum class LogAsideRefusal : std::uint8_t {
    // The lock is not the one of the directory (estale), as in a child after a
    // fork, or the look at it failed.  The door read nothing.
    not_locked,
    // The log does not open or does not read, or the host has no memory for the
    // new log.
    unreadable,
    // A failed sync of this process poisoned the file of the log.
    poisoned,
    // The damaged log belongs to another user, the user owner of the fault, and the
    // process may not give the new log that owner.  A new log of another owner would
    // lock that user out, so the door makes no entry.  Each other error of the change
    // of the rights gives not_exchanged.
    other_owner,
    // An entry stands at each of the kReplaceTries second names of the damage, such
    // as the new logs of calls that a stop ended (eexist).
    names_taken,
    // The log is not the one of the damage of the caller: another file, another
    // first damage, no damage, or no framed log.  Or a process that does not take
    // the lock changed the log before the exchange: its bytes, its owner, its group
    // or its permission bits (estale).  The names did not change.
    changed,
    // The new log is at name now, and the file at the second name of the fault is
    // not the log that the door read.  A process that does not take the lock changed
    // its bytes or its rights (estale), or the look at the file failed with its errno.
    // So that file can hold a frame that the new log does not hold, or have other
    // rights.
    changed_in_exchange,
    // The new log did not get its name, the last look at the log failed, or the
    // kernel refused the exchange.  A file system with no exchange gives einval.
    not_exchanged,
    // The new log is at name and the damaged log is at the second name of the
    // fault, but the sync of the directory failed.  After a stop of the host, the
    // two names can stand as before the call.
    exchange_not_synced,
};

// The refusal of set_log_aside_at: the reason, the errno, and the number of the
// second name (log_aside_name) when the call leaves a file there.
struct LogAsideFault {
    LogAsideRefusal reason = LogAsideRefusal::unreadable;
    std::uint8_t name_number = 0;
    // True when the call leaves a file at the second name of name_number.  That
    // file or the one at name can hold a frame that the other one does not hold.
    bool keeps_second_file = false;
    std::uint8_t pad_after_keeps = 0;
    ::foundation::os::Errno error = ::foundation::os::Errno::eio;
    // The owner of the damaged log, for the reason other_owner.
    ::fixy::process::UserId owner{};
};

namespace detail {

// The text whose 32 bytes are the key of the checksum of a frame.
inline constexpr ::foundation::core::TextView kFrameChecksumKeyText{"fixy::fs framed log checksum v01"};

// The magic of the header of a framed log.
inline constexpr ::foundation::core::TextView kFramedLogMagic{"FIXYFLG1"};

// The key of the checksum of a frame: the characters of kFrameChecksumKeyText.
[[nodiscard]] consteval ::foundation::core::KeyedHashKeyBytes frame_checksum_key_() noexcept {
    auto const bytes = ::foundation::core::build_fixed_array<std::byte, 32>([](auto run) noexcept {
        auto cursor = run.begin();
        for (char const letter : kFrameChecksumKeyText) {
            *cursor = ::foundation::core::bit_cast<std::byte>(letter);
            ++cursor;
        }
    });
    return ::foundation::core::KeyedHashKeyBytes{bytes.view()};
}

inline constexpr ::foundation::core::KeyedHashKeyBytes kFrameChecksumKey = frame_checksum_key_();

// Writes the count low bytes of value at cursor, the low byte first, and moves
// the cursor past them.
template <class Cursor>
constexpr void put_le_(Cursor& cursor, std::uint64_t value, std::size_t count) noexcept {
    for (std::size_t index = 0; index < count; ++index) {
        *cursor = ::foundation::core::bit_cast<std::byte>(
            ::foundation::core::wrapping_narrow<std::uint8_t>(value >> (8U * index)));
        ++cursor;
    }
}

// The little-endian word of the count bytes of bytes at at.  The bytes hold
// at + count bytes.
[[nodiscard]] constexpr std::uint64_t load_le_(::foundation::core::View<std::byte const> bytes, std::size_t at,
                                               std::size_t count) noexcept {
    std::uint64_t word = 0;
    for (std::size_t index = 0; index < count; ++index) {
        std::byte const byte = *bytes.get(at + index).expect("the bytes hold the word");
        word |= std::uint64_t{::foundation::core::bit_cast<std::uint8_t>(byte)} << (8U * index);
    }
    return word;
}

// A payload of a frame: a View of bytes, or a TextView whose characters are
// the bytes.
template <class Payload>
concept FramePayload = std::is_same_v<Payload, ::foundation::core::View<std::byte const>>
                    || std::is_same_v<Payload, ::foundation::core::TextView>;

// The checksum of the frame at offset with payload: word 0 of the keyed hash
// of the offset, the length and the payload.  The payload holds at most
// kMaxFramePayload bytes.
template <FramePayload Payload>
[[nodiscard]] std::uint64_t frame_checksum_(std::uint64_t offset, Payload payload) noexcept {
    std::size_t const length = payload.size();
    auto const message = ::foundation::core::build_fixed_array<std::byte, kMaxFramePayload + 12>(
        [offset, payload, length](auto run) noexcept {
            auto cursor = run.begin();
            put_le_(cursor, offset, 8);
            put_le_(cursor, length, 4);
            for (auto const element : payload) {
                *cursor = ::foundation::core::bit_cast<std::byte>(element);
                ++cursor;
            }
        });
    auto const hashed = ::foundation::core::keyed_hash(
        kFrameChecksumKey, message.view().window(0, 12 + length).expect("the message fits its buffer"));
    auto const bytes = hashed.bytes();
    return load_le_(bytes.view(), 0, 8);
}

// The header of a framed log.
[[nodiscard]] constexpr ::foundation::core::FixedArray<std::byte, kFramedLogHeaderBytes> framed_log_header_() noexcept {
    return ::foundation::core::build_fixed_array<std::byte, kFramedLogHeaderBytes>([](auto run) noexcept {
        auto cursor = run.begin();
        for (char const letter : kFramedLogMagic) {
            *cursor = ::foundation::core::bit_cast<std::byte>(letter);
            ++cursor;
        }
        put_le_(cursor, std::to_underlying(kFramedLogVersion), 4);
        put_le_(cursor, 0, 4);
    });
}

// The frame of payload at offset.  The first payload.size() +
// kFrameOverheadBytes bytes are the frame.
template <FramePayload Payload>
[[nodiscard]] ::foundation::core::FixedArray<std::byte, kMaxFrameBytes> encode_frame_(std::uint64_t offset,
                                                                                      Payload payload) noexcept {
    std::uint64_t const sum = frame_checksum_(offset, payload);
    return ::foundation::core::build_fixed_array<std::byte, kMaxFrameBytes>([payload, sum](auto run) noexcept {
        auto cursor = run.begin();
        put_le_(cursor, payload.size(), 4);
        for (auto const element : payload) {
            *cursor = ::foundation::core::bit_cast<std::byte>(element);
            ++cursor;
        }
        put_le_(cursor, payload.size(), 4);
        put_le_(cursor, sum, 8);
    });
}

// The count of the bytes of the payload of the whole frame that held starts
// with, or no value when a check of the frame fails or held ends inside it.
// held holds bytes of the file from the offset at.
[[nodiscard]] ::foundation::core::Option<std::size_t>
whole_frame_length_(::foundation::core::View<std::byte const> held, FileOffset at) noexcept;

// The end of the whole frames of a framed log that a walk finds, whether the
// file needs the header, and the count of the bytes of the torn tail.
struct FrameScan {
    FileOffset whole_end{0};
    bool needs_header = false;
    ::foundation::core::ByteCount torn_bytes{0};
};

// A body of a read of a framed log: it reads a View of the bytes of a buffer
// of the door, and its result borrows only from calls (BorrowsOnlyFromCalls of
// foundation/core/Choice.h).  The buffer ends with the read, so a View or a
// Ref of its bytes in the result would name storage that ended.
template <class Body>
concept FrameReadBody = ::foundation::linear::LentCall<Body&, ::foundation::core::View<std::byte const>>
                     && ::foundation::core::BorrowsOnlyFromCalls<
                            ::foundation::linear::lent_result_t<Body&, ::foundation::core::View<std::byte const>>>;

// The file that a walk of a framed log reads: the number of its descriptor and
// the keys of its two calls.  No type here depends on the context, so a unit
// with three contexts compiles the walk one time for each visit.  The number is
// open while the file that frame_source_ took lives, and each door of the
// framed log keeps that file for the whole walk.
struct FrameSource {
    ::foundation::os::OpenNumber number;
    ReadAtKey read_key;
    StatusReadKey status_key;

    // The size of the file.
    [[nodiscard]] ::foundation::core::Result<FileOffset, ::foundation::os::Errno> size() const noexcept {
        return file_size_(status_key, number).map([](std::int64_t bytes) noexcept { return FileOffset{bytes}; });
    }

    // The status of the file.
    [[nodiscard]] ::foundation::core::Result<FileStatus, ::foundation::os::Errno> status() const noexcept {
        return file_status_(status_key, number);
    }
};

// The keys of the exchange of two logs (exchange_log_).  No type here depends on
// the context, so a unit with three contexts compiles the exchange one time.
struct LogExchangeKeys {
    OwnerReadKeys status;
    RenameFlagKeys rename;
    UnlinkKeys removal;
    DirectorySyncKeys sync;
    // True for a context of the test source, which reads the faults of a test.
    bool reads_test_faults = false;
};

// The source of the reads of file, with the keys of ctx.
template <class Ctx>
[[nodiscard]] ::foundation::core::Result<FrameSource, ::foundation::os::Errno>
frame_source_(Ctx const& ctx, FileOf<read_only> const& file) noexcept {
    ReadAtKey const read_key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::pread>(ctx);
    StatusReadKey const status_key = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fstat>(ctx);
    return ::fixy::os::detail::HandleDoor::number_of(file.ref())
        .map([read_key, status_key](::foundation::os::OpenNumber number) noexcept {
            return FrameSource{.number = number, .read_key = read_key, .status_key = status_key};
        });
}

// The doors of the framed log.
class FramedLogDoor;

}  // namespace detail

// The gate of a framed log under a directory with the rights Held: the gate of
// the durable log, the read of the file for its recovery, the cut of a torn
// tail, and the append of the header of an empty file.
template <typename Ctx, ::fixy::os::RightSet Held>
concept CtxFitsFramedLogAt = CtxFitsDurableLogAt<Ctx, Held> && CtxFitsFileMintAt<Ctx, Held, read_only>
                          && CtxFitsLogAppend<Ctx> && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::pread>;

// An open framed log (the framed log).  Only the doors of the framed log make
// one.
class [[nodiscard]][[= ::foundation::linear::linear{}]] FramedLog final {
public:
    FramedLog(FramedLog const&) = delete("a framed log is the one writer of its file: a copy would let two doors "
                                         "append frames at one offset");
    FramedLog& operator=(FramedLog const&) = delete("a framed log is the one writer of its file");
    FramedLog(FramedLog&&) noexcept = default;
    FramedLog& operator=(FramedLog&&) = delete("an assignment over a framed log would drop the log that it holds: "
                                               "give the log to a door of the framed log");
    ~FramedLog() = default;

private:
    friend class detail::FramedLogDoor;

    FramedLog(DurableLog&& log, FileOffset next) noexcept : log_{std::move(log)}, next_{next} {}

    DurableLog log_;
    // The offset of the next frame: the size of the file.
    FileOffset next_{0};
};

namespace detail {

class FramedLogDoor final : ::foundation::NoObject<FramedLogDoor> {
public:
    // The open of the mint of a framed log at name under dir: the durable log,
    // the recovery of its tail, and the header of an empty file.  The entry of
    // the file needs a sync only before the header (recover_).
    template <class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<FramedLog, DurableFault>
    open_(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name, FileMode perms) noexcept {
        return DurableLogDoor::open_file_(ctx, dir, name, perms).and_then([&ctx, dir, name](DurableLog log) noexcept {
            return recover_(ctx, dir, name, std::move(log));
        });
    }

    // The append of payload as one frame.  A file whose size is not the
    // offset of the next frame has a second writer, whose bytes would move
    // the frame from the offset of its checksum.  The append refuses such a
    // file with the step corrupt and writes nothing.
    template <class Ctx, FramePayload Payload>
    [[nodiscard]] static ::foundation::core::Result<FramedLog, DurableFault>
    append_(Ctx const& ctx, FramedLog&& log, Payload payload, ::foundation::core::ByteCount most) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        FileOffset const at = log.next_;
        DurableLog inner = take_log_(std::move(log));
        if (payload.size() == 0 || payload.size() > kMaxFramePayload) {
            close_log(ctx, std::move(inner));
            Errno const error = payload.size() == 0 ? Errno::einval : Errno::efbig;
            return core::err(DurableFault{DurableStep::frame_size, error, at});
        }
        // The end of the frame without the header, as is_above_ counts the bytes.
        std::uint64_t const frames_end =
            core::bit_cast<std::uint64_t>(at.raw()) - kFramedLogHeaderBytes + payload.size() + kFrameOverheadBytes;
        if (frames_end > most.raw()) {
            close_log(ctx, std::move(inner));
            return core::err(DurableFault{DurableStep::log_size, Errno::efbig, at});
        }
        core::Result<FileOffset, Errno> sized = log_size(ctx, inner);
        Errno const size_failure = failure_of_(sized);
        if (size_failure != kStepPassed) {
            close_log(ctx, std::move(inner));
            return core::err(DurableFault{DurableStep::write, size_failure, at});
        }
        if (std::move(sized).value_or(FileOffset{0}) != at) {
            close_log(ctx, std::move(inner));
            return core::err(DurableFault{DurableStep::corrupt, Errno::ebadmsg, at});
        }
        std::uint64_t const offset = core::bit_cast<std::uint64_t>(at.raw());
        auto const frame = encode_frame_(offset, payload);
        std::size_t const count = payload.size() + kFrameOverheadBytes;
        FileOffset const next{at.raw() + core::saturating_narrow<std::int64_t>(count)};
        return append(ctx, std::move(inner), frame.view().window(0, count).expect("the frame fits its buffer"))
            .map([next](DurableLog appended) noexcept { return FramedLog{std::move(appended), next}; });
    }

    // The end of log: the close of its file.
    template <class Ctx>
    [[= ::foundation::linear::drop_door{}]] static void close_(Ctx const& ctx, FramedLog&& log) noexcept {
        close_log(ctx, take_log_(std::move(log)));
    }

    // Reads each whole frame of the file at name under dir, and gives its
    // payload to visit.  The walk stops at a torn tail with no cut.
    template <class Ctx, ::fixy::os::RightSet Rights, class Visit>
    [[nodiscard]] static ::foundation::core::Result<FramesRead, DurableFault>
    read_(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name, Visit& visit) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        using Read = core::Result<FramesRead, DurableFault>;
        return mint_file_at<read_only>(ctx, dir, name)
            .match(
                [&ctx, &visit](Linear<FileOf<read_only>> opened) noexcept -> Read {
                    FileOf<read_only> const reader = std::move(opened).consume();
                    CRUCIBLE_TRY(source, frame_source_(ctx, reader).map_err(open_fault_));
                    return walk_(source, visit).map([](FrameScan scan) noexcept {
                        return FramesRead{.whole_end = scan.whole_end, .torn_bytes = scan.torn_bytes};
                    });
                },
                [](Errno error) noexcept -> Read { return core::err(DurableFault{DurableStep::open, error}); });
    }

    // The version in the header of the file at name under dir, or no value for a
    // file with no magic of a framed log.
    template <class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Option<FramedLogVersion>, DurableFault>
    read_version_of_(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name) noexcept {
        CRUCIBLE_TRY(opened, mint_file_at<read_only>(ctx, dir, name).map_err(open_fault_));
        FileOf<read_only> const reader = std::move(opened).consume();
        CRUCIBLE_TRY(source, frame_source_(ctx, reader).map_err(open_fault_));
        return read_version_(source).map_err(open_fault_);
    }

    // Reads each whole frame of the file at name under dir, before and behind
    // each damage, and gives its payload to visit.  A log above most gives the
    // step log_size, and no frame of it goes to visit.
    template <class Ctx, ::fixy::os::RightSet Rights, class Visit>
    [[nodiscard]] static ::foundation::core::Result<FramesPastDamage, DurableFault>
    read_past_damage_(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                      ::foundation::core::ByteCount most, Visit& visit) noexcept {
        namespace core = ::foundation::core;
        CRUCIBLE_TRY(opened, mint_file_at<read_only>(ctx, dir, name).map_err(open_fault_));
        FileOf<read_only> const reader = std::move(opened).consume();
        CRUCIBLE_TRY(source, frame_source_(ctx, reader).map_err(open_fault_));
        CRUCIBLE_TRY(is_above, is_above_(source, most).map_err(open_fault_));
        if (is_above) return core::err(DurableFault{DurableStep::log_size, ::foundation::os::Errno::efbig});
        return walk_past_damage_(source, visit);
    }

    // The steps of set_log_aside_at on the open file of the log.  Only that door of
    // fixy/os/DirectoryLock.h calls them, after its look for the lock.  reader keeps
    // the file open to the end of the call, so no other file gets its inode.
    template <class Ctx, ::fixy::os::RightSet Rights, class Marker>
    [[nodiscard]] static ::foundation::core::Result<SetAsideLog, LogAsideFault>
    set_aside_(Ctx const& ctx, Marker allocation, ProcRootRef proc, DirectoryRef<Rights> dir,
               ::foundation::core::CText name, LogDamage damage) noexcept {
        namespace core = ::foundation::core;
        CRUCIBLE_TRY(opened, mint_file_at<read_only>(ctx, dir, name).map_err(refuse_as_<LogAsideRefusal::unreadable>));
        FileOf<read_only> const reader = std::move(opened).consume();
        CRUCIBLE_TRY(source, frame_source_(ctx, reader).map_err(refuse_as_<LogAsideRefusal::unreadable>));
        CRUCIBLE_TRY(read_log, source.status().map_err(refuse_as_<LogAsideRefusal::unreadable>));
        CRUCIBLE_TRY(rebuilt, rebuild_(source, allocation, read_log, damage));
        core::View<std::byte const> const image =
            rebuilt.image.view().window(0, rebuilt.size).expect("the image holds its frames");
        CRUCIBLE_TRY(new_log, put_new_log_(ctx, proc, dir, name, damage.offset, read_log, image));
        CRUCIBLE_TRY(
            aside,
            log_aside_name(name, damage.offset, new_log.number).map_err(refuse_as_<LogAsideRefusal::not_exchanged>));
        LogExchangeKeys const keys{
            .status = ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2,
                                              ::fixy::atom::syscall::SyscallId::fstat>(ctx),
            .rename = ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2,
                                              ::fixy::atom::syscall::SyscallId::renameat2>(ctx),
            .removal = ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::openat2,
                                               ::fixy::atom::syscall::SyscallId::unlinkat>(ctx),
            .sync = ::fixy::mint_grant_keys<::fixy::atom::syscall::SyscallId::fsync,
                                            ::fixy::atom::syscall::SyscallId::fstat>(ctx),
            .reads_test_faults = CtxHasTestSource<Ctx>,
        };
        CRUCIBLE_TRY(directory, ::fixy::os::detail::HandleDoor::number_of(dir).map_err(
                                    refuse_as_<LogAsideRefusal::not_exchanged>));
        CRUCIBLE_TRY(_, exchange_log_(keys, directory, name, aside.c_text(), read_log, new_log.sync_failure)
                            .map_err([number = new_log.number](LogAsideFault fault) noexcept {
                                fault.name_number = number;
                                return fault;
                            }));
        core::Option<GroupId> lost_group{};
        if (new_log.given == GivenRights::without_group) lost_group = core::Option<GroupId>::some(read_log.group);
        return SetAsideLog{.name = aside,
                           .damaged_bytes = rebuilt.damaged_bytes,
                           .torn_bytes = rebuilt.torn_bytes,
                           .tail_bytes = rebuilt.tail_bytes,
                           .zero_bytes = rebuilt.zero_bytes,
                           .lost_group = lost_group};
    }

private:
    // The fault of the step open for an errno.
    static constexpr auto open_fault_ = [](::foundation::os::Errno error) noexcept {
        return DurableFault{DurableStep::open, error};
    };

    // The refusal Reason of set_log_aside_at for an errno.
    template <LogAsideRefusal Reason>
    static constexpr auto refuse_as_ =
        [](::foundation::os::Errno error) noexcept { return LogAsideFault{.reason = Reason, .error = error}; };

    // The bytes of the new log of set_log_aside_at, the first size bytes of
    // image, and the counts of the damaged and of the torn bytes of the old log.
    template <class Marker>
    struct RebuiltLog {
        ::foundation::core::HeapArray<std::byte, Marker> image;
        std::size_t size = 0;
        ::foundation::core::ByteCount damaged_bytes{0};
        ::foundation::core::ByteCount torn_bytes{0};
        ::foundation::core::ByteCount tail_bytes{0};
        ::foundation::core::ByteCount zero_bytes{0};
    };

    // The new log of each whole frame of source, the log of the status read_log
    // whose first damage is damage (step 1 of set_log_aside_at).
    template <class Marker>
    [[nodiscard]] static ::foundation::core::Result<RebuiltLog<Marker>, LogAsideFault>
    rebuild_(FrameSource source, Marker allocation, FileStatus const& read_log, LogDamage damage) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        if (is_log_poisoned_(read_log.identity)) {
            return core::err(refuse_as_<LogAsideRefusal::poisoned>(Errno::eio));
        }
        if (log_mark_of(read_log.identity) != damage.log) {
            return core::err(refuse_as_<LogAsideRefusal::changed>(Errno::estale));
        }

        // Each frame of the new log has the size of its frame in the damaged
        // log, so the new log is not longer than that log with no zeros at its end.
        // A log that grows in the call has a second writer, and the door then
        // refuses it as changed.
        CRUCIBLE_TRY(used_end,
                     used_end_(source, FileOffset{0}, read_log.size).map_err(refuse_as_<LogAsideRefusal::unreadable>));
        core::ElementCount const room{
            core::saturating_narrow<std::size_t>(core::min(read_log.size.raw(), used_end.raw() + kFrameEndZeros))};
        CRUCIBLE_TRY(image, core::try_mint_heap_array_zeroed<std::byte>(allocation, room)
                                .map_err([](::foundation::alloc::AllocError) noexcept {
                                    return refuse_as_<LogAsideRefusal::unreadable>(Errno::enomem);
                                }));
        std::size_t end = 0;
        bool has_room = true;
        auto const put = [&image, &end, &has_room](core::View<std::byte const> bytes) noexcept {
            has_room = has_room && bytes.size() <= image.size() - end;
            if (!has_room) return;
            for (std::byte const byte : bytes) {
                image.set(end, byte);
                ++end;
            }
        };
        auto const header = framed_log_header_();
        put(header.view());
        auto put_frame = [&put, &end](core::View<std::byte const> payload) noexcept {
            auto const frame = encode_frame_(end, payload);
            put(frame.view().window(0, payload.size() + kFrameOverheadBytes).expect("the frame fits its buffer"));
            return ::foundation::os::Visit::proceed;
        };
        CRUCIBLE_TRY(found, walk_past_damage_(source, put_frame).map_err([](DurableFault fault) noexcept {
            return fault.step == DurableStep::format ? refuse_as_<LogAsideRefusal::changed>(fault.error)
                                                     : refuse_as_<LogAsideRefusal::unreadable>(fault.error);
        }));
        bool const is_same = found.first_damage.is_some_and(
            [damage](LogDamage const& now) noexcept { return now.offset == damage.offset; });
        if (!is_same || !has_room) return core::err(refuse_as_<LogAsideRefusal::changed>(Errno::estale));
        return RebuiltLog<Marker>{.image = std::move(image),
                                  .size = end,
                                  .damaged_bytes = found.damaged_bytes,
                                  .torn_bytes = found.torn_bytes,
                                  .tail_bytes = found.tail_bytes,
                                  .zero_bytes = found.zero_bytes};
    }

    // The new log at its second name: the number of the name, what rights it got, and
    // the errno of the sync of the directory after its entry, or kStepPassed.
    struct NewLog {
        ::foundation::os::Errno sync_failure = kStepPassed;
        std::uint8_t number = 0;
        GivenRights given = GivenRights::each_right;
        std::uint16_t pad_to_end = 0;
    };

    // Puts a new file of image durably at the first free second name of the log
    // name under dir, with the rights of read_log, and gives the new log (step 2
    // of set_log_aside_at).  An entry at a second name stays, also one of an
    // earlier call that a stop ended.  Complexity: one lookup for each name that it
    // tries, at most kReplaceTries, and the steps of one durable file for a name
    // that is free.
    template <class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<NewLog, LogAsideFault>
    put_new_log_(Ctx const& ctx, ProcRootRef proc, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                 FileOffset damaged_at, FileStatus const& read_log,
                 ::foundation::core::View<std::byte const> image) noexcept {
        using ::foundation::os::Errno;
        for (std::uint8_t number = 0; number < kReplaceTries; ++number) {
            CRUCIBLE_TRY(aside,
                         log_aside_name(name, damaged_at, number).map_err(refuse_as_<LogAsideRefusal::not_exchanged>));
            CRUCIBLE_TRY(is_taken,
                         has_entry_at(ctx, dir, aside.c_text()).map_err(refuse_as_<LogAsideRefusal::not_exchanged>));
            if (is_taken) continue;
            GivenRights given = GivenRights::each_right;
            auto written = write_new_log_(ctx, proc, dir, aside.c_text(), read_log, image, given);
            DurableFault const fault = fault_of_(written);
            // The entry is there, so the caller removes the new log or names it.
            if (fault.step == DurableStep::directory_sync) {
                return NewLog{.sync_failure = fault.error, .number = number, .given = given};
            }
            if (fault.step == DurableStep::owner) {
                LogAsideFault refusal = refuse_as_<LogAsideRefusal::other_owner>(fault.error);
                refusal.owner = read_log.owner;
                return ::foundation::core::err(refusal);
            }
            if (fault.error != kStepPassed) {
                return ::foundation::core::err(refuse_as_<LogAsideRefusal::not_exchanged>(fault.error));
            }
            if (std::move(written).value_or(ReplaceOutcome::kept_entry) == ReplaceOutcome::written) {
                return NewLog{.number = number, .given = given};
            }
        }
        return ::foundation::core::err(refuse_as_<LogAsideRefusal::names_taken>(Errno::eexist));
    }

    // A durable file of image at aside under dir, with the rights of read_log.
    // The file opens for its owner alone, so no other user reads a byte of it
    // before it has its rights, and given takes what it got.  An entry at aside gives
    // kept_entry.  Only the fault directory_sync leaves the file at aside.
    template <class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<ReplaceOutcome, DurableFault>
    write_new_log_(Ctx const& ctx, ProcRootRef proc, DirectoryRef<Rights> dir, ::foundation::core::CText aside,
                   FileStatus const& read_log, ::foundation::core::View<std::byte const> image,
                   GivenRights& given) noexcept {
        using Keep = atomicity::RenameAt2NoReplace;
        return DurableFileDoor::open_<Keep>(ctx, proc, dir, FileMode::owner_read_write)
            .and_then([&ctx, &read_log, &given](DurableFile<durable_state::Open, Keep> opened) noexcept {
                return DurableFileDoor::take_rights_(ctx, std::move(opened), read_log, given);
            })
            .and_then([&ctx, image](DurableFile<durable_state::Open, Keep> opened) noexcept {
                return DurableFileDoor::write_(ctx, std::move(opened), image);
            })
            .and_then([&ctx](DurableFile<durable_state::Written, Keep> written) noexcept {
                return DurableFileDoor::sync_(ctx, std::move(written));
            })
            .and_then([&ctx, proc, aside](DurableFile<durable_state::Synced, Keep> synced) noexcept {
                return DurableFileDoor::commit_(ctx, proc, std::move(synced), aside);
            });
    }

    // Exchanges the names name and aside under directory, where name is the log
    // of the status read_log and aside is its new log, and syncs the directory
    // (step 3 and 4 of set_log_aside_at).  With a failure of the put in put_failure,
    // it only removes the new log and refuses.
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, LogAsideFault>
    exchange_log_(LogExchangeKeys const& keys, ::foundation::os::OpenNumber directory, ::foundation::core::CText name,
                  ::foundation::core::CText aside, FileStatus const& read_log,
                  ::foundation::os::Errno put_failure) noexcept;

    // True when the file of source holds a byte that is not zero behind its
    // header and the bytes of most.  A stop of the host can leave zeros at the
    // end of a file, and they hold no frame, so they do not count.  Complexity:
    // linear in the bytes behind most.
    [[nodiscard]] static ::foundation::core::Result<bool, ::foundation::os::Errno>
    is_above_(FrameSource source, ::foundation::core::ByteCount most) noexcept;

    // The durable log that log holds.  The door ends log here.
    [[= ::foundation::linear::drop_door{}]] [[nodiscard]] static DurableLog take_log_(FramedLog&& log) noexcept {
        FramedLog held{std::move(log)};
        return std::move(held.log_);
    }

    // The recovery of the tail of log, as the comment of the framed log tells,
    // then the sync of the entry and the header of an empty file.  This door
    // writes the header only after the sync of the entry, so a file with a
    // header has its entry on the disk, and its mint syncs only its bytes.
    template <class Ctx, ::fixy::os::RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<FramedLog, DurableFault>
    recover_(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name, DurableLog&& log) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        DurableLog held{std::move(log)};
        core::Result<FrameScan, DurableFault> scanned =
            mint_file_at<read_only>(ctx, dir, name)
                .match(
                    [&ctx](Linear<FileOf<read_only>> opened) noexcept -> core::Result<FrameScan, DurableFault> {
                        FileOf<read_only> const reader = std::move(opened).consume();
                        CRUCIBLE_TRY(source, frame_source_(ctx, reader).map_err(open_fault_));
                        return scan_(source);
                    },
                    [](Errno error) noexcept -> core::Result<FrameScan, DurableFault> {
                        return core::err(DurableFault{DurableStep::open, error});
                    });
        if (scanned.is_err()) {
            close_log(ctx, std::move(held));
            return core::err(fault_of_(scanned));
        }
        FrameScan const scan = std::move(scanned).value_or(FrameScan{});
        return cut_or_sync_(ctx, std::move(held), scan)
            .and_then([&ctx, dir, scan](DurableLog cut) noexcept -> core::Result<DurableLog, DurableFault> {
                if (!scan.needs_header) return cut;
                return DurableLogDoor::sync_entry_(ctx, dir, std::move(cut))
                    .and_then([&ctx](DurableLog entered) noexcept {
                        auto const header = framed_log_header_();
                        return append(ctx, std::move(entered), header.view());
                    });
            })
            .map([scan](DurableLog ready) noexcept -> FramedLog {
                FileOffset const next = scan.needs_header ? kHeaderEnd : scan.whole_end;
                return FramedLog{std::move(ready), next};
            });
    }

    // The offset after the header.
    static constexpr FileOffset kHeaderEnd{std::int64_t{kFramedLogHeaderBytes}};

    // The fault of result.  A caller reads it only after is_err, so the arm of
    // a value gives a fault that no caller reads.
    template <class T>
    [[nodiscard]] static constexpr DurableFault
    fault_of_(::foundation::core::Result<T, DurableFault> const& result) noexcept {
        return result.match([](T const&) noexcept { return DurableFault{DurableStep::open, kStepPassed}; },
                            [](DurableFault const& fault) noexcept { return fault; });
    }

    // The log with each of its bytes on the disk: cut to the end of the whole
    // frames of scan, or synced when the scan found no torn tail.  A writer that
    // ended between its write and its sync leaves a frame that is whole for a
    // reader and not on the disk, and a stop after the next append could then
    // damage two frames.  An empty file holds no byte to sync.
    template <class Ctx>
    [[nodiscard]] static ::foundation::core::Result<DurableLog, DurableFault>
    cut_or_sync_(Ctx const& ctx, DurableLog&& log, FrameScan scan) noexcept {
        DurableLog held{std::move(log)};
        if (scan.torn_bytes.raw() != 0) return cut_log(ctx, std::move(held), scan.whole_end);
        if (scan.needs_header) return held;
        return DurableLogDoor::sync_log_(ctx, std::move(held));
    }

    // The value of body for the wanted bytes of the file of source from at,
    // read into a buffer of Bytes bytes.  The caller keeps wanted at most
    // Bytes.  A read that gives fewer bytes than wanted gives eio, and body
    // does not run.  The buffer stays in the call, so no array of bytes moves
    // through a Result, and the result of body holds no borrow of the buffer
    // (FrameReadBody).  The body of the read stays out of line
    // (CRUCIBLE_NOINLINE): a copy inlined through read_frames_at gives a false
    // maybe-uninitialized warning in the ThreadSanitizer build of GCC 16.
    template <std::size_t Bytes, class Body>
        requires FrameReadBody<Body>
    CRUCIBLE_NOINLINE [[nodiscard]] static ::foundation::core::Result<
        ::foundation::linear::lent_result_t<Body&, ::foundation::core::View<std::byte const>>, ::foundation::os::Errno>
    read_with_(FrameSource source, FileOffset at, std::size_t wanted, Body&& body) noexcept {
        std::size_t count = 0;
        ::foundation::core::FixedArray<std::byte, Bytes> const bytes =
            ::foundation::core::build_fixed_array<std::byte, Bytes>([source, at, wanted, &count](auto run) noexcept {
                auto prefix = ::foundation::core::take_prefix_up_to(std::move(run), wanted);
                count = read_full_at_(source.read_key, source.number,
                                      first_of_(::foundation::core::detail::BaseLayerRead{}, prefix), prefix.size(),
                                      at.raw())
                            .match([](std::size_t taken) noexcept { return taken; },
                                   [](::foundation::os::Errno) noexcept { return std::size_t{0}; });
            });
        using Read = ::foundation::core::Result<
            ::foundation::linear::lent_result_t<Body&, ::foundation::core::View<std::byte const>>,
            ::foundation::os::Errno>;
        if (count != wanted) return Read{::foundation::core::err(::foundation::os::Errno::eio)};
        return Read{::foundation::linear::call_lent(body, bytes.view().window(0, wanted).expect("the read fits"))};
    }

    // The count of the bytes of the payload of the frame of the file of source
    // at at, in a file of size bytes, or no value for a frame that is not
    // whole.  A whole frame gives its payload to on_whole, which holds no
    // linear value by value, in the call.
    template <class OnWhole>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Option<std::size_t>, ::foundation::os::Errno>
    read_frame_(FrameSource source, FileOffset at, FileOffset size, OnWhole& on_whole) noexcept {
        namespace core = ::foundation::core;
        std::size_t const wanted =
            core::min(core::saturating_narrow<std::size_t>(size.raw() - at.raw()), kMaxFrameBytes);
        return read_with_<kMaxFrameBytes>(
            source, at, wanted, [at, &on_whole](core::View<std::byte const> held) noexcept {
                core::Option<std::size_t> const length = whole_frame_length_(held, at);
                for (std::size_t const count : length) {
                    ::foundation::linear::call_lent(on_whole,
                                                    held.window(4, count).expect("the frame holds its payload"));
                }
                return length;
            });
    }

    // True when the bytes of the file of source from at, where a frame fails a
    // check, to size are a torn tail, as step 2 of the recovery tells.
    // Complexity: linear in the bytes from at to size, and the search of
    // is_cut_append for a rest of at most one frame.
    [[nodiscard]] static ::foundation::core::Result<bool, ::foundation::os::Errno>
    is_torn_tail_(FrameSource source, FileOffset at, FileOffset size) noexcept;

    // True when each byte of the file of source from at to size is zero.
    // Complexity: linear in the bytes from at to size.
    [[nodiscard]] static ::foundation::core::Result<bool, ::foundation::os::Errno>
    is_zero_from_(FrameSource source, FileOffset at, FileOffset size) noexcept;

    // The most zeros at the end of a whole frame: the eight bytes of its checksum,
    // and three of the length word before it, which is not zero.
    static constexpr std::int64_t kFrameEndZeros = 11;

    // The offset behind the last byte that is not zero of the file of source, of
    // size bytes, or from when each byte from from on is zero.  It reads from the end
    // of the file.  Complexity: linear in the zeros at the end.
    [[nodiscard]] static ::foundation::core::Result<FileOffset, ::foundation::os::Errno>
    used_end_(FrameSource source, FileOffset from, FileOffset size) noexcept;

    // The version in the header of the file of source, or no value for a file with
    // no magic and for the version zero, which is a damaged header.
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Option<FramedLogVersion>,
                                                    ::foundation::os::Errno>
    read_version_(FrameSource source) noexcept;

    // The state of the header of the file of source, of size bytes: the end
    // of the header, or no value for a file that needs its header, or the
    // fault of the step format.
    [[nodiscard]] static ::foundation::core::Result<FrameScan, DurableFault> read_header_(FrameSource source,
                                                                                          FileOffset size) noexcept;

    // The end of the whole frames of the file of source from the header, as
    // step 2 and 3 of the recovery tell.  Each whole payload goes to visit,
    // which gives Visit::stop to end the walk.
    template <class Visit>
    [[nodiscard]] static ::foundation::core::Result<FrameScan, DurableFault> walk_(FrameSource source,
                                                                                   Visit& visit) noexcept {
        CRUCIBLE_TRY(size, source.size().map_err(open_fault_));
        CRUCIBLE_TRY(scan, read_header_(source, size));
        if (scan.needs_header) return scan;
        return walk_from_(source, scan.whole_end, size, visit);
    }

    // The walk of walk_ from a frame that starts at first, in a file of size
    // bytes.
    template <class Visit>
    [[nodiscard]] static ::foundation::core::Result<FrameScan, DurableFault>
    walk_from_(FrameSource source, FileOffset first, FileOffset size, Visit& visit) noexcept {
        namespace core = ::foundation::core;
        using ::foundation::os::Errno;
        FrameScan scan{.whole_end = first};
        bool is_stopped = false;
        auto give_payload = [&visit, &is_stopped](core::View<std::byte const> payload) noexcept {
            is_stopped = ::foundation::linear::call_lent(visit, payload) == ::foundation::os::Visit::stop;
        };
        while (scan.whole_end < size) {
            FileOffset const at = scan.whole_end;
            auto const open_fault = [at](Errno error) noexcept { return DurableFault{DurableStep::open, error, at}; };
            CRUCIBLE_TRY(length, read_frame_(source, at, size, give_payload).map_err(open_fault));
            if (length.is_none()) {
                CRUCIBLE_TRY(is_torn, is_torn_tail_(source, at, size).map_err(open_fault));
                if (!is_torn) return core::err(DurableFault{DurableStep::corrupt, Errno::ebadmsg, at});
                scan.torn_bytes = core::ByteCount{core::saturating_narrow<std::size_t>(size.raw() - at.raw())};
                return scan;
            }
            scan.whole_end = FileOffset{
                at.raw() + core::saturating_narrow<std::int64_t>(std::move(length).value_or(0) + kFrameOverheadBytes)};
            if (is_stopped) return scan;
        }
        return scan;
    }

    // The offset of the first whole frame that starts at from or behind it and
    // before end in the file of source, of size bytes, or no value.  Complexity:
    // linear in the bytes from from to the frame, with at most one checksum for each
    // byte.  For a log of 256 MiB, the chance of a false frame is less than 2^-36.
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Option<FileOffset>, ::foundation::os::Errno>
    find_whole_frame_(FrameSource source, FileOffset from, FileOffset end, FileOffset size) noexcept;

    // Gives the payload of each whole frame of the file of source to visit, in
    // order, and goes on behind each damage at the next whole frame.  A file
    // with another header and with no whole frame gives the step format, and a
    // log of another version gives it too.
    //
    // The walk has one limit.  A payload can hold the bytes of a frame of
    // another framed log.  When that frame stood in its log at the offset at
    // which its bytes stand here, its checksum passes here too.  A walk that a
    // damage of the outer frame sends into its payload takes such bytes for a
    // frame.  A length word of a frame holds a zero byte, and a record of the
    // Cipher is text with no zero byte, so no log of the Cipher has such a
    // payload.
    template <class Visit>
    [[nodiscard]] static ::foundation::core::Result<FramesPastDamage, DurableFault>
    walk_past_damage_(FrameSource source, Visit& visit) noexcept {
        namespace core = ::foundation::core;
        CRUCIBLE_TRY(status, source.status().map_err(open_fault_));
        FileOffset const size = status.size;
        LogMark const mark = log_mark_of(status.identity);
        FramesPastDamage found{};
        core::Result<FrameScan, DurableFault> headed = read_header_(source, size);
        DurableFault const header_fault = fault_of_(headed);
        bool const is_header_damaged = headed.is_err() && header_fault.step == DurableStep::format
                                    && header_fault.error == ::foundation::os::Errno::ebadmsg;
        if (headed.is_err() && !is_header_damaged) return core::err(header_fault);
        FrameScan const header = std::move(headed).value_or(FrameScan{});
        if (header.needs_header) {
            found.torn_bytes = header.torn_bytes;
            found.tail_bytes = header.torn_bytes;
            return found;
        }
        FileOffset next = is_header_damaged ? kHeaderEnd : header.whole_end;
        // The offset of a damage whose end the walk did not find yet.
        core::Option<FileOffset> open_damage{};
        if (is_header_damaged) open_damage = core::Option<FileOffset>::some(FileOffset{0});
        // The end of the log with no zeros at its end, from the first damage on.  A
        // log with no damage reads no byte for it.
        FileOffset used_end = size;
        while (true) {
            for (FileOffset const damaged_at : open_damage) {
                if (found.first_damage.is_none()) {
                    CRUCIBLE_TRY(end, used_end_(source, next, size).map_err(open_fault_));
                    used_end = end;
                }
                // A length word is not zero, so no frame starts in the zeros.
                CRUCIBLE_TRY(frame, find_whole_frame_(source, next, used_end, size).map_err(open_fault_));
                if (frame.is_none() && is_header_damaged && found.first_damage.is_none()) {
                    return core::err(header_fault);
                }
                FileOffset const damage_end = core::Option<FileOffset>{frame}.value_or(used_end);
                core::ByteCount const damaged{
                    core::saturating_narrow<std::size_t>(damage_end.raw() - damaged_at.raw())};
                found.damaged_bytes = core::ByteCount{found.damaged_bytes.raw() + damaged.raw()};
                // The walk below starts at size when no whole frame follows, and it
                // then gives no torn bytes.
                next = frame.is_some() ? damage_end : size;
                if (frame.is_none()) {
                    found.tail_bytes = damaged;
                    found.zero_bytes =
                        core::ByteCount{core::saturating_narrow<std::size_t>(size.raw() - used_end.raw())};
                }
                if (found.first_damage.is_none()) {
                    found.first_damage = core::Option<LogDamage>::some(LogDamage{.log = mark, .offset = damaged_at});
                }
            }
            core::Result<FrameScan, DurableFault> const walked = walk_from_(source, next, size, visit);
            DurableFault const fault = fault_of_(walked);
            if (walked.is_ok()) {
                auto const count_torn = [used_end](FrameScan const& scan) noexcept {
                    std::int64_t const used = core::max(std::int64_t{0}, used_end.raw() - scan.whole_end.raw());
                    return core::ByteCount{
                        core::min(scan.torn_bytes.raw(), core::saturating_narrow<std::size_t>(used))};
                };
                found.torn_bytes =
                    walked.match(count_torn, [](DurableFault const&) noexcept { return core::ByteCount{0}; });
                found.tail_bytes = core::ByteCount{found.tail_bytes.raw() + found.torn_bytes.raw()};
                // A whole frame can end with zeros of its own, which stay in the frame.
                // With no damage, used_end is size, and the count is zero.
                FileOffset const whole_end = walked.match([](FrameScan const& scan) noexcept { return scan.whole_end; },
                                                          [size](DurableFault const&) noexcept { return size; });
                std::int64_t const zeros = size.raw() - core::max(used_end.raw(), whole_end.raw());
                found.zero_bytes =
                    core::ByteCount{found.zero_bytes.raw() + core::saturating_narrow<std::size_t>(zeros)};
                return found;
            }
            if (fault.step != DurableStep::corrupt) return core::err(fault);
            open_damage = core::Option<FileOffset>::some(fault.offset);
            next = FileOffset{fault.offset.raw() + 1};
        }
    }

    // The end of the whole frames of the file of source for the mint: step 1
    // of the recovery, and the walk of step 2 and 3 when the last frame fails.
    [[nodiscard]] static ::foundation::core::Result<FrameScan, DurableFault> scan_(FrameSource source) noexcept;

    // True when the frame that the trailing length of the file names ends at
    // the end of the file and passes each check (step 1 of the recovery).
    [[nodiscard]] static bool is_last_frame_whole_(FrameSource source, FileOffset size) noexcept;
};

}  // namespace detail

// Opens or makes the framed log name under dir, recovers its tail, and gives
// the log (the framed log).  The file has the permission bits perms when the
// mint makes it.  A damaged frame with data after it gives the step corrupt,
// and a file of another form gives the step format.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFramedLogAt<Ctx, Rights>
[[nodiscard]] inline ::foundation::core::Result<FramedLog, DurableFault>
mint_framed_log_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                   FileMode perms = FileMode::owner_read_write_others_read) noexcept {
    return detail::FramedLogDoor::open_(ctx, dir, name, perms);
}

// Appends payload to log as one frame, and syncs it (the framed log).  A
// payload of no byte, or of more than kMaxFramePayload bytes, gives the step
// frame_size with no write.  A file that a second writer grew gives the step
// corrupt with no write.  An error ends the log and gives its fault.
//
// most bounds the bytes of the frames of the log, as the bound of
// read_frames_past_damage_at does.  An append that would take the log past most
// gives the step log_size with no write, so a reader with the same bound reads
// each log that the append gives back.
template <eff::IsCtx Ctx>
    requires CtxFitsLogAppend<Ctx>
[[nodiscard]] inline ::foundation::core::Result<FramedLog, DurableFault>
append_frame(Ctx const& ctx, FramedLog&& log, ::foundation::core::View<std::byte const> payload,
             ::foundation::core::ByteCount most = kNoLogBound) noexcept {
    return detail::FramedLogDoor::append_(ctx, std::move(log), payload, most);
}

// Appends the characters of text to log as one frame (the framed log), as
// the append of a View of bytes does.
template <eff::IsCtx Ctx>
    requires CtxFitsLogAppend<Ctx>
[[nodiscard]] inline ::foundation::core::Result<FramedLog, DurableFault>
append_frame(Ctx const& ctx, FramedLog&& log, ::foundation::core::TextView text,
             ::foundation::core::ByteCount most = kNoLogBound) noexcept {
    return detail::FramedLogDoor::append_(ctx, std::move(log), text, most);
}

// Closes log (the framed log).
template <eff::IsCtx Ctx>
    requires CtxAdmitsFs<Ctx>
inline void close_framed_log(Ctx const& ctx, FramedLog&& log) noexcept {
    detail::FramedLogDoor::close_(ctx, std::move(log));
}

// Reads the framed log name under dir, gives the payload of each whole frame
// to visit in order, and gives the end of the whole frames and the count of the
// bytes of a torn tail (the framed log).  visit(payload) gives Visit::stop to
// end the read.  The payload is valid only in the call.  A torn tail ends the
// read with no cut, because only a writer cuts.  A caller that keeps records
// reports the torn bytes, because they are an append that a stop of the host
// cut.  A damaged frame with data after it gives the step corrupt, and a file
// of another form gives the step format.  A missing file gives the step open
// with enoent.  The read calls visit for each frame with no consume, so visit
// holds no linear value by value.  Each payload lies in the buffer of the read, and
// the next frame writes over it.  So visit stores no payload outside its call and
// keeps none for its next one (RepeatGates of foundation/core/DoorGates.h).
// Complexity: linear in the bytes of the file.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Visit>
    requires CtxFitsFileMintAt<Ctx, Rights, read_only>
          && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat, ::fixy::atom::syscall::SyscallId::pread>
          && ::foundation::linear::LentCallTo<::foundation::os::Visit, Visit&,
                                              ::foundation::core::View<std::byte const>>
          && ::foundation::core::RepeatGates<Visit, ::foundation::core::View<std::byte const>>
[[nodiscard]] inline ::foundation::core::Result<FramesRead, DurableFault>
read_frames_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name, Visit&& visit) noexcept {
    ::foundation::core::repeat_body_t<Visit, ::foundation::core::View<std::byte const>>& take_payload = visit;
    return detail::FramedLogDoor::read_(ctx, dir, name, take_payload);
}

// A visit that holds a linear value by value binds to this overload, so the
// refusal gives its reason (LinearBody of foundation/core/DoorGates.h).  The
// overload tests no call, as the twin of call_lent does.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Visit>
    requires CtxFitsFileMintAt<Ctx, Rights, read_only> && ::foundation::core::LinearBody<Visit>
void read_frames_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                    Visit&& visit) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// A visit that can store a payload outside its call binds to this overload, so the
// refusal gives its reason.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Visit>
    requires CtxFitsFileMintAt<Ctx, Rights, read_only>
              && ::foundation::linear::LentCallTo<::foundation::os::Visit, Visit&,
                                                  ::foundation::core::View<std::byte const>>
              && ::foundation::core::StoringRepeatBody<Visit, ::foundation::core::View<std::byte const>>
void read_frames_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                    Visit&& visit) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

// The version in the header of the framed log name under dir, or no value for a file
// that is no framed log (the framed log).  A caller whose read of a log gave the step
// format with eopnotsupp takes it for its report, beside kFramedLogVersion.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsFileMintAt<Ctx, Rights, read_only>
          && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat, ::fixy::atom::syscall::SyscallId::pread>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::Option<FramedLogVersion>, DurableFault>
framed_log_version_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name) noexcept {
    return detail::FramedLogDoor::read_version_of_(ctx, dir, name);
}

// Reads the framed log name under dir as read_frames_at does, and goes on behind
// each damage at the next whole frame (the framed log).  The checksum of a frame
// holds its offset, so a whole frame behind a damage is a frame that an append
// put there.  The result holds the count of the damaged bytes, and a caller that
// takes the payloads as the whole log reads that count first.  A damaged header
// is a damage at the offset zero.  A file with another header and with no whole
// frame is no framed log, and it gives the step format with ebadmsg.  A log of an
// earlier or a later version gives that step with eopnotsupp, also before whole
// frames, because its header is no damage.
//
// most bounds the bytes of the frames, because the search behind a damage reads
// each byte of a file of each size.  The header and the zeros at the end of the
// file do not count.  A file above most gives the step log_size, and no frame of
// it goes to visit.  The gates of visit are those of read_frames_at.  Complexity:
// linear in the bytes of the file, with at most one checksum for each damaged byte.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Visit>
    requires CtxFitsFileMintAt<Ctx, Rights, read_only>
          && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fstat, ::fixy::atom::syscall::SyscallId::pread>
          && ::foundation::linear::LentCallTo<::foundation::os::Visit, Visit&,
                                              ::foundation::core::View<std::byte const>>
          && ::foundation::core::RepeatGates<Visit, ::foundation::core::View<std::byte const>>
[[nodiscard]] inline ::foundation::core::Result<FramesPastDamage, DurableFault>
read_frames_past_damage_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                           ::foundation::core::ByteCount most, Visit&& visit) noexcept {
    ::foundation::core::repeat_body_t<Visit, ::foundation::core::View<std::byte const>>& take_payload = visit;
    return detail::FramedLogDoor::read_past_damage_(ctx, dir, name, most, take_payload);
}

// The refusal of a visit that holds a linear value by value, as for
// read_frames_at.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Visit>
    requires CtxFitsFileMintAt<Ctx, Rights, read_only> && ::foundation::core::LinearBody<Visit>
void read_frames_past_damage_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                                ::foundation::core::ByteCount most,
                                Visit&& visit) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// The refusal of a visit that can store a payload outside its call, as for
// read_frames_at.
template <::fixy::os::RightSet Rights, eff::IsCtx Ctx, class Visit>
    requires CtxFitsFileMintAt<Ctx, Rights, read_only>
              && ::foundation::linear::LentCallTo<::foundation::os::Visit, Visit&,
                                                  ::foundation::core::View<std::byte const>>
              && ::foundation::core::StoringRepeatBody<Visit, ::foundation::core::View<std::byte const>>
void read_frames_past_damage_at(Ctx const& ctx, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                                ::foundation::core::ByteCount most,
                                Visit&& visit) = delete(CRUCIBLE_STORING_BODY_REFUSAL);

namespace detail {

// Durable replace with the commit Commit, with the write of the durable file
// in write.  write(file) takes the open durable file and gives the written
// file or its fault.  replace_file_at gives a write that calls write_full.  A
// test gives a write of its own, such as one that stops after a part of the
// bytes.  The keep commit gives kept_entry for an entry at name, and the
// replace commit never gives it.
template <ReplaceCommit Commit, class Ctx, ::fixy::os::RightSet Rights, class Write>
[[nodiscard]] ::foundation::core::Result<ReplaceOutcome, DurableFault>
replace_file_steps_(Ctx const& ctx, ProcRootRef proc, DirectoryRef<Rights> dir, ::foundation::core::CText name,
                    Write&& write) noexcept {
    namespace core = ::foundation::core;
    using ::foundation::os::Errno;
    // A name that is no name of one entry opens no file, and the commit checks
    // the same name again before its entry.
    if (::foundation::os::EntryName::try_from(name).is_none()) {
        return core::err(DurableFault{DurableStep::open, Errno::einval});
    }
    return DurableFileDoor::open_<Commit>(ctx, proc, dir, FileMode::owner_read_write_others_read)
        .and_then([&write](DurableFile<durable_state::Open, Commit> opened) noexcept {
            return ::foundation::linear::call_lent(write, std::move(opened));
        })
        .and_then([&ctx](DurableFile<durable_state::Written, Commit> written) noexcept {
            return DurableFileDoor::sync_(ctx, std::move(written));
        })
        .and_then([&ctx, proc, name](DurableFile<durable_state::Synced, Commit> synced) noexcept {
            return DurableFileDoor::commit_(ctx, proc, std::move(synced), name)
                .map([](DurableCommitted<Commit> committed) noexcept {
                    if constexpr (std::is_same_v<Commit, atomicity::Rename>) {
                        static_cast<void>(committed);
                        return ReplaceOutcome::written;
                    } else {
                        return committed;
                    }
                });
        });
}

// The result of a durable replace with the commit Commit from the placement
// of its steps.  The replace commit gives Unit, because it never keeps an
// entry, and the errno of its fault.
template <ReplaceCommit Commit>
[[nodiscard]] constexpr ReplaceResult<Commit>
replace_result_(::foundation::core::Result<ReplaceOutcome, DurableFault> placed) noexcept {
    if constexpr (std::is_same_v<Commit, atomicity::Rename>) {
        return std::move(placed)
            .map([](ReplaceOutcome) noexcept { return ::foundation::core::Unit{}; })
            .map_err([](DurableFault fault) noexcept { return fault.error; });
    } else {
        return placed;
    }
}

}  // namespace detail

// Puts bytes in place of the file name under dir with the commit Commit (the
// durable replace).  The link of the file falls back to its magic link
// beneath proc.  Not a mint: the door writes and renames files, and it gives
// no handle.
template <ReplaceCommit Commit, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDurableFileAt<Ctx, Commit, Rights> && CtxFitsDurableCommit<Ctx, Commit>
          && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::write, ::fixy::atom::syscall::SyscallId::fdatasync>
[[nodiscard]] inline ReplaceResult<Commit> replace_file_at(Ctx const& ctx, ProcRootRef proc, DirectoryRef<Rights> dir,
                                                           ::foundation::core::CText name,
                                                           ::foundation::core::View<std::byte const> bytes) noexcept {
    return detail::replace_result_<Commit>(detail::replace_file_steps_<Commit>(
        ctx, proc, dir, name, [&ctx, bytes](auto file) noexcept { return write_full(ctx, std::move(file), bytes); }));
}

// Puts the characters of text in place of the file name under dir with the
// commit Commit (the durable replace), as the replace of bytes does.
template <ReplaceCommit Commit, ::fixy::os::RightSet Rights, eff::IsCtx Ctx>
    requires CtxFitsDurableFileAt<Ctx, Commit, Rights> && CtxFitsDurableCommit<Ctx, Commit>
          && CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::write, ::fixy::atom::syscall::SyscallId::fdatasync>
[[nodiscard]] inline ReplaceResult<Commit> replace_file_at(Ctx const& ctx, ProcRootRef proc, DirectoryRef<Rights> dir,
                                                           ::foundation::core::CText name,
                                                           ::foundation::core::TextView text) noexcept {
    return detail::replace_result_<Commit>(detail::replace_file_steps_<Commit>(
        ctx, proc, dir, name, [&ctx, text](auto file) noexcept { return write_full(ctx, std::move(file), text); }));
}

// The directory part and the final name of an absolute path.  A door that
// takes the path of a file opens the root directory of parent, and then the
// door under that directory takes name.
struct FinalPath {
    AbsolutePath parent;
    ::foundation::os::PathText<kPathBytes> name{};
};

// The split of path (the final name).  A path whose final part is "." or ".."
// or that ends at its root names no file, and gives eisdir.  The parts of an
// absolute path hold no ".." part and no zero, so each part passes the checks
// again, and einval only states the result of a defect.  Complexity: linear in
// the size of the path.
[[nodiscard]] inline ::foundation::core::Result<FinalPath, ::foundation::os::Errno>
split_final_path(AbsolutePath const& path) noexcept {
    namespace core = ::foundation::core;
    using ::foundation::os::Errno;
    core::TextView const text = path.value().c_text().view();
    detail::FinalSplit const split = detail::split_final_name_(text);
    if (split.is_whole) return core::err(Errno::eisdir);
    ::foundation::os::PathText<kPathBytes> name{};
    CRUCIBLE_TRY(_, name.append(text.suffix_after(split.final_at)));
    CRUCIBLE_TRY(parent, sanitize_absolute_path(mint_tagged<tags::source::External>(split.parent))
                             .map_err([](PathTraversalError) noexcept { return Errno::einval; }));
    return FinalPath{.parent = std::move(parent), .name = name};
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
