// The root set of foundation/os/RootSet.h and its typed face in fixy/os/Fs.h
// (the root set).
//
// The cases read the host roots of a set, locate paths beneath proc and open
// them, refuse a path under no root, a right that a root lacks and a root
// whose open failed, take the deepest of two nested roots, refuse a link that
// leaves a root, keep a RootedPath and a key to their own set, give a Handle
// of a root, give the child of a full root the rights to make a directory,
// make a made root beneath the longest existing prefix of its path, follow an
// ordinary link of the path of a root and refuse a magic link, bound the roots
// of a plan and their paths, and end the process at the end of a set that a
// borrow still holds.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/RootSet.h>

#include <cstddef>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace os = ::foundation::os;
namespace src = ::fixy::tags::source;
using ::foundation::os::Errno;
using ::foundation::os::HostRoot;
using ::foundation::os::RootRefusal;

using Path = os::PathText<::fixy::kPathBytes>;
using ReadFile = fs::FileOf<fs::read_only>;
using WriteTruncate = ::fixy::atom::fs::mode<fs::open_mode::WriteTruncate>;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// The text of the fatal end of a set that a borrow holds.
constexpr ::fixy::TextView kLentEndText{"a root set ends while a borrow of it lives"};

[[nodiscard]] fixy::AbsolutePath sanitized(fixy::TextView text) {
    return fixy::sanitize_absolute_path(fixy::mint_tagged<src::External>(text))
        .expect("each test path passes the sanitizer");
}

// The path of the entry name under the directory of owner.
[[nodiscard]] fixy::AbsolutePath path_under(fs::TemporaryDirectory const& owner, fixy::TextView name) {
    Path path{};
    path.append(owner.path().view()).expect("the path of the owner fits a path");
    path.append('/').expect("the slash fits a path");
    path.append(name).expect("the name fits a path");
    return sanitized(path.c_text().view());
}

