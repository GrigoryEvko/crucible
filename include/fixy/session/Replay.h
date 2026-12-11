#pragma once

// Replay: one decorator that drives a session handle from a SessionEventLog
// (fixy/session/EventLog.h) and checks each step against the log.
//
// A recorder of fixy/session/Recording.h writes each step of a session to a
// log, with the digest of each payload and its image.  mint_replayed_session
// opens a handle of the same protocol over a ReplayCursor of that log, and
// each step of the replayed handle reads the next event of the log:
//
//   send      checks a Send with the roles, the schema hash and the digest of
//             the sent value, and its image reference.  No value leaves the
//             process.
//   recv      checks a Recv with the roles and the schema hash, decodes its
//             image, checks the digest of the decoded value, and gives that
//             value.
//   select    checks a Select of the branch, and the active checkpoint event
//             of a Commit, Roll or Abort branch.
//   branch    reads an Offer, takes the branch that it names
//             (replayed_branch of fixy/session/Recording.h), and checks the
//             passive checkpoint event of that branch.
//   close     checks a Close, and gives the cursor back.
//
// The cursor reads each image in the order of the log, and an event names its
// image by its place and its count of bytes (ImageRef).  A replay reads the
// image through one window when the image lies in one segment of the image
// list, and copies the runs of the segments only when the image crosses an
// edge.
//
// Divergence.  A step that finds another event than the one it does, or an
// image that does not fit its event, diverges.  The check gives a Divergence
// value, and the step ends the process with a text that names the place of
// the event in the log, the kind of divergence and the two kinds of step.  So
// a replay never gives a value that the log does not hold.
//
// What a replay refuses at compile time:
//   * a send or a receive of a payload with no image, such as a Box or a
//     permission (Replay_Payload_Has_No_Image)
//   * a hand-off of a delegated session (Replay_Hand_Off)
//   * an inner handle other than a plain handle over a ReplayCursor, such as
//     a crash-watched handle (Replay_Inner_Handle): a replay does not
//     reproduce a crash
//
// Thread: a replayed handle is linear, and its cursor lives in it.  The log
// must outlive the cursor.  The cursor reads the prefix of the log at its
// build, so an append after the build takes no part in the replay.

#include <fixy/session/Entry.h>
#include <fixy/session/EventLog.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Recording.h>

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Array.h>
#include <foundation/core/Protocol.h>
#include <foundation/core/Record.h>
#include <foundation/core/Report.h>
#include <foundation/core/Scalar.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The row-hash identity of a replayed handle, declared and never defined.
// foundation/diag/RowHash.h folds it with the inner handle.
namespace fixy::row_discipline {
struct replayed;
}  // namespace fixy::row_discipline

namespace fixy::session {

template <typename H>
class Replayed;
class ReplayDoor;

// ── The cursor of a replay ──────────────────────────────────────────

namespace detail::replay {

// The state of a cursor, which the hashing of its log does not change: the
// prefix of the events and of the images of one log, the place of the next
// event and of the next image, and the two roles of the replayed endpoint.
struct cursor_state {
    SessionEventLog::events_type events_;
    SessionEventLog::images_type images_;
    std::size_t next_event_ = 0;
    std::uint64_t next_image_ = 0;
    std::size_t image_offset_ = 0;
    RoleTagId self_{no_role};
    RoleTagId peer_{no_role};
};

}  // namespace detail::replay

// The Resource of a replayed handle.  It is built from a log that outlives
// it, and the mint of the replay gives it the two roles.  Hashing is the
// hashing of the recorder of the log (fixy/session/Recording.h): a log in
// the memory of the process hashes by name, and a persisted log and a log
// that the Cipher gives back hash by number.  The replay forms each expected
// event under the same hashing, so a replay of a stored log reads numbered
// hashes only.
template <RecorderHashing Hashing = hashes_by_name>
class ReplayCursor final : detail::replay::cursor_state {
    [[no_unique_address]] MoveOnlyResource one_holder_{};

    friend class ReplayDoor;

public:
    using hashing = Hashing;

    // The cursor reads a log in the memory of its process.
    static constexpr SessionReach session_reach = SessionReach::Local;

