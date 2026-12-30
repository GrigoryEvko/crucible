// The fallback of the durable file of fixy/os/Fs.h, on a file system with neither a file
// with no name nor a rename that keeps an entry (PlainFileSystemScope).
//
// The cases commit with each commit, and take an entry that is the own file for a written
// one.  They call for the name of an ended writer again while the next writer lives, as a
// client of a network file system can.  They leave the name of a stopped writer to the
// owner of the lock of the directory, which removes it (remove_left_names of
// fixy/os/DirectoryLock.h), and they refuse the keep on a file system with no hard links.
// Each case lists the directory, so a case also finds a name that a step left.
//
// A writer that must stop at one step is a traced child.  The parent acts while the
// child stays in the stop, so the order of the steps is fixed.  The child keeps the plain
// file system of the parent.

#include "child_probe.h"
#include "copy_fork.h"
#include "durable_writes.h"

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/DirectoryLock.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/EntryName.h>
#include <foundation/os/PathText.h>
#include <foundation/os/ProcessPath.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace fs = ::fixy::fs;
namespace os = ::foundation::os;
using ::crucible::test::CopyFork;
using durable_writes::Contents;
using durable_writes::entry_count;
using durable_writes::has_outcome;
using durable_writes::holds_bytes;
using durable_writes::kCtx;
using durable_writes::Keep;
using durable_writes::make_owner;
using durable_writes::open_proc;
using durable_writes::Rename;
using durable_writes::write_whole;
using os::Errno;
using os::Visit;

constexpr fp::WaitLimit kTraceLimit{60000};

// The start of each exclusive name.
constexpr fixy::TextView kExclusive{".durable-"};

// An exclusive name that a case found in its directory.
using ExclusiveName = os::PathText<64>;

[[nodiscard]] bool has_entry(fs::TemporaryDirectory const& dir, fixy::CText name) {
    return fs::has_entry_at(kCtx, dir.ref(), name).value_or(false);
}

// The exclusive names in dir.
[[nodiscard]] fixy::FixedList<ExclusiveName, 8> exclusive_names(fs::TemporaryDirectory const& dir) {
    fixy::FixedList<ExclusiveName, 8> names{};
    bool const is_listed = fs::for_each_entry(kCtx, dir.ref(), [&names](os::DirectoryEntry const& entry) noexcept {
                               if (fixy::starts_with(entry.name().view(), kExclusive)) {
                                   ExclusiveName name{};
                                   name.append(entry.name().view()).expect("an exclusive name fits its text");
                                   static_cast<void>(names.append(name).expect("a case leaves some names"));
                               }
                               return Visit::proceed;
                           }).is_ok();
    CRUCIBLE_TEST_ASSERT(kCtx, is_listed);
    return names;
}

// The one exclusive name in dir.
[[nodiscard]] ExclusiveName exclusive_name(fs::TemporaryDirectory const& dir) {
    fixy::FixedList<ExclusiveName, 8> const names = exclusive_names(dir);
    CRUCIBLE_TEST_ASSERT(kCtx, names.size() == 1);
    return *names.get(0).expect("the list holds one name");
}

// True when a commit wrote its entry.  Only the keep commit gives an outcome.
[[nodiscard]] bool is_written(fixy::Result<fs::ReplaceOutcome, fs::DurableFault> const& placed) {
    return has_outcome(placed, fs::ReplaceOutcome::written);
}
[[nodiscard]] bool is_written(fixy::Result<fixy::Unit, fs::DurableFault> const& placed) { return placed.is_ok(); }

// Writes bytes at name under dir with the commit Commit in a traced child, which ends
// with 0 when it wrote the entry.  At the first entry of the call number, act runs in the
// parent, and its answer tells if the child goes on.
template <class Commit, class Act>
[[nodiscard]] fp::ChildReport write_in_child(fs::TemporaryDirectory const& dir, fixy::CText name, Contents const& bytes,
                                             fp::SyscallNumber number, Act const& act) {
    fp::TracedChild writer = fp::spawn_traced_child(kCtx, fp::TracedMemory::sealed, [&dir, name, &bytes]() noexcept {
                                 const bool has_written = is_written(write_whole<Commit>(dir, name, bytes.view()));
                                 fp::exit_now(kCtx, static_cast<std::uint8_t>(has_written ? 0 : 1));
                             }).expect("the host traces the child");
    bool has_acted = false;
    return fp::trace_within(std::move(writer), kTraceLimit,
                            [&has_acted, number, &act](fp::SyscallStop const& stop) noexcept {
                                return stop.match(
                                    [&has_acted, number, &act](fp::SyscallEntry const& entry) noexcept {
                                        if (has_acted || entry.number() != number) return Visit::proceed;
                                        has_acted = true;
                                        return act();
                                    },
                                    [](fp::SyscallExit const&) noexcept { return Visit::proceed; });
                            })
        .expect("the test traces its child");
}

