// A store on a disk whose syncs fail (test/synced_disk.h).  Linux tells a failed sync one time, and a later
// sync passes with the lost entry still only in memory.  So each commit that a call answered must be there with
// its whole object in each state that a loss of the power can leave, also when a later call or a second sync
// passed after the failed one.
//
// Named cases
//   lose_the_shards        The one sync of objects fails in a call of three regions.  The call commits none,
//                          and no later call does.  Each later call tells that the directory is poisoned.
//   lose_a_shared_shard    Two regions of one call have one shard, and its sync fails.  The call commits none
//                          of the two, and the next call writes both again.
//   lose_a_shard_in_turn   The same for the store() of one region: the second store() finds the object, and
//                          its commit has it on the disk.
//   lose_the_root          The sync of the root fails in the open.  No commit passes.
//   lose_the_parent        The open makes the root of the store, and the sync of its parent fails.  No later
//                          open of that root or of one beneath it passes, also when another thread makes the root
//                          in the middle of the open.
//   fail_one_open          One call to openat2 fails in the open that makes the root, at each place of the open.
//                          A later open that passes has its root on the disk.
//   lose_a_session         The sync behind the name of a batch of events fails.  The next persist finds the
//                          batch, and writes it again before the index names it.
//   start_no_worker        The kernel cancels each request, as with no thread left for a worker.  Each region
//                          gets its commit.
//   keep_descriptors_free  The process can have 100 open files, and one call commits 64 regions.  While a group
//                          waits, the process can still open about a quarter of them.
//
// Random cases
//   A seed gives a store with some commits and some objects, and one to three calls.  Each call commits 1 to 80
//   regions in one call or one after the other, with one kind of fault at a random place.  After a failed call,
//   the next call often takes the same regions again.  The states come after each call of the kernel.
//
// CRUCIBLE_DISK_MODEL_SEEDS gives the count of the seeds.  A preset of the nightly takes many.

#include "../src/CipherObjects.h"
#include "cipher_regions.h"
#include "cipher_session_log.h"
#include "cipher_store_files.h"
#include "fixy/process_limits.h"
#include "foundation/philox_stream.h"
#include "scratch_dir.h"
#include "synced_disk.h"
#include "test_part.h"

#include <crucible/Cipher.h>
#include <crucible/cipher/StoreError.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/session/EventLog.h>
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
using crucible::StoreCommitError;
using crucible::StoreError;
using crucible::test::add_commit;
using crucible::test::DiskFault;
using crucible::test::DiskFaults;
using crucible::test::FaultSite;
using crucible::test::hash_of_commit;
using crucible::test::kTest;
using crucible::test::make_region_arena;
using crucible::test::make_sized_region;
using crucible::test::open_result;
using crucible::test::open_store;
using crucible::test::PhiloxStream;
using crucible::test::RegionArena;
using crucible::test::RegionCommits;
using crucible::test::StatesLooked;
using crucible::test::StateTree;
using crucible::test::store_path;
using crucible::test::SyncedDisk;
using ::foundation::os::Errno;
using StoreName = ::foundation::os::PathText<16>;
using Payload = Cipher::ContentAddressedRegionPayload;

// The way in which a call commits its regions.
enum class Way : std::uint8_t {
    one_call,
    in_turn,
};

// A commit that a call asked for.
struct Asked {
    ContentHash hash{};
    std::uint64_t step = 0;
};
using AskedList = ::fixy::FixedList<Asked, 512>;

// The places of the calls to openat2 that fail_one_open and lose_the_parent try.  A place past the last call hits
// nothing.
constexpr std::uint32_t kFailedOpens = 24;

// What a call answered: the count of its commits, and true when the append to the log failed.  The log can then
// hold commits that the call did not answer, so no call follows.  refusal is the reason of the store for an object
// that it did not write.
struct Answer {
    std::size_t committed = 0;
    bool has_append_error = false;
    ::fixy::Option<StoreError> refusal{};
};

