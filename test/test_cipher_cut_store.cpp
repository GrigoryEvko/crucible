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
// after it refuses the open, and the open keeps each byte.  The owner of the
// store can go on past such a damage with Cipher::open_past_damage, which keeps
// the damaged log under a second name.  Each later open reads that file too and
// names each commit in it that the store does not have.  The load of a session
// goes on past a damage of its index, and its account states the damage.

#include "cipher_session_log.h"
#include "cipher_store_files.h"
#include "scratch_dir.h"

#include <crucible/Cipher.h>
#include <crucible/Serialize.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/session/EventLog.h>
#include <foundation/core/KeyedHash.h>
#include <foundation/os/PathText.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace fs = ::fixy::fs;
using crucible::Cipher;
using crucible::ContentHash;
using crucible::test::commit;
using crucible::test::damage_of;
using crucible::test::hash_of;
using crucible::test::kCommitOverhead;
using crucible::test::kSmallRecord;
using crucible::test::kTest;
using crucible::test::make_damaged_store;
using crucible::test::object_of;
using crucible::test::open_directory;
using crucible::test::open_past;
using crucible::test::open_result;
using crucible::test::open_store;
using crucible::test::put_bytes;
using crucible::test::read_bytes;
using crucible::test::record_at;
using Bytes = crucible::test::StoreBytes;
using StepId = ::fixy::session::StepId;

// The boundary of a page of a file that the records of the cases cross.
constexpr std::size_t kPageBytes = 4096;

