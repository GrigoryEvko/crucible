// A stop in a commit of many regions (Cipher::commit_regions).  The store has two commits, and one call commits
// a group of 1, 2, 63 or 64 regions more.  After each stop the store must open with no commit of the group or
// with each of them, and each commit must load its whole object from the disk.
//
// Stop of the owner
//   A traced child makes the call, and the test ends it before one system call.  For 1 and 2 regions, it does so
//   for each system call of the call, one after the other.  So a stop falls after the bytes of the objects,
//   between two of their names, after the names, after the syncs of the shards, before and after the record of
//   the log, before HEAD, and in each step between them.  A group of 63 or 64 regions makes the same kinds of
//   call about 610 times.  The group of 63 stops before the middle call of each kind, and the group of 64 before
//   the first and the last call of each kind.  So each group has a stop in each kind of step: the directories of
//   the shards, the bytes of the objects, their names, the record of the log, each kind of sync, and HEAD.  Then
//   the store takes the regions that it does not have.  A host that refuses ptrace gives a skip.
//
// Loss of the power
//   The disk writes the sectors of an append in any order, and a loss of the power keeps some of them.  The test
//   plants the log that has each set of the sectors of the last record.  A lost sector has zeros, or the bytes
//   of an older and longer log at the same place, whose tail then also stands behind the record.  The log can
//   end at the end of each sector too.  Over zeros the store opens each time.  Over an older log it can also
//   refuse the open as a damage, because whole records of that log stand behind a cut one.
//
// The order of the syncs before the record comes from the types of fixy/os/DurableBatch.h: only a file whose
// bytes are on the disk gets a name, and only a file whose entry is there ends its commit.

#include "cipher_regions.h"
#include "cipher_store_files.h"
#include "scratch_dir.h"
#include "test_part.h"

#include <crucible/Cipher.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/session/EventLog.h>
#include <foundation/os/Directory.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace fs = ::fixy::fs;
namespace fp = ::fixy::process;
using crucible::Cipher;
using crucible::ContentHash;
using crucible::test::commit;
using crucible::test::hash_of_commit;
using crucible::test::holds_commits;
using crucible::test::kTest;
using crucible::test::make_commits;
using crucible::test::make_region_arena;
using crucible::test::open_directory;
using crucible::test::open_result;
using crucible::test::open_store;
using crucible::test::put_bytes;
using crucible::test::read_bytes;
using crucible::test::RegionArena;
using crucible::test::RegionCommits;
using crucible::test::StoreBytes;
using foundation::os::Visit;
using Commits = ::fixy::View<Cipher::RegionCommit const>;
using StoreName = ::foundation::os::PathText<10>;

// The commits that the store has before the call.
constexpr std::uint32_t kBefore = 2;

// The offset of a read that the child makes after its open.  The tracer finds the start of the commit by it.
constexpr std::int64_t kMark = 0x5AB1E0FF5E7;

// The system calls of a child after its mark, in their order.  A look of the tracer at the child takes up to 100
// microseconds, so a stop behind 600 calls takes up to a quarter of a second.
constexpr std::size_t kMostCalls = 1024;
using Calls = ::fixy::FixedList<fp::SyscallNumber, kMostCalls>;

// The most stops that can fall away, because a signal added a call to the first child and not to a later one.
constexpr std::size_t kMostLostStops = 2;

// The unit of the bytes that a disk writes or loses.
constexpr std::size_t kSector = 512;

// The longest time that a child takes.
constexpr fp::WaitLimit kLimit{120000};

void commit_part(Cipher& cipher, Commits commits) {
    CRUCIBLE_TEST_ASSERT(kTest, cipher.commit_regions(kTest, cipher.mint_open_view(kTest), commits).is_ok());
}

[[nodiscard]] Commits part_of(RegionCommits const& commits, std::size_t first, std::size_t count) {
    return commits.view().window(first, count).expect("the case has more commits");
}

// Reads the log of the store at the offset kMark, which is past its end.
void mark_the_start(fs::TemporaryDirectory const& scratch, StoreName const& name) {
    const fs::DirectoryHandle root = open_directory(scratch, name.c_text());
    const fs::FileOf<fs::read_only> log =
        fs::mint_file_at<fs::read_only>(kTest, root.ref(), "log").expect("the store has a log").consume();
    const auto [count, buffer] = ::fixy::with_mut(
        ::fixy::mint_heap_array(kTest.cap().alloc, ::fixy::HeapCount<std::byte>::constant<1>(), std::byte{0}),
        [&log](auto run) noexcept {
            return fs::read_full_at(kTest, log.ref(), std::move(run), fs::FileOffset{kMark}).value_or(1);
        });
    CRUCIBLE_TEST_ASSERT(kTest, count == 0 && buffer.size() == 1);
}