[[nodiscard]] bool is_append_error(StoreCommitError error) noexcept {
    return error == StoreCommitError::log_append || error == StoreCommitError::log_poisoned;
}

[[nodiscard]] Answer commit_in_one_call(Cipher& cipher, ::fixy::View<Cipher::RegionCommit const> commits) {
    return cipher.commit_regions(kTest, cipher.mint_open_view(kTest), commits)
        .match([&commits](::fixy::Unit) { return Answer{.committed = commits.size()}; },
               [](crucible::StoreRegionsStop stop) {
                   Answer answer{.committed = stop.committed};
                   stop.reason.match(
                       [&answer](StoreError reason) { answer.refusal = ::fixy::some(reason); },
                       [&answer](StoreCommitError error) { answer.has_append_error = is_append_error(error); });
                   return answer;
               });
}

[[nodiscard]] Answer commit_in_turn(Cipher& cipher, ::fixy::View<Cipher::RegionCommit const> commits) {
    const auto view = cipher.mint_open_view(kTest);
    Answer answer{};
    for (Cipher::RegionCommit const& commit : commits) {
        const bool goes_on = cipher.store(kTest, view, commit.payload)
                                 .match(
                                     [&](crucible::StoredObject object) {
                                         return cipher.record_event(kTest, view, object, commit.step_id)
                                             .match(
                                                 [&answer](::fixy::Unit) {
                                                     ++answer.committed;
                                                     return true;
                                                 },
                                                 [&answer](StoreCommitError error) {
                                                     // The log holds the commit when only HEAD fails.
                                                     answer.committed +=
                                                         error == StoreCommitError::head_write ? 1U : 0U;
                                                     answer.has_append_error = is_append_error(error);
                                                     return false;
                                                 });
                                     },
                                     [&answer](StoreError reason) {
                                         answer.refusal = ::fixy::some(reason);
                                         return false;
                                     });
        if (!goes_on) break;
    }
    return answer;
}

[[nodiscard]] Answer commit_all(Cipher& cipher, Way way, ::fixy::View<Cipher::RegionCommit const> commits) {
    return way == Way::one_call ? commit_in_one_call(cipher, commits) : commit_in_turn(cipher, commits);
}

// The file of the object of a hash, from the root of its store.
[[nodiscard]] auto object_file_of(ContentHash hash) noexcept {
    return ::foundation::os::join_path<32>(::fixy::TextLiteral{"objects/"},
                                           crucible::detail_store::object_shard_(hash.raw()), ::fixy::TextLiteral{"/"},
                                           crucible::detail_store::object_leaf_(hash.raw()));
}

// The reason that the store at state is wrong after promised answered commits of asked, or no text.  The load of an
// object depends on its file alone, so each file is loaded one time for the states in a row that have the same bytes.
[[nodiscard]] ::fixy::TextView fault_of_state(fs::TemporaryDirectory const& scratch, StateTree& tree,
                                              AskedList const& asked, std::size_t promised) {
    auto opened = open_result(scratch, "state");
    if (opened.is_err()) return ::fixy::TextView{"the open refuses the store"};
    const Cipher store = std::move(opened).expect("the test for a refusal returned");
    const auto view = store.mint_open_view(kTest);
    const std::uint64_t last =
        store.last_committed_step().match([](auto step) { return step.raw(); }, []() { return std::uint64_t{0}; });
    RegionArena arena = make_region_arena();
    std::size_t held = 0;
    for (Asked const& commit : asked) {
        if (commit.step > last) break;
        ++held;
        if (store.hash_at_step(view, ::fixy::session::StepId{commit.step}) != commit.hash)
            return ::fixy::TextView{"a step has a wrong region"};
        const auto file = object_file_of(commit.hash);
        if (tree.was_read(file.c_text().view())) continue;
        if (store.load_content_addressed(kTest, view, kTest.cap().alloc, commit.hash, arena).is_err()) {
            return held <= promised ? ::fixy::TextView{"an answered commit has no object"}
                                    : ::fixy::TextView{"the log names a region with no object"};
        }
        tree.note_read(file.c_text().view());
    }
    if (held < promised) return ::fixy::TextView{"an answered commit is not there"};
    if (store.log_loss().skipped_records != 0) return ::fixy::TextView{"the open skipped a record"};
    return ::fixy::TextView{};
}

