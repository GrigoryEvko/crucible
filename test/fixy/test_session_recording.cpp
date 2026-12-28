// What fixy/session/EventLog.h and fixy/session/Recording.h claim,
// checked.
//
// The event half encodes one event of each kind, decodes it, and gets
// the same event back.  Then it corrupts one byte at a time, in each way
// the decoder must refuse, and checks the reason it gives.  A stored log
// that holds a crash graded "no throw" must decode with the cause Unknown.
//
// The recorder half records a plain session, Example 3.2 of LMCS 2025 with
// the receiver crashed, a checkpoint exchange and the hand-off of an
// endpoint.  It checks each recorded event, and then that the log survives
// a round trip through bytes.
//
// The test is two source files of one executable, so that no translation
// unit compiles every recorded session:
//
//   session_recording.h                    the shared part
//   this file                              the events, the log, a plain
//                                          session, a hand-off, a keyed
//                                          choice and main
//   test_session_recording_decorators.cpp  the recorder outside a crash
//                                          transport and outside a
//                                          checkpoint session

#include "session_recording.h"

#include <fixy/Core.h>
#include <fixy/channels/LocalLogSession.h>
#include <fixy/check/Check.h>
#include <fixy/session/Entry.h>
#include <foundation/core/Array.h>
#include <foundation/permissions/PermSet.h>
#include <foundation/reflect/EnumName.h>
#include <foundation/reflect/Hash.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace test_session_recording_types {

// ── One event of each kind survives the bytes ───────────────────────

constexpr bool round_trips(const s::SessionEvent& event) {
    const auto bytes = event.encode();
    return s::decode_session_event(bytes.view())
        .match([&bytes](s::SessionEvent decoded) noexcept { return decoded.encode() == bytes; },
               [](s::EventDecodeError) noexcept { return false; });
}

static_assert(round_trips(s::SessionEvent::send(kSelf, kPeer, s::default_schema_hash<int>)));
static_assert(round_trips(s::SessionEvent::send(kSelf, kPeer, s::default_schema_hash<int>, s::no_payload_hash,
                                                s::DeliveryFate::LostToCrashedPeer)));
static_assert(round_trips(s::SessionEvent::recv(kSelf, kPeer, s::default_schema_hash<int>)));
static_assert(round_trips(s::SessionEvent::select(kSelf, kPeer, s::BranchIndex{3})));
static_assert(round_trips(s::SessionEvent::offer(kSelf, kPeer, s::BranchIndex{250})));
static_assert(round_trips(s::SessionEvent::close(kSelf, kPeer)));
static_assert(round_trips(s::SessionEvent::detach(kSelf, kPeer, s::DetachReasonKind::AsyncCancellation)));
static_assert(round_trips(s::SessionEvent::stop(kSelf, kPeer, kPeer, s::StopReasonKind::PeerCrashed,
                                                s::CrashCause::ErrorReturn, s::RecoveryPathHash{9})));
static_assert(round_trips(s::SessionEvent::checkpoint_commit(kSelf, kPeer, s::CheckpointRole::Passive,
                                                             s::StateHash{7})));
static_assert(round_trips(s::SessionEvent::checkpoint_roll(kSelf, kPeer, s::CheckpointRole::Active)));
static_assert(round_trips(s::SessionEvent::checkpoint_abort(kSelf, kPeer, s::CheckpointRole::Active)));
static_assert(round_trips(s::SessionEvent::delegate_handoff(kSelf, kPeer, s::StateHash{5}, s::InnerPermSetHash{6})));
static_assert(round_trips(s::SessionEvent::accept_handoff(kSelf, kPeer, s::StateHash{5}, s::InnerPermSetHash{6})));
static_assert(round_trips(s::SessionEvent::cipher_event(s::SessionOp::TierPromote, s::StepId{4}, s::StateHash{8},
                                                        s::CipherEventOrder{1000},
                                                        s::SourceTierOf{s::CipherTierTag::Warm},
                                                        s::TargetTierOf{s::CipherTierTag::Hot})));
// A persistence event keeps its place and its two tiers, each in its role.
static_assert(s::SessionEvent::cipher_event(s::SessionOp::TierPromote, s::StepId{4}, s::StateHash{8},
                                            s::CipherEventOrder{7}, s::SourceTierOf{s::CipherTierTag::Warm},
                                            s::TargetTierOf{s::CipherTierTag::Hot})
                  .cipher_event_order()
              == s::CipherEventOrder{7});
static_assert(s::SessionEvent::cipher_event(s::SessionOp::TierPromote, s::StepId{4}, s::StateHash{8},
                                            s::CipherEventOrder{7}, s::SourceTierOf{s::CipherTierTag::Warm},
                                            s::TargetTierOf{s::CipherTierTag::Hot})
                  .cipher_from_tier()
              == s::CipherTierTag::Warm);

static_assert(s::session_op_name(s::SessionOp::CheckpointRoll) == "CheckpointRoll");

// The operations that each cipher question admits, over every enumerator
// of SessionOp.  A kind that commits the head of a tier is a persistence
// kind, and a pending store or a load commits nothing.
consteval std::uint64_t ops_admitted_by(bool (*admits)(s::SessionOp) noexcept) {
    std::uint64_t admitted = 0;
    ::foundation::reflect::for_each_enumerator_value<s::SessionOp>([&admitted, admits](s::SessionOp op) noexcept {
        if (admits(op)) admitted |= std::uint64_t{1} << std::to_underlying(op);
    });
    return admitted;
}
consteval std::uint64_t op_bits(std::same_as<s::SessionOp> auto... ops) {
    return ((std::uint64_t{1} << std::to_underlying(ops)) | ...);
}
static_assert(ops_admitted_by(s::session_op_is_cipher)
              == op_bits(s::SessionOp::StorePending, s::SessionOp::StoreCommitted, s::SessionOp::LoadFromTier,
                         s::SessionOp::TierPromote, s::SessionOp::TierDemote, s::SessionOp::TierRestore));
