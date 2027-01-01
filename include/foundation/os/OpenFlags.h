#pragma once

// The argument words of an open of the doors: the flags of a call of the *at
// family, the access mode and the flags of an open, the flags of a status read
// through a descriptor, the type bits of a status, the argument and the
// resolve flags of openat2, and the flags and the seals of a memory file.
//
// The values are the values of <linux/fcntl.h>, <linux/openat2.h> and
// <linux/memfd.h> on x86_64 and aarch64.  The values of O_DIRECTORY,
// O_NOFOLLOW and O_DIRECT are
// different on the two architectures.  The door file
// src/foundation/os/Syscall.cpp compares each value and the layout of
// OpenHow with those headers.  A door that includes a header of the C library
// cannot include <linux/fcntl.h> too, because <fcntl.h> declares the same
// structs, so the doors take the values from here.  <linux/stat.h> hides the
// type bits from a file that reads a header of the C library, so
// test_os_file_type compares them with <sys/stat.h>.
//
// This header is in the floor layer F0_os of utils/rule-table.txt.

#include <foundation/ByteSeal.h>

#include <cstdint>

namespace foundation::os {

// The current directory of the process (AT_FDCWD) has no constant here.  Only
// src/foundation/os/ProcessPath.cpp names it, and each of its calls gives an
// absolute path (foundation/os/ProcessPath.h).

// The operation of flock on an open file.  Each lock has LOCK_NB, so no call
// waits for another owner.
enum class LockOperation : int {
    // LOCK_EX | LOCK_NB: the one owner, or EWOULDBLOCK at once.
    exclusive_at_once = 6,
    // LOCK_UN.
    unlock = 8,
};

// A status read of the *at family reads a symbolic link itself, and does not
// follow it (AT_SYMLINK_NOFOLLOW).
inline constexpr int kAtSymlinkNoFollow = 0x100;

// A linkat follows a symbolic link at its source path, so a magic link of
// /proc/self/fd names the file of the descriptor (AT_SYMLINK_FOLLOW).
inline constexpr int kAtSymlinkFollow = 0x400;

// An unlinkat removes an empty directory, and no entry of another kind
// (AT_REMOVEDIR).  A directory that holds an entry gives ENOTEMPTY.
inline constexpr int kAtRemoveDirectory = 0x200;

// A status read with an empty path reads the file of the descriptor itself
// (AT_EMPTY_PATH).
inline constexpr int kAtEmptyPath = 0x1000;

// A status read gives what the host knows of the file, and it asks no server
// of a network file system (AT_STATX_DONT_SYNC).
inline constexpr int kAtStatusNoSync = 0x4000;

// The bits of the mode of a file that hold its type (S_IFMT), and the types
// with their bits (S_IFIFO, S_IFCHR, S_IFDIR, S_IFBLK, S_IFREG, S_IFLNK and
// S_IFSOCK).
inline constexpr std::uint32_t kFileTypeMask = 0170000;
enum class FileType : std::uint32_t {
    fifo = 0010000,
    character_device = 0020000,
    directory = 0040000,
    block_device = 0060000,
    regular = 0100000,
    symbolic_link = 0120000,
    socket = 0140000,
};

// An open for reading only (O_RDONLY).
inline constexpr int kOpenReadOnly = 0;

// An open for writing only (O_WRONLY).
inline constexpr int kOpenWriteOnly = 01;

// An open for reading and writing (O_RDWR).
inline constexpr int kOpenReadWrite = 02;

// The open makes a regular file when the path names no file (O_CREAT).  The
// kernel then reads the permission bits of the new file from the mode word.
inline constexpr int kOpenCreate = 0100;

// With kOpenCreate, the open fails with EEXIST when the path names an entry,
// also a symbolic link (O_EXCL).  So the file of a successful open is a new
// file that no other open of the same path made.
inline constexpr int kOpenExclusive = 0200;

// The descriptor of a process names one thread and the table of that thread, and not
// the first thread of a process (PIDFD_THREAD).  The word is the one of O_EXCL.  A
// kernel before 6.9 gives einval.
inline constexpr int kProcessIsOneThread = 0200;

// The open of a terminal does not make it the controlling terminal of the
// process (O_NOCTTY).
inline constexpr int kOpenNoControllingTerminal = 0400;

// The open cuts a regular file that it opens for writing to a length of zero
// (O_TRUNC).
inline constexpr int kOpenTruncate = 01000;

// Each write puts its bytes at the end of the file (O_APPEND).
inline constexpr int kOpenAppend = 02000;

// No open, read or write of the descriptor waits (O_NONBLOCK).  An open of a
// FIFO for a write gives enxio when it has no reader.
inline constexpr int kOpenNonBlock = 04000;

// Each write returns when its data is on stable storage, with the metadata
// that a read of the data needs (O_DSYNC).
inline constexpr int kOpenDataSync = 010000;

// Each write returns when its data and all its metadata are on stable storage
// (O_SYNC).
inline constexpr int kOpenFullSync = 04010000;

// The descriptor closes when a thread of the process starts a program
// (O_CLOEXEC), so no started program gets it.
inline constexpr int kOpenCloseOnExec = 02000000;

// The open gives a descriptor that names the entry and reads no data of it
// (O_PATH).  A call of the *at family reads such a descriptor of a directory
// as its directory.  With O_NOFOLLOW, a symbolic link at the last part of the
// path opens as itself.
inline constexpr int kOpenPath = 010000000;

// The open fails with ENOTDIR when the path names no directory (O_DIRECTORY).
// The open fails with ELOOP when the last part of the path is a symbolic link
// (O_NOFOLLOW).  The reads and the writes move the data between the device
// and the buffer of the caller, with no page cache (O_DIRECT).
#if defined(__x86_64__)
inline constexpr int kOpenDirectory = 0200000;
inline constexpr int kOpenNoFollow = 0400000;
inline constexpr int kOpenDirect = 040000;
#elif defined(__aarch64__)
inline constexpr int kOpenDirectory = 040000;
inline constexpr int kOpenNoFollow = 0100000;
inline constexpr int kOpenDirect = 0200000;
#else
#error "foundation/os/OpenFlags.h gives the flags of x86_64 and aarch64 only.  Add the values of the new architecture."
#endif

// The open makes a regular file with no name in the directory of the path
// (O_TMPFILE).  The word holds the bit of the anonymous file and the bit of
// O_DIRECTORY, so a kernel with no O_TMPFILE refuses the open of a
// directory.  The kernel reads the permission bits of the new file from the
// mode word, and the file goes away at its last close.
inline constexpr int kOpenTemporary = 020000000 | kOpenDirectory;

// The resolve flags of openat2.  An open with kResolveBeneath fails with
// EXDEV when a part of the path names an entry outside the directory of the
// descriptor: an absolute path, a ".." part that climbs above the directory,
// or a symbolic link whose target is outside it (RESOLVE_BENEATH).  An open
// with kResolveNoMagicLinks fails with ELOOP at a magic link of procfs, such
// as /proc/self/root (RESOLVE_NO_MAGICLINKS).
inline constexpr std::uint64_t kResolveNoMagicLinks = 0x02;
inline constexpr std::uint64_t kResolveBeneath = 0x08;

// The open of openat2 gives EFTYPE when the path names no regular file: a
// directory, a device, a FIFO, a socket, or a symbolic link at the last part
// of an open with kOpenNoFollow (OPENAT2_REGULAR).  The kernel refuses in the
// open, so the open of a FIFO with no peer does not wait.  The bit is above
// the 32 bits of an int, so only openat2 takes it.  The kernel refuses it
// with EINVAL beside kOpenTemporary or kOpenPath, and a kernel before 7.2
// refuses it with EINVAL in each open.
inline constexpr std::uint64_t kOpenat2Regular = std::uint64_t{1} << 32U;

// The door of the word with kOpenat2Regular: foundation/os/File.h defines it,
// and only regular_only_word there, which takes the proof of the row
// open_regular_only, reaches the word.
class RegularOnlyDoor;

// The flags word of openat2: the flags of an open of the int of open(2) in
// the low 32 bits, and the bits that only openat2 takes above them.  The
// flags of an int are not negative, so the word keeps each bit of them.
class OpenHowFlags final {
public:
    // The word of the flags of an int.
    explicit constexpr OpenHowFlags(int flags) noexcept : open_bits_{__builtin_bit_cast(std::uint32_t, flags)} {}