// The run of one case: the store "store" under scratch on the model of the disk.
class Run final {
public:
    Run(fs::TemporaryDirectory const& scratch, Cipher& cipher) : scratch_{scratch}, cipher_{cipher} {}

    // Puts commits into the store before the model starts.
    void commit_before(RegionCommits const& commits) {
        CRUCIBLE_TEST_ASSERT(kTest, commit_all(cipher_, Way::one_call, commits.view()).committed == commits.size());
        take(commits, commits.size());
        promise(commits.size());
    }

    // Commits with a fault, and keeps the states of the call and the ones after its answer.
    [[nodiscard]] Answer commit(Way way, RegionCommits const& commits, DiskFaults const& faults) {
        SyncedDisk& disk = SyncedDisk::of_process();
        take(commits, commits.size());
        disk.start(faults);
        const Answer answer = commit_all(cipher_, way, commits.view());
        disk.stop();
        promise(answer.committed);
        disk.keep_states();
        look();
        // A later call can use the steps of the commits that did not pass.
        if (!answer.has_append_error) drop_behind(answered_);
        return answer;
    }

    // Opens the kept states.  Each of them must hold each answered commit.
    void look() {
        const StatesLooked looked =
            SyncedDisk::of_process().look_at_states(scratch_, "state", [this](StateTree& tree, std::size_t promised) {
                return fault_of_state(scratch_, tree, asked_, promised);
            });
        states_ += looked.states;
        wrong_ += looked.wrong;
    }

    [[nodiscard]] std::size_t wrong() const { return wrong_; }
    [[nodiscard]] std::size_t states() const { return states_; }

private:
    void take(RegionCommits const& commits, std::size_t count) {
        for (Cipher::RegionCommit const& commit : commits.view().window(0, count).expect("a part of the commits"))
            static_cast<void>(asked_.append(Asked{.hash = hash_of_commit(commit), .step = commit.step_id.raw()})
                                  .expect("a case is small"));
    }

    void promise(std::size_t count) {
        answered_ += count;
        SyncedDisk::of_process().promised = answered_;
    }

    void drop_behind(std::size_t count) {
        while (asked_.size() > count)
            static_cast<void>(asked_.take_last().is_some());
    }

    fs::TemporaryDirectory const& scratch_;
    Cipher& cipher_;
    AskedList asked_{};
    std::size_t answered_ = 0;
    std::size_t states_ = 0;
    std::size_t wrong_ = 0;
};

// Runs body(scratch) in a child, whose filter ends with it.  The child gives 0 for a case with no wrong state,
// and 2 for a host that refuses the filter.
template <class Body>
void run_case(::fixy::TextView name, Body const& body) {
    constexpr std::uint8_t kRight = 0;
    constexpr std::uint8_t kSkipped = 2;
    fp::Child child = fp::spawn_child(kTest, [&body]() noexcept {
                          auto made = crucible::test::make_scratch_directory(kTest);
                          if (made.is_err()) fp::exit_now(kTest, kSkipped);
                          const fs::TemporaryDirectory scratch =
                              std::move(made).expect("the scratch directory is made");
                          fp::exit_now(kTest, body(scratch) ? kRight : std::uint8_t{1});
                      }).expect("the test starts a child");
    const fp::ChildReport ended = fp::wait(std::move(child)).expect("the test waits for its child");
    const bool is_skipped = ended.is_exit_with(kSkipped);
    if (is_skipped) ::fixy::report(::fixy::Sink::Err, "[skipped] {}: the host refuses a filter\n", name);
    const bool is_right = ended.is_exit_with(kRight);
    // The door of a child keeps the reports of it.
    if (!is_right && !is_skipped) ::fixy::report(::fixy::Sink::Err, "{} fails:\n{}", name, ended.output());
    CRUCIBLE_TEST_ASSERT(kTest, is_right || is_skipped);
}