    // The cursor at the first event of the log.  It reads the events and the
    // images that the writer published before this call.
    explicit ReplayCursor(SessionEventLog const& log) noexcept
        requires std::is_same_v<Hashing, hashes_by_name>
        : cursor_state{log.events(), log.images()} {}
    explicit ReplayCursor(PersistedSessionEventLog const& log) noexcept
        requires std::is_same_v<Hashing, hashes_by_number>
        : cursor_state{log.events(), log.images()} {}
    explicit ReplayCursor(RestoredSessionEventLog const& log) noexcept
        requires std::is_same_v<Hashing, restored_by_number>
        : cursor_state{log.events(), log.images()} {}
    ReplayCursor(SessionEventLog const&&) = delete(
        "[Replay_Log_Temporary] the log is a temporary.  The cursor reads the events of the log in place, so the log "
        "must outlive the replay");
    ReplayCursor(PersistedSessionEventLog const&&) = delete(
        "[Replay_Log_Temporary] the log is a temporary.  The cursor reads the events of the log in place, so the log "
        "must outlive the replay");
    ReplayCursor(RestoredSessionEventLog const&&) = delete(
        "[Replay_Log_Temporary] the log is a temporary.  The cursor reads the events of the log in place, so the log "
        "must outlive the replay");

    // The count of the events that the replay took.
    [[nodiscard]] std::size_t size() const noexcept { return next_event_; }
    // True when the replay took each event of the prefix that it read.
    [[nodiscard]] bool is_at_end() const noexcept { return next_event_ == events_.size(); }
};

ReplayCursor(SessionEventLog const&) -> ReplayCursor<hashes_by_name>;
ReplayCursor(PersistedSessionEventLog const&) -> ReplayCursor<hashes_by_number>;
ReplayCursor(RestoredSessionEventLog const&) -> ReplayCursor<restored_by_number>;

// True when the replay reads a log that holds the images of its payloads: a
// log of the process and a persisted log do, and a log that the Cipher gives
// back does not.
template <typename Cursor>
inline constexpr bool replays_images_v = !std::is_same_v<typename Cursor::hashing, restored_by_number>;

// True when the type is a ReplayCursor of either hashing.
template <typename T>
inline constexpr bool is_replay_cursor_v = false;
template <typename Hashing>
inline constexpr bool is_replay_cursor_v<ReplayCursor<Hashing>> = true;

namespace detail::replay {

// The kind of a divergence of a replay from its log.
enum class DivergenceKind : std::uint8_t {
    LogEnded = 1,
    OtherKind = 2,
    OtherRoles = 3,
    OtherSchema = 4,
    OtherPayload = 5,
    OtherLanes = 6,
    OtherBranch = 7,
    NoImage = 8,
    ImageOutOfOrder = 9,
    ImageLength = 10,
    ImageOutOfLog = 11,
    ImageUndecodable = 12,
    ImageDigest = 13,
};

// The divergence of one step: the place of the event in the log, the kind of
// the divergence, the kind of step that the replay did and the kind that the
// log holds.  A log that ended holds no kind, and the found kind is then the
// expected kind.
struct Divergence {
    std::uint64_t position = 0;
    DivergenceKind kind = DivergenceKind::LogEnded;
    SessionOp expected = SessionOp::Send;
    SessionOp found = SessionOp::Send;
    ::foundation::core::FixedArray<std::uint8_t, 5> padding{};
};

// The result of a check: no value when the step fits its event.
using Checked = ::foundation::core::Option<Divergence>;

[[nodiscard]] constexpr ::foundation::core::TextView divergence_text(DivergenceKind kind) noexcept {
    switch (kind) {
        case DivergenceKind::LogEnded:
            return ::foundation::core::TextView{"the log holds no more event"};
        case DivergenceKind::OtherKind:
            return ::foundation::core::TextView{"the log holds another kind of step"};
        case DivergenceKind::OtherRoles:
            return ::foundation::core::TextView{"the event names other roles"};
        case DivergenceKind::OtherSchema:
            return ::foundation::core::TextView{"the event names another payload type"};
        case DivergenceKind::OtherPayload:
            return ::foundation::core::TextView{"the digest of the payload differs from the digest in the log"};
        case DivergenceKind::OtherLanes:
            return ::foundation::core::TextView{"the event records another fate, branch, label word or checkpoint"};
        case DivergenceKind::OtherBranch:
            return ::foundation::core::TextView{"the event names no branch of the choice"};
        case DivergenceKind::NoImage:
            return ::foundation::core::TextView{"the event holds no image of its payload"};
        case DivergenceKind::ImageOutOfOrder:
            return ::foundation::core::TextView{"the event names an image out of the order of the log"};
        case DivergenceKind::ImageLength:
            return ::foundation::core::TextView{"the image has another count of bytes than its payload type"};
        case DivergenceKind::ImageOutOfLog:
            return ::foundation::core::TextView{"the image lies past the end of the images of the log"};
        case DivergenceKind::ImageUndecodable:
            return ::foundation::core::TextView{"the image holds no value of its payload type"};
        case DivergenceKind::ImageDigest:
            return ::foundation::core::TextView{"the digest of the decoded image differs from the digest in the log"};
        default:
            // Each divergence comes from a check of this header, which names
            // an enumerator.
            ::foundation::core::unreachable();
    }
}

// The end of a replay that diverged from its log.
[[noreturn]] CRUCIBLE_COLD inline void report_divergence(Divergence divergence) noexcept {
    ::foundation::core::fatal("fixy::session: diagnostic [Replay_Diverged]: the replay diverged from its log at the "
                              "event {} of the log: {}.  The replay did a step of the kind {}, and the log holds "
                              "the kind {}.",
                              divergence.position, divergence_text(divergence.kind),
                              static_cast<std::uint8_t>(divergence.expected),
                              static_cast<std::uint8_t>(divergence.found));
}

// Ends the process when the check gave a divergence.
inline void end_on_divergence(Checked checked) noexcept {
    static_cast<Checked&&>(checked).match([](Divergence divergence) noexcept { report_divergence(divergence); },
                                          []() noexcept {});
}

// True when the payload has an image that a replay decodes: a leaf, or a
// Decodable class of foundation/core/Protocol.h.
template <typename T>
concept DecodesImage = recording::HasLeafImage<T> || ::foundation::core::Decodable<T>;

// True when the type is a SessionHandle.  The function is no template, so no
// unit can specialize what it admits.
[[nodiscard]] consteval bool is_session_handle(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(type);
    return std::meta::has_template_arguments(bare) && std::meta::template_of(bare) == ^^SessionHandle;
}

// The box of one type, which a deduction gives back.
template <typename T>
struct type_box {
    using type = T;
};

// The branch at place I of a list of branches, by the pack index of its
// arguments.  Only the type of a call is read.
template <std::size_t I, template <typename...> class List, typename... Branches>
consteval type_box<Branches... [I]> branch_box_(List<Branches...> const* /*list*/) noexcept { return {}; }

// The branch at place I of a choice.
template <typename Choice, std::size_t I>
using branch_t = typename decltype(branch_box_<I>(static_cast<typename Choice::branches_tuple const*>(nullptr)))::type;

}  // namespace detail::replay

// What a replay drives: a plain handle over a ReplayCursor.  A crash-watched
// handle or a checkpoint handle is no such handle.
template <typename H>
concept ReplayableHandle =
    detail::replay::is_session_handle(^^H) && requires { requires is_replay_cursor_v<typename H::resource_type>; };

// ── The door of the replay ──────────────────────────────────────────
//
// The one class that builds a replayed handle and steps it.  Each step hands
// the inner handle a transport that reads the cursor, which is the Resource
// of the inner handle, and checks the next event.  Each check gives a
// Checked value, and the transport ends the process on a divergence.  No
// object of the class exists.
class ReplayDoor final : ::foundation::NoObject<ReplayDoor> {
    using Divergence = detail::replay::Divergence;
    using DivergenceKind = detail::replay::DivergenceKind;
    using Checked = detail::replay::Checked;

