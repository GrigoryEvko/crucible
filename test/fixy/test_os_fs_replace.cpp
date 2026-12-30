// The durable replace of fixy/os/Fs.h (the durable replace): replace_file_at
// and replace_file put new bytes in place of a file through a temporary file,
// a sync and a rename.
//
// The cases replace a file two times, stop the write of the temporary file
// after half of the bytes with an error and with a crash, refuse a name that
// is not one final name, give eexist when each temporary name is in use, keep
// an entry with the keep commit, replace a file with the characters of a
// text, and replace a file through a path whose directory part is a symbolic
// link.
// CMake makes that link in the directory of the test before each run
// (replace_fixture.cmake).

#include "../scratch_dir.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace src = ::fixy::tags::source;
using ::foundation::os::Errno;

using Exclusive = ::fixy::atom::fs::mode<fs::open_mode::WriteExclusive>;
using ReadFile = fs::FileOf<fs::read_only>;
using Placed = ::fixy::Result<fs::ReplaceOutcome, fs::DurableFault>;

// The written durable file of the commit Commit, or the fault of its write:
// what the write of a replace gives.
template <class Commit>
using Written = ::fixy::Result<fs::DurableFile<fs::durable_state::Written, Commit>, fs::DurableFault>;

// The fault of a write that a test refuses with error.
[[nodiscard]] fs::DurableFault write_fault(Errno error) { return fs::DurableFault{fs::DurableStep::write, error}; }

// True when step refused the replace with error.
[[nodiscard]] bool is_refused_at(Placed const& placed, fs::DurableStep step, Errno error) {
    return placed.is_err_and(
        [step, error](fs::DurableFault const& fault) { return fault.step == step && fault.error == error; });
}

// The two commits of a replace: the rename replaces the entry at the name, or
// keeps it.
using Rename = fs::atomicity::Rename;
using Keep = fs::atomicity::RenameAt2NoReplace;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// The duplicate of the proc root of a set of the host roots of the test.  The
// commit of a replace links its file beneath it when the kernel refuses the
// descriptor of the file.
[[nodiscard]] fs::ProcRoot open_test_proc_root() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return fs::open_proc_root(kCtx, roots.ref()).expect("the set of the test holds the proc root");
}

// The durable replace of the file name under dir with the content content and
// the commit Commit.
template <class Commit, class Dir, class Content>
[[nodiscard]] auto replace_in(Dir dir, fixy::CText name, Content content) {
    fs::ProcRoot const proc = open_test_proc_root();
    return fs::replace_file_at<Commit>(kCtx, proc.ref(), dir, name, content);
}

// The bytes of one file of the test.
using Contents = ::fixy::FixedList<std::byte, 128>;

constexpr ::fixy::TextView kOldText{"the whole old file\n"};
constexpr ::fixy::TextView kNewText{"the whole new file, which is longer than the old one\n"};

// The text of the stop of the crash case.
constexpr ::fixy::TextView kCrashText{"the write of the temporary file stops after half of the bytes"};

[[nodiscard]] fixy::AbsolutePath sanitized(fixy::TextView text) {
    return fixy::sanitize_absolute_path(fixy::mint_tagged<src::External>(text))
        .expect("each test path passes the sanitizer");
}

[[nodiscard]] fs::TemporaryDirectory make_owner() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

[[nodiscard]] Contents contents_of(fixy::TextView text) {
    Contents bytes{};
    for (char const character : text) {
        static_cast<void>(bytes.append(static_cast<std::byte>(static_cast<unsigned char>(character)))
                              .expect("the text of a case fits its list"));
    }
    return bytes;
}

// The first half of the bytes.
[[nodiscard]] fixy::View<std::byte const> half_of(Contents const& bytes CRUCIBLE_LIFETIMEBOUND) {
    return bytes.view().window(0, bytes.size() / 2).expect("a half of the bytes is in the bytes");
}
void half_of(Contents const&&) = delete("the View borrows the bytes, and a temporary ends with the full expression");

// The bytes of the file name under dir, or no value when it does not open.
template <::fixy::os::RightSet Rights>
[[nodiscard]] fixy::Option<Contents> read_entry(fs::DirectoryRef<Rights> dir, fixy::CText name) {
    return fs::mint_file_at<fs::read_only>(kCtx, dir, name)
        .match(
            [](fixy::Linear<ReadFile> opened) -> fixy::Option<Contents> {
                ReadFile const file = std::move(opened).consume();
                auto const [count, buffer] = fixy::build_fixed_array<std::byte, 128>(
                    [&file](auto run) noexcept { return fs::read_full(kCtx, file.ref(), std::move(run)).value_or(0); });
                fixy::FixedArray<std::byte, 128> const& filled = buffer;
                Contents read{};
                for (std::byte const byte : filled.view().window(0, count).expect("the read fills its buffer")) {
                    static_cast<void>(read.append(byte).expect("the read fits its list"));
                }
                return fixy::some(read);
            },
            [](Errno) -> fixy::Option<Contents> { return fixy::none; });
}

