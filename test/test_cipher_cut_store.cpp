// A stop of the host in the middle of a write of the store, and damage of its
// log.  The tests plant the files that such a stop leaves, and no test stops a
// real device.
//
// The log of the commits and the index of a session are framed logs of
// fixy/os/Fs.h.  A record that crosses a page boundary of its file is in two
// pages, and a stop before the end of its sync keeps each of the two pages or
// loses it.  The store opens after each such stop with the commit before the
// record, states the bytes that it lost, and takes the next commit.
//
// A log that lost a commit opens too when its last record is the damaged one,
// because a cut record and a damaged last record look the same.  HEAD then
// names the lost commit, and the open states it.  Damage with a whole record
// after it refuses the open, and the open keeps each byte.

#include "cipher_root.h"
#include "cipher_session_log.h"
#include "scratch_dir.h"

#include <crucible/Cipher.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/session/EventLog.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace fs = ::fixy::fs;
using crucible::Cipher;
using crucible::ContentHash;
using StepId = ::fixy::session::StepId;
using Bytes = ::fixy::HeapArray<std::byte>;

// The context of each door of the test.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The boundary of a page of a file that the records of the cases cross, and a
// size that holds each file of a case.
constexpr std::size_t kPageBytes = 4096;
constexpr std::size_t kFileBytes = 8192;

// The hash of the commit at a place of the order.
[[nodiscard]] ContentHash hash_of(std::uint64_t order) { return ContentHash{0xC000000000000000ULL + order}; }

// The path of the store name under scratch.
[[nodiscard]] ::foundation::os::PathText<Cipher::MAX_ROOT_PATH_BYTES> store_path(fs::TemporaryDirectory const& scratch,
                                                                                 ::fixy::TextView name) {
    ::foundation::os::PathText<Cipher::MAX_ROOT_PATH_BYTES> path{};
    path.append(scratch.path().view()).expect("the scratch directory fits the path of a store");
    path.append('/').expect("the path of a store holds its slash");
    path.append(name).expect("the name fits the path of a store");
    return path;
}

// The result of the open of the store name under scratch.
[[nodiscard]] crucible::CipherOpenResult open_result(fs::TemporaryDirectory const& scratch, ::fixy::TextView name) {
    const ::foundation::os::PathText<Cipher::MAX_ROOT_PATH_BYTES> path = store_path(scratch, name);
    return crucible::test::open_cipher_at(kTest, kTest.cap().alloc, path.c_text().view());
}

// The store name under scratch.  A refused open ends the test.
[[nodiscard]] Cipher open_store(fs::TemporaryDirectory const& scratch, ::fixy::TextView name) {
    return open_result(scratch, name).expect("the test opens its store");
}

// The directory at path under scratch.
[[nodiscard]] fs::DirectoryHandle open_directory(fs::TemporaryDirectory const& scratch, ::fixy::CText path) {
    return fs::open_directory_at(kTest, scratch.ref(), path).expect("the test opens a directory of its store");
}

// The bytes of the file name under dir, at most kFileBytes of them.
[[nodiscard]] Bytes read_bytes(fs::DirectoryHandle const& dir, ::fixy::CText name) {
    const fs::FileOf<fs::read_only> file =
        fs::mint_file_at<fs::read_only>(kTest, dir.ref(), name).expect("the test opens a file of its store").consume();
    const auto [count, buffer] = ::fixy::with_mut(
        ::fixy::mint_heap_array(kTest.cap().alloc, ::fixy::HeapCount<std::byte>::constant<kFileBytes>(), std::byte{0}),
        [&file](auto run) noexcept { return fs::read_full(kTest, file.ref(), std::move(run)).value_or(0); });
    CRUCIBLE_TEST_ASSERT(kTest, count < kFileBytes && "a file of the test fits its buffer");
    return ::fixy::mint_heap_array_copy<std::byte>(kTest.cap().alloc,
                                                   buffer.view().window(0, count).expect("the read fills its buffer"));
}

