// The durable file of fixy/os/Fs.h (the durable file): a file with no name
// that a writer fills, syncs and then puts at a name, with each state in its
// type.
//
// The cases commit a file with each commit, keep an entry with the keep
// commit, end a file after a failed sync with no entry and no second sync,
// end a file after a failed link, abandon a file, run two writers of one
// name in two processes, one of which ends before its commit, run two writers
// of one name at the same time, and link a file with no name through the magic
// link of its descriptor.  Each case lists the directory, so a case also finds
// a name that a step left.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/EntryName.h>
#include <foundation/os/ProcessPath.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fs = ::fixy::fs;
namespace state = ::fixy::fs::durable_state;
using ::foundation::os::Errno;

using ReadFile = fs::FileOf<fs::read_only>;

// The two commits of a durable file.
using Rename = fs::atomicity::Rename;
using Keep = fs::atomicity::RenameAt2NoReplace;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kCtx{eff::testing::test()};

// The bytes of one file of the test.
using Contents = ::fixy::FixedList<std::byte, 128>;

constexpr ::fixy::TextView kOldText{"the whole old file\n"};
constexpr ::fixy::TextView kNewText{"the whole new file, which is longer than the old one\n"};

// The text of the end of a writer that ends before its commit.
constexpr ::fixy::TextView kEndText{"the writer ends after its sync and before its commit"};

[[nodiscard]] fs::TemporaryDirectory make_owner() {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    return std::move(fs::mint_temporary_directory(kCtx, roots.ref()).expect("the temporary directory opens")).consume();
}

[[nodiscard]] Contents contents_of(fixy::TextView text) {
    Contents bytes{};
    for (char const character : text) {
        static_cast<void>(
            bytes.append(fixy::bit_cast<std::byte>(character)).expect("the text of a case fits its list"));
    }
    return bytes;
}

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

// The count of the entries of the directory of owner.
[[nodiscard]] std::size_t entry_count(fs::TemporaryDirectory const& owner) {
    std::size_t count = 0;
    static_cast<void>(fs::for_each_entry(kCtx, owner.ref(), [&count](::foundation::os::DirectoryEntry const&) noexcept {
                          ++count;
                          return ::foundation::os::Visit::proceed;
                      }).is_ok());
    return count;
}

// Writes bytes into a durable file of the commit Commit under the directory
// of owner, syncs it and commits it at name.
template <class Commit>
[[nodiscard]] fixy::Result<fs::DurableCommitted<Commit>, fs::DurableFault>
write_whole(fs::TemporaryDirectory const& owner, fixy::CText name, fixy::View<std::byte const> bytes) {
    ::foundation::os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(kCtx, roots.ref()).expect("the set of the test holds the proc root");
    return fs::mint_durable_file_at<Commit>(kCtx, owner.ref())
        .and_then([bytes](fs::DurableFile<state::Open, Commit> opened) noexcept {
            return fs::write_full(kCtx, std::move(opened), bytes);
        })
        .and_then(
            [](fs::DurableFile<state::Written, Commit> written) noexcept { return fs::sync(kCtx, std::move(written)); })
        .and_then([&proc, name](fs::DurableFile<state::Synced, Commit> synced) noexcept {
            return fs::commit_at(kCtx, proc.ref(), std::move(synced), name);
        });
}

// A commit with Rename makes a missing name and replaces an entry.  Each
// commit leaves no name but the name of the file.
[[nodiscard]] int check_rename_makes_and_replaces() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    Contents const new_bytes = contents_of(kNewText);
    if (write_whole<Rename>(dir, "file", old_bytes.view()).is_err()) return 1;
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 2;
    if (write_whole<Rename>(dir, "file", new_bytes.view()).is_err()) return 3;
    if (!holds_bytes(dir.ref(), "file", new_bytes.view())) return 4;
    if (entry_count(dir) != 1) return 5;
    return 0;
}