// The system call before which a child ends: the call number nth of its kind.  The place is its number in the
// whole call, and it names the store of the child.  A cut with nth of zero ends no child.
struct Cut {
    fp::SyscallNumber kind{};
    std::size_t nth = 0;
    std::size_t place = 0;
};

// The end of a child: true for a child that passed its call, true when the store has the group, and the system
// calls that the child made.
struct CutEnd {
    bool has_passed = false;
    bool has_group = false;
    Calls calls{};
};

// Commits the regions to the store name in a child, and ends the child at the cut.  No value for a host that
// refuses the trace.
[[nodiscard]] ::fixy::Option<CutEnd> cut_commit(fs::TemporaryDirectory const& scratch, StoreName const& name,
                                                Commits commits, Cut cut) {
    ::fixy::Result<fp::TracedChild, foundation::os::Errno> started =
        fp::spawn_traced_child(kTest, fp::TracedMemory::sealed, [&scratch, &name, commits]() noexcept {
            Cipher cipher = open_store(scratch, name.c_text().view());
            mark_the_start(scratch, name);
            commit_part(cipher, commits);
            fp::exit_now(kTest, std::uint8_t{0});
        });
    if (started.is_err()) return ::fixy::none;
    bool is_marked = false;
    bool is_cut = false;
    std::size_t of_kind = 0;
    Calls calls{};
    const auto take_entry = [&is_marked, &is_cut, &of_kind, &calls, cut](fp::SyscallEntry const& entry) noexcept {
        if (!is_marked) {
            is_marked = entry.argument(fp::SyscallArgument::fourth) == static_cast<std::uint64_t>(kMark);
            return Visit::proceed;
        }
        static_cast<void>(calls.append(entry.number()).expect("a commit makes fewer than kMostCalls calls"));
        of_kind += entry.number() == cut.kind ? 1U : 0U;
        is_cut = entry.number() == cut.kind && of_kind == cut.nth;
        return is_cut ? Visit::stop : Visit::proceed;
    };
    const auto traced = fp::trace_within(
        std::move(started).expect("the child started"), kLimit, [&take_entry](fp::SyscallStop const& stop) noexcept {
            return stop.match(take_entry, [](fp::SyscallExit const&) noexcept { return Visit::proceed; });
        });
    CRUCIBLE_TEST_ASSERT(kTest, is_marked && traced.is_ok());
    const bool has_passed = traced.is_ok_and([](fp::ChildReport const& report) { return report.is_exit_with(0); });
    CRUCIBLE_TEST_ASSERT(kTest, has_passed != is_cut);
    return ::fixy::some(CutEnd{.has_passed = has_passed, .calls = calls});
}

// The count of the commits that the open of the store name finds.
[[nodiscard]] std::size_t count_commits(fs::TemporaryDirectory const& scratch, ::fixy::TextView store,
                                        Commits commits) {
    const Cipher reopened = open_store(scratch, store);
    const auto last = reopened.last_committed_step();
    std::size_t count = 0;
    for (Cipher::RegionCommit const& commit : commits) {
        const bool is_there = last.is_some_and(
            [&commit](::fixy::session::StepId step) noexcept { return commit.step_id.raw() <= step.raw(); });
        count += is_there ? 1U : 0U;
    }
    return count;
}

// Ends the owner of a store at the cut of the commit of a group, and looks at the store.  The value is the end of
// the child, or no value for a host that refuses the trace.
[[nodiscard]] ::fixy::Option<CutEnd> stop_the_owner(fs::TemporaryDirectory const& scratch, RegionCommits const& commits,
                                                    Cut cut) {
    const std::size_t group = commits.size() - kBefore;
    const StoreName name = ::foundation::os::join_path<StoreName::capacity>(
        ::fixy::TextLiteral{"c"}, ::fixy::HexText<2>{std::uint64_t{group}}, ::fixy::TextLiteral{"-"},
        ::fixy::HexText<4>{std::uint64_t{cut.place}});
    const ::fixy::TextView store = name.c_text().view();
    {
        Cipher cipher = open_store(scratch, store);
        commit_part(cipher, part_of(commits, 0, kBefore));
    }
    CRUCIBLE_TRY(end, cut_commit(scratch, name, part_of(commits, kBefore, group), cut));
    const std::size_t held = count_commits(scratch, store, commits.view());
    CRUCIBLE_TEST_ASSERT(kTest, held == commits.size() || (held == kBefore && !end.has_passed));
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, store, part_of(commits, 0, held)));
    {
        Cipher cipher = open_store(scratch, store);
        commit_part(cipher, part_of(commits, held, commits.size() - held));
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, store, commits.view()));
    return ::fixy::some(CutEnd{.has_passed = end.has_passed, .has_group = held == commits.size(), .calls = end.calls});
}