// A copy of bytes with zeros from first to end.
[[nodiscard]] Bytes with_zeros(Bytes const& bytes, std::size_t first, std::size_t end) {
    Bytes copy = ::fixy::mint_heap_array_copy<std::byte>(kTest.cap().alloc, bytes.view());
    for (std::size_t place = first; place < end; ++place) {
        copy.set(place, std::byte{0});
    }
    return copy;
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
    CRUCIBLE_TEST_ASSERT(
        kTest, open_result(scratch, ::fixy::TextView{"length"}).is_err_and([](Cipher::OpenRefusal const& refusal) {
            return refusal.reason() == Cipher::OpenError::log_damaged;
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

// Puts a byte that is not zero behind the last byte that a framed log of
// most bytes of frames holds, in the file name under dir.  The file holds no
// block of the disk between its own bytes and that byte.
void grow_past(fs::DirectoryHandle const& dir, ::fixy::CText name, std::size_t most) {
    using WriteAppend = ::fixy::atom::fs::mode<fs::open_mode::WriteAppend>;
    const fs::FileOf<WriteAppend> file =
        fs::mint_file_at<WriteAppend>(kTest, dir.ref(), name).expect("the test opens the log").consume();
    const fs::FileOffset ceiling{::fixy::saturating_narrow<std::int64_t>(fs::kFramedLogHeaderBytes + most)};
    CRUCIBLE_TEST_ASSERT(kTest, fs::set_file_size(kTest, file.ref(), ceiling).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, fs::write_full(kTest, file.ref(), ::fixy::TextView{"x"}).is_ok());
}

// A log with a byte past MAX_LOG_BYTES refuses the open, and the open reads no
// frame of it.
void test_a_log_past_the_ceiling_refuses_the_open(fs::TemporaryDirectory const& scratch) {
    {
        Cipher cipher = open_store(scratch, ::fixy::TextView{"long"});
        commit(cipher, 1, 1);
    }
    grow_past(open_directory(scratch, "long"), "log", Cipher::MAX_LOG_BYTES);
    CRUCIBLE_TEST_ASSERT(
        kTest, open_result(scratch, ::fixy::TextView{"long"}).is_err_and([](Cipher::OpenRefusal const& refusal) {
            return refusal.reason() == Cipher::OpenError::log_unreadable && refusal.damaged_log().is_none();
        }));
}

// The account of a load of the events of the session of the tests, and the count
// of its events.
struct LoadedSession {
    crucible::cipher::SessionLoadAccount account{};
    std::size_t event_count = 0;
};

[[nodiscard]] LoadedSession load_session(Cipher const& cipher) {
    const auto view = cipher.mint_open_view(kTest);
    const crucible::cipher::SessionLoad result =
        cipher.load_session_events(kTest, view, kTest.cap().alloc, cipher_session_log::kSession);
    return result.match(
        [](crucible::cipher::GaplessSession const& session) {
            return LoadedSession{.account = {.cut_index_bytes = session.cut_index_bytes()},
                                 .event_count = session.log().size()};
        },
        [](crucible::cipher::PartialSession const& session) {
            return LoadedSession{.account = session.account(), .event_count = session.log_with_gaps().size()};
        });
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
        CRUCIBLE_TEST_ASSERT(kTest, cut.account.index_read == crucible::cipher::IndexRead::whole && cut.event_count == 5
                                        && cut.account.cut_index_bytes.raw() == whole.size() - start
                                        && "the load gives the batch before the cut line and states the cut");
        CRUCIBLE_TEST_ASSERT(kTest, cipher.persist_session_events(kTest, view, kTest.cap().alloc, log, second).is_ok());
        const LoadedSession again = load_session(cipher);
        CRUCIBLE_TEST_ASSERT(kTest, again.event_count == 10 && again.account.cut_index_bytes.raw() == 0
                                        && again.account.skipped_batches == 0);
    }

    // An index with a byte past MAX_INDEX_BYTES refuses the load, and the load
    // gives no event of it.
    grow_past(dir, "index", Cipher::MAX_INDEX_BYTES);
    const LoadedSession past_ceiling = load_session(cipher);
    CRUCIBLE_TEST_ASSERT(kTest, past_ceiling.event_count == 0
                                    && past_ceiling.account.index_read == crucible::cipher::IndexRead::refused);
}

using FrameBytes = ::fixy::FixedList<std::byte, 64>;

// Appends byte to bytes.  A frame that does not fit the list ends the test.
void append_byte(FrameBytes& bytes, std::byte byte) { CRUCIBLE_TEST_ASSERT(kTest, bytes.append(byte).is_ok()); }

// Appends the count low bytes of value to bytes, the low byte first.
void append_word(FrameBytes& bytes, std::uint64_t value, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        append_byte(bytes, ::fixy::bit_cast<std::byte>(::fixy::wrapping_narrow<std::uint8_t>(value >> (8U * index))));
    }
}

// Appends the characters of text to bytes.
void append_text(FrameBytes& bytes, ::fixy::TextView text) {
    for (const char letter : text) {
        append_byte(bytes, ::fixy::bit_cast<std::byte>(letter));
    }
}

// The whole frame of payload at the byte offset of a framed log, from the format that
// fixy/os/Fs.h states: the length, the payload, the length, and the first 8 bytes of the
// keyed hash of the offset, the length and the payload.  No public door makes such a
// frame, because an append reads the file first.
[[nodiscard]] FrameBytes frame_at(std::uint64_t offset, ::fixy::TextView payload) {
    FrameBytes message{};
    append_word(message, offset, 8);
    append_word(message, payload.size(), 4);
    append_text(message, payload);
    const auto digest = ::foundation::core::keyed_hash(
                            crucible::detail_ser::key_of_text("fixy::fs framed log checksum v01"), message.view())
                            .bytes();
    FrameBytes frame{};
    append_word(frame, payload.size(), 4);
    append_text(frame, payload);
    append_word(frame, payload.size(), 4);
    for (const std::byte byte : digest.view().window(0, 8).expect("a digest holds 32 bytes")) {
        append_byte(frame, byte);
    }
    return frame;
}

// Puts a whole frame into the file name under dir, so that the frames of the file end
// at the byte frames_end.  The bytes before the frame are a hole of the file.  A mint of
// the log reads only the last frame when it is whole, so it takes the file as a log of
// that length.
void put_last_frame(fs::DirectoryHandle const& dir, ::fixy::CText name, std::size_t frames_end) {
    using WriteAppend = ::fixy::atom::fs::mode<fs::open_mode::WriteAppend>;
    constexpr ::fixy::TextView kPayload{"the last frame"};
    const std::size_t at = fs::kFramedLogHeaderBytes + frames_end - kPayload.size() - fs::kFrameOverheadBytes;
    const FrameBytes frame = frame_at(at, kPayload);
    CRUCIBLE_TEST_ASSERT(kTest, frame.size() == kPayload.size() + fs::kFrameOverheadBytes);
    const fs::FileOf<WriteAppend> file =
        fs::mint_file_at<WriteAppend>(kTest, dir.ref(), name).expect("the test opens the log").consume();
    CRUCIBLE_TEST_ASSERT(
        kTest,
        fs::set_file_size(kTest, file.ref(), fs::FileOffset{::fixy::saturating_narrow<std::int64_t>(at)}).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, fs::write_full(kTest, file.ref(), frame.view()).is_ok());
}

// The size of the file name under dir.
[[nodiscard]] std::int64_t size_of(fs::DirectoryHandle const& dir, ::fixy::CText name) {
    const fs::FileOf<fs::read_only> file =
        fs::mint_file_at<fs::read_only>(kTest, dir.ref(), name).expect("the test opens the file").consume();
    return fs::file_size(kTest, file.ref()).expect("the file gives its size").raw();
}

// A log with room for one more record takes one commit.  The next commit gives log_full
// and writes no byte, because the next open would refuse a longer log and each commit in
// it.  An index with no room gives index_full to a persist.
void test_a_full_log_takes_no_commit(fs::TemporaryDirectory const& scratch) {
    constexpr std::int64_t kFullSize = fs::kFramedLogHeaderBytes + Cipher::MAX_LOG_BYTES;
    Cipher cipher = open_store(scratch, "full");
    const auto view = cipher.mint_open_view(kTest);
    commit(cipher, 1, 1);
    const fs::DirectoryHandle dir = open_directory(scratch, "full");
    put_last_frame(dir, "log", Cipher::MAX_LOG_BYTES - kSmallRecord);
    commit(cipher, 2, 2);
    CRUCIBLE_TEST_ASSERT(kTest, size_of(dir, "log") == kFullSize);
    CRUCIBLE_TEST_ASSERT(kTest, cipher.record_event(kTest, view, object_of(cipher, 3), StepId{3})
                                    .is_err_and([](Cipher::CommitError const& error) {
                                        return error == Cipher::CommitError::log_full;
                                    }));
    CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash_of(2) && size_of(dir, "log") == kFullSize);

    ::fixy::session::PersistedSessionEventLog log{cipher_session_log::kSession};
    cipher_session_log::record_ticks(kTest, kTest.cap().alloc, log, 10);
    const auto persist = [&](std::uint64_t first, std::uint64_t last) {
        return cipher.persist_session_events(kTest, view, kTest.cap().alloc, log,
                                             Cipher::SessionEventWindow{.first = StepId{first}, .last = StepId{last}});
    };
    CRUCIBLE_TEST_ASSERT(kTest, persist(1, 5).is_ok());
    ::foundation::os::PathText<64> path{};
    path.append(::fixy::TextView{"full/session_events/"}).expect("the path of the session fits its text");
    path.append_hex<16>(cipher_session_log::kSession.raw()).expect("the path of the session fits its text");
    put_last_frame(open_directory(scratch, path.c_text()), "index", Cipher::MAX_INDEX_BYTES);
    CRUCIBLE_TEST_ASSERT(kTest, persist(6, 10).is_err_and([](Cipher::PersistError const& error) {
        return error.match([](Cipher::PersistRefusal refusal) { return refusal == Cipher::PersistRefusal::index_full; },
                           [](crucible::LoadError) { return false; });
    }));
}

// The report of a child that runs body.
template <class Body>
[[nodiscard]] ::fixy::process::ChildReport report_of(Body const& body) {
    return ::fixy::process::wait(::fixy::process::spawn_child(kTest, body).expect("the test starts a child"))
        .expect("the test waits for its child");
}

// True when the output of a child holds text.
[[nodiscard]] bool holds_text(::fixy::process::ChildReport const& report, ::fixy::TextView text) {
    return ::fixy::find(report.output(), text).is_some();
}

// A damaged record in the middle refuses the open with its place.  The owner
// goes on past it: the store has each other commit, the damaged log stays whole
// under its second name, and the value and the report tell the loss.  A later
// open reads a whole log, and only the missing place tells of the loss.
void test_the_owner_goes_on_past_a_damage(fs::TemporaryDirectory const& scratch) {
    const Bytes damaged = make_damaged_store(scratch, "past", "past", record_at(2) + 4, std::byte{'7'});
    const crucible::cipher::DamagedLog damage = damage_of(scratch, "past");
    CRUCIBLE_TEST_ASSERT(kTest, damage.offset() == fs::FileOffset{record_at(2)});
    const fs::DirectoryHandle dir = open_directory(scratch, "past");
    const Bytes refused = read_bytes(dir, "log");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(refused.view(), damaged.view()) && "a refused open changes no byte");
    {
        Cipher cipher = open_past(scratch, "past", damage).expect("the owner goes on past the damage");
        const auto view = cipher.mint_open_view(kTest);
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash_of(5) && cipher.hash_at_step(view, StepId{1}) == hash_of(1)
                                        && cipher.hash_at_step(view, StepId{2}) == hash_of(1)
                                        && cipher.hash_at_step(view, StepId{3}) == hash_of(3)
                                        && cipher.hash_at_step(view, StepId{4}) == hash_of(4)
                                        && "the store has each commit but the damaged one");
        CRUCIBLE_TEST_ASSERT(
            kTest, cipher.log_loss().damaged_bytes.raw() == kSmallRecord && cipher.log_loss().missing_places == 1
                       && cipher.log_loss().lost_behind_last == 0 && cipher.log_loss().unlogged_head.is_none());
        const Bytes kept = read_bytes(dir, "log.damaged-0000000000000034-00");
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(kept.view(), damaged.view()) && "the door keeps the damaged log");
        commit(cipher, 6, 6);
    }
    const Cipher reopened = open_store(scratch, "past");
    CRUCIBLE_TEST_ASSERT(kTest, reopened.head() == hash_of(6) && reopened.log_loss().damaged_bytes.raw() == 0
                                    && reopened.log_loss().missing_places == 1);

    static_cast<void>(make_damaged_store(scratch, "told", "told", record_at(2) + 4, std::byte{'7'}));
    const crucible::cipher::DamagedLog told = damage_of(scratch, "told");
    const ::fixy::process::ChildReport report =
        ::fixy::process::wait(
            ::fixy::process::spawn_child(
                kTest, [&scratch, &told] noexcept { static_cast<void>(open_past(scratch, "told", told).is_ok()); })
                .expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    const ::fixy::TextView kept_as{"log.damaged-0000000000000034-00: 36 bytes"};
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(report.output(), kept_as).is_some());
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(report.output(), ::fixy::TextView{"lost at most 1 commits"}).is_some());
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::fixy::find(report.output(), ::fixy::TextView{"at most 0 commits behind it"}).is_some());
}

