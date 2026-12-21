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

#include "cipher_root.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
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

// True when the open gives a store.
[[nodiscard]] bool opens(crucible::CipherOpenResult const& opened) { return opened.is_ok(); }

// True when the open gives no store, with the reason.
[[nodiscard]] bool refuses_with(crucible::CipherOpenResult const& opened, crucible::Cipher::OpenError reason) {
    return opened.match([](crucible::Cipher const&) { return false; },
                        [reason](crucible::Cipher::OpenError given) { return given == reason; });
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
    const crucible::ContentHash stored = cipher.store(ctx, view, crucible::Cipher::content_addressed(region));
    if (static_cast<bool>(stored)) {
        fixy::report(fixy::Sink::Err, "a store through a link at objects gave a hash\n");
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
    if (int const rc = name_below_the_root_cannot_escape(scratch); rc != 0) return rc;
    return 0;
}