[[nodiscard]] DiskFaults one_fault(DiskFault fault) {
    DiskFaults faults{};
    static_cast<void>(faults.append(fault).expect("a call has at most two faults"));
    return faults;
}

// Starts the model on the store under scratch.  A host that refuses the filter ends the child with a skip.
void watch_store(fs::TemporaryDirectory const& scratch, std::uint64_t seed) {
    const auto path = store_path(scratch, "store");
    if (!SyncedDisk::of_process().watch(path.c_text().view(), seed)) fp::exit_now(kTest, std::uint8_t{2});
}

[[nodiscard]] std::uint64_t shard_of(ContentHash hash) noexcept { return hash.raw() >> 56U; }

// Commits of regions with these seeds, at the steps from one on.
template <std::size_t Count>
[[nodiscard]] RegionCommits commits_of(RegionArena& arena, ::fixy::FixedArray<std::uint32_t, Count> const& seeds) {
    RegionCommits commits{};
    for (const std::uint32_t seed : seeds)
        add_commit(commits, Cipher::content_addressed(make_sized_region(arena, seed, 1)), commits.size() + 1);
    return commits;
}

[[nodiscard]] bool lose_the_shards(fs::TemporaryDirectory const& scratch) {
    Cipher cipher = open_store(scratch, "store");
    RegionArena arena = make_region_arena();
    const RegionCommits commits = commits_of(arena, ::fixy::FixedArray<std::uint32_t, 3>{1, 2, 3});
    Run run{scratch, cipher};
    watch_store(scratch, 1);
    // The root gave the proof of objects in the open, so the first fsync of the call is the one of objects.
    const Answer lost = run.commit(Way::one_call, commits, one_fault(DiskFault{.site = FaultSite::fsync}));
    const bool is_hit = SyncedDisk::of_process().hits() == 1;
    const Answer again = run.commit(Way::one_call, commits, DiskFaults{});
    const Answer in_turn = run.commit(Way::in_turn, commits, DiskFaults{});
    // The first call tells a sync that failed, and each later one tells that no later try can pass.
    const bool is_told = lost.refusal == ::fixy::some(StoreError::directory_failed)
                      && again.refusal == ::fixy::some(StoreError::directory_poisoned)
                      && in_turn.refusal == ::fixy::some(StoreError::directory_poisoned);
    return is_hit && lost.committed == 0 && again.committed == 0 && in_turn.committed == 0 && is_told
        && run.wrong() == 0;
}

[[nodiscard]] bool lose_a_shared_shard(fs::TemporaryDirectory const& scratch) {
    Cipher cipher = open_store(scratch, "store");
    RegionArena arena = make_region_arena();
    const std::uint64_t shard = shard_of(make_sized_region(arena, 1, 1)->content_hash);
    std::uint32_t other = 2;
    while (shard_of(make_sized_region(arena, other, 1)->content_hash) != shard)
        ++other;
    const RegionCommits commits = commits_of(arena, ::fixy::FixedArray<std::uint32_t, 2>{1, other});
    Run run{scratch, cipher};
    watch_store(scratch, 1);
    // The fault hits the last request, so a request for each region tells it to the second one alone.
    const Answer lost = run.commit(Way::one_call, commits, one_fault(DiskFault{.site = FaultSite::ring_sync}));
    const bool is_hit = SyncedDisk::of_process().hits() == 1;
    const Answer again = run.commit(Way::one_call, commits, DiskFaults{});
    return is_hit && lost.committed == 0 && again.committed == 2 && run.wrong() == 0;
}