static_assert(ops_admitted_by(s::session_op_commits_cipher_head)
              == op_bits(s::SessionOp::StoreCommitted, s::SessionOp::TierPromote, s::SessionOp::TierDemote,
                         s::SessionOp::TierRestore));

// Each identifier is its own type, so no call site swaps two of them.  The
// payload lane holds a payload hash, a saved state or a permission set.
template <typename Id, typename... Others>
inline constexpr bool converts_to_no_other =
    ((std::is_same_v<Id, Others> || !std::is_convertible_v<Id, Others>) && ...);
template <typename... Ids>
inline constexpr bool are_distinct_ids = (converts_to_no_other<Ids, Ids...> && ...);
static_assert(are_distinct_ids<s::SessionTagId, s::RoleTagId, s::SchemaHash, s::PayloadHash, s::RecoveryPathHash,
                               s::StateHash, s::InnerPermSetHash, s::LabelWord, s::StepId>);

// A writer that hashes its payload gives the hash to the factory, and the
// event keeps it.
static_assert(s::SessionEvent::send(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{7}).payload_hash()
              == s::PayloadHash{7});
static_assert(s::SessionEvent::recv(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{8}).payload_hash()
              == s::PayloadHash{8});

// The public step key reads the step of an event, and Ascending orders two
// steps.
static_assert(s::StepIdKeyFn{}(s::SessionEvent::cipher_event(s::SessionOp::StoreCommitted, s::StepId{9},
                                                             s::StateHash{1}, s::CipherEventOrder{1}))
                  .raw()
              == 9);
static_assert(::foundation::core::Ascending{}(s::StepId{1}, s::StepId{2}));
static_assert(!::foundation::core::Ascending{}(s::StepId{2}, s::StepId{2}));
static_assert(!::foundation::core::Ascending{}(s::StepId{3}, s::StepId{2}));

// ── Corrupt bytes are refused, each for its own reason ──────────────

// Byte offsets of the control bytes in the 72-byte record.
constexpr std::size_t kOpOffset = 64;
constexpr std::size_t kBranchOffset = 65;
constexpr std::size_t kReasonOffset = 66;
constexpr std::size_t kCrashOffset = 67;
constexpr std::size_t kEpochOffset = 48;
constexpr std::size_t kGenerationOffset = 56;

using Record = ::foundation::core::FixedArray<std::byte, s::session_event_size>;

constexpr Record with_byte(Record bytes, std::size_t offset, std::uint8_t value) {
    std::byte const written = static_cast<std::byte>(value);
    bytes.set(
        ::foundation::core::Index<s::session_event_size>::check(offset).expect("the offset lies inside the record"),
        written);
    return bytes;
}

constexpr s::EventDecodeError error_of(const Record& bytes) {
    return s::decode_session_event(bytes.view()).err().expect("the decoder refuses the record");
}

// The event of a record that the decoder takes.
constexpr s::SessionEvent decoded_of(const Record& bytes) {
    return s::decode_session_event(bytes.view()).expect("the record holds an event");
}

constexpr auto kStopBytes =
    s::SessionEvent::stop(kSelf, kPeer, kPeer, s::StopReasonKind::PeerCrashed, s::CrashCause::Throw).encode();
constexpr auto kSendBytes = s::SessionEvent::send(kSelf, kPeer, s::default_schema_hash<int>).encode();
constexpr auto kCloseBytes = s::SessionEvent::close(kSelf, kPeer).encode();

static_assert(error_of(with_byte(kSendBytes, kOpOffset, 0)) == s::EventDecodeError::UnknownOperation);
static_assert(error_of(with_byte(kSendBytes, kOpOffset, 23)) == s::EventDecodeError::UnknownOperation);
static_assert(error_of(with_byte(kSendBytes, kOpOffset, 255)) == s::EventDecodeError::UnknownOperation);
static_assert(error_of(with_byte(kSendBytes, kReasonOffset, 2)) == s::EventDecodeError::ControlByteOutOfRange);
static_assert(error_of(with_byte(kStopBytes, kReasonOffset, 4)) == s::EventDecodeError::ControlByteOutOfRange);
static_assert(error_of(with_byte(kCloseBytes, kReasonOffset, 1)) == s::EventDecodeError::ControlByteOutOfRange);
static_assert(error_of(with_byte(kCloseBytes, kBranchOffset, 1)) == s::EventDecodeError::BranchByteOutOfRange);
static_assert(error_of(with_byte(kStopBytes, kCrashOffset, 4)) == s::EventDecodeError::CrashCauseOutOfRange);
static_assert(error_of(with_byte(kSendBytes, kCrashOffset, 1)) == s::EventDecodeError::NonZeroPadding);
static_assert(error_of(with_byte(kSendBytes, kCrashOffset + 3, 1)) == s::EventDecodeError::NonZeroPadding);
static_assert(error_of(with_byte(kCloseBytes, kEpochOffset, 1)) == s::EventDecodeError::ThresholdOnPlainKind);
static_assert(error_of(with_byte(kCloseBytes, kGenerationOffset, 1)) == s::EventDecodeError::ThresholdOnPlainKind);
static_assert(error_of(with_byte(kStopBytes, kEpochOffset, 1)) == s::EventDecodeError::ThresholdOnPlainKind);