// The door takes the lock of the root before it reads the log.  Beside an owner it
// gives store_in_use, and the log keeps each byte.  A plain open beside the owner of a
// log that rotted gives store_in_use too, and no damage.  After the end of the owner
// the door goes on, and the store has each commit that the owner reported.
void test_the_door_beside_an_owner(fs::TemporaryDirectory const& scratch) {
    const auto is_in_use = [](crucible::CipherOpenResult const& opened) {
        return opened.is_err_and([](Cipher::OpenRefusal const& refusal) {
            return refusal.reason() == Cipher::OpenError::store_in_use && refusal.damaged_log().is_none();
        });
    };
    static_cast<void>(make_damaged_store(scratch, "owned", "owned", record_at(2) + 4, std::byte{'7'}));
    const crucible::cipher::DamagedLog damage = damage_of(scratch, "owned");
    const fs::DirectoryHandle dir = open_directory(scratch, "owned");
    {
        Cipher owner = open_past(scratch, "owned", damage).expect("the first call goes on past the damage");
        commit(owner, 6, 6);
        const Bytes before = read_bytes(dir, "log");
        CRUCIBLE_TEST_ASSERT(kTest, is_in_use(open_past(scratch, "owned", damage)));
        const Bytes after = read_bytes(dir, "log");
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(before.view(), after.view()));

        // One byte of the third record rots while the owner has the store open.
        Bytes rotten = read_bytes(dir, "log");
        rotten.set(record_at(3) + 4, std::byte{'8'});
        put_bytes(dir, "log", rotten.view());
        CRUCIBLE_TEST_ASSERT(kTest, is_in_use(open_result(scratch, "owned")));
        commit(owner, 7, 7);
    }
    const Cipher reopened =
        open_past(scratch, "owned", damage_of(scratch, "owned")).expect("the door goes on after the end of the owner");
    const auto view = reopened.mint_open_view(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, reopened.head() == hash_of(7) && reopened.hash_at_step(view, StepId{6}) == hash_of(6)
                                    && reopened.hash_at_step(view, StepId{5}) == hash_of(5)
                                    && reopened.hash_at_step(view, StepId{4}) == hash_of(3)
                                    && reopened.hash_at_step(view, StepId{1}) == hash_of(1)
                                    && reopened.log_loss().missing_places == 2);
}

// A last record that rotted looks like a cut one.  The count of the damaged bytes
// holds it beside the damaged record in the middle, the limit of the loss behind the
// last record holds its commit, and HEAD names it.
void test_the_count_holds_a_rotten_last_record(fs::TemporaryDirectory const& scratch) {
    Bytes log = make_damaged_store(scratch, "rotten", "rotten", record_at(2) + 4, std::byte{'7'});
    log.set(record_at(5) + 4, std::byte{'7'});
    put_bytes(open_directory(scratch, "rotten"), "log", log.view());
    const Cipher cipher =
        open_past(scratch, "rotten", damage_of(scratch, "rotten")).expect("the owner goes on past the damage");
    CRUCIBLE_TEST_ASSERT(
        kTest, cipher.head() == hash_of(4) && cipher.log_loss().damaged_bytes.raw() == 2 * kSmallRecord
                   && cipher.log_loss().missing_places == 1 && cipher.log_loss().lost_behind_last == 1
                   && cipher.log_loss().unlogged_head.is_some_and([](ContentHash lost) { return lost == hash_of(5); }));

    // A last record without its last bytes counts as one commit too.
    const Bytes whole = make_damaged_store(scratch, "short", "short", record_at(2) + 4, std::byte{'7'});
    put_bytes(open_directory(scratch, "short"), "log",
              whole.view().window(0, whole.size() - 3).expect("the log holds its start"));
    const Cipher shorter =
        open_past(scratch, "short", damage_of(scratch, "short")).expect("the owner goes on past the damage");
    CRUCIBLE_TEST_ASSERT(kTest, shorter.head() == hash_of(4) && shorter.log_loss().lost_behind_last == 1);
}

