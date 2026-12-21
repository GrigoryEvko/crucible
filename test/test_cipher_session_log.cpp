// The persisted session logs of the Cipher: a round trip of a numbered
// session through the store and a replay, a round trip of the images of its
// values with the check of each digest, a rename that keeps each stored hash
// and the file name, and the refusal of the batch files from the disk that
// break the form of a log, the digests of its images or its format.

#include "cipher_log_text.h"
#include "cipher_root.h"
#include "cipher_session_log.h"
#include "scratch_dir.h"

#include <crucible/Cipher.h>
#include <crucible/cipher/FederationProtocol.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Protocol.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/session/Replay.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace s = ::fixy::session;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

[[nodiscard]] ::fixy::TestRunnerCtx store_ctx() {
    return ::fixy::TestRunnerCtx{::foundation::effects::testing::test()};
}

auto g_test = ::foundation::effects::testing::test();

[[nodiscard]] crucible::Cipher open_cipher_under(::fixy::TextView root, ::fixy::TextView name) {
    ::foundation::os::PathText<crucible::Cipher::MAX_ROOT_PATH_BYTES> path{};
    path.append(root).expect("the root of the test fits its path");
    path.append('/').expect("the root of the test fits its path");
    path.append(name).expect("the root of the test fits its path");
    return crucible::test::open_cipher_at(store_ctx(), g_test.alloc, path.c_text().view())
        .expect("the test opens its store");
}

// The directory of the root of cipher.
[[nodiscard]] ::fixy::fs::DirectoryHandle root_directory_of(crucible::Cipher const& cipher) {
    return ::crucible::test::open_planned_root<::fixy::fs::directory_rights>(
               store_ctx(),
               ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(cipher.root()))
                   .expect("the sanitizer passes the root of the test"))
        .expect("the root of the test opens");
}

// "session_events/<16 digits>/".
[[nodiscard]] ::foundation::os::PathText<64> session_events_path(s::SessionTagId session) {
    ::foundation::os::PathText<64> path{};
    path.append(::fixy::TextView{"session_events/"}).expect("the session path fits its text");
    path.append_hex<16>(session.raw()).expect("the session path fits its text");
    path.append('/').expect("the session path fits its text");
    return path;
}

// Makes the directory of the events of session, as the first persist of a
// session does.  A directory that is there already stays.
void make_session_directory(crucible::Cipher const& cipher, s::SessionTagId session) {
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    const auto is_made = [](::fixy::Result<::fixy::Unit, ::foundation::os::Errno> const& made) {
        return made.is_ok()
            || made.is_err_and([](::foundation::os::Errno error) { return error == ::foundation::os::Errno::eexist; });
    };
    CRUCIBLE_TEST_ASSERT(kTest, is_made(::fixy::fs::make_directory_at(store_ctx(), root.ref(), "session_events")));
    const ::foundation::os::PathText<64> path = session_events_path(session);
    CRUCIBLE_TEST_ASSERT(kTest, is_made(::fixy::fs::make_directory_at(store_ctx(), root.ref(), path.c_text())));
}

// Writes bytes as the batch file of hash in the directory of session.
void write_batch_file(crucible::Cipher const& cipher, s::SessionTagId session, crucible::ContentHash hash,
                      ::fixy::View<std::byte const> bytes) {
    ::foundation::os::PathText<64> batch = session_events_path(session);
    batch.append_hex<16>(hash.raw()).expect("the batch path fits its text");
    batch.append(::fixy::TextView{".cfed"}).expect("the batch path fits its text");
    using WriteTruncate = ::fixy::atom::fs::mode<::fixy::fs::open_mode::WriteTruncate>;
    const ::fixy::fs::DirectoryHandle root = root_directory_of(cipher);
    const ::fixy::fs::FileOf<WriteTruncate> file =
        ::fixy::fs::mint_file_at<WriteTruncate>(store_ctx(), root.ref(), batch.c_text())
            .expect("the test opens the batch file to write it")
            .consume();
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::fs::write_full(store_ctx(), file.ref(), bytes).is_ok());
}