// A send and a receive hold the reference of the image of their payload in
// the two threshold lanes: the place plus one, and the count of bytes.  Zero
// in both is a step with no image.
constexpr s::ImageRef kImage{s::ImageIndex{std::uint64_t{4}}, s::ImageLength{std::uint32_t{24}}};
constexpr auto kSendImageBytes = s::SessionEvent::send(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{9},
                                                       s::DeliveryFate::Delivered, ::foundation::core::some(kImage))
                                     .encode();
constexpr auto kRecvBytes = s::SessionEvent::recv(kSelf, kPeer, s::default_schema_hash<int>).encode();
static_assert(round_trips(s::SessionEvent::send(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{9},
                                                s::DeliveryFate::Delivered, ::foundation::core::some(kImage))));
static_assert(round_trips(s::SessionEvent::recv(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{9},
                                                ::foundation::core::some(kImage))));
static_assert(decoded_of(kSendImageBytes).image_ref() == ::foundation::core::some(kImage));
static_assert(decoded_of(kSendBytes).image_ref().is_none());
static_assert(decoded_of(kRecvBytes).image_ref().is_none());

// A place with no count of bytes is an image of no byte, and a count with no
// place, or above 32 bits, is refused.
static_assert(decoded_of(with_byte(kSendBytes, kEpochOffset, 1)).image_ref()
              == ::foundation::core::some(s::ImageRef{s::ImageIndex{std::uint64_t{0}}, s::ImageLength{0U}}));
static_assert(error_of(with_byte(kSendBytes, kGenerationOffset, 1)) == s::EventDecodeError::ImageLengthWithNoImage);
static_assert(error_of(with_byte(kRecvBytes, kGenerationOffset, 1)) == s::EventDecodeError::ImageLengthWithNoImage);
static_assert(error_of(with_byte(kSendImageBytes, kGenerationOffset + 4, 1))
              == s::EventDecodeError::ImageLengthOutOfRange);
static_assert(error_of(with_byte(with_byte(kRecvBytes, kEpochOffset, 1), kGenerationOffset + 7, 1))
              == s::EventDecodeError::ImageLengthOutOfRange);

// A legacy checkpoint kind decodes only with its own choice byte.
constexpr auto kLegacyBase = with_byte(with_byte(kCloseBytes, kOpOffset, 8), kReasonOffset, 1);
static_assert(decoded_of(kLegacyBase).legacy_checkpoint_choice() == s::CheckpointChoice::Base);
static_assert(error_of(with_byte(kLegacyBase, kReasonOffset, 2)) == s::EventDecodeError::ControlByteOutOfRange);

// An epoched hand-off decodes with its thresholds, and it writes the same
// bytes back, although no factory writes one.
constexpr auto kEpochedBytes = with_byte(
    with_byte(s::SessionEvent::delegate_handoff(kSelf, kPeer, s::StateHash{5}, s::InnerPermSetHash{6}).encode(),
              kOpOffset, std::to_underlying(s::SessionOp::EpochedDelegate)),
    kEpochOffset, 7);
static_assert(decoded_of(kEpochedBytes).op() == s::SessionOp::EpochedDelegate);
static_assert(decoded_of(kEpochedBytes).min_epoch() == s::EpochBound{7});
static_assert(decoded_of(kEpochedBytes).encode() == kEpochedBytes);

// A stored log can hold 3 in the crash lane for a crash graded "no throw".
static_assert(decoded_of(with_byte(kStopBytes, kCrashOffset, 3)).crash_cause() == s::CrashCause::Unknown);

// A short View is truncated.
constexpr s::EventDecodeError truncated_error() {
    return s::decode_session_event(kSendBytes.view().window(0, 71).expect("71 bytes lie inside the record"))
        .err()
        .expect("the decoder refuses a short View");
}
static_assert(truncated_error() == s::EventDecodeError::Truncated);