// A commit with the keep makes a missing name and gives written.  At a name
// that an entry holds, it gives kept_entry, and the entry stays whole.
[[nodiscard]] int check_keep_keeps_an_entry() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    Contents const new_bytes = contents_of(kNewText);
    if (!write_whole<Keep>(dir, "file", old_bytes.view()).is_ok_and([](fs::ReplaceOutcome placed) {
            return placed == fs::ReplaceOutcome::written;
        })) {
        return 11;
    }
    if (!write_whole<Keep>(dir, "file", new_bytes.view()).is_ok_and([](fs::ReplaceOutcome placed) {
            return placed == fs::ReplaceOutcome::kept_entry;
        })) {
        return 12;
    }
    if (!holds_bytes(dir.ref(), "file", old_bytes.view())) return 13;
    if (entry_count(dir) != 1) return 14;
    return 0;
}

// A sync that gives eio ends the file: the door gives the fault of the sync,
// and no entry appears.  The fault holds no file, so no second sync of the
// descriptor exists.  The writer writes the bytes again into a new durable
// file, which commits.
[[nodiscard]] int check_failed_sync_ends_the_file() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const new_bytes = contents_of(kNewText);
    {
        fs::SyncFaultScope const fault = fs::SyncFaultScope::arm(kCtx);
        fixy::Result<fs::ReplaceOutcome, fs::DurableFault> const placed =
            write_whole<Keep>(dir, "file", new_bytes.view());
        if (!placed.is_err_and([](fs::DurableFault const& ended) {
                return ended.step == fs::DurableStep::sync && ended.error == Errno::eio;
            })) {
            return 21;
        }
    }
    if (entry_count(dir) != 0) return 22;
    if (write_whole<Keep>(dir, "file", new_bytes.view()).is_err()) return 23;
    if (!holds_bytes(dir.ref(), "file", new_bytes.view())) return 24;
    return 0;
}

// A link that the rename fault of a test refuses ends the file with the fault
// of the link, and no entry appears.
[[nodiscard]] int check_failed_link_ends_the_file() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const new_bytes = contents_of(kNewText);
    fs::RenameFaultScope const fault = fs::RenameFaultScope::arm(kCtx, fs::RenameFailure::no_space);
    fixy::Result<fixy::Unit, fs::DurableFault> const placed = write_whole<Rename>(dir, "file", new_bytes.view());
    if (!placed.is_err_and([](fs::DurableFault const& ended) {
            return ended.step == fs::DurableStep::link && ended.error == Errno::enospc;
        })) {
        return 31;
    }
    if (entry_count(dir) != 0) return 32;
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

// A name that is not one final name ends the file with einval, and no entry
// appears.  A name of 256 bytes is no name of one entry either.  A name of
// 255 bytes is one, and the keep commit links it with no temporary name.
[[nodiscard]] int check_name_is_one_final_name() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const bytes = contents_of(kOldText);
    ::foundation::os::PathText<300> const too_long = name_of_length(256);
    fixy::FixedArray<fixy::CText, 5> const names{fixy::CText{""}, fixy::CText{"inner/file"}, fixy::CText{"."},
                                                 fixy::CText{".."}, too_long.c_text()};
    for (fixy::CText const name : names) {
        if (!write_whole<Rename>(dir, name, bytes.view()).is_err_and([](fs::DurableFault const& ended) {
                return ended.error == Errno::einval;
            })) {
            return 41;
        }
    }
    if (entry_count(dir) != 0) return 42;
    ::foundation::os::PathText<300> const longest = name_of_length(255);
    if (write_whole<Keep>(dir, longest.c_text(), bytes.view()).is_err()) return 43;
    if (entry_count(dir) != 1) return 44;
    return 0;
}

// An abandoned file leaves no entry.
[[nodiscard]] int check_abandon_leaves_no_entry() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const bytes = contents_of(kOldText);
    bool const is_abandoned = fs::mint_durable_file_at<Rename>(kCtx, dir.ref())
                                  .and_then([&bytes](fs::DurableFile<state::Open, Rename> opened) noexcept {
                                      return fs::write_full(kCtx, std::move(opened), bytes.view());
                                  })
                                  .match(
                                      [](fs::DurableFile<state::Written, Rename> written) {
                                          fs::abandon(kCtx, std::move(written));
                                          return true;
                                      },
                                      [](fs::DurableFault) { return false; });
    if (!is_abandoned) return 51;
    if (entry_count(dir) != 0) return 52;
    return 0;
}

