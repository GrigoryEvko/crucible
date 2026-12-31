// A stop of the owner in a commit of many regions (Cipher::commit_regions).
//
// A traced child opens a store that has two commits, and it commits three more regions in one call.  The test
// ends the child before one system call of that call, and then opens the store.  It does so for each system
// call, from the first one to the last one.  So a stop falls after the bytes of the objects, between two of
// their names, after the names, after the syncs of the shards, between two records of the log, before HEAD,
// and in each step between them.
//
// Each open must find the commits before the call and the first regions of the call, with no loss, and each
// commit must load its whole object from the disk.  Then the store takes the rest of the regions.
//
// The stop ends a process and not the host, so the bytes that a process wrote stay.  The order of the syncs
// that a loss of the power needs comes from the types of fixy/os/DurableBatch.h: only a file whose bytes are
// on the disk gets a name, and only a file whose entry is there ends its commit.
//
// A host that refuses ptrace gives a skip.

#include "cipher_regions.h"
#include "cipher_store_files.h"
#include "scratch_dir.h"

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
using crucible::test::holds_commits;
using crucible::test::kTest;
using crucible::test::make_commits;
using crucible::test::make_region_arena;
using crucible::test::open_directory;
using crucible::test::open_store;
using crucible::test::RegionArena;
using crucible::test::RegionCommits;
using foundation::os::Visit;
using Commits = ::fixy::View<Cipher::RegionCommit const>;
using StoreName = ::foundation::os::PathText<8>;

// The commits that the store has before the call of the child, and the regions of that call.
constexpr std::size_t kBefore = 2;
constexpr std::size_t kInCall = 3;

// The offset of a read that the child makes after its open.  The tracer finds the start of the commit by it.
constexpr std::int64_t kMark = 0x5AB1E0FF5E7;

// The longest time that a child takes.
constexpr fp::WaitLimit kLimit{120000};

void commit_part(Cipher& cipher, Commits commits) {
    CRUCIBLE_TEST_ASSERT(kTest, cipher.commit_regions(kTest, cipher.mint_open_view(kTest), commits).is_ok());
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

// The end of a child: true for a child that passed its call, and false for one that the test stopped.
struct CutEnd {
    bool has_passed = false;
    bool is_refused = false;
};

// Commits the regions to the store name in a child, and ends the child before the system call number cut
// after the mark.
[[nodiscard]] CutEnd cut_commit(fs::TemporaryDirectory const& scratch, StoreName const& name, Commits commits,
                                std::size_t cut) {
    ::fixy::Result<fp::TracedChild, foundation::os::Errno> started =
        fp::spawn_traced_child(kTest, fp::TracedMemory::sealed, [&scratch, &name, commits]() noexcept {
            Cipher cipher = open_store(scratch, name.c_text().view());
            mark_the_start(scratch, name);
            commit_part(cipher, commits);
            fp::exit_now(kTest, std::uint8_t{0});
        });
    if (started.is_err()) return CutEnd{.is_refused = true};
    bool is_marked = false;
    std::size_t calls = 0;
    const auto traced = fp::trace_within(std::move(started).expect("the child started"), kLimit,
                                         [&is_marked, &calls, cut](fp::SyscallStop const& stop) noexcept {
                                             return stop.match(
                                                 [&is_marked, &calls, cut](fp::SyscallEntry const& entry) noexcept {
                                                     if (!is_marked) {
                                                         is_marked = entry.argument(fp::SyscallArgument::fourth)
                                                                  == static_cast<std::uint64_t>(kMark);
                                                         return Visit::proceed;
                                                     }
                                                     ++calls;
                                                     return calls == cut ? Visit::stop : Visit::proceed;
                                                 },
                                                 [](fp::SyscallExit const&) noexcept { return Visit::proceed; });
                                         });
    CRUCIBLE_TEST_ASSERT(kTest, is_marked && traced.is_ok());
    const bool has_passed = traced.is_ok_and([](fp::ChildReport const& report) { return report.is_exit_with(0); });
    CRUCIBLE_TEST_ASSERT(kTest, has_passed || calls == cut);
    return CutEnd{.has_passed = has_passed};
}

// The count of the commits that the open of the store name finds.
[[nodiscard]] std::size_t count_commits(fs::TemporaryDirectory const& scratch, StoreName const& name, Commits commits) {
    const Cipher reopened = open_store(scratch, name.c_text().view());
    const auto last = reopened.last_committed_step();
    std::size_t count = 0;
    for (Cipher::RegionCommit const& commit : commits) {
        const bool is_there = last.is_some_and(
            [&commit](::fixy::session::StepId step) noexcept { return commit.step_id.raw() <= step.raw(); });
        count += is_there ? 1U : 0U;
    }
    return count;
}

[[nodiscard]] Commits part_of(RegionCommits const& commits, std::size_t first, std::size_t count) {
    return commits.view().window(first, count).expect("the case has more commits");
}

}  // namespace

int main() {
    auto made = crucible::test::make_scratch_directory(kTest);
    if (made.is_err()) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] cannot make a scratch directory under /tmp\n");
        return 0;
    }
    const fs::TemporaryDirectory scratch = std::move(made).expect("the scratch directory is made");
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, kBefore + kInCall, 1);
    ::fixy::BitSet<kBefore + kInCall + 1> found{};
    std::size_t cut = 1;
    for (bool has_passed = false; !has_passed; ++cut) {
        const StoreName name = ::foundation::os::join_path<StoreName::capacity>(::fixy::TextLiteral{"cut-"},
                                                                                ::fixy::HexText<4>{std::uint64_t{cut}});
        const ::fixy::TextView store = name.c_text().view();
        {
            Cipher cipher = open_store(scratch, store);
            commit_part(cipher, part_of(commits, 0, kBefore));
        }
        const CutEnd end = cut_commit(scratch, name, part_of(commits, kBefore, kInCall), cut);
        if (end.is_refused) {
            ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses the trace of a child\n");
            return 0;
        }
        const std::size_t held = count_commits(scratch, name, commits.view());
        CRUCIBLE_TEST_ASSERT(kTest, held >= kBefore && holds_commits(scratch, store, part_of(commits, 0, held)));
        found.set(::fixy::Index<kBefore + kInCall + 1>::check(held).expect("the case has five commits"));
        has_passed = end.has_passed;
        CRUCIBLE_TEST_ASSERT(kTest, !has_passed || held == commits.size());
        {
            Cipher cipher = open_store(scratch, store);
            commit_part(cipher, part_of(commits, held, commits.size() - held));
        }
        CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, store, commits.view()));
    }
    // A stop found each count of the regions of the call.
    CRUCIBLE_TEST_ASSERT(kTest, found.size() == kInCall + 1);
    ::fixy::report(::fixy::Sink::Out, "the store opened after a stop before each of {} system calls\n", cut - 2);
    return 0;
}
