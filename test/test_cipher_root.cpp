// The root of a Cipher is a made root of the plan of a root set: the mint of
// the set opens the longest existing prefix of the path of the root, and
// makes each missing part one name at a time beneath it (add_made of
// fixy/os/Fs.h).  A root is an absolute path, because a relative root reads
// the current directory, and the sanitizer refuses a relative root before a
// plan takes it.
//
// The case of an absolute root runs in a current directory that the process
// can search and cannot read, so an open of "." fails.  The make of an
// absolute root does not read the current directory, so the Cipher opens.
// A process of the root user reads each directory, so for it the case
// passes with no unreadable directory.
//
// The open of the prefix follows each ordinary link, so a root under a
// linked parent, as /var/run is a link to /run, opens in the target of the
// link, and so does a root that is a link.  The make opens each part that it
// makes with no follow of a link.  A root that the set cannot make or open
// gives its reason, and the process goes on.  A name below the root still
// opens beneath the root.
//
// A root holds one open store: a second open gives store_in_use in this process
// and in another one, also through a link to the root, and before it reads the log.
// A root on a file system that is not local gives root_not_local, and a lock that
// fails gives root_not_lockable.

#include "cipher_root.h"
#include "cipher_stored.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/DirectoryLock.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <foundation/Quarantine.h>
#include <foundation/os/PathText.h>

#include "scratch_dir.h"

#include <utility>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[sets-current-directory]: the test sets the current directory, the modes and the links of a root")
#include <sys/stat.h>
#include <unistd.h>

