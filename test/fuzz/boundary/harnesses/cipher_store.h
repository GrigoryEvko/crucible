#pragma once

// A Cipher store on disk, written by someone other than this process.  The
// input fills the files a store holds: HEAD, the head log, one object, a
// session-event index, and one session-event batch.  The batch records come
// from the input.  The harness writes the batch the way an attacker does,
// with the store's own batch hash, so the hashes are right and the loader
// reaches the record bytes.  A content hash is not a signature: anyone who
// writes the store can compute it.  When every record decodes, the same
// events also go through the store's own writer.
//
// What the loader returns must be what the store's types claim.  A region
// loaded by its hash has that hash and passes every region claim, and each
// loaded session event is a record that the event decoder accepts.
//
// The open loads HEAD and the head log.  After the loads, the harness commits
// at the last step of the log.  The load takes no step and no order above its
// ceiling, so the commit gives no step error, and the order ends only at a
// line whose order is MAX_COMMIT_ORDER.  A commit that passes is the head of a
// reopen, because the store loads each line that it writes.
//
// The head log and the index of a session are framed logs of fixy/os/Fs.h.
// The input writes each line of a chunk as one frame through the doors of the
// framed log, and it can also put raw bytes after the frames or in place of
// the whole log, as an attacker or a crash leaves them.  A log of raw bytes
// can be a file of another form or version, or hold a damaged frame with data
// after it, and the open then refuses the store with log_not_framed,
// log_of_another_version or log_damaged.
// That refusal is a correct outcome.  A log of frames and of a torn last
// frame always opens.

#include "../../../cipher_root.h"
#include "../../../cipher_session_log.h"
#include "../harness.h"
#include "region.h"

#include <crucible/Cipher.h>
#include <crucible/MerkleDag.h>
#include <crucible/cipher/FederationProtocol.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Path.h>
#include <fixy/session/EventLog.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::fuzz::boundary {