// Gives the file at from the second name name, both under dir.
void link_entry(fs::TemporaryDirectory const& dir, fixy::CText from, fixy::CText name) {
    fs::ProcRoot const proc = open_proc();
    durable_writes::ReadFile const file =
        fs::mint_file_at<fs::read_only>(kCtx, dir.ref(), from).expect("the test opens its file").consume();
    os::OpenNumber const proc_number =
        os::OpenNumber::admit(proc.ref().directory().abi_descriptor()).expect("the proc root is open");
    os::OpenNumber const number = os::OpenNumber::admit(file.ref().abi_descriptor()).expect("the file is open");
    os::OpenNumber const at = os::OpenNumber::admit(dir.ref().abi_descriptor()).expect("the directory is open");
    CRUCIBLE_TEST_ASSERT(kCtx, os::link_through_proc(eff::extract_bare_from_ctx<eff::Effect::IO>(kCtx),
                                                     eff::extract_bare_from_ctx<eff::Effect::Block>(kCtx), proc_number,
                                                     number, at, os::EntryName::try_from(name).expect("one final name"))
                                   .is_ok());
}

// The lock of dir, which the owner of a directory holds.
[[nodiscard]] fs::DirectoryLock lock_of(fs::TemporaryDirectory const& dir) {
    return fs::mint_directory_lock(kCtx, dir.ref(), fs::LockReach::local_file_system).expect("the directory is free");
}

// The keep commit makes a missing name and keeps an entry, and the replace commit
// replaces it.  No exclusive name stays.
void test_each_commit(Contents const& old_bytes, Contents const& new_bytes) {
    fs::TemporaryDirectory const dir = make_owner();
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(kCtx);
    CRUCIBLE_TEST_ASSERT(kCtx, is_written(write_whole<Keep>(dir, "file", old_bytes.view())));
    CRUCIBLE_TEST_ASSERT(kCtx,
                         has_outcome(write_whole<Keep>(dir, "file", new_bytes.view()), fs::ReplaceOutcome::kept_entry));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir.ref(), "file", old_bytes.view()) && entry_count(dir) == 1);
    CRUCIBLE_TEST_ASSERT(kCtx, is_written(write_whole<Rename>(dir, "file", new_bytes.view())));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir.ref(), "file", new_bytes.view()) && entry_count(dir) == 1);
}

// Only a file of the fallback has an exclusive name.  An owner of a directory reads it from
// its own file, and it then knows if a stopped writer can have left such a name.
void test_a_file_tells_its_exclusive_name() {
    fs::TemporaryDirectory const dir = make_owner();
    fs::ProcRoot const proc = open_proc();
    auto const has_exclusive_name = [&dir, &proc] {
        return fs::mint_durable_file_at<Keep>(kCtx, proc.ref(), dir.ref())
            .match(
                [](fs::DurableFile<fs::durable_state::Open, Keep> file) noexcept {
                    bool const is_named = file.has_exclusive_name();
                    fs::abandon(kCtx, std::move(file));
                    return is_named;
                },
                [](fs::DurableFault) noexcept -> bool { fixy::fatal("the test opens its durable file"); });
    };
    CRUCIBLE_TEST_ASSERT(kCtx, !has_exclusive_name());
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(kCtx);
    CRUCIBLE_TEST_ASSERT(kCtx, has_exclusive_name() && entry_count(dir) == 0);
}

// A server that loses the answer to a link gives eexist to the second try of its client.
// The parent links the file of the writer just before the writer does, so the writer gets
// the same eexist.  The entry is its own file, and the writer reports it as written.
void test_a_lost_answer_of_the_link(Contents const& bytes) {
    fs::TemporaryDirectory const dir = make_owner();
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(kCtx);
    fp::ChildReport const report =
        write_in_child<Keep>(dir, "file", bytes, child_probe::kLinkatNumber, [&dir]() noexcept {
            ExclusiveName const own = exclusive_name(dir);
            link_entry(dir, own.c_text(), "file");
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kCtx, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir.ref(), "file", bytes.view()) && entry_count(dir) == 1);
}