// The damage of one store does not open another store with a damage at the same
// offset, and that store keeps each byte.
void test_the_damage_of_another_store(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "first", "first", record_at(2) + 4, std::byte{'7'}));
    const Bytes damaged = make_damaged_store(scratch, "second", "second", record_at(2) + 4, std::byte{'7'});
    const crucible::cipher::DamagedLog first = damage_of(scratch, "first");
    CRUCIBLE_TEST_ASSERT(kTest, first.offset() == damage_of(scratch, "second").offset());
    CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, "second", first).is_err_and([](Cipher::OpenRefusal const& refusal) {
        return refusal.reason() == Cipher::OpenError::log_changed;
    }));
    const Bytes kept = read_bytes(open_directory(scratch, "second"), "log");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(kept.view(), damaged.view()));
    CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, "first", first).is_ok());
}

// A sync that fails after the exchange gives its own reason, because the new log
// is at the name of the log already.  The next open reads it.
void test_a_failed_sync_after_the_exchange(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "sync", "sync", record_at(2) + 4, std::byte{'7'}));
    const crucible::cipher::DamagedLog damage = damage_of(scratch, "sync");
    {
        const fs::SyncFaultScope fault = fs::SyncFaultScope::arm(kTest, fs::SyncCall::exchange);
        CRUCIBLE_TEST_ASSERT(kTest,
                             open_past(scratch, "sync", damage).is_err_and([](Cipher::OpenRefusal const& refusal) {
                                 return refusal.reason() == Cipher::OpenError::log_exchange_not_synced;
                             }));
    }
    CRUCIBLE_TEST_ASSERT(kTest, open_store(scratch, "sync").head() == hash_of(5));

    // The report names the damaged log, also when another file holds the first number.
    static_cast<void>(make_damaged_store(scratch, "named", "named", record_at(2) + 4, std::byte{'7'}));
    const crucible::cipher::DamagedLog named = damage_of(scratch, "named");
    const Bytes other = read_bytes(open_directory(scratch, "named"), "HEAD");
    put_bytes(open_directory(scratch, "named"), "log.damaged-0000000000000034-00", other.view());
    const ::fixy::process::ChildReport report = report_of([&scratch, &named] noexcept {
        const fs::SyncFaultScope fault = fs::SyncFaultScope::arm(kTest, fs::SyncCall::exchange);
        static_cast<void>(open_past(scratch, "named", named).is_ok());
    });
    CRUCIBLE_TEST_ASSERT(kTest, holds_text(report, "log.damaged-0000000000000034-01 is the damaged log"));
}

// The log of another user, whose owner this process may not give to a new log.  The
// open changes nothing, and the report names the user.  An error of the device in the
// same step has a reason and a report of its own, which name no user.
void test_the_log_of_another_user(fs::TemporaryDirectory const& scratch) {
    const Bytes damaged = make_damaged_store(scratch, "user", "user", record_at(2) + 4, std::byte{'7'});
    const crucible::cipher::DamagedLog damage = damage_of(scratch, "user");
    const fs::DirectoryHandle dir = open_directory(scratch, "user");
    const auto owner_now = [&dir] {
        return fs::file_status_at(kTest, dir.ref(), "log").expect("the test reads the status").owner;
    };
    const auto report_with = [&scratch, &damage](fs::RightsFailure failure, Cipher::OpenError reason) {
        return report_of([&scratch, &damage, failure, reason] noexcept {
            const fs::RightsFaultScope fault = fs::RightsFaultScope::arm(kTest, failure);
            const crucible::CipherOpenResult opened = open_past(scratch, "user", damage);
            CRUCIBLE_TEST_ASSERT(kTest,
                                 opened.is_ok() || opened.is_err_and([reason](Cipher::OpenRefusal const& refusal) {
                                     return refusal.reason() == reason;
                                 }));
        });
    };
    const ::fixy::process::ChildReport failed =
        report_with(fs::RightsFailure::device_error, Cipher::OpenError::log_not_set_aside);
    CRUCIBLE_TEST_ASSERT(kTest, failed.is_exit_with(0) && holds_text(failed, "fails with the errno 5")
                                    && !holds_text(failed, "belongs to the user"));

    const ::fixy::process::UserId owner = owner_now();
    const ::fixy::process::ChildReport report =
        report_with(fs::RightsFailure::other_user, Cipher::OpenError::log_of_another_user);
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    // A process of root may give each owner, so its door passes.
    if (owner_now() != owner) return;
    ::fixy::FixedText<64> user{};
    const ::fixy::TextView named =
        ::fixy::format(user, "belongs to the user {}: run", std::to_underlying(owner)).expect("the text fits");
    CRUCIBLE_TEST_ASSERT(kTest, holds_text(report, named));
    const Bytes kept = read_bytes(dir, "log");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(kept.view(), damaged.view()));
}

// The owner of the log is not in its group.  The door passes, and the report names the
// group that lost its right.
void test_a_lost_group_is_told(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "group", "group", record_at(2) + 4, std::byte{'7'}));
    const crucible::cipher::DamagedLog damage = damage_of(scratch, "group");
    const fs::DirectoryHandle dir = open_directory(scratch, "group");
    const auto group_now = [&dir] {
        return fs::file_status_at(kTest, dir.ref(), "log").expect("the test reads the status").group;
    };
    const fs::GroupId group = group_now();
    const ::fixy::process::ChildReport report = report_of([&scratch, &damage] noexcept {
        const fs::RightsFaultScope fault = fs::RightsFaultScope::arm(kTest, fs::RightsFailure::other_group);
        CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, "group", damage).is_ok());
    });
    ::fixy::FixedText<64> text{};
    const ::fixy::TextView named =
        ::fixy::format(text, "no right for the group {} of", std::to_underlying(group)).expect("the text fits");
    // A process of root may give each group, and then none is lost.
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0) && holds_text(report, named) == (group_now() == group));
}

