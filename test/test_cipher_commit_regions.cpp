// Tests of the commit of many regions in one call (Cipher::commit_regions).
//
//   test_same_store                One call gives the store that a store() and a record_event() of each region
//                                  give: the same commits, the same HEAD and an object for each region.  Its log
//                                  has one record.
//   test_record_of_one_region      A call of one region writes the bytes that a record_event() writes.
//   test_more_than_one_group       A call of 70 regions, which is more than one group.
//   test_objects_that_are_there    A sound object stays, a damaged one gets its image back, and a region that
//                                  stands two times in the call gets two commits.
//   test_stop_at_a_region          A region with no payload, a region that no load takes, and a step that goes
//                                  back each end the call.  The regions before it have their commits.
//   test_stop_at_a_part_of_an_object
//                                  A limit of the size of a file cuts the write of one large object.  The
//                                  kernel gives the count of the part and no error.  No commit names it.
//   test_stop_at_the_first_sync    The sync of the first object fails.  The store holds no commit of the call,
//                                  and the next call passes.
//   test_failed_head               HEAD does not take the new value.  Each commit stands.
//   test_plain_file_system         A file system with no O_TMPFILE.  The files of the call have exclusive names,
//                                  and the file that an earlier owner left goes.
//   test_no_ring                   The kernel refuses io_uring.
//   test_few_descriptors           The process has few descriptors left.  The call makes smaller groups, and each
//                                  region gets its commit.
//   test_child_after_a_fork        A child of the owner commits nothing.
//
// Each look at a store opens it again, so it reads the objects from the disk.

#include "cipher_regions.h"
#include "cipher_store_files.h"
#include "filtered_call.h"
#include "fixy/copy_fork.h"
#include "fixy/process_limits.h"
#include "scratch_dir.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <crucible/Serialize.h>
#include <crucible/cipher/StoreError.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/session/EventLog.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace fs = ::fixy::fs;
using crucible::Cipher;
using crucible::ContentHash;
using crucible::StoreCommitError;
using crucible::StoreError;
using crucible::StoreRegionsStop;
using crucible::test::add_commit;
using crucible::test::CopyFork;
using crucible::test::hash_of_commit;
using crucible::test::holds_commits;
using crucible::test::kTest;
using crucible::test::make_commits;
using crucible::test::make_region_arena;
using crucible::test::make_sized_region;
using crucible::test::open_directory;
using crucible::test::open_store;
using crucible::test::put_bytes;
using crucible::test::read_bytes;
using crucible::test::RegionArena;
using crucible::test::RegionCommits;
using StepId = ::fixy::session::StepId;

// The path of the object of hash under the root of its store: "objects/<2 digits>/<14 digits>".
[[nodiscard]] ::foundation::os::PathText<64> object_path(ContentHash hash) {
    return ::foundation::os::join_path<64>(::fixy::TextLiteral{"objects/"}, ::fixy::HexText<2>{hash.raw() >> 56U},
                                           ::fixy::TextLiteral{"/"}, ::fixy::HexText<14>{hash.raw()});
}

// True when the store name under scratch has an object of the hash, whole or not.
[[nodiscard]] bool has_object(fs::TemporaryDirectory const& scratch, ::fixy::CText name, ContentHash hash) {
    const fs::DirectoryHandle root = open_directory(scratch, name);
    const auto path = object_path(hash);
    return fs::has_entry_at(kTest, root.ref(), path.c_text()).value_or(false);
}

// True when the file name has the same bytes under the two roots.
[[nodiscard]] bool has_same_file(fs::DirectoryHandle const& first, fs::DirectoryHandle const& second,
                                 ::fixy::CText name) {
    const auto left = read_bytes(first, name);
    const auto right = read_bytes(second, name);
    return ::fixy::equal(left.view(), right.view());
}

[[nodiscard]] Cipher::CommitRegionsResult commit_all(Cipher& cipher, RegionCommits const& commits) {
    return cipher.commit_regions(kTest, cipher.mint_open_view(kTest), commits.view());
}