    template <typename H>
    [[nodiscard]] static constexpr Replayed<H> wrap_(H handle) noexcept {
        return Replayed<H>{std::move(handle)};
    }

    [[nodiscard]] static Checked diverged_(std::uint64_t position, DivergenceKind kind, SessionOp expected,
                                           SessionOp found) noexcept {
        return ::foundation::core::some(Divergence{position, kind, expected, found});
    }

    [[nodiscard]] static bool has_next_(detail::replay::cursor_state const& cursor) noexcept {
        return cursor.next_event_ < cursor.events_.size();
    }

    // The next event of the log, which the replay has not taken.  The caller
    // proves that the log holds one (has_next_).
    [[nodiscard]] static SessionEvent next_(detail::replay::cursor_state const& cursor) noexcept {
        return *cursor.events_.get(cursor.next_event_).expect("the place of the next event lies below the prefix");
    }

    // The divergence of a recorded event from the event of the step, or no
    // value when the two record the same step.  The step and the session of
    // the recorded event, and the image reference of a send or a receive,
    // take no part.
    [[nodiscard]] static Checked compare_(std::uint64_t position, SessionEvent const& recorded,
                                          SessionEvent const& expected) noexcept {
        SessionOp const op = expected.op();
        if (recorded.op() != op) return diverged_(position, DivergenceKind::OtherKind, op, recorded.op());
        if (recorded.from_role() != expected.from_role() || recorded.to_role() != expected.to_role()) {
            return diverged_(position, DivergenceKind::OtherRoles, op, op);
        }
        if (op == SessionOp::Send || op == SessionOp::Recv) {
            if (recorded.payload_schema() != expected.payload_schema()) {
                return diverged_(position, DivergenceKind::OtherSchema, op, op);
            }
            if (recorded.payload_hash() != expected.payload_hash()) {
                return diverged_(position, DivergenceKind::OtherPayload, op, op);
            }
        }
        if (!recorded.records_same_step(expected)) return diverged_(position, DivergenceKind::OtherLanes, op, op);
        return ::foundation::core::none;
    }