namespace {

int check_log_decode() {
    using BlockIndex = ::foundation::core::Index<3 * s::session_event_size>;
    ::foundation::core::FixedArray<std::byte, 3 * s::session_event_size> block{};
    std::size_t position = 0;
    for (const auto& bytes : {kSendBytes, kCloseBytes, kStopBytes}) {
        for (const std::byte byte : bytes) {
            block.set(BlockIndex::check(position).expect("the block holds three records"), byte);
            ++position;
        }
    }
    const auto alloc = ::foundation::effects::testing::test().alloc;
    auto whole = s::decode_session_log(alloc, block.view());
    if (whole.is_err() || std::move(whole).expect("the block decoded").size() != 3)
        return fail("a valid block of three records did not decode");

    const ::foundation::core::View<std::byte const> truncated = ::foundation::core::View<std::byte const>{block.view()}
                                                                    .window(0, block.size() - 1)
                                                                    .expect("the block holds more than one byte");
    const auto short_block = s::decode_session_log(alloc, truncated);
    if (short_block.is_ok() || short_block.err().expect("the block is short").index != 2)
        return fail("a truncated block did not name its last record");

    block.set(BlockIndex::check(72 + kOpOffset).expect("the offset is inside the block"), std::byte{0});
    const auto corrupt = s::decode_session_log(alloc, block.view());
    if (corrupt.is_ok() || corrupt.err().expect("the block is corrupt").index != 1
        || corrupt.err().expect("the block is corrupt").error != s::EventDecodeError::UnknownOperation)
        return fail("a corrupt middle record was not named");
    return 0;
}

// ── The log ─────────────────────────────────────────────────────────

int check_log_steps() {
    s::SessionEventLog log{s::SessionTagId{77}};
    s::SessionEventWriter writer = s::mint_session_event_writer(test_alloc(), log);
    writer.record_now(s::SessionEvent::close(kSelf, kPeer));
    writer.record_now(s::SessionEvent::close(kSelf, kPeer));
    if (log.size() != 2) return fail("the log lost an event");
    if (log[0].step_id().raw() != 1 || log[1].step_id().raw() != 2) return fail("the steps are not 1 and 2");
    if (log[1].session().raw() != 77) return fail("record_now did not stamp the session");
    std::size_t drained = 0;
    for (::fixy::View<s::SessionEvent const> const run : log.events().segments())
        drained += run.size();
    return drained == 2 ? 0 : fail("the segments of the log lost an event");
}

// The writer appends the image of a step before its event, and the event
// names the place and the count of bytes of its image.  A step with no image
// leaves the images as they are.
int check_log_images() {
    s::SessionEventLog log{s::SessionTagId{78}};
    s::SessionEventWriter writer = s::mint_session_event_writer(test_alloc(), log);
    ::foundation::core::FixedArray<std::byte, 3> const first{std::byte{1}, std::byte{2}, std::byte{3}};
    ::foundation::core::FixedArray<std::byte, 2> const second{std::byte{4}, std::byte{5}};
    writer.record_now(s::SessionEvent::send(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{7}),
                      first.view());
    writer.record_now(s::SessionEvent::close(kSelf, kPeer));
    writer.record_now(s::SessionEvent::recv(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{8}),
                      second.view());
    if (log.size() != 3 || log.images().size() != 5) return fail("the log lost an event or an image byte");
    s::ImageRef const first_ref = log[0].image_ref().expect("the send holds an image");
    s::ImageRef const second_ref = log[2].image_ref().expect("the receive holds an image");
    if (first_ref != s::ImageRef{s::ImageIndex{std::uint64_t{0}}, s::ImageLength{3U}}
        || second_ref != s::ImageRef{s::ImageIndex{std::uint64_t{1}}, s::ImageLength{2U}})
        return fail("an event names the wrong place or count of its image");
    ::fixy::View<std::byte const> const tail = log.images().window(3, 2).expect("the second image lies in the list");
    if (*tail.first().expect("a byte") != std::byte{4}) return fail("the second image holds the wrong bytes");
    return 0;
}

}  // namespace

// ── A plain session ─────────────────────────────────────────────────

namespace {

int check_plain_recording() {
    using Proto = s::Send<int, s::Offer<s::Recv<int, s::End>, s::End>>;
    Mailbox to_self;
    Mailbox to_peer;
    s::SessionEventLog log;
    auto handle = s::mint_recorded_session(s::mint_session<Proto>(bg_ctx(), Port{&to_self, &to_peer}),
                                           s::mint_session_event_writer(test_alloc(), log), kSelf, kPeer);
    auto waiting = std::move(handle).send(5, push_int);
    static_cast<void>(to_self.slots.append(0).expect("the queue has room for the label"));
    static_cast<void>(to_self.slots.append(9).expect("the queue has room for the value"));
    int got = 0;
    std::move(waiting).branch(pop_label, [&](auto branch) {
        if constexpr (std::is_same_v<typename decltype(branch)::protocol, s::Recv<int, s::End>>) {
            auto [value, at_end] = std::move(branch).recv(pop_int);
            got = value;
            (void)std::move(at_end).close();
        } else {
            (void)std::move(branch).close();
        }
    });
    if (got != 9) return fail("the plain session read the wrong value");
    if (log.size() != 4) return fail("the plain session did not record four events");
    // The recorder writes the hash of the image of each payload, and the image
    // of each int in the image list: the four bytes of 5, then of 9.
    if (log[0].op() != s::SessionOp::Send || log[0].delivery_fate() != s::DeliveryFate::Delivered
        || log[0].payload_schema() != s::default_schema_hash<int> || log[0].from_role() != kSelf
        || log[0].payload_hash() != s::PayloadHash{::foundation::core::hash(5).raw()})
        return fail("the send event is wrong");
    if (log[1].op() != s::SessionOp::Offer || log[1].branch_index() != s::BranchIndex{0}) {
        return fail("the offer event is wrong");
    }
    if (log[2].op() != s::SessionOp::Recv || log[2].to_role() != kSelf
        || log[2].payload_hash() != s::PayloadHash{::foundation::core::hash(9).raw()})
        return fail("the recv event is wrong");
    if (log[3].op() != s::SessionOp::Close) return fail("the close event is wrong");
    if (log[0].image_ref() != ::foundation::core::some(s::ImageRef{s::ImageIndex{std::uint64_t{0}}, s::ImageLength{4U}})
        || log[2].image_ref()
               != ::foundation::core::some(s::ImageRef{s::ImageIndex{std::uint64_t{1}}, s::ImageLength{4U}})
        || log.images().size() != 8)
        return fail("the images of the two ints are not in the log");
    ::fixy::View<std::byte const> const nine = log.images().window(4, 4).expect("the image of 9 lies in the list");
    if (*nine.first().expect("a byte") != std::byte{9}) return fail("the image of 9 holds the wrong bytes");
    return 0;
}

}  // namespace