namespace cipher_store_detail {

// A path under the scratch directory, or an absolute path.
using StorePath = ::foundation::os::PathText<::fixy::kPathBytes>;

// The sixteen hexadecimal digits of a hash, as the store names it.
using HexName = ::foundation::os::PathText<16>;

[[nodiscard]] inline HexName hex16(std::uint64_t value) noexcept {
    HexName hex{};
    hex.append_hex<16>(value).expect("sixteen digits fit the name");
    return hex;
}

// The path of the object of a hash under the store: objects/, the first two
// digits, a slash, and the other fourteen digits.
[[nodiscard]] inline StorePath object_path(std::uint64_t hash) noexcept {
    HexName const hex = hex16(hash);
    ::fixy::TextView const digits = hex.c_text().view();
    StorePath path{};
    path.append(::fixy::TextView{"store/objects/"}).expect("the object path fits");
    path.append(digits.window(0, 2).expect("a name holds two digits")).expect("the object path fits");
    path.append('/').expect("the object path fits");
    path.append(digits.window(2, 14).expect("a name holds sixteen digits")).expect("the object path fits");
    return path;
}

// Appends text to the file at path under the scratch directory through the
// append door of the store, which makes the file when it is missing.  A failed
// append leaves the file as the failure left it, as a failed write of an
// attacker does.
template <class Bytes>
inline void append_store_file(::fixy::CText path, Bytes const& bytes) noexcept {
    ::fixy::fs::mint_durable_log_at(kHarnessCtx, scratch_dir().ref(), path)
        .and_then([&bytes](::fixy::fs::DurableLog log) noexcept {
            return ::fixy::fs::append(kHarnessCtx, std::move(log), bytes);
        })
        .match([](::fixy::fs::DurableLog log) noexcept { ::fixy::fs::close_log(kHarnessCtx, std::move(log)); },
               [](::fixy::fs::DurableFault) noexcept {});
}

// The most lines of a chunk that the harness writes as frames.  Each frame
// takes one append and one sync, so the bound keeps a run short.
inline constexpr std::size_t kFramedLines = 64;

// Appends text as one frame to the framed log at path under the scratch
// directory, and makes the file when it is missing.  An empty text, a text
// past the limit of a payload, and a refused append write nothing more.
inline void append_store_frame(::fixy::CText path, ::fixy::TextView text) noexcept {
    if (text.size() == 0 || text.size() > ::fixy::fs::kMaxFramePayload) return;
    ::fixy::fs::mint_framed_log_at(kHarnessCtx, scratch_dir().ref(), path)
        .and_then([text](::fixy::fs::FramedLog log) noexcept {
            return ::fixy::fs::append_frame(kHarnessCtx, std::move(log), text);
        })
        .match([](::fixy::fs::FramedLog log) noexcept { ::fixy::fs::close_framed_log(kHarnessCtx, std::move(log)); },
               [](::fixy::fs::DurableFault) noexcept {});
}

// Appends each line of text, the characters before a newline, as one frame
// to the framed log at path, at most kFramedLines of them, and gives the
// characters after the last line that it wrote.
[[nodiscard]] inline ::fixy::TextView append_store_lines(::fixy::CText path, ::fixy::TextView text) noexcept {
    ::fixy::TextView rest = text;
    for (std::size_t written = 0; written < kFramedLines; ++written) {
        const ::fixy::Option<std::size_t> newline = ::fixy::find(rest, '\n');
        if (newline.is_none()) break;
        const std::size_t end = ::fixy::Option<std::size_t>{newline}.value_or(0);
        append_store_frame(path, rest.window(0, end).expect("the line is inside the text"));
        rest = rest.window(end + 1, rest.size() - end - 1).expect("the rest is inside the text");
    }
    return rest;
}

// Appends a torn frame to the framed log at path: a length word one above the
// count of the characters of tail, and the characters.  The file then ends
// inside the frame, as a crash in the middle of an append leaves it.  The mint
// of the log writes the header of a new file first.
inline void append_torn_frame(::fixy::CText path, ::fixy::TextView tail) noexcept {
    if (tail.size() == 0 || tail.size() >= ::fixy::fs::kMaxFramePayload) return;
    ::fixy::fs::mint_framed_log_at(kHarnessCtx, scratch_dir().ref(), path)
        .match([](::fixy::fs::FramedLog log) noexcept { ::fixy::fs::close_framed_log(kHarnessCtx, std::move(log)); },
               [](::fixy::fs::DurableFault) noexcept {});
    const ::fixy::FixedArray<std::byte, 4> length_word =
        ::fixy::build_fixed_array<std::byte, 4>([count = tail.size() + 1](auto run) noexcept {
            auto cursor = run.begin();
            for (std::size_t index = 0; index < 4; ++index) {
                *cursor = ::fixy::bit_cast<std::byte>(::fixy::wrapping_narrow<std::uint8_t>(count >> (8U * index)));
                ++cursor;
            }
        });
    append_store_file(path, ::fixy::View<std::byte const>{length_word.view()});
    append_store_file(path, tail);
}

// How the input writes the head log: each line as a frame and the rest as a
// torn frame, each line as a frame and the rest as raw bytes, or the whole
// chunk as the raw bytes of the file.
enum class LogForm : std::uint8_t {
    frames_and_torn_tail,
    frames_and_raw_tail,
    raw_file,
};

// True when reason is a refusal that a log of raw bytes can give: a file of
// another form or another version, a damaged frame with data after it, or a read
// that fails.
[[nodiscard]] inline bool is_refusal_of_raw_log(Cipher::OpenError reason) noexcept {
    return reason == Cipher::OpenError::log_not_framed || reason == Cipher::OpenError::log_of_another_version
        || reason == Cipher::OpenError::log_damaged || reason == Cipher::OpenError::log_unreadable;
}

// Byte offsets of the step and the session in a 72-byte event record.
inline constexpr std::size_t kRecordStepOffset = 0;
inline constexpr std::size_t kRecordSessionOffset = 8;

}  // namespace cipher_store_detail