// Puts bytes in place of the file name under dir.
void put_bytes(fs::DirectoryHandle const& dir, ::fixy::CText name, ::fixy::View<std::byte const> bytes) {
    const ::foundation::os::RootSet roots = fs::mint_test_root_set(kTest, fs::RootPlan{});
    const fs::ProcRoot proc = fs::open_proc_root(kTest, roots.ref()).expect("the set of the test holds the proc root");
    CRUCIBLE_TEST_ASSERT(kTest,
                         fs::replace_file_at<fs::atomicity::Rename>(kTest, proc.ref(), dir.ref(), name, bytes).is_ok());
}

// A copy of bytes with zeros from first to end.
[[nodiscard]] Bytes with_zeros(Bytes const& bytes, std::size_t first, std::size_t end) {
    Bytes copy = ::fixy::mint_heap_array_copy<std::byte>(kTest.cap().alloc, bytes.view());
    for (std::size_t place = first; place < end; ++place) {
        copy.set(place, std::byte{0});
    }
    return copy;
}

// Commits the hash of the place order of the order at step.
void commit(Cipher& cipher, std::uint64_t order, std::uint64_t step) {
    const auto view = cipher.mint_open_view(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, cipher.record_event(kTest, view, hash_of(order), StepId{step}).is_ok());
}

// The number with one and then digits - 1 zeros: a step of digits characters.
[[nodiscard]] std::uint64_t step_of_digits(std::size_t digits) {
    std::uint64_t step = 1;
    for (std::size_t place = 1; place < digits; ++place) {
        step *= 10;
    }
    return step;
}

// The commits before the boundary.  The first kShortCommits have the step one,
// so their records end at the offset kShortEnd of the log.  Each of the next
// kLongCommits has a step of 1 to 19 digits, and the sum of the digits puts the
// last record at each offset of a case.  The last record has a step of 19
// digits.
constexpr std::uint64_t kShortCommits = 99;
constexpr std::uint64_t kLongCommits = 8;
constexpr std::uint64_t kLastOrder = kShortCommits + kLongCommits + 1;
constexpr std::size_t kStepDigits = 19;

// The bytes of a frame of a commit other than the digits of its step and of its
// order: the frame, two commas and the hash.
constexpr std::size_t kCommitOverhead = fs::kFrameOverheadBytes + 2 + 16;
constexpr std::size_t kShortEnd =
    fs::kFramedLogHeaderBytes + 9 * (kCommitOverhead + 1 + 1) + 90 * (kCommitOverhead + 1 + 2);

// The bytes of the last record: 19 digits of its step and three of its order.
constexpr std::size_t kLastRecordBytes = kCommitOverhead + kStepDigits + 3;

// The files of a store whose last record crosses the page boundary: the log with
// the whole record, and HEAD before and after its commit.
struct CrossingStore {
    Bytes log{};
    Bytes head_before{};
    Bytes head_after{};
};

// Makes the store name under scratch whose last record starts before bytes
// before the page boundary.  short_log is the log of the short commits.
[[nodiscard]] CrossingStore make_crossing_store(fs::TemporaryDirectory const& scratch, Bytes const& short_log,
                                                std::size_t before) {
    const fs::DirectoryHandle dir = open_directory(scratch, "crossing");
    put_bytes(dir, "log", short_log.view());
    // HEAD of the case before names a commit that the short log does not hold.
    CRUCIBLE_TEST_ASSERT(kTest, fs::unlink_at(kTest, dir.ref(), "HEAD").is_ok());
    Cipher cipher = open_store(scratch, ::fixy::TextView{"crossing"});
    const std::size_t digits = kPageBytes - before - kShortEnd - kLongCommits * (kCommitOverhead + 3);
    std::size_t digits_left = digits;
    for (std::uint64_t place = 0; place < kLongCommits; ++place) {
        const std::size_t taken = digits_left / (kLongCommits - place);
        digits_left -= taken;
        commit(cipher, kShortCommits + 1 + place, step_of_digits(taken));
    }
    CrossingStore made{.head_before = read_bytes(dir, "HEAD")};
    CRUCIBLE_TEST_ASSERT(kTest, read_bytes(dir, "log").size() == kPageBytes - before);
    commit(cipher, kLastOrder, step_of_digits(kStepDigits));
    made.log = read_bytes(dir, "log");
    made.head_after = read_bytes(dir, "HEAD");
    CRUCIBLE_TEST_ASSERT(kTest, made.log.size() == kPageBytes - before + kLastRecordBytes);
    return made;
}