// True when the file name under dir holds the bytes.
template <::fixy::os::RightSet Rights>
[[nodiscard]] bool holds_bytes(fs::DirectoryRef<Rights> dir, fixy::CText name, fixy::View<std::byte const> bytes) {
    return read_entry(dir, name).is_some_and(
        [bytes](Contents const& read) { return read.size() == bytes.size() && fixy::equal(read.view(), bytes); });
}

// True when an entry is at name under dir.
template <::fixy::os::RightSet Rights>
[[nodiscard]] bool holds_entry(fs::DirectoryRef<Rights> dir, fixy::CText name) {
    return fs::has_entry_at(kCtx, dir, name).value_or(true);
}

// The temporary name of try attempt of a replace of "file".
[[nodiscard]] ::foundation::os::PathText<64> temporary_name(std::uint64_t attempt) {
    ::foundation::os::PathText<64> name{};
    name.append(fixy::TextView{"file.tmp-"}).expect("the temporary name fits its text");
    name.append_hex<2>(attempt).expect("the temporary name fits its text");
    return name;
}

// A replace of a missing file makes it, and a second replace puts the new bytes
// in place of the old ones.  Each replace leaves no temporary file.
[[nodiscard]] int check_replace_makes_and_replaces() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    Contents const new_bytes = contents_of(kNewText);
    if (replace_in<Rename>(dir.ref(), "file", old_bytes.view()).is_err()) return 1;
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 2;
    if (replace_in<Rename>(dir.ref(), "file", new_bytes.view()).is_err()) return 3;
    if (!holds_bytes(dir.ref(), "file", new_bytes.view())) return 4;
    ::foundation::os::PathText<64> const first = temporary_name(0);
    if (holds_entry(dir.ref(), first.c_text())) return 5;
    return 0;
}

// A write of the temporary file that gives an error after half of the bytes
// gives that error.  The old file stays whole, and the door removes the
// temporary file.
[[nodiscard]] int check_failed_write_keeps_the_old_file() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    Contents const new_bytes = contents_of(kNewText);
    if (replace_in<Rename>(dir.ref(), "file", old_bytes.view()).is_err()) return 11;
    fs::ProcRoot const proc = open_test_proc_root();
    Placed const replaced = fs::detail::replace_file_steps_<Rename>(
        kCtx, proc.ref(), dir.ref(), "file", [&new_bytes](auto file) -> Written<Rename> {
            return fs::write_full(kCtx, std::move(file), half_of(new_bytes))
                .and_then([](fs::DurableFile<fs::durable_state::Written, Rename> written) -> Written<Rename> {
                    fs::abandon(kCtx, std::move(written));
                    return fixy::err(write_fault(Errno::enospc));
                });
        });
    if (!is_refused_at(replaced, fs::DurableStep::write, Errno::enospc)) return 12;
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 13;
    ::foundation::os::PathText<64> const first = temporary_name(0);
    if (holds_entry(dir.ref(), first.c_text())) return 14;
    return 0;
}

// A crash between the write and the commit: the write of the durable file
// stops after half of the bytes, and the process ends.  The old file stays
// whole, and the file of the crash has no name, so the kernel frees it and
// no name of it stays.  The next replace puts the new bytes in place.
[[nodiscard]] int check_crash_before_the_rename_keeps_the_old_file() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    Contents const new_bytes = contents_of(kNewText);
    if (replace_in<Rename>(dir.ref(), "file", old_bytes.view()).is_err()) return 21;
    fs::ProcRoot const proc = open_test_proc_root();
    fixy::check::expect_dies(
        kCtx,
        [&dir, &proc, &new_bytes] {
            static_cast<void>(
                fs::detail::replace_file_steps_<Rename>(
                    kCtx, proc.ref(), dir.ref(), "file",
                    [&new_bytes](auto file) -> Written<Rename> {
                        return fs::write_full(kCtx, std::move(file), half_of(new_bytes))
                            .and_then([](fs::DurableFile<fs::durable_state::Written, Rename>) -> Written<Rename> {
                                fixy::fatal("the write of the temporary file stops after half of "
                                            "the bytes");
                            });
                    })
                    .is_ok());
        },
        kCrashText);
    ::foundation::os::PathText<64> const first = temporary_name(0);
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 22;
    if (holds_entry(dir.ref(), first.c_text())) return 23;
    if (replace_in<Rename>(dir.ref(), "file", new_bytes.view()).is_err()) return 24;
    if (!holds_bytes(dir.ref(), "file", new_bytes.view())) return 25;
    if (holds_entry(dir.ref(), first.c_text())) return 26;
    return 0;
}