inline void run_cipher_store(::fixy::View<std::byte const> bytes) noexcept {
    namespace detail = cipher_store_detail;
    using SessionEvent = Cipher::SessionEvent;

    empty_scratch_dir();

    InputCursor cursor{bytes};
    // The next chunk of the input: a count of two bytes, then that many bytes.
    auto const take_chunk = [&cursor]() noexcept {
        std::uint16_t const count = cursor.take<std::uint16_t>();
        return cursor.take_bytes(count);
    };
    static_cast<void>(write_scratch_file("store/HEAD", take_chunk()));
    const std::uint8_t log_form_byte = cursor.take<std::uint8_t>() % 3;
    const detail::LogForm log_form =
        ::fixy::enum_from<detail::LogForm>(log_form_byte).expect("each number below three names a form");
    const ::fixy::View<std::byte const> log_bytes = take_chunk();
    const ::fixy::HeapText log_text = text_of(log_bytes);
    make_scratch_directory("store");
    if (log_form == detail::LogForm::raw_file) {
        static_cast<void>(write_scratch_file("store/log", log_bytes));
    } else {
        const ::fixy::TextView tail = detail::append_store_lines("store/log", log_text.view());
        if (log_form == detail::LogForm::frames_and_torn_tail) {
            detail::append_torn_frame("store/log", tail);
        } else {
            detail::append_store_file("store/log", tail);
        }
    }
    const auto object_hash = cursor.take<std::uint64_t>();
    detail::StorePath const object = detail::object_path(object_hash);
    static_cast<void>(write_scratch_file(object.c_text(), take_chunk()));

    // Each record is the input's bytes with this batch's session and its
    // own step written in, so the batch is one session whose steps run on
    // by one.
    const auto session_raw = cursor.take<std::uint64_t>();
    const auto first_step = cursor.take<std::uint32_t>();
    const std::size_t event_count = cursor.take<std::uint8_t>() % 9;
    ::fixy::HeapArray<std::byte> records =
        ::fixy::mint_heap_array(test_alloc(),
                                ::fixy::HeapCount<std::byte>::expect_fits(event_count * sizeof(SessionEvent),
                                                                          "the count of the test fits a layout"),
                                std::byte{0});
    const ::fixy::View<std::byte const> event_bytes = cursor.take_bytes(event_count * sizeof(SessionEvent));
    records = ::fixy::with_mut(std::move(records), [event_bytes, event_count, first_step,
                                                    session_raw](auto run) noexcept {
        InputCursor events{event_bytes};
        for (std::size_t i = 0; i < event_count; ++i) {
            const ::fixy::View<std::byte const> input = events.take_bytes(sizeof(SessionEvent));
            const std::uint64_t step = std::uint64_t{first_step} + i;
            run = ::fixy::reborrow(std::move(run), [input, step, session_raw, i](auto lent) noexcept {
                auto record = ::fixy::take_window<sizeof(SessionEvent)>(std::move(lent), i * sizeof(SessionEvent))
                                  .expect("the batch holds each record");
                record = ::fixy::reborrow(std::move(record), [input](auto part) noexcept {
                    ::fixy::copy(
                        ::fixy::take_window(std::move(part), 0, input.size()).expect("an input holds at most a record"),
                        input)
                        .expect("the window holds the count of the input");
                });
                record = ::fixy::reborrow(std::move(record), [step](auto part) noexcept {
                    ::fixy::copy(::fixy::take_window<sizeof(step)>(std::move(part), detail::kRecordStepOffset)
                                     .expect("the record holds a step"),
                                 ::fixy::bytes(step));
                });
                ::fixy::copy(::fixy::take_window<sizeof(session_raw)>(std::move(record), detail::kRecordSessionOffset)
                                 .expect("the record holds a session"),
                             ::fixy::bytes(session_raw));
            });
        }
    });
    const ::fixy::View<std::byte const> extra_index_lines = take_chunk();

    // The root of the store is the absolute path of the store directory.
    detail::StorePath root{};
    if (root.append(scratch_dir().path().c_text()).is_err() || root.append(::fixy::TextView{"/store"}).is_err()) {
        return;
    }
    CipherOpenResult opened = ::crucible::test::open_cipher_at(kHarnessCtx, test_alloc(), root.c_text().view());
    if (opened.is_err()) {
        // Frames and a torn last frame always open.  Raw bytes can refuse the
        // store, and the refusal names the log.
        CRUCIBLE_FUZZ_CLAIM("cipher_store", log_form != detail::LogForm::frames_and_torn_tail);
        // Only log_damaged gives a damage.
        CRUCIBLE_FUZZ_CLAIM("cipher_store", opened.is_err_and([](Cipher::OpenRefusal const& refusal) noexcept {
            return detail::is_refusal_of_raw_log(refusal.reason())
                && refusal.damaged_log().is_some() == (refusal.reason() == Cipher::OpenError::log_damaged);
        }));
        return;
    }
    auto cipher = std::move(opened).expect("the harness opens its store");
    const auto view = cipher.mint_open_view(kHarnessCtx);
    // The log is the record of the commits, so a log with a commit gives the
    // head: the hash of its last commit, which is not zero.
    cipher.last_committed_step().match(
        [&cipher, &view](::fixy::session::StepId last) noexcept {
            CRUCIBLE_FUZZ_CLAIM("cipher_store", !cipher.empty() && cipher.head() == cipher.hash_at_step(view, last));
        },
        [] noexcept {});

    detail::StorePath session_dir{};
    const detail::HexName session_name = detail::hex16(session_raw);
    session_dir.append(::fixy::TextView{"store/session_events/"}).expect("the session path fits");
    session_dir.append(session_name.c_text()).expect("the session path fits");
    make_scratch_directory(session_dir.c_text());
    detail::StorePath index = session_dir;
    index.append(::fixy::TextView{"/index"}).expect("the index path fits");
    if (event_count > 0) {
        // The batch file and its index line, as an attacker writes them.  The
        // payload is the header of a batch with no image, then the records,
        // so the load reaches the decoder of each record.  A record that
        // names an image gives a batch whose images do not fit its events.
        const ::fixy::HeapArray<std::byte> header = Cipher::encode_session_event_batch(
            test_alloc(), ::fixy::View<SessionEvent const>{}, ::fixy::View<std::byte const>{});
        ::fixy::HeapArray<std::byte> payload = ::fixy::mint_heap_array(
            test_alloc(),
            ::fixy::HeapCount<std::byte>::expect_fits(::fixy::strict_add(header.size(), records.size()),
                                                      "the count of the test fits a layout"),
            std::byte{0});
        std::size_t payload_place = 0;
        for (const std::byte header_byte : header.view()) {
            payload.set(payload_place, header_byte);
            ++payload_place;
        }
        for (const std::byte record_byte : records.view()) {
            payload.set(payload_place, record_byte);
            ++payload_place;
        }
        const ContentHash batch_hash = Cipher::session_event_batch_hash(payload.view());
        ::fixy::HeapArray<std::byte> blank =
            ::fixy::mint_heap_array(test_alloc(),
                                    ::fixy::HeapCount<std::byte>::expect_fits(
                                        ::fixy::strict_add(cipher::federation::FEDERATION_HEADER_BYTES, payload.size()),
                                        "the count of the test fits a layout"),
                                    std::byte{0});
        auto [written, entry] = ::fixy::with_mut(std::move(blank), [&payload](auto run) noexcept {
            return cipher::federation::serialize_federation_entry(
                std::move(run), Cipher::session_event_batch_key(payload.view()), payload.view());
        });
        if (written.is_ok()) {
            const detail::HexName batch_name = detail::hex16(batch_hash.raw());
            detail::StorePath batch = session_dir;
            batch.append('/').expect("the batch path fits");
            batch.append(batch_name.c_text()).expect("the batch path fits");
            batch.append(::fixy::TextView{".cfed"}).expect("the batch path fits");
            static_cast<void>(write_scratch_file(batch.c_text(), ::fixy::View<std::byte const>{entry.view()}));
            // The line holds no zero byte, so a path text holds it.
            ::foundation::os::PathText<128> line{};
            bool const is_line = line.append_decimal(first_step).is_ok() && line.append(',').is_ok()
                              && line.append_decimal(std::uint64_t{first_step} + event_count - 1).is_ok()
                              && line.append(',').is_ok() && line.append_decimal(event_count).is_ok()
                              && line.append(',').is_ok() && line.append(batch_name.c_text()).is_ok();
            CRUCIBLE_FATAL_INVARIANT(is_line);
            detail::append_store_frame(index.c_text(), line.c_text().view());
        }

        // The store's own writer takes only a persisted log, which a recorder
        // that hashes by number writes.  The bytes choose the count of the
        // ticks of the session, so the batch has from 1 to 64 events.
        ::fixy::session::PersistedSessionEventLog log{::fixy::session::SessionTagId{session_raw}};
        cipher_session_log::record_ticks(kHarnessCtx, test_alloc(), log, (records.size() % 64) + 1);
        (void)cipher.persist_session_events(kHarnessCtx, view, test_alloc(), log);
    }
    // Lines an attacker appends to the index after the writer ran: frames when
    // the first byte of the chunk is even, and raw bytes when it is odd.  A
    // raw tail can damage the index, and the load then refuses it.
    const bool is_raw_index_tail = extra_index_lines.get(0).is_some_and(
        [](auto const& first) noexcept { return (::fixy::bit_cast<std::uint8_t>(*first) & 1U) != 0; });
    if (is_raw_index_tail) {
        detail::append_store_file(index.c_text(), extra_index_lines);
    } else {
        const ::fixy::HeapText extra_text = text_of(extra_index_lines);
        static_cast<void>(detail::append_store_lines(index.c_text(), extra_text.view()));
    }

    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(kRegionArenaBlock);
    if (object_hash != 0) {
        const auto loaded =
            cipher.load_content_addressed(kHarnessCtx, view, test_alloc(), ContentHash{object_hash}, arena);
        loaded.match(
            [object_hash](auto const& payload) {
                const DagRef<RegionNode> region = payload.get();
                CRUCIBLE_FUZZ_CLAIM("cipher_store", region->content_hash == ContentHash{object_hash});
                claim_region_trusted(as_harness("cipher_store"), *region);
            },
            [](LoadError) {});
    }

    // The steps of a gapless session have no hole, and each gap of a partial one lies
    // before a step of its log.
    const auto claim_events = [session_raw](::fixy::session::RestoredSessionEventLog const& restored, bool is_gapless) {
        std::uint64_t before = 0;
        for (const SessionEvent& event : restored.events()) {
            CRUCIBLE_FUZZ_CLAIM("cipher_store", names_enumerator(event.op()));
            CRUCIBLE_FUZZ_CLAIM("cipher_store", event.session().raw() == session_raw);
            CRUCIBLE_FUZZ_CLAIM("cipher_store", event.step_id().raw() > before);
            CRUCIBLE_FUZZ_CLAIM("cipher_store", !is_gapless || event.step_id().raw() == before + 1);
            before = event.step_id().raw();
            auto const record = event.encode();
            CRUCIBLE_FUZZ_CLAIM("cipher_store",
                                ::fixy::session::decode_session_log(test_alloc(), record.view()).is_ok());
        }
        return before;
    };
    const cipher::SessionLoad loaded_session =
        cipher.load_session_events(kHarnessCtx, view, test_alloc(), ::fixy::session::SessionTagId{session_raw});
    loaded_session.match(
        [&claim_events](cipher::GaplessSession const& session) {
            static_cast<void>(claim_events(session.log(), true));
        },
        [&claim_events](cipher::PartialSession const& session) {
            const std::uint64_t last = claim_events(session.log_with_gaps(), false);
            for (cipher::StepRange const& gap : session.gaps()) {
                CRUCIBLE_FUZZ_CLAIM("cipher_store", gap.first.raw() <= gap.last.raw() && gap.last.raw() < last);
            }
        });

    // A commit at the last step of the log, or at step zero when the log
    // holds no commit.
    const ::fixy::session::StepId step = cipher.last_committed_step().match(
        [](::fixy::session::StepId last) noexcept { return last; }, [] noexcept { return ::fixy::session::StepId{0}; });
    constexpr ContentHash kCommitted{0x5eed5eed5eed5eedULL};
    const Cipher::CommitResult committed =
        cipher.record_event(kHarnessCtx, view, cipher.mint_test_stored_object(kHarnessCtx, kCommitted), step);
    const auto is_error = [&committed](Cipher::CommitError error) noexcept {
        return committed.is_err_and([error](Cipher::CommitError const& given) noexcept { return given == error; });
    };
    CRUCIBLE_FUZZ_CLAIM("cipher_store", !is_error(Cipher::CommitError::step_order));
    CRUCIBLE_FUZZ_CLAIM("cipher_store", !is_error(Cipher::CommitError::step_above_limit));
    // A line whose order is the ceiling holds its decimal digits, so a log
    // with no such digits leaves the commit a place.
    ::fixy::FixedText<20> ceiling_digits{};
    const ::fixy::TextView ceiling = ::fixy::format(ceiling_digits, "{}", Cipher::MAX_COMMIT_ORDER)
                                         .expect("twenty digits hold the ceiling of the order");
    CRUCIBLE_FUZZ_CLAIM("cipher_store", !is_error(Cipher::CommitError::order_exhausted)
                                            || ::fixy::find(log_text.view(), ceiling).is_some());
    if (committed.is_ok()) {
        // A root holds one open store, so the store ends before the reopen.
        { const Cipher ended = std::move(cipher); }
        const Cipher reopened = ::crucible::test::open_cipher_at(kHarnessCtx, test_alloc(), root.c_text().view())
                                    .expect("the harness opens its store again");
        CRUCIBLE_FUZZ_CLAIM("cipher_store", reopened.head() == kCommitted);
        CRUCIBLE_FUZZ_CLAIM("cipher_store", reopened.last_committed_step().is_some_and(
                                                [step](::fixy::session::StepId last) { return last == step; }));
    }
}

