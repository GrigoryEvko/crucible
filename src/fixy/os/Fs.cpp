// The file door of fixy (fixy/os/Fs.h): the syncs, the renames, the reads
// and the writes of a whole buffer, the read at an offset, the read and the
// change of the size of a file, the opens, the removes, the new
// directories and the status reads under a directory, the removal of a tree
// under a directory, the status read of the pid namespace of the process, and
// the sealed memory.  A call that a signal interrupts runs again.  It issues the
// raw primitive of foundation/os/Syscall.h, and each call takes the grant key
// of its call (fixy/os/GrantKey.h) from its caller.  It is the one includer of
// <asm/stat.h>, for the struct of fstat, and of <linux/fs.h>, for the flag of
// renameat2.  It includes no header of the C library, because some
// declarations of the two kinds of header conflict.  In a build with
// ThreadSanitizer, the primitive gives each read and each write to the
// function of the C library (the sanitizers of foundation/os/Syscall.h).

#include <fixy/os/Fs.h>

#include <fixy/os/GrantKey.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Region.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/File.h>
#include <foundation/os/FlagAdmitted.h>
#include <foundation/os/KernelFloor.h>
#include <foundation/os/MapWords.h>
#include <foundation/os/OpenFlags.h>
#include <foundation/os/PipeSignal.h>
#include <foundation/os/ProcessPath.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/Syscall.h>

#include <asm/stat.h>
#include <linux/fs.h>

#include <cstddef>
#include <cstdint>
#include <utility>

// The words of the census of the page source door (foundation/os/MapWords.h)
// are the words of <linux/fs.h>, whose one door is this file.
static_assert(::foundation::os::kPagemapScan == PAGEMAP_SCAN, "kPagemapScan is not PAGEMAP_SCAN of <linux/fs.h>");
static_assert(::foundation::os::kPageIsHuge == PAGE_IS_HUGE, "kPageIsHuge is not PAGE_IS_HUGE of <linux/fs.h>");
static_assert(sizeof(::foundation::os::KernelPageRegion) == sizeof(::page_region),
              "KernelPageRegion is not the size of struct page_region");
static_assert(offsetof(::foundation::os::KernelPageRegion, categories) == offsetof(::page_region, categories),
              "KernelPageRegion::categories is not at the place of categories of struct page_region");
static_assert(sizeof(::foundation::os::KernelPagemapScan) == sizeof(::pm_scan_arg),
              "KernelPagemapScan is not the size of struct pm_scan_arg");
static_assert(offsetof(::foundation::os::KernelPagemapScan, vec) == offsetof(::pm_scan_arg, vec),
              "KernelPagemapScan::vec is not at the place of vec of struct pm_scan_arg");
static_assert(offsetof(::foundation::os::KernelPagemapScan, return_mask) == offsetof(::pm_scan_arg, return_mask),
              "KernelPagemapScan::return_mask is not at the place of return_mask of struct pm_scan_arg");

namespace fixy::fs::detail {

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace sc = ::fixy::atom::syscall;

using UnitResult = core::Result<core::Unit, os::Errno>;

// The end of a number that a door of this file opened: the close.
struct CloseNumber final {
    static void end_(int descriptor) noexcept { close_descriptor_(descriptor); }
};

// A number that a door of this file opened, which closes at the end of its
// scope (the core of an owner of a number of fixy/os/Handle.h).  So no path of
// a door closes a number by hand.
using ScopedNumber = ::fixy::os::detail::OwnedNumber<CloseNumber>;

// The bytes of one read of read_all_into_.
constexpr std::size_t kChunkBytes = 4096;

// The error of a read whose text refused the bytes: efbig past the maximum of
// the text, and enomem when the host gave no storage for its growth.
[[nodiscard]] constexpr os::Errno errno_of_refusal_(core::GrowRefusal refusal) noexcept {
    return refusal == core::GrowRefusal::full ? os::Errno::efbig : os::Errno::enomem;
}

}  // namespace

UnitResult sync_data_(SyncDataKey key, os::OpenNumber number) noexcept {
    int const descriptor = number.raw();
    auto const call = ::fixy::granted_call(key);
    return os::unit_of(os::result_of_restarted([call, descriptor] { return os::raw_syscall(call, descriptor); }));
}

UnitResult sync_all_(SyncAllKey key, os::OpenNumber number) noexcept {
    int const descriptor = number.raw();
    auto const call = ::fixy::granted_call(key);
    return os::unit_of(os::result_of_restarted([call, descriptor] { return os::raw_syscall(call, descriptor); }));
}

namespace {

// Renames FROM under FROM_DIRECTORY to TO under TO_DIRECTORY, and replaces a
// file at the target (renameat).
[[nodiscard]] UnitResult rename_replacing_entry(::fixy::GrantKey<sc::SyscallId::renameat> key, int from_directory,
                                                char const* from, int to_directory, char const* to) noexcept {
    auto const call = ::fixy::granted_call(key);
    return os::unit_of(os::result_of_restarted([call, from_directory, from, to_directory, to] {
        return os::raw_syscall(call, from_directory, from, to_directory, to);
    }));
}

// What renameat2 does with an entry at the target.
enum class RenameFlag : std::uint32_t {
    // The call gives eexist and changes nothing.
    no_replace = RENAME_NOREPLACE,
    // The two entries change their names in one step.  A target with no entry
    // gives enoent.
    exchange = RENAME_EXCHANGE,
};

// The rename above with the flag FLAG (renameat2).
[[nodiscard]] UnitResult rename_with_flag_entry(::fixy::GrantKey<sc::SyscallId::renameat2> key, RenameFlag flag,
                                                int from_directory, char const* from, int to_directory,
                                                char const* to) noexcept {
    auto const call = ::fixy::granted_call(key);
    return os::unit_of(os::result_of_restarted([call, flag, from_directory, from, to_directory, to] {
        return os::raw_syscall(call, from_directory, from, to_directory, to, std::to_underlying(flag));
    }));
}

// Removes the entry NAME of DIRECTORY, which is no directory.
[[nodiscard]] UnitResult unlink_entry(::fixy::GrantKey<sc::SyscallId::unlinkat> key, int directory,
                                      char const* name) noexcept {
    auto const call = ::fixy::granted_call(key);
    return os::unit_of(
        os::result_of_restarted([call, directory, name] { return os::raw_syscall(call, directory, name, 0); }));
}

// Makes the directory NAME of DIRECTORY with the permission bits MODE.
[[nodiscard]] UnitResult make_directory_entry(::fixy::GrantKey<sc::SyscallId::mkdirat> key, int directory,
                                              char const* name, std::uint32_t mode) noexcept {
    auto const call = ::fixy::granted_call(key);
    return os::unit_of(os::result_of_restarted(
        [call, directory, name, mode] { return os::raw_syscall(call, directory, name, mode); }));
}

// The open flags of a directory part (the final name of fixy/os/Fs.h).  The
// descriptor of O_PATH is the directory of a call of the *at family, and the
// open reads no data of the directory.
constexpr os::OpenHowFlags kDirectoryPartFlags{os::kOpenPath | os::kOpenDirectory | os::kOpenCloseOnExec};

// Gives ACT(PARENT, NAME), where PARENT is the descriptor of the directory
// PART beneath DIRECTORY.  The door closes PARENT after ACT.
template <class T, class Act>
[[nodiscard]] core::Result<T, os::Errno> act_in_part(BeneathOpenKey key, int directory, char const* part,
                                                     char const* name, Act const& act) noexcept {
    return open_beneath_(key, directory, part, kDirectoryPartFlags, 0).and_then([&](int parent) noexcept {
        ScopedNumber const held{CloseNumber{}, parent};
        return act(parent, name);
    });
}

// Gives ACT(PARENT, NAME) for the split of PATH beneath DIRECTORY (the final
// name of fixy/os/Fs.h): PARENT is the descriptor of the directory part, or
// DIRECTORY for a path with no directory part, and NAME is the final name.
// The final name is the rest of PATH after its directory part, so it keeps
// the zero of PATH.  Complexity: linear in the size of the path, and one
// open and one close for a path with a directory part.
template <class T, class Act>
[[nodiscard]] core::Result<T, os::Errno> act_on_final_name(BeneathOpenKey key, int directory, core::CText path,
                                                           Act const& act) noexcept {
    FinalSplit const split = split_final_name_(path.view());
    char const* const text = core::detail::c_text_first_(path);
    if (split.is_whole) return act_in_part<T>(key, directory, text, ".", act);
    char const* const name = text + split.final_at;
    if (split.parent.size() == 0) return act(directory, name);
    os::PathText<::fixy::kPathBytes> part{};
    if (part.append(split.parent).is_err()) return core::err(os::Errno::enametoolong);
    return act_in_part<T>(key, directory, core::detail::c_text_first_(part.c_text()), name, act);
}

// Renames FROM to TO, the two beneath DIRECTORY, with
// RENAME(FROM_PARENT, FROM_NAME, TO_PARENT, TO_NAME).  Two paths whose
// directory parts are the same text take one open of that directory, so the
// rename stays in one directory.
template <class Rename>
[[nodiscard]] UnitResult rename_beneath(BeneathOpenKey key, int directory, core::CText from, core::CText to,
                                        Rename const& rename) noexcept {
    FinalSplit const from_split = split_final_name_(from.view());
    FinalSplit const to_split = split_final_name_(to.view());
    bool const is_one_part = !from_split.is_whole && !to_split.is_whole && from_split.parent == to_split.parent;
    if (is_one_part) {
        char const* const to_name = core::detail::c_text_first_(to) + to_split.final_at;
        return act_on_final_name<core::Unit>(key, directory, from,
                                             [to_name, &rename](int parent, char const* from_name) {
                                                 return rename(parent, from_name, parent, to_name);
                                             });
    }
    return act_on_final_name<core::Unit>(
        key, directory, from, [key, directory, to, &rename](int from_parent, char const* from_name) {
            return act_on_final_name<core::Unit>(key, directory, to,
                                                 [from_parent, from_name, &rename](int to_parent, char const* to_name) {
                                                     return rename(from_parent, from_name, to_parent, to_name);
                                                 });
        });
}

}  // namespace