// Two reported records at the end turned into zeros, beside a damage in the middle.
// They look like the zeros of a stop, so no limit counts them, and the report says so
// with their count.  A log with no zeros at its end reports none.
void test_records_that_turned_into_zeros(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "plain", "plain", record_at(2) + 4, std::byte{'7'}));
    const crucible::cipher::DamagedLog plain = damage_of(scratch, "plain");
    const ::fixy::process::ChildReport without =
        report_of([&scratch, &plain] noexcept { static_cast<void>(open_past(scratch, "plain", plain).is_ok()); });
    CRUCIBLE_TEST_ASSERT(kTest, without.is_exit_with(0) && !holds_text(without, "zero bytes"));

    const Bytes log = make_damaged_store(scratch, "blank", "blank", record_at(2) + 4, std::byte{'7'});
    const Bytes blank = with_zeros(log, record_at(4), log.size());
    put_bytes(open_directory(scratch, "blank"), "log", blank.view());
    const crucible::cipher::DamagedLog damage = damage_of(scratch, "blank");
    const ::fixy::process::ChildReport report = report_of([&scratch, &damage] noexcept {
        const Cipher opened = open_past(scratch, "blank", damage).expect("the door passes");
        CRUCIBLE_TEST_ASSERT(kTest, opened.head() == hash_of(3) && opened.log_loss().lost_behind_last == 0
                                        && opened.log_loss().zero_bytes.raw() == 2 * kSmallRecord);
    });
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0)
                                    && holds_text(report, "ends with 72 zero bytes, which no limit counts"));
}

// A file at each second name closes the door.  The text of the reason gives the cause
// and the cure, and the door goes on when a person moved the files away.
void test_a_file_at_each_second_name(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "names", "names", record_at(2) + 4, std::byte{'7'}));
    const crucible::cipher::DamagedLog damage = damage_of(scratch, "names");
    const fs::DirectoryHandle dir = open_directory(scratch, "names");
    const auto each_name = [&dir, &damage](auto const& take) {
        for (std::uint8_t number = 0; number < 64; ++number) {
            const fs::LogAsideName name = fs::log_aside_name("log", damage.offset(), number).expect("the name fits");
            CRUCIBLE_TEST_ASSERT(kTest, take(name.c_text()));
        }
    };
    const Bytes other = read_bytes(dir, "HEAD");
    each_name([&dir, &other](::fixy::CText name) {
        put_bytes(dir, name, other.view());
        return true;
    });
    CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, "names", damage).is_err_and([](Cipher::OpenRefusal const& refusal) {
        const ::fixy::TextView text = Cipher::open_error_text(refusal.reason());
        return refusal.reason() == Cipher::OpenError::log_names_taken && ::fixy::find(text, "log.damaged-*").is_some()
            && ::fixy::find(text, "move them away").is_some();
    }));
    each_name([&dir](::fixy::CText name) { return fs::unlink_at(kTest, dir.ref(), name).is_ok(); });
    CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, "names", damage).is_ok());
}

// True when dir holds an entry at name.
[[nodiscard]] bool has_entry(fs::DirectoryHandle const& dir, ::fixy::CText name) {
    return fs::has_entry_at(kTest, dir.ref(), name).expect("the test looks for an entry");
}

// On a file system with no O_TMPFILE, a kill in a write of the store leaves the file of
// the write under an exclusive name: in the root for HEAD, in a shard for an object, and in
// the folder of a session for a batch.  An owner that only reads keeps each of them.  The
// first write of an owner removes each of them and keeps each other entry and the commit.
// The later writes of that owner look for none.
void test_the_first_write_removes_left_files(fs::TemporaryDirectory const& scratch) {
    {
        Cipher cipher = open_store(scratch, "left");
        commit(cipher, 1, 1);
    }
    const fs::DirectoryHandle root = open_directory(scratch, "left");
    const Bytes part = read_bytes(root, "HEAD");
    for (const ::fixy::CText made :
         ::fixy::FixedArray<::fixy::CText, 3>{"objects/c0", "session_events", "session_events/0000000000000001"}) {
        CRUCIBLE_TEST_ASSERT(kTest, fs::make_directory_at(kTest, root.ref(), made).is_ok());
    }
    const fs::DirectoryHandle shard = open_directory(scratch, "left/objects/c0");
    const fs::DirectoryHandle session = open_directory(scratch, "left/session_events/0000000000000001");
    put_bytes(root, ".durable-root", part.view());
    put_bytes(shard, ".durable-object", part.view());
    put_bytes(shard, "00000000000001", part.view());
    put_bytes(session, ".durable-batch", part.view());
    const auto count_left = [&root, &shard, &session] {
        return int{has_entry(root, ".durable-root")} + int{has_entry(shard, ".durable-object")}
             + int{has_entry(session, ".durable-batch")};
    };
    const fs::PlainFileSystemScope plain = fs::PlainFileSystemScope::arm(kTest);
    {
        const Cipher reader = open_store(scratch, "left");
        CRUCIBLE_TEST_ASSERT(kTest, reader.head() == hash_of(1) && count_left() == 3);
    }
    Cipher cipher = open_store(scratch, "left");
    commit(cipher, 2, 2);
    CRUCIBLE_TEST_ASSERT(kTest, count_left() == 0);
    CRUCIBLE_TEST_ASSERT(kTest,
                         has_entry(root, "HEAD") && has_entry(root, "log") && has_entry(shard, "00000000000001"));
    put_bytes(root, ".durable-root", part.view());
    commit(cipher, 3, 3);
    CRUCIBLE_TEST_ASSERT(kTest, count_left() == 1 && cipher.head() == hash_of(3));
}

// A crash leaves a file, and the next owner makes one commit and ends.  The write of HEAD
// starts under an exclusive name too, so the remove must come after the rename of that
// file: it takes the left file and not the file of the one commit.  With no log, the head
// comes from HEAD, so the last open reads the file of that write.
void test_the_one_write_of_an_owner_stays(fs::TemporaryDirectory const& scratch) {
    const fs::PlainFileSystemScope plain = fs::PlainFileSystemScope::arm(kTest);
    {
        Cipher crashed = open_store(scratch, "once");
        commit(crashed, 1, 1);
    }
    const fs::DirectoryHandle root = open_directory(scratch, "once");
    const Bytes part = read_bytes(root, "HEAD");
    put_bytes(root, ".durable-left", part.view());
    {
        Cipher cipher = open_store(scratch, "once");
        commit(cipher, 2, 2);
    }
    CRUCIBLE_TEST_ASSERT(kTest, !has_entry(root, ".durable-left") && has_entry(root, "HEAD"));
    CRUCIBLE_TEST_ASSERT(kTest, fs::unlink_at(kTest, root.ref(), "log").is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, open_store(scratch, "once").head() == hash_of(2));
}