// True when the call stopped after committed regions with reason.
template <class Reason>
[[nodiscard]] bool is_stopped(Cipher::CommitRegionsResult const& result, std::size_t committed, Reason reason) {
    return result.is_err_and([committed, reason](StoreRegionsStop const& stop) {
        return stop.committed == committed && stop.reason == ::fixy::OneOf<StoreError, StoreCommitError>{reason}
            && stop.text().size() != 0;
    });
}

[[nodiscard]] ::fixy::View<Cipher::RegionCommit const> first_of(RegionCommits const& commits, std::size_t count) {
    return commits.view().window(0, count).expect("the case has more commits");
}

void test_same_store(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, 9, 1);
    {
        Cipher one_by_one = open_store(scratch, "one_by_one");
        const auto view = one_by_one.mint_open_view(kTest);
        for (Cipher::RegionCommit const& commit : commits) {
            CRUCIBLE_TEST_ASSERT(
                kTest,
                one_by_one
                    .record_event(kTest, view,
                                  one_by_one.store(kTest, view, commit.payload).expect("the store takes a region"),
                                  commit.step_id)
                    .is_ok());
        }
        Cipher together = open_store(scratch, "together");
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(together, RegionCommits{}).is_ok() && together.empty());
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(together, commits).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, together.head() == one_by_one.head()
                                        && together.last_committed_step() == one_by_one.last_committed_step());
    }
    const fs::DirectoryHandle first = open_directory(scratch, "one_by_one");
    const fs::DirectoryHandle second = open_directory(scratch, "together");
    // The one record of the call has a newline between two lines, and eight frames less.
    CRUCIBLE_TEST_ASSERT(kTest, has_same_file(first, second, "HEAD"));
    CRUCIBLE_TEST_ASSERT(kTest, read_bytes(first, "log").size()
                                    == read_bytes(second, "log").size() + 8 * (fs::kFrameOverheadBytes - 1));
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "one_by_one", commits.view()));
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "together", commits.view()));
}

// The record of one region has the same bytes from each of the two ways.
void test_record_of_one_region(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, 1, 50);
    const Cipher::RegionCommit one = *commits.get(0).expect("the one commit");
    {
        Cipher by_event = open_store(scratch, "by_event");
        const auto view = by_event.mint_open_view(kTest);
        const auto object = by_event.store(kTest, view, one.payload).expect("the store takes a region");
        CRUCIBLE_TEST_ASSERT(kTest, by_event.record_event(kTest, view, object, one.step_id).is_ok());
        Cipher by_call = open_store(scratch, "by_call");
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(by_call, commits).is_ok());
    }
    const fs::DirectoryHandle first = open_directory(scratch, "by_event");
    const fs::DirectoryHandle second = open_directory(scratch, "by_call");
    CRUCIBLE_TEST_ASSERT(kTest, has_same_file(first, second, "log") && has_same_file(first, second, "HEAD"));
}

void test_more_than_one_group(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, 70, 100);
    {
        Cipher cipher = open_store(scratch, "groups");
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(cipher, commits).is_ok());
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "groups", commits.view()));
}

void test_objects_that_are_there(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    RegionCommits commits = make_commits(arena, 5, 200);
    // The region of the first commit again, at a later step.
    add_commit(commits, commits.get(0).expect("the first commit")->payload, 205);
    {
        Cipher cipher = open_store(scratch, "there");
        const auto view = cipher.mint_open_view(kTest);
        for (std::size_t place = 1; place < 3; ++place) {
            CRUCIBLE_TEST_ASSERT(
                kTest, cipher.store(kTest, view, commits.get(place).expect("a commit of the case")->payload).is_ok());
        }
    }
    const std::uint64_t damaged = hash_of_commit(*commits.get(1).expect("the second commit")).raw();
    const auto shard =
        ::foundation::os::join_path<32>(::fixy::TextLiteral{"there/objects/"}, ::fixy::HexText<2>{damaged >> 56U});
    const auto leaf = ::foundation::os::join_path<14>(::fixy::HexText<14>{damaged});
    const ::fixy::FixedArray<std::byte, 3> rest{std::byte{1}, std::byte{2}, std::byte{3}};
    put_bytes(open_directory(scratch, shard.c_text()), leaf.c_text(), rest.view());
    {
        Cipher cipher = open_store(scratch, "there");
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(cipher, commits).is_ok());
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "there", commits.view()));
}