UnitResult rename_replacing_beneath_(RenameKeys keys, int directory, core::CText from, core::CText to) noexcept {
    auto const rename_key = keys.key<sc::SyscallId::renameat>();
    return rename_beneath(keys.key<sc::SyscallId::openat2>(), directory, from, to,
                          [rename_key](int from_parent, char const* from_name, int to_parent, char const* to_name) {
                              return rename_replacing_entry(rename_key, from_parent, from_name, to_parent, to_name);
                          });
}

namespace {

// The rename of FROM to TO beneath DIRECTORY with the flag FLAG.
[[nodiscard]] UnitResult rename_with_flag_beneath(RenameFlagKeys keys, RenameFlag flag, int directory, core::CText from,
                                                  core::CText to) noexcept {
    auto const rename_key = keys.key<sc::SyscallId::renameat2>();
    return rename_beneath(
        keys.key<sc::SyscallId::openat2>(), directory, from, to,
        [rename_key, flag](int from_parent, char const* from_name, int to_parent, char const* to_name) {
            return rename_with_flag_entry(rename_key, flag, from_parent, from_name, to_parent, to_name);
        });
}

}  // namespace

UnitResult rename_no_replace_beneath_(RenameFlagKeys keys, int directory, core::CText from, core::CText to) noexcept {
    return rename_with_flag_beneath(keys, RenameFlag::no_replace, directory, from, to);
}

UnitResult exchange_names_beneath_(RenameFlagKeys keys, int directory, core::CText first, core::CText second) noexcept {
    return rename_with_flag_beneath(keys, RenameFlag::exchange, directory, first, second);
}

UnitResult link_beneath_(LinkKeys keys, os::OpenNumber number, int directory, os::EntryName name) noexcept {
    int const descriptor = number.raw();
    char const* const entry = core::detail::c_text_first_(name.c_text());
    auto const call = ::fixy::granted_call(keys.key);
    UnitResult const linked = os::unit_of(os::result_of_restarted([call, descriptor, directory, entry] {
        return os::raw_syscall(call, descriptor, "", directory, entry, os::kAtEmptyPath);
    }));
    if (!linked.is_err_and([](os::Errno const& error) noexcept { return error == os::Errno::enoent; })) {
        return linked;
    }
    // The borrow of the proc root gives ebadf when its ProcRoot ended.
    CRUCIBLE_TRY(proc, ::fixy::os::detail::HandleDoor::number_of(keys.proc.directory()));
    return os::OpenNumber::admit(directory).and_then([&keys, proc, number, name](os::OpenNumber at) noexcept {
        return os::link_through_proc(keys.io, keys.block, proc, number, at, name);
    });
}

core::Result<int, os::Errno> open_beneath_(BeneathOpenKey key, int directory, char const* path, os::OpenHowFlags flags,
                                           std::uint32_t mode) noexcept {
    // The kernel reads the mode only for an open that makes a file.
    int const open_flags = flags.open_flags();
    bool const makes_file =
        (open_flags & os::kOpenCreate) != 0 || (open_flags & os::kOpenTemporary) == os::kOpenTemporary;
    os::OpenHow const how{
        .flags = flags.raw(),
        .mode = makes_file ? mode : 0U,
        .resolve = os::kResolveBeneath | os::kResolveNoMagicLinks,
    };
    auto const call = ::fixy::granted_call(key);
    return open_beneath_steps_([call, directory, path, &how] {
        return os::result_of(os::raw_syscall(call, directory, path, static_cast<void const*>(&how), sizeof how));
    });
}

// The release comes from the start-up check, which runs before each
// constructor with no priority.  So each open of a file after the start of
// the program reads the release of the running kernel.
core::Result<OpenedDescriptor<OpenedType::regular_file>, os::Errno>
open_regular_beneath_(RegularOpenKeys keys, int directory, char const* path, int flags, std::uint32_t mode) noexcept {
    os::OpenHowFlags const word{flags};
    BeneathOpenKey const open_key = keys.key<sc::SyscallId::openat2>();
    auto const give = [](OpenedDescriptor<OpenedType::regular_file> opened) noexcept { return opened; };
    return os::mint_flag_admitted<os::KernelFlag::open_regular_only>(os::running_kernel())
        .match(
            [open_key, directory, path, word, mode,
             give](os::FlagAdmitted<os::KernelFlag::open_regular_only> regular) noexcept {
                return OpenedDescriptorDoor::admit_regular_by_open(
                    open_beneath_(open_key, directory, path, os::regular_only_word(word, regular), mode), give);
            },
            [&keys, open_key, directory, path, word, mode, give]() noexcept {
                return OpenedDescriptorDoor::admit<OpenedType::regular_file>(
                    keys.key<sc::SyscallId::statx>(), open_beneath_(open_key, directory, path, word, mode), give);
            });
}

core::Result<int, os::Errno> open_verity_beneath_(BeneathOpenKey key, int directory, char const* path) noexcept {
    os::OpenHowFlags const word{os::kOpenReadOnly | os::kOpenNoFollow | os::kOpenCloseOnExec};
    os::OpenHowFlags const asked =
        os::mint_flag_admitted<os::KernelFlag::open_regular_only>(os::running_kernel())
            .match(
                [word](os::FlagAdmitted<os::KernelFlag::open_regular_only> regular) noexcept {
                    return os::regular_only_word(word, regular);
                },
                [word]() noexcept { return word; });
    return open_beneath_(key, directory, path, asked, 0);
}

UnitResult unlink_beneath_(UnlinkKeys keys, int directory, core::CText path) noexcept {
    auto const unlink_key = keys.key<sc::SyscallId::unlinkat>();
    return act_on_final_name<core::Unit>(
        keys.key<sc::SyscallId::openat2>(), directory, path,
        [unlink_key](int parent, char const* name) { return unlink_entry(unlink_key, parent, name); });
}

UnitResult make_directory_beneath_(MakeDirectoryKeys keys, int directory, core::CText path,
                                   std::uint32_t mode) noexcept {
    auto const make_key = keys.key<sc::SyscallId::mkdirat>();
    return act_on_final_name<core::Unit>(
        keys.key<sc::SyscallId::openat2>(), directory, path,
        [make_key, mode](int parent, char const* name) { return make_directory_entry(make_key, parent, name, mode); });
}