[[nodiscard]] bool lose_a_shard_in_turn(fs::TemporaryDirectory const& scratch) {
    Cipher cipher = open_store(scratch, "store");
    RegionArena arena = make_region_arena();
    const RegionCommits commits = commits_of(arena, ::fixy::FixedArray<std::uint32_t, 1>{1});
    Run run{scratch, cipher};
    watch_store(scratch, 1);
    // The first fsync of a store() is the one of objects, and the second one that of the shard.
    const Answer lost = run.commit(Way::in_turn, commits, one_fault(DiskFault{.site = FaultSite::fsync, .nth = 2}));
    const bool is_hit = SyncedDisk::of_process().hits() == 1;
    const Answer again = run.commit(Way::in_turn, commits, DiskFaults{});
    return is_hit && lost.committed == 0 && again.committed == 1 && run.wrong() == 0;
}

[[nodiscard]] bool lose_the_root(fs::TemporaryDirectory const& scratch) {
    CRUCIBLE_TEST_ASSERT(kTest, fs::make_directory_at(kTest, scratch.ref(), "store").is_ok());
    watch_store(scratch, 1);
    SyncedDisk& disk = SyncedDisk::of_process();
    disk.start(one_fault(DiskFault{.site = FaultSite::fsync}));
    Cipher cipher = open_store(scratch, "store");
    const bool is_hit = disk.hits() == 1;
    RegionArena arena = make_region_arena();
    const RegionCommits commits = commits_of(arena, ::fixy::FixedArray<std::uint32_t, 2>{1, 2});
    Run run{scratch, cipher};
    const Answer one_call = run.commit(Way::one_call, commits, DiskFaults{});
    const Answer in_turn = run.commit(Way::in_turn, commits, DiskFaults{});
    return is_hit && one_call.committed == 0 && in_turn.committed == 0 && run.wrong() == 0;
}

[[nodiscard]] bool lose_the_parent(fs::TemporaryDirectory const& scratch) {
    SyncedDisk& disk = SyncedDisk::of_process();
    if (!disk.watch(scratch.path().view(), 1)) fp::exit_now(kTest, std::uint8_t{2});
    // The open makes the root, and the sync of its parent fails.
    disk.start(one_fault(DiskFault{.site = FaultSite::fsync}));
    const bool is_refused = open_result(scratch, "store").is_err() && disk.hits() == 1;
    disk.start(DiskFaults{});
    const bool is_refused_again = open_result(scratch, "store").is_err();
    const bool is_refused_below = open_result(scratch, "store/below").is_err();
    // An open looks for the longest prefix of its root that is there, and it makes the rest.  Another thread can make
    // the root after that look.  A look that does not find the root plays this, and the place of its call is one of
    // the first ones.
    bool is_refused_after_look = true;
    for (std::uint32_t nth = 1; nth <= kFailedOpens; ++nth) {
        disk.start(one_fault(DiskFault{.site = FaultSite::openat2, .nth = nth, .error = Errno::enoent}));
        is_refused_after_look = is_refused_after_look && open_result(scratch, "store").is_err();
    }
    disk.start(DiskFaults{});
    // The make of another root writes its own entry, and the sync after it covers that entry.
    const bool is_other_made = open_result(scratch, "other").is_ok();
    disk.stop();
    return is_refused && is_refused_again && is_refused_below && is_refused_after_look && is_other_made;
}

// An open whose call nth to openat2 finds no free descriptor, and a second open of the same root.  When the
// second one passes, the entry of the root is on the disk.
[[nodiscard]] bool fail_one_open(fs::TemporaryDirectory const& scratch, std::uint32_t nth) {
    SyncedDisk& disk = SyncedDisk::of_process();
    if (!disk.watch(scratch.path().view(), 1)) fp::exit_now(kTest, std::uint8_t{2});
    disk.start(one_fault(DiskFault{.site = FaultSite::openat2, .nth = nth, .error = Errno::emfile}));
    static_cast<void>(open_result(scratch, "store").is_ok());
    disk.start(DiskFaults{});
    const bool is_open = open_result(scratch, "store").is_ok();
    disk.stop();
    disk.promised = is_open ? 1 : 0;
    disk.keep_states();
    const auto find_root = [&scratch](StateTree const& /*tree*/, std::size_t promised) {
        const bool has_root = fs::has_entry_at(kTest, scratch.ref(), "state/store").value_or(false);
        return promised == 0 || has_root ? ::fixy::TextView{} : ::fixy::TextView{"the root of an open store is lost"};
    };
    const StatesLooked looked = disk.look_at_states(scratch, "state", find_root);
    return looked.wrong == 0;
}