// The first owner is in the middle of a write, and its file stands under an exclusive
// name.  A second owner that opens the store at that moment gets store_in_use from the lock
// of the root, so it writes nothing and removes nothing.  After the end of the first owner,
// the second one opens, and its first write, the persist of a batch, removes the file.
void test_no_owner_removes_the_file_of_a_live_one(fs::TemporaryDirectory const& scratch) {
    const fs::PlainFileSystemScope plain = fs::PlainFileSystemScope::arm(kTest);
    const fs::DirectoryHandle root = [&scratch] {
        const Cipher first = open_store(scratch, "owners");
        fs::DirectoryHandle dir = open_directory(scratch, "owners");
        const Bytes part =
            ::fixy::mint_heap_array(kTest.cap().alloc, ::fixy::HeapCount<std::byte>::constant<4>(), std::byte{'x'});
        put_bytes(dir, ".durable-live", part.view());
        CRUCIBLE_TEST_ASSERT(kTest, open_result(scratch, "owners").is_err_and([](Cipher::OpenRefusal const& refusal) {
            return refusal.reason() == Cipher::OpenError::store_in_use;
        }));
        CRUCIBLE_TEST_ASSERT(kTest, has_entry(dir, ".durable-live"));
        return dir;
    }();
    Cipher second = open_store(scratch, "owners");
    CRUCIBLE_TEST_ASSERT(kTest, has_entry(root, ".durable-live"));
    ::fixy::session::PersistedSessionEventLog log{cipher_session_log::kSession};
    cipher_session_log::record_ticks(kTest, kTest.cap().alloc, log, 5);
    CRUCIBLE_TEST_ASSERT(kTest,
                         second
                             .persist_session_events(kTest, second.mint_open_view(kTest), kTest.cap().alloc, log,
                                                     Cipher::SessionEventWindow{.first = StepId{1}, .last = StepId{5}})
                             .is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, !has_entry(root, ".durable-live"));
}

// A file system with neither RENAME_NOREPLACE nor hard links has no call that keeps an
// entry.  The persist of a batch gives a reason of its own there, and the text of the
// reason names the cause.  A refused link gives the same errno, and it gives the reason of
// each other failed write.
void test_a_file_system_with_no_keep(fs::TemporaryDirectory const& scratch) {
    ::fixy::session::PersistedSessionEventLog log{cipher_session_log::kSession};
    cipher_session_log::record_ticks(kTest, kTest.cap().alloc, log, 5);
    Cipher cipher = open_store(scratch, "nokeep");
    const auto view = cipher.mint_open_view(kTest);
    const auto is_refused_with = [&cipher, &view, &log](Cipher::PersistRefusal expected) {
        const Cipher::SessionEventWindow window{.first = StepId{1}, .last = StepId{5}};
        return cipher.persist_session_events(kTest, view, kTest.cap().alloc, log, window)
            .is_err_and([expected](Cipher::PersistError const& error) {
                return error.match([expected](Cipher::PersistRefusal refusal) { return refusal == expected; },
                                   [](crucible::LoadError) { return false; });
            });
    };
    {
        const fs::PlainFileSystemScope plain = fs::PlainFileSystemScope::arm(kTest, fs::PlainLinks::absent);
        CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(Cipher::PersistRefusal::no_keep_commit));
    }
    {
        const fs::RenameFaultScope fault = fs::RenameFaultScope::arm(kTest, fs::RenameFailure::call_refused);
        CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(Cipher::PersistRefusal::batch_write_failed));
    }
    const ::fixy::TextView text = Cipher::persist_refusal_text(Cipher::PersistRefusal::no_keep_commit);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(text, "neither RENAME_NOREPLACE nor hard links").is_some());
}

// The log of an earlier or a later version refuses the open, also with whole records
// behind its header.  The refusal gives the version of the log, and the report names the
// two versions.  It is no damaged log, so no caller can open the door for it, and the
// open changes no byte of it.
void test_a_log_of_another_version(fs::TemporaryDirectory const& scratch) {
    constexpr std::size_t kVersionPlace = 8;
    for (const std::uint8_t version : ::fixy::FixedArray<std::uint8_t, 2>{std::uint8_t{1}, std::uint8_t{3}}) {
        const Bytes log = make_damaged_store(scratch, "version", "version", kVersionPlace, std::byte{version});
        const ::fixy::process::ChildReport report = report_of([&scratch, version] noexcept {
            const bool is_refused =
                open_result(scratch, "version").is_err_and([version](Cipher::OpenRefusal const& refusal) {
                    return refusal.reason() == Cipher::OpenError::log_of_another_version
                        && refusal.log_version() == ::fixy::some(fs::FramedLogVersion{version})
                        && refusal.damaged_log().is_none();
                });
            CRUCIBLE_TEST_ASSERT(kTest, is_refused);
        });
        const ::fixy::TextView found =
            version == 1 ? ::fixy::TextView{"has the version 1,"} : ::fixy::TextView{"has the version 3,"};
        CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0) && holds_text(report, found)
                                        && holds_text(report, "this build reads the version 2 alone"));
        const fs::DirectoryHandle dir = open_directory(scratch, "version");
        const Bytes kept = read_bytes(dir, "log");
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(kept.view(), log.view()));
        CRUCIBLE_TEST_ASSERT(kTest, fs::unlink_at(kTest, dir.ref(), "log").is_ok());
    }
    const ::fixy::TextView text = Cipher::open_error_text(Cipher::OpenError::log_of_another_version);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::find(text, "another version of its log").is_some());
}

// The damage of an earlier refusal does not open a log that changed since.
void test_a_changed_log_refuses_the_door(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "stale", "stale", record_at(2) + 4, std::byte{'7'}));
    const crucible::cipher::DamagedLog stale = damage_of(scratch, "stale");
    CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, "stale", stale).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, "stale", stale).is_err_and([](Cipher::OpenRefusal const& refusal) {
        return refusal.reason() == Cipher::OpenError::log_changed;
    }) && "a second call finds a whole log and refuses");
    CRUCIBLE_TEST_ASSERT(kTest, open_store(scratch, "stale").head() == hash_of(5));
}