    // Takes the next event when it records the step of expected.
    [[nodiscard]] static Checked take_(detail::replay::cursor_state& cursor, SessionEvent const& expected) noexcept {
        std::uint64_t const position = cursor.next_event_;
        if (!has_next_(cursor)) return diverged_(position, DivergenceKind::LogEnded, expected.op(), expected.op());
        Checked checked = compare_(position, next_(cursor), expected);
        if (checked.is_none()) ++cursor.next_event_;
        return checked;
    }

    // Takes the image of the recorded event of a send or a receive at
    // position, whose payload has Bytes bytes, and gives its offset in the
    // image list.  The image must be the next image of the log.
    template <std::size_t Bytes>
    [[nodiscard]] static Checked take_image_(detail::replay::cursor_state& cursor, SessionEvent const& recorded,
                                             std::uint64_t position, std::size_t& offset) noexcept {
        SessionOp const op = recorded.op();
        return recorded.image_ref().match(
            [&cursor, &offset, position, op](ImageRef image) noexcept {
                if (image.index.raw() != cursor.next_image_) {
                    return diverged_(position, DivergenceKind::ImageOutOfOrder, op, op);
                }
                if (image.length.raw() != Bytes) return diverged_(position, DivergenceKind::ImageLength, op, op);
                if (Bytes > cursor.images_.size() - cursor.image_offset_) {
                    return diverged_(position, DivergenceKind::ImageOutOfLog, op, op);
                }
                offset = cursor.image_offset_;
                ++cursor.next_image_;
                cursor.image_offset_ = offset + Bytes;
                return Checked{::foundation::core::none};
            },
            [position, op]() noexcept { return diverged_(position, DivergenceKind::NoImage, op, op); });
    }

    // The Bytes bytes of the image list from offset: one window when they lie
    // in one segment, and a copy of the runs of the segments across an edge.
    // Complexity: O(Bytes), and one step for each segment before the image
    // across an edge.
    template <std::size_t Bytes>
    [[nodiscard]] static ::foundation::core::FixedArray<std::byte, Bytes>
    read_image_(SessionEventLog::images_type const& images, std::size_t offset) noexcept {
        ::foundation::core::FixedArray<std::byte, Bytes> bytes{};
        images.window(offset, Bytes)
            .match(
                [&bytes](::foundation::core::View<std::byte const> run) noexcept {
                    bytes.copy_window(0, run).expect("an image fills the array of its count of bytes");
                },
                [&bytes, &images, offset]() noexcept { copy_runs_(images, offset, bytes); });
        return bytes;
    }

    template <std::size_t Bytes>
    static void copy_runs_(SessionEventLog::images_type const& images, std::size_t offset,
                           ::foundation::core::FixedArray<std::byte, Bytes>& bytes) noexcept {
        std::size_t base = 0;
        std::size_t filled = 0;
        for (::foundation::core::View<std::byte const> const segment : images.segments()) {
            std::size_t const end = base + segment.size();
            if (end > offset + filled) {
                std::size_t const start = offset + filled - base;
                std::size_t const take = ::foundation::core::min(Bytes - filled, segment.size() - start);
                bytes.copy_window(filled, segment.window(start, take).expect("a part of a segment lies in it"))
                    .expect("a part of an image fits its array");
                filled += take;
                if (filled == Bytes) return;
            }
            base = end;
        }
        ::foundation::core::fatal("fixy::session: the images of a replay end inside an image that the cursor took");
    }