    // The flags of the int, without the bits of openat2.
    [[nodiscard]] constexpr int open_flags() const noexcept { return __builtin_bit_cast(int, open_bits_); }

    // True when the word holds kOpenat2Regular.
    [[nodiscard]] constexpr bool is_regular_only() const noexcept { return (openat2_bits_ & kRegularBit) != 0U; }

    // The word, for the flags of OpenHow.
    [[nodiscard]] constexpr std::uint64_t raw() const noexcept {
        return (std::uint64_t{openat2_bits_} << 32U) | std::uint64_t{open_bits_};
    }

private:
    friend class RegularOnlyDoor;

    // The bit of kOpenat2Regular in the high half of the word.
    static constexpr std::uint32_t kRegularBit = 1U;

    constexpr OpenHowFlags(std::uint32_t open_bits, std::uint32_t openat2_bits) noexcept
        : open_bits_{open_bits}, openat2_bits_{openat2_bits} {}

    // The word with kOpenat2Regular.  A kernel before 7.2 refuses the bit, so
    // only the door with the proof of the row reaches it.
    [[nodiscard]] constexpr OpenHowFlags with_regular_only_() const noexcept {
        return OpenHowFlags{open_bits_, openat2_bits_ | kRegularBit};
    }

    // The low half: the bits of the int of open(2).
    std::uint32_t open_bits_ = 0;
    // The high half: the bits that only openat2 takes.
    std::uint32_t openat2_bits_ = 0;
    // The seal refuses each byte route, such as std::bit_cast, so no bytes
    // make a word with kOpenat2Regular and skip the proof of the row.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The argument of openat2 (struct open_how of <linux/openat2.h>): the open
// flags, the permission bits of a new file, and the resolve flags.  The
// kernel refuses permission bits with EINVAL when the flags hold neither
// kOpenCreate nor kOpenTemporary.
struct OpenHow {
    std::uint64_t flags = 0;
    std::uint64_t mode = 0;
    std::uint64_t resolve = 0;
};

// The flags of memfd_create.  The descriptor closes when a thread of the
// process starts a program (MFD_CLOEXEC).  The file takes seals
// (MFD_ALLOW_SEALING).  No program of the file can start, and no change of
// its mode can make it start (MFD_NOEXEC_SEAL).
inline constexpr unsigned int kMemoryFileCloseOnExec = 0x1;
inline constexpr unsigned int kMemoryFileAllowSeals = 0x2;
inline constexpr unsigned int kMemoryFileNoExecSeal = 0x8;

// The command of fcntl that gives a second number to the open file of a
// descriptor, at or above its argument.  The second number closes when a
// thread of the process starts a program (F_DUPFD_CLOEXEC).
inline constexpr int kFcntlDuplicateCloseOnExec = 1030;

// The commands of fcntl that add seals to a memory file (F_ADD_SEALS) and
// read its seals (F_GET_SEALS), and the seals.  The file takes no later seal
// (F_SEAL_SEAL), its size does not decrease (F_SEAL_SHRINK) or increase
// (F_SEAL_GROW), and no write changes a byte of it (F_SEAL_WRITE).
// F_SEAL_FUTURE_WRITE refuses only each later writable map and write, and an
// earlier writable map keeps its writes.  F_GET_SEALS gives einval for a
// file that takes no seal.
inline constexpr int kFcntlAddSeals = 1033;
inline constexpr int kFcntlGetSeals = 1034;
inline constexpr unsigned int kSealSeal = 0x1;
inline constexpr unsigned int kSealShrink = 0x2;
inline constexpr unsigned int kSealGrow = 0x4;
inline constexpr unsigned int kSealWrite = 0x8;
inline constexpr unsigned int kSealFutureWrite = 0x10;

}  // namespace foundation::os
