// The steps that a load of the events of a session lacks (crucible/cipher/SessionLoad.h).
//
// Each case stores some batches of a session and says which steps the load must name as
// missing.  A batch can be missing because its line of the index rotted, because no one
// stored it, or because the first batch of the session lacks.  A batch that is stored
// behind a later one is not missing.  Two batches can share steps: with the same events
// they are one history, and with other events the store holds two.

#include "cipher_session_load.h"
#include "cipher_session_log.h"
#include "cipher_store_files.h"
#include "scratch_dir.h"

#include <crucible/Cipher.h>
#include <crucible/LoadError.h>
#include <crucible/cipher/SessionLoad.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/session/EventLog.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace fs = ::fixy::fs;
namespace s = ::fixy::session;
using crucible::Cipher;
using crucible::cipher::GaplessSession;
using crucible::cipher::IndexRead;
using crucible::cipher::PartialSession;
using crucible::cipher::SessionLoad;
using crucible::cipher::StepRange;
using crucible::test::gapless;
using crucible::test::kTest;
using crucible::test::open_store;
using crucible::test::partial;
using crucible::test::put_bytes;
using crucible::test::read_bytes;
using crucible::test::StoreBytes;

// Records count ticks and a close into log, so the last step of the log is count + 1.
void record(s::PersistedSessionEventLog& log, std::size_t count) {
    cipher_session_log::record_ticks(kTest, kTest.cap().alloc, log, count);
}

// Stores the steps first to last of log as one batch.
void persist(Cipher& cipher, s::PersistedSessionEventLog const& log, std::uint64_t first, std::uint64_t last) {
    const auto view = cipher.mint_open_view(kTest);
    const Cipher::SessionEventWindow window{.first = s::StepId{first}, .last = s::StepId{last}};
    CRUCIBLE_TEST_ASSERT(kTest, cipher.persist_session_events(kTest, view, kTest.cap().alloc, log, window).is_ok());
}

// The load of the session of the test from the step from_step on.
[[nodiscard]] SessionLoad load(Cipher const& cipher, std::uint64_t from_step = 0) {
    const auto view = cipher.mint_open_view(kTest);
    return cipher.load_session_events(kTest, view, kTest.cap().alloc, cipher_session_log::kSession,
                                      s::StepId{from_step});
}

// What a load of the session writes to the standard error, in a child.
[[nodiscard]] ::fixy::process::ChildReport report_of_a_load(Cipher const& cipher) {
    const auto body = [&cipher] noexcept { static_cast<void>(load(cipher)); };
    return ::fixy::process::wait(::fixy::process::spawn_child(kTest, body).expect("the test starts a child"))
        .expect("the test waits for its child");
}

// True when session has one gap, the steps first to last, and count events.
[[nodiscard]] bool has_one_gap(PartialSession const& session, std::uint64_t first, std::uint64_t last,
                               std::size_t count) {
    const StepRange wanted{.first = s::StepId{first}, .last = s::StepId{last}};
    return session.gaps().size() == 1 && *session.gaps().get(0).expect("the list holds one gap") == wanted
        && session.log_with_gaps().size() == count;
}

// The directory of the index of the session of the store name under scratch.
[[nodiscard]] fs::DirectoryHandle session_directory(fs::TemporaryDirectory const& scratch, ::fixy::TextView name) {
    ::foundation::os::PathText<96> path{};
    path.append(name).expect("the path of the session fits its text");
    path.append(::fixy::TextView{"/session_events/"}).expect("the path of the session fits its text");
    path.append_hex<16>(cipher_session_log::kSession.raw()).expect("the path of the session fits its text");
    return crucible::test::open_directory(scratch, path.c_text());
}

// Changes the last byte of the first count bytes of the index under dir, as rot does.
void rot_last_of(fs::DirectoryHandle const& dir, std::size_t count) {
    constexpr std::byte kRotten{'#'};
    StoreBytes index = read_bytes(dir, "index");
    CRUCIBLE_TEST_ASSERT(kTest, *index.view().get(count - 1).expect("the index holds the byte") != kRotten);
    index.set(count - 1, kRotten);
    put_bytes(dir, "index", index.view());
}