    // The value of an image, or no value when the bytes hold no value of T.
    template <typename T>
    [[nodiscard]] static ::foundation::core::Option<T> decode_image_(
        ::foundation::core::FixedArray<std::byte, detail::recording::payload_image_bytes<T>> const& bytes) noexcept {
        if constexpr (detail::recording::HasLeafImage<T>) {
            if constexpr (std::is_same_v<T, bool>) {
                if (::foundation::core::bit_cast<std::uint8_t>(bytes) > 1) return ::foundation::core::none;
            }
            return ::foundation::core::some(::foundation::core::bit_cast<T>(bytes));
        } else {
            return ::foundation::core::decode<T>(bytes.view()).ok();
        }
    }

    // The check of a send of value.
    template <typename Message, typename Hashing>
    [[nodiscard]] static Checked check_send_(ReplayCursor<Hashing>& cursor, Message const& value) noexcept {
        SessionEvent const expected = detail::recording::event_for_send<Hashing, Message>(
            cursor.self_, cursor.peer_, DeliveryFate::Delivered, detail::recording::payload_digest<Message>(value));
        std::uint64_t const position = cursor.next_event_;
        Checked checked = take_(cursor, expected);
        if (checked.is_some()) return checked;
        std::size_t offset = 0;
        return take_image_<detail::recording::payload_image_bytes<Message>>(cursor, next_at_(cursor, position),
                                                                            position, offset);
    }

    // The event at a place that the replay took.
    [[nodiscard]] static SessionEvent next_at_(detail::replay::cursor_state const& cursor,
                                               std::uint64_t position) noexcept {
        return *cursor.events_.get(position).expect("the replay took the event at this place");
    }

    // The check of a receive, which writes the value of the image of the
    // next event to received.
    template <typename Message, typename Hashing>
    [[nodiscard]] static Checked receive_(ReplayCursor<Hashing>& cursor, Message& received) noexcept {
        std::uint64_t const position = cursor.next_event_;
        if (!has_next_(cursor)) return diverged_(position, DivergenceKind::LogEnded, SessionOp::Recv, SessionOp::Recv);
        SessionEvent const recorded = next_(cursor);
        // A Recv of the log names its digest, and the check of the lanes then
        // compares each lane but the digest.  The digest of the decoded value
        // is checked against it below.
        PayloadHash const digest = recorded.op() == SessionOp::Recv ? recorded.payload_hash() : no_payload_hash;
        Checked checked =
            take_(cursor, detail::recording::event_for_recv<Hashing, Message>(cursor.self_, cursor.peer_, digest));
        if (checked.is_some()) return checked;
        constexpr std::size_t bytes = detail::recording::payload_image_bytes<Message>;
        std::size_t offset = 0;
        checked = take_image_<bytes>(cursor, recorded, position, offset);
        if (checked.is_some()) return checked;
        ::foundation::core::Option<Message> decoded =
            decode_image_<Message>(read_image_<bytes>(cursor.images_, offset));
        if (decoded.is_none())
            return diverged_(position, DivergenceKind::ImageUndecodable, SessionOp::Recv, SessionOp::Recv);
        received = static_cast<::foundation::core::Option<Message>&&>(decoded).expect("the image decoded");
        if (detail::recording::payload_digest<Message>(received) != digest) {
            return diverged_(position, DivergenceKind::ImageDigest, SessionOp::Recv, SessionOp::Recv);
        }
        return ::foundation::core::none;
    }

    // The check of a select of branch I, and of the active checkpoint event
    // of the branch.
    template <typename Choice, std::size_t I, typename Hashing>
    [[nodiscard]] static Checked check_select_(ReplayCursor<Hashing>& cursor) noexcept {
        Checked checked = take_(cursor, SessionEvent::select(cursor.self_, cursor.peer_, BranchIndex{std::uint8_t{I}},
                                                             DeliveryFate::Delivered,
                                                             detail::recording::label_word_for_select<Choice, I>()));
        if (checked.is_some()) return checked;
        return check_checkpoint_<detail::replay::branch_t<Choice, I>>(cursor, CheckpointRole::Active);
    }