// ── A mailbox of one linear message ──────────────────────────────────
//
// The Resource of a sender and of a receiver of a linear message.  The
// sender closes with the message in the mailbox, and the receiver opens on
// it.
template <class Message>
struct MessageBox {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::FixedList<Message, 1> held{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

// A trying write that puts the message into an empty mailbox.  The message
// is linear, so the write takes it by move and gives it back while the
// mailbox is full.
template <class Message>
struct PutMessage {
    [[nodiscard]] ::fixy::Option<Message> operator()(MessageBox<Message>& box, Message&& message) const noexcept {
        if (box.held.size() != 0) return ::fixy::Option<Message>::some(std::move(message));
        static_cast<void>(box.held.append(std::move(message)).expect("the mailbox is empty"));
        return ::fixy::none;
    }
};

// A polling read that takes the message out of the mailbox.
template <class Message>
[[nodiscard]] ::fixy::Option<Message> take_message(MessageBox<Message>& box) noexcept {
    return box.held.take_last();
}

// ── The hand-off of an endpoint ─────────────────────────────────────
//
// A payload that carries an endpoint is recorded as a hand-off and never
// as a plain message.  The event holds the hash of the carried protocol and
// the hash of the permission set that goes with it.
//
// The carried handle keeps the default policy.  So the Release build of
// this test compiles the send of a checked parcel through the recorder.
// -Werror stops that build on each uninitialized read that GCC reports.

using Carried = s::Send<int, s::End>;
using NoPermissions = ::foundation::permissions::EmptyPermSet;

// The carried endpoint can move to a thread that runs after its sender
// ends, so its Resource owns what it writes and refers to no frame
// (foundation/Transfer.h).  The port keeps the one value that the accepted
// endpoint sends.
struct HandedPort {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::FixedList<int, 1> sent{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
inline constexpr auto keep_int = [](HandedPort& port, int& value) noexcept { return port.sent.append(value).is_ok(); };

using Parcel = s::DelegatedSession<Carried, HandedPort, s::DefaultAbandonmentPolicy, NoPermissions>;

namespace {

int check_handoff_recording() {
    // Each endpoint records into a log of its own.
    s::SessionEventLog sender_log;
    s::SessionEventLog receiver_log;
    auto sender = s::mint_recorded_session(s::mint_session<s::Send<Parcel, s::End>>(bg_ctx(), MessageBox<Parcel>{}),
                                           s::mint_session_event_writer(test_alloc(), sender_log), kSelf, kPeer);
    auto parcel = s::mint_delegated_session(s::mint_session<Carried>(bg_ctx(), HandedPort{}));
    MessageBox<Parcel> wire = std::move(sender).send(std::move(parcel), PutMessage<Parcel>{}).close();
    auto receiver = s::mint_recorded_session(s::mint_session<s::Recv<Parcel, s::End>>(bg_ctx(), std::move(wire)),
                                             s::mint_session_event_writer(test_alloc(), receiver_log), kPeer, kSelf);
    auto [received, at_end] = std::move(receiver).recv(take_message<Parcel>);
    MessageBox<Parcel> back = std::move(at_end).close();
    std::move(back.held).expect_empty("the receive takes the parcel out of the mailbox");
    const HandedPort port_at_end = std::move(received).accept().send(3, keep_int).close();
    if (port_at_end.sent.size() != 1) return fail("the accepted endpoint did not step its own session");

    constexpr s::StateHash carried_hash = s::default_proto_hash<Carried>;
    constexpr s::InnerPermSetHash no_permissions_hash{::foundation::reflect::stable_type_id(^^NoPermissions)};
    static_assert(carried_hash != s::default_proto_hash<s::End>);
    if (sender_log.size() != 2 || receiver_log.size() != 2)
        return fail("the hand-off did not record two events a side");
    if (sender_log[0].op() != s::SessionOp::Delegate || sender_log[0].from_role() != kSelf
        || sender_log[0].to_role() != kPeer || sender_log[0].delegated_proto() != carried_hash
        || sender_log[0].inner_perm_set() != no_permissions_hash)
        return fail("the send of a parcel was not recorded as the hand-off of the carried protocol");
    if (receiver_log[0].op() != s::SessionOp::Accept || receiver_log[0].from_role() != kSelf
        || receiver_log[0].to_role() != kPeer || receiver_log[0].delegated_proto() != carried_hash
        || receiver_log[0].inner_perm_set() != no_permissions_hash)
        return fail("the receive of a parcel was not recorded as the accept of the carried protocol");

    // The merge reads the two logs as one sequence: by step, and for one
    // step in the order of the arguments.
    const auto alloc = ::foundation::effects::testing::test().alloc;
    const auto merged = s::merge_session_logs(alloc, sender_log, receiver_log);
    // Step 1 of the sender, step 1 of the receiver, then the two closes.
    const auto expected_at = [](std::size_t place) noexcept {
        if (place == 0) return s::SessionOp::Delegate;
        if (place == 1) return s::SessionOp::Accept;
        return s::SessionOp::Close;
    };
    if (merged.size() != 4) return fail("the merge lost an event");
    for (std::size_t place = 0; place < 4; ++place) {
        const s::SessionEvent& event = *merged.get(place).expect("the merge holds four events");
        if (event.op() != expected_at(place) || event.step_id().raw() != place / 2 + 1)
            return fail("the merge did not order the events by step, and by the order of the logs for one step");
    }
    return 0;
}

}  // namespace

// ── A token of a fresh brand ────────────────────────────────────────
//
// The root mint gives each of its sites a fresh brand, which is a closure
// type, and GCC prints a closure by its place in the unit.  So the stable id
// refuses a type with such a brand.  The recorder hashes each payload with
// each brand erased, so a recorded session carries a token of a fresh brand,
// and two units give one hash for one payload.

// A brand with a declared name.  The stable id reads its name.
struct NamedBrand {};

namespace {

int check_fresh_brand_recording() {
    auto root = ::foundation::permissions::mint_permission_root<RecordedRegion>();
    using Brand = ::foundation::brand::brand_of_t<decltype(root)>;
    using Message = s::Transferable<int, RecordedRegion, Brand>;
    // The singleton root of a tag has the erased brand, and its type has a
    // stable id.
    using SingletonToken = ::foundation::permissions::ErasedPermission<RecordedRegion>;
    using ErasedMessage = s::Transferable<int, RecordedRegion, ::foundation::brand::brand_of_t<SingletonToken>>;
    static_assert(!::foundation::reflect::HasStableIdentity<Message>,
                  "the brand of a root site is a closure, which has no stable id");

    // A fresh brand, a named brand and the erased brand give one hash.  A
    // spelling with the erased brand, and a type with no brand, keep the
    // stable id of their own spelling.
    constexpr s::SchemaHash erased_hash = s::default_schema_hash<ErasedMessage>;
    static_assert(erased_hash == s::SchemaHash{::foundation::reflect::stable_type_id(^^ErasedMessage)});
    static_assert(s::default_schema_hash<Message> == erased_hash);
    static_assert(s::default_schema_hash<s::Transferable<int, RecordedRegion, NamedBrand>> == erased_hash);
    static_assert(s::default_schema_hash<decltype(root)> == s::default_schema_hash<SingletonToken>);
    static_assert(s::default_schema_hash<SingletonToken>
                  == s::SchemaHash{::foundation::reflect::stable_type_id(^^SingletonToken)});
    static_assert(s::default_schema_hash<int> == s::SchemaHash{::foundation::reflect::stable_type_id(^^int)});
    static_assert(s::default_proto_hash<s::Send<Message, s::End>>
                  == s::default_proto_hash<s::Send<ErasedMessage, s::End>>);

    s::SessionEventLog sender_log;
    s::SessionEventLog receiver_log;
    auto sender =
        s::mint_recorded_session(s::mint_permissioned_session<s::Send<Message, s::End>>(
                                     bg_ctx(), MessageBox<Message>{}, s::mint_permission_hold(std::move(root))),
                                 s::mint_session_event_writer(test_alloc(), sender_log), kSelf, kPeer);
    MessageBox<Message> wire = std::move(sender).send(4, PutMessage<Message>{}).close();
    auto receiver = s::mint_recorded_session(s::mint_session<s::Recv<Message, s::End>>(bg_ctx(), std::move(wire)),
                                             s::mint_session_event_writer(test_alloc(), receiver_log), kPeer, kSelf);
    auto [value, at_end] = std::move(receiver).recv(take_message<Message>);
    // The End handle gives the token back with the mailbox.
    auto [box, token] = std::move(at_end).close();
    ::foundation::linear::drop(std::move(token));
    std::move(box.held).expect_empty("the receive takes the marker out of the mailbox");

    if (value != 4) return fail("the recorded marker of a fresh brand did not carry its value");
    if (sender_log.size() != 2 || sender_log[0].op() != s::SessionOp::Send
        || sender_log[0].payload_schema() != erased_hash)
        return fail("the send of a marker of a fresh brand did not record the erased schema");
    if (receiver_log.size() != 2 || receiver_log[0].op() != s::SessionOp::Recv
        || receiver_log[0].payload_schema() != erased_hash || receiver_log[1].op() != s::SessionOp::Close)
        return fail("the receive of a marker of a fresh brand did not record the erased schema and the close");
    if (schema_of_a_marker_of_the_second_unit() != erased_hash)
        return fail("two units gave two schema hashes for one marker of the region");

    // A replay compares the schema of each stored event with the payload of
    // its own protocol, with the brand of its own root.  The recorded send
    // and the recorded receive replay against the protocol of each side.
    if (sender_log[0].payload_schema() != s::default_schema_hash<s::Send<Message, s::End>::message_type>
        || receiver_log[0].payload_schema() != s::default_schema_hash<s::Recv<Message, s::End>::message_type>)
        return fail("a stored step of a marker of a fresh brand did not replay against its protocol");
    return 0;
}

// A share of a pool of a fresh brand.  The payload rule of SharedReader names
// its brand, so the stable hash erases it, as it erases the brand of a marker.
// A hand-off of a protocol that carries the share records one hash, and a
// unit that spells the erased brand replays it.
int check_fresh_brand_share() {
    using Brand =
        ::foundation::brand::brand_of_t<decltype(::foundation::permissions::mint_permission_root<RecordedRegion>())>;
    using Share = s::SharedReader<RecordedRegion, Brand>;
    // The singleton root of a tag has the erased brand.
    using SingletonToken = ::foundation::permissions::ErasedPermission<RecordedRegion>;
    using ErasedShare = s::SharedReader<RecordedRegion, ::foundation::brand::brand_of_t<SingletonToken>>;
    using Carried = s::Send<Share, s::End>;
    using ErasedCarried = s::Send<ErasedShare, s::End>;
    static_assert(!::foundation::reflect::HasStableIdentity<Share>,
                  "the brand of a root site is a closure, which has no stable id");
    static_assert(s::default_schema_hash<Share> == s::default_schema_hash<ErasedShare>);
    static_assert(s::default_proto_hash<Carried> == s::default_proto_hash<ErasedCarried>);

    s::SessionEventLog log;
    s::SessionEventWriter writer = s::mint_session_event_writer(test_alloc(), log);
    writer.record_now(s::SessionEvent::delegate_handoff(kSelf, kPeer, s::default_proto_hash<Carried>));
    if (log.size() != 1 || log[0].op() != s::SessionOp::Delegate
        || log[0].delegated_proto() != s::default_proto_hash<ErasedCarried>)
        return fail("the hand-off of a protocol that carries a share of a fresh brand did not replay");
    return 0;
}

}  // namespace

// ── A Ref of a fresh brand ──────────────────────────────────────────
//
// to() gives each of its sites a fresh brand, so the stable id refuses a Ref
// of that brand.  The recorder writes the erased brand at argument 1 of a
// Ref, so the schema hash and the protocol hash of a type that holds or names
// a Ref of a fresh brand are the hashes of the type with the Ref on the
// erased brand, also inside a Record.  A session refuses a payload that holds
// or names a borrow (Payload_Not_Owned), so the checks read the two hashes
// and send no message.

// A type that names a type and holds one number.
template <class Named>
struct NamesType {
    int value = 0;
};

namespace {

consteval bool hashes_a_ref_of_a_fresh_brand() {
    int const number = 6;
    auto branded = ::fixy::to(number);
    using Branded = decltype(branded);
    using Erased = decltype(::fixy::erase_brand(branded));
    static_assert(!::foundation::reflect::HasStableIdentity<Branded>,
                  "the brand of a site of to() is a closure, which has no stable id");
    static_assert(s::default_schema_hash<Erased> == s::SchemaHash{::foundation::reflect::stable_type_id(^^Erased)});
    static_assert(s::default_schema_hash<Branded> == s::default_schema_hash<Erased>);
    static_assert(s::default_schema_hash<NamesType<Branded>> == s::default_schema_hash<NamesType<Erased>>);
    static_assert(s::default_schema_hash<::fixy::Record<int, Branded>>
                  == s::default_schema_hash<::fixy::Record<int, Erased>>);
    static_assert(s::default_proto_hash<s::Send<NamesType<Branded>, s::End>>
                  == s::default_proto_hash<s::Send<NamesType<Erased>, s::End>>);
    return *branded == 6;
}
static_assert(hashes_a_ref_of_a_fresh_brand());

}  // namespace

// ── A keyed choice, and the replay of a choice ──────────────────────
//
// The two sides hold the labels in another order.  Each records the
// index of the branch in its own protocol and the label word of the
// branch, so the two logs agree on the label.

using KeyedAsk = s::Select<s::Send<s::PeerMsg<Carol, Yes, int>, s::End>, s::Send<s::PeerMsg<Carol, No, int>, s::End>>;
using KeyedHear = s::Offer<s::Recv<s::PeerMsg<Carol, No, int>, s::End>, s::Recv<s::PeerMsg<Carol, Yes, int>, s::End>>;
using PlainAsk = s::Select<s::Send<int, s::End>, s::Send<char, s::End>>;

namespace {

int check_keyed_recording() {
    Mailbox to_left;
    Mailbox to_right;
    s::SessionEventLog log_left;
    s::SessionEventLog log_right;
    auto left = s::mint_recorded_session(s::mint_session<KeyedAsk>(bg_ctx(), Port{&to_left, &to_right}),
                                         s::mint_session_event_writer(test_alloc(), log_left), kSelf, kPeer);
    auto right = s::mint_recorded_session(s::mint_session<KeyedHear>(bg_ctx(), Port{&to_right, &to_left}),
                                          s::mint_session_event_writer(test_alloc(), log_right), kPeer, kSelf);
    // A keyed message is its label word and then its value, so each side
    // stands at the value step of its branch.
    auto left_value = std::move(left).select<1>(push_label);
    static_assert(std::is_same_v<typename decltype(left_value)::protocol, s::Send<int, s::End>>);
    (void)std::move(left_value).send(8, push_int).close();
    if (to_right.slots.size() != 2)
        ::fixy::fatal("the keyed select did not put its label word and its value on the wire");
    int heard = 0;
    std::move(right).branch(pop_label, [&](auto right_value) {
        auto [value, right_end] = std::move(right_value).recv(pop_int);
        heard = value;
        (void)std::move(right_end).close();
    });
    if (heard != 8) return fail("the value of the keyed message did not reach the receiver");

    constexpr s::LabelWord no_word{s::branch_wire_word_v<KeyedAsk, 1>};
    if (log_left[0].op() != s::SessionOp::Select || log_left[0].branch_index() != s::BranchIndex{1}
        || log_left[0].label_word() != no_word)
        return fail("the keyed select did not record its index and its label word");
    if (log_right[0].op() != s::SessionOp::Offer || log_right[0].branch_index() != s::BranchIndex{0}
        || log_right[0].label_word() != no_word)
        return fail("the keyed offer did not record its own index and the label word");
    if (s::replayed_branch<KeyedAsk>(log_left[0]) != ::fixy::some(std::size_t{1})
        || s::replayed_branch<KeyedHear>(log_right[0]) != ::fixy::some(std::size_t{0}))
        return fail("a recorded keyed event did not replay against its own protocol");

    // An event with no label word does not replay against a keyed choice.  Nor does an event whose word names
    // another branch, nor an Offer against a Select.
    if (s::replayed_branch<KeyedAsk>(s::SessionEvent::select(kSelf, kPeer, s::BranchIndex{1})).is_some())
        return fail("an event with no label word replayed against a keyed choice");
    constexpr s::LabelWord yes_word{s::branch_wire_word_v<KeyedAsk, 0>};
    if (s::replayed_branch<KeyedAsk>(
            s::SessionEvent::select(kSelf, kPeer, s::BranchIndex{1}, s::DeliveryFate::Delivered, yes_word))
            .is_some())
        return fail("an event whose word names another branch replayed");
    if (s::replayed_branch<KeyedAsk>(log_right[0]).is_some()) return fail("an Offer event replayed against a Select");
    if (s::replayed_branch<KeyedAsk>(
            s::SessionEvent::select(kSelf, kPeer, s::BranchIndex{2}, s::DeliveryFate::Delivered, no_word))
            .is_some())
        return fail("an index past the last branch replayed");

    // A keyed Send step records a send of its label word, and its value step
    // records a send of the value.
    Mailbox step_out;
    Mailbox step_in;
    s::SessionEventLog log_step;
    using SayNo = s::Send<s::PeerMsg<Carol, No, int>, s::End>;
    auto stepper = s::mint_recorded_session(s::mint_session<SayNo>(bg_ctx(), Port{&step_in, &step_out}),
                                            s::mint_session_event_writer(test_alloc(), log_step), kSelf, kPeer);
    (void)std::move(stepper).send(push_label).send(9, push_int).close();
    static_assert(s::step_wire_word_v<SayNo> == s::branch_wire_word_v<KeyedAsk, 1>);
    if (step_out.slots.size() != 2
        || step_out.slots.remove(::fixy::index<0>()) != ::fixy::some(std::to_underlying(s::step_wire_word_v<SayNo>))
        || step_out.slots.remove(::fixy::index<0>()) != ::fixy::some(std::uint64_t{9}))
        return fail("the keyed step did not send the word of its label, which the wider Select sends for No, and "
                    "then its value");
    if (log_step.size() != 3 || log_step[0].op() != s::SessionOp::Send || log_step[1].op() != s::SessionOp::Send
        || log_step[1].payload_schema() != s::default_schema_hash<int>)
        return fail("the keyed step did not record a send of the label and a send of the value");

    // A positional choice replays an event with no word, and refuses one
    // with a word.
    if (s::replayed_branch<PlainAsk>(s::SessionEvent::select(kSelf, kPeer, s::BranchIndex{1}))
        != ::fixy::some(std::size_t{1}))
        return fail("a positional event did not replay");
    if (s::replayed_branch<PlainAsk>(
            s::SessionEvent::select(kSelf, kPeer, s::BranchIndex{1}, s::DeliveryFate::Delivered, no_word))
            .is_some())
        return fail("a positional choice replayed an event with a label word");
    return 0;
}

// ── A select over a pole of a log ───────────────────────────────────
//
// A select over a pole of a channel takes only no_label, and the recorder
// gives no_label itself to the inner handle.  The choice puts no word on the
// wire, so the event records it as delivered, with no label word.

struct RecordedLog {
    using value_type = int;
    struct ProducerEnd {
        using channel_type = RecordedLog;
        static constexpr s::Network session_network = s::Network::Local;
        [[no_unique_address]] s::MoveOnlyResource move_only{};
    };
    struct ConsumerEnd {
        using channel_type = RecordedLog;
        static constexpr s::Network session_network = s::Network::Local;
        [[no_unique_address]] s::MoveOnlyResource move_only{};
    };
};

int check_pole_select_recording() {
    s::SessionEventLog log;
    auto recorded = s::mint_recorded_session(
        s::SessionMintDoor::open_pole<s::DefaultAbandonmentPolicy>(bg_ctx(), RecordedLog::ProducerEnd{}),
        s::mint_session_event_writer(test_alloc(), log), kSelf, kPeer);
    auto at_end = std::move(recorded).select<1>(s::no_label);
    (void)std::move(at_end).close();
    if (log.size() != 2 || log[0].op() != s::SessionOp::Select || log[0].branch_index() != s::BranchIndex{1}
        || log[0].delivery_fate() != s::DeliveryFate::Delivered || log[0].label_word() != s::LabelWord{}
        || log[1].op() != s::SessionOp::Close)
        return fail("the select over a pole of a log did not record a delivered choice with no label word");
    return 0;
}

// The decoded send with an image and the decoded epoched hand-off, built in
// a constant evaluation.
constexpr s::SessionEvent kSendImageEvent = decoded_of(kSendImageBytes);
constexpr s::SessionEvent kEpochedEvent = decoded_of(kEpochedBytes);

// The two threshold lanes mean the image of a send and a receive, and the
// thresholds of an epoched hand-off.  Each reading has its accessor, and a
// read of the other reading ends the process.  Each read runs in a child
// through expect_dies.
int check_lane_readings() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::check::expect_dies(
        test, [] noexcept { static_cast<void>(s::SessionEvent::close(kSelf, kPeer).image_ref()); },
        ::fixy::TextView{"op_ == SessionOp::Send || op_ == SessionOp::Recv"});
    ::fixy::check::expect_dies(
        test, [] noexcept { static_cast<void>(kSendImageEvent.min_epoch()); },
        ::fixy::TextView{"session_op_is_epoched(op_)"});
    ::fixy::check::expect_dies(
        test, [] noexcept { static_cast<void>(kEpochedEvent.image_ref()); },
        ::fixy::TextView{"op_ == SessionOp::Send || op_ == SessionOp::Recv"});
    return 0;
}

}  // namespace

}  // namespace test_session_recording_types

using namespace test_session_recording_types;

int main() {
    if (const int rc = check_lane_readings(); rc != 0) return rc;
    if (const int rc = check_log_decode(); rc != 0) return rc;
    if (const int rc = check_log_steps(); rc != 0) return rc;
    if (const int rc = check_log_images(); rc != 0) return rc;
    if (const int rc = check_plain_recording(); rc != 0) return rc;
    if (const int rc = check_crash_recording(); rc != 0) return rc;
    if (const int rc = check_checkpoint_recording(); rc != 0) return rc;
    if (const int rc = check_pinned_roll_recording(); rc != 0) return rc;
    if (const int rc = check_handoff_recording(); rc != 0) return rc;
    if (const int rc = check_fresh_brand_recording(); rc != 0) return rc;
    if (const int rc = check_fresh_brand_share(); rc != 0) return rc;
    if (const int rc = check_keyed_recording(); rc != 0) return rc;
    if (const int rc = check_keyed_checkpoint(); rc != 0) return rc;
    if (const int rc = check_pole_select_recording(); rc != 0) return rc;
    return 0;
}