// The count of the events that the store at state gives for the session of the tests, or zero for a load that is
// not whole.
[[nodiscard]] std::size_t count_events(fs::TemporaryDirectory const& scratch) {
    const Cipher store = open_store(scratch, "state");
    const crucible::cipher::SessionLoad loaded =
        store.load_session_events(kTest, store.mint_open_view(kTest), kTest.cap().alloc, cipher_session_log::kSession);
    return loaded.match([](crucible::cipher::GaplessSession const& session) { return session.log().size(); },
                        [](crucible::cipher::PartialSession const&) { return std::size_t{0}; });
}

[[nodiscard]] bool lose_a_session(fs::TemporaryDirectory const& scratch) {
    constexpr std::uint64_t kBatch = 3;
    ::fixy::session::PersistedSessionEventLog log{cipher_session_log::kSession};
    cipher_session_log::record_ticks(kTest, kTest.cap().alloc, log, 2 * kBatch);
    Cipher cipher = open_store(scratch, "store");
    const auto view = cipher.mint_open_view(kTest);
    watch_store(scratch, 1);
    SyncedDisk& disk = SyncedDisk::of_process();
    // The promise of a state is the count of the batches that the store answered.
    const auto persist = [&](std::uint64_t batch, DiskFaults const& faults) {
        const Cipher::SessionEventWindow window{.first = ::fixy::session::StepId{batch * kBatch + 1},
                                                .last = ::fixy::session::StepId{(batch + 1) * kBatch}};
        disk.start(faults);
        const bool is_there = cipher.persist_session_events(kTest, view, kTest.cap().alloc, log, window).is_ok();
        disk.stop();
        disk.promised += is_there ? 1U : 0U;
        disk.keep_states();
        return is_there;
    };
    const bool is_first = persist(0, DiskFaults{});
    // The fsyncs of the root and of the directory of the sessions come before the one behind the name of a batch.
    const bool is_lost = persist(1, one_fault(DiskFault{.site = FaultSite::fsync, .nth = 3}));
    const bool is_again = persist(1, DiskFaults{});
    const auto count_batches = [&scratch](StateTree const& /*tree*/, std::size_t promised) {
        return count_events(scratch) >= promised * kBatch ? ::fixy::TextView{}
                                                          : ::fixy::TextView{"an answered batch is not there"};
    };
    const StatesLooked looked = disk.look_at_states(scratch, "state", count_batches);
    return is_first && !is_lost && is_again && looked.states != 0 && looked.wrong == 0;
}

[[nodiscard]] bool start_no_worker(fs::TemporaryDirectory const& scratch) {
    Cipher cipher = open_store(scratch, "store");
    RegionArena arena = make_region_arena();
    const RegionCommits commits = commits_of(arena, ::fixy::FixedArray<std::uint32_t, 5>{1, 2, 3, 4, 5});
    Run run{scratch, cipher};
    watch_store(scratch, 1);
    DiskFaults faults{};
    for (const FaultSite site : ::fixy::FixedArray<FaultSite, 2>{FaultSite::ring_write, FaultSite::ring_sync})
        static_cast<void>(faults.append(DiskFault{.site = site, .error = Errno::ecanceled, .hits_each = true})
                              .expect("a call has at most two faults"));
    const Answer answer = run.commit(Way::one_call, commits, faults);
    return SyncedDisk::of_process().hits() != 0 && answer.committed == commits.size() && run.wrong() == 0;
}