void test_stop_at_a_region(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    const RegionCommits good = make_commits(arena, 6, 300);
    {
        Cipher cipher = open_store(scratch, "no_payload");
        RegionCommits commits{};
        for (Cipher::RegionCommit const& commit : first_of(good, 2))
            add_commit(commits, commit.payload, commit.step_id.raw());
        add_commit(commits,
                   crucible::cipher::content_addressed_payload<crucible::RegionNode, crucible::DagArena>(::fixy::none),
                   302);
        add_commit(commits, good.get(3).expect("a commit of the case")->payload, 303);
        CRUCIBLE_TEST_ASSERT(kTest, is_stopped(commit_all(cipher, commits), 2, StoreError::no_payload));
        CRUCIBLE_TEST_ASSERT(kTest, cipher.last_committed_step() == ::fixy::some(StepId{301}));
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "no_payload", first_of(good, 2)));
    {
        // The hash of the region is not the fold of its ops, so no load would take its object.
        const crucible::DagRef<crucible::RegionNode> forged = make_sized_region(arena, 310, 2);
        forged->content_hash = ContentHash{0x1234};
        Cipher cipher = open_store(scratch, "forged");
        RegionCommits commits{};
        add_commit(commits, good.get(0).expect("a commit of the case")->payload, 300);
        add_commit(commits, Cipher::content_addressed(forged), 301);
        add_commit(commits, good.get(2).expect("a commit of the case")->payload, 302);
        CRUCIBLE_TEST_ASSERT(kTest, is_stopped(commit_all(cipher, commits), 1, StoreError::unloadable_hash));
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "forged", first_of(good, 1)));
    {
        Cipher cipher = open_store(scratch, "step_order");
        RegionCommits commits{};
        for (Cipher::RegionCommit const& commit : first_of(good, 4))
            add_commit(commits, commit.payload, commit.step_id.raw());
        add_commit(commits, good.get(4).expect("a commit of the case")->payload, 7);
        add_commit(commits, good.get(5).expect("a commit of the case")->payload, 305);
        CRUCIBLE_TEST_ASSERT(kTest, is_stopped(commit_all(cipher, commits), 4, StoreCommitError::step_order));
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "step_order", first_of(good, 4)));
}

// Runs the body in a child, whose limits and filters end with it.
template <class Body>
void run_in_a_child(Body const& body) {
    const CopyFork forked = CopyFork::here();
    if (forked.is_child()) {
        body();
        return CopyFork::end_child<void>();
    }
    CRUCIBLE_TEST_ASSERT(kTest, forked.has_child_ended_well());
}

void test_stop_at_a_part_of_an_object(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    RegionCommits commits = make_commits(arena, 2, 400);
    const crucible::DagRef<crucible::RegionNode> large = make_sized_region(arena, 402, 400);
    add_commit(commits, Cipher::content_addressed(large), 402);
    add_commit(commits, Cipher::content_addressed(make_sized_region(arena, 403, 2)), 403);
    constexpr std::size_t kLimit = 65536;
    CRUCIBLE_TEST_ASSERT(kTest, crucible::region_image_size(*large).raw() > kLimit + 4096);
    run_in_a_child([&scratch, &commits] noexcept {
        Cipher cipher = open_store(scratch, "cut_object");
        CRUCIBLE_FATAL_INVARIANT(crucible::test::limit_file_size(kLimit));
        CRUCIBLE_TEST_ASSERT(kTest, is_stopped(commit_all(cipher, commits), 2, StoreError::write_failed));
    });
    CRUCIBLE_TEST_ASSERT(kTest, !has_object(scratch, "cut_object", large->content_hash));
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "cut_object", first_of(commits, 2)));
}

void test_stop_at_the_first_sync(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, 4, 500);
    {
        Cipher cipher = open_store(scratch, "failed_sync");
        {
            const fs::SyncFaultScope fault = fs::SyncFaultScope::arm(kTest, fs::SyncCall::file);
            CRUCIBLE_TEST_ASSERT(kTest, is_stopped(commit_all(cipher, commits), 0, StoreError::write_failed));
            CRUCIBLE_TEST_ASSERT(kTest, cipher.empty());
        }
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(cipher, commits).is_ok());
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "failed_sync", commits.view()));
}