// A host that knows the name of an ended writer from its cache can call for that name
// again, also a long time after the commit.  Here it removes the name while the next
// writer lives, just before its commit.  The next writer has another name, so the late
// call meets no file, and each entry holds the bytes of its writer.
template <class Commit>
void test_a_late_call_for_an_ended_name(Contents const& old_bytes, Contents const& new_bytes) {
    constexpr fp::SyscallNumber kCommitCall =
        std::is_same_v<Commit, Keep> ? child_probe::kLinkatNumber : child_probe::kRenameatNumber;
    fs::TemporaryDirectory const dir = make_owner();
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(kCtx);
    ExclusiveName ended{};
    fp::ChildReport const first =
        write_in_child<Commit>(dir, "first", old_bytes, kCommitCall, [&dir, &ended]() noexcept {
            ended = exclusive_name(dir);
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kCtx, first.is_exit_with(0) && ended.size() != 0 && entry_count(dir) == 1);
    fp::ChildReport const second =
        write_in_child<Commit>(dir, "second", new_bytes, kCommitCall, [&dir, &ended]() noexcept {
            ExclusiveName const own = exclusive_name(dir);
            CRUCIBLE_TEST_ASSERT(kCtx, own.c_text().view() != ended.c_text().view());
            CRUCIBLE_TEST_ASSERT(kCtx,
                                 fs::unlink_at(kCtx, dir.ref(), ended.c_text()).is_err_and([](Errno const& error) {
                                     return error == Errno::enoent;
                                 }));
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kCtx, second.is_exit_with(0) && entry_count(dir) == 2);
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir.ref(), "first", old_bytes.view())
                                   && holds_bytes(dir.ref(), "second", new_bytes.view()));
}

// Two writers live at one time.  Each one has a name of its own, and each of the two
// entries gets the bytes of its writer.
void test_two_live_writers(Contents const& old_bytes, Contents const& new_bytes) {
    fs::TemporaryDirectory const dir = make_owner();
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(kCtx);
    fp::ChildReport const report =
        write_in_child<Keep>(dir, "file", old_bytes, child_probe::kLinkatNumber, [&dir, &new_bytes]() noexcept {
            CRUCIBLE_TEST_ASSERT(kCtx, is_written(write_whole<Keep>(dir, "other", new_bytes.view())));
            CRUCIBLE_TEST_ASSERT(kCtx, exclusive_names(dir).size() == 1);
            return Visit::proceed;
        });
    CRUCIBLE_TEST_ASSERT(kCtx, report.is_exit_with(0) && entry_count(dir) == 2);
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir.ref(), "file", old_bytes.view())
                                   && holds_bytes(dir.ref(), "other", new_bytes.view()));
}

// A writer that stops between its link and the remove of its exclusive name leaves two
// names of one whole file, and a writer that stops before its link leaves the exclusive
// name alone.  The next writer removes none of them.  The owner of the lock removes each
// one, also below the directory and for a file that nobody may write, and each entry
// stays whole.
void test_the_owner_removes_the_left_names(Contents const& old_bytes, Contents const& new_bytes) {
    using WriteTruncate = ::fixy::atom::fs::mode<fs::open_mode::WriteTruncate>;
    fs::TemporaryDirectory const dir = make_owner();
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(kCtx);
    auto const stop = []() noexcept { return Visit::stop; };
    fp::ChildReport const linked = write_in_child<Keep>(dir, "file", old_bytes, child_probe::kUnlinkatNumber, stop);
    CRUCIBLE_TEST_ASSERT(kCtx, linked.is_signaled_by(fp::kLimitSignal) && has_entry(dir, "file"));
    fp::ChildReport const unlinked = write_in_child<Keep>(dir, "lost", old_bytes, child_probe::kLinkatNumber, stop);
    CRUCIBLE_TEST_ASSERT(kCtx, unlinked.is_signaled_by(fp::kLimitSignal) && !has_entry(dir, "lost"));
    CRUCIBLE_TEST_ASSERT(kCtx, fs::make_directory_at(kCtx, dir.ref(), "below").is_ok());
    for (fixy::CText const name : fixy::FixedArray<fixy::CText, 2>{"below/.durable-left", "below/kept"}) {
        CRUCIBLE_TEST_ASSERT(
            kCtx,
            fs::mint_file_at<WriteTruncate>(kCtx, dir.ref(), name, fs::FileMode::owner_read)
                .match([](fixy::Linear<fs::FileOf<WriteTruncate>> made) { return std::move(made).consume().is_open(); },
                       [](Errno) { return false; }));
    }
    CRUCIBLE_TEST_ASSERT(kCtx, is_written(write_whole<Rename>(dir, "next", new_bytes.view())));
    CRUCIBLE_TEST_ASSERT(kCtx, exclusive_names(dir).size() == 2 && has_entry(dir, "below/.durable-left"));

    fs::TemporaryDirectory const other = make_owner();
    {
        fs::DirectoryLock const wrong = lock_of(other);
        CRUCIBLE_TEST_ASSERT(kCtx, fs::remove_left_names(kCtx, wrong, dir.ref()).is_err_and([](Errno const& error) {
            return error == Errno::estale;
        }));
        CRUCIBLE_TEST_ASSERT(kCtx, exclusive_names(dir).size() == 2);
    }
    fs::DirectoryLock const lock = lock_of(dir);
    CRUCIBLE_TEST_ASSERT(kCtx, fs::remove_left_names(kCtx, lock, dir.ref()).is_ok());
    CRUCIBLE_TEST_ASSERT(kCtx, exclusive_names(dir).size() == 0 && !has_entry(dir, "below/.durable-left"));
    CRUCIBLE_TEST_ASSERT(kCtx, has_entry(dir, "below/kept") && entry_count(dir) == 3);
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir.ref(), "file", old_bytes.view())
                                   && holds_bytes(dir.ref(), "next", new_bytes.view()));
}