// A damaged header before whole records is a damage at the offset zero, and the
// door keeps each commit.  A file of another kind has a wrong header too: it
// gives log_not_framed and no damage, so no caller can open the door for it.
void test_a_damaged_header(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "header", "header", 0, std::byte{'x'}));
    const crucible::cipher::DamagedLog damage = damage_of(scratch, "header");
    CRUCIBLE_TEST_ASSERT(kTest, damage.offset() == fs::FileOffset{0});
    {
        const Cipher cipher = open_past(scratch, "header", damage).expect("the owner goes on past the header");
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash_of(5) && cipher.log_loss().missing_places == 0
                                        && cipher.log_loss().damaged_bytes.raw() == fs::kFramedLogHeaderBytes);
    }
    const fs::DirectoryHandle dir = open_directory(scratch, "header");
    const Bytes other =
        ::fixy::mint_heap_array(kTest.cap().alloc, ::fixy::HeapCount<std::byte>::constant<300>(), std::byte{'x'});
    put_bytes(dir, "log", other.view());
    CRUCIBLE_TEST_ASSERT(
        kTest, open_result(scratch, ::fixy::TextView{"header"}).is_err_and([](Cipher::OpenRefusal const& refusal) {
            return refusal.reason() == Cipher::OpenError::log_not_framed && refusal.damaged_log().is_none();
        }));
    CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, "header", damage).is_err_and([](Cipher::OpenRefusal const& refusal) {
        return refusal.reason() == Cipher::OpenError::log_changed;
    }));
    const Bytes kept = read_bytes(dir, "log");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(kept.view(), other.view()) && "no door touches a file of another kind");
}

// A writer that takes no lock adds the commit 6 to the damaged log after the new log
// took its whole records, so the commit stands in the file at the second name alone.
// Each open counts it and names it, also after another commit took its place, and no
// open takes it into the log.  A file at a second name that is no log is counted too.
void test_an_open_names_a_commit_of_a_set_aside_log(fs::TemporaryDirectory const& scratch) {
    constexpr ::fixy::CText kSecondName{"log.damaged-0000000000000034-00"};
    static_cast<void>(make_damaged_store(scratch, "net", "net", record_at(2) + 4, std::byte{'7'}));
    {
        const Cipher past = open_past(scratch, "net", damage_of(scratch, "net")).expect("the owner goes on");
        CRUCIBLE_TEST_ASSERT(kTest, past.log_loss().damaged_bytes.raw() == kSmallRecord
                                        && past.log_loss().set_aside_commits == 0
                                        && past.log_loss().unread_set_aside_logs == 0);
    }
    {
        Cipher donor = open_store(scratch, "late");
        for (std::uint64_t order = 1; order <= 6; ++order) {
            commit(donor, order, order);
        }
    }
    Bytes late = read_bytes(open_directory(scratch, "late"), "log");
    late.set(record_at(2) + 4, std::byte{'7'});
    const fs::DirectoryHandle dir = open_directory(scratch, "net");
    put_bytes(dir, kSecondName, late.view());
    {
        Cipher cipher = open_store(scratch, "net");
        CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash_of(5) && cipher.log_loss().set_aside_commits == 1
                                        && cipher.log_loss().unread_set_aside_logs == 0);
        commit(cipher, 7, 7);
    }
    const ::fixy::process::ChildReport report =
        report_of([&scratch] noexcept { static_cast<void>(open_result(scratch, "net").is_ok()); });
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kTest,
                         holds_text(report, "the file log.damaged-0000000000000034-00 of the Cipher store holds"));
    CRUCIBLE_TEST_ASSERT(kTest, holds_text(report, "at the step 6 with the place 6\n"));
    CRUCIBLE_TEST_ASSERT(kTest, holds_text(report, "names these 1 commits until you move"));

    const Bytes head = read_bytes(dir, "HEAD");
    put_bytes(dir, "log.damaged-copy", head.view());
    const Cipher beside_a_copy = open_store(scratch, "net");
    CRUCIBLE_TEST_ASSERT(kTest, beside_a_copy.head() == hash_of(7) && beside_a_copy.log_loss().set_aside_commits == 1
                                    && beside_a_copy.log_loss().unread_set_aside_logs == 1);
}

// A log that a person removed opens as the empty log of a new store, and the head comes
// from HEAD.  The file at the second name still holds the commits, and the open names each
// of them.
void test_a_set_aside_log_beside_no_log(fs::TemporaryDirectory const& scratch) {
    static_cast<void>(make_damaged_store(scratch, "gone", "gone", record_at(2) + 4, std::byte{'7'}));
    CRUCIBLE_TEST_ASSERT(kTest, open_past(scratch, "gone", damage_of(scratch, "gone")).is_ok());
    const fs::DirectoryHandle dir = open_directory(scratch, "gone");
    CRUCIBLE_TEST_ASSERT(kTest, fs::unlink_at(kTest, dir.ref(), "log").is_ok());
    const Cipher cipher = open_store(scratch, "gone");
    CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash_of(5) && cipher.log_loss().set_aside_commits == 4
                                    && "the open names the commits 1, 3, 4 and 5");
}

// A root with more entries than an open lists.  The open gives each commit of its own
// log, and it counts one log that it could not look for, so no caller reads that no
// commit is missing.
void test_a_root_that_does_not_list(fs::TemporaryDirectory const& scratch) {
    using NewFile = ::fixy::atom::fs::mode<fs::open_mode::WriteExclusive>;
    {
        Cipher cipher = open_store(scratch, "crowded");
        commit(cipher, 1, 1);
    }
    const fs::DirectoryHandle dir = open_directory(scratch, "crowded");
    // The bound of the listing is 65536 entries, and the root also holds the log, HEAD
    // and objects.
    for (std::uint64_t at = 0; at < 65536; ++at) {
        ::foundation::os::PathText<16> name{};
        name.append(::fixy::TextView{"entry-"}).expect("the name fits its text");
        name.append_hex<5>(at).expect("the name fits its text");
        const bool is_made = fs::mint_file_at<NewFile>(kTest, dir.ref(), name.c_text())
                                 .match(
                                     [](::fixy::Linear<fs::FileOf<NewFile>> made) noexcept {
                                         return std::move(made).consume().is_open();
                                     },
                                     [](::foundation::os::Errno) noexcept { return false; });
        CRUCIBLE_TEST_ASSERT(kTest, is_made);
    }
    const Cipher cipher = open_store(scratch, "crowded");
    CRUCIBLE_TEST_ASSERT(kTest, cipher.head() == hash_of(1) && cipher.log_loss().unread_set_aside_logs == 1
                                    && cipher.log_loss().set_aside_commits == 0);
}