namespace {

// The flags of the open of a part of a made root before its last part: a
// descriptor of O_PATH, the directory of the next make and of the next open.
// The open reads no data of the part, so it needs only the search right.
constexpr os::OpenHowFlags kMadePartFlags{os::kOpenPath | os::kOpenDirectory | os::kOpenNoFollow
                                          | os::kOpenCloseOnExec};

// The flags of the open of a made root, and of the parent of a part that the
// make made: a read, so the descriptor takes an fsync.
constexpr os::OpenHowFlags kMadeRootFlags{os::kOpenReadOnly | os::kOpenDirectory | os::kOpenNoFollow
                                          | os::kOpenCloseOnExec};

}  // namespace

// The walk holds the number of the parent of each part, and the move of the
// number of the next part ends the number before it.  An existing part gives
// eexist at its make, and the walk opens it.
core::Result<os::OpenNumber, os::Errno> make_root_beneath_(MadeRootKeys keys, os::OpenNumber top, core::TextView root,
                                                           std::uint32_t mode) noexcept {
    namespace traversal = ::fixy::sanitize::path_traversal;
    ScopedNumber parent{CloseNumber{}, top.raw()};
    auto const open_key = keys.key<sc::SyscallId::openat2>();
    auto const status_key = keys.key<sc::SyscallId::fstat>();
    CRUCIBLE_TRY(_, refuse_failed_sync_above_(keys, top));
    for (traversal::PathPart next = traversal::next_part_(root); next.part.size() != 0;) {
        os::PathText<kPathBytes> part{};
        CRUCIBLE_TRY(_, part.append(next.part));
        char const* const name = core::detail::c_text_first_(part.c_text());
        CRUCIBLE_TRY(directory, os::OpenNumber::admit(parent.number()));
        UnitResult const made = make_directory_entry(keys.key<sc::SyscallId::mkdirat>(), parent.number(), name, mode);
        if (made.is_err_and([](os::Errno const& error) noexcept { return error != os::Errno::eexist; })) {
            return core::err(made.err().value_or(os::Errno::eio));
        }
        if (made.is_ok()) {
            UnitResult const synced =
                open_beneath_(open_key, parent.number(), ".", kMadeRootFlags, 0).and_then([&keys](int opened) noexcept {
                    ScopedNumber const readable{CloseNumber{}, opened};
                    return os::OpenNumber::admit(readable.number()).and_then([&keys](os::OpenNumber number) noexcept {
                        return sync_all_(keys.key<sc::SyscallId::fsync>(), number);
                    });
                });
            if (synced.is_err()) {
                remember_failed_sync_(status_key, directory);
                return core::err(synced.err().value_or(os::Errno::eio));
            }
        } else if (has_failed_sync_(status_key, directory)) {
            return core::err(os::Errno::eio);
        }
        next = traversal::next_part_(next.rest);
        os::OpenHowFlags const flags = next.part.size() == 0 ? kMadeRootFlags : kMadePartFlags;
        CRUCIBLE_TRY(opened, open_beneath_(open_key, parent.number(), name, flags, 0));
        parent = ScopedNumber{CloseNumber{}, opened};
    }
    return os::OpenNumber::admit(parent.release());
}

core::Result<bool, os::Errno> has_entry_beneath_(BeneathOpenKey key, int directory, core::CText path) noexcept {
    constexpr os::OpenHowFlags kEntryFlags{os::kOpenPath | os::kOpenNoFollow | os::kOpenCloseOnExec};
    return open_beneath_(key, directory, core::detail::c_text_first_(path), kEntryFlags, 0)
        .match(
            [](int entry) -> core::Result<bool, os::Errno> {
                ScopedNumber const held{CloseNumber{}, entry};
                return true;
            },
            [](os::Errno error) -> core::Result<bool, os::Errno> {
                if (error == os::Errno::enoent) return false;
                return core::err(error);
            });
}

