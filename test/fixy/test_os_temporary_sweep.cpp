// The sweep of the temporary trees of fixy/os/Fs.h (the sweep).
//
// The setup test test_os_temporary_sweep_setup makes the directory
// temporary_sweep_fixture, and CMake sets TMPDIR to it, which the test
// launcher gives as the reserved argument --crucible-temporary-directory.  The
// fixture holds a
// tree of an ended process of the pid namespace of the test, a tree of another
// namespace, a tree of a name of two numbers, a link of the form to a
// directory, a file of the form, and directories of names that do not have the
// form.  The test adds a tree of a child that it did not wait for and a tree
// of its own mint.
//
// The first sweep removes only the tree of the ended process of the namespace
// of the test.  The tree of another namespace, the tree of two numbers, the
// link, the target of the link, the file, each other name, the tree of the
// child and the tree of the mint stay.  After the wait for the child, a second
// sweep removes the tree of the child.  Then the test adds 600 directories of
// names that do not have the form and the trees of three more ended
// processes, and a third sweep removes only the three trees.  Only this test
// uses the fixture, so the counts of each report are exact.

#include "../scratch_dir.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Args.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace fp = ::fixy::process;
namespace src = ::fixy::tags::source;

using Path = ::foundation::os::PathText<::fixy::kPathBytes>;

// The context of each door of the test: the file calls, the identity reads
// and the child door.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// The parts after the id of the namespace of the test of the names
// crucible-NAMESPACE... of the fixture that each sweep keeps.
constexpr ::fixy::FixedArray<::fixy::CText, 9> kKeptSuffixes{
    "-4194305-2",   "-4194305-6",    "-4194305-007", "-0x400001-1",   "-4194305",
    "-4194305-3-4", "-4294967296-1", "-0-1",         "-2147483648-1",
};

// The names of the fixture that each sweep keeps and that hold no id of the
// namespace of the test.
constexpr ::fixy::FixedArray<::fixy::CText, 4> kKeptPlainNames{
    "target",
    "target/keep",
    "crucible-4194305-1",
    "crucible-18446744073709551616-4194305-1",
};

[[nodiscard]] fixy::AbsolutePath sanitized(fixy::TextView text) {
    return fixy::sanitize_absolute_path(fixy::mint_tagged<src::External>(text))
        .expect("each test path passes the sanitizer");
}

// True when an entry is at the absolute path: the entry check of its final
// name beneath its directory part, which a set of the test plans as a root.
[[nodiscard]] bool holds_path(fixy::CText path) {
    fs::FinalPath const split = fs::split_final_path(sanitized(path.view())).expect("the path names a final entry");
    return ::crucible::test::open_planned_root<fs::read_root_rights>(kCtx, split.parent)
        .and_then([&split](fs::ReadRootHandle directory) noexcept {
            return fs::has_entry_at(kCtx, directory.ref(), split.name.c_text());
        })
        .value_or(false);
}

// The path of the fixture directory, which CMake gives as TMPDIR, and the
// test launcher as the reserved argument --crucible-temporary-directory.
[[nodiscard]] Path fixture_path() {
    Path host{};
    fixy::os::reserved_temporary_directory().match(
        [&host](fixy::os::DirectoryPath checked) {
            host.append(checked.c_text()).expect("the path of the reserved argument fits a path");
        },
        [] {
            fixy::fatal("test_os_temporary_sweep: the test launcher gives the fixture directory as the reserved "
                        "argument --crucible-temporary-directory");
        });
    return host;
}

// The fixture directory.
[[nodiscard]] fs::DirectoryHandle open_fixture() {
    Path const host = fixture_path();
    return ::crucible::test::open_planned_root<fs::directory_rights>(kCtx, sanitized(host.c_text().view()))
        .expect("the setup test made the fixture");
}

// The name of the text before, the decimal digits of the namespace and the
// text after.
[[nodiscard]] Path name_with_space(fixy::TextView before, fp::PidNamespaceId space, fixy::CText after) {
    Path name{};
    name.append(before).expect("the name fits a path");
    name.append_decimal(std::to_underlying(space)).expect("the name fits a path");
    name.append(after).expect("the name fits a path");
    return name;
}