// A file system with neither the rename nor a hard link has no call that keeps an entry.
// The keep commit says so with a step of its own, makes no entry and leaves no name, and
// the entry that is there keeps its bytes.  The replace commit needs neither of the two.
void test_no_hard_links(Contents const& old_bytes, Contents const& new_bytes) {
    fs::TemporaryDirectory const dir = make_owner();
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(kCtx, fs::PlainLinks::absent);
    auto const is_refused = [](fixy::Result<fs::ReplaceOutcome, fs::DurableFault> const& placed) {
        return placed.is_err_and([](fs::DurableFault const& fault) {
            return fault.step == fs::DurableStep::keep && fault.error == Errno::eopnotsupp;
        });
    };
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(write_whole<Keep>(dir, "file", old_bytes.view())) && entry_count(dir) == 0);
    CRUCIBLE_TEST_ASSERT(kCtx, is_written(write_whole<Rename>(dir, "file", old_bytes.view())));
    CRUCIBLE_TEST_ASSERT(kCtx, is_refused(write_whole<Keep>(dir, "file", new_bytes.view())));
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir.ref(), "file", old_bytes.view()) && entry_count(dir) == 1);
}

// A child of a fork that abandons its copy of a file leaves the exclusive name, and the commit of the parent makes the
// entry from it.
template <class Commit>
void test_an_end_in_a_child_leaves_the_name(Contents const& bytes) {
    fs::TemporaryDirectory const dir = make_owner();
    fs::PlainFileSystemScope const plain = fs::PlainFileSystemScope::arm(kCtx);
    fs::ProcRoot const proc = open_proc();
    bool const has_committed =
        fs::mint_durable_file_at<Commit>(kCtx, proc.ref(), dir.ref())
            .and_then([&proc, &dir, &bytes](fs::DurableFile<fs::durable_state::Open, Commit> opened) noexcept {
                ExclusiveName const name = exclusive_name(dir);
                CopyFork const forked = CopyFork::here();
                if (forked.is_child()) {
                    fs::abandon(kCtx, std::move(opened));
                    return CopyFork::end_child<fixy::Result<fs::DurableCommitted<Commit>, fs::DurableFault>>();
                }
                CRUCIBLE_TEST_ASSERT(kCtx, forked.has_child_ended_well() && has_entry(dir, name.c_text()));
                return durable_writes::commit_whole(proc.ref(), std::move(opened), "file", bytes.view());
            })
            .is_ok();
    CRUCIBLE_TEST_ASSERT(kCtx, has_committed);
    CRUCIBLE_TEST_ASSERT(kCtx, holds_bytes(dir.ref(), "file", bytes.view()) && entry_count(dir) == 1);
}

}  // namespace

int main() {
    Contents const old_bytes = durable_writes::contents_of(durable_writes::kOldText);
    Contents const new_bytes = durable_writes::contents_of(durable_writes::kNewText);
    test_each_commit(old_bytes, new_bytes);
    test_a_file_tells_its_exclusive_name();
    test_an_end_in_a_child_leaves_the_name<Rename>(new_bytes);
    test_an_end_in_a_child_leaves_the_name<Keep>(new_bytes);
    test_a_lost_answer_of_the_link(new_bytes);
    test_a_late_call_for_an_ended_name<Rename>(old_bytes, new_bytes);
    test_a_late_call_for_an_ended_name<Keep>(old_bytes, new_bytes);
    test_two_live_writers(old_bytes, new_bytes);
    test_the_owner_removes_the_left_names(old_bytes, new_bytes);
    test_no_hard_links(old_bytes, new_bytes);
    fixy::check::pass(kCtx, "test_os_durable_fallback: all tests passed\n");
    return 0;
}