namespace {

// The open flags of a directory of the walk of a tree removal (the tree
// removal of fixy/os/Fs.h): a read lists its entries, O_DIRECTORY refuses an
// entry of another kind, and O_NOFOLLOW refuses a symbolic link.
constexpr os::OpenHowFlags kTreeLevelFlags{os::kOpenReadOnly | os::kOpenDirectory | os::kOpenNoFollow
                                           | os::kOpenCloseOnExec};

// Removes the empty directory NAME of DIRECTORY.
[[nodiscard]] UnitResult remove_directory_entry(::fixy::GrantKey<sc::SyscallId::unlinkat> key, int directory,
                                                char const* name) noexcept {
    auto const call = ::fixy::granted_call(key);
    return os::unit_of(os::result_of_restarted(
        [call, directory, name] { return os::raw_syscall(call, directory, name, os::kAtRemoveDirectory); }));
}

// The descriptor of a new open of the directory LEVEL, which lists the
// entries of LEVEL from the first one.
[[nodiscard]] core::Result<int, os::Errno> open_again(BeneathOpenKey key, int level) noexcept {
    return open_beneath_(key, level, ".", kTreeLevelFlags, 0);
}

// The end of a step or of a pass of the walk.
enum class WalkEnd : std::uint8_t {
    // The entry went, or the pass read to the end of the listing.
    removed,
    // A directory that holds an entry opened beneath the directory of the walk.
    opened,
    // A removal, a listing or an open failed.
    failed,
};

// A step or a pass of the walk: its end, the descriptor of the directory that
// it opened, and the error of a failure.  The plain record keeps the walk free
// of a sum in a sum, which the visitor of the listing inlines.
struct WalkStep {
    WalkEnd end = WalkEnd::removed;
    ScopedNumber below{};
    os::Errno error = os::Errno::eio;
};

// The step of the walk at the entry NAME of the directory LEVEL, which a
// listing gave.  The step removes a file or a link, or an empty directory.
// For a directory that holds an entry, it opens that directory beneath LEVEL.
// An entry that is gone at its removal counts as removed.
[[nodiscard]] WalkStep remove_or_open(UnlinkKeys keys, int level, char const* name) noexcept {
    // The error number zero is no error, so it stands for a call that took the
    // entry.
    constexpr os::Errno kTaken{};
    auto const unlink_key = keys.key<sc::SyscallId::unlinkat>();
    os::Errno const unlinked = unlink_entry(unlink_key, level, name).err().value_or(kTaken);
    if (unlinked == kTaken || unlinked == os::Errno::enoent) return WalkStep{};
    if (unlinked != os::Errno::eisdir) return WalkStep{.end = WalkEnd::failed, .error = unlinked};
    os::Errno const held = remove_directory_entry(unlink_key, level, name).err().value_or(kTaken);
    if (held == kTaken || held == os::Errno::enoent) return WalkStep{};
    if (held != os::Errno::enotempty && held != os::Errno::eexist) {
        return WalkStep{.end = WalkEnd::failed, .error = held};
    }
    WalkStep step{.end = WalkEnd::failed};
    open_beneath_(keys.key<sc::SyscallId::openat2>(), level, name, kTreeLevelFlags, 0)
        .match(
            [&step](int descriptor) noexcept {
                step.end = WalkEnd::opened;
                step.below = ScopedNumber{CloseNumber{}, descriptor};
            },
            [&step](os::Errno error) noexcept { step.error = error; });
    return step;
}

// One pass of the walk over the entries of LEVEL, from the offset of its
// descriptor.  The pass takes the step of remove_or_open at each entry, and it
// stops at the first step that opens a directory or fails.  It gives that step,
// or a removed step when it reads to the end.
[[nodiscard]] WalkStep clear_pass(UnlinkKeys keys, int level) noexcept {
    WalkStep step{};
    auto visit = [keys, level, &step](os::DirectoryEntry const& entry) noexcept -> os::Visit {
        step = remove_or_open(keys, level, core::detail::c_text_first_(entry.name().c_text()));
        return step.end == WalkEnd::removed ? os::Visit::proceed : os::Visit::stop;
    };
    os::Errno const listed = os::OpenNumber::admit(level)
                                 .and_then([&visit](os::OpenNumber number) noexcept {
                                     return os::detail::list_open_directory_(number, os::detail::erase_visitor_(visit))
                                         .map_err([](os::ListingError error) noexcept { return error.error; });
                                 })
                                 .err()
                                 .value_or(os::Errno{});
    if (listed != os::Errno{}) return WalkStep{.end = WalkEnd::failed, .error = listed};
    return step;
}

// Removes each entry below the directory CURRENT, whose descriptor lists from
// the first entry, and closes CURRENT.  DEPTH counts the directories of the
// walk above CURRENT.  After the walk below one directory, a new open lists
// the directory again, because the pass stopped in the middle of the listing.
[[nodiscard]] UnitResult clear_and_close(UnlinkKeys keys, ScopedNumber current, std::size_t depth) noexcept {
    UnitResult outcome = core::Unit{};
    bool is_done = false;
    while (!is_done) {
        WalkStep pass = clear_pass(keys, current.number());
        switch (pass.end) {
            case WalkEnd::removed:
                is_done = true;
                break;
            case WalkEnd::failed:
                outcome = core::err(pass.error);
                is_done = true;
                break;
            case WalkEnd::opened:
            default: {
                if (depth + 1 == kRemoveTreeDepth) {
                    outcome = core::err(os::Errno::enametoolong);
                    is_done = true;
                    break;
                }
                UnitResult inner = clear_and_close(keys, std::move(pass.below), depth + 1);
                if (inner.is_err()) {
                    outcome = std::move(inner);
                    is_done = true;
                    break;
                }
                open_again(keys.key<sc::SyscallId::openat2>(), current.number())
                    .match([&current](int again) noexcept { current = ScopedNumber{CloseNumber{}, again}; },
                           [&](os::Errno error) noexcept {
                               outcome = core::err(error);
                               is_done = true;
                           });
                break;
            }
        }
    }
    return outcome;
}

// Removes each exclusive name of a durable file in the directory LEVEL, whose
// descriptor lists from the first entry, and in each directory below it.  DEPTH counts
// the directories of the walk above LEVEL.  FIRST takes the first error, and the walk
// goes on after it.  An entry with no stated type is a directory when it opens as one.
void clear_exclusive_names(UnlinkKeys keys, int level, std::size_t depth, os::Errno& first) noexcept {
    auto const note = [&first](os::Errno error) noexcept {
        if (first == os::Errno{}) first = error;
    };
    auto visit = [keys, level, depth, &note](os::DirectoryEntry const& entry) noexcept -> os::Visit {
        char const* const name = core::detail::c_text_first_(entry.name().c_text());
        if (core::starts_with(entry.name().view(), kExclusivePrefix)) {
            os::Errno const error =
                unlink_entry(keys.key<sc::SyscallId::unlinkat>(), level, name).err().value_or(os::Errno{});
            if (error != os::Errno{} && error != os::Errno::enoent) note(error);
            return os::Visit::proceed;
        }
        core::Option<os::FileType> const type = entry.type();
        bool const can_be_directory = type.is_none() || type.is_some_and([](os::FileType const& stated) noexcept {
            return stated == os::FileType::directory;
        });
        if (!can_be_directory) return os::Visit::proceed;
        open_beneath_(keys.key<sc::SyscallId::openat2>(), level, name, kTreeLevelFlags, 0)
            .match(
                [keys, depth, &note](int descriptor) noexcept {
                    ScopedNumber const below{CloseNumber{}, descriptor};
                    if (depth == kLeftNameDepth) {
                        note(os::Errno::enametoolong);
                        return;
                    }
                    os::Errno inner{};
                    clear_exclusive_names(keys, below.number(), depth + 1, inner);
                    if (inner != os::Errno{}) note(inner);
                },
                [&note](os::Errno error) noexcept {
                    bool const is_no_directory =
                        error == os::Errno::enotdir || error == os::Errno::eloop || error == os::Errno::enoent;
                    if (!is_no_directory) note(error);
                });
        return os::Visit::proceed;
    };
    os::Errno const listed = os::OpenNumber::admit(level)
                                 .and_then([&visit](os::OpenNumber number) noexcept {
                                     return os::detail::list_open_directory_(number, os::detail::erase_visitor_(visit))
                                         .map_err([](os::ListingError error) noexcept { return error.error; });
                                 })
                                 .err()
                                 .value_or(os::Errno{});
    if (listed != os::Errno{}) note(listed);
}

}  // namespace

UnitResult remove_exclusive_names_below_(UnlinkKeys keys, os::OpenNumber directory) noexcept {
    return open_again(keys.key<sc::SyscallId::openat2>(), directory.raw())
        .and_then([keys](int level) noexcept -> UnitResult {
            ScopedNumber const held{CloseNumber{}, level};
            os::Errno first{};
            clear_exclusive_names(keys, held.number(), 0, first);
            if (first != os::Errno{}) return core::err(first);
            return core::Unit{};
        });
}

UnitResult remove_entries_below_(UnlinkKeys keys, os::OpenNumber directory) noexcept {
    return open_again(keys.key<sc::SyscallId::openat2>(), directory.raw()).and_then([keys](int level) noexcept {
        return clear_and_close(keys, ScopedNumber{CloseNumber{}, level}, 0);
    });
}

UnitResult remove_tree_beneath_(UnlinkKeys keys, int directory, core::CText path) noexcept {
    if (split_final_name_(path.view()).is_whole) {
        return core::err(os::Errno::einval);
    }
    auto const unlink_key = keys.key<sc::SyscallId::unlinkat>();
    return act_on_final_name<core::Unit>(
        keys.key<sc::SyscallId::openat2>(), directory, path,
        [keys, unlink_key](int parent, char const* name) noexcept -> UnitResult {
            return unlink_entry(unlink_key, parent, name)
                .match([](core::Unit) noexcept -> UnitResult { return core::Unit{}; },
                       [keys, unlink_key, parent, name](os::Errno unlinked) noexcept -> UnitResult {
                           if (unlinked != os::Errno::eisdir) return core::err(unlinked);
                           return open_beneath_(keys.key<sc::SyscallId::openat2>(), parent, name, kTreeLevelFlags, 0)
                               .and_then([keys](int level) noexcept {
                                   return clear_and_close(keys, ScopedNumber{CloseNumber{}, level}, 0);
                               })
                               .and_then([unlink_key, parent, name](core::Unit) noexcept {
                                   return remove_directory_entry(unlink_key, parent, name);
                               });
                       });
        });
}

UnitResult remove_empty_directory_beneath_(UnlinkKeys keys, int directory, core::CText path) noexcept {
    if (split_final_name_(path.view()).is_whole) {
        return core::err(os::Errno::einval);
    }
    auto const unlink_key = keys.key<sc::SyscallId::unlinkat>();
    return act_on_final_name<core::Unit>(
        keys.key<sc::SyscallId::openat2>(), directory, path,
        [unlink_key](int parent, char const* name) { return remove_directory_entry(unlink_key, parent, name); });
}

// An O_PATH descriptor reads no data, and fstat reads its inode.
core::Result<::fixy::process::UserId, os::Errno> directory_owner_beneath_(OwnerReadKeys keys, int directory,
                                                                          core::CText name) noexcept {
    constexpr os::OpenHowFlags kDirectoryOnlyFlags{os::kOpenPath | os::kOpenDirectory | os::kOpenNoFollow
                                                   | os::kOpenCloseOnExec};
    auto const status_call = ::fixy::granted_call(keys.key<sc::SyscallId::fstat>());
    return open_beneath_(keys.key<sc::SyscallId::openat2>(), directory, core::detail::c_text_first_(name),
                         kDirectoryOnlyFlags, 0)
        .and_then([status_call](int entry) noexcept -> core::Result<::fixy::process::UserId, os::Errno> {
            ScopedNumber const held{CloseNumber{}, entry};
            ::stat status{};
            long const word = os::raw_syscall(status_call, entry, static_cast<void const*>(&status));
            return os::result_of(word).map(
                [&status](std::uint64_t) noexcept { return static_cast<::fixy::process::UserId>(status.st_uid); });
        });
}