namespace {

using crucible::test::make_scratch_path;
using crucible::test::ScratchPath;

// The modes that the test gives a directory: the search permission alone,
// the read and the search permissions, and each permission of the owner.
enum class DirectoryMode : unsigned {
    search_only = 0100,
    read_and_search = 0500,
    owner_all = 0700,
};

// The two names of a link: the entry that it points to, and its own name.
struct LinkTargetRole final {};
struct LinkNameRole final {};
using LinkTarget = fixy::Side<LinkTargetRole, fixy::TextView>;
using LinkName = fixy::Side<LinkNameRole, fixy::TextView>;

// Gives the directory name of the scratch directory the mode.
[[nodiscard]] bool set_mode(fixy::fs::TemporaryDirectory const& scratch, fixy::TextView name,
                            DirectoryMode mode) noexcept {
    ScratchPath const path = make_scratch_path(scratch, name);
    return ::chmod(::foundation::core::foreign_c_str(path.c_text().c_text()), std::to_underlying(mode)) == 0;
}

// Makes the directory name of the scratch directory the current directory.
[[nodiscard]] bool enter(fixy::fs::TemporaryDirectory const& scratch, fixy::TextView name) noexcept {
    ScratchPath const path = make_scratch_path(scratch, name);
    return ::chdir(::foundation::core::foreign_c_str(path.c_text().c_text())) == 0;
}

// Makes the directory name of the scratch directory the current directory,
// with the search permission and no read permission.
[[nodiscard]] bool enter_unreadable(fixy::fs::TemporaryDirectory const& scratch, fixy::TextView name) noexcept {
    return enter(scratch, name) && set_mode(scratch, name, DirectoryMode::search_only);
}

// Gives the directory name of the scratch directory its permissions again,
// and makes "/" the current directory.
[[nodiscard]] bool leave(fixy::fs::TemporaryDirectory const& scratch, fixy::TextView name) noexcept {
    return set_mode(scratch, name, DirectoryMode::owner_all) && ::chdir("/") == 0;
}

// True when the process is the root user, which may make a name in each
// directory.
[[nodiscard]] bool is_root_user() noexcept { return ::geteuid() == 0; }

// Makes the link name in the scratch directory to the entry target of the
// scratch directory.  The target need not exist.
[[nodiscard]] bool make_link(fixy::fs::TemporaryDirectory const& scratch, LinkTarget const& target,
                             LinkName const& name) noexcept {
    ScratchPath const target_path = make_scratch_path(scratch, target.value());
    ScratchPath const link_path = make_scratch_path(scratch, name.value());
    return ::symlink(::foundation::core::foreign_c_str(target_path.c_text().c_text()),
                     ::foundation::core::foreign_c_str(link_path.c_text().c_text()))
        == 0;
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

using PathBuffer = foundation::os::PathText<fixy::kPathBytes>;

// The path of the parts, one after the other.
[[nodiscard]] PathBuffer joined(fixy::TextView first, fixy::TextView second = {}) {
    PathBuffer path{};
    path.append(first).expect("a path of the test fits its buffer");
    path.append(second).expect("a path of the test fits its buffer");
    return path;
}

// Opens a store at root, a made root of the plan of a set of the test.
[[nodiscard]] crucible::CipherOpenResult open_cipher(fixy::TextView root) {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    return crucible::test::open_cipher_at(ctx, ctx.cap().alloc, root);
}

// Opens a store at the path below the scratch directory.
[[nodiscard]] crucible::CipherOpenResult open_below(fixy::fs::TemporaryDirectory const& scratch, fixy::TextView below) {
    PathBuffer const root = joined(scratch.path().view(), below);
    return open_cipher(root.c_text().view());
}

// Opens a store at the path below the scratch directory, which the plan of the
// set holds as an existing root, so the mint makes no part of it.
[[nodiscard]] crucible::CipherOpenResult open_existing_below(fixy::fs::TemporaryDirectory const& scratch,
                                                             fixy::TextView below) {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    PathBuffer const root = joined(scratch.path().view(), below);
    fixy::fs::RootPlan plan{};
    crucible::Cipher::RootKey const key =
        plan.add<fixy::fs::directory_rights>(
                fixy::sanitize_absolute_path(fixy::mint_tagged<fixy::tags::source::External>(root.c_text().view()))
                    .expect("the root of the test is an absolute path"))
            .expect("the plan holds the root of the test");
    foundation::os::RootSet const roots = fixy::fs::mint_test_root_set(ctx, plan);
    return crucible::Cipher::open(ctx, ctx.cap().alloc, roots.ref(), key);
}

// Makes the empty file name under dir, and closes it.
[[nodiscard]] bool make_file(fixy::TestRunnerCtx const& ctx, fixy::fs::DirectoryHandle const& dir, fixy::CText name) {
    using WriteTruncate = fixy::atom::fs::mode<fixy::fs::open_mode::WriteTruncate>;
    return fixy::fs::mint_file_at<WriteTruncate>(ctx, dir.ref(), name)
        .match(
            [](fixy::Linear<fixy::fs::FileOf<WriteTruncate>> opened) {
                fixy::fs::FileOf<WriteTruncate> const file = std::move(opened).consume();
                return file.is_open();
            },
            [](foundation::os::Errno) { return false; });
}

// Writes a log of the text form, which no store reads, to name under dir.
[[nodiscard]] bool write_text_log(fixy::TestRunnerCtx const& ctx, fixy::fs::DirectoryHandle const& dir,
                                  fixy::CText name) {
    using WriteTruncate = fixy::atom::fs::mode<fixy::fs::open_mode::WriteTruncate>;
    fixy::fs::FileOf<WriteTruncate> const file =
        fixy::fs::mint_file_at<WriteTruncate>(ctx, dir.ref(), name).expect("the test opens its log").consume();
    return fixy::fs::write_full(ctx, file.ref(), fixy::TextView{"1,5d00000000000001,1\n"}).is_ok();
}

// True when the open gives a store.
[[nodiscard]] bool opens(crucible::CipherOpenResult const& opened) { return opened.is_ok(); }

// True when the open gives no store, with the reason.
[[nodiscard]] bool refuses_with(crucible::CipherOpenResult const& opened, crucible::Cipher::OpenError reason) {
    return opened.match([](crucible::Cipher const&) { return false; },
                        [reason](crucible::Cipher::OpenRefusal const& given) { return given.reason() == reason; });
}

// True when the Cipher made the object directory of its root at path.
[[nodiscard]] bool has_objects(PathBuffer const& root) {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    return fixy::sanitize_absolute_path(fixy::mint_tagged<fixy::tags::source::External>(root.c_text().view()))
        .map_err([](fixy::PathTraversalError) noexcept { return foundation::os::Errno::einval; })
        .and_then([&ctx](fixy::AbsolutePath path) noexcept {
            return crucible::test::open_planned_root<fixy::fs::read_root_rights>(ctx, path);
        })
        .and_then([&ctx](fixy::fs::ReadRootHandle directory) noexcept {
            return fixy::fs::has_entry_at(ctx, directory.ref(), "objects");
        })
        .value_or(false);
}

// The directory of the scratch directory, opened by its absolute path as the
// root of a set of the test.
[[nodiscard]] fixy::fs::DirectoryHandle open_scratch(fixy::TestRunnerCtx const& ctx,
                                                     fixy::fs::TemporaryDirectory const& scratch) {
    return crucible::test::open_planned_root<fixy::fs::directory_rights>(
               ctx, fixy::sanitize_absolute_path(fixy::mint_tagged<fixy::tags::source::External>(scratch.path().view()))
                        .expect("the scratch path passes the sanitizer"))
        .expect("the scratch directory opens");
}

// A new absolute root of three levels opens in a current directory that
// does not open.
[[nodiscard]] int absolute_root_opens_from_an_unreadable_directory(fixy::fs::TemporaryDirectory const& scratch) {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    fixy::fs::DirectoryHandle const scratch_dir = open_scratch(ctx, scratch);
    if (fixy::fs::make_directory_at(ctx, scratch_dir.ref(), "unreadable").is_err()) {
        fixy::report(fixy::Sink::Err, "the unreadable directory was not made\n");
        return 1;
    }
    PathBuffer const root = joined(scratch.path().view(), "/absolute/first/second");
    if (!enter_unreadable(scratch, "unreadable")) {
        fixy::report(fixy::Sink::Err, "the test did not enter the unreadable directory\n");
        return 1;
    }
    crucible::CipherOpenResult const opened = open_cipher(root.c_text().view());
    bool const is_left = leave(scratch, "unreadable");
    if (!opens(opened) || !has_objects(root)) {
        fixy::report(fixy::Sink::Err, "the Cipher did not make its new absolute root\n");
        return 1;
    }
    if (!is_left) {
        fixy::report(fixy::Sink::Err, "the test did not leave the unreadable directory\n");
        return 1;
    }
    return 0;
}

// A relative root and a root with a ".." part are no sanitized absolute path,
// so no plan holds them and no store opens at them.
[[nodiscard]] int relative_root_has_no_key() {
    bool const is_relative_refused =
        fixy::sanitize_absolute_path(fixy::mint_tagged<fixy::tags::source::External>(fixy::TextView{"relative/a"}))
            .is_err();
    bool const is_climb_refused =
        fixy::sanitize_absolute_path(fixy::mint_tagged<fixy::tags::source::External>(fixy::TextView{"/a/../b"}))
            .is_err();
    if (!is_relative_refused || !is_climb_refused) {
        fixy::report(fixy::Sink::Err, "the sanitizer took a relative root or a root with a .. part\n");
        return 1;
    }
    return 0;
}

// A new root under a parent that is a link, as /home is a link to /var/home
// on an ostree host, opens in the target of the link: the mint of the set
// opens the longest existing prefix of the path of a made root with each
// ordinary link, and makes the missing parts beneath the target.
[[nodiscard]] int root_under_a_linked_parent_opens_in_its_target(fixy::fs::TemporaryDirectory const& scratch) {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    fixy::fs::DirectoryHandle const scratch_dir = open_scratch(ctx, scratch);
    if (fixy::fs::make_directory_at(ctx, scratch_dir.ref(), "target").is_err()
        || !make_link(scratch, LinkTarget{"target"}, LinkName{"linked"})) {
        fixy::report(fixy::Sink::Err, "the test did not make the linked parent\n");
        return 1;
    }
    crucible::CipherOpenResult const opened = open_below(scratch, "/linked/new/store");
    if (!opens(opened) || !fixy::fs::has_entry_at(ctx, scratch_dir.ref(), "target/new/store/objects").value_or(false)) {
        fixy::report(fixy::Sink::Err, "the Cipher did not open its root in the target of a linked parent\n");
        return 1;
    }
    return 0;
}

// A root that exists opens under a parent that the process can search and
// cannot read, because the open of the root reads the root alone.  For the
// root user the mode changes nothing, and the case also passes.
[[nodiscard]] int existing_root_opens_under_a_search_only_parent(fixy::fs::TemporaryDirectory const& scratch) {
    if (!opens(open_below(scratch, "/search_only/store"))) {
        fixy::report(fixy::Sink::Err, "the Cipher did not make the root under the search-only parent\n");
        return 1;
    }
    if (!set_mode(scratch, "search_only", DirectoryMode::search_only)) return 1;
    bool const is_open = opens(open_below(scratch, "/search_only/store"));
    if (!set_mode(scratch, "search_only", DirectoryMode::owner_all) || !is_open) {
        fixy::report(fixy::Sink::Err, "an existing root under a search-only parent does not open\n");
        return 1;
    }
    return 0;
}

// Each root that the open cannot make or open gives its reason, and the
// process goes on.
[[nodiscard]] int refused_roots_give_their_reasons(fixy::fs::TemporaryDirectory const& scratch) {
    using crucible::Cipher;
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    fixy::fs::DirectoryHandle const scratch_dir = open_scratch(ctx, scratch);

    // A part of the path is a link to a name that does not exist.  The open of
    // the prefix finds no such part, and the walk of the make meets the link
    // where it makes the part, as when a link appears between the tries of the
    // prefix.  The walk follows no link, so the link gives not_a_directory.
    if (!make_link(scratch, LinkTarget{"absent"}, LinkName{"dangling"})) return 1;
    if (!refuses_with(open_below(scratch, "/dangling/store"), Cipher::OpenError::not_a_directory)) {
        fixy::report(fixy::Sink::Err, "a root through a dangling link does not give not_a_directory\n");
        return 1;
    }

    // A root that the plan holds as an existing root and that does not
    // exist: the mint makes no part of it.
    if (!refuses_with(open_existing_below(scratch, "/never_made"), Cipher::OpenError::missing)) {
        fixy::report(fixy::Sink::Err, "an existing root that is missing does not give missing\n");
        return 1;
    }

    // A part of the path is a file.
    if (!make_file(ctx, scratch_dir, "plain")) return 1;
    if (!refuses_with(open_below(scratch, "/plain/store"), Cipher::OpenError::not_a_directory)) {
        fixy::report(fixy::Sink::Err, "a root under a file does not give not_a_directory\n");
        return 1;
    }

    // The root itself is a link, and the store opens in its target.
    if (fixy::fs::make_directory_at(ctx, scratch_dir.ref(), "real_root").is_err()
        || !make_link(scratch, LinkTarget{"real_root"}, LinkName{"root_link"})) {
        return 1;
    }
    if (!opens(open_below(scratch, "/root_link"))
        || !fixy::fs::has_entry_at(ctx, scratch_dir.ref(), "real_root/objects").value_or(false)) {
        fixy::report(fixy::Sink::Err, "a root that is a link does not open in its target\n");
        return 1;
    }

    // The process may not make a name in the parent.  The root user may.
    if (!is_root_user()) {
        if (fixy::fs::make_directory_at(ctx, scratch_dir.ref(), "locked").is_err()
            || !set_mode(scratch, "locked", DirectoryMode::read_and_search)) {
            return 1;
        }
        const bool is_refused = refuses_with(open_below(scratch, "/locked/store"), Cipher::OpenError::no_permission);
        if (!set_mode(scratch, "locked", DirectoryMode::owner_all) || !is_refused) {
            fixy::report(fixy::Sink::Err, "a root in a directory that the process may not write does not give "
                                          "no_permission\n");
            return 1;
        }
    }
    return 0;
}

// A root holds one open store.  Two owners would each give the next place of the
// log to a commit of their own, and a reopen skips the second one.  So each open
// beside an owner gives store_in_use: at the same path, through a link to the
// root, and in another process.  The end of the owner frees the root.
[[nodiscard]] int root_holds_one_open_store(fixy::fs::TemporaryDirectory const& scratch) {
    using crucible::Cipher;
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    auto const opens_in_a_child = [&ctx, &scratch] {
        return fixy::process::wait(fixy::process::spawn_child(ctx,
                                                              [&scratch] {
                                                                  if (!opens(open_below(scratch, "/one_store"))) {
                                                                      fixy::fatal("the root does not open");
                                                                  }
                                                              })
                                       .expect("the test starts a child"))
            .expect("the test waits for its child")
            .is_exit_with(0);
    };
    if (!make_link(scratch, LinkTarget{"one_store"}, LinkName{"one_store_link"})) return 1;
    {
        crucible::CipherOpenResult const owner = open_below(scratch, "/one_store");
        if (!opens(owner) || !refuses_with(open_below(scratch, "/one_store"), Cipher::OpenError::store_in_use)
            || !refuses_with(open_below(scratch, "/one_store_link"), Cipher::OpenError::store_in_use)) {
            fixy::report(fixy::Sink::Err, "a second store opened on the root of an open store\n");
            return 1;
        }
        if (opens_in_a_child()) {
            fixy::report(fixy::Sink::Err, "another process opened a store on the root of an open store\n");
            return 1;
        }
    }
    // A log that no open takes.  An open that reads it before the lock would give
    // log_not_framed beside the owner.
    fixy::fs::DirectoryHandle const scratch_dir = open_scratch(ctx, scratch);
    {
        crucible::CipherOpenResult const owner = open_below(scratch, "/one_store");
        if (!opens(owner) || !write_text_log(ctx, scratch_dir, "one_store/log")
            || !refuses_with(open_below(scratch, "/one_store"), Cipher::OpenError::store_in_use)) {
            fixy::report(fixy::Sink::Err, "a second open read the log of an open store\n");
            return 1;
        }
    }
    if (!refuses_with(open_below(scratch, "/one_store"), Cipher::OpenError::log_not_framed)
        || fixy::fs::unlink_at(ctx, scratch_dir.ref(), "one_store/log").is_err()) {
        fixy::report(fixy::Sink::Err, "the log of the test does not refuse the open after the owner\n");
        return 1;
    }
    if (!opens_in_a_child() || !opens(open_below(scratch, "/one_store"))) {
        fixy::report(fixy::Sink::Err, "the end of a store does not free its root\n");
        return 1;
    }
    fixy::TextView const text = Cipher::open_error_text(Cipher::OpenError::store_in_use);
    if (fixy::find(text, "in another process").is_none() || fixy::find(text, "lslocks").is_none()) {
        fixy::report(fixy::Sink::Err, "the text of store_in_use does not tell how to find the owner\n");
        return 1;
    }
    return 0;
}

// A lock that fails refuses the open, because nothing would keep a second store out.
// The report holds the errno: 37 is enolck, which a file system with no lock service
// gives.
[[nodiscard]] int root_with_a_failed_lock_is_refused(fixy::fs::TemporaryDirectory const& scratch) {
    using crucible::Cipher;
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    fixy::process::ChildReport const report =
        fixy::process::wait(
            fixy::process::spawn_child(
                ctx,
                [&ctx, &scratch] {
                    fixy::fs::DirectoryLockFaultScope const fault = fixy::fs::DirectoryLockFaultScope::arm(
                        ctx, fixy::fs::DirectoryLockCall::lock, foundation::os::Errno::enolck);
                    if (!refuses_with(open_below(scratch, "/no_lock"), Cipher::OpenError::root_not_lockable)) {
                        fixy::fatal("a store opened with no lock");
                    }
                })
                .expect("the test starts a child"))
            .expect("the test waits for its child");
    if (!report.is_exit_with(0) || fixy::find(report.output(), "fails with the errno 37\n").is_none()) {
        fixy::report(fixy::Sink::Err, "an open with a failed lock: {}\n", report.output());
        return 1;
    }
    return 0;
}

// The proc file system is not in the list of the local ones, so a root there
// gives root_not_local before the store reads or makes a file.  The text names
// the statement that opens such a root.
[[nodiscard]] int root_of_another_file_system_is_refused() {
    using crucible::Cipher;
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    fixy::fs::RootPlan plan{};
    Cipher::RootKey const key =
        plan.add<fixy::fs::directory_rights>(
                fixy::sanitize_absolute_path(fixy::mint_tagged<fixy::tags::source::External>(fixy::TextView{"/proc"}))
                    .expect("/proc is an absolute path"))
            .expect("the plan holds the root of the test");
    foundation::os::RootSet const roots = fixy::fs::mint_test_root_set(ctx, plan);
    if (!refuses_with(Cipher::open(ctx, ctx.cap().alloc, roots.ref(), key), Cipher::OpenError::root_not_local)) {
        fixy::report(fixy::Sink::Err, "a root under /proc does not give root_not_local\n");
        return 1;
    }
    fixy::TextView const text = Cipher::open_error_text(Cipher::OpenError::root_not_local);
    if (fixy::find(text, "LockReach::stated_one_machine_and_mount").is_none()
        || fixy::find(text, "for a container on a volume").is_none()) {
        fixy::report(fixy::Sink::Err, "the text of root_not_local does not tell how to open such a root\n");
        return 1;
    }
    return 0;
}

// A name below the root still opens beneath the root: a link at objects to a
// directory outside the root takes no object, and the store gives no hash.
[[nodiscard]] int name_below_the_root_cannot_escape(fixy::fs::TemporaryDirectory const& scratch) {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    fixy::fs::DirectoryHandle const scratch_dir = open_scratch(ctx, scratch);
    if (fixy::fs::make_directory_at(ctx, scratch_dir.ref(), "escape_root").is_err()
        || fixy::fs::make_directory_at(ctx, scratch_dir.ref(), "outside").is_err()
        || !make_link(scratch, LinkTarget{"outside"}, LinkName{"escape_root/objects"})) {
        fixy::report(fixy::Sink::Err, "the test did not make the escaping link\n");
        return 1;
    }
    crucible::Cipher cipher = open_below(scratch, "/escape_root").expect("a root whose objects is a link still opens");
    const auto view = cipher.mint_open_view(ctx);
    fixy::BumpArena<crucible::DagArena> arena =
        fixy::mint_bump_arena<crucible::DagArena>(fixy::Quantity<fixy::unit::Byte, std::size_t>{std::size_t{1} << 12});
    const crucible::DagRef<crucible::RegionNode> region =
        foundation::core::with_arena_frame(arena, [alloc = ctx.cap().alloc](auto& frame) noexcept {
            auto ops_run = crucible::make_op_run(alloc, frame, 1);
            // A plain View of an arena run: the View carries no brand of its arena.
            const fixy::View<crucible::TraceEntry> ops = ops_run.view();
            ops.get(0).expect("the region holds one op")->schema_hash = crucible::SchemaHash{0xE5C};
            return crucible::make_region(alloc, frame, ops_run).weaken();
        });
    const crucible::StoreResult stored = cipher.store(ctx, view, crucible::Cipher::content_addressed(region));
    if (!crucible::test::is_store_error(stored, crucible::StoreError::directory_failed)) {
        fixy::report(fixy::Sink::Err, "a store through a link at objects did not give directory_failed\n");
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    fixy::Result<fixy::fs::TemporaryDirectory, foundation::os::Errno> made =
        crucible::test::make_scratch_directory(ctx);
    if (made.is_err()) {
        fixy::report(fixy::Sink::Err, "[skipped] cannot make a scratch directory under /tmp\n");
        return 0;
    }
    fixy::fs::TemporaryDirectory const scratch = std::move(made).expect("the scratch directory is made");
    if (int const rc = absolute_root_opens_from_an_unreadable_directory(scratch); rc != 0) return rc;
    if (int const rc = root_under_a_linked_parent_opens_in_its_target(scratch); rc != 0) return rc;
    if (int const rc = existing_root_opens_under_a_search_only_parent(scratch); rc != 0) return rc;
    if (int const rc = relative_root_has_no_key(); rc != 0) return rc;
    if (int const rc = refused_roots_give_their_reasons(scratch); rc != 0) return rc;
    if (int const rc = root_holds_one_open_store(scratch); rc != 0) return rc;
    if (int const rc = root_of_another_file_system_is_refused(); rc != 0) return rc;
    if (int const rc = root_with_a_failed_lock_is_refused(scratch); rc != 0) return rc;
    if (int const rc = name_below_the_root_cannot_escape(scratch); rc != 0) return rc;
    return 0;
}
