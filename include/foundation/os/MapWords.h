#pragma once

// The argument words of a memory map of the doors: the protections, the
// flags of a map, the advice words of madvise, the words of process_madvise, the
// flag of mlock2, the flags of mremap, the record of fstatfs with the type of
// hugetlbfs, and the record of sysinfo.  The values are the values of
// <linux/mman.h>, <linux/fcntl.h>, <linux/uio.h>, <asm/statfs.h>,
// <linux/magic.h> and <linux/sysinfo.h> on x86_64 and on aarch64.  The door
// file src/foundation/os/Syscall.cpp holds a check of each value against its
// header.  A door that includes a header of the C library cannot include
// <linux/mman.h>, because some declarations of the two kinds of header
// conflict, so the doors take the values from here.
//
// This header is in the floor layer F0_os of utils/rule-table.txt.

#include <cstdint>

namespace foundation::os {

// No access, for a guard page.  PROT_NONE.
inline constexpr int kProtectNone = 0;

// Read access.  PROT_READ.
inline constexpr int kProtectRead = 0x1;

// Write access.  PROT_WRITE.
inline constexpr int kProtectWrite = 0x2;

// Execute access.  PROT_EXEC.
inline constexpr int kProtectExecute = 0x4;

// Read and write access.  PROT_READ | PROT_WRITE.
inline constexpr int kProtectReadWrite = kProtectRead | kProtectWrite;

// A map that each process of the mapped object sees, with its writes in the
// object.  MAP_SHARED.
inline constexpr int kMapShared = 0x01;

// A map whose writes stay in the process.  MAP_PRIVATE.
inline constexpr int kMapPrivate = 0x02;

// A map of memory with no file.  MAP_ANONYMOUS.
inline constexpr int kMapAnonymous = 0x20;

// A map whose pages the kernel locks in memory.  MAP_LOCKED.
inline constexpr int kMapLocked = 0x2000;

// A map that reserves no swap and counts toward no limit of committed
// memory, for a reservation of address space.  MAP_NORESERVE.
inline constexpr int kMapNoReserve = 0x4000;

// A map whose page tables the kernel fills at the map.  MAP_POPULATE.
inline constexpr int kMapPopulate = 0x8000;

// A map of huge pages.  MAP_HUGETLB.
inline constexpr int kMapHugeTlb = 0x40000;

// The size of each huge page of a map, 2 MiB.  MAP_HUGE_2MB.
inline constexpr int kMapHuge2Mb = 21 << 26;

// A map at the address of the first argument.  The kernel refuses it with
// EEXIST when a map holds a part of the range, so it replaces no map, as
// MAP_FIXED does.  MAP_FIXED_NOREPLACE.
inline constexpr int kMapFixedNoReplace = 0x100000;

// A map at the address of the first argument, which takes the place of each
// map that holds a part of the range.  MAP_FIXED.
inline constexpr int kMapFixed = 0x10;

// A private map of memory with no file.  MAP_PRIVATE | MAP_ANONYMOUS.
inline constexpr int kMapPrivateAnonymous = kMapPrivate | kMapAnonymous;

// The advice of madvise.  Each value is the value of the MADV_ macro of the
// same name.
inline constexpr int kAdviseRandom = 1;
inline constexpr int kAdviseSequential = 2;
inline constexpr int kAdviseWillNeed = 3;
inline constexpr int kAdviseDontNeed = 4;
inline constexpr int kAdviseFree = 8;
inline constexpr int kAdviseRemove = 9;
inline constexpr int kAdviseHugePage = 14;
inline constexpr int kAdviseNoHugePage = 15;
inline constexpr int kAdviseDontDump = 16;
inline constexpr int kAdviseWipeOnFork = 18;
inline constexpr int kAdviseCold = 20;
inline constexpr int kAdvisePopulateRead = 22;
inline constexpr int kAdvisePopulateWrite = 23;
inline constexpr int kAdviseDontNeedLocked = 24;
inline constexpr int kAdviseCollapse = 25;
inline constexpr int kAdviseGuardInstall = 102;

// The calling thread in place of a descriptor of a process, for the first
// argument of process_madvise.  PIDFD_SELF_THREAD.  Its value is the same in
// each release since Linux 6.15.  The value of PIDFD_SELF_THREAD_GROUP changed
// in 6.17, so no door passes it.
inline constexpr int kCallingThread = -10000;

// One range of process_madvise: struct iovec of <linux/uio.h>.
struct KernelRange final {
    std::uint64_t first = 0;
    std::uint64_t bytes = 0;
};

// The flag of mlock2 that locks each page of a range when it faults in, and
// not at the call.  MLOCK_ONFAULT.
inline constexpr unsigned kLockOnFault = 0x01;

// The flags of mremap: the kernel can move the map to a new address
// (MREMAP_MAYMOVE), and the new address is the fifth argument (MREMAP_FIXED).
// The old map stays with no page (MREMAP_DONTUNMAP).
inline constexpr unsigned kRemapMayMove = 0x01;
inline constexpr unsigned kRemapFixed = 0x02;
inline constexpr unsigned kRemapDontUnmap = 0x04;

// The record of fstatfs: struct statfs of <asm/statfs.h>, which is 15 words of
// 8 bytes on x86_64 and on aarch64, with the type of the file system in the
// first word (f_type).
inline constexpr unsigned kFileSystemRecordWords = 15;

// The record of statx: struct statx of <linux/stat.h>, which is 64 words of 4 bytes on each
// architecture.  The first word tells the facts that the record holds, and STATX_NLINK is the bit
// of the count of the links, which stands in the word 4.  The one includer of that header,
// src/fixy/os/Fd.cpp, holds the check of these words.
inline constexpr unsigned kFileRecordWords = 64;
inline constexpr unsigned kFileRecordLinksWord = 4;
inline constexpr std::uint32_t kFileRecordHasLinks = 0x04;

// The type of a file system in the word f_type.  Each enumerator is a word of
// <linux/magic.h>, and zfs is ZFS_SUPER_MAGIC of OpenZFS.  The word of ext4 is the
// word of ext2 and ext3 too.  A file system with no enumerator gives its own word.
enum class FileSystemType : std::uint64_t {
    hugetlbfs = 0x958458f6,
    tmpfs = 0x01021994,
    xfs = 0x58465342,
    ext4 = 0xef53,
    btrfs = 0x9123683e,
    f2fs = 0xf2f52010,
    overlay = 0x794c7630,
    zfs = 0x2fc12fc1,
    // The ones of the kernel itself: pipes, sockets, files with no entry such as an event
    // counter, terminals, and the files of /proc, of /sys and of the cgroups.
    pipes = 0x50495045,
    sockets = 0x534f434b,
    anonymous = 0x09041934,
    terminals = 0x1cd1,
    proc = 0x9fa0,
    sysfs = 0x62656572,
    cgroup2 = 0x63677270,
};

// The record of sysinfo: struct sysinfo of <linux/sysinfo.h>.  The memory and the
// swap of the host are counts of unit bytes.  The kernel compares one commit with
// their sum under vm.overcommit_memory=0.
struct KernelMemoryRecord {
    std::int64_t uptime = 0;
    std::uint64_t load_of_one_minute = 0;
    std::uint64_t load_of_five_minutes = 0;
    std::uint64_t load_of_fifteen_minutes = 0;
    std::uint64_t memory = 0;
    std::uint64_t free_memory = 0;
    std::uint64_t shared_memory = 0;
    std::uint64_t buffer_memory = 0;
    std::uint64_t swap = 0;
    std::uint64_t free_swap = 0;
    std::uint16_t processes = 0;
    std::uint16_t spare = 0;
    std::uint32_t spare_to_word = 0;
    std::uint64_t high_memory = 0;
    std::uint64_t free_high_memory = 0;
    std::uint32_t unit = 0;
    std::uint32_t spare_to_end = 0;
};

// The ioctl of /proc/self/pagemap that gives the runs of pages of a range in
// some categories (PAGEMAP_SCAN of <linux/fs.h>), and the category of a page
// that a huge page of the THP maps (PAGE_IS_HUGE).  The door of <linux/fs.h>,
// src/fixy/os/Fs.cpp, holds the check of these words and of the two records
// below.
inline constexpr unsigned long kPagemapScan = 0xC0606610;
inline constexpr std::uint64_t kPageIsHuge = std::uint64_t{1} << 6;

// One run of pages that the scan gives: its first byte, the byte after it,
// and its categories (struct page_region).
struct KernelPageRegion {
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t categories = 0;
};

// The argument of the scan (struct pm_scan_arg): the size of the record, the
// flags, the range, the address where the walk stopped, the array of runs and
// its count, a bound of pages, and the masks of the categories.
struct KernelPagemapScan {
    std::uint64_t size = 0;
    std::uint64_t flags = 0;
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t walk_end = 0;
    std::uint64_t vec = 0;
    std::uint64_t vec_len = 0;
    std::uint64_t max_pages = 0;
    std::uint64_t category_inverted = 0;
    std::uint64_t category_mask = 0;
    std::uint64_t category_anyof_mask = 0;
    std::uint64_t return_mask = 0;
};

}  // namespace foundation::os