// Appends a line to the index of the events of session.
void append_index_line(crucible::Cipher const& cipher, s::SessionTagId session, ::fixy::TextView line) {
    ::foundation::os::PathText<64> index = session_events_path(session);
    index.append(::fixy::TextView{"index"}).expect("the index path fits its text");
    crucible::test::append_framed_text(store_ctx(), root_directory_of(cipher), index.c_text(), line);
}

// The hash of a batch that the store persists.  A refusal ends the test.
[[nodiscard]] crucible::ContentHash persisted_hash(crucible::Cipher::PersistResult const& persisted) {
    return persisted.match([](crucible::ContentHash hash) { return hash; },
                           [](crucible::Cipher::PersistError const&) -> crucible::ContentHash {
                               ::fixy::fatal("the store refuses a batch that the test persists");
                           });
}

// A session recorded into a persisted log, stored, read back after a reopen
// of the store, and replayed.  The replay forms each expected event by
// number, as the recorder did, and takes each event of the restored log.
void test_persisted_log_round_trip(::fixy::TextView root) {
    s::PersistedSessionEventLog log{cipher_session_log::kSession};
    cipher_session_log::record_ticks(store_ctx(), g_test.alloc, log, 3);
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"round_trip"});
        auto ov = cipher.mint_open_view(store_ctx());
        CRUCIBLE_TEST_ASSERT(kTest, cipher.persist_session_events(store_ctx(), ov, g_test.alloc, log).is_ok());
    }
    auto reopened = open_cipher_under(root, ::fixy::TextView{"round_trip"});
    auto reopened_ov = reopened.mint_open_view(store_ctx());
    s::RestoredSessionEventLog restored{g_test.alloc, cipher_session_log::kSession};
    const crucible::Cipher::SessionEventLoad account =
        reopened.load_session_events(store_ctx(), reopened_ov, g_test.alloc, cipher_session_log::kSession, restored);
    CRUCIBLE_TEST_ASSERT(kTest, account.skipped_batches == 0 && restored.size() == log.size());

    auto replayed = s::mint_replayed_session<cipher_session_log::Ticker>(store_ctx(), s::ReplayCursor{restored},
                                                                         s::RoleTagId{1}, s::RoleTagId{2});
    for (int tick = 0; tick < 3; ++tick)
        replayed = std::move(replayed).template select<0>();
    const s::ReplayCursor<s::hashes_by_number> cursor = std::move(replayed).template select<1>().close();
    CRUCIBLE_TEST_ASSERT(kTest, cursor.is_at_end() && cursor.size() == log.size());
}

}  // namespace

// The payloads have stable names, so the hash of a name compares too.
namespace persisted_rename {

// One payload and its label, and the same two under other names in another
// namespace.  Each pair declares one number.
namespace stored {
struct[[= ::foundation::reflect::stable_number{3}]] Put {};
struct[[= ::foundation::reflect::stable_number{4}]] Block {
    std::uint64_t value = 0;
};
}  // namespace stored
namespace moved_out {
struct[[= ::foundation::reflect::stable_number{3}]] Place {};
struct[[= ::foundation::reflect::stable_number{4}]] Brick {
    std::uint64_t value = 0;
};
}  // namespace moved_out

using StoreBlock = s::Send<s::Labelled<stored::Put, stored::Block>, s::End>;
using StoreBrick = s::Send<s::Labelled<moved_out::Place, moved_out::Brick>, s::End>;

// The hash of the name moves with the rename, and the numbered hash does not.
static_assert(s::default_schema_hash<stored::Block> != s::default_schema_hash<moved_out::Brick>);
static_assert(s::numbered_schema_hash<stored::Block> == s::numbered_schema_hash<moved_out::Brick>);

template <class Payload>
inline constexpr auto write_value = [](cipher_session_log::Wire& own, Payload& value) noexcept {
    own.written = value.value;
    return true;
};

// Records one send of the payload into the log.
template <class Protocol, class Payload>
void record_send(s::PersistedSessionEventLog& log) {
    auto recorded = s::mint_recorded_session(s::mint_session<Protocol>(store_ctx(), cipher_session_log::Wire{}),
                                             s::mint_persisted_session_event_writer(g_test.alloc, log), s::RoleTagId{1},
                                             s::RoleTagId{2});
    static_cast<void>(std::move(recorded)
                          .send(cipher_session_log::write_word)
                          .send(Payload{.value = 7}, write_value<Payload>)
                          .close());
}

}  // namespace persisted_rename