    // The check of the checkpoint event of a branch that opens one, and no
    // check for another branch.
    template <typename Branch, typename Hashing>
    [[nodiscard]] static Checked check_checkpoint_(ReplayCursor<Hashing>& cursor, CheckpointRole role) noexcept {
        for (SessionEvent const& expected :
             detail::recording::checkpoint_event<Hashing, Branch>(cursor.self_, cursor.peer_, role))
            return take_(cursor, expected);
        return ::foundation::core::none;
    }

    // The check of the passive checkpoint event of the branch at the place
    // taken.  Complexity: linear in the branches.
    template <typename Choice, typename Hashing, std::size_t... Is>
    [[nodiscard]] static Checked check_passive_(ReplayCursor<Hashing>& cursor, std::size_t taken,
                                                std::index_sequence<Is...>) noexcept {
        Checked checked{::foundation::core::none};
        static_cast<void>(
            ((taken == Is
              && (checked = check_checkpoint_<detail::replay::branch_t<Choice, Is>>(cursor, CheckpointRole::Passive),
                  true))
             || ...));
        return checked;
    }

    // The check of the next Offer of the log, which writes the word of the
    // branch that it names to word, and of the passive checkpoint event of
    // that branch.
    template <typename Choice, typename Hashing>
    [[nodiscard]] static Checked check_offer_(ReplayCursor<Hashing>& cursor, LabelWord& word) noexcept {
        std::uint64_t const position = cursor.next_event_;
        if (!has_next_(cursor)) {
            return diverged_(position, DivergenceKind::LogEnded, SessionOp::Offer, SessionOp::Offer);
        }
        SessionEvent const recorded = next_(cursor);
        if (recorded.op() != SessionOp::Offer) {
            return diverged_(position, DivergenceKind::OtherKind, SessionOp::Offer, recorded.op());
        }
        std::size_t const taken = replayed_branch<Choice>(recorded).value_or(no_branch);
        constexpr auto& words = ::fixy::session::detail::wire_words_v<Choice>;
        if (taken == no_branch || !words[taken].is_wired) {
            return diverged_(position, DivergenceKind::OtherBranch, SessionOp::Offer, SessionOp::Offer);
        }
        word = is_keyed_choice_v<Choice> ? words[taken].value : LabelWord{taken};
        Checked checked =
            take_(cursor, SessionEvent::offer(cursor.self_, cursor.peer_, BranchIndex{static_cast<std::uint8_t>(taken)},
                                              is_keyed_choice_v<Choice> ? word : LabelWord{}));
        if (checked.is_some()) return checked;
        return check_passive_<Choice>(cursor, taken, std::make_index_sequence<Choice::branch_count>{});
    }

public:
    // mint_replayed_session: opens a handle of Proto over the cursor, with
    // self and peer as the two roles of the replayed endpoint.
    template <typename Proto, typename Ctx, typename Hashing>
        requires CtxFitsSession<Ctx, Proto, ReplayCursor<Hashing>>
    [[nodiscard]] static constexpr auto make(Ctx const& ctx, ReplayCursor<Hashing> cursor, RoleTagId self,
                                             RoleTagId peer) noexcept {
        cursor.self_ = self;
        cursor.peer_ = peer;
        return wrap_(mint_session<Proto>(ctx, std::move(cursor)));
    }

    // The send checks the next event against the value, and the value goes
    // nowhere.
    template <typename H, typename T>
        requires is_send_v<typename H::protocol> && (!is_keyed_step_v<typename H::protocol>)
              && detail::recording::records_payload_image<typename H::protocol::message_type>
    [[nodiscard]] static constexpr auto send(Replayed<H>&& replayed, T&& value) {
        using Message = typename H::protocol::message_type;
        using Cursor = typename H::resource_type;
        return wrap_(
            std::move(replayed.inner_).send(std::forward<T>(value), [](Cursor& cursor, Message& sent) noexcept {
                detail::replay::end_on_divergence(check_send_<Message>(cursor, sent));
                return true;
            }));
    }