// The open of the named file follows the link of the namespace file, so
// fstat reads the status of the namespace, and its inode number is the id of
// the namespace.
core::Result<::fixy::process::PidNamespaceId, os::Errno>
read_pid_namespace_(StatusReadKey key, core::IO io, core::Block block, os::RootSetRef const& roots) noexcept {
    auto const status_call = ::fixy::granted_call(key);
    return os::open_named(io, block, roots, os::NamedFile::own_pid_namespace)
        .and_then(
            [status_call](os::OpenNumber opened) noexcept -> core::Result<::fixy::process::PidNamespaceId, os::Errno> {
                ScopedNumber const held{CloseNumber{}, opened.raw()};
                ::stat status{};
                long const word = os::raw_syscall(status_call, opened.raw(), static_cast<void const*>(&status));
                return os::result_of(word).map(
                    [&status](std::uint64_t) noexcept { return ::fixy::process::PidNamespaceId{status.st_ino}; });
            });
}

// Complexity: one read for each chunk of the file, and one more read at its
// end, and one copy of each byte into the text.
core::Result<std::size_t, os::Errno> read_all_into_(ReadKey key, os::OpenNumber descriptor, core::Alloc allocation,
                                                    core::GrowText& text) noexcept {
    char chunk[kChunkBytes]{};
    std::size_t total = 0;
    bool is_at_end = false;
    bool has_failed = false;
    os::Errno failure = os::Errno::eio;
    while (!is_at_end && !has_failed) {
        read_full_(key, descriptor, chunk, kChunkBytes)
            .match(
                [&](std::size_t count) {
                    is_at_end = count < kChunkBytes;
                    auto const put = text.try_append(
                        allocation, core::mint_foreign_text(chunk, core::ElementCount{count}).characters());
                    if (put.is_err()) {
                        failure = errno_of_refusal_(put.err().value_or(core::GrowRefusal::full));
                        has_failed = true;
                        return;
                    }
                    total += count;
                },
                [&](os::Errno error) {
                    failure = error;
                    has_failed = true;
                });
    }
    if (has_failed) {
        return core::err(failure);
    }
    return total;
}

core::Result<std::size_t, os::Errno> read_full_(ReadKey key, os::OpenNumber number, void* first,
                                                std::size_t count) noexcept {
    int const descriptor = number.raw();
    char* const bytes = static_cast<char*>(first);
    auto const call = ::fixy::granted_call(key);
    return read_full_steps_(count, [call, descriptor, bytes](std::size_t offset, std::size_t remaining) {
        return os::result_of(os::raw_syscall(call, descriptor, bytes + offset, remaining));
    });
}

namespace {

// The loop of write_full_steps_ with STEP.  A write to a pipe or a socket with
// no reader raises SIGPIPE, and write(2) has no MSG_NOSIGNAL.  So for a kind
// whose write can_raise the signal, the block of the signal holds for the
// whole loop (the pipe signal of foundation/os/PipeSignal.h).  A kind whose
// write raises_none takes no block, and so no system call of the block.
template <class Step>
[[nodiscard]] UnitResult write_steps_under(::fixy::os::detail::PipeSignal signal, std::size_t count,
                                           Step step) noexcept {
    if (signal == ::fixy::os::detail::PipeSignal::raises_none) {
        return write_full_steps_(count, step);
    }
    os::PipeSignalBlock block = os::PipeSignalBlock::block_calling_thread();
    UnitResult written = write_full_steps_(count, step);
    if (written.err().value_or(os::Errno{}) == os::Errno::epipe) {
        block.mark_broken_pipe();
    }
    return written;
}

}  // namespace

UnitResult write_full_(WriteKey key, os::OpenNumber number, void const* first, std::size_t count,
                       ::fixy::os::detail::PipeSignal signal) noexcept {
    int const descriptor = number.raw();
    char const* const bytes = static_cast<char const*>(first);
    auto const call = ::fixy::granted_call(key);
    return write_steps_under(signal, count, [call, descriptor, bytes](std::size_t offset, std::size_t remaining) {
        return os::result_of(os::raw_syscall(call, descriptor, bytes + offset, remaining));
    });
}

namespace {

// The errno of a write under the write fault of a test.
[[nodiscard]] constexpr os::Errno errno_of_(WriteFailure failure) noexcept {
    switch (failure) {
        case WriteFailure::no_space:
            return os::Errno::enospc;
        case WriteFailure::device_error:
            return os::Errno::eio;
        default:
            core::unreachable();
    }
}

// The errno of a rename under the rename fault of a test.
[[nodiscard]] constexpr os::Errno errno_of_(RenameFailure failure) noexcept {
    switch (failure) {
        case RenameFailure::not_supported:
            return os::Errno::einval;
        case RenameFailure::no_space:
            return os::Errno::enospc;
        case RenameFailure::device_error:
            return os::Errno::eio;
        case RenameFailure::call_refused:
            return os::Errno::eopnotsupp;
        default:
            core::unreachable();
    }
}

}  // namespace

// The write fault of a thread (the write fault of a test of fixy/os/Fs.h).
struct WriteFaultCell {
    // The bytes that the writes of the thread can still take.
    std::size_t budget = 0;
    // The error of each write after the budget.
    os::Errno failure = os::Errno::eio;
    // True from the arm of the fault to its end.
    bool is_armed = false;
};

// The write fault of the calling thread.  Only the test source reaches the
// cell.  write_full_test_ reads it, and only the write of write_full for a
// context of the test source calls write_full_test_.  Only
// WriteFaultScope::arm, which takes a context that owns Test, starts a fault.
// The cell is one for each thread of the process, also across shared
// libraries.  The initial-exec model makes each access one load or store
// relative to the thread pointer.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local WriteFaultCell write_fault{};

void arm_write_fault_(core::ByteCount budget, WriteFailure failure) noexcept {
    WriteFaultCell& cell = write_fault;
    if (cell.is_armed) [[unlikely]] {
        core::fatal("the write fault of a test: the thread holds a fault, so a second arm would hide the first");
    }
    cell = WriteFaultCell{.budget = budget.raw(), .failure = errno_of_(failure), .is_armed = true};
}

void end_write_fault_() noexcept { write_fault = WriteFaultCell{}; }

// The call that a commit fault of a test refuses: the change of the rights of a
// file, the call that makes an entry, the last look before an exchange, the exchange
// of two names, the sync of a durable file, or the sync of the directory after an
// entry or after an exchange.
enum class CommitFaultStep : std::uint8_t {
    rights,
    rename,
    last_look,
    exchange,
    sync,
    entry_sync,
    exchange_sync,
};

namespace {

// The step of a rename fault on call.
[[nodiscard]] constexpr CommitFaultStep step_of(RenameCall call) noexcept {
    switch (call) {
        case RenameCall::entry:
            return CommitFaultStep::rename;
        case RenameCall::last_look:
            return CommitFaultStep::last_look;
        case RenameCall::exchange:
            return CommitFaultStep::exchange;
        default:
            core::unreachable();
    }
}

// The step of a sync fault on call.
[[nodiscard]] constexpr CommitFaultStep step_of(SyncCall call) noexcept {
    switch (call) {
        case SyncCall::file:
            return CommitFaultStep::sync;
        case SyncCall::entry:
            return CommitFaultStep::entry_sync;
        case SyncCall::exchange:
            return CommitFaultStep::exchange_sync;
        default:
            core::unreachable();
    }
}

}  // namespace

// The commit fault of a thread: the rename fault, the sync fault and the rights
// fault of a test of fixy/os/Fs.h.  A thread holds one of the three at a time.
struct CommitFaultCell {
    // The error of the next call of the step.
    os::Errno failure = os::Errno::einval;
    // The call that the fault refuses.
    CommitFaultStep step = CommitFaultStep::rename;
    // The change that a rights fault makes.
    RightsFailure rights = RightsFailure::device_error;
    // True from the arm of the fault to the end of its scope.
    bool is_armed = false;
    // True from the arm of the fault to the call that spends it.
    bool is_due = false;
};

