// The replay of a recorded session (fixy/session/Replay.h): a session that a
// recorder wrote replays through its log, each step checks its event, a
// receive gives the value of the log, and a step that diverges ends the
// process with the place of its event.

#include "session_recording.h"

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/Replay.h>

#include <cstddef>
#include <cstdint>

namespace test_session_replay_types {

namespace s = ::fixy::session;
using test_session_recording_types::bg_ctx;
using test_session_recording_types::fail;
using test_session_recording_types::kPeer;
using test_session_recording_types::kSelf;
using test_session_recording_types::Mailbox;
using test_session_recording_types::pop_int;
using test_session_recording_types::pop_label;
using test_session_recording_types::pop_slot;
using test_session_recording_types::Port;
using test_session_recording_types::push_int;
using test_session_recording_types::push_label;
using test_session_recording_types::test_alloc;

// A payload of 61 bytes, so the fifth image of a run of them crosses the edge
// of the first segment of the images, which holds 256 bytes.  Its schema hash
// is a stable id, so it has external linkage.
inline constexpr std::size_t kBlockBytes = 61;
struct[[= ::fixy::derive_protocol{}]] Block {
    ::fixy::FixedArray<std::uint8_t, kBlockBytes> bytes{};
};

// A payload whose byte can name no value.  Its schema hash is a stable id too.
enum class Phase : std::uint8_t {
    forward = 1,
    backward = 2
};

namespace {

// The block of a place in the run: each byte differs from the bytes of the
// blocks at the other places.
[[nodiscard]] Block block_of(std::size_t index) noexcept {
    Block block{};
    for (std::size_t place = 0; place < kBlockBytes; ++place)
        block.bytes.set(::fixy::Index<kBlockBytes>::check(place).expect("a place of the block"),
                        static_cast<std::uint8_t>((index * 67 + place) & 0xFFU));
    return block;
}

// The wire carries the place of a block, and the read builds the block.
inline constexpr auto pop_block = [](Port const& port) noexcept -> ::fixy::Option<Block> {
    return pop_slot(port).match([](std::uint64_t slot) noexcept { return ::fixy::some(block_of(slot)); },
                                []() noexcept { return ::fixy::Option<Block>{}; });
};

inline constexpr std::size_t kBlockCount = 5;
using BlockProto = s::Recv<Block, s::Recv<Block, s::Recv<Block, s::Recv<Block, s::Recv<Block, s::End>>>>>;

// The protocol of the plain session: a send, an offer, and a receive in the
// first branch.
using PlainProto = s::Send<int, s::Offer<s::Recv<int, s::End>, s::End>>;

// Records the plain session into the log: it sends 5, the peer picks the
// first branch, and the session receives 9.
void record_plain(s::SessionEventLog& log) noexcept {
    Mailbox to_self;
    Mailbox to_peer;
    auto handle = s::mint_recorded_session(s::mint_session<PlainProto>(bg_ctx(), Port{&to_self, &to_peer}),
                                           s::mint_session_event_writer(test_alloc(), log), kSelf, kPeer);
    auto waiting = std::move(handle).send(5, push_int);
    // The peer writes the first branch and 9 to the mailbox of the session.
    Port peer{&to_peer, &to_self};
    int nine = 9;
    static_cast<void>(push_label(peer, s::LabelWord{0}));
    static_cast<void>(push_int(peer, nine));
    std::move(waiting).branch(pop_label, [](auto branch) noexcept {
        if constexpr (std::is_same_v<typename decltype(branch)::protocol, s::Recv<int, s::End>>) {
            auto [value, at_end] = std::move(branch).recv(pop_int);
            static_cast<void>(value);
            static_cast<void>(std::move(at_end).close());
        } else {
            static_cast<void>(std::move(branch).close());
        }
    });
}

// Replays the plain session with the payload sent, and gives the value that
// the receive gave, or -1 when the replay took the second branch.
[[nodiscard]] int replay_plain(s::SessionEventLog const& log, int sent, bool& is_at_end) noexcept {
    auto replayed = s::mint_replayed_session<PlainProto>(bg_ctx(), s::ReplayCursor{log}, kSelf, kPeer);
    int got = -1;
    std::move(replayed).send(sent).branch([&got, &is_at_end](auto branch) noexcept {
        if constexpr (std::is_same_v<typename decltype(branch)::protocol, s::Recv<int, s::End>>) {
            auto [value, at_end] = std::move(branch).recv();
            got = value;
            is_at_end = std::move(at_end).close().is_at_end();
        } else {
            is_at_end = std::move(branch).close().is_at_end();
        }
    });
    return got;
}

int check_plain_replay() {
    s::SessionEventLog log;
    record_plain(log);
    bool is_at_end = false;
    if (replay_plain(log, 5, is_at_end) != 9) return fail("the replay did not give the received value of the log");
    if (!is_at_end) return fail("the replay did not take each event of the log");
    return 0;
}

// Records the receives of the blocks, and replays them.  The image of the
// block at the place 4 lies across the edge of the first segment.
template <typename Handle>
void receive_blocks(Handle handle) noexcept {
    if constexpr (std::is_same_v<typename Handle::protocol, s::End>) {
        static_cast<void>(std::move(handle).close());
    } else {
        auto [value, next] = std::move(handle).recv(pop_block);
        static_cast<void>(value);
        receive_blocks(std::move(next));
    }
}

template <typename Handle>
[[nodiscard]] bool replay_blocks(Handle handle, std::size_t index) noexcept {
    if constexpr (std::is_same_v<typename Handle::protocol, s::End>) {
        return std::move(handle).close().is_at_end();
    } else {
        auto [value, next] = std::move(handle).recv();
        bool const is_same = value.bytes == block_of(index).bytes;
        // The replay takes each step, so each handle of the session is
        // consumed, and then the result names each block.
        bool const is_rest_same = replay_blocks(std::move(next), index + 1);
        return is_same && is_rest_same;
    }
}

int check_images_across_an_edge() {
    s::SessionEventLog log;
    Mailbox to_self;
    Mailbox to_peer;
    // The peer writes the place of each block to the mailbox of the session.
    Port peer{&to_peer, &to_self};
    for (int index = 0; index < static_cast<int>(kBlockCount); ++index)
        static_cast<void>(push_int(peer, index));
    receive_blocks(s::mint_recorded_session(s::mint_session<BlockProto>(bg_ctx(), Port{&to_self, &to_peer}),
                                            s::mint_session_event_writer(test_alloc(), log), kSelf, kPeer));
    if (log.images().size() != kBlockBytes * kBlockCount) return fail("the log did not hold the image of each block");
    if (log.images().window(4 * kBlockBytes, kBlockBytes).is_some())
        return fail("no image lies across the edge of the first segment");
    auto replayed = s::mint_replayed_session<BlockProto>(bg_ctx(), s::ReplayCursor{log}, kSelf, kPeer);
    if (!replay_blocks(std::move(replayed), 0)) return fail("the replay did not give each recorded block");
    return 0;
}

// The wire carries the byte of a bool or of a phase.
inline constexpr auto pop_bool = [](Port const& port) noexcept -> ::fixy::Option<bool> {
    return pop_slot(port).match([](std::uint64_t slot) noexcept { return ::fixy::some(slot != 0); },
                                []() noexcept { return ::fixy::Option<bool>{}; });
};
inline constexpr auto pop_phase = [](Port const& port) noexcept -> ::fixy::Option<Phase> {
    return pop_slot(port).match(
        [](std::uint64_t slot) noexcept {
            return ::fixy::enum_from<Phase>(::fixy::wrapping_narrow<std::uint8_t>(slot));
        },
        []() noexcept { return ::fixy::Option<Phase>{}; });
};
using MarksProto = s::Recv<bool, s::Recv<Phase, s::End>>;

// Records a true bool and the phase backward, and replays them.
int check_replay_of_marks() {
    s::SessionEventLog log;
    Mailbox to_self;
    Mailbox to_peer;
    Port peer{&to_peer, &to_self};
    int one = 1;
    int two = 2;
    static_cast<void>(push_int(peer, one));
    static_cast<void>(push_int(peer, two));
    auto handle = s::mint_recorded_session(s::mint_session<MarksProto>(bg_ctx(), Port{&to_self, &to_peer}),
                                           s::mint_session_event_writer(test_alloc(), log), kSelf, kPeer);
    auto [is_set, at_phase] = std::move(handle).recv(pop_bool);
    auto [phase, at_end] = std::move(at_phase).recv(pop_phase);
    static_cast<void>(std::move(at_end).close());
    if (!is_set || phase != Phase::backward) return fail("the session did not receive the two marks");

    auto replayed = s::mint_replayed_session<MarksProto>(bg_ctx(), s::ReplayCursor{log}, kSelf, kPeer);
    auto [is_set_again, at_phase_again] = std::move(replayed).recv();
    auto [phase_again, at_end_again] = std::move(at_phase_again).recv();
    bool const is_at_end = std::move(at_end_again).close().is_at_end();
    if (is_set_again != is_set || phase_again != phase) return fail("the replay did not give the recorded marks");
    if (!is_at_end) return fail("the replay of the marks did not take each event of the log");
    return 0;
}

// Replays one receive of a payload of one byte that names no value of it.
template <typename Payload>
void replay_byte_of_no_value() noexcept {
    s::SessionEventLog log;
    s::SessionEventWriter writer = s::mint_session_event_writer(test_alloc(), log);
    ::fixy::FixedArray<std::byte, 1> const three{std::byte{3}};
    writer.record_now(s::SessionEvent::recv(kSelf, kPeer, s::default_schema_hash<Payload>, s::PayloadHash{123}),
                      three.view());
    using Once = s::Recv<Payload, s::End>;
    auto replayed = s::mint_replayed_session<Once>(bg_ctx(), s::ReplayCursor{log}, kSelf, kPeer);
    static_cast<void>(std::move(replayed).recv());
}

// The protocol of the select: the second branch sends one int.
using SelectProto = s::Select<s::End, s::Send<int, s::End>>;

void record_select(s::SessionEventLog& log) noexcept {
    Mailbox to_self;
    Mailbox to_peer;
    auto handle = s::mint_recorded_session(s::mint_session<SelectProto>(bg_ctx(), Port{&to_self, &to_peer}),
                                           s::mint_session_event_writer(test_alloc(), log), kSelf, kPeer);
    static_cast<void>(std::move(handle).select<1>(push_label).send(7, push_int).close());
}

int check_select_replay() {
    s::SessionEventLog log;
    record_select(log);
    auto replayed = s::mint_replayed_session<SelectProto>(bg_ctx(), s::ReplayCursor{log}, kSelf, kPeer);
    if (!std::move(replayed).select<1>().send(7).close().is_at_end())
        return fail("the replay of the select did not take each event");
    return 0;
}

// Each divergence ends the process with the place of its event and its
// kind.  Each runs in a child through expect_dies.
int check_divergences() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    // A changed payload stops the replay at the send, the first event.
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            s::SessionEventLog log;
            record_plain(log);
            bool is_at_end = false;
            static_cast<void>(replay_plain(log, 6, is_at_end));
        },
        ::fixy::TextView{"at the event 0 of the log: the digest of the payload differs from the digest in the log"});
    // A log with no event ends the replay at its first step.
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            s::SessionEventLog log;
            bool is_at_end = false;
            static_cast<void>(replay_plain(log, 5, is_at_end));
        },
        ::fixy::TextView{"at the event 0 of the log: the log holds no more event"});
    // The other branch of the select is another branch lane.
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            s::SessionEventLog log;
            record_select(log);
            auto replayed = s::mint_replayed_session<SelectProto>(bg_ctx(), s::ReplayCursor{log}, kSelf, kPeer);
            static_cast<void>(std::move(replayed).select<0>().close());
        },
        ::fixy::TextView{"at the event 0 of the log: the event records another fate, branch, label word"});
    // A receive where the log holds a send.
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            s::SessionEventLog log;
            record_select(log);
            using Wrong = s::Recv<int, s::End>;
            auto replayed = s::mint_replayed_session<Wrong>(bg_ctx(), s::ReplayCursor{log}, kSelf, kPeer);
            static_cast<void>(std::move(replayed).recv());
        },
        ::fixy::TextView{"at the event 0 of the log: the log holds another kind of step"});
    // A receive whose image does not hash to the digest of its event.
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            s::SessionEventLog log;
            s::SessionEventWriter writer = s::mint_session_event_writer(test_alloc(), log);
            ::fixy::FixedArray<std::byte, 4> const nine{std::byte{9}, std::byte{0}, std::byte{0}, std::byte{0}};
            writer.record_now(s::SessionEvent::recv(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{123}),
                              nine.view());
            using Once = s::Recv<int, s::End>;
            auto replayed = s::mint_replayed_session<Once>(bg_ctx(), s::ReplayCursor{log}, kSelf, kPeer);
            static_cast<void>(std::move(replayed).recv());
        },
        ::fixy::TextView{"at the event 0 of the log: the digest of the decoded image differs"});
    // A receive whose event holds no image.
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            s::SessionEventLog log;
            s::SessionEventWriter writer = s::mint_session_event_writer(test_alloc(), log);
            writer.record_now(s::SessionEvent::recv(kSelf, kPeer, s::default_schema_hash<int>, s::PayloadHash{123}));
            using Once = s::Recv<int, s::End>;
            auto replayed = s::mint_replayed_session<Once>(bg_ctx(), s::ReplayCursor{log}, kSelf, kPeer);
            static_cast<void>(std::move(replayed).recv());
        },
        ::fixy::TextView{"at the event 0 of the log: the event holds no image of its payload"});
    // A bool of the byte 3, and a phase of a byte that names no phase.
    ::fixy::TextView const no_value{"at the event 0 of the log: the image holds no value of its payload type"};
    ::fixy::check::expect_dies(test, [] noexcept { replay_byte_of_no_value<bool>(); }, no_value);
    ::fixy::check::expect_dies(test, [] noexcept { replay_byte_of_no_value<Phase>(); }, no_value);
    return 0;
}

}  // namespace

}  // namespace test_session_replay_types

using namespace test_session_replay_types;

int main() {
    if (const int rc = check_plain_replay(); rc != 0) return rc;
    if (const int rc = check_images_across_an_edge(); rc != 0) return rc;
    if (const int rc = check_replay_of_marks(); rc != 0) return rc;
    if (const int rc = check_select_replay(); rc != 0) return rc;
    if (const int rc = check_divergences(); rc != 0) return rc;
    return 0;
}