// The seeds of the store.  Each seed holds a store with one region object, a
// head that names it, a one-line head log, and a batch of two session events.
// A regression seed changes one part of it.
enum class CipherSeed : std::uint8_t {
    // The sound store.
    sound,
    // A stored batch whose record names no operation.
    unnamed_op,
    // A stored batch whose last pad byte is not zero.
    nonzero_pad,
    // A sound region stored under the name of another hash.
    foreign_name,
    // A head log whose steps go back.
    backward_log,
    // A head log with a line whose order is above MAX_COMMIT_ORDER, and a
    // sound line after it.
    order_above_ceiling,
    // A head log with no line, so the open reads the head from HEAD.
    head_only,
    // A head log whose last line has the hash zero.
    zero_hash,
};

// Byte offsets in a 72-byte event record.
inline constexpr std::size_t kRecordOpOffset = 64;
inline constexpr std::size_t kRecordLastPadOffset = 71;

// The seed of one kind.  A patch writes one byte of the first event record, so
// a regression seed can hold a record that no session step wrote.
[[nodiscard]] inline SeedBytes cipher_store_seed(CipherSeed kind) noexcept {
    namespace detail = cipher_store_detail;
    constexpr auto kCloseOp = static_cast<std::uint8_t>(::fixy::session::SessionOp::Close);
    std::size_t patch_offset = kRecordOpOffset;
    std::byte patch_byte{kCloseOp};
    std::uint64_t object_name_xor = 0;
    ::fixy::TextView log_tail{};
    bool has_log_line = true;
    switch (kind) {
        case CipherSeed::sound:
            break;
        case CipherSeed::unnamed_op:
            patch_byte = std::byte{0x7F};
            break;
        case CipherSeed::nonzero_pad:
            patch_offset = kRecordLastPadOffset;
            patch_byte = std::byte{0x01};
            break;
        case CipherSeed::foreign_name:
            object_name_xor = 0x1;
            break;
        case CipherSeed::backward_log:
            log_tail = ::fixy::TextView{"0,1,2\n"};
            break;
        case CipherSeed::order_above_ceiling:
            log_tail = ::fixy::TextView{"2,00000000000000bb,18446744073709551615\n3,00000000000000cc,3\n"};
            break;
        case CipherSeed::head_only:
            has_log_line = false;
            break;
        case CipherSeed::zero_hash:
            log_tail = ::fixy::TextView{"2,0000000000000000,2\n"};
            break;
        default:
            ::fixy::unreachable();
    }

    ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(kRegionArenaBlock);
    const DagRef<RegionNode> region = build_seed_region(dag_arena, SeedPlan::two_slots);
    const SeedBytes image = region_image(*region);
    const std::uint64_t hash = region->content_hash.raw();
    const detail::HexName hex = detail::hex16(hash);

    SeedWriter seed{};
    const auto chunk = [&seed](::fixy::View<std::byte const> part) noexcept {
        seed.append_raw(static_cast<std::uint16_t>(part.size()));
        seed.append_bytes(part);
    };
    SeedWriter head{};
    head.append_text(hex.c_text().view());
    head.append_text("\n");
    SeedWriter log{};
    if (has_log_line) {
        log.append_text("1,");
        log.append_text(hex.c_text().view());
        log.append_text(",1\n");
    }
    log.append_text(log_tail);
    const SeedBytes head_bytes = head.finish();
    const SeedBytes log_bytes = log.finish();
    chunk(::fixy::View<std::byte const>{head_bytes.view()});
    seed.append_raw(static_cast<std::uint8_t>(cipher_store_detail::LogForm::frames_and_torn_tail));
    chunk(::fixy::View<std::byte const>{log_bytes.view()});
    seed.append_raw(hash ^ object_name_xor);
    chunk(::fixy::View<std::byte const>{image.view()});
    seed.append_raw(std::uint64_t{0x5e55});
    seed.append_raw(std::uint32_t{1});
    seed.append_raw(std::uint8_t{2});
    const std::size_t first_record = seed.size();
    for (std::uint64_t role = 1; role <= 2; ++role) {
        const auto record =
            ::fixy::session::SessionEvent::close(::fixy::session::RoleTagId{role}, ::fixy::session::RoleTagId{role + 1})
                .encode();
        seed.append_bytes(::fixy::bytes(record));
    }
    chunk(::fixy::View<std::byte const>{});
    SeedBytes bytes = seed.finish();
    bytes.set(first_record + patch_offset, patch_byte);
    return bytes;
}