// A name of count characters 'a'.
[[nodiscard]] ::foundation::os::PathText<300> name_of_length(std::size_t count) {
    ::foundation::os::PathText<300> name{};
    for (std::size_t index = 0; index < count; ++index) {
        name.append('a').expect("the name fits its text");
    }
    return name;
}

// A name that is not one final name gives einval, and the door makes no file.
// A name of 256 bytes is no name of one entry either.
[[nodiscard]] int check_name_is_one_final_name() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const bytes = contents_of(kOldText);
    if (fs::make_directory_at(kCtx, dir.ref(), "inner").is_err()) return 31;
    ::foundation::os::PathText<300> const too_long = name_of_length(256);
    fixy::FixedArray<fixy::CText, 5> const names{fixy::CText{""}, fixy::CText{"inner/file"}, fixy::CText{"."},
                                                 fixy::CText{".."}, too_long.c_text()};
    for (fixy::CText const name : names) {
        if (!replace_in<Rename>(dir.ref(), name, bytes.view()).is_err_and([](Errno const& error) {
                return error == Errno::einval;
            })) {
            return 32;
        }
    }
    if (holds_entry(dir.ref(), "inner/file")) return 33;
    return 0;
}

// When each temporary name is in use, the door gives eexist, and the old file
// stays whole.
[[nodiscard]] int check_each_name_in_use_gives_eexist() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    if (replace_in<Rename>(dir.ref(), "file", old_bytes.view()).is_err()) return 41;
    for (std::uint64_t attempt = 0; attempt < fs::kReplaceTries; ++attempt) {
        ::foundation::os::PathText<64> const name = temporary_name(attempt);
        bool const is_made = fs::mint_file_at<Exclusive>(kCtx, dir.ref(), name.c_text())
                                 .match(
                                     [](fixy::Linear<fs::FileOf<Exclusive>> opened) {
                                         fs::FileOf<Exclusive> const file = std::move(opened).consume();
                                         return file.is_open();
                                     },
                                     [](Errno) { return false; });
        if (!is_made) return 42;
    }
    Contents const new_bytes = contents_of(kNewText);
    if (!replace_in<Rename>(dir.ref(), "file", new_bytes.view()).is_err_and([](Errno const& error) {
            return error == Errno::eexist;
        })) {
        return 43;
    }
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 44;
    return 0;
}

// The keep commit makes a missing name and gives written.  At a name that an
// entry holds, it gives kept_entry, the entry stays whole, and the door
// removes its own temporary file.
[[nodiscard]] int check_keep_commit_keeps_an_entry() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    Contents const new_bytes = contents_of(kNewText);
    if (!replace_in<Keep>(dir.ref(), "file", old_bytes.view()).is_ok_and([](fs::ReplaceOutcome placed) {
            return placed == fs::ReplaceOutcome::written;
        })) {
        return 61;
    }
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 62;
    if (!replace_in<Keep>(dir.ref(), "file", new_bytes.view()).is_ok_and([](fs::ReplaceOutcome placed) {
            return placed == fs::ReplaceOutcome::kept_entry;
        })) {
        return 63;
    }
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 64;
    ::foundation::os::PathText<64> const first = temporary_name(0);
    if (holds_entry(dir.ref(), first.c_text())) return 65;
    return 0;
}

// Only the entry step of the keep commit turns eexist into kept_entry.  A
// write of the durable file that gives eexist gives that error with each
// commit, the old file stays whole, and no name of the file stays.
[[nodiscard]] int check_write_error_is_no_kept_entry() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    if (replace_in<Rename>(dir.ref(), "file", old_bytes.view()).is_err()) return 81;
    auto const fail_the_write = [](auto file) {
        using Commit = typename decltype(file)::commit_type;
        fs::abandon(kCtx, std::move(file));
        return Written<Commit>{fixy::err(write_fault(Errno::eexist))};
    };
    fs::ProcRoot const proc = open_test_proc_root();
    Placed const replaced =
        fs::detail::replace_file_steps_<Rename>(kCtx, proc.ref(), dir.ref(), "file", fail_the_write);
    if (!is_refused_at(replaced, fs::DurableStep::write, Errno::eexist)) return 82;
    Placed const kept = fs::detail::replace_file_steps_<Keep>(kCtx, proc.ref(), dir.ref(), "file", fail_the_write);
    if (!is_refused_at(kept, fs::DurableStep::write, Errno::eexist)) return 83;
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 84;
    ::foundation::os::PathText<64> const first = temporary_name(0);
    if (holds_entry(dir.ref(), first.c_text())) return 85;
    return 0;
}