// The fallback of the link of a file with no name: the link through the
// magic link of its descriptor beneath the duplicate of the proc root of a set
// (open_proc_root of fixy/os/Fs.h, link_through_proc of
// foundation/os/ProcessPath.h) puts the file at a name, and a second link to
// that name gives eexist and leaves the one entry.
[[nodiscard]] int check_links_through_the_descriptor() {
    namespace os = ::foundation::os;
    os::RootSet const roots = fs::mint_test_root_set(kCtx, fs::RootPlan{});
    fs::ProcRoot const proc = fs::open_proc_root(kCtx, roots.ref()).expect("the set of the test holds the proc root");
    fs::TemporaryDirectory const dir = make_owner();
    fs::TemporaryFile const file =
        fs::mint_temporary_file_at(kCtx, dir.ref())
            .match([](fixy::Linear<fs::TemporaryFile> opened) { return std::move(opened).consume(); },
                   [](Errno) { return fs::TemporaryFile{}; });
    if (!file.is_open()) return 71;
    os::EntryName const name = os::EntryName::try_from("linked").expect("linked is one final name");
    eff::IO const io = eff::extract_bare_from_ctx<eff::Effect::IO>(kCtx);
    eff::Block const block = eff::extract_bare_from_ctx<eff::Effect::Block>(kCtx);
    os::OpenNumber const proc_number =
        os::OpenNumber::admit(proc.ref().directory().abi_descriptor()).expect("the proc root is open");
    os::OpenNumber const from = os::OpenNumber::admit(file.ref().abi_descriptor()).expect("the file is open");
    os::OpenNumber const at = os::OpenNumber::admit(dir.ref().abi_descriptor()).expect("the directory is open");
    auto const link = [proc_number, from, at, name, io, block] {
        return os::link_through_proc(io, block, proc_number, from, at, name);
    };
    if (link().is_err()) return 72;
    if (!holds_bytes(dir.ref(), "linked", fixy::View<std::byte const>{})) return 73;
    if (!link().is_err_and([](Errno const& error) { return error == Errno::eexist; })) return 74;
    if (entry_count(dir) != 1) return 75;
    return 0;
}

// Two writers of one name in two processes.  The first writer writes and
// syncs a part of its bytes, and its process ends before its commit.  The
// second writer commits its whole bytes.  The name holds the whole bytes of
// the second writer, and the first writer left no name.  Then a third writer
// keeps the entry.
[[nodiscard]] int check_two_writers_of_one_name() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    Contents const new_bytes = contents_of(kNewText);
    fixy::check::expect_dies(
        kCtx,
        [&dir, &old_bytes] {
            fixy::View<std::byte const> const part =
                old_bytes.view().window(0, old_bytes.size() / 2).expect("a half of the bytes is in the bytes");
            fs::mint_durable_file_at<Keep>(kCtx, dir.ref())
                .and_then([part](fs::DurableFile<state::Open, Keep> opened) noexcept {
                    return fs::write_full(kCtx, std::move(opened), part);
                })
                .and_then([](fs::DurableFile<state::Written, Keep> written) noexcept {
                    return fs::sync(kCtx, std::move(written));
                })
                .match(
                    [](fs::DurableFile<state::Synced, Keep>) {
                        fixy::fatal("the writer ends after its sync and before its commit");
                    },
                    [](fs::DurableFault) { fixy::fatal("the writer that ends could not sync its file"); });
        },
        kEndText);
    if (entry_count(dir) != 0) return 61;
    if (write_whole<Keep>(dir, "object", new_bytes.view()).is_err()) return 62;
    if (!holds_bytes(dir.ref(), "object", new_bytes.view())) return 63;
    if (!write_whole<Keep>(dir, "object", old_bytes.view()).is_ok_and([](fs::ReplaceOutcome placed) {
            return placed == fs::ReplaceOutcome::kept_entry;
        })) {
        return 64;
    }
    if (!holds_bytes(dir.ref(), "object", new_bytes.view())) return 65;
    if (entry_count(dir) != 1) return 66;
    return 0;
}