namespace persisted_values {

// A reading that the session sends and receives.  Its image is its encode
// image of foundation/core/Protocol.h.
struct[[= ::foundation::reflect::stable_number{5}]][[= ::fixy::derive_protocol{}]] Reading {
    std::uint64_t value = 0;
};

inline constexpr std::size_t kReadingBytes = ::fixy::encoded_size_v<Reading>;

// Two rounds of a sent reading and a received one, and the second round alone.
using SecondRound = s::Send<Reading, s::Recv<Reading, s::End>>;
using Exchange = s::Send<Reading, s::Recv<Reading, SecondRound>>;

inline constexpr auto write_reading = [](cipher_session_log::Wire& own, Reading& reading) noexcept {
    own.written = reading.value;
    return true;
};

// The peer answers each reading with the reading plus one.
inline constexpr auto read_reading = [](cipher_session_log::Wire& own) noexcept -> ::fixy::Option<Reading> {
    return ::fixy::some(Reading{.value = own.written + 1});
};

// Records two rounds with the readings 10 and 20, so the log holds the send
// of 10, the receive of 11, the send of 20, the receive of 21 and the close:
// the steps 1 to 5, and four images.
static void record_exchange(s::PersistedSessionEventLog& log) {
    auto recorded = s::mint_recorded_session(s::mint_session<Exchange>(store_ctx(), cipher_session_log::Wire{}),
                                             s::mint_persisted_session_event_writer(g_test.alloc, log), s::RoleTagId{1},
                                             s::RoleTagId{2});
    auto [first_answer, second_round] =
        std::move(recorded).send(Reading{.value = 10}, write_reading).recv(read_reading);
    auto [second_answer, at_end] = std::move(second_round).send(Reading{.value = 20}, write_reading).recv(read_reading);
    static_cast<void>(first_answer);
    static_cast<void>(second_answer);
    static_cast<void>(std::move(at_end).close());
}

// The events of the steps first to last of the log, in one array.
[[nodiscard]] static ::fixy::HeapArray<s::SessionEvent> events_of(s::PersistedSessionEventLog const& log,
                                                                  std::size_t first, std::size_t last) {
    ::fixy::HeapArray<s::SessionEvent> events = ::fixy::mint_heap_array(
        g_test.alloc,
        ::fixy::HeapCount<s::SessionEvent>::expect_fits(
            ::fixy::strict_add(::fixy::strict_sub(last, first), std::size_t{1}), "the count of the test fits a layout"),
        *log.events().get(first - 1).expect("a step"));
    for (std::size_t step = first; step <= last; ++step)
        events.set(step - first, *log.events().get(step - 1).expect("the log holds the step"));
    return events;
}

// The first count bytes of the images of the log, in one array.
[[nodiscard]] static ::fixy::HeapArray<std::byte> image_bytes_of(s::PersistedSessionEventLog const& log,
                                                                 std::size_t count) {
    ::fixy::HeapArray<std::byte> bytes = ::fixy::mint_heap_array(
        g_test.alloc, ::fixy::HeapCount<std::byte>::expect_fits(count, "the count of the test fits a layout"),
        std::byte{0});
    std::size_t place = 0;
    for (const std::byte image_byte : log.images()) {
        if (place == count) break;
        bytes.set(place, image_byte);
        ++place;
    }
    return bytes;
}

// The bytes of a batch of the format 1: the record of each event, with no
// header and no image.
[[nodiscard]] static ::fixy::HeapArray<std::byte> format_one_batch(::fixy::View<s::SessionEvent const> events) {
    ::fixy::HeapArray<std::byte> payload =
        ::fixy::mint_heap_array(g_test.alloc,
                                ::fixy::HeapCount<std::byte>::expect_fits(events.size() * s::session_event_size,
                                                                          "the count of the test fits a layout"),
                                std::byte{0});
    std::size_t offset = 0;
    for (const s::SessionEvent& event : events) {
        const auto record = event.encode();
        for (const std::byte one : record) {
            payload.set(offset, one);
            ++offset;
        }
    }
    return payload;
}

}  // namespace persisted_values