// True when the store "crossing" opens on planted after a stop in the append of
// its last record: the head is the commit before the record, the open states the
// bytes of the record that are in the file, and the next commit loads at a
// reopen that states no loss.
[[nodiscard]] bool opens_after_a_stop(fs::TemporaryDirectory const& scratch, CrossingStore const& made,
                                      ::fixy::View<std::byte const> planted, std::size_t before) {
    const fs::DirectoryHandle dir = open_directory(scratch, "crossing");
    put_bytes(dir, "log", planted);
    put_bytes(dir, "HEAD", made.head_before.view());
    {
        crucible::CipherOpenResult opened = open_result(scratch, ::fixy::TextView{"crossing"});
        if (opened.is_err()) return false;
        Cipher cipher = std::move(opened).expect("the test above found the store");
        const std::size_t cut_bytes = planted.size() - (kPageBytes - before);
        const bool is_stated = cipher.head() == hash_of(kLastOrder - 1)
                            && cipher.log_loss().cut_bytes.raw() == cut_bytes
                            && cipher.log_loss().unlogged_head.is_none();
        if (!is_stated) return false;
        commit(cipher, kLastOrder + 1, step_of_digits(kStepDigits));
    }
    const Cipher reopened = open_store(scratch, ::fixy::TextView{"crossing"});
    return reopened.head() == hash_of(kLastOrder + 1) && reopened.log_loss().cut_bytes.raw() == 0
        && reopened.log_loss().unlogged_head.is_none();
}

// The last record of the log crosses the page boundary at each of its bytes.  A
// stop of the host keeps one of its two pages.  When the size of the file did
// not reach the disk with the second page, the file ends at the boundary.
void test_each_place_of_a_page_boundary(fs::TemporaryDirectory const& scratch) {
    {
        Cipher cipher = open_store(scratch, ::fixy::TextView{"crossing"});
        for (std::uint64_t order = 1; order <= kShortCommits; ++order) {
            commit(cipher, order, 1);
        }
    }
    const Bytes short_log = read_bytes(open_directory(scratch, "crossing"), "log");
    CRUCIBLE_TEST_ASSERT(kTest, short_log.size() == kShortEnd);
    for (std::size_t before = 1; before < kLastRecordBytes; ++before) {
        const CrossingStore made = make_crossing_store(scratch, short_log, before);
        const std::size_t start = kPageBytes - before;
        const Bytes lost_start = with_zeros(made.log, start, kPageBytes);
        const Bytes lost_end = with_zeros(made.log, kPageBytes, made.log.size());
        const ::fixy::View<std::byte const> cut_start =
            lost_start.view().window(0, kPageBytes).expect("the log holds its first page");
        const ::fixy::View<std::byte const> cut_end =
            lost_end.view().window(0, kPageBytes).expect("the log holds its first page");
        const bool is_open = opens_after_a_stop(scratch, made, lost_start.view(), before)
                          && opens_after_a_stop(scratch, made, lost_end.view(), before)
                          && opens_after_a_stop(scratch, made, cut_start, before)
                          && opens_after_a_stop(scratch, made, cut_end, before);
        if (!is_open) {
            ::fixy::report(::fixy::Sink::Err, "the store does not open after a stop with the boundary at byte {}\n",
                           before);
        }
        CRUCIBLE_TEST_ASSERT(kTest, is_open && "a store opens after a stop at each place of a page boundary");
    }
}

// The log of the store name with one changed byte in its last record, after
// three commits.  HEAD names the last commit.
void damage_last_record(fs::TemporaryDirectory const& scratch, ::fixy::TextView name, ::fixy::CText path) {
    {
        Cipher cipher = open_store(scratch, name);
        for (std::uint64_t order = 1; order <= 3; ++order) {
            commit(cipher, order, order);
        }
    }
    const fs::DirectoryHandle dir = open_directory(scratch, path);
    Bytes log = read_bytes(dir, "log");
    // The first character of the last record follows its length word.
    log.set(log.size() - (kCommitOverhead + 2) + 4, std::byte{'7'});
    put_bytes(dir, "log", log.view());
}