[[nodiscard]] bool keep_descriptors_free(fs::TemporaryDirectory const& scratch) {
    constexpr std::uint64_t kOpenFiles = 100;
    Cipher cipher = open_store(scratch, "store");
    RegionArena arena = make_region_arena();
    const RegionCommits commits = crucible::test::make_commits(arena, 64, 1, 1);
    Run run{scratch, cipher};
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::limit_open_files(kOpenFiles));
    watch_store(scratch, 1);
    const Answer answer = run.commit(Way::one_call, commits, DiskFaults{});
    // The last quarter of the numbers stays free, but for the few that the last file of a group takes.
    const bool has_spare = SyncedDisk::of_process().least_free_descriptors().is_some_and(
        [](std::size_t free) { return free >= kOpenFiles / 4 - 5 && free < kOpenFiles / 2; });
    return has_spare && answer.committed == commits.size() && run.wrong() == 0;
}

// The faults of a random call of count regions.
constexpr std::uint32_t kFaultKinds = 17;
[[nodiscard]] DiskFaults draw_faults(PhiloxStream& stream, std::uint32_t kind, std::uint32_t count) {
    const std::uint32_t some = 1 + stream.next_word() % 5;
    const std::uint32_t place = 1 + stream.next_word() % count;
    const auto fault = [](FaultSite site, std::uint32_t nth, Errno error) {
        return one_fault(DiskFault{.site = site, .nth = nth, .error = error});
    };
    const auto two_faults = [](DiskFault first, DiskFault second) {
        DiskFaults faults = one_fault(first);
        static_cast<void>(faults.append(second).expect("a call has at most two faults"));
        return faults;
    };
    switch (kind) {
        case 1:
            return fault(FaultSite::fsync, some, Errno::eio);
        case 2:
            return fault(FaultSite::fdatasync, some, Errno::eio);
        case 3:
            return fault(FaultSite::ring_write, place, Errno::eio);
        case 4:
            return one_fault(DiskFault{.site = FaultSite::ring_write, .nth = place, .is_short = true});
        case 5:
            return one_fault(DiskFault{.site = FaultSite::ring_write, .error = Errno::ecanceled, .hits_each = true});
        case 6:
            return fault(FaultSite::ring_sync, place, Errno::eio);
        case 7:
            return fault(FaultSite::enter_ring, 1 + some % 3, Errno::eagain);
        case 8:
            return fault(FaultSite::enter_ring, 1 + some % 3, Errno::eintr);
        case 9:
            return fault(FaultSite::linkat, place, Errno::enospc);
        case 10:
            return fault(FaultSite::mkdirat, place, Errno::enospc);
        case 11:
            return fault(FaultSite::openat2, 1 + stream.next_word() % (3 * count + 6), Errno::emfile);
        case 12:
            return fault(FaultSite::write, 1 + some % 2, Errno::enospc);
        case 13:
            return two_faults(DiskFault{.site = FaultSite::write, .nth = 1 + some % 2, .is_short = true},
                              DiskFault{.site = FaultSite::write, .nth = 2 + some % 2, .error = Errno::enospc});
        case 14:
            return fault(FaultSite::renameat, 1, Errno::eio);
        case 15:
            return two_faults(DiskFault{.site = FaultSite::ring_write, .nth = place, .is_short = true},
                              DiskFault{.site = FaultSite::fdatasync});
        case 16:
            // The plain syncs of the shards take the place of the cancelled requests.
            return two_faults(DiskFault{.site = FaultSite::ring_sync, .error = Errno::ecanceled, .hits_each = true},
                              DiskFault{.site = FaultSite::fsync, .nth = 1 + some});
        default:
            return DiskFaults{};
    }
}