void test_failed_head(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, 3, 600);
    {
        Cipher cipher = open_store(scratch, "failed_head");
        const fs::DirectoryHandle root = open_directory(scratch, "failed_head");
        CRUCIBLE_TEST_ASSERT(kTest, fs::make_directory_at(kTest, root.ref(), "HEAD").is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, is_stopped(commit_all(cipher, commits), 3, StoreCommitError::head_write));
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "failed_head", commits.view()));
}

void test_plain_file_system(fs::TemporaryDirectory const& scratch) {
    using NewFile = ::fixy::atom::fs::mode<fs::open_mode::WriteExclusive>;
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, 6, 700);
    {
        Cipher cipher = open_store(scratch, "plain");
        const fs::DirectoryHandle root = open_directory(scratch, "plain");
        CRUCIBLE_TEST_ASSERT(kTest, fs::mint_file_at<NewFile>(kTest, root.ref(), ".durable-left")
                                        .expect("the test makes a left file")
                                        .consume()
                                        .is_open());
        const fs::PlainFileSystemScope plain = fs::PlainFileSystemScope::arm(kTest);
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(cipher, commits).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, !fs::has_entry_at(kTest, root.ref(), ".durable-left").value_or(true));
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "plain", commits.view()));
}

void test_no_ring(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, 5, 800);
    run_in_a_child([&scratch, &commits] noexcept {
        Cipher cipher = open_store(scratch, "no_ring");
        const bool has_filter = crucible::test::filter_call({.call = crucible::test::FilteredSyscall::io_uring_setup,
                                                             .mask = 0,
                                                             .error = ::fixy::some(::foundation::os::Errno::enosys)});
        if (!has_filter) ::fixy::report(::fixy::Sink::Err, "the host refuses the filter, so io_uring stays\n");
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(cipher, commits).is_ok());
    });
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "no_ring", commits.view()));
}

void test_few_descriptors(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, 9, 850);
    run_in_a_child([&scratch, &commits] noexcept {
        Cipher cipher = open_store(scratch, "many");
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(cipher, commits).is_ok());
        Cipher near_limit = open_store(scratch, "few");
        CRUCIBLE_FATAL_INVARIANT(crucible::test::limit_open_files(24));
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(near_limit, commits).is_ok());
    });
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "few", commits.view()));
    // The log near the limit has more records, so the call made smaller groups.
    CRUCIBLE_TEST_ASSERT(kTest, read_bytes(open_directory(scratch, "few"), "log").size()
                                    > read_bytes(open_directory(scratch, "many"), "log").size());
}

void test_child_after_a_fork(fs::TemporaryDirectory const& scratch) {
    RegionArena arena = make_region_arena();
    const RegionCommits commits = make_commits(arena, 3, 900);
    {
        Cipher cipher = open_store(scratch, "forked");
        run_in_a_child([&cipher, &commits] noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, is_stopped(commit_all(cipher, commits), 0, StoreError::forked_child));
        });
        CRUCIBLE_TEST_ASSERT(kTest, !has_object(scratch, "forked", hash_of_commit(*commits.get(0).expect("a commit"))));
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(cipher, commits).is_ok());
    }
    CRUCIBLE_TEST_ASSERT(kTest, holds_commits(scratch, "forked", commits.view()));
}

}  // namespace

int main() {
    auto made = crucible::test::make_scratch_directory(kTest);
    if (made.is_err()) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] cannot make a scratch directory under /tmp\n");
        return 0;
    }
    const fs::TemporaryDirectory scratch = std::move(made).expect("the scratch directory is made");
    test_same_store(scratch);
    test_record_of_one_region(scratch);
    test_more_than_one_group(scratch);
    test_objects_that_are_there(scratch);
    test_stop_at_a_region(scratch);
    test_stop_at_a_part_of_an_object(scratch);
    test_stop_at_the_first_sync(scratch);
    test_failed_head(scratch);
    test_plain_file_system(scratch);
    test_no_ring(scratch);
    test_few_descriptors(scratch);
    test_child_after_a_fork(scratch);
    return 0;
}
