// The persisted session logs of the Cipher: a round trip of a numbered
// session through the store and a replay, a rename that keeps each stored
// hash and the file name, and the refusal of two batch files from the disk
// that break the form of a log.

#include "cipher_log_text.h"
#include "cipher_session_log.h"

#include <crucible/Cipher.h>
#include <crucible/cipher/FederationProtocol.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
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
    return crucible::Cipher::open(store_ctx(), g_test.alloc,
                                  ::fixy::mint_tagged<::fixy::tags::source::External>(path.c_text().view()))
        .expect("the test opens its store");
}

// The directory of the root of cipher.
[[nodiscard]] ::fixy::fs::DirectoryHandle root_directory_of(crucible::Cipher const& cipher) {
    return ::fixy::fs::open_root_directory(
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
    const s::ReplayCursor<s::restored_by_number> cursor = std::move(replayed).template select<1>().close();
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

// Writes a batch file of the encoded events, with its hashes, and its index
// line, as a writer of the store that is not the Cipher does.  The bytes come
// from the disk for the load, so they are outside data.
void write_crafted_batch(crucible::Cipher const& cipher, s::SessionTagId session,
                         ::fixy::View<s::SessionEvent const> events, std::uint64_t first, std::uint64_t last) {
    constexpr std::size_t record_bytes = s::session_event_size;
    ::fixy::HeapArray<std::byte> payload =
        ::fixy::mint_heap_array(g_test.alloc, ::fixy::ElementCount{events.size() * record_bytes}, std::byte{0});
    std::size_t offset = 0;
    for (const s::SessionEvent& event : events) {
        const auto record = event.encode();
        for (const std::byte one : record) {
            payload.set(offset, one);
            ++offset;
        }
    }
    const crucible::ContentHash hash = crucible::Cipher::session_event_batch_hash(payload.view());
    ::fixy::HeapArray<std::byte> blank = ::fixy::mint_heap_array(
        g_test.alloc, ::fixy::ElementCount{crucible::cipher::federation::FEDERATION_HEADER_BYTES + payload.size()},
        std::byte{0});
    auto [written, entry] = ::fixy::with_mut(std::move(blank), [&payload](auto run) noexcept {
        return crucible::cipher::federation::serialize_federation_entry(
            std::move(run), crucible::Cipher::session_event_batch_key(payload.view()), payload.view());
    });
    CRUCIBLE_TEST_ASSERT(kTest, written.is_ok());
    write_batch_file(cipher, session, hash, ::fixy::View<std::byte const>{entry.view()});
    ::fixy::FixedText<16> digits{};
    ::fixy::append_hex<16>(digits, hash.raw()).expect("sixteen digits fit the text");
    ::fixy::FixedText<96> line{};
    append_index_line(cipher, session,
                      ::fixy::format(line, "{},{},{},{}\n", first, last, events.size(), digits.view())
                          .expect("an index line fits 96 characters"));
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
    write_crafted_batch(cipher, cipher_session_log::kSession, two_sessions.view(), 4, 5);
    const ::fixy::FixedArray<s::SessionEvent, 3> with_a_gap{event_of(own, 6), event_of(own, 8), event_of(own, 8)};
    write_crafted_batch(cipher, cipher_session_log::kSession, with_a_gap.view(), 6, 8);

    s::RestoredSessionEventLog restored{g_test.alloc, cipher_session_log::kSession};
    const crucible::Cipher::SessionEventLoad account =
        cipher.load_session_events(store_ctx(), ov, g_test.alloc, cipher_session_log::kSession, restored);
    CRUCIBLE_TEST_ASSERT(kTest, restored.size() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, account.skipped_batches == 2 && "each crafted batch is a skip, and the process lives");
}

}  // namespace

int main() {
    const ::fixy::fs::TemporaryDirectory dir_owner =
        std::move(::fixy::fs::mint_temporary_directory(store_ctx()).expect("the test makes a temporary directory"))
            .consume();
    const ::fixy::TextView root = dir_owner.path().view();
    test_persisted_log_round_trip(root);
    test_persisted_log_rename_keeps_hashes(root);
    test_load_refuses_two_sessions_and_a_gap(root);
    ::fixy::check::pass(kTest, "test_cipher_session_log: OK\n");
    return 0;
}