// A new temporary directory under the tmp root of a set of the test.
[[nodiscard]] fs::TemporaryDirectory make_owner() {
    os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

// True when the RootedPath of a locate of text with the rights Needed names
// slot and the part part.
template <::fixy::os::RightSet Needed>
[[nodiscard]] bool locates(os::RootSetRef const& roots, fixy::TextView text, os::RootSlot slot, fixy::TextView part) {
    return fs::locate<Needed>(roots, sanitized(text)).is_ok_and([slot, part](fs::RootedPath<Needed> const& rooted) {
        return rooted.slot().raw() == slot.raw() && rooted.part().view() == part;
    });
}

// True when a locate of text with the rights Needed gives refusal.
template <::fixy::os::RightSet Needed>
[[nodiscard]] bool refuses(os::RootSetRef const& roots, fixy::TextView text, RootRefusal refusal) {
    return fs::locate<Needed>(roots, sanitized(text)).is_err_and([refusal](RootRefusal const& given) {
        return given == refusal;
    });
}

// The error of an open of the file that a locate of text gives, or no error.
[[nodiscard]] fixy::Option<Errno> open_error_of(os::RootSetRef const& roots, fixy::TextView text) {
    return fs::locate<fs::read_root_rights>(roots, sanitized(text))
        .match(
            [](fs::RootedPath<fs::read_root_rights> rooted) -> fixy::Option<Errno> {
                return fs::mint_file_at<fs::read_only>(kCtx, rooted)
                    .match(
                        [](fixy::Linear<ReadFile> opened) -> fixy::Option<Errno> {
                            static_cast<void>(std::move(opened).consume());
                            return fixy::none;
                        },
                        [](Errno error) -> fixy::Option<Errno> { return fixy::some(error); });
            },
            [](RootRefusal refusal) -> fixy::Option<Errno> { return fixy::some(os::error_of(refusal)); });
}

// True when the open of the file that a locate of text gives succeeds.
[[nodiscard]] bool opens(os::RootSetRef const& roots, fixy::TextView text) {
    return open_error_of(roots, text).is_none();
}

// True when the open of the file that a locate of text gives fails with
// expected.
[[nodiscard]] bool fails_with(os::RootSetRef const& roots, fixy::TextView text, Errno expected) {
    return open_error_of(roots, text).is_some_and([expected](Errno const& given) { return given == expected; });
}

// The host roots fill the first slots of each set: proc, dev and sys, and the
// temporary directory of the host, each with its canonical path.
[[nodiscard]] int check_host_roots() {
    os::RootSet const set = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    os::RootSetRef const roots = set.ref();
    if (roots.root_count() != os::kHostRoots) return 1;
    if (roots.path_of(os::slot_of(HostRoot::proc)).view() != fixy::TextView{"/proc"}) return 2;
    if (roots.path_of(os::slot_of(HostRoot::dev)).view() != fixy::TextView{"/dev"}) return 3;
    if (roots.path_of(os::slot_of(HostRoot::sys)).view() != fixy::TextView{"/sys"}) return 4;
    // The test runs with no reserved argument of a temporary directory, or
    // with one of a canonical path.
    ::fixy::Option<::fixy::os::DirectoryPath> const reserved = ::fixy::os::reserved_temporary_directory();
    fixy::TextView const host =
        reserved.match([](::fixy::os::DirectoryPath const& checked) { return checked.c_text().view(); },
                       [] { return fixy::TextView{"/tmp"}; });
    if (roots.path_of(os::slot_of(HostRoot::tmp)).view() != host) return 5;
    if (roots.number_of(os::slot_of(HostRoot::proc)).is_err()) return 6;
    if (roots.number_of(os::slot_of(HostRoot::tmp)).is_err()) return 7;
    return 0;
}

// A plan that names a temporary directory gives the set that directory as
// its tmp root, in place of the reserved argument and of /tmp, in each of the
// two mints.  A later name replaces an earlier one.
[[nodiscard]] int check_named_temporary_root() {
    fs::RootPlan plan{};
    plan.name_temporary_root(sanitized("/proc/self"));
    plan.name_temporary_root(sanitized("/dev"));
    os::RootSet const test_set = fs::mint_test_root_set(kCtx, plan);
    os::RootSetRef const test_roots = test_set.ref();
    if (test_roots.path_of(os::slot_of(HostRoot::tmp)).view() != fixy::TextView{"/dev"}) return 11;
    if (test_roots.number_of(os::slot_of(HostRoot::tmp)).is_err()) return 12;
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    os::RootSet const set = fs::mint_root_set(startup, plan);
    os::RootSetRef const named_roots = set.ref();
    if (named_roots.path_of(os::slot_of(HostRoot::tmp)).view() != fixy::TextView{"/dev"}) return 13;
    os::RootSet const plain = fs::mint_root_set(startup, fs::RootPlan{});
    os::RootSetRef const plain_roots = plain.ref();
    if (plain_roots.path_of(os::slot_of(HostRoot::tmp)).view() != fixy::TextView{"/tmp"}) return 14;
    return 0;
}

// A path beneath proc locates to proc with the part beneath it, in its
// canonical form, and its file opens beneath the number of proc.  The root
// itself locates to the part ".".
[[nodiscard]] int check_locate_beneath_proc() {
    os::RootSet const set = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    os::RootSetRef const roots = set.ref();
    os::RootSlot const proc = os::slot_of(HostRoot::proc);
    if (!locates<fs::read_root_rights>(roots, "/proc/self/status", proc, "self/status")) return 11;
    if (!locates<fs::read_root_rights>(roots, "/proc//self/./status/", proc, "self/status")) return 12;
    if (!locates<fs::read_root_rights>(roots, "/proc", proc, ".")) return 13;
    if (!opens(roots, "/proc/self/status")) return 14;
    bool const is_listed = fs::locate<fs::read_root_rights>(roots, sanitized("/proc"))
                               .is_ok_and([](fs::RootedPath<fs::read_root_rights> const& rooted) {
                                   return fs::open_directory_at(kCtx, rooted).is_ok();
                               });
    if (!is_listed) return 15;
    // A path that only starts with the characters of a root is no path beneath it.
    if (!refuses<fs::read_root_rights>(roots, "/process/status", RootRefusal::outside_every_root)) return 16;
    return 0;
}

// A path under no root gives exdev, a right that the root lacks gives
// eacces, and a root whose open failed gives enoent.
[[nodiscard]] int check_refusals() {
    fs::RootPlan plan{};
    fs::RootKey<fs::read_root_rights> const absent =
        plan.add<fs::read_root_rights>(sanitized("/the-root-set-test-names-no-such-root"))
            .expect("the plan holds the root");
    os::RootSet const set = fs::mint_test_root_set(kCtx, plan);
    os::RootSetRef const roots = set.ref();
    if (!refuses<fs::read_root_rights>(roots, "/etc/hostname", RootRefusal::outside_every_root)) return 21;
    if (!fails_with(roots, "/etc/hostname", Errno::exdev)) return 22;
    if (!refuses<fs::directory_rights>(roots, "/proc/self/status", RootRefusal::lacks_rights)) return 23;
    if (!refuses<fs::read_root_rights>(roots, "/the-root-set-test-names-no-such-root/file", RootRefusal::root_absent)) {
        return 24;
    }
    bool const is_absent = fs::open_root<fs::read_root_rights>(kCtx, roots, absent).is_err_and([](Errno const& error) {
        return error == Errno::enoent;
    });
    if (!is_absent) return 25;
    return 0;
}

// Of two nested roots, the deeper one takes each path beneath it, with its
// own rights, and the outer one takes each other path beneath it.
[[nodiscard]] int check_nested_roots() {
    fs::TemporaryDirectory const owner = make_owner();
    if (fs::make_directory_at(kCtx, owner.ref(), "inner").is_err()) return 31;
    fs::RootPlan plan{};
    fs::RootKey<fs::directory_rights> const outer =
        plan.add<fs::directory_rights>(sanitized(owner.path().view())).expect("the plan holds the outer root");
    fs::RootKey<fs::read_root_rights> const inner =
        plan.add<fs::read_root_rights>(path_under(owner, "inner")).expect("the plan holds the inner root");
    os::RootSet const set = fs::mint_test_root_set(kCtx, plan);
    os::RootSetRef const roots = set.ref();
    Path inner_file{};
    inner_file.append(path_under(owner, "inner/file").value().c_text().view()).expect("the path fits");
    Path outer_file{};
    outer_file.append(path_under(owner, "other/file").value().c_text().view()).expect("the path fits");
    if (!locates<fs::read_root_rights>(roots, inner_file.c_text().view(), inner.slot(), "file")) return 32;
    if (!locates<fs::directory_rights>(roots, outer_file.c_text().view(), outer.slot(), "other/file")) return 33;
    // The deeper root decides, so its lack of the create right refuses a path
    // beneath it, although the outer root holds that right.
    if (!refuses<fs::directory_rights>(roots, inner_file.c_text().view(), RootRefusal::lacks_rights)) return 34;
    return 0;
}

// A magic link of proc that leads out of the root is refused, as each open
// beneath a directory refuses it.
[[nodiscard]] int check_link_leaves_no_root() {
    os::RootSet const set = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    os::RootSetRef const roots = set.ref();
    if (!fails_with(roots, "/proc/self/root/etc/hostname", Errno::eloop)) return 41;
    return 0;
}

// A RootedPath opens beneath the number of the set that gave it, and a key of
// one plan names no root of a set of another plan.  The key of a host root
// works with each set.
[[nodiscard]] int check_paths_and_keys_keep_their_set() {
    fs::TemporaryDirectory const owner = make_owner();
    if (fs::make_directory_at(kCtx, owner.ref(), "a").is_err()) return 51;
    if (fs::make_directory_at(kCtx, owner.ref(), "b").is_err()) return 52;
    bool const is_made = fs::mint_file_at<WriteTruncate>(kCtx, owner.ref(), "a/file")
                             .match(
                                 [](fixy::Linear<fs::FileOf<WriteTruncate>> opened) {
                                     static_cast<void>(std::move(opened).consume());
                                     return true;
                                 },
                                 [](Errno) { return false; });
    if (!is_made) return 53;
    fs::RootPlan plan_a{};
    fs::RootKey<fs::read_root_rights> const key_a =
        plan_a.add<fs::read_root_rights>(path_under(owner, "a")).expect("the plan holds the root");
    fs::RootPlan plan_b{};
    static_cast<void>(plan_b.add<fs::read_root_rights>(path_under(owner, "b")).expect("the plan holds the root"));
    os::RootSet const set_a = fs::mint_test_root_set(kCtx, plan_a);
    os::RootSet const set_b = fs::mint_test_root_set(kCtx, plan_b);
    Path file_a{};
    file_a.append(path_under(owner, "a/file").value().c_text().view()).expect("the path fits");
    Path file_b{};
    file_b.append(path_under(owner, "b/file").value().c_text().view()).expect("the path fits");
    // The two RootedPaths name the same slot and the same part.  The one of the
    // set of a opens the file beneath its root, and the one of the set of b
    // finds no file beneath its own root.
    if (!locates<fs::read_root_rights>(set_a.ref(), file_a.c_text().view(), key_a.slot(), "file")) return 54;
    if (!locates<fs::read_root_rights>(set_b.ref(), file_b.c_text().view(), key_a.slot(), "file")) return 55;
    if (!opens(set_a.ref(), file_a.c_text().view())) return 56;
    if (!fails_with(set_b.ref(), file_b.c_text().view(), Errno::enoent)) return 50;
    bool const is_foreign =
        fs::open_root<fs::read_root_rights>(kCtx, set_b.ref(), key_a).is_err_and([](Errno const& error) {
            return error == Errno::ebadf;
        });
    if (!is_foreign) return 57;
    if (fs::open_root<fs::read_root_rights>(kCtx, set_a.ref(), key_a).is_err()) return 58;
    constexpr auto proc_key = fs::host_root_key<HostRoot::proc>();
    if (fs::open_root<fs::read_root_rights>(kCtx, set_b.ref(), proc_key).is_err()) return 59;
    return 0;
}

// open_root gives a Handle of a root with the rights of the key or fewer,
// which outlives the set.
[[nodiscard]] int check_open_root() {
    fs::ReadRootHandle const proc = [] {
        os::RootSet const set = fs::mint_test_root_set(kCtx, fs::RootPlan{});
        return fs::open_root<fs::read_root_rights>(kCtx, set.ref(), fs::host_root_key<HostRoot::proc>())
            .expect("the duplicate of proc opens");
    }();
    bool const has_self = fs::has_entry_at(kCtx, proc.ref(), "self").value_or(false);
    if (!has_self) return 61;
    return 0;
}

// A directory that open_directory_at opens holds the rights of the root or of
// the directory that it opens beneath.  The child of a root with each right
// of a directory still makes a directory, through both forms of the open.
[[nodiscard]] int check_child_keeps_the_rights_of_its_root() {
    fs::TemporaryDirectory const owner = make_owner();
    if (fs::make_directory_at(kCtx, owner.ref(), "child").is_err()) return 81;
    fs::RootPlan plan{};
    static_cast<void>(plan.add<fs::directory_rights>(sanitized(owner.path().view())).expect("the plan holds the root"));
    os::RootSet const set = fs::mint_test_root_set(kCtx, plan);
    bool const is_made_beneath_root =
        fs::locate<fs::directory_rights>(set.ref(), path_under(owner, "child"))
            .match(
                [](fs::RootedPath<fs::directory_rights> rooted) {
                    return fs::open_directory_at(kCtx, rooted).is_ok_and([](fs::DirectoryHandle const& child) {
                        return fs::make_directory_at(kCtx, child.ref(), "made").is_ok();
                    });
                },
                [](RootRefusal) { return false; });
    if (!is_made_beneath_root) return 82;
    bool const is_made_beneath_directory =
        fs::open_directory_at(kCtx, owner.ref(), "child").is_ok_and([](fs::DirectoryHandle const& child) {
            return fs::make_directory_at(kCtx, child.ref(), "made/inner").is_ok();
        });
    if (!is_made_beneath_directory) return 83;
    if (!fs::has_entry_at(kCtx, owner.ref(), "child/made/inner").value_or(false)) return 84;
    return 0;
}

// A made root of a plan has each missing part of its path made beneath the
// longest existing prefix of the path, and the set opens it.  A root of the
// plan that its open does not find stays absent, and nothing makes it.  The
// open of a root follows an ordinary link, such as /proc/self at the last part
// of its path, and no magic link of proc.  So a root at /proc/self/fd/N of an
// open directory, and a made root beneath it, give eloop: no root comes from
// a descriptor.
[[nodiscard]] int check_made_root() {
    fs::TemporaryDirectory const owner = make_owner();
    Path descriptor{};
    descriptor.append(fixy::TextView{"/proc/self/fd/"}).expect("the path of a descriptor fits a path");
    fixy::os::append_descriptor_number(descriptor, owner.ref()).expect("the path of a descriptor fits a path");
    Path beneath_descriptor{};
    beneath_descriptor.append(descriptor.c_text().view()).expect("the path of a descriptor fits a path");
    beneath_descriptor.append(fixy::TextView{"/made-root"}).expect("the path of a descriptor fits a path");
    fs::RootPlan plan{};
    fs::RootKey<fs::directory_rights> const made =
        plan.add_made<fs::directory_rights>(path_under(owner, "a/b/c")).expect("the plan holds the made root");
    fs::RootKey<fs::read_root_rights> const absent =
        plan.add<fs::read_root_rights>(path_under(owner, "missing")).expect("the plan holds the absent root");
    fs::RootKey<fs::read_root_rights> const linked =
        plan.add<fs::read_root_rights>(sanitized("/proc/self")).expect("the plan holds the linked root");
    fs::RootKey<fs::read_root_rights> const magic =
        plan.add<fs::read_root_rights>(sanitized(descriptor.c_text().view())).expect("the plan holds the root");
    fs::RootKey<fs::read_root_rights> const magic_made =
        plan.add_made<fs::read_root_rights>(sanitized(beneath_descriptor.c_text().view()))
            .expect("the plan holds the made root");
    os::RootSet const set = fs::mint_test_root_set(kCtx, plan);
    if (!fs::has_entry_at(kCtx, owner.ref(), "a/b/c").value_or(false)) return 91;
    if (fs::open_root<fs::directory_rights>(kCtx, set.ref(), made).is_err()) return 92;
    bool const is_absent =
        set.ref().number_of(absent.slot()).is_err_and([](Errno const& error) { return error == Errno::enoent; });
    if (!is_absent) return 93;
    if (fs::has_entry_at(kCtx, owner.ref(), "missing").value_or(true)) return 94;
    fs::RootHandle<fs::read_root_rights> const process =
        fs::open_root<fs::read_root_rights>(kCtx, set.ref(), linked).expect("the root at /proc/self opens");
    if (!fs::has_entry_at(kCtx, process.ref(), "status").value_or(false)) return 95;
    auto const is_magic = [](Errno const& error) { return error == Errno::eloop; };
    if (!set.ref().number_of(magic.slot()).is_err_and(is_magic)) return 96;
    if (!set.ref().number_of(magic_made.slot()).is_err_and(is_magic)) return 97;
    if (fs::has_entry_at(kCtx, owner.ref(), "made-root").value_or(true)) return 98;
    return 0;
}

// A plan holds kMaxPlannedRoots roots, and a root path fits kRootPathBytes.
[[nodiscard]] int check_plan_bounds() {
    fs::RootPlan plan{};
    for (std::size_t index = 0; index < fs::kMaxPlannedRoots; ++index) {
        if (plan.add<fs::read_root_rights>(sanitized("/proc")).is_err()) return 71;
    }
    bool const is_full = plan.add<fs::read_root_rights>(sanitized("/proc")).is_err_and([](Errno const& error) {
        return error == Errno::enospc;
    });
    if (!is_full) return 72;
    Path long_path{};
    long_path.append('/').expect("the slash fits a path");
    for (std::size_t index = 0; index < os::kRootPathBytes; ++index) {
        long_path.append('a').expect("the character fits a path");
    }
    fs::RootPlan long_plan{};
    bool const is_too_long =
        long_plan.add<fs::read_root_rights>(sanitized(long_path.c_text().view())).is_err_and([](Errno const& error) {
            return error == Errno::enametoolong;
        });
    if (!is_too_long) return 73;
    return 0;
}

// The end of a set while a borrow of it lives ends the process.
[[nodiscard]] int check_lent_end_dies() {
    fixy::check::expect_dies(
        kCtx,
        [] {
            fixy::Option<fixy::Box<os::RootSetRef>> kept{};
            {
                os::RootSet const set = fs::mint_test_root_set(kCtx, fs::RootPlan{});
                kept = fixy::Option<fixy::Box<os::RootSetRef>>::some(
                    fixy::mint_box<os::RootSetRef>(eff::testing::test().alloc, set.ref()));
            }
            fixy::fatal("the end of a lent set returned");
        },
        kLentEndText);
    return 0;
}

}  // namespace

int main() {
    int failed = check_host_roots();
    if (failed == 0) failed = check_named_temporary_root();
    if (failed == 0) failed = check_locate_beneath_proc();
    if (failed == 0) failed = check_refusals();
    if (failed == 0) failed = check_nested_roots();
    if (failed == 0) failed = check_link_leaves_no_root();
    if (failed == 0) failed = check_paths_and_keys_keep_their_set();
    if (failed == 0) failed = check_open_root();
    if (failed == 0) failed = check_child_keeps_the_rights_of_its_root();
    if (failed == 0) failed = check_made_root();
    if (failed == 0) failed = check_plan_bounds();
    if (failed == 0) failed = check_lent_end_dies();
    if (failed != 0) {
        fixy::report(fixy::Sink::Err, "test_os_root_set: check {} failed\n", failed);
        return failed;
    }
    fixy::report(fixy::Sink::Out, "test_os_root_set: passed\n");
    return 0;
}