// A commit whose append fails takes a place with no record.  The next open gives
// the count of such places as a value, and it reports no loss.
void test_a_failed_append_is_no_loss(fs::TemporaryDirectory const& scratch) {
    {
        Cipher cipher = open_store(scratch, ::fixy::TextView{"gap"});
        const auto view = cipher.mint_open_view(kTest);
        commit(cipher, 1, 1);
        {
            const fs::WriteFaultScope fault =
                fs::WriteFaultScope::arm(kTest, ::fixy::ByteCount{0}, fs::WriteFailure::no_space);
            CRUCIBLE_TEST_ASSERT(kTest, cipher.record_event(kTest, view, object_of(cipher, 2), StepId{2}).is_err());
        }
        commit(cipher, 3, 3);
    }
    CRUCIBLE_TEST_ASSERT(kTest, open_store(scratch, ::fixy::TextView{"gap"}).log_loss().missing_places == 1);
    const ::fixy::process::ChildReport report =
        ::fixy::process::wait(
            ::fixy::process::spawn_child(
                kTest,
                [&scratch] noexcept { static_cast<void>(open_result(scratch, ::fixy::TextView{"gap"}).is_ok()); })
                .expect("the test starts a child"))
            .expect("the test waits for its child");
    CRUCIBLE_TEST_ASSERT(kTest,
                         report.is_exit_with(0) && report.output().size() == 0 && "a healthy store reports no loss");
}

// One changed byte in the first line of the index of a session, and then the
// persist of a third batch.  The load gives the second and the third batch, and
// its account says that the index is damaged.  With a torn last line, the
// persist refuses the index and keeps each byte.
void test_a_damaged_index_line(fs::TemporaryDirectory const& scratch) {
    ::fixy::session::PersistedSessionEventLog log{cipher_session_log::kSession};
    cipher_session_log::record_ticks(kTest, kTest.cap().alloc, log, 20);
    Cipher cipher = open_store(scratch, ::fixy::TextView{"middle"});
    const auto view = cipher.mint_open_view(kTest);
    const auto persist = [&](std::uint64_t first, std::uint64_t last) {
        return cipher.persist_session_events(kTest, view, kTest.cap().alloc, log,
                                             Cipher::SessionEventWindow{.first = StepId{first}, .last = StepId{last}});
    };
    CRUCIBLE_TEST_ASSERT(kTest, persist(1, 5).is_ok());
    ::foundation::os::PathText<64> path{};
    path.append(::fixy::TextView{"middle/session_events/"}).expect("the path of the session fits its text");
    path.append_hex<16>(cipher_session_log::kSession.raw()).expect("the path of the session fits its text");
    const fs::DirectoryHandle dir = open_directory(scratch, path.c_text());
    const std::size_t first_line = read_bytes(dir, "index").size() - fs::kFramedLogHeaderBytes;
    CRUCIBLE_TEST_ASSERT(kTest, persist(6, 10).is_ok());
    Bytes index = read_bytes(dir, "index");
    index.set(fs::kFramedLogHeaderBytes + 4, std::byte{'9'});
    put_bytes(dir, "index", index.view());
    CRUCIBLE_TEST_ASSERT(kTest, persist(11, 15).is_ok());
    const LoadedSession loaded = load_session(cipher);
    CRUCIBLE_TEST_ASSERT(kTest, loaded.event_count == 10 && loaded.account.skipped_batches == 0
                                    && loaded.account.index_read == crucible::cipher::IndexRead::damaged
                                    && loaded.account.damaged_index_bytes.raw() == first_line
                                    && loaded.account.cut_index_bytes.raw() == 0
                                    && "the load gives each batch but the one of the damaged line");

    const Bytes three_lines = read_bytes(dir, "index");
    put_bytes(dir, "index",
              three_lines.view().window(0, three_lines.size() - 3).expect("the index holds its first bytes"));
    CRUCIBLE_TEST_ASSERT(kTest, persist(16, 20).is_err_and([](Cipher::PersistError const& error) {
        return error.match(
            [](Cipher::PersistRefusal refusal) { return refusal == Cipher::PersistRefusal::index_damaged; },
            [](crucible::LoadError) { return false; });
    }));
    CRUCIBLE_TEST_ASSERT(kTest, read_bytes(dir, "index").size() == three_lines.size() - 3);
    const LoadedSession after = load_session(cipher);
    CRUCIBLE_TEST_ASSERT(kTest, after.event_count == 5
                                    && after.account.index_read == crucible::cipher::IndexRead::damaged
                                    && after.account.cut_index_bytes.raw() != 0);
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
    test_a_log_past_the_ceiling_refuses_the_open(scratch);
    test_a_cut_index_line(scratch);
    test_a_full_log_takes_no_commit(scratch);
    test_the_owner_goes_on_past_a_damage(scratch);
    test_the_door_beside_an_owner(scratch);
    test_the_count_holds_a_rotten_last_record(scratch);
    test_the_damage_of_another_store(scratch);
    test_a_failed_sync_after_the_exchange(scratch);
    test_the_log_of_another_user(scratch);
    test_a_lost_group_is_told(scratch);
    test_records_that_turned_into_zeros(scratch);
    test_a_file_at_each_second_name(scratch);
    test_the_first_write_removes_left_files(scratch);
    test_the_one_write_of_an_owner_stays(scratch);
    test_no_owner_removes_the_file_of_a_live_one(scratch);
    test_a_file_system_with_no_keep(scratch);
    test_an_open_names_a_commit_of_a_set_aside_log(scratch);
    test_a_set_aside_log_beside_no_log(scratch);
    test_a_root_that_does_not_list(scratch);
    test_a_log_of_another_version(scratch);
    test_a_changed_log_refuses_the_door(scratch);
    test_a_damaged_header(scratch);
    test_a_failed_append_is_no_loss(scratch);
    test_a_damaged_index_line(scratch);
    ::fixy::check::pass(kTest, "test_cipher_cut_store: all tests passed\n");
    return 0;
}