namespace {

// Two payload types that differ only in their names and their namespaces,
// with one number, give the same stored events, the same batch hash and so
// the same file name in the store.
void test_persisted_log_rename_keeps_hashes(::fixy::TextView root) {
    s::PersistedSessionEventLog block_log{cipher_session_log::kSession};
    s::PersistedSessionEventLog brick_log{cipher_session_log::kSession};
    persisted_rename::record_send<persisted_rename::StoreBlock, persisted_rename::stored::Block>(block_log);
    persisted_rename::record_send<persisted_rename::StoreBrick, persisted_rename::moved_out::Brick>(brick_log);
    CRUCIBLE_TEST_ASSERT(kTest, block_log.size() == brick_log.size());
    for (std::size_t place = 0; place < block_log.size(); ++place) {
        const s::SessionEvent block = *block_log.events().get(place).expect("the logs hold one count of events");
        const s::SessionEvent brick = *brick_log.events().get(place).expect("the logs hold one count of events");
        const auto block_record = block.encode();
        const auto brick_record = brick.encode();
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(block_record.view(), brick_record.view()));
    }

    auto block_store = open_cipher_under(root, ::fixy::TextView{"rename_block"});
    auto brick_store = open_cipher_under(root, ::fixy::TextView{"rename_brick"});
    auto block_ov = block_store.mint_open_view(store_ctx());
    auto brick_ov = brick_store.mint_open_view(store_ctx());
    const crucible::ContentHash block_hash =
        persisted_hash(block_store.persist_session_events(store_ctx(), block_ov, g_test.alloc, block_log));
    const crucible::ContentHash brick_hash =
        persisted_hash(brick_store.persist_session_events(store_ctx(), brick_ov, g_test.alloc, brick_log));
    CRUCIBLE_TEST_ASSERT(kTest, block_hash == brick_hash && "one batch hash, so one file name in the store");
}

// Writes a batch file of the payload, with its hashes, and its index line of
// the steps first to last and count events, as a writer of the store that is
// not the Cipher does.  The bytes come from the disk for the load, so they
// are outside data.
void write_crafted_batch(crucible::Cipher const& cipher, s::SessionTagId session, ::fixy::View<std::byte const> payload,
                         std::uint64_t first, std::uint64_t last, std::size_t count) {
    make_session_directory(cipher, session);
    const crucible::ContentHash hash = crucible::Cipher::session_event_batch_hash(payload);
    ::fixy::HeapArray<std::byte> blank =
        ::fixy::mint_heap_array(g_test.alloc,
                                ::fixy::HeapCount<std::byte>::expect_fits(
                                    crucible::cipher::federation::FEDERATION_HEADER_BYTES + payload.size(),
                                    "the count of the test fits a layout"),
                                std::byte{0});
    auto [written, entry] = ::fixy::with_mut(std::move(blank), [payload](auto run) noexcept {
        return crucible::cipher::federation::serialize_federation_entry(
            std::move(run), crucible::Cipher::session_event_batch_key(payload), payload);
    });
    CRUCIBLE_TEST_ASSERT(kTest, written.is_ok());
    write_batch_file(cipher, session, hash, ::fixy::View<std::byte const>{entry.view()});
    ::fixy::FixedText<16> digits{};
    ::fixy::append_hex<16>(digits, hash.raw()).expect("sixteen digits fit the text");
    ::fixy::FixedText<96> line{};
    append_index_line(cipher, session,
                      ::fixy::format(line, "{},{},{},{}\n", first, last, count, digits.view())
                          .expect("an index line fits 96 characters"));
}

// The payload of a batch of the events with no image, in the format of the
// Cipher.
[[nodiscard]] ::fixy::HeapArray<std::byte> batch_of(::fixy::View<s::SessionEvent const> events) {
    return crucible::Cipher::encode_session_event_batch(g_test.alloc, events, ::fixy::View<std::byte const>{});
}