// The last line of the index rots, so it looks like a cut one, and the persist of the
// next batch removes it.  Its batch was reported.  The load must show that its steps
// lack.
void test_a_removed_line_leaves_a_gap(fs::TemporaryDirectory const& scratch) {
    s::PersistedSessionEventLog log{cipher_session_log::kSession};
    record(log, 20);
    Cipher cipher = open_store(scratch, "removed");
    persist(cipher, log, 1, 5);
    persist(cipher, log, 6, 10);
    const fs::DirectoryHandle dir = session_directory(scratch, "removed");
    rot_last_of(dir, read_bytes(dir, "index").size());
    persist(cipher, log, 11, 15);
    const SessionLoad whole = load(cipher);
    CRUCIBLE_TEST_ASSERT(kTest, has_one_gap(partial(whole), 6, 10, 10));
    CRUCIBLE_TEST_ASSERT(kTest, partial(whole).account().skipped_batches == 0
                                    && partial(whole).account().index_read == IndexRead::whole);
    const ::fixy::process::ChildReport report = report_of_a_load(cipher);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(report.output(), "lacks the steps 6 to 10 of a session").is_some());

    // A load that starts behind the gap lacks nothing, and one that starts in it lacks
    // the rest of it.
    const SessionLoad behind = load(cipher, 11);
    CRUCIBLE_TEST_ASSERT(kTest, gapless(behind).log().size() == 5);
    const SessionLoad inside = load(cipher, 8);
    CRUCIBLE_TEST_ASSERT(kTest, has_one_gap(partial(inside), 8, 10, 5));
}

// A later persist fills a gap.  The load before it reports the gap, and the load after
// it has each event in the order of the steps and reports none.
void test_a_later_persist_fills_a_gap(fs::TemporaryDirectory const& scratch) {
    s::PersistedSessionEventLog log{cipher_session_log::kSession};
    record(log, 20);
    Cipher cipher = open_store(scratch, "filled");
    persist(cipher, log, 1, 5);
    persist(cipher, log, 11, 15);
    const SessionLoad before = load(cipher);
    CRUCIBLE_TEST_ASSERT(kTest, has_one_gap(partial(before), 6, 10, 10));
    persist(cipher, log, 6, 10);
    const SessionLoad after = load(cipher);
    std::uint64_t step = 0;
    for (const s::SessionEvent& event : gapless(after).log().events()) {
        ++step;
        CRUCIBLE_TEST_ASSERT(kTest, event.step_id().raw() == step);
    }
    CRUCIBLE_TEST_ASSERT(kTest, step == 15);
    const ::fixy::process::ChildReport report = report_of_a_load(cipher);
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0) && report.output().size() == 0);
}

// The steps of a log start at 1, so the load knows that the first batch lacks.
void test_a_missing_first_batch(fs::TemporaryDirectory const& scratch) {
    s::PersistedSessionEventLog log{cipher_session_log::kSession};
    record(log, 20);
    Cipher cipher = open_store(scratch, "headless");
    persist(cipher, log, 11, 20);
    const SessionLoad result = load(cipher);
    CRUCIBLE_TEST_ASSERT(kTest, has_one_gap(partial(result), 1, 10, 10));
}

// Two batches that share steps with the same events are one history: the load takes
// each step one time, and it skips none of the two.  The last event of the short log is
// its close, so the compare must take the event of the same step.
void test_batches_that_share_steps(fs::TemporaryDirectory const& scratch) {
    s::PersistedSessionEventLog log{cipher_session_log::kSession};
    record(log, 20);
    Cipher cipher = open_store(scratch, "shared");
    persist(cipher, log, 1, 8);
    persist(cipher, log, 3, 6);
    persist(cipher, log, 5, 12);
    const SessionLoad result = load(cipher);
    CRUCIBLE_TEST_ASSERT(kTest, gapless(result).log().size() == 12);

    s::PersistedSessionEventLog short_log{cipher_session_log::kSession};
    record(short_log, 3);
    Cipher closed = open_store(scratch, "closed");
    persist(closed, short_log, 1, 4);
    persist(closed, short_log, 2, 4);
    const SessionLoad closed_result = load(closed);
    CRUCIBLE_TEST_ASSERT(kTest, gapless(closed_result).log().size() == 4);
}