// The name of a tree of the mint for the process of the namespace:
// crucible-NAMESPACE-PROCESS-0.
[[nodiscard]] Path tree_name_of(fp::PidNamespaceId space, fp::ProcessId process) {
    Path name = name_with_space(fixy::TextView{"crucible-"}, space, "-");
    name.append_decimal(std::to_underlying(process)).expect("the name fits a path");
    name.append(fixy::TextView{"-0"}).expect("the name fits a path");
    return name;
}

// True when an entry is at path under dir.  An error counts as an entry, so a
// check that an entry is gone fails on it.
[[nodiscard]] bool holds_entry(fs::DirectoryRef<fs::directory_rights> dir, fixy::CText path) {
    return fs::has_entry_at(kCtx, dir, path).value_or(true);
}

// True when no entry is at path under dir.  An error counts as no entry, so a
// check that an entry stays fails on it.
[[nodiscard]] bool lacks_entry(fs::DirectoryRef<fs::directory_rights> dir, fixy::CText path) {
    return !fs::has_entry_at(kCtx, dir, path).value_or(false);
}

[[nodiscard]] bool lacks_entry(fs::DirectoryRef<fs::directory_rights> dir, Path const& path) {
    return lacks_entry(dir, path.c_text());
}

// The count of the kept names that are gone, or zero.
[[nodiscard]] std::size_t count_missing_kept(fs::DirectoryRef<fs::directory_rights> dir, fp::PidNamespaceId space) {
    fp::PidNamespaceId const other{std::to_underlying(space) + 1};
    std::size_t missing = 0;
    for (fixy::CText const suffix : kKeptSuffixes) {
        if (lacks_entry(dir, name_with_space(fixy::TextView{"crucible-"}, space, suffix))) ++missing;
    }
    for (fixy::CText const name : kKeptPlainNames) {
        if (lacks_entry(dir, name)) ++missing;
    }
    if (lacks_entry(dir, name_with_space(fixy::TextView{"crucible-0"}, space, "-4194305-1"))) ++missing;
    if (lacks_entry(dir, name_with_space(fixy::TextView{"scratch-"}, space, "-4194305-5"))) ++missing;
    if (lacks_entry(dir, name_with_space(fixy::TextView{"crucible-"}, other, "-4194305-1/inner/file"))) ++missing;
    if (lacks_entry(dir, "crucible-4194305-1/inner/file")) ++missing;
    return missing;
}

// The count of the plain directories of the sweep of many entries.  One
// buffer of records holds about 128 of their names, so the listing reads the
// fixture in more than one call while the sweep removes entries.
constexpr std::size_t kPlainEntries = 600;

// The fixture holds kPlainEntries directories of names that do not have the
// form, and the trees of three ended processes of the namespace of the test.
// The sweep has no bound, so it removes the three trees among them, and each
// other entry stays.
[[nodiscard]] int check_sweep_of_many_entries(::foundation::os::RootSetRef const& roots,
                                              fs::DirectoryRef<fs::directory_rights> fixture,
                                              fp::PidNamespaceId space) {
    Path last_plain{};
    for (std::size_t index = 0; index < kPlainEntries; ++index) {
        Path plain{};
        plain.append(fixy::TextView{"plain-"}).expect("the name fits a path");
        plain.append_decimal(index).expect("the name fits a path");
        if (fs::make_directory_at(kCtx, fixture, plain.c_text()).is_err()) return 15;
        last_plain = plain;
    }
    // The counts 11 to 13 are no count of a name of the fixture.
    Path const ended_first = name_with_space(fixy::TextView{"crucible-"}, space, "-4194305-11");
    Path const ended_second = name_with_space(fixy::TextView{"crucible-"}, space, "-4194305-12");
    Path const ended_third = name_with_space(fixy::TextView{"crucible-"}, space, "-4194305-13");
    bool const are_made = fs::make_directory_at(kCtx, fixture, ended_first.c_text()).is_ok()
                       && fs::make_directory_at(kCtx, fixture, ended_second.c_text()).is_ok()
                       && fs::make_directory_at(kCtx, fixture, ended_third.c_text()).is_ok();
    if (!are_made) return 16;
    fs::SweepReport const third = fs::sweep_temporary_directories(kCtx, roots).expect("the sweep lists the fixture");
    if (third.removed != 3 || third.failed != 0) return 17;
    if (!lacks_entry(fixture, ended_first) || !lacks_entry(fixture, ended_second)
        || !lacks_entry(fixture, ended_third)) {
        return 18;
    }
    if (!holds_entry(fixture, "plain-0") || !holds_entry(fixture, last_plain.c_text())) return 19;
    if (count_missing_kept(fixture, space) != 0) return 20;
    return 0;
}