// The commit fault of the calling thread.  Only the test source reaches the
// cell.  take_rename_fault_ and take_sync_fault_ read it, and only the doors of
// a commit for a context of the test source call them.  Only the arm of
// RenameFaultScope or of SyncFaultScope, which takes a context that owns Test,
// starts a fault.  The cell is one for each thread of the process, also across
// shared libraries, as the cell of the write fault is.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local CommitFaultCell commit_fault{};

namespace {

// Starts the commit fault of the calling thread.  A thread that holds a
// commit fault ends the process.
void arm_commit_fault_(CommitFaultStep step, os::Errno failure) noexcept {
    CommitFaultCell& cell = commit_fault;
    if (cell.is_armed) [[unlikely]] {
        core::fatal("the commit fault of a test: the thread holds a fault, so a second arm would hide the first");
    }
    cell = CommitFaultCell{.failure = failure, .step = step, .is_armed = true, .is_due = true};
}

// The error of the commit fault of the calling thread for step when it is due,
// which the call spends, or Unit.
[[nodiscard]] UnitResult take_commit_fault_(CommitFaultStep step) noexcept {
    CommitFaultCell& cell = commit_fault;
    if (!cell.is_due || cell.step != step) {
        return core::Unit{};
    }
    cell.is_due = false;
    return core::err(cell.failure);
}

}  // namespace

void arm_rename_fault_(RenameFailure failure, RenameCall call) noexcept {
    arm_commit_fault_(step_of(call), errno_of_(failure));
}

void end_rename_fault_() noexcept { commit_fault = CommitFaultCell{}; }

void arm_sync_fault_(SyncCall call) noexcept { arm_commit_fault_(step_of(call), os::Errno::eio); }

void end_sync_fault_() noexcept { commit_fault = CommitFaultCell{}; }

void arm_rights_fault_(RightsFailure failure) noexcept {
    arm_commit_fault_(CommitFaultStep::rights, os::Errno::eio);
    commit_fault.rights = failure;
}

void end_rights_fault_() noexcept { commit_fault = CommitFaultCell{}; }

core::Result<FileStatus, os::Errno> take_rights_fault_(FileStatus from) noexcept {
    // The number of a user and of a group that no account of a host has.
    constexpr std::uint32_t kNobody = 0xFFFFFFF0U;
    RightsFailure const failure = commit_fault.rights;
    core::Result<core::Unit, os::Errno> const due = take_commit_fault_(CommitFaultStep::rights);
    if (due.is_ok()) return from;
    switch (failure) {
        case RightsFailure::other_user:
            from.owner = ::fixy::process::UserId{kNobody};
            return from;
        case RightsFailure::other_group:
            from.group = GroupId{kNobody};
            return from;
        case RightsFailure::device_error:
            return core::err(os::Errno::eio);
        default:
            core::unreachable();
    }
}

UnitResult take_rename_fault_(RenameCall call) noexcept { return take_commit_fault_(step_of(call)); }

UnitResult take_sync_fault_(SyncCall call) noexcept { return take_commit_fault_(step_of(call)); }

// The hard links of the plain file system of a test that the calling thread holds, or no
// value (PlainFileSystemScope of fixy/os/Fs.h).  Only the test source reaches the cell, as
// for the commit fault.
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local core::Option<PlainLinks> plain_links{};

void arm_plain_file_system_(PlainLinks links) noexcept {
    if (plain_links.is_some()) [[unlikely]] {
        core::fatal(
            "the plain file system of a test: the thread holds one, and the end of the second one would end it");
    }
    plain_links = core::Option<PlainLinks>::some(links);
}

void end_plain_file_system_() noexcept { plain_links = core::none; }

bool is_plain_file_system_() noexcept { return plain_links.is_some(); }

bool has_no_plain_links_() noexcept {
    return core::Option<PlainLinks>{plain_links}.value_or(PlainLinks::real) == PlainLinks::absent;
}

core::Result<FileStatus, os::Errno> file_status_(StatusReadKey key, os::OpenNumber number) noexcept {
    int const descriptor = number.raw();
    ::stat status{};
    return os::result_of(os::raw_syscall(::fixy::granted_call(key), descriptor, static_cast<void const*>(&status)))
        .map([&status](std::uint64_t) noexcept {
            return FileStatus{
                .identity = FileIdentity{.device = status.st_dev, .inode = os::InodeNumber{status.st_ino}},
                .size = FileOffset{static_cast<std::int64_t>(status.st_size)},
                .owner = ::fixy::process::UserId{status.st_uid},
                .group = GroupId{status.st_gid},
                .permissions = FilePermissions{status.st_mode & kPermissionBits},
            };
        });
}

core::Result<FileIdentity, os::Errno> file_identity_(StatusReadKey key, os::OpenNumber number) noexcept {
    return file_status_(key, number).map([](FileStatus status) noexcept { return status.identity; });
}

core::Result<FileStatus, os::Errno> file_status_beneath_(OwnerReadKeys keys, int directory, core::CText path) noexcept {
    constexpr os::OpenHowFlags kEntryFlags{os::kOpenPath | os::kOpenNoFollow | os::kOpenCloseOnExec};
    auto const status_key = keys.key<sc::SyscallId::fstat>();
    return open_beneath_(keys.key<sc::SyscallId::openat2>(), directory, core::detail::c_text_first_(path), kEntryFlags,
                         0)
        .and_then([status_key](int entry) noexcept {
            ScopedNumber const held{CloseNumber{}, entry};
            return os::OpenNumber::admit(entry).and_then(
                [status_key](os::OpenNumber number) noexcept { return file_status_(status_key, number); });
        });
}

core::Result<bool, os::Errno> names_file_(OwnerReadKeys keys, os::OpenNumber number, int directory,
                                          core::CText path) noexcept {
    CRUCIBLE_TRY(own, file_identity_(keys.key<sc::SyscallId::fstat>(), number));
    return file_status_beneath_(keys, directory, path)
        .match([own](FileStatus entry) noexcept -> core::Result<bool, os::Errno> { return entry.identity == own; },
               [](os::Errno error) noexcept -> core::Result<bool, os::Errno> {
                   if (error == os::Errno::enoent) return false;
                   return core::err(error);
               });
}

