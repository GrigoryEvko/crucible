// The status of a file and the change of its rights (file_status, file_status_at
// and set_file_rights of fixy/os/Fs.h).
//
// The two status doors give the same status of one file.  The rights of one file
// go to another file with each permission bit, also with bits that the mask of
// the process takes from a new file.  A process that may not set the group gives
// the group of the file no permission.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace fs = ::fixy::fs;
using ::foundation::os::Errno;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{::foundation::effects::testing::test()};

[[nodiscard]] fs::TemporaryDirectory make_owner() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

// Puts a file of the five characters "bytes" at name under dir.
void put_file(fs::TemporaryDirectory const& dir, fixy::CText name) {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(kCtx, roots.ref()).expect("the set of the test holds the proc root");
    CRUCIBLE_TEST_ASSERT(
        kCtx,
        fs::replace_file_at<fs::atomicity::Rename>(kCtx, proc.ref(), dir.ref(), name, fixy::TextView{"bytes"}).is_ok());
}

// A file with no name under dir, which only its owner reads.
[[nodiscard]] fs::TemporaryFile make_file(fs::TemporaryDirectory const& dir) {
    return fs::mint_temporary_file_at(kCtx, dir.ref()).expect("the test makes a file").consume();
}

// True when the two statuses tell the same of one file.
[[nodiscard]] bool is_same(fs::FileStatus const& left, fs::FileStatus const& right) {
    return left.identity == right.identity && left.size == right.size && left.owner == right.owner
        && left.group == right.group && left.permissions == right.permissions;
}

// The status by the path and by the open file is the same.  Another file has
// another identity, and a name with no entry gives enoent.
void check_reads_the_status() {
    fs::TemporaryDirectory const dir = make_owner();
    put_file(dir, "first");
    put_file(dir, "second");
    fs::FileOf<fs::read_only> const file =
        fs::mint_file_at<fs::read_only>(kCtx, dir.ref(), "first").expect("the test opens its file").consume();
    fs::FileStatus const by_file = fs::file_status(kCtx, file.ref()).expect("the status reads");
    fs::FileStatus const by_path = fs::file_status_at(kCtx, dir.ref(), "first").expect("the status reads");
    CRUCIBLE_TEST_ASSERT(kCtx, is_same(by_file, by_path) && by_path.size == fs::FileOffset{5});
    CRUCIBLE_TEST_ASSERT(kCtx, fs::file_size(kCtx, file.ref()).is_ok_and([&by_path](fs::FileOffset const& size) {
        return size == by_path.size;
    }));
    fs::FileStatus const other = fs::file_status_at(kCtx, dir.ref(), "second").expect("the status reads");
    CRUCIBLE_TEST_ASSERT(kCtx, other.identity != by_path.identity);
    CRUCIBLE_TEST_ASSERT(kCtx, fs::file_status_at(kCtx, dir.ref(), "third").is_err_and([](Errno const& error) {
        return error == Errno::enoent;
    }));
}

// The rights of a status go to a file with each bit.  The mask of a process takes
// bits only from a new file, so a mode with each write bit goes over too.
void check_takes_each_permission_bit() {
    fs::TemporaryDirectory const dir = make_owner();
    fs::TemporaryFile const file = make_file(dir);
    fs::FileStatus const before = fs::file_status(kCtx, file.ref()).expect("the status reads");
    CRUCIBLE_TEST_ASSERT(kCtx, before.permissions == fs::FilePermissions{0600U});
    for (std::uint32_t const bits : fixy::FixedArray<std::uint32_t, 4>{0644U, 0666U, 0777U, 0600U}) {
        fs::FileStatus wanted = before;
        wanted.permissions = fs::FilePermissions{bits};
        CRUCIBLE_TEST_ASSERT(kCtx, fs::set_file_rights(kCtx, file.ref(), wanted).is_ok());
        CRUCIBLE_TEST_ASSERT(kCtx, is_same(fs::file_status(kCtx, file.ref()).expect("the status reads"), wanted));
    }
}

// A process that may not give a file the group of the status gives the group of
// the file no permission, because it is another group.
void check_gives_no_right_to_another_group() {
    fs::TemporaryDirectory const dir = make_owner();
    fs::TemporaryFile const file = make_file(dir);
    fs::FileStatus wanted = fs::file_status(kCtx, file.ref()).expect("the status reads");
    wanted.group = fs::GroupId{0xFFFFFFF0U};
    wanted.permissions = fs::FilePermissions{0664U};
    fs::GivenRights const given = fs::set_file_rights(kCtx, file.ref(), wanted).expect("the owner is the same");
    fs::FileStatus const taken = fs::file_status(kCtx, file.ref()).expect("the status reads");
    // A process of root may set each group.
    bool const has_group = given == fs::GivenRights::each_right;
    CRUCIBLE_TEST_ASSERT(kCtx, has_group == (taken.group == wanted.group));
    CRUCIBLE_TEST_ASSERT(kCtx, taken.permissions == fs::FilePermissions{has_group ? 0664U : 0604U});
}

// Two files have the same rights only with the same owner, group and permission bits.
void check_compares_each_right() {
    fs::FileStatus const first{
        .owner = fixy::process::UserId{1U}, .group = fs::GroupId{2U}, .permissions = fs::FilePermissions{0640U}};
    fs::FileStatus other_owner = first;
    other_owner.owner = fixy::process::UserId{3U};
    fs::FileStatus other_group = first;
    other_group.group = fs::GroupId{3U};
    fs::FileStatus other_bits = first;
    other_bits.permissions = fs::FilePermissions{0600U};
    CRUCIBLE_TEST_ASSERT(kCtx, fs::has_same_rights(first, first) && !fs::has_same_rights(first, other_owner)
                                   && !fs::has_same_rights(first, other_group)
                                   && !fs::has_same_rights(first, other_bits));
}

// A process that may not give a file the owner of the status gets an error, and the
// file keeps its owner, its group and its permission bits.
void check_refuses_another_owner() {
    fs::TemporaryDirectory const dir = make_owner();
    fs::TemporaryFile const file = make_file(dir);
    fs::FileStatus const before = fs::file_status(kCtx, file.ref()).expect("the status reads");
    fs::FileStatus wanted = before;
    wanted.owner = fixy::process::UserId{0xFFFFFFF0U};
    wanted.permissions = fs::FilePermissions{0644U};
    bool const is_given = fs::set_file_rights(kCtx, file.ref(), wanted).is_ok();
    // A process of root may give each owner.
    fs::FileStatus const taken = fs::file_status(kCtx, file.ref()).expect("the status reads");
    CRUCIBLE_TEST_ASSERT(kCtx, is_same(taken, is_given ? wanted : before));
}

}  // namespace

int main() {
    check_reads_the_status();
    check_takes_each_permission_bit();
    check_gives_no_right_to_another_group();
    check_refuses_another_owner();
    check_compares_each_right();
    fixy::report(fixy::Sink::Out, "test_os_file_rights: passed\n");
    return 0;
}