[[nodiscard]] int check_sweep() {
    // The tmp root of the set is the fixture, the reserved argument of the
    // temporary directory.
    ::foundation::os::RootSet const set = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    ::foundation::os::RootSetRef const roots = set.ref();
    fp::PidNamespaceId const space = fs::read_pid_namespace(kCtx, roots).expect("the test reads its pid namespace");
    Path const ended_tree = name_with_space(fixy::TextView{"crucible-"}, space, "-4194305-1");
    Path ended_file = ended_tree;
    ended_file.append(fixy::TextView{"/inner/file"}).expect("the path fits a path");
    fs::DirectoryHandle const fixture = open_fixture();
    if (!holds_entry(fixture.ref(), ended_file.c_text())) return 1;
    if (count_missing_kept(fixture.ref(), space) != 0) return 2;

    fp::Child child = fp::spawn_child(kCtx, [] noexcept {}).expect("the test starts a child");
    Path const child_tree = tree_name_of(space, child.id());
    if (fs::make_directory_at(kCtx, fixture.ref(), child_tree.c_text()).is_err()) return 3;
    fs::TemporaryDirectory const own =
        std::move(fs::mint_temporary_directory(kCtx, roots).expect("the mint makes a tree")).consume();
    Path own_path{};
    own_path.append(own.path().c_text()).expect("the path of the mint fits a path");
    // The mint names its tree with the namespace that the door reads, which is
    // the namespace of the names of the setup test.
    Path const own_name = name_with_space(fixy::TextView{"/crucible-"}, space, "-");
    Path own_prefix = fixture_path();
    own_prefix.append(own_name.c_text()).expect("the prefix fits a path");
    own_prefix.append_decimal(std::to_underlying(fp::current_process(kCtx))).expect("the prefix fits a path");
    own_prefix.append('-').expect("the prefix fits a path");
    if (!fixy::starts_with(own_path.c_text().view(), own_prefix.c_text().view())) return 14;

    // The child is not waited for, so it holds its id and its tree stays.
    fs::SweepReport const first = fs::sweep_temporary_directories(kCtx, roots).expect("the sweep lists the fixture");
    if (first.removed != 1 || first.failed != 0) return 4;
    if (holds_entry(fixture.ref(), ended_tree.c_text())) return 5;
    if (count_missing_kept(fixture.ref(), space) != 0) return 6;
    if (!holds_entry(fixture.ref(), child_tree.c_text())) return 7;
    if (!holds_path(own_path.c_text())) return 8;

    // After the wait the id of the child is gone, so its tree goes.
    fp::ChildReport const report = fp::wait(std::move(child)).expect("the test waits for its child");
    if (!report.is_exit_with(0)) return 9;
    fs::SweepReport const second = fs::sweep_temporary_directories(kCtx, roots).expect("the sweep lists the fixture");
    if (second.removed != 1 || second.failed != 0) return 10;
    if (holds_entry(fixture.ref(), child_tree.c_text())) return 11;
    if (count_missing_kept(fixture.ref(), space) != 0) return 12;
    if (!holds_path(own_path.c_text())) return 13;
    return check_sweep_of_many_entries(roots, fixture.ref(), space);
}

}  // namespace

int main() {
    int const failed = check_sweep();
    if (failed != 0) {
        fixy::report(fixy::Sink::Err, "test_os_temporary_sweep: check {} failed\n", failed);
        return failed;
    }
    fixy::report(fixy::Sink::Out, "test_os_temporary_sweep: passed\n");
    return 0;
}