core::Result<ExclusiveName, os::Errno> make_exclusive_name_(ExclusiveNameKeys keys, ProcRootRef proc) noexcept {
    constexpr os::OpenHowFlags kNameFlags{os::kOpenReadOnly | os::kOpenNoFollow | os::kOpenCloseOnExec};
    // The characters of a UUID: 32 hexadecimal digits and four dashes.
    char text[36]{};
    CRUCIBLE_TRY(root, ::fixy::os::detail::HandleDoor::number_of(proc.directory()));
    CRUCIBLE_TRY(descriptor, open_beneath_(keys.key<sc::SyscallId::openat2>(), root.raw(), "sys/kernel/random/uuid",
                                           kNameFlags, 0));
    ScopedNumber const held{CloseNumber{}, descriptor};
    CRUCIBLE_TRY(number, os::OpenNumber::admit(descriptor));
    CRUCIBLE_TRY(count, read_full_(keys.key<sc::SyscallId::read>(), number, text, sizeof text));
    ExclusiveName name{};
    bool is_name = count == sizeof text && name.append(kExclusivePrefix).is_ok();
    for (char const character : text) {
        bool const is_digit = (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
        is_name = is_name && (is_digit || character == '-') && name.append(character).is_ok();
    }
    if (!is_name) return core::err(os::Errno::eio);
    return name;
}

core::Result<os::FileSystemType, os::Errno> file_system_type_(FileSystemKey key, os::OpenNumber number) noexcept {
    std::uint64_t record[os::kFileSystemRecordWords]{};
    CRUCIBLE_TRY(_, os::result_of(os::raw_syscall(::fixy::granted_call(key), number.raw(), record)));
    return static_cast<os::FileSystemType>(record[0]);
}

core::Result<GivenRights, os::Errno> set_file_rights_(FileRightsKeys keys, os::OpenNumber number,
                                                      FileStatus const& from) noexcept {
    int const descriptor = number.raw();
    std::uint32_t const group = std::to_underlying(from.group);
    auto const owner_call = ::fixy::granted_call(keys.key<sc::SyscallId::fchown>());
    auto const change_owner = [owner_call, descriptor,
                               owner = std::to_underlying(from.owner)](std::uint32_t new_group) noexcept {
        return os::unit_of(os::raw_syscall(owner_call, descriptor, owner, new_group));
    };
    // The group that fchown reads as no change.
    constexpr std::uint32_t kSameGroup = ~std::uint32_t{0};
    bool const has_group = change_owner(group).is_ok();
    if (!has_group) {
        CRUCIBLE_TRY(_, change_owner(kSameGroup));
    }
    std::uint32_t const bits = std::to_underlying(from.permissions);
    std::uint32_t const permissions = has_group ? bits : bits & ~kGroupPermissionBits;
    CRUCIBLE_TRY(_, os::unit_of(os::raw_syscall(::fixy::granted_call(keys.key<sc::SyscallId::fchmod>()), descriptor,
                                                permissions)));
    return has_group ? GivenRights::each_right : GivenRights::without_group;
}

// One file or one directory whose sync failed.  The writer stores the device and the inode,
// and then the mark, each with release order.  A reader that loads the mark
// with acquire order then reads the two numbers of the writer.  The mark is a
// word of 64 bits, so the slot holds no padding.
struct FailedSync {
    core::Atomic<std::uint64_t> device{std::uint64_t{0}};
    core::Atomic<std::uint64_t> inode{std::uint64_t{0}};
    core::Atomic<std::uint64_t> is_marked{std::uint64_t{0}};
};

// A set of the files or of the directories of the process whose sync failed.  An identity
// goes in after a failed sync, and it never leaves.  The set holds no pointer and
// gives no order to a caller: a query only asks if one identity is in it.
template <std::uint32_t Slots>
struct FailedSyncSet {
    // The count of the slots that a failed sync claimed, which can pass the count
    // of the slots.
    core::Atomic<std::uint32_t> claimed{std::uint32_t{0}};
    // One when a failed sync found no free slot: the set then holds each identity.
    core::Atomic<std::uint32_t> is_full{std::uint32_t{0}};
    FailedSync slots[Slots]{};

    [[nodiscard]] bool is_empty() const noexcept { return claimed.load_acquire() == 0 && is_full.load_acquire() == 0; }

    [[nodiscard]] bool holds(FileIdentity identity) const noexcept {
        if (is_full.load_acquire() != 0) return true;
        for (FailedSync const& slot : slots) {
            if (slot.is_marked.load_acquire() != 0 && slot.device.load_acquire() == identity.device
                && slot.inode.load_acquire() == identity.inode.raw()) {
                return true;
            }
        }
        return false;
    }

    void take(FileIdentity identity) noexcept {
        if (holds(identity)) return;
        std::uint32_t const place = claimed.fetch_add_acq_rel(1);
        if (place >= Slots) {
            is_full.store_release(1);
            return;
        }
        std::uint32_t index = 0;
        for (FailedSync& slot : slots) {
            if (index == place) {
                slot.device.store_release(identity.device);
                slot.inode.store_release(identity.inode.raw());
                slot.is_marked.store_release(1);
                return;
            }
            ++index;
        }
    }
};

// The poison set of the durable logs of the process.  A failed sync in one store poisons
// the file for each store of the process, also across shared libraries.
CRUCIBLE_PROCESS_WIDE inline constinit FailedSyncSet<kPoisonedLogs> poisoned_logs{};

// The directories of the process whose sync failed (the failed sync of a directory).
CRUCIBLE_PROCESS_WIDE inline constinit FailedSyncSet<kFailedDirectories> failed_directories{};

void poison_log_(FileIdentity identity) noexcept { poisoned_logs.take(identity); }

bool is_log_poisoned_(FileIdentity identity) noexcept { return poisoned_logs.holds(identity); }

UnitResult sync_written_entries_(DirectorySyncKeys keys, os::OpenNumber directory) noexcept {
    UnitResult const synced = sync_all_(keys.key<sc::SyscallId::fsync>(), directory);
    if (synced.is_err()) remember_failed_sync_(keys.key<sc::SyscallId::fstat>(), directory);
    return synced;
}

UnitResult sync_found_entries_(DirectorySyncKeys keys, os::OpenNumber directory) noexcept {
    if (has_failed_sync_(keys.key<sc::SyscallId::fstat>(), directory)) return core::err(os::Errno::eio);
    return sync_written_entries_(keys, directory);
}

void remember_failed_sync_(StatusReadKey key, os::OpenNumber directory) noexcept {
    file_identity_(key, directory)
        .match([](FileIdentity identity) noexcept { failed_directories.take(identity); },
               [](os::Errno) noexcept { failed_directories.is_full.store_release(1); });
}

bool has_failed_sync_(StatusReadKey key, os::OpenNumber directory) noexcept {
    if (failed_directories.is_empty()) return false;
    return file_identity_(key, directory)
        .match([](FileIdentity identity) noexcept { return failed_directories.holds(identity); },
               [](os::Errno) noexcept { return true; });
}

namespace {

// Opens the parent of the directory DIRECTORY, also when it is on another file system.  The
// parent of the top of the file tree is the top itself.
[[nodiscard]] core::Result<int, os::Errno> open_parent(BeneathOpenKey key, int directory) noexcept {
    os::OpenHow const how{.flags = kDirectoryPartFlags.raw(), .mode = 0, .resolve = os::kResolveNoMagicLinks};
    auto const call = ::fixy::granted_call(key);
    return open_beneath_steps_([call, directory, &how] {
        return os::result_of(os::raw_syscall(call, directory, "..", static_cast<void const*>(&how), sizeof how));
    });
}

}  // namespace

// The walk ends at the directory that is its own parent.
UnitResult refuse_failed_sync_above_(MadeRootKeys keys, os::OpenNumber directory) noexcept {
    if (failed_directories.is_empty()) return core::Unit{};
    auto const open_key = keys.key<sc::SyscallId::openat2>();
    auto const status_key = keys.key<sc::SyscallId::fstat>();
    CRUCIBLE_TRY(lowest, file_identity_(status_key, directory));
    CRUCIBLE_TRY(first, open_parent(open_key, directory.raw()));
    FileIdentity below = lowest;
    ScopedNumber level{CloseNumber{}, first};
    for (;;) {
        CRUCIBLE_TRY(number, os::OpenNumber::admit(level.number()));
        CRUCIBLE_TRY(above, file_identity_(status_key, number));
        if (above == below) return core::Unit{};
        if (failed_directories.holds(above)) return core::err(os::Errno::eio);
        CRUCIBLE_TRY(next, open_parent(open_key, level.number()));
        level = ScopedNumber{CloseNumber{}, next};
        below = above;
    }
}

core::Result<core::ElementCount, os::Errno> open_file_limit_(::fixy::GrantKey<sc::SyscallId::getrlimit> key) noexcept {
    os::KernelLimit limit{};
    CRUCIBLE_TRY(_, os::unit_of(os::raw_syscall(::fixy::granted_call(key), os::kLimitOfOpenFiles,
                                                static_cast<void const*>(&limit))));
    return core::ElementCount{core::saturating_narrow<std::size_t>(limit.soft)};
}

UnitResult write_full_test_(WriteKey key, os::OpenNumber number, void const* first, std::size_t count,
                            ::fixy::os::detail::PipeSignal signal) noexcept {
    int const descriptor = number.raw();
    char const* const bytes = static_cast<char const*>(first);
    auto const call = ::fixy::granted_call(key);
    // The loop is the loop of write_full_, with its block of SIGPIPE for a kind
    // that can raise it.  Its step is a copy, so the step of write_full_ for a
    // product context stays as it is.  With no fault, a step writes as the step
    // of write_full_ does.  Under the fault, a step writes at most the budget,
    // so the write that crosses the budget is a short write, and a step with
    // no budget gives the failure and writes nothing.
    return write_steps_under(
        signal, count,
        [call, descriptor, bytes](std::size_t offset, std::size_t remaining) -> core::Result<std::uint64_t, os::Errno> {
            WriteFaultCell& cell = write_fault;
            if (cell.is_armed && cell.budget == 0) {
                return core::err(cell.failure);
            }
            std::size_t const allowed = cell.is_armed ? core::min(remaining, cell.budget) : remaining;
            return os::result_of(os::raw_syscall(call, descriptor, bytes + offset, allowed))
                .map([&cell](std::uint64_t taken) noexcept {
                    if (cell.is_armed) {
                        cell.budget -= static_cast<std::size_t>(taken);
                    }
                    return taken;
                });
        });
}

core::Result<std::int64_t, os::Errno> file_size_(StatusReadKey key, os::OpenNumber number) noexcept {
    return file_status_(key, number).map([](FileStatus status) noexcept { return status.size.raw(); });
}

// Each step reads at the offset of the call plus the bytes that the steps
// before it read.  A sum past the largest signed offset of 64 bits gives
// einval, as the kernel gives for such an offset.
core::Result<std::size_t, os::Errno> read_full_at_(ReadAtKey key, os::OpenNumber number, void* first, std::size_t count,
                                                   std::int64_t offset) noexcept {
    int const descriptor = number.raw();
    if (offset < 0) {
        return core::err(os::Errno::einval);
    }
    char* const bytes = static_cast<char*>(first);
    auto const call = ::fixy::granted_call(key);
    return read_full_steps_(count,
                            [call, descriptor, bytes, offset](
                                std::size_t done, std::size_t remaining) -> core::Result<std::uint64_t, os::Errno> {
                                std::int64_t at = 0;
                                if (__builtin_add_overflow(offset, done, &at)) {
                                    return core::err(os::Errno::einval);
                                }
                                return os::result_of(os::raw_syscall(call, descriptor, bytes + done, remaining, at));
                            });
}

UnitResult set_size_(SizeSetKey key, os::OpenNumber number, std::int64_t length) noexcept {
    int const descriptor = number.raw();
    auto const call = ::fixy::granted_call(key);
    return os::unit_of(
        os::result_of_restarted([call, descriptor, length] { return os::raw_syscall(call, descriptor, length); }));
}

namespace {

// The name of each memory file of the base in /proc/PID/maps.  The kernel
// reads it and opens no path.
constexpr char kMemoryFileName[] = "crucible-sealed-memory";

// The flags of a memory file that takes seals and closes when a thread starts
// a program.
constexpr unsigned int kMemoryFileFlags = os::kMemoryFileCloseOnExec | os::kMemoryFileAllowSeals;

// A new memory file of no bytes.  A kernel before 6.3 refuses the flag
// MFD_NOEXEC_SEAL with einval, and the file then comes with no such seal.
[[nodiscard]] core::Result<int, os::Errno>
open_memory_file(::fixy::GrantKey<sc::SyscallId::memfd_create> key) noexcept {
    auto const call = ::fixy::granted_call(key);
    long word = os::raw_syscall(call, kMemoryFileName, kMemoryFileFlags | os::kMemoryFileNoExecSeal);
    if (word == -static_cast<long>(std::to_underlying(os::Errno::einval))) {
        word = os::raw_syscall(call, kMemoryFileName, kMemoryFileFlags);
    }
    return os::result_of(word).map([](std::uint64_t opened) noexcept { return static_cast<int>(opened); });
}

// Gives the file length bytes, and takes the page of each of them.
[[nodiscard]] UnitResult take_pages(::fixy::GrantKey<sc::SyscallId::fallocate> key, int descriptor,
                                    std::int64_t length) noexcept {
    auto const call = ::fixy::granted_call(key);
    return os::unit_of(os::result_of_restarted(
        [call, descriptor, length] { return os::raw_syscall(call, descriptor, 0, 0, length); }));
}

// Seals the size of the file against a decrease, and its seals against a
// change.  The kernel refuses a seal only for a descriptor that cannot write,
// for a file that takes no seal, and for a seal against writes while a map
// writes.  None of these is true of a file of open_memory_file, so no test
// makes this call fail.  Its error closes the descriptor as each other one.
[[nodiscard]] UnitResult seal_size(::fixy::GrantKey<sc::SyscallId::fcntl> key, int descriptor) noexcept {
    return os::unit_of(
        os::raw_syscall(::fixy::granted_call(key), descriptor, os::kFcntlAddSeals, os::kSealShrink | os::kSealSeal));
}

}  // namespace

core::Result<int, os::Errno> make_sealed_memory_(SealedMemoryKeys keys, std::int64_t length) noexcept {
    auto const page_key = keys.key<sc::SyscallId::fallocate>();
    auto const seal_key = keys.key<sc::SyscallId::fcntl>();
    return open_memory_file(keys.key<sc::SyscallId::memfd_create>())
        .and_then([page_key, seal_key, length](int descriptor) noexcept -> core::Result<int, os::Errno> {
            // The number closes on a failure, and the caller owns it on a success.
            ScopedNumber held{CloseNumber{}, descriptor};
            CRUCIBLE_TRY(_,
                         take_pages(page_key, descriptor, length).and_then([seal_key, descriptor](core::Unit) noexcept {
                             return seal_size(seal_key, descriptor);
                         }));
            return held.release();
        });
}

namespace {

// Writes the count bytes at first to the memory file of descriptor.
[[nodiscard]] UnitResult write_bytes(::fixy::GrantKey<sc::SyscallId::write> key, int descriptor, void const* first,
                                     std::size_t count) noexcept {
    auto const call = ::fixy::granted_call(key);
    char const* const bytes = static_cast<char const*>(first);
    return write_full_steps_(count, [call, descriptor, bytes](std::size_t offset, std::size_t remaining) {
        return os::result_of(os::raw_syscall(call, descriptor, bytes + offset, remaining));
    });
}

// The seals of the memory file of descriptor, or einval for a file that takes
// no seal.
[[nodiscard]] core::Result<unsigned int, os::Errno> read_seals(ImmutableAdoptKey key, int descriptor) noexcept {
    return os::result_of(os::raw_syscall(::fixy::granted_call(key), descriptor, os::kFcntlGetSeals))
        .map([](std::uint64_t seals) noexcept { return core::wrapping_narrow<unsigned int>(seals); });
}

// The unit when the file of descriptor holds each seal of immutable memory,
// eperm when it lacks one, or the error of the read of the seals.
[[nodiscard]] UnitResult check_immutable_seals(ImmutableAdoptKey key, int descriptor) noexcept {
    return read_seals(key, descriptor).and_then([](unsigned int seals) noexcept {
        return judge_immutable_seals(seals);
    });
}

}  // namespace

core::Result<int, os::Errno> make_immutable_memory_(ImmutableMemoryKeys keys, void const* first,
                                                    std::size_t count) noexcept {
    if (count == 0) {
        return core::err(os::Errno::einval);
    }
    auto const write_key = keys.key<sc::SyscallId::write>();
    auto const seal_key = keys.key<sc::SyscallId::fcntl>();
    return open_memory_file(keys.key<sc::SyscallId::memfd_create>())
        .and_then([write_key, seal_key, first, count](int descriptor) noexcept -> core::Result<int, os::Errno> {
            // The number closes on a failure, and the caller owns it on a success.
            ScopedNumber held{CloseNumber{}, descriptor};
            CRUCIBLE_TRY(_, write_bytes(write_key, descriptor, first, count));
            CRUCIBLE_TRY(_, os::unit_of(os::raw_syscall(::fixy::granted_call(seal_key), descriptor, os::kFcntlAddSeals,
                                                        immutable_memory_seals)));
            CRUCIBLE_TRY(_, check_immutable_seals(seal_key, descriptor));
            return held.release();
        });
}

core::Result<int, os::Errno> adopt_immutable_memory_(ImmutableAdoptKey key, int descriptor) noexcept {
    CRUCIBLE_TRY(_, check_immutable_seals(key, descriptor));
    return os::result_of(os::raw_syscall(::fixy::granted_call(key), descriptor, os::kFcntlDuplicateCloseOnExec, 0))
        .map([](std::uint64_t duplicated) noexcept { return core::wrapping_narrow<int>(duplicated); });
}

}  // namespace fixy::fs::detail