// The output of a load of the session of the tests from the store in a child
// process, which reports each batch that the load skips.
[[nodiscard]] ::fixy::process::ChildReport report_of_a_load(crucible::Cipher const& cipher,
                                                            crucible::Cipher::OpenView const& view) {
    const ::fixy::TestRunnerCtx child_ctx = store_ctx();
    return ::fixy::process::wait(::fixy::process::spawn_child(child_ctx,
                                                              [&cipher, &view, &child_ctx] noexcept {
                                                                  s::RestoredSessionEventLog restored{
                                                                      g_test.alloc, cipher_session_log::kSession};
                                                                  static_cast<void>(cipher.load_session_events(
                                                                      child_ctx, view, g_test.alloc,
                                                                      cipher_session_log::kSession, restored));
                                                              })
                                     .expect("the test starts a child"))
        .expect("the test waits for its child");
}

// A session that sends and receives values, recorded into a persisted log and
// stored as two batches.  A load after a reopen restores the events and the
// images, and the replay checks the digest of each sent value and decodes
// each received one.  A load from the third step restores the second round,
// and its images take the first places of the restored log.
void test_persisted_values_round_trip(::fixy::TextView root) {
    using persisted_values::Reading;
    s::PersistedSessionEventLog log{cipher_session_log::kSession};
    persisted_values::record_exchange(log);
    CRUCIBLE_TEST_ASSERT(kTest, log.size() == 5 && log.images().size() == 4 * persisted_values::kReadingBytes);
    {
        auto cipher = open_cipher_under(root, ::fixy::TextView{"values"});
        auto ov = cipher.mint_open_view(store_ctx());
        CRUCIBLE_TEST_ASSERT(kTest, cipher
                                        .persist_session_events(store_ctx(), ov, g_test.alloc, log,
                                                                crucible::Cipher::SessionEventWindow{
                                                                    .first = s::StepId{1}, .last = s::StepId{2}})
                                        .is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, cipher
                                        .persist_session_events(store_ctx(), ov, g_test.alloc, log,
                                                                crucible::Cipher::SessionEventWindow{
                                                                    .first = s::StepId{3}, .last = s::StepId{5}})
                                        .is_ok());
    }
    auto reopened = open_cipher_under(root, ::fixy::TextView{"values"});
    auto ov = reopened.mint_open_view(store_ctx());

    s::RestoredSessionEventLog whole{g_test.alloc, cipher_session_log::kSession};
    const crucible::Cipher::SessionEventLoad account =
        reopened.load_session_events(store_ctx(), ov, g_test.alloc, cipher_session_log::kSession, whole);
    CRUCIBLE_TEST_ASSERT(kTest, account.skipped_batches == 0 && whole.size() == 5);
    CRUCIBLE_TEST_ASSERT(kTest, whole.images().size() == log.images().size());
    auto replayed = s::mint_replayed_session<persisted_values::Exchange>(store_ctx(), s::ReplayCursor{whole},
                                                                         s::RoleTagId{1}, s::RoleTagId{2});
    auto [first_answer, second_round] = std::move(replayed).send(Reading{.value = 10}).recv();
    auto [second_answer, at_end] = std::move(second_round).send(Reading{.value = 20}).recv();
    const s::ReplayCursor<s::hashes_by_number> cursor = std::move(at_end).close();
    CRUCIBLE_TEST_ASSERT(kTest, first_answer.value == 11 && second_answer.value == 21 && cursor.is_at_end());

    s::RestoredSessionEventLog tail{g_test.alloc, cipher_session_log::kSession};
    static_cast<void>(
        reopened.load_session_events(store_ctx(), ov, g_test.alloc, cipher_session_log::kSession, tail, s::StepId{3}));
    CRUCIBLE_TEST_ASSERT(kTest, tail.size() == 3 && tail.images().size() == 2 * persisted_values::kReadingBytes);
    auto tail_replayed = s::mint_replayed_session<persisted_values::SecondRound>(store_ctx(), s::ReplayCursor{tail},
                                                                                 s::RoleTagId{1}, s::RoleTagId{2});
    auto [tail_answer, tail_end] = std::move(tail_replayed).send(Reading{.value = 20}).recv();
    CRUCIBLE_TEST_ASSERT(kTest, tail_answer.value == 21 && std::move(tail_end).close().is_at_end());
}

