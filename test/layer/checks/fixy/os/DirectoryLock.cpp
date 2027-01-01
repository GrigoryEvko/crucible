// The compile-time checks of fixy/os/DirectoryLock.h.

#include <fixy/os/DirectoryLock.h>

#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/MapWords.h>

#include <type_traits>

namespace fixy::fs::detail::directory_lock_self_test {

namespace eff = ::foundation::effects;
using ::fixy::os::RightSet;
using ::foundation::os::FileSystemType;

// Each file system of a disk or of memory with an enumerator is local, but not
// hugetlbfs, which holds no store and which no probe ran on.  The ones of the
// kernel itself hold no store.
static_assert(is_local_file_system(FileSystemType::tmpfs) && is_local_file_system(FileSystemType::xfs)
              && is_local_file_system(FileSystemType::ext4) && is_local_file_system(FileSystemType::btrfs)
              && is_local_file_system(FileSystemType::f2fs) && is_local_file_system(FileSystemType::overlay)
              && is_local_file_system(FileSystemType::zfs));
static_assert(!is_local_file_system(FileSystemType::hugetlbfs) && !is_local_file_system(FileSystemType::proc)
              && !is_local_file_system(FileSystemType::sysfs) && !is_local_file_system(FileSystemType::cgroup2));

// The words of NFS, SMB, CIFS, Lustre, Ceph, 9p and FUSE, and a word that no
// file system has.
static_assert(!is_local_file_system(FileSystemType{0x6969}) && !is_local_file_system(FileSystemType{0xfe534d42})
              && !is_local_file_system(FileSystemType{0xff534d42}) && !is_local_file_system(FileSystemType{0x0bd00bd0})
              && !is_local_file_system(FileSystemType{0x00c36400}) && !is_local_file_system(FileSystemType{0x01021997})
              && !is_local_file_system(FileSystemType{0x65735546}) && !is_local_file_system(FileSystemType{0}));

// The mint opens a path and can wait on the disk, so its context admits IO and
// Block, and the borrow of the directory holds the lookup right.
static_assert(CtxFitsDirectoryLock<::fixy::TestRunnerCtx, RightSet::lookup>);
static_assert(CtxFitsDirectoryLock<::fixy::TestRunnerCtx, directory_rights>);
static_assert(!CtxFitsDirectoryLock<::fixy::TestRunnerCtx, RightSet::sync>);
static_assert(!CtxFitsDirectoryLock<::fixy::HotFgCtx, RightSet::lookup>);
static_assert(!CtxFitsDirectoryLock<int, RightSet::lookup>);

// The lock has one owner, and only the mint makes one.
static_assert(!std::is_copy_constructible_v<DirectoryLock> && !std::is_copy_assignable_v<DirectoryLock>);
static_assert(std::is_nothrow_move_constructible_v<DirectoryLock> && !std::is_move_assignable_v<DirectoryLock>);
static_assert(!std::is_default_constructible_v<DirectoryLock>);

}  // namespace fixy::fs::detail::directory_lock_self_test