// One of three equal lines of the index is damaged.  The log lacks no step, but the
// damaged line could have named another batch, so the load is a partial one.
void test_a_damaged_index_with_each_step(fs::TemporaryDirectory const& scratch) {
    s::PersistedSessionEventLog log{cipher_session_log::kSession};
    record(log, 20);
    Cipher cipher = open_store(scratch, "twin");
    persist(cipher, log, 1, 5);
    persist(cipher, log, 1, 5);
    const fs::DirectoryHandle dir = session_directory(scratch, "twin");
    const std::size_t two_lines = read_bytes(dir, "index").size();
    persist(cipher, log, 1, 5);
    // The third line is whole, so the second one is a damaged line and no cut one.
    rot_last_of(dir, two_lines);
    const SessionLoad result = load(cipher);
    PartialSession const& session = partial(result);
    CRUCIBLE_TEST_ASSERT(kTest, session.gaps().size() == 0 && session.log_with_gaps().size() == 5
                                    && session.account().index_read == IndexRead::damaged);
}

// Two runs with one session tag stored other events for the same steps.  That is no
// skip of a bad batch: the store holds two histories.  The load keeps the batch that was
// stored first, and it counts and reports the other one under a name of its own.
void test_two_histories_of_the_same_steps(fs::TemporaryDirectory const& scratch) {
    s::PersistedSessionEventLog first_run{cipher_session_log::kSession};
    s::PersistedSessionEventLog second_run{cipher_session_log::kSession};
    record(first_run, 20);
    // The fourth step of the second run is its close.
    record(second_run, 3);
    Cipher cipher = open_store(scratch, "histories");
    persist(cipher, first_run, 1, 5);
    persist(cipher, second_run, 1, 4);
    const SessionLoad result = load(cipher);
    PartialSession const& session = partial(result);
    CRUCIBLE_TEST_ASSERT(kTest, session.account().contradicting_batches == 1 && session.account().skipped_batches == 0);
    CRUCIBLE_TEST_ASSERT(kTest, session.gaps().size() == 0 && session.log_with_gaps().size() == 5);
    const s::SessionEvent kept = *session.log_with_gaps().events().get(3).expect("the log holds the step");
    CRUCIBLE_TEST_ASSERT(kTest, kept.records_same_step(*first_run.events().get(3).expect("the log holds the step")));
    const ::fixy::process::ChildReport report = report_of_a_load(cipher);
    const ::fixy::TextView reason = crucible::load_error_text(crucible::LoadError::batch_contradicts_log);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(report.output(), reason).is_some());
}

// Only the load makes a result, so no caller states that a log lacks no step.
template <class Built, class... Parts>
concept BuildsFrom = requires(Parts&&... parts) { Built{static_cast<Parts&&>(parts)...}; };

static_assert(!BuildsFrom<GaplessSession>);
static_assert(!BuildsFrom<GaplessSession, ::fixy::Box<s::RestoredSessionEventLog>, ::fixy::ByteCount>);

}  // namespace

int main() {
    const fs::TemporaryDirectory scratch =
        crucible::test::make_scratch_directory(kTest).expect("the test makes its scratch directory");
    test_a_removed_line_leaves_a_gap(scratch);
    test_a_later_persist_fills_a_gap(scratch);
    test_a_missing_first_batch(scratch);
    test_batches_that_share_steps(scratch);
    test_a_damaged_index_with_each_step(scratch);
    test_two_histories_of_the_same_steps(scratch);
    ::fixy::check::pass(kTest, "test_cipher_session_gaps: all tests passed\n");
    return 0;
}