[[nodiscard]] bool run_seed(fs::TemporaryDirectory const& scratch, std::uint64_t seed) {
    PhiloxStream stream{seed};
    RegionArena arena = make_region_arena();
    ::fixy::FixedList<Payload, 150> pool{};
    const std::uint32_t pool_size = 20 + stream.next_word() % 130;
    for (std::uint32_t region = 0; region < pool_size; ++region)
        static_cast<void>(
            pool.append(Cipher::content_addressed(make_sized_region(arena, region + 1, 1 + stream.next_word() % 12)))
                .expect("the pool has room for each region"));
    std::uint64_t step = 1;
    const auto draw_commits = [&](std::uint32_t count) {
        RegionCommits commits{};
        for (std::uint32_t region = 0; region < count; ++region)
            add_commit(commits, *pool.get(stream.next_word() % pool.size()).expect("a place in the pool"), step++);
        return commits;
    };
    const auto commits_again = [&](RegionCommits const& before) {
        RegionCommits commits{};
        for (Cipher::RegionCommit const& commit : before)
            add_commit(commits, commit.payload, step++);
        return commits;
    };

    Cipher cipher = open_store(scratch, "store");
    Run run{scratch, cipher};
    run.commit_before(draw_commits(1 + stream.next_word() % 12));
    // Some objects with no commit.
    const auto view = cipher.mint_open_view(kTest);
    for (std::uint32_t left = stream.next_word() % 6; left != 0; --left)
        static_cast<void>(
            cipher.store(kTest, view, *pool.get(stream.next_word() % pool.size()).expect("a place in the pool"))
                .is_ok());
    watch_store(scratch, seed);

    constexpr ::fixy::FixedArray<std::uint32_t, 11> kCounts{1, 2, 3, 5, 9, 17, 33, 63, 64, 65, 80};
    RegionCommits commits{};
    bool is_again = false;
    const std::uint32_t calls = 1 + stream.next_word() % 3;
    for (std::uint32_t call = 0; call < calls; ++call) {
        commits = is_again ? commits_again(commits)
                           : draw_commits(*kCounts.view().get(stream.next_word() % 11).expect("a count of a call"));
        const std::uint32_t count = ::fixy::narrow<std::uint32_t>(commits.size()).expect("a call is small");
        const std::uint32_t kind = call == 0 || stream.next_word() % 4 == 0 ? stream.next_word() % kFaultKinds : 0;
        const Way way = stream.next_word() % 4 == 0 ? Way::in_turn : Way::one_call;
        const DiskFaults faults = draw_faults(stream, kind, count);
        const Answer answer = run.commit(way, commits, faults);
        if (run.wrong() != 0) {
            ::fixy::report(::fixy::Sink::Err,
                           "the seed {} has {} wrong states of {}: the call {} of {} regions with the fault {}\n", seed,
                           run.wrong(), run.states(), call, count, kind);
            return false;
        }
        if (answer.has_append_error) break;
        is_again = answer.committed != commits.size() && stream.next_word() % 4 != 0;
    }
    return true;
}

}  // namespace

int main() {
    crucible::test::TestPart part{};
    if (part.runs("losses")) {
        run_case(::fixy::TextView{"lose_the_shards"}, lose_the_shards);
        run_case(::fixy::TextView{"lose_a_shared_shard"}, lose_a_shared_shard);
        run_case(::fixy::TextView{"lose_a_shard_in_turn"}, lose_a_shard_in_turn);
        run_case(::fixy::TextView{"lose_the_root"}, lose_the_root);
        run_case(::fixy::TextView{"lose_the_parent"}, lose_the_parent);
        run_case(::fixy::TextView{"lose_a_session"}, lose_a_session);
        run_case(::fixy::TextView{"start_no_worker"}, start_no_worker);
        run_case(::fixy::TextView{"keep_descriptors_free"}, keep_descriptors_free);
    }
    if (part.runs("opens")) {
        for (std::uint32_t nth = 1; nth <= kFailedOpens; ++nth)
            run_case(::fixy::TextView{"fail_one_open"},
                     [nth](fs::TemporaryDirectory const& scratch) { return fail_one_open(scratch, nth); });
    }
    const bool runs_odd = part.runs("odd_seeds");
    const bool runs_even = part.runs("even_seeds");
    for (std::uint64_t seed = 1; seed <= CRUCIBLE_DISK_MODEL_SEEDS; ++seed) {
        if (seed % 2 == 0 ? !runs_even : !runs_odd) continue;
        run_case(::fixy::TextView{"a seed"},
                 [seed](fs::TemporaryDirectory const& scratch) { return run_seed(scratch, seed); });
    }
    part.expect_some();
    return 0;
}