// Two processes write one entry at the same time, again and again, and each
// removes the entry before each write.  A write keeps an entry that it finds,
// and then replaces it, as the store does with an object that another writer
// put there.  Each write passes, for each order of the steps of the two.  A
// reader sees the whole bytes of one of the two, or no entry.  After the two end,
// the directory holds the entry and no other name.
[[nodiscard]] int check_two_writers_at_one_time() {
    fs::TemporaryDirectory const dir = make_owner();
    Contents const old_bytes = contents_of(kOldText);
    Contents const new_bytes = contents_of(kNewText);
    auto const is_whole = [&dir, &old_bytes, &new_bytes] {
        fixy::Option<Contents> const entry = read_entry(dir.ref(), "object");
        return entry.is_none_or([&old_bytes, &new_bytes](Contents const& read) {
            return fixy::equal(read.view(), old_bytes.view()) || fixy::equal(read.view(), new_bytes.view());
        });
    };
    auto const write_again_and_again = [&dir, &is_whole](Contents const& bytes) {
        for (std::size_t round = 0; round < 40; ++round) {
            static_cast<void>(fs::unlink_at(kCtx, dir.ref(), "object").is_ok());
            fixy::Result<fs::ReplaceOutcome, fs::DurableFault> const placed =
                write_whole<Keep>(dir, "object", bytes.view());
            bool const is_kept =
                placed.is_ok_and([](fs::ReplaceOutcome outcome) { return outcome == fs::ReplaceOutcome::kept_entry; });
            if (placed.is_err()) fixy::fatal("a write of one of two writers failed");
            if (is_kept && write_whole<Rename>(dir, "object", bytes.view()).is_err()) {
                fixy::fatal("a replace of one of two writers failed");
            }
            if (!is_whole()) fixy::fatal("the entry of two writers holds other bytes");
        }
    };
    fixy::process::Child first = fixy::process::spawn_child(kCtx, [&write_again_and_again, &old_bytes] {
                                     write_again_and_again(old_bytes);
                                 }).expect("the test starts a child");
    fixy::process::Child second = fixy::process::spawn_child(kCtx, [&write_again_and_again, &new_bytes] {
                                      write_again_and_again(new_bytes);
                                  }).expect("the test starts a child");
    bool const is_first_good =
        fixy::process::wait(std::move(first)).expect("the test waits for its child").is_exit_with(0);
    bool const is_second_good =
        fixy::process::wait(std::move(second)).expect("the test waits for its child").is_exit_with(0);
    if (!is_first_good || !is_second_good) return 67;
    if (read_entry(dir.ref(), "object").is_none() || !is_whole()) return 68;
    if (entry_count(dir) != 1) return 69;
    return 0;
}

}  // namespace

int main() {
    int failed = check_rename_makes_and_replaces();
    if (failed == 0) failed = check_keep_keeps_an_entry();
    if (failed == 0) failed = check_failed_sync_ends_the_file();
    if (failed == 0) failed = check_failed_link_ends_the_file();
    if (failed == 0) failed = check_name_is_one_final_name();
    if (failed == 0) failed = check_abandon_leaves_no_entry();
    if (failed == 0) failed = check_two_writers_of_one_name();
    if (failed == 0) failed = check_two_writers_at_one_time();
    if (failed == 0) failed = check_links_through_the_descriptor();
    if (failed != 0) {
        fixy::report(fixy::Sink::Err, "test_os_durable_file: check {} failed\n", failed);
        return failed;
    }
    fixy::report(fixy::Sink::Out, "test_os_durable_file: passed\n");
    return 0;
}