// A batch whose image of a receive holds another reading keeps the form of a
// batch, but the image does not hash to the digest of its event.  The load
// skips the batch with its report, so no replay reads the damaged value, and
// the process lives.
void test_load_refuses_a_damaged_image(::fixy::TextView root) {
    s::PersistedSessionEventLog log{cipher_session_log::kSession};
    persisted_values::record_exchange(log);
    const ::fixy::HeapArray<s::SessionEvent> first_round = persisted_values::events_of(log, 1, 2);
    ::fixy::HeapArray<std::byte> images = persisted_values::image_bytes_of(log, 2 * persisted_values::kReadingBytes);
    images.set(persisted_values::kReadingBytes, std::byte{0x5A});

    auto cipher = open_cipher_under(root, ::fixy::TextView{"damaged_image"});
    auto ov = cipher.mint_open_view(store_ctx());
    const ::fixy::HeapArray<std::byte> payload =
        crucible::Cipher::encode_session_event_batch(g_test.alloc, first_round.view(), images.view());
    write_crafted_batch(cipher, cipher_session_log::kSession, payload.view(), 1, 2, 2);

    s::RestoredSessionEventLog restored{g_test.alloc, cipher_session_log::kSession};
    const crucible::Cipher::SessionEventLoad account =
        cipher.load_session_events(store_ctx(), ov, g_test.alloc, cipher_session_log::kSession, restored);
    CRUCIBLE_TEST_ASSERT(kTest, restored.size() == 0 && account.skipped_batches == 1);
    const ::fixy::process::ChildReport report = report_of_a_load(cipher, ov);
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(
        kTest,
        ::fixy::find(report.output(), ::fixy::TextView{"an image of the session-event batch does not hash to the "
                                                       "digest that its event records"})
            .is_some());

    // The same batch with the image of the record loads whole.
    auto intact = open_cipher_under(root, ::fixy::TextView{"intact_image"});
    auto intact_ov = intact.mint_open_view(store_ctx());
    const ::fixy::HeapArray<std::byte> intact_images =
        persisted_values::image_bytes_of(log, 2 * persisted_values::kReadingBytes);
    const ::fixy::HeapArray<std::byte> intact_payload =
        crucible::Cipher::encode_session_event_batch(g_test.alloc, first_round.view(), intact_images.view());
    write_crafted_batch(intact, cipher_session_log::kSession, intact_payload.view(), 1, 2, 2);
    s::RestoredSessionEventLog whole{g_test.alloc, cipher_session_log::kSession};
    const crucible::Cipher::SessionEventLoad intact_account =
        intact.load_session_events(store_ctx(), intact_ov, g_test.alloc, cipher_session_log::kSession, whole);
    CRUCIBLE_TEST_ASSERT(kTest, whole.size() == 2 && intact_account.skipped_batches == 0);
}

// A batch of the format 1, which holds the records of its events and no
// header, and a batch whose images lack their last byte are outside data:
// the load skips each with its own refusal and keeps the process.
void test_load_refuses_an_earlier_format_and_a_short_image(::fixy::TextView root) {
    s::PersistedSessionEventLog log{cipher_session_log::kSession};
    persisted_values::record_exchange(log);
    const ::fixy::HeapArray<s::SessionEvent> first_round = persisted_values::events_of(log, 1, 2);
    const ::fixy::HeapArray<std::byte> short_images =
        persisted_values::image_bytes_of(log, 2 * persisted_values::kReadingBytes - 1);

    auto cipher = open_cipher_under(root, ::fixy::TextView{"formats"});
    auto ov = cipher.mint_open_view(store_ctx());
    const ::fixy::HeapArray<std::byte> format_one = persisted_values::format_one_batch(first_round.view());
    write_crafted_batch(cipher, cipher_session_log::kSession, format_one.view(), 1, 2, 2);
    const ::fixy::HeapArray<std::byte> short_payload =
        crucible::Cipher::encode_session_event_batch(g_test.alloc, first_round.view(), short_images.view());
    write_crafted_batch(cipher, cipher_session_log::kSession, short_payload.view(), 1, 2, 2);

    s::RestoredSessionEventLog restored{g_test.alloc, cipher_session_log::kSession};
    const crucible::Cipher::SessionEventLoad account =
        cipher.load_session_events(store_ctx(), ov, g_test.alloc, cipher_session_log::kSession, restored);
    CRUCIBLE_TEST_ASSERT(kTest, restored.size() == 0 && account.skipped_batches == 2);
    const ::fixy::process::ChildReport report = report_of_a_load(cipher, ov);
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(
        kTest, ::fixy::find(report.output(),
                            ::fixy::TextView{"the session-event batch has a format that this build does not read"})
                   .is_some());
    CRUCIBLE_TEST_ASSERT(
        kTest,
        ::fixy::find(report.output(),
                     ::fixy::TextView{"the images of the session-event batch do not fit the events that name them"})
            .is_some());
}