[[nodiscard]] inline SeedList seeds_cipher_store() noexcept {
    SeedList seeds = empty_seed_list();
    add_seed(seeds, cipher_store_seed(CipherSeed::sound));
    // Regressions: a stored batch whose record names no operation, and
    // one whose pad byte is not zero.  The loader returned both as
    // events.
    add_seed(seeds, cipher_store_seed(CipherSeed::unnamed_op));
    add_seed(seeds, cipher_store_seed(CipherSeed::nonzero_pad));
    // Regression: a sound region stored under the name of another
    // hash.  The loader returned it for a lookup of that other hash.
    add_seed(seeds, cipher_store_seed(CipherSeed::foreign_name));
    // Regression: a head log whose steps go back.  The log append
    // aborted on its order contract when the store opened.
    add_seed(seeds, cipher_store_seed(CipherSeed::backward_log));
    // Regression: a head log line whose order is 2^64 - 1.  The load took
    // it, skipped each later line, and each later commit found no place.
    add_seed(seeds, cipher_store_seed(CipherSeed::order_above_ceiling));
    // A store whose head log holds no line, so the open parses HEAD.
    add_seed(seeds, cipher_store_seed(CipherSeed::head_only));
    // Regression: a head log whose last line has the hash zero.  The load
    // took it as a commit with no head, and the open took the head from
    // HEAD.
    add_seed(seeds, cipher_store_seed(CipherSeed::zero_hash));
    return seeds;
}

}  // namespace crucible::fuzz::boundary