// The last record of the log lost one bit after its commit.  It looks as a cut
// record, so the store opens at the commit before it.  HEAD names the lost
// commit, so the open states it, as a value and in its report.  A log that is
// gone gives the same statement.
void test_a_lost_commit_is_stated(fs::TemporaryDirectory const& scratch) {
    damage_last_record(scratch, ::fixy::TextView{"lost"}, "lost");
    {
        const Cipher cipher = open_store(scratch, ::fixy::TextView{"lost"});
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash_of(2));
        CRUCIBLE_TEST_ASSERT(kTest, cipher.log_loss().cut_bytes.raw() == kCommitOverhead + 2);
        CRUCIBLE_TEST_ASSERT(kTest, cipher.log_loss().unlogged_head.is_some_and([](ContentHash lost) {
            return lost == hash_of(3);
        }) && "the open states the commit that the log lost");
    }
    const ::fixy::process::ChildReport report =
        ::fixy::process::wait(
            ::fixy::process::spawn_child(
                kTest,
                [&scratch] noexcept { static_cast<void>(open_result(scratch, ::fixy::TextView{"lost"}).is_ok()); })
                .expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::fixy::find(report.output(), ::fixy::TextView{"HEAD names c000000000000003"}).is_some()
                             && ::fixy::find(report.output(), ::fixy::TextView{"36 bytes of a cut record"}).is_some()
                             && "the report of the open names the lost commit and the cut bytes");

    const fs::DirectoryHandle dir = open_directory(scratch, "lost");
    CRUCIBLE_TEST_ASSERT(kTest, fs::unlink_at(kTest, dir.ref(), "log").is_ok());
    const Cipher without_log = open_store(scratch, ::fixy::TextView{"lost"});
    CRUCIBLE_TEST_ASSERT(kTest, without_log.head() == hash_of(3) && without_log.log_loss().unlogged_head.is_some()
                                    && "a store with HEAD and no log lost its commits");
}

// HEAD lags the log after a stop between the append of a commit and the write
// of HEAD.  The hash in HEAD is an earlier commit of the log, so the open states
// no loss.
void test_a_lagging_head_is_no_loss(fs::TemporaryDirectory const& scratch) {
    Bytes head_of_two{};
    {
        Cipher cipher = open_store(scratch, ::fixy::TextView{"lagging"});
        commit(cipher, 1, 1);
        commit(cipher, 2, 2);
        head_of_two = read_bytes(open_directory(scratch, "lagging"), "HEAD");
        commit(cipher, 3, 3);
    }
    put_bytes(open_directory(scratch, "lagging"), "HEAD", head_of_two.view());
    const Cipher cipher = open_store(scratch, ::fixy::TextView{"lagging"});
    CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash_of(3) && cipher.log_loss().unlogged_head.is_none()
                                    && cipher.log_loss().cut_bytes.raw() == 0
                                    && cipher.log_loss().skipped_records == 0);
}

// The length word of the first of three records is damaged and names a record
// that passes the end of the log.  Two whole records follow it, so the open
// refuses the store and keeps each byte.
void test_a_damaged_length_refuses_the_open(fs::TemporaryDirectory const& scratch) {
    {
        Cipher cipher = open_store(scratch, ::fixy::TextView{"length"});
        for (std::uint64_t order = 1; order <= 3; ++order) {
            commit(cipher, order, order);
        }
    }
    const fs::DirectoryHandle dir = open_directory(scratch, "length");
    Bytes damaged = read_bytes(dir, "log");
    damaged.set(fs::kFramedLogHeaderBytes + 1, std::byte{0x0F});
    put_bytes(dir, "log", damaged.view());
    CRUCIBLE_TEST_ASSERT(kTest,
                         open_result(scratch, ::fixy::TextView{"length"}).is_err_and([](Cipher::OpenError reason) {
                             return reason == Cipher::OpenError::log_damaged;
                         }) && "a damaged length does not hide the records after it");
    const Bytes kept = read_bytes(dir, "log");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(kept.view(), damaged.view()) && "the open keeps each byte of the log");
}