// The count of the calls of a kind.
[[nodiscard]] std::size_t count_kind(::fixy::View<fp::SyscallNumber const> calls, fp::SyscallNumber kind) noexcept {
    std::size_t count = 0;
    for (const fp::SyscallNumber call : calls)
        count += call == kind ? 1U : 0U;
    return count;
}

// True when a group stops before the call number nth of the calls of a kind (the stop of the owner).
[[nodiscard]] constexpr bool takes_stop(std::size_t group, std::size_t nth, std::size_t of_kind) noexcept {
    if (group <= 2) return true;
    return group % 2 == 1 ? nth == (of_kind + 1) / 2 : nth == 1 || nth == of_kind;
}

// Ends the owner at the calls of a commit of a group.  True when the host lets the test trace a child.
[[nodiscard]] bool stop_the_owner_at_the_calls(fs::TemporaryDirectory const& scratch, RegionCommits const& commits) {
    CRUCIBLE_LET_ELSE(whole, stop_the_owner(scratch, commits, Cut{}), false);
    const std::size_t group = commits.size() - kBefore;
    const ::fixy::View<fp::SyscallNumber const> calls = whole.calls.view();
    std::size_t taken = 0;
    std::size_t stops = 0;
    std::size_t stops_with_group = 0;
    std::size_t place = 0;
    for (const fp::SyscallNumber kind : calls) {
        ++place;
        const std::size_t nth = count_kind(calls.window(0, place).expect("the place is in the call"), kind);
        if (!takes_stop(group, nth, count_kind(calls, kind))) continue;
        const CutEnd end = stop_the_owner(scratch, commits, Cut{.kind = kind, .nth = nth, .place = place})
                               .expect("the host let the first child be traced");
        ++taken;
        stops += end.has_passed ? 0U : 1U;
        stops_with_group += end.has_group && !end.has_passed ? 1U : 0U;
    }
    ::fixy::report(::fixy::Sink::Out,
                   "{} regions: the store opened after a stop at {} of {} system calls, {} times with the group\n",
                   group, stops, calls.size(), stops_with_group);
    // Some of the stops fall before the record of the log and some behind it.
    CRUCIBLE_TEST_ASSERT(kTest, stops + kMostLostStops >= taken && stops_with_group > 0 && stops_with_group < stops);
    return true;
}

// The bytes of a log at a loss of the power, and what it can lose.
struct LostPower {
    StoreBytes before{};
    StoreBytes after{};
    // An older log that starts with the bytes of before and is longer than after.
    StoreBytes older{};
    // HEAD before the append, because the commit writes it after the record.
    StoreBytes head{};
};

// The log after a loss of the power that kept the sectors of the set kept, from the sector of the first byte of
// the record on.  A lost sector has zeros or the bytes of the older log.  The log has end bytes.
[[nodiscard]] StoreBytes plant(LostPower const& power, std::uint64_t kept, bool has_older, std::size_t end) {
    const std::size_t first_sector = power.before.size() / kSector;
    return ::fixy::mint_heap_array_with<std::byte>(
        kTest.cap().alloc, ::fixy::HeapCount<std::byte>::expect_fits(end, "a log of the case fits"),
        [&power, kept, has_older, first_sector](std::size_t place) noexcept {
            const bool is_kept = place < power.before.size()
                              || (place < power.after.size() && ((kept >> (place / kSector - first_sector)) & 1U) != 0);
            if (is_kept) return *power.after.view().get(place).expect("the log holds the record");
            return has_older ? *power.older.view().get(place).expect("the older log is longer") : std::byte{0};
        });
}

// Opens the store on the planted log.  It has each commit of the group or none, and over zeros it opens and
// takes the next commit.  True when it has the group.
[[nodiscard]] bool opens_whole_or_without(fs::TemporaryDirectory const& scratch, RegionCommits const& commits,
                                          LostPower const& power, StoreBytes const& planted, bool has_older) {
    const fs::DirectoryHandle root = open_directory(scratch, "power");
    put_bytes(root, "log", planted.view());
    put_bytes(root, "HEAD", power.head.view());
    const Commits group = part_of(commits, kBefore, commits.size() - kBefore);
    return open_result(scratch, "power")
        .match(
            [&group, has_older](Cipher opened) {
                const auto view = opened.mint_open_view(kTest);
                std::size_t held = 0;
                for (Cipher::RegionCommit const& commit : group)
                    held += opened.hash_at_step(view, commit.step_id) == hash_of_commit(commit) ? 1U : 0U;
                CRUCIBLE_TEST_ASSERT(kTest, held == 0 || held == group.size());
                CRUCIBLE_TEST_ASSERT(kTest, opened.log_loss().skipped_records == 0);
                if (!has_older) {
                    CRUCIBLE_TEST_ASSERT(kTest, opened.last_committed_step().is_some_and([held, &group](auto last) {
                        return last.raw() == kBefore + (held == 0 ? 0 : group.size());
                    }));
                    commit(opened, 1, 1000);
                    CRUCIBLE_TEST_ASSERT(
                        kTest, opened.last_committed_step().is_some_and([](auto last) { return last.raw() == 1000; }));
                }
                return held != 0;
            },
            [has_older](Cipher::OpenRefusal refusal) {
                CRUCIBLE_TEST_ASSERT(kTest, has_older && refusal.reason() == Cipher::OpenError::log_damaged);
                return false;
            });
}