// Two refusals of the keep commit give eopnotsupp, and only the step tells them apart.  A
// file system that refuses the link of the file gives the step link, and one with no call
// that keeps an entry gives the step keep.
[[nodiscard]] int check_only_a_refused_keep_gives_the_step_keep() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const bytes = contents_of(kOldText);
    {
        fs::RenameFaultScope const fault = fs::RenameFaultScope::arm(kCtx, fs::RenameFailure::call_refused);
        if (!is_refused_at(replace_in<Keep>(dir.ref(), "file", bytes.view()), fs::DurableStep::link,
                           Errno::eopnotsupp)) {
            return 91;
        }
    }
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(kCtx, fs::PlainLinks::absent);
    if (!is_refused_at(replace_in<Keep>(dir.ref(), "file", bytes.view()), fs::DurableStep::keep, Errno::eopnotsupp)) {
        return 92;
    }
    if (holds_entry(dir.ref(), "file")) return 93;
    return 0;
}

// The door takes the characters of a TextView as it takes a View of bytes.
[[nodiscard]] int check_replace_of_a_text() {
    fs::TemporaryDirectory const dir = make_owner();
    if (replace_in<Rename>(dir.ref(), "file", kOldText).is_err()) return 71;
    Contents const old_bytes = contents_of(kOldText);
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 72;
    return 0;
}

// The durable replace of the file at an absolute path: the split of the path,
// its directory part as a planned root of a set of the test, and the replace
// under it.
[[nodiscard]] fixy::Result<fixy::Unit, Errno> replace_at_path(fixy::TextView text, fixy::View<std::byte const> bytes) {
    using Replaced = fixy::Result<fixy::Unit, Errno>;
    return fs::split_final_path(sanitized(text)).and_then([bytes](fs::FinalPath split) noexcept -> Replaced {
        CRUCIBLE_TRY(directory, ::crucible::test::open_planned_root<fs::durable_directory_rights>(kCtx, split.parent));
        return replace_in<Rename>(directory.ref(), split.name.c_text(), bytes);
    });
}

// The directory part of a path is a planned root of a set of the test, and the
// open of a root follows an ordinary link, so a symbolic link at the last part
// of that part opens as its target.  A path of a directory gives eisdir or
// einval.
[[nodiscard]] int check_replace_of_a_path() {
    Contents const bytes = contents_of(kOldText);
    if (replace_at_path(CRUCIBLE_REPLACE_FIXTURE "/link/file", bytes.view()).is_err()) return 51;
    fs::DirectoryHandle const target = ::crucible::test::open_planned_root<fs::directory_rights>(
                                           kCtx, fixy::absolute_path(CRUCIBLE_REPLACE_FIXTURE "/target"))
                                           .expect("the directory of the fixture opens");
    if (!holds_bytes(target.ref(), "file", bytes.view())) return 52;
    if (fs::unlink_at(kCtx, target.ref(), "file").is_err()) return 53;
    if (!replace_at_path("/", bytes.view()).is_err_and([](Errno const& error) { return error == Errno::eisdir; })) {
        return 57;
    }
    if (!replace_at_path(CRUCIBLE_REPLACE_FIXTURE "/target/", bytes.view()).is_err_and([](Errno const& error) {
            return error == Errno::einval;
        })) {
        return 58;
    }
    return 0;
}

}  // namespace

int main() {
    int failed = check_replace_makes_and_replaces();
    if (failed == 0) failed = check_failed_write_keeps_the_old_file();
    if (failed == 0) failed = check_crash_before_the_rename_keeps_the_old_file();
    if (failed == 0) failed = check_name_is_one_final_name();
    if (failed == 0) failed = check_each_name_in_use_gives_eexist();
    if (failed == 0) failed = check_keep_commit_keeps_an_entry();
    if (failed == 0) failed = check_write_error_is_no_kept_entry();
    if (failed == 0) failed = check_only_a_refused_keep_gives_the_step_keep();
    if (failed == 0) failed = check_replace_of_a_text();
    if (failed == 0) failed = check_replace_of_a_path();
    if (failed != 0) {
        fixy::report(fixy::Sink::Err, "test_os_fs_replace: check {} failed\n", failed);
        return failed;
    }
    fixy::report(fixy::Sink::Out, "test_os_fs_replace: passed\n");
    return 0;
}