// A stop in the first append of a new store leaves a log of zeros.  The store
// opens with no commit, and the next commit loads.
void test_a_log_of_zeros_opens(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(open_store(scratch, ::fixy::TextView{"zeros"}));
    const fs::DirectoryHandle dir = open_directory(scratch, "zeros");
    const Bytes zeros = ::fixy::mint_heap_array(
        kTest.cap().alloc, ::fixy::HeapCount<std::byte>::constant<fs::kFramedLogHeaderBytes>(), std::byte{0});
    put_bytes(dir, "log", zeros.view());
    {
        Cipher cipher = open_store(scratch, ::fixy::TextView{"zeros"});
        CRUCIBLE_TEST_ASSERT(kTest, cipher.empty() && cipher.log_loss().cut_bytes.raw() == zeros.size());
        commit(cipher, 1, 1);
    }
    CRUCIBLE_TEST_ASSERT(kTest, open_store(scratch, ::fixy::TextView{"zeros"}).head() == hash_of(1));
}

// The account of a load of the events of the session of the tests, and the count
// of its events.
struct LoadedSession {
    Cipher::SessionEventLoad account{};
    std::size_t event_count = 0;
};

[[nodiscard]] LoadedSession load_session(Cipher const& cipher) {
    ::fixy::session::RestoredSessionEventLog restored{kTest.cap().alloc, cipher_session_log::kSession};
    const auto view = cipher.mint_open_view(kTest);
    const Cipher::SessionEventLoad account =
        cipher.load_session_events(kTest, view, kTest.cap().alloc, cipher_session_log::kSession, restored);
    return LoadedSession{.account = account, .event_count = restored.size()};
}

// A stop in the append of the second line of the index of a session loses the
// start of the line.  The load gives the events of the first batch and states
// the cut bytes, and the persist of the second batch passes again.
void test_a_cut_index_line(fs::TemporaryDirectory const& scratch) {
    ::fixy::session::PersistedSessionEventLog log{cipher_session_log::kSession};
    cipher_session_log::record_ticks(kTest, kTest.cap().alloc, log, 10);
    Cipher cipher = open_store(scratch, ::fixy::TextView{"index"});
    const auto view = cipher.mint_open_view(kTest);
    const Cipher::SessionEventWindow first{.first = StepId{1}, .last = StepId{5}};
    const Cipher::SessionEventWindow second{.first = StepId{6}, .last = StepId{10}};
    CRUCIBLE_TEST_ASSERT(kTest, cipher.persist_session_events(kTest, view, kTest.cap().alloc, log, first).is_ok());
    ::foundation::os::PathText<64> path{};
    path.append(::fixy::TextView{"index/session_events/"}).expect("the path of the session fits its text");
    path.append_hex<16>(cipher_session_log::kSession.raw()).expect("the path of the session fits its text");
    const fs::DirectoryHandle dir = open_directory(scratch, path.c_text());
    const std::size_t start = read_bytes(dir, "index").size();
    CRUCIBLE_TEST_ASSERT(kTest, cipher.persist_session_events(kTest, view, kTest.cap().alloc, log, second).is_ok());
    const Bytes whole = read_bytes(dir, "index");
    for (std::size_t boundary = start + 1; boundary < whole.size(); ++boundary) {
        const Bytes lost_start = with_zeros(whole, start, boundary);
        put_bytes(dir, "index", lost_start.view());
        const LoadedSession cut = load_session(cipher);
        CRUCIBLE_TEST_ASSERT(kTest, cut.account.index_read == Cipher::IndexRead::whole && cut.event_count == 5
                                        && cut.account.cut_index_bytes.raw() == whole.size() - start
                                        && "the load gives the batch before the cut line and states the cut");
        CRUCIBLE_TEST_ASSERT(kTest, cipher.persist_session_events(kTest, view, kTest.cap().alloc, log, second).is_ok());
        const LoadedSession again = load_session(cipher);
        CRUCIBLE_TEST_ASSERT(kTest, again.event_count == 10 && again.account.cut_index_bytes.raw() == 0
                                        && again.account.skipped_batches == 0);
    }
}

}  // namespace

int main() {
    const fs::TemporaryDirectory scratch =
        crucible::test::make_scratch_directory(kTest).expect("the test makes its scratch directory");
    test_each_place_of_a_page_boundary(scratch);
    test_a_lost_commit_is_stated(scratch);
    test_a_lagging_head_is_no_loss(scratch);
    test_a_damaged_length_refuses_the_open(scratch);
    test_a_log_of_zeros_opens(scratch);
    test_a_cut_index_line(scratch);
    ::fixy::check::pass(kTest, "test_cipher_cut_store: all tests passed\n");
    return 0;
}