// Plants each log that a loss of the power can leave in the append of the record of a group.
void lose_the_power(fs::TemporaryDirectory const& scratch, RegionCommits const& commits) {
    LostPower power{};
    {
        Cipher cipher = open_store(scratch, "older");
        commit_part(cipher, part_of(commits, 0, kBefore));
        for (std::uint64_t order = 1; order <= 80; ++order)
            commit(cipher, order, kBefore + order);
    }
    power.older = read_bytes(open_directory(scratch, "older"), "log");
    {
        Cipher cipher = open_store(scratch, "power");
        commit_part(cipher, part_of(commits, 0, kBefore));
        power.before = read_bytes(open_directory(scratch, "power"), "log");
        power.head = read_bytes(open_directory(scratch, "power"), "HEAD");
        commit_part(cipher, part_of(commits, kBefore, commits.size() - kBefore));
        power.after = read_bytes(open_directory(scratch, "power"), "log");
    }
    const std::size_t first = power.before.size();
    const std::size_t end = power.after.size();
    CRUCIBLE_TEST_ASSERT(kTest, power.older.size() > end && end <= fs::kMaxFrameBytes);
    const std::size_t sectors = (end - 1) / kSector - first / kSector + 1;
    const std::uint64_t all = (std::uint64_t{1} << sectors) - 1;
    const auto has_group = [&scratch, &commits, &power](std::uint64_t kept, bool has_older, std::size_t size) {
        return opens_whole_or_without(scratch, commits, power, plant(power, kept, has_older, size), has_older);
    };
    for (std::uint64_t kept = 0; kept <= all; ++kept) {
        CRUCIBLE_TEST_ASSERT(kTest, has_group(kept, false, end) == (kept == all));
        // The tail of the older log stands behind the record too.
        CRUCIBLE_TEST_ASSERT(kTest, !has_group(kept, true, power.older.size()) || kept == all);
    }
    // The file ends at the end of a sector inside of the record, and inside of its first and its last sector.
    for (std::size_t cut = (first / kSector + 1) * kSector; cut < end; cut += kSector)
        CRUCIBLE_TEST_ASSERT(kTest, !has_group(all, false, cut));
    for (const std::size_t cut : ::fixy::FixedArray<std::size_t, 4>{first, first + 1, first + 5, end - 1})
        CRUCIBLE_TEST_ASSERT(kTest, !has_group(all, false, cut));
}

}  // namespace

int main() {
    // The groups, each with the name of its part, which is the count of its regions.
    struct Group {
        ::fixy::TextView part;
        std::uint32_t regions = 0;
    };
    constexpr ::fixy::FixedArray<Group, 4> kGroups{Group{.part = "1", .regions = 1}, Group{.part = "2", .regions = 2},
                                                   Group{.part = "63", .regions = 63},
                                                   Group{.part = "64", .regions = 64}};
    crucible::test::TestPart part{};
    bool can_trace = true;
    for (Group const& one : kGroups.view()) {
        if (!part.runs(one.part)) continue;
        const std::uint32_t group = one.regions;
        // Each group has its own directory, which ends with it.
        auto made = crucible::test::make_scratch_directory(kTest);
        if (made.is_err()) {
            ::fixy::report(::fixy::Sink::Err, "[skipped] cannot make a scratch directory under /tmp\n");
            return 0;
        }
        const fs::TemporaryDirectory scratch = std::move(made).expect("the scratch directory is made");
        RegionArena arena = make_region_arena();
        // The regions of a large group have one op, because each look at the store loads all of them.
        const RegionCommits commits = make_commits(arena, kBefore + group, 1, group <= 2 ? 23 : 1);
        lose_the_power(scratch, commits);
        can_trace = can_trace && stop_the_owner_at_the_calls(scratch, commits);
    }
    part.expect_some();
    if (!can_trace) ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses the trace of a child\n");
    return 0;
}