// A batch file of two sessions, and one with a gap in its steps, are outside
// data: the load skips each with a refusal and keeps the process.  A batch
// that a persisted log wrote loads.
void test_load_refuses_two_sessions_and_a_gap(::fixy::TextView root) {
    s::PersistedSessionEventLog own{cipher_session_log::kSession};
    s::PersistedSessionEventLog other{s::SessionTagId{0x0711}};
    cipher_session_log::record_ticks(store_ctx(), g_test.alloc, own, 10);
    cipher_session_log::record_ticks(store_ctx(), g_test.alloc, other, 10);
    const auto event_of = [](s::PersistedSessionEventLog const& log, std::uint64_t step) {
        return *log.events().get(step - 1).expect("the log holds the step");
    };

    auto cipher = open_cipher_under(root, ::fixy::TextView{"crafted"});
    auto ov = cipher.mint_open_view(store_ctx());
    CRUCIBLE_TEST_ASSERT(kTest, cipher
                                    .persist_session_events(store_ctx(), ov, g_test.alloc, own,
                                                            crucible::Cipher::SessionEventWindow{.first = s::StepId{1},
                                                                                                 .last = s::StepId{3}})
                                    .is_ok());
    const ::fixy::FixedArray<s::SessionEvent, 2> two_sessions{event_of(own, 4), event_of(other, 5)};
    const ::fixy::HeapArray<std::byte> two_sessions_batch = batch_of(two_sessions.view());
    write_crafted_batch(cipher, cipher_session_log::kSession, two_sessions_batch.view(), 4, 5, 2);
    const ::fixy::FixedArray<s::SessionEvent, 3> with_a_gap{event_of(own, 6), event_of(own, 8), event_of(own, 8)};
    const ::fixy::HeapArray<std::byte> with_a_gap_batch = batch_of(with_a_gap.view());
    write_crafted_batch(cipher, cipher_session_log::kSession, with_a_gap_batch.view(), 6, 8, 3);

    s::RestoredSessionEventLog restored{g_test.alloc, cipher_session_log::kSession};
    const crucible::Cipher::SessionEventLoad account =
        cipher.load_session_events(store_ctx(), ov, g_test.alloc, cipher_session_log::kSession, restored);
    CRUCIBLE_TEST_ASSERT(kTest, restored.size() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, account.skipped_batches == 2 && "each crafted batch is a skip, and the process lives");
}

}  // namespace

int main() {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_test_root_set(store_ctx(), ::fixy::fs::RootPlan{});
    const ::fixy::fs::TemporaryDirectory dir_owner =
        std::move(::fixy::fs::mint_temporary_directory(store_ctx(), roots.ref())
                      .expect("the test makes a temporary directory"))
            .consume();
    const ::fixy::TextView root = dir_owner.path().view();
    test_persisted_log_round_trip(root);
    test_persisted_log_rename_keeps_hashes(root);
    test_load_refuses_two_sessions_and_a_gap(root);
    test_persisted_values_round_trip(root);
    test_load_refuses_a_damaged_image(root);
    test_load_refuses_an_earlier_format_and_a_short_image(root);
    ::fixy::check::pass(kTest, "test_cipher_session_log: OK\n");
    return 0;
}