    // The receive gives the value of the image of the next event, and the
    // replayed handle of the successor, in one Record.
    template <typename H>
        requires is_recv_v<typename H::protocol> && (!is_keyed_step_v<typename H::protocol>)
              && detail::replay::DecodesImage<typename H::protocol::message_type>
              && detail::recording::records_payload_image<typename H::protocol::message_type>
    [[nodiscard]] static constexpr auto recv(Replayed<H>&& replayed) {
        using Message = typename H::protocol::message_type;
        using Cursor = typename H::resource_type;
        auto [value, next] = std::move(replayed.inner_).recv([](Cursor& cursor) noexcept {
            Message received{};
            detail::replay::end_on_divergence(receive_<Message>(cursor, received));
            return ::fixy::Option<Message>{::foundation::core::some(received)};
        });
        return ::foundation::core::Record{std::move(value), wrap_(std::move(next))};
    }

    template <std::size_t I, typename H>
        requires is_select_v<typename H::protocol>
    [[nodiscard]] static constexpr auto select(Replayed<H>&& replayed) {
        using Choice = typename H::protocol;
        using Cursor = typename H::resource_type;
        return wrap_(std::move(replayed.inner_).template select<I>([](Cursor& cursor, LabelWord) noexcept {
            detail::replay::end_on_divergence(check_select_<Choice, I>(cursor));
            return true;
        }));
    }

    // The branch that the next Offer of the log names.  The handler gets the
    // replayed handle of that branch.
    template <typename H, typename Handler>
        requires is_offer_v<typename H::protocol>
    static constexpr auto branch(Replayed<H>&& replayed, Handler handler) {
        using Choice = typename H::protocol;
        using Cursor = typename H::resource_type;
        return std::move(replayed.inner_)
            .branch(
                [](Cursor& cursor) noexcept {
                    LabelWord word{};
                    detail::replay::end_on_divergence(check_offer_<Choice>(cursor, word));
                    return ::fixy::Option<LabelWord>{::foundation::core::some(word)};
                },
                [handler = std::move(handler)](auto next) mutable {
                    using Next = decltype(next);
                    return ::foundation::linear::call_once(std::move(handler), Replayed<Next>{std::move(next)});
                });
    }

    // The close checks the Close event, and gives the cursor back.
    template <typename H>
        requires is_end_v<typename H::protocol>
    [[nodiscard]] static typename H::resource_type close(Replayed<H>&& replayed) noexcept {
        typename H::resource_type cursor = std::move(replayed.inner_).close();
        detail::replay::end_on_divergence(take_(cursor, SessionEvent::close(cursor.self_, cursor.peer_)));
        return cursor;
    }
};

// ── The replayed handle ─────────────────────────────────────────────

// The refusal of a step that carries a value, in a replay of a log that the
// Cipher gives back.  The Cipher stores the events of a log and not the
// images of its payloads, so such a replay has no value to give and no image
// to check, and it refuses the step instead of passing it unchecked.
#define CRUCIBLE_REPLAY_RESTORED_LOG_REFUSAL                                                                        \
    "[Replay_Restored_Log_Has_No_Image] the Cipher stores the events of a session log and not the images of its "   \
    "payloads, so a replay of a log that the Cipher gives back cannot check a sent value or give a received one.  " \
    "Replay a step that carries a value from a log of the process or from a persisted log"

template <typename H>
class [[nodiscard]] Replayed {
    static_assert(ReplayableHandle<H>,
                  "fixy::session::diagnostic [Replay_Inner_Handle]: a replay drives a plain handle over a "
                  "ReplayCursor, which mint_replayed_session opens.  A crash-watched or a checkpoint handle is no such "
                  "handle: a replay does not reproduce a crash");

    H inner_;

    friend class ReplayDoor;

    constexpr explicit Replayed(H inner) noexcept : inner_{std::move(inner)} {}

public:
    using inner_type = H;
    using protocol = typename H::protocol;
    using resource_type = typename H::resource_type;

    // The row-hash shape of a discipline carrier.  The inner handle folds its
    // own claim, so a replayed handle and the handle that it wraps take two
    // cache slots.
    using row_discipline = ::fixy::row_discipline::replayed;
    using row_payload = H;

    constexpr Replayed(Replayed&&) noexcept = default;
    constexpr Replayed& operator=(Replayed&&) noexcept = default;
    Replayed(const Replayed&) = delete("a replayed handle is linear, like the handle it wraps");
    Replayed& operator=(const Replayed&) = delete("a replayed handle is linear, like the handle it wraps");
    ~Replayed() = default;

    template <typename T>
        requires is_send_v<protocol> && (!is_keyed_step_v<protocol>)
              && detail::recording::records_payload_image<typename protocol::message_type>
              && replays_images_v<resource_type>
    [[nodiscard]] constexpr auto send(T&& value) && {
        return ReplayDoor::send(std::move(*this), std::forward<T>(value));
    }
    template <typename T>
        requires is_send_v<protocol> && (!is_keyed_step_v<protocol>)
                  && detail::recording::records_payload_image<typename protocol::message_type>
                  && (!replays_images_v<resource_type>)
    void send(T&&) && = delete(CRUCIBLE_REPLAY_RESTORED_LOG_REFUSAL);
    template <typename T>
        requires is_send_v<protocol> && detail::recording::is_delegation_shape<typename protocol::message_type>::value
    void send(T&&) && = delete("[Replay_Hand_Off] a replay does not hand a session off.  The log records the "
                               "protocol of a hand-off, and no image of the endpoint");
    template <typename T>
        requires is_send_v<protocol>
                  && (!detail::recording::is_delegation_shape<typename protocol::message_type>::value)
                  && (!detail::recording::records_payload_image<typename protocol::message_type>)
    void send(T&&) && = delete("[Replay_Payload_Has_No_Image] the payload has no byte image of "
                               "foundation/core/Protocol.h, so the log holds no digest and no image of it.  Send a "
                               "leaf or an Encodable class");

    [[nodiscard]] constexpr auto recv() &&
        requires is_recv_v<protocol> && (!is_keyed_step_v<protocol>)
              && detail::replay::DecodesImage<typename protocol::message_type>
              && detail::recording::records_payload_image<typename protocol::message_type>
              && replays_images_v<resource_type>
    {
        return ReplayDoor::recv(std::move(*this));
    }
    void recv() &&
        requires is_recv_v<protocol> && (!is_keyed_step_v<protocol>)
                  && detail::replay::DecodesImage<typename protocol::message_type>
                  && detail::recording::records_payload_image<typename protocol::message_type>
                  && (!replays_images_v<resource_type>)
    = delete(CRUCIBLE_REPLAY_RESTORED_LOG_REFUSAL);
    void recv() &&
        requires is_recv_v<protocol> && detail::recording::is_delegation_shape<typename protocol::message_type>::value
    = delete("[Replay_Hand_Off] a replay does not accept a session.  The log records the protocol of a hand-off, and "
             "no image of the endpoint");
    void recv() &&
        requires is_recv_v<protocol>
                  && (!detail::recording::is_delegation_shape<typename protocol::message_type>::value)
                  && (!detail::replay::DecodesImage<typename protocol::message_type>
                      || !detail::recording::records_payload_image<typename protocol::message_type>)
    = delete("[Replay_Payload_Has_No_Image] the payload has no byte image that a replay decodes, so the log gives "
             "no value of it.  Receive a leaf or a Decodable class of foundation/core/Protocol.h");

    template <std::size_t I>
        requires is_select_v<protocol>
    [[nodiscard]] constexpr auto select() && {
        return ReplayDoor::select<I>(std::move(*this));
    }

    template <typename Handler>
        requires is_offer_v<protocol>
    constexpr auto branch(Handler handler) && {
        return ReplayDoor::branch(std::move(*this), std::move(handler));
    }

    [[nodiscard]] resource_type close() &&
        requires is_end_v<protocol>
    {
        return ReplayDoor::close(std::move(*this));
    }
};

// Opens a replayed handle of Proto over the cursor of a log, with self and
// peer as the two roles of the endpoint that the log recorded.  Each step of
// the handle checks the next event of the log, and a step that diverges ends
// the process with the place of the event.  The cursor of a persisted or a
// restored log hashes by number, and the replay forms each expected event by
// number too.
template <typename Proto, typename Ctx, typename Hashing>
    requires CtxFitsSession<Ctx, Proto, ReplayCursor<Hashing>>
[[nodiscard]] constexpr auto mint_replayed_session(Ctx const& ctx, ReplayCursor<Hashing> cursor, RoleTagId self,
                                                   RoleTagId peer) noexcept {
    return ReplayDoor::make<Proto>(ctx, std::move(cursor), self, peer);
}

}  // namespace fixy::session
