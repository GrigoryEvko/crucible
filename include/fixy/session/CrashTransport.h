#pragma once

// Crash transport: one decorator that runs a session handle under the
// crash-stop semantics of fixy/session/Crash.h.
//
// CrashWatched<Handle, Self, Peer, Reliable, Ctx> wraps any session
// handle, and keeps the context of its mint.  Each operation forwards to
// the handle and wraps the successor, so the crash semantics hold at every
// step.  The operations follow LMCS 2025 Fig. 4:
//
//   send, select  If the peer has crashed, the message is lost (rule
//                 r-send-↯).  The decorator does not call the transport.
//                 A payload that was not delivered comes back to the
//                 caller.  A payload that carries a permission needs a
//                 transport that refuses at the write, because the peer
//                 can crash after the check and before the write.
//   branch        The decorator polls for a label.  If the peer has
//                 crashed and no message from the peer is left, it takes
//                 the crash branch (rule r-rcv-⊙).  A message that arrived
//                 before the crash is delivered first.
//   recv          A crash branch head Recv<Crash<Peer>, K> gives the
//                 crash record from the detector.  Any other reception
//                 reads with no wait and watches the peer between reads.
//                 The mint proved that such a reception is from a reliable
//                 peer, or is the payload of a label that already arrived,
//                 so a crash there has no branch to take, and the wait
//                 ends the process with a diagnostic.
//   crash         The local endpoint stops (rule r-↯).  Only a role
//                 outside the reliable set may do this.  The peer learns
//                 of it through the cell that the call marks.  A crash
//                 never falls between a label and the payload of its
//                 branch, because the two are one message.
//
// The handle records where it stands inside a message: a label whose
// branch opens with a send or a reception leaves the payload still to
// go.  The position is a type, so crash() refuses the split at compile
// time, and recv() knows which role sends the payload it waits for.
//
// Every read and every poll returns a fixy::Option.  A transport that
// returns the value itself waits inside the transport, where no crash is
// seen, so the exact return type refuses it.
//
// The detector is a CrashCell<Sender, Receiver>.  One cell watches one
// pair: the crash of Sender as Receiver learns it, and the messages of
// Sender to Receiver.  The session of Sender writes the count of those
// messages into the cell, through the CrashWriter that its mint consumed.
// The report of a crash comes from the one CrashReporter of the cell, held
// by the Keeper's failure detector, or from the endpoint itself when it
// crashes.  The session of Receiver reads the cell.
//
// ── The witness of a crash ──────────────────────────────────────────
//
// A crash report carries the number of messages that the peer sent on
// the session before it stopped.  The decorator counts the messages it
// receives.  A positional label with the payload of its branch counts as
// one, and a keyed label with the value of its payload counts as one.
// Rule r-rcv-⊙ (LMCS 2025, Fig. 4) takes the crash branch when the peer
// has crashed and no message of the peer is left in the queue.  The count
// makes "no message left" a fact the decorator checks: when the received
// count reaches the reported count, the queue is empty, and a message
// that the transport reports past that point was never sent.  The
// decorator refuses such a message and takes the crash branch.  While the
// received count is below the reported count, a message is still owed,
// and the decorator waits for it instead of taking the crash branch.
//
// The count has one source: the endpoint that sent the messages.  The
// cell holds it in one word, and the session adds one to the word with
// one read-modify-write after each message that it finished.  A report
// reads the count from that word, so neither the failure detector nor a
// transport chooses it, and the transport cannot write the witness at all.
//
// The model is crash-stop, and the report is a fence.  A failure detector
// can report an endpoint that is still alive.  The report sets a fence
// bit in the count word with one fetch_or, and publishes the count that
// the same operation read.  The session reads the bit from the result of
// each add.  A message that it finished after the fence is past the
// reported count.  A peer that had not received it before the report
// refuses it, and the session ends the process with
// Crash_Endpoint_Reported, so no endpoint goes on after its report.  A
// peer that received it before the report has a count above the reported
// count, and it takes the crash branch at its next reception.  The add is
// one locked operation for each message, on a crash-watched session only.
//
// A message counts when it is whole.  A label whose branch opens with a
// send, and a keyed label word with a value, are half of their message,
// and the send of the payload counts it.  A report between the label and
// the payload did not count the message of the label.  The count after the
// payload reads the fence, so the session stops there, and the peer takes
// its crash branch: the label and the payload that the transport reports
// are past the count.
//
// A keyed message names its receiver, and a protocol can send to a
// reliable third role as well as to the channel peer.  So the session
// holds one cell for each pair of this endpoint and a receiver, and a
// message counts in the cell of its own receiver.  The type of a cell
// names its pair, and the mint takes the cell of the pair of the peer and
// this endpoint, the writer of the pair of this endpoint and the peer, and
// the writer of the pair of this endpoint and the third role.  A third
// role that watches this endpoint reads the cell of its own pair, which
// counts the messages to it and no others.
//
// A send to the peer reads the cell of the peer, and a message to a
// crashed peer is lost.  A third role is reliable, as the crash walk
// demands of each role that the protocol names, so a send to it reads no
// crash and its message always goes.
//
// A report on any pair cell of this endpoint fences the endpoint.  The
// count of the next message that it finishes, to either receiver, reads
// the fence of the cell of that receiver and the report of the other pair
// cell, and stops the process.  A report fences each pair cell that it
// writes, and the failure detector reports an endpoint on each of its pair
// cells.
//
// ── One class for every head ────────────────────────────────────────
//
// One class handles every head, and the crash branch is what runs on a
// crash.  The one crash walk that gates the mint refuses a combinator
// that it does not know.
//
// ── What the transport is trusted with ──────────────────────────────
//
// After a crash, the witness bounds what the transport can report: no
// message past the reported count reaches the endpoint.  Before the
// crash is reported, a message is only what the transport says it is,
// and a transport that invents messages then is Byzantine, which the
// crash-stop model excludes.  Two trusts stay.  A trying write returns
// false when the queue of the peer is closed: a write that the transport
// reports as taken and that the peer never reads is the loss that rule
// r-↯ defines for a queue into a crashed peer, so the report and the loss
// look the same.  And the transport delivers a label and the payload of
// its branch together: a split shows as Crash_Splits_A_Message.  A
// transport that shows a label to the peer before its payload breaks this
// trust.  If the peer reads that label, and the sender then dies before
// the payload, the peer ends with Crash_Splits_A_Message.
//
// Every transport of a crash session returns at once.  A write tries, and
// a read polls, so every wait of the decorator is its own wait through the
// watch of fixy/session/Watch.h, and a crash ends it.
//
// A payload that the transport took before the crash and that the peer
// never read is lost with the queue of the peer (rule r-↯ makes that
// queue unavailable).  A transport that drains a closed queue back to its
// senders returns such payloads too.

#include <fixy/session/Crash.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Armed.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/MustBeGiven.h>
#include <foundation/core/Record.h>
#include <foundation/core/Report.h>
#include <foundation/core/Values.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

// The row-hash identity of a crash-watched handle, declared and never
// defined.  foundation/diag/RowHash.h folds it with the inner handle, so
// a crash-watched handle and the plain handle that it wraps take two
// cache slots.
namespace fixy::row_discipline {
template <typename Self, typename Peer, typename Reliable, typename Position>
struct crash_watched;
}  // namespace fixy::row_discipline

namespace fixy::session {

// ── The crash detector cell ──────────────────────────────────────────

// The number of messages that one endpoint sent to its peer on one
// session.  A label and the payload of its branch count as one message.
enum class MessageCount : std::uint64_t {
};

// What a crash report says: how the peer stopped, and how many messages
// it sent before it stopped.
struct CrashWitness {
    CrashCause cause = CrashCause::Unknown;
    MessageCount messages_sent{};
};

class CrashReporter;
template <typename Sender, typename Receiver>
class CrashWriter;
template <typename Sender, typename Receiver>
class CrashCell;
class CrashSessionDoor;

// The receiver of a crash session that sends to no role but its channel
// peer.  The writer of a pair with this receiver names no cell, and the
// mint takes it in place of the writer of a third pair.
struct NoThirdRole {};

// The two roles of a crash cell: the endpoint that sends, and the
// endpoint that receives and reads the cell.  A role is not its own peer,
// and NoThirdRole is no role.
template <typename Sender, typename Receiver>
concept CrashPairRoles =
    !std::is_same_v<Sender, Receiver> && !std::is_same_v<Sender, NoThirdRole> && !std::is_same_v<Receiver, NoThirdRole>;

// The part of a pair cell that names no role.  Only CrashCell builds one,
// so each core is the core of one pair.  It has two words, each on its own
// cache line.
//
//   - The report: the cause in the top byte, the message count in the low
//     56 bits, or all ones while the sender is alive.  A cause is at most
//     crash_cause_top_value, so no report is all ones.  The report is one
//     compare-and-swap, so the first report wins whole, and a reader never
//     sees the cause of one report beside the count of another.
//   - The count: the messages that the sender finished sending to the
//     receiver, in the low 56 bits, and the fence bit in the top bit.  Only
//     the session of the sender adds to it, and a report sets the fence
//     (the witness of a crash, above).
class CrashCellCore : public ::foundation::Pinned<CrashCellCore> {
    static constexpr std::uint64_t alive_state = ~std::uint64_t{0};
    static constexpr unsigned count_bits = 56;
    static constexpr std::uint64_t count_mask = (std::uint64_t{1} << count_bits) - 1;
    static constexpr std::uint64_t fence_bit = std::uint64_t{1} << 63;

    // The cells of the Atomic family (foundation/core/Atomic.h), so a model
    // check of the family reaches the report, the count and the two claims.
    alignas(64)::foundation::core::Atomic<std::uint64_t> state_{alive_state};
    // Set when the one reporter of this cell is minted.
    ::foundation::core::Atomic<bool> has_reporter_{false};
    alignas(64)::foundation::core::Atomic<std::uint64_t> sent_{std::uint64_t{0}};
    // Set when the one writer of this cell is minted.
    ::foundation::core::Atomic<bool> has_writer_{false};

    friend class CrashReporter;
    template <typename Sender, typename Receiver>
    friend class CrashWriter;
    template <typename Sender, typename Receiver>
    friend class CrashCell;
    friend class CrashSessionDoor;

    constexpr CrashCellCore() noexcept = default;

    // Sets the fence and publishes the count that the fence read.  Returns
    // true when this report is the first.
    bool publish_(CrashCause cause) noexcept {
        const std::uint64_t counted = sent_.fetch_or_acq_rel(fence_bit) & count_mask;
        const std::uint64_t packed = (std::uint64_t{static_cast<std::uint8_t>(cause)} << count_bits) | counted;
        return state_.cas_acq_rel(alive_state, packed).is_ok();
    }

    // Counts one more finished message.  Returns false when a report set
    // the fence before this message, so the message is past the count that
    // the receiver reads.
    [[nodiscard]] bool count_one_sent_() noexcept {
        const std::uint64_t before = sent_.fetch_add_acq_rel(1);
        CRUCIBLE_FATAL_INVARIANT((before & count_mask) != count_mask);
        return (before & fence_bit) == 0;
    }

public:
    // The largest message count a report can carry.
    static constexpr std::uint64_t max_message_count = count_mask;

    // User-provided, so the core is not trivially copyable.  GCC counts a
    // class whose copies are all deleted as trivially copyable, and
    // std::bit_cast or std::start_lifetime_as would then build a core with
    // no constructor.
    constexpr ~CrashCellCore() noexcept {}

    [[nodiscard]] bool has_crashed() const noexcept { return state_.load_acquire() != alive_state; }

    // The report, or no value while the endpoint is alive.  Only the
    // reporter and the crash of the endpoint write the state, their
    // preconditions keep the cause inside CrashCause, and the count is 56
    // bits wide, so the decode is total over what can be read.
    [[nodiscard]] ::fixy::Option<CrashWitness> witness() const noexcept {
        const std::uint64_t state = state_.load_acquire();
        if (state == alive_state) return ::fixy::none;
        return ::fixy::some(
            CrashWitness{static_cast<CrashCause>(state >> count_bits), static_cast<MessageCount>(state & count_mask)});
    }

    [[nodiscard]] ::fixy::Option<CrashCause> crash_cause() const noexcept {
        return witness().map([](CrashWitness report) noexcept { return report.cause; });
    }
};

// The cell of one pair: the crash of Sender as Receiver learns it, and the
// count of the messages of Sender to Receiver.  The session of Sender
// counts into it, and the session of Receiver reads it.  The type names the
// pair, so a session cannot read the cell of a pair that is not its own.
template <typename Sender, typename Receiver>
class CrashCell final : public CrashCellCore {
    static_assert(CrashPairRoles<Sender, Receiver>,
                  "fixy::session::diagnostic [Crash_Cell_Roles]: CrashCell<Sender, Receiver>: the two roles of a "
                  "crash cell are the same role, or one of them is NoThirdRole.  A cell watches the messages of "
                  "one endpoint to another.");

public:
    using sender_role = Sender;
    using receiver_role = Receiver;

    constexpr CrashCell() noexcept = default;
};

namespace detail::crash_transport {

[[noreturn]] [[gnu::cold, gnu::noinline]] inline void abort_on_second_reporter() noexcept {
    ::foundation::core::fatal("fixy::session: diagnostic [Crash_Reporter_Twice]: a crash reporter was minted for a "
                              "cell that already has one.  A cell has one reporter.  Give the one reporter to the "
                              "failure detector.");
}

[[noreturn]] [[gnu::cold, gnu::noinline]] inline void abort_on_second_writer() noexcept {
    ::foundation::core::fatal("fixy::session: diagnostic [Crash_Writer_Twice]: a crash writer was minted for a cell "
                              "that already has one.  One cell watches one endpoint, and only the session of that "
                              "endpoint counts its messages.  Give each crash session a cell of its own.");
}

[[noreturn]] [[gnu::cold, gnu::noinline]] inline void abort_on_moved_writer() noexcept {
    ::foundation::core::fatal("fixy::session: diagnostic [Crash_Writer_Moved_From]: mint_crash_session took a crash "
                              "writer that names no cell, because a move took its cell before.  Pass the writer that "
                              "mint_crash_writer gave, by move, to one mint.");
}

[[noreturn]] [[gnu::cold, gnu::noinline]] inline void abort_on_reported_endpoint() noexcept {
    ::foundation::core::fatal("fixy::session: diagnostic [Crash_Endpoint_Reported]: this endpoint finished a message "
                              "after a report of its crash on one of its pair cells.  The report is a fence: the "
                              "receiver reads the count of messages that the report took, and it never takes a "
                              "message past it.  Under crash-stop a reported endpoint does not go on, so the process "
                              "stops.");
}

}  // namespace detail::crash_transport

// The one reporter of one cell.  Only mint_crash_reporter builds it, and
// each cell has one, so a transport that holds the cell cannot write a
// report: it would need the reporter, and the reporter is held by the
// failure detector.  A report consumes the reporter, because an endpoint
// crashes once.  It carries no count: the cell reads the count that the
// session of the sender wrote.  The failure detector holds one reporter
// for each pair cell of an endpoint.
//
// The move constructor is user-provided, so the class is not trivially
// copyable and std::bit_cast cannot build one.  It has no trivial
// constructor, so it is not an implicit-lifetime type and no lifetime
// start over bytes can make one.
class [[nodiscard]] CrashReporter {
    CrashCellCore* cell_ = nullptr;

    explicit CrashReporter(CrashCellCore& cell) noexcept : cell_{&cell} {}

    friend CrashReporter mint_crash_reporter(CrashCellCore& cell) noexcept;

public:
    CrashReporter(CrashReporter&& other) noexcept : cell_{::foundation::core::exchange(other.cell_, nullptr)} {}
    CrashReporter(const CrashReporter&) = delete("a cell has one reporter, so a report has one author");
    CrashReporter& operator=(const CrashReporter&) = delete("a cell has one reporter, so a report has one author");
    CrashReporter& operator=(CrashReporter&&) = delete("a reporter names one cell for its whole life");
    ~CrashReporter() = default;

    // Publishes the crash with its cause and the count that the session of
    // the sender wrote, and fences the count.  Returns true when this is
    // the first report of the cell.
    bool report(CrashCause cause) && noexcept {
        CRUCIBLE_PRE(cell_ != nullptr);
        CRUCIBLE_PRE(static_cast<std::uint8_t>(cause) <= crash_cause_top_value);
        CrashCellCore* const cell = ::foundation::core::exchange(cell_, nullptr);
        return cell->publish_(cause);
    }

private:
    [[nodiscard]] static bool claim_(CrashCellCore& cell) noexcept {
        return !cell.has_reporter_.exchange_acq_rel(true);
    }
};

// The one writer of the count of one pair cell.  Only mint_crash_writer
// builds it, and each cell has one.  mint_crash_session takes it by value,
// so no two sessions count into one cell: the writer is move-only, and a
// writer that a move emptied stops the mint with Crash_Writer_Moved_From.
// The type names the pair, so the mint takes the writer of each pair of
// its own endpoint and no other.  The writer of a pair with NoThirdRole is
// the one writer that names no cell, and anyone can build it.
template <typename Sender, typename Receiver>
class [[nodiscard]] CrashWriter {
    CrashCellCore* cell_ = nullptr;

    explicit CrashWriter(CrashCellCore& cell) noexcept : cell_{&cell} {}

    template <typename S, typename R>
        requires CrashPairRoles<S, R>
    friend auto mint_crash_writer(CrashCell<S, R>& cell) noexcept -> CrashWriter<S, R>;
    friend class CrashSessionDoor;

public:
    using sender_role = Sender;
    using receiver_role = Receiver;

    constexpr CrashWriter() noexcept
        requires std::is_same_v<Receiver, NoThirdRole>
    = default;
    CrashWriter(CrashWriter&& other) noexcept : cell_{::foundation::core::exchange(other.cell_, nullptr)} {}
    CrashWriter(const CrashWriter&) = delete("one session counts into a cell, so the cell has one writer");
    CrashWriter& operator=(const CrashWriter&) = delete("one session counts into a cell, so the cell has one writer");
    CrashWriter& operator=(CrashWriter&&) = delete("a writer names one cell for its whole life");
    ~CrashWriter() = default;

private:
    [[nodiscard]] static bool claim_(CrashCellCore& cell) noexcept { return !cell.has_writer_.exchange_acq_rel(true); }
};

// Mints the one writer of a pair cell.  A second mint for the same cell
// ends the process with Crash_Writer_Twice.
template <typename Sender, typename Receiver>
    requires CrashPairRoles<Sender, Receiver>
[[nodiscard]] inline auto mint_crash_writer(CrashCell<Sender, Receiver>& cell) noexcept
    -> CrashWriter<Sender, Receiver> {
    if (!CrashWriter<Sender, Receiver>::claim_(cell)) [[unlikely]]
        detail::crash_transport::abort_on_second_writer();
    return CrashWriter<Sender, Receiver>{cell};
}

template <typename Sender, typename Receiver>
void mint_crash_writer(const CrashCell<Sender, Receiver>&) noexcept = delete(
    "[Crash_Writer_From_Const_Cell] a const cell is a view of the detector, and a view gives no right to count "
    "the messages of an endpoint.  Mint the writer from the cell of the pair of this endpoint and its receiver.");

// Mints the one reporter of a cell.  A second mint for the same cell
// ends the process with Crash_Reporter_Twice.
[[nodiscard]] inline CrashReporter mint_crash_reporter(CrashCellCore& cell) noexcept {
    if (!CrashReporter::claim_(cell)) [[unlikely]]
        detail::crash_transport::abort_on_second_reporter();
    return CrashReporter{cell};
}

// A const cell is the survivor's view of the detector.  It gives no right
// to report.
void mint_crash_reporter(const CrashCellCore&) noexcept = delete(
    "[Crash_Reporter_From_Const_Cell] a const cell is a view of the detector, and a view gives no right to "
    "report a crash.  Mint the reporter from the cell that the failure detector owns.");

namespace detach_reason {

// The local endpoint stopped under crash-stop semantics.  The peer
// learns of it through its detector.
struct LocalCrashStop : tag_base {};

}  // namespace detach_reason

// ── The sender watch ─────────────────────────────────────────────────
//
// One cell watches one role.  The crash walk of fixy/session/Crash.h
// refuses a protocol that names an unreliable role other than the watched
// peer: the sender of an Offer, or the role of a keyed step.

namespace detail::crash_transport {

// The role that a keyed step names: the sender of a keyed reception, and
// the receiver of a keyed send.  A step that names no role is a step with
// the channel peer.  The mint admits the named role only when it is the
// peer or reliable.
[[nodiscard]] consteval std::meta::info role_of_step(std::meta::info step, std::meta::info peer) {
    const std::meta::info role =
        crash::named_role(crash::tr::decompose(protocol_registry, crash::tr::strip_wrappers(protocol_registry, step)));
    return role == std::meta::info{} ? peer : role;
}

template <typename P, typename Peer>
using keyed_sender_t = typename[:role_of_step(^^P, ^^Peer):];

template <typename P, typename Peer>
using keyed_receiver_t = typename[:role_of_step(^^P, ^^Peer):];

// The role other than the channel peer that a send of the protocol names:
// the receiver of a keyed send, or of a branch of a keyed Select.  The null
// reflection when the protocol sends to no such role.  The context is the
// channel peer.  The fold reads the spine of the protocol, as the walks of
// fixy/session/Flow.h do, and it gives the first such role of a walk that
// reads a node first, then its continuation, then each branch.  Admission
// refuses a local type that names two roles (NamesAtMostOnePeer of
// fixy/session/Admission.h), so the protocol names one such role at most.
struct third_receiver_algebra {
    using result = std::meta::info;
    using context = std::meta::info;

    template <class Child>
    consteval result terminal(const crash::tr::node&, context, const Child&) const {
        return {};
    }
    template <class Child>
    consteval result back(const crash::tr::node&, context, const Child&) const {
        return {};
    }
    template <class Child>
    consteval result step(const crash::tr::node& view, context channel_peer, const Child& child) const {
        if (view.entry.direction == crash::tr::polarity::output) {
            const std::meta::info role = crash::named_role(view);
            if (role != std::meta::info{} && std::meta::dealias(role) != channel_peer) return std::meta::dealias(role);
        }
        return child(view.next, channel_peer);
    }
    template <class Child>
    consteval result choice(const crash::tr::node& view, context channel_peer, const Child& child) const {
        for (const std::meta::info branch : view.branches) {
            const std::meta::info found = child(branch, channel_peer);
            if (found != std::meta::info{}) return found;
        }
        return {};
    }
    template <class Child>
    consteval result binder(const crash::tr::node& view, context channel_peer, const Child& child) const {
        return child(view.next, channel_peer);
    }
    template <class Child>
    consteval result wrapper(const crash::tr::node& view, context channel_peer, const Child& child) const {
        return child(view.next, channel_peer);
    }
    template <class Child>
    consteval result marker(const crash::tr::node& view, context channel_peer, const Child& child) const {
        return child(view.next, channel_peer);
    }
    template <class Child>
    consteval result named(const crash::tr::node& view, context channel_peer, const Child& child) const {
        return child(view.next, channel_peer);
    }
    consteval result unregistered(const crash::tr::node&, context) const { return {}; }
};

// Complexity: one fold, linear in the distinct nodes of the protocol.
[[nodiscard]] consteval std::meta::info third_receiver_of(std::meta::info proto, std::meta::info peer) {
    ::fixy::session::detail::require_acyclic_names(proto);
    return crash::tr::fold(protocol_registry, proto, third_receiver_algebra{}, std::meta::dealias(peer));
}

// True when Third is the third receiver of the protocol, or NoThirdRole
// when the protocol sends to no role but the channel peer.
[[nodiscard]] consteval bool is_third_receiver(std::meta::info proto, std::meta::info peer, std::meta::info third) {
    const std::meta::info found = third_receiver_of(proto, peer);
    const std::meta::info named = std::meta::dealias(third);
    return found == std::meta::info{} ? named == ^^NoThirdRole : named == found;
}

// The number of message branches of an Offer.  Rule 6 puts the crash
// branches last, so this is also the index of the first crash branch.
template <typename OfferType>
struct message_branch_count;
template <typename... Bs>
struct message_branch_count<Offer<Bs...>>
    : std::integral_constant<std::size_t, (std::size_t{!is_crash_branch_v<Bs>} + ... + std::size_t{0})> {};
template <typename Role, typename... Bs>
struct message_branch_count<Offer<Sender<Role>, Bs...>> : message_branch_count<Offer<Bs...>> {};

template <typename OfferType>
struct sender_of {
    using type = offer_sender_t<OfferType>;
};

// Each endpoint names its own reliable set, so two endpoints can
// disagree: this one counts the peer reliable, and the peer crashes.
// The reception has no crash branch to take, and a wait would last for
// ever.
[[noreturn]] [[gnu::cold, gnu::noinline]] inline void abort_on_reliable_peer_crash() noexcept {
    ::foundation::core::fatal("fixy::session: diagnostic [Crash_Of_Reliable_Peer]: the peer crashed, and this "
                              "endpoint counts it reliable, so the reception has no crash branch and would wait for "
                              "ever.  The two endpoints disagree about the reliable set.  Give both the same set, or "
                              "remove the peer from it and add the crash branch.");
}

// The peer sent a label and crashed before the payload of its branch.  A
// label and that payload are one message, so the transport split it, and
// the branch that the label entered has no crash branch.
[[noreturn]] [[gnu::cold, gnu::noinline]] inline void abort_on_split_message() noexcept {
    ::foundation::core::fatal("fixy::session: diagnostic [Crash_Splits_A_Message]: the peer crashed after a label "
                              "and before the payload of its branch.  The label and the payload are one message, so "
                              "the transport delivered half of one.  Deliver a label and the payload of its branch "
                              "together.");
}

// Where a handle stands inside one message.  A label and the payload that
// heads its branch are one message (fixy/session/Crash.h), so a handle
// that holds the label and not yet the payload is inside a message.  A
// keyed label word and the value of its payload are one message too, so
// a handle at the value step of a keyed message is inside a message
// (fixy/session/Transport.h).  A keyed message with a payload of void is
// its label word alone.
struct between_messages {};

// This endpoint picked a label whose branch opens with a send, or it sent
// the label word of a keyed message with a value.  The payload still has
// to go, to Receiver.
template <typename Receiver>
struct payload_to_send {
    using receiver = Receiver;
};

template <typename Position>
inline constexpr bool is_payload_to_send_v = false;
template <typename Receiver>
inline constexpr bool is_payload_to_send_v<payload_to_send<Receiver>> = true;

// The role that receives the payload a send moves: the receiver of the
// label for a payload, and the channel peer for a bare send.
template <typename Position, typename Peer>
struct payload_receiver {
    using type = Peer;
};
template <typename Receiver, typename Peer>
struct payload_receiver<payload_to_send<Receiver>, Peer> {
    using type = Receiver;
};

// This endpoint took a label whose branch opens with a reception, or it
// read the label word of a keyed message with a value.  The payload still
// has to come, from Sender.
template <typename Sender>
struct payload_to_receive {
    using sender = Sender;
};

// The role that sends the payload a reception waits for: the sender of
// the label for a payload, and the channel peer for a bare reception.
template <typename Position, typename Peer>
struct payload_sender {
    using type = Peer;
};
template <typename Sender, typename Peer>
struct payload_sender<payload_to_receive<Sender>, Peer> {
    using type = Sender;
};

// The messages that the decorator counted on its session, one count for
// each direction.  A label and the payload of its branch are one message.
// A sent message counts when its last part goes, and a received message
// counts at its first part.  The counts travel from each handle to the
// next.
struct message_counts {
    std::uint64_t received = 0;
    std::uint64_t sent = 0;
};

// True when the peer has crashed and every message that its report counts
// has arrived.  The queue from the peer is then empty, which is the side
// condition of rule r-rcv-⊙, and a message past this point was never sent.
[[nodiscard]] inline bool queue_is_drained(const CrashCellCore& cell, std::uint64_t received) noexcept {
    return cell.witness().is_some_and([received](const CrashWitness& report) noexcept {
        return received >= std::to_underlying(report.messages_sent);
    });
}

// Reads a payload one time, with the look at the peer that the wait for it
// needs (await_payload).  The result holds no value when the wait goes on.
// Payload is what `read` gives.  A token in it has the brand of the root of
// the caller, and as a template parameter the type states where it comes from.
template <typename Position, typename Peer, typename Sender, typename Read, typename Resource,
          typename Payload = ::foundation::linear::lent_result_t<Read&, Resource&>>
    requires IsLentForm<Resource>
[[nodiscard]] constexpr Payload read_payload_once(Read& read, Resource& resource, const CrashCellCore& cell,
                                                  std::uint64_t received) {
    if constexpr (!std::is_same_v<Sender, Peer>) {
        return ::foundation::linear::call_lent(static_cast<step_body_t<Read, Resource&>&>(read), resource);
    } else if constexpr (std::is_same_v<Position, between_messages>) {
        if (queue_is_drained(cell, received)) [[unlikely]]
            abort_on_reliable_peer_crash();
        return ::foundation::linear::call_lent(static_cast<step_body_t<Read, Resource&>&>(read), resource);
    } else {
        auto payload = ::foundation::linear::call_lent(static_cast<step_body_t<Read, Resource&>&>(read), resource);
        if (payload.is_some()) return payload;
        if (!cell.has_crashed()) return payload;
        auto last_payload = ::foundation::linear::call_lent(static_cast<step_body_t<Read, Resource&>&>(read), resource);
        if (last_payload.is_none()) abort_on_split_message();
        return last_payload;
    }
}

// One poll of a wait for the peer.  A crash of the peer notifies no word, so the thread
// dozes when the context of the mint lets it sleep (the polls of wait_scope of
// fixy/session/Watch.h), and it pauses else.
template <typename Ctx>
[[gnu::always_inline]] inline void poll_for_the_peer([[maybe_unused]] Ctx const& ctx,
                                                     watch::wait_scope& wait) noexcept {
    if constexpr (watch::CtxMaySleepInWait<Ctx>) {
        wait.poll(ctx);
    } else {
        wait.poll();
    }
}

// Reads again until the payload comes.  It runs only after the first read
// found nothing, so it is outlined and cold, as wait_for_arrival of
// fixy/session/Transport.h is.  The mark stays for a receiver that waits at
// each step, because a round trip takes 239 ticks with it and 278 without it.
//
// The first read comes before the first pause.  Both orders were measured on
// one EPYC 9754 host with no run of record, and the means of a round trip
// differ by at most 19 ticks.  Only the p99 of a wait with no tracked endpoint,
// with no work at the other side, was lower with the pause first: 630 ticks
// against 833.  With work of up to 200 multiplies there it was higher.
template <typename Position, typename Peer, typename Sender, typename Ctx, typename Read, typename Resource,
          typename Payload = ::foundation::linear::lent_result_t<Read&, Resource&>>
    requires IsLentForm<Resource>
[[nodiscard]] [[gnu::cold, gnu::noinline]] Payload wait_for_payload(Ctx const& ctx, Read& read, Resource& resource,
                                                                    const CrashCellCore& cell, std::uint64_t received,
                                                                    watch::endpoint_id endpoint) {
    watch::wait_scope wait{endpoint};
    for (;;) {
        Payload payload = ::fixy::session::detail::crash_transport::read_payload_once<Position, Peer, Sender>(
            read, resource, cell, received);
        if (payload.is_some()) return payload;
        ::fixy::session::detail::crash_transport::poll_for_the_peer(ctx, wait);
    }
}

// Waits for a payload that `read` returns, and watches the peer between
// reads.
//
// A bare reception is a new message.  It is read only while the report,
// if any, says that one is still owed, so a message that the transport
// reports past the count is refused.  When the count is reached, no
// message can come.  The mint admits a bare reception only from a
// reliable peer, so the protocol gives no crash branch, and the wait ends
// the process with Crash_Of_Reliable_Peer.
//
// The payload of a label that arrived is part of that message, so the
// peer sent it.  When the peer has crashed and a last read finds nothing,
// the transport split the message, and the wait ends the process with
// Crash_Splits_A_Message.
//
// A payload from a role that the cell does not watch waits without the
// check: the mint admits such a role only when it is reliable.  Sender is
// the role that sends the payload: the sender of the label for a payload,
// the role that a keyed reception names, and the channel peer otherwise.
//
// The first read that finds nothing opens a watch::wait_scope on the
// endpoint of the session, so the watch sees the wait and checks it
// against the priority order.  A read that finds its payload at once
// never touches the watch.
template <typename Position, typename Peer, typename Sender, typename Ctx, typename Read, typename Resource,
          typename Payload = ::foundation::linear::lent_result_t<Read&, Resource&>>
    requires IsLentForm<Resource>
[[nodiscard]] constexpr Payload await_payload(Ctx const& ctx, Read& read, Resource& resource, const CrashCellCore& cell,
                                              std::uint64_t received, watch::endpoint_id endpoint) {
    Payload payload = ::fixy::session::detail::crash_transport::read_payload_once<Position, Peer, Sender>(
        read, resource, cell, received);
    if (payload.is_some()) [[likely]]
        return payload;
    return ::fixy::session::detail::crash_transport::wait_for_payload<Position, Peer, Sender>(ctx, read, resource, cell,
                                                                                              received, endpoint);
}

// Waits for the word of an Offer, or for the end of the messages of its peer.
// The result holds the word, and no value when the peer has crashed and each
// message that its report counts has arrived.  An Offer of a reliable third
// role reads no report, so its wait ends only with a word (IsFromPeer is
// false).
//
// Each try reads the report before it polls.  A word that arrives while the
// count of the report is not reached was queued before the crash, and it wins.
// Once the count is reached, the queue is empty, and a word that the transport
// still reports was never sent.  This wait runs only after the first try found
// nothing, so it is outlined and cold.  It keeps the mark, as wait_for_payload
// does: a tighter poll can take the line from the writer more often.
template <bool IsFromPeer, typename Ctx, typename Poll, typename Resource>
    requires IsLentForm<Resource>
[[nodiscard]] [[gnu::cold, gnu::noinline]] ::fixy::Option<LabelWord>
wait_for_word(Ctx const& ctx, Poll& poll, Resource& resource, const CrashCellCore& cell, std::uint64_t received,
              watch::endpoint_id endpoint) {
    watch::wait_scope wait{endpoint};
    for (;;) {
        if constexpr (IsFromPeer) {
            if (queue_is_drained(cell, received)) return ::fixy::none;
        }
        ::fixy::Option<LabelWord> word =
            ::foundation::linear::call_lent(static_cast<step_body_t<Poll, Resource&>&>(poll), resource);
        if (word.is_some()) return word;
        ::fixy::session::detail::crash_transport::poll_for_the_peer(ctx, wait);
    }
}

// The word of an Offer, as wait_for_word gives it.  The first try stands in
// the caller, and a word that waits in the queue costs no call.
template <bool IsFromPeer, typename Ctx, typename Poll, typename Resource>
    requires IsLentForm<Resource>
[[nodiscard]] constexpr ::fixy::Option<LabelWord> await_word(Ctx const& ctx, Poll& poll, Resource& resource,
                                                             const CrashCellCore& cell, std::uint64_t received,
                                                             watch::endpoint_id endpoint) {
    if constexpr (IsFromPeer) {
        if (queue_is_drained(cell, received)) [[unlikely]]
            return ::fixy::none;
    }
    ::fixy::Option<LabelWord> word =
        ::foundation::linear::call_lent(static_cast<step_body_t<Poll, Resource&>&>(poll), resource);
    if (word.is_some()) [[likely]]
        return word;
    return ::fixy::session::detail::crash_transport::wait_for_word<IsFromPeer>(ctx, poll, resource, cell, received,
                                                                               endpoint);
}

[[noreturn]] [[gnu::cold, gnu::noinline]] inline void abort_on_crash_label(std::size_t word,
                                                                           std::size_t message_branches) noexcept {
    ::foundation::core::fatal("fixy::session: crash transport received the wire word {}, which names no message "
                              "branch of the Offer (it has {} message branches).  A crash branch is no label, so no "
                              "peer can send its word.  The two endpoints disagree about the protocol.",
                              word, message_branches);
}

// True when the word names a message branch of the Offer P: a label
// branch, in the reading of fixy/session/Transport.h.  Message branches
// stand before the crash branches, so their indices are the first ones.
template <typename P>
[[nodiscard]] constexpr bool names_message_branch(LabelWord word) noexcept {
    const std::size_t index = branch_of_wire_word<P>(word);
    return index != no_branch && index < message_branch_count<P>::value;
}

}  // namespace detail::crash_transport

// Whether a crash-aware session can run Proto as Self, on a channel to
// Peer, with these reliable roles.  Each clause is its own atomic
// constraint, so a refusal names the clause that failed.
template <typename Proto, typename Self, typename Peer, typename Reliable>
concept CrashSessionAdmissible =
    is_reliable_set<Reliable>::value && !std::is_same_v<Self, Peer> && WellFormedRunnableProtocol<Proto>
    && PermissionFlowCloses<Proto, ::foundation::permissions::EmptyPermSet> && is_crash_well_formed_v<Proto>
    && every_reception_handles_crash_v<Proto, Peer, Reliable>
    && detail::crash::is_every_sender_watched_v<Proto, Peer, Reliable> && detail::crash::is_delegation_free_v<Proto>;

// The whole gate of mint_crash_session: an admissible crash session, a
// Resource that a mint admits, and a context that admits the effect row of
// the protocol (CtxAdmitsProtocolRow of fixy/session/Admission.h), as the
// context of mint_session does.  The decorator keeps a copy of the
// context, and enters each crash branch with it through
// HandleFactory::recover, so the context has a copy that cannot fail.
// Third is the third role that the protocol sends to, or NoThirdRole, so
// the mint takes the writer of each pair that a message of the session
// counts in.
template <typename Ctx, typename Proto, typename Self, typename Peer, typename Reliable, typename Resource,
          typename Third>
concept CtxFitsCrashSession = CrashSessionAdmissible<Proto, Self, Peer, Reliable> && PlainSessionResource<Resource>
                           && CarrierFitsReach<Resource, Proto> && CtxAdmitsProtocolRow<Ctx, Proto>
                           && std::is_nothrow_copy_constructible_v<Ctx>
                           && detail::crash_transport::is_third_receiver(^^Proto, ^^Peer, ^^Third);

// The same question as one type, so that the predicate below takes one
// argument and can hold an armed cell.
template <typename Proto, typename Self, typename Peer, typename Reliable>
struct CrashSession {};

namespace detail::crash_transport {

// True when the question is a CrashSession that CrashSessionAdmissible
// admits.  Any other type answers false.  A function at namespace scope
// that is not a template, so no translation unit can specialize the answer.
[[nodiscard]] consteval bool crash_session_admitted(std::meta::info question) {
    const std::meta::info asked = std::meta::dealias(question);
    if (!std::meta::is_type(asked) || !std::meta::has_template_arguments(asked)
        || std::meta::template_of(asked) != ^^CrashSession) {
        return false;
    }
    return std::meta::extract<bool>(
        std::meta::substitute(^^CrashSessionAdmissible, std::meta::template_arguments_of(asked)));
}

}  // namespace detail::crash_transport

template <typename Q>
using is_crash_session_admissible = std::bool_constant<detail::crash_transport::crash_session_admitted(^^Q)>;

// ── The decorator ────────────────────────────────────────────────────

template <typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx,
          typename Position = detail::crash_transport::between_messages>
class CrashWatched;

// The result of a send.  `undelivered` holds the payload when the
// receiver had crashed before a try of the write.  It is empty when the
// transport took the payload.  For the label step of a keyed message, the
// payload is the label word.  The base Option holds a linear payload, such
// as a Transferable, so no assignment drops it.
template <typename Next, typename T>
struct [[nodiscard]] CrashSend {
    Next next = ::foundation::core::must_be_given<Next, Next>();
    ::fixy::Option<T> undelivered;
};

namespace detail::crash_transport {

// The parts of a crash session that each step copies to its successor.  No
// part of it is linear, so the closure of a step can hold a copy.
template <typename Ctx>
struct session_frame {
    // The cell of the pair of the peer and this endpoint.  The session reads
    // the crash of the peer and the count of its messages there.
    const CrashCellCore* peer_cell = ::foundation::core::must_be_given<Ctx, const CrashCellCore*>();
    // The cell of the pair of this endpoint and the peer.  The session
    // counts its messages to the peer there, and its crash reports there.
    // The mint took the one writer of the cell, so no other session counts
    // into it.
    CrashCellCore* own_cell = ::foundation::core::must_be_given<Ctx, CrashCellCore*>();
    // The cell of the pair of this endpoint and the third role that the
    // protocol sends to, or null when it sends to no third role.  The mint
    // took its one writer too.
    CrashCellCore* third_cell = ::foundation::core::must_be_given<Ctx, CrashCellCore*>();
    // The context of the mint.  The door enters a crash branch with it.
    [[no_unique_address]] Ctx ctx = ::foundation::core::must_be_given<Ctx, Ctx>();
};

// The counts after a step that moved one more message the given way.
[[nodiscard]] constexpr message_counts one_more_sent(message_counts counts) noexcept {
    return {counts.received, counts.sent + 1};
}
[[nodiscard]] constexpr message_counts one_more_received(message_counts counts) noexcept {
    return {counts.received + 1, counts.sent};
}

// A trying write of a word, guarded by the cell of the receiver.  To a
// crashed receiver it writes nothing and reports the word taken, so the
// inner handle steps on.  `receiver_cell` is null for a reliable third
// role, whose crash this endpoint does not watch.  `is_written` says
// whether the transport took the word.  The transport moves into the
// result, so the gate of the inner handle reads each capture of the
// transport as its own, as the gate of the crash door read it.
template <typename Resource, typename Transport>
[[nodiscard]] constexpr auto watched_word_write(const CrashCellCore* receiver_cell, Transport transport,
                                                bool& is_written) noexcept {
    using Lent = LentResource<Resource>;
    return [receiver_cell, transport = std::move(transport), &is_written](
               Lent& resource,
               LabelWord& word) mutable noexcept(::foundation::linear::LentNothrowCall<Transport&, Lent&, LabelWord&>)
               -> bool {
        if (receiver_cell != nullptr && receiver_cell->has_crashed()) return true;
        is_written = ::foundation::linear::call_lent(static_cast<step_body_t<Transport, Lent&, LabelWord&>&>(transport),
                                                     resource, word);
        return is_written;
    };
}

}  // namespace detail::crash_transport

// ── The door of the crash session ────────────────────────────────────
//
// The one class that builds a crash-watched handle and steps it.  The
// decorator befriends this class and no other, and no class template, so
// no specialization of the decorator reaches the constructor or the inner
// handle of another.  The class is final, and it is defined in this
// header, so a second definition in a translation unit that includes the
// header is a redefinition error.
//
// Each public member either states the whole gate of mint_crash_session
// (open), or takes a live decorator and does one complete step on it: it
// moves the message through the inner handle, and it wraps the successor.
// The decorator forwards each step here, so a direct call is the same
// operation as the method.  No object of the class exists.
class CrashSessionDoor final : ::foundation::NoObject<CrashSessionDoor> {
    // Wraps the successor of a step in the frame of its session, with the
    // counts after the step, and records where it stands inside a message.
    template <typename Self, typename Peer, typename Reliable,
              typename NextPosition = detail::crash_transport::between_messages, typename Next, typename Ctx>
    [[nodiscard]] static constexpr auto wrap_in_(detail::crash_transport::session_frame<Ctx> const& frame, Next next,
                                                 detail::crash_transport::message_counts counts) noexcept {
        return CrashWatched<Next, Self, Peer, Reliable, Ctx, NextPosition>{
            std::move(next), *frame.peer_cell, *frame.own_cell, frame.third_cell, frame.ctx, counts};
    }

    // The same for the successor of `from`.
    template <typename NextPosition = detail::crash_transport::between_messages, typename Next, typename Handle,
              typename Self, typename Peer, typename Reliable, typename Ctx, typename Position>
    [[nodiscard]] static constexpr auto wrap_(const CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>& from,
                                              Next next, detail::crash_transport::message_counts counts) noexcept {
        return wrap_in_<Self, Peer, Reliable, NextPosition>(from.frame_, std::move(next), counts);
    }

    // The counts after one more message that this endpoint finished to
    // Receiver.  The cell of the pair of this endpoint and Receiver counts
    // the message too.  A report on either pair cell of this endpoint fences
    // it, so a report before this count stops the process (the witness of a
    // crash, in the head of this header).  The count of the cell of the
    // receiver reads its fence, and the other pair cell tells its report.
    // Only a message to the peer is in the counts of the decorator.
    template <typename Receiver, typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx,
              typename Position>
    [[nodiscard]] static detail::crash_transport::message_counts
    one_more_sent_(const CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>& watched) noexcept {
        constexpr bool is_to_peer = std::is_same_v<Receiver, Peer>;
        CrashCellCore* const counted = is_to_peer ? watched.frame_.own_cell : watched.frame_.third_cell;
        // The mint took the writer of the third pair when the protocol sends
        // to a third role, so a message to that role has its cell.
        CRUCIBLE_FATAL_INVARIANT(counted != nullptr);
        const CrashCellCore* const other = is_to_peer ? watched.frame_.third_cell : watched.frame_.own_cell;
        const bool is_counted_before_a_report = counted->count_one_sent_();
        if (!is_counted_before_a_report || (other != nullptr && other->has_crashed())) [[unlikely]]
            detail::crash_transport::abort_on_reported_endpoint();
        if constexpr (is_to_peer) {
            return detail::crash_transport::one_more_sent(watched.counts_);
        } else {
            return watched.counts_;
        }
    }

    // The cell that tells whether Receiver crashed: the cell of the peer,
    // or null for a third role.  The crash walk admits a third role only
    // when it is reliable, so this endpoint watches no crash of it.
    template <typename Receiver, typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx,
              typename Position>
    [[nodiscard]] static constexpr const CrashCellCore*
    receiver_cell_(const CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>& watched) noexcept {
        if constexpr (std::is_same_v<Receiver, Peer>) {
            return watched.frame_.peer_cell;
        } else {
            return nullptr;
        }
    }

    // The cell that a writer names, taken out of the writer.  A writer that
    // a move emptied names no cell and stops the process.
    template <typename Sender, typename Receiver>
    [[nodiscard]] static CrashCellCore& take_cell_(CrashWriter<Sender, Receiver>& writer) noexcept {
        CrashCellCore* const cell = ::foundation::core::exchange(writer.cell_, nullptr);
        if (cell == nullptr) [[unlikely]]
            detail::crash_transport::abort_on_moved_writer();
        return *cell;
    }

public:
    // mint_crash_session: opens the plain handle of Proto, and puts around
    // it the decorator that reads the cell of the pair of the peer and this
    // endpoint, and counts into the cell of the pair of this endpoint and
    // each receiver.
    template <typename Proto, typename Self, typename Peer, typename Reliable, AbandonmentPolicy Policy, typename Ctx,
              typename Resource, typename Third>
        requires CtxFitsCrashSession<Ctx, Proto, Self, Peer, Reliable, Resource, Third>
    [[nodiscard]] static auto open(Ctx const& ctx, Resource resource, const CrashCell<Peer, Self>& peer_cell,
                                   CrashWriter<Self, Peer> own, CrashWriter<Self, Third> third,
                                   MintSite site) noexcept {
        CrashCellCore& own_cell = take_cell_(own);
        CrashCellCore* third_cell = nullptr;
        if constexpr (!std::is_same_v<Third, NoThirdRole>) third_cell = &take_cell_(third);
        auto inner = mint_session<Proto, Policy, Ctx, Resource>(ctx, std::forward<Resource>(resource), site);
        return CrashWatched<decltype(inner), Self, Peer, Reliable, Ctx>{std::move(inner), peer_cell, own_cell,
                                                                        third_cell, ctx};
    }

    template <typename Proto, typename Self, typename Peer, typename Reliable, AbandonmentPolicy Policy, typename Ctx,
              typename Resource, typename Third>
    static void open(Ctx const&, Resource, const CrashCell<Peer, Self>&&, CrashWriter<Self, Peer>,
                     CrashWriter<Self, Third>, MintSite) =
        delete("[Crash_Cell_Temporary] the detector cell is a temporary.  The decorator keeps its address, so the "
               "cell must outlive every handle of the session.");

    // crash(): stops the endpoint and reports it through each of its pair
    // cells, so each receiver that watches it learns of the crash.
    template <typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position>
    [[nodiscard]] static typename Handle::resource_type
    crash(CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>&& watched, CrashCause cause) noexcept {
        CRUCIBLE_PRE(static_cast<std::uint8_t>(cause) <= crash_cause_top_value);
        using Resource = typename Handle::resource_type;
        Resource resource = std::move(watched.inner_).detach_with_resource(detach_reason::LocalCrashStop{});
        static_cast<void>(watched.frame_.own_cell->publish_(cause));
        if (watched.frame_.third_cell != nullptr) static_cast<void>(watched.frame_.third_cell->publish_(cause));
        return std::forward<Resource>(resource);
    }

    // ── send ─────────────────────────────────────────────────────────
    //
    // The decorator sends through the inner handle with a stop test that
    // reads the cell of the receiver before each try of the write.  When the
    // receiver has crashed, the payload goes back to the caller as
    // `undelivered`, so a token in it is not lost.
    template <typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position,
              typename Transport>
        requires is_send_v<typename Handle::protocol> && (!is_keyed_step_v<typename Handle::protocol>)
              && TryWrite<Transport, typename Handle::resource_type, typename Handle::protocol::message_type>
              && WriteGates<Transport, typename Handle::resource_type, typename Handle::protocol::message_type>
    [[nodiscard]] static constexpr auto send(CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>&& watched,
                                             detail::sent_value_t<typename Handle::protocol::message_type> value,
                                             Transport transport) {
        ::foundation::linear::lend_kept(transport);
        using T = typename Handle::protocol::message_type;
        using Lent = LentResource<typename Handle::resource_type>;
        // The payload of a keyed message goes to the role that the message
        // names, and each other payload goes to the channel peer.
        using Receiver = typename detail::crash_transport::payload_receiver<Position, Peer>::type;
        const CrashCellCore* const receiver_cell = receiver_cell_<Receiver>(watched);
        // The send with a stop test makes plain calls, and the closure gives
        // each shape of a trying write one.  A linear payload moves in, and the
        // write gives it back while it has no room.
        auto write = [transport = std::move(transport)]() mutable noexcept {
            if constexpr (::foundation::linear::LinearValue<T>) {
                return [transport = std::move(transport)](Lent& resource, T&& payload) mutable noexcept(
                           ::foundation::linear::LentNothrowCall<Transport&, Lent&, T&&>) -> ::fixy::Option<T> {
                    return ::foundation::linear::call_lent(
                        static_cast<detail::step_body_t<Transport, Lent&, T>&>(transport), resource,
                        std::move(payload));
                };
            } else {
                return [transport = std::move(transport)](Lent& resource, T& payload) mutable noexcept(
                           ::foundation::linear::LentNothrowCall<Transport&, Lent&, T&>) -> bool {
                    return ::foundation::linear::call_lent(
                        static_cast<detail::step_body_t<Transport, Lent&, T&>&>(transport), resource, payload);
                };
            }
        }();
        auto sent = HandleFactory::send(
            std::move(watched.inner_), std::move(value), std::move(write),
            [receiver_cell]() noexcept { return receiver_cell != nullptr && receiver_cell->has_crashed(); });
        // A message counts once it is whole: a bare message at its write, and
        // the message of a label at the write of its payload.  A payload that
        // did not go is no message.  It counts in the cell of the pair of
        // this endpoint and its receiver.
        const detail::crash_transport::message_counts counts =
            sent.kept.is_some() ? watched.counts_ : one_more_sent_<Receiver>(watched);
        auto wrapped = wrap_(watched, std::move(sent.next), counts);
        return CrashSend<decltype(wrapped), T>{std::move(wrapped), std::move(sent.kept)};
    }

    // A keyed Send writes its label word.  The successor then stands at the
    // value step, inside the message.  The word to a crashed peer is lost,
    // and `undelivered` then holds the word.  The message type of the step
    // is a tag that names the label, such as PeerMsg, and a unit can name
    // it with no definition, so the result does not hold it.
    template <typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position,
              typename Transport>
        requires is_send_v<typename Handle::protocol> && is_keyed_step_v<typename Handle::protocol>
              && TryWrite<Transport, typename Handle::resource_type, LabelWord>
              && WriteGates<Transport, typename Handle::resource_type, LabelWord>
    [[nodiscard]] static constexpr auto send(CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>&& watched,
                                             Transport transport) {
        ::foundation::linear::lend_kept(transport);
        using P = typename Handle::protocol;
        using Receiver = detail::crash_transport::keyed_receiver_t<P, Peer>;
        bool is_written = false;
        auto next = std::move(watched.inner_)
                        .send(detail::crash_transport::watched_word_write<typename Handle::resource_type>(
                            receiver_cell_<Receiver>(watched), std::move(transport), is_written));
        // A word with a value is half of its message, and the send of the
        // value counts the message.  A word with no value is the whole
        // message, and it counts in the cell of the pair of this endpoint and
        // its receiver.
        const detail::crash_transport::message_counts counts =
            (is_written && !keyed_step_has_value_v<P>) ? one_more_sent_<Receiver>(watched) : watched.counts_;
        using NextPosition =
            std::conditional_t<keyed_step_has_value_v<P>, detail::crash_transport::payload_to_send<Receiver>,
                               detail::crash_transport::between_messages>;
        auto wrapped = wrap_<NextPosition>(watched, std::move(next), counts);
        ::fixy::Option<LabelWord> undelivered =
            is_written ? ::fixy::Option<LabelWord>{} : ::fixy::Option<LabelWord>::some(step_wire_word_v<P>);
        return CrashSend<decltype(wrapped), LabelWord>{std::move(wrapped), std::move(undelivered)};
    }

    // ── select ───────────────────────────────────────────────────────
    template <std::size_t I, typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx,
              typename Position, typename Transport>
        requires is_select_v<typename Handle::protocol>
              && TryWrite<Transport, typename Handle::resource_type, LabelWord>
              && WriteGates<Transport, typename Handle::resource_type, LabelWord>
    [[nodiscard]] static constexpr auto select(CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>&& watched,
                                               Transport transport) {
        ::foundation::linear::lend_kept(transport);
        using P = typename Handle::protocol;
        using Branch = branch_at_t<P, I>;
        // The label of a keyed branch goes to the role that the branch names,
        // and a positional label goes to the channel peer.
        using Receiver = typename decltype([] {
            if constexpr (is_keyed_choice_v<P>) {
                return std::type_identity<detail::crash_transport::keyed_receiver_t<Branch, Peer>>{};
            } else {
                return std::type_identity<Peer>{};
            }
        }())::type;
        bool is_written = false;
        auto next = std::move(watched.inner_)
                        .template select<I>(detail::crash_transport::watched_word_write<typename Handle::resource_type>(
                            receiver_cell_<Receiver>(watched), std::move(transport), is_written));
        using Next = decltype(next);
        constexpr bool is_inside_message = [] {
            if constexpr (is_keyed_choice_v<P>) {
                return keyed_step_has_value_v<Branch>;
            } else {
                return is_send_v<typename Next::protocol>;
            }
        }();
        // A label with a payload to go is half of its message, and the send
        // of the payload counts the message.  A label alone is the whole
        // message, and it counts in the cell of the pair of this endpoint and
        // its receiver.
        const detail::crash_transport::message_counts counts =
            (is_written && !is_inside_message) ? one_more_sent_<Receiver>(watched) : watched.counts_;
        if constexpr (is_inside_message) {
            return wrap_<detail::crash_transport::payload_to_send<Receiver>>(watched, std::move(next), counts);
        } else {
            return wrap_(watched, std::move(next), counts);
        }
    }

    // ── recv ─────────────────────────────────────────────────────────
    //
    // A read is a polling read, fixy::Option<T>(Resource&).  A read of
    // another shape waits inside the transport, where no crash is seen, so
    // each reception refuses it.
    template <typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position,
              typename Read>
        requires is_recv_v<typename Handle::protocol> && (!is_keyed_step_v<typename Handle::protocol>)
              && (!is_crash_payload_v<typename Handle::protocol::message_type>)
              && ReadGates<Read, typename Handle::resource_type, typename Handle::protocol::message_type>
    [[nodiscard]] static constexpr auto recv(CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>&& watched,
                                             Read read) {
        using T = typename Handle::protocol::message_type;
        using Resource = typename Handle::resource_type;
        static_assert(PollRead<Read, Resource, T>,
                      "fixy::session::diagnostic [Crash_Read_Must_Poll]: recv(): the read is not a polling read, "
                      "fixy::Option<T>(Resource&).  A read of another shape waits inside the transport, where no "
                      "crash is seen, so a dead peer blocks it for ever.  Return the payload when one is queued, and "
                      "no value otherwise." CRUCIBLE_LENT_RESOURCE_CURE);
        using Sender = typename detail::crash_transport::payload_sender<Position, Peer>::type;
        // The read of the inner recv waits for the payload and gives it by its
        // result: await_payload gives a full Option, so the first read ends
        // the reception.  It holds the read of the caller, so the inner recv
        // reads each capture of that read as its own.  The read takes no linear
        // value of this frame.  A read of another shape already failed the
        // assertion above, and the build gives no second error for it.
        auto const& cell = *watched.frame_.peer_cell;
        auto const received = watched.counts_.received;
        auto const endpoint = watched.inner_.watch_endpoint();
        Ctx const& ctx = watched.frame_.ctx;
        auto [value, next] =
            std::move(watched.inner_)
                .recv([read = std::move(read), &ctx, &cell, received, endpoint](
                          LentResource<Resource>& resource) mutable noexcept(std::is_nothrow_move_constructible_v<T>)
                          -> ::fixy::Option<T> {
                    if constexpr (PollRead<Read, Resource, T>) {
                        return detail::crash_transport::await_payload<Position, Peer, Sender>(ctx, read, resource, cell,
                                                                                              received, endpoint);
                    } else {
                        return ::fixy::none;
                    }
                });
        // A bare reception is a new message.  The payload of a label is part
        // of the label's message, which the branch counted.
        constexpr bool is_new_message = std::is_same_v<Position, detail::crash_transport::between_messages>;
        return ::foundation::core::Record{
            std::move(value),
            wrap_(watched, std::move(next),
                  is_new_message ? detail::crash_transport::one_more_received(watched.counts_) : watched.counts_)};
    }

    // A keyed Recv reads its label word.  The successor then stands at the
    // value step, inside the message, and its recv reads the value.
    template <typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position,
              typename Poll>
        requires is_recv_v<typename Handle::protocol> && is_keyed_step_v<typename Handle::protocol>
              && ReadGates<Poll, typename Handle::resource_type, LabelWord>
    [[nodiscard]] static constexpr auto recv(CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>&& watched,
                                             Poll poll) {
        using P = typename Handle::protocol;
        using Resource = typename Handle::resource_type;
        static_assert(
            PollRead<Poll, Resource, LabelWord>,
            "fixy::session::diagnostic [Crash_Read_Must_Poll]: recv(): the read of a keyed message is not "
            "a polling read, fixy::Option<fixy::session::LabelWord>(Resource&).  A read of another shape waits inside "
            "the transport, where no crash is seen, so a dead peer blocks it for ever." CRUCIBLE_LENT_RESOURCE_CURE);
        // The word and the value come from the role that the message names.
        using Sender = detail::crash_transport::keyed_sender_t<P, Peer>;
        LentResource<Resource>& lent = watched.inner_.resource();
        const ::fixy::Option<LabelWord> word = detail::crash_transport::await_payload<Position, Peer, Sender>(
            watched.frame_.ctx, poll, lent, *watched.frame_.peer_cell, watched.counts_.received,
            watched.inner_.watch_endpoint());
        auto next =
            std::move(watched.inner_).recv([&word](LentResource<Resource>&) noexcept -> ::fixy::Option<LabelWord> {
                return word;
            });
        // The count holds the messages of the watched peer only, because the
        // report of the peer counts only those.
        const detail::crash_transport::message_counts counts =
            std::is_same_v<Sender, Peer> ? detail::crash_transport::one_more_received(watched.counts_)
                                         : watched.counts_;
        if constexpr (keyed_step_has_value_v<P>) {
            return wrap_<detail::crash_transport::payload_to_receive<Sender>>(watched, std::move(next), counts);
        } else {
            return wrap_(watched, std::move(next), counts);
        }
    }

    // A crash branch head gives the crash record.  No transport runs.
    template <typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position>
        requires is_recv_v<typename Handle::protocol> && is_crash_payload_v<typename Handle::protocol::message_type>
    [[nodiscard]] static constexpr auto recv(CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>&& watched) {
        using Record = typename Handle::protocol::message_type;
        using Resource = typename Handle::resource_type;
        static_assert(std::is_same_v<typename Record::peer, Peer>,
                      "fixy::session::diagnostic [Crash_Branch_Unwatched]: this crash branch names a role other "
                      "than the watched peer, so no detector can have triggered it.");
        const CrashCause cause = watched.frame_.peer_cell->crash_cause().value_or(CrashCause::Unknown);
        auto [record, next] =
            std::move(watched.inner_).recv([cause](LentResource<Resource>&) noexcept -> ::fixy::Option<Record> {
                return ::fixy::some(Record{cause});
            });
        return ::foundation::core::Record{record, wrap_(watched, std::move(next), watched.counts_)};
    }

private:
    // Enters the label branch that `word` names and gives its handle to the
    // handler.  The inner handle takes the word that the poll read.  A
    // positional branch that opens with a reception, and a keyed branch whose
    // payload is not void, still wait for the rest of the message of the
    // label.  The closure of the branch owns the handler and a copy of the
    // frame, so the step holds no reference to the decorator.
    template <typename Self, typename Peer, typename Reliable, typename OfferSender, typename Handle, typename Ctx,
              typename Handler>
        requires(!std::is_reference_v<Handle> && !std::is_reference_v<Handler>)
    static constexpr auto take_word_(detail::crash_transport::session_frame<Ctx> const& frame, Handle&& inner,
                                     LabelWord word, detail::crash_transport::message_counts counts,
                                     Handler&& handler) {
        using P = typename Handle::protocol;
        if (!detail::crash_transport::names_message_branch<P>(word)) [[unlikely]]
            detail::crash_transport::abort_on_crash_label(std::to_underlying(word),
                                                          detail::crash_transport::message_branch_count<P>::value);
        return std::move(inner).branch_indexed(
            [word](LentResource<typename Handle::resource_type>&) noexcept -> ::fixy::Option<LabelWord> {
                return ::fixy::some(word);
            },
            [frame, counts, handler = std::move(handler)]<std::size_t I>(std::integral_constant<std::size_t, I>,
                                                                         auto branch_handle) mutable {
                using Head = typename decltype(branch_handle)::protocol;
                constexpr bool is_inside_message = [] {
                    if constexpr (is_keyed_choice_v<P>) {
                        return keyed_step_has_value_v<branch_at_t<P, I>>;
                    } else if constexpr (is_recv_v<Head>) {
                        return !is_crash_payload_v<typename Head::message_type>;
                    } else {
                        return false;
                    }
                }();
                using NextPosition =
                    std::conditional_t<is_inside_message, detail::crash_transport::payload_to_receive<OfferSender>,
                                       detail::crash_transport::between_messages>;
                return ::foundation::linear::call_once(
                    std::move(handler),
                    wrap_in_<Self, Peer, Reliable, NextPosition>(frame, std::move(branch_handle), counts));
            });
    }

public:
    // ── branch ───────────────────────────────────────────────────────
    //
    // The index of the branch decides where its handle stands inside the
    // message, and not the type of the handle.  In a keyed choice, one
    // branch can stand at the value step Recv<U, K> while another branch
    // with a payload of void continues with the same Recv<U, K> as a new
    // message.  The call owns the handler and calls it one time through the
    // once door, so the handler can hold a linear value by move.
    template <typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position,
              typename Poll, typename Handler>
        requires is_offer_v<typename Handle::protocol> && ReadGates<Poll, typename Handle::resource_type, LabelWord>
    static constexpr auto branch(CrashWatched<Handle, Self, Peer, Reliable, Ctx, Position>&& watched, Poll poll,
                                 Handler handler) {
        using P = typename Handle::protocol;
        static_assert(PollRead<Poll, typename Handle::resource_type, LabelWord>,
                      "fixy::session::diagnostic [Crash_Read_Must_Poll]: branch(): the read of the word is not a "
                      "polling read, fixy::Option<fixy::session::LabelWord>(Resource&).  A read of another shape "
                      "waits inside "
                      "the transport, where no crash is seen, so a dead peer blocks it for ever.  Return the word "
                      "when a message is queued, and no value otherwise." CRUCIBLE_LENT_RESOURCE_CURE);
        using OfferSender =
            std::conditional_t<std::is_same_v<offer_sender_t<P>, AnonymousPeer>, Peer, offer_sender_t<P>>;
        constexpr bool is_watched = !reliable_set_contains_v<Reliable, OfferSender>;
        static_assert(!is_watched || std::is_same_v<OfferSender, Peer>,
                      "fixy::session::diagnostic [Crash_Sender_Unwatched]: this Offer has an unreliable sender "
                      "that is not the watched peer.");
        // The report of the peer counts the messages of the peer only.  So
        // only an Offer of the peer counts its word, and only such an Offer
        // reads the report.  A reliable third role sends with no regard to
        // the crash of the peer.
        constexpr bool is_from_peer = std::is_same_v<OfferSender, Peer>;

        // The wait ends before the handler runs, so the watch never shows this
        // thread waiting while the handler steps the branch.  A read of another
        // shape already failed the assertion above.  The read stays out of the
        // body, so the build gives one error.
        ::fixy::Option<LabelWord> word{};
        if constexpr (PollRead<Poll, typename Handle::resource_type, LabelWord>) {
            LentResource<typename Handle::resource_type>& lent = watched.inner_.resource();
            word = detail::crash_transport::await_word<is_from_peer>(
                watched.frame_.ctx, poll, lent, *watched.frame_.peer_cell, watched.counts_.received,
                watched.inner_.watch_endpoint());
        }
        if (word.is_some()) {
            // A word of the peer is one more message received.  The crash
            // branch receives none: it runs because the count of the report
            // was reached.
            const detail::crash_transport::message_counts counts =
                is_from_peer ? detail::crash_transport::one_more_received(watched.counts_) : watched.counts_;
            return take_word_<Self, Peer, Reliable, OfferSender>(watched.frame_, std::move(watched.inner_),
                                                                 std::move(word).expect("the poll read a word"), counts,
                                                                 std::move(handler));
        }
        if constexpr (is_watched) {
            // The crash branch is no label, so no word names it.  The handle
            // enters it through recover, with the context of the mint.
            constexpr std::size_t crash_branch = detail::crash::crash_branch_position(^^P, ^^Peer);
            auto recovered =
                HandleFactory::template recover<crash_branch>(watched.frame_.ctx, std::move(watched.inner_));
            return ::foundation::linear::call_once(
                std::move(handler),
                wrap_in_<Self, Peer, Reliable>(watched.frame_, std::move(recovered), watched.counts_));
        } else {
            detail::crash_transport::abort_on_reliable_peer_crash();
        }
    }
};

template <typename Handle, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position>
class [[nodiscard]] CrashWatched {
    static_assert(is_reliable_set<Reliable>::value,
                  "fixy::session::diagnostic [Crash_Reliable_Set_Required]: CrashWatched<H, Self, Peer, Reliable>: "
                  "Reliable must be a ReliableSet<Roles...>.");

    Handle inner_;
    detail::crash_transport::session_frame<Ctx> frame_;
    detail::crash_transport::message_counts counts_{};

    // The one friend.  The door builds each decorator and does each step,
    // so no specialization of this template reaches another.
    friend class CrashSessionDoor;

    constexpr CrashWatched(Handle inner, const CrashCellCore& peer_cell, CrashCellCore& own_cell,
                           CrashCellCore* third_cell, const Ctx& ctx,
                           detail::crash_transport::message_counts counts = {}) noexcept
        : inner_{std::move(inner)}, frame_{&peer_cell, &own_cell, third_cell, ctx}, counts_{counts} {}

public:
    using handle_type = Handle;
    using context_type = Ctx;
    using protocol = typename Handle::protocol;
    using resource_type = typename Handle::resource_type;
    using loop_ctx = typename Handle::loop_ctx;
    using abandonment_policy = typename Handle::abandonment_policy;
    using self_role = Self;
    using peer_role = Peer;
    using reliable_set = Reliable;

    // The row-hash shape of a discipline carrier.  The identity names the
    // roles, the reliable set and the position inside a message, and the
    // inner handle folds its protocol and its Resource.
    using row_discipline = ::fixy::row_discipline::crash_watched<Self, Peer, Reliable, Position>;
    using row_payload = Handle;

    // A move stands in place, as the move of the handle inside does ("Place of
    // the code" of fixy/session/Handle.h).
    [[gnu::always_inline]] constexpr CrashWatched(CrashWatched&&) noexcept = default;
    [[gnu::always_inline]] constexpr CrashWatched& operator=(CrashWatched&&) noexcept = default;
    CrashWatched(const CrashWatched&) = delete("a crash-watched handle is linear, like the handle it wraps");
    CrashWatched& operator=(const CrashWatched&) = delete("a crash-watched handle is linear, like the handle it wraps");
    ~CrashWatched() = default;

    [[nodiscard]] bool peer_has_crashed() const noexcept { return frame_.peer_cell->has_crashed(); }

    // The messages this session received from the peer and sent to it, a
    // label with the payload of its branch counted once.
    [[nodiscard]] constexpr std::uint64_t messages_received() const noexcept { return counts_.received; }
    [[nodiscard]] constexpr std::uint64_t messages_sent() const noexcept { return counts_.sent; }

    // ── send ─────────────────────────────────────────────────────────
    //
    // Transport is a trying write of fixy/session/Transport.h.  While the
    // queue of the peer has no room or is closed, it leaves a copyable payload
    // as it was and returns false, and it gives a linear payload back.  The
    // inner handle then waits through the watch and
    // tries again, and the decorator checks the peer before each try.  When
    // the peer has crashed, the payload goes back to the caller as
    // `undelivered`, so a token in it is not lost.  The crash check and the
    // write are two steps, and the peer can crash between them, so only a
    // write that refuses a closed queue keeps a token out of a queue that no
    // one reads.  A declared write waits inside the transport, where no
    // crash is seen, so the decorator refuses it.
    // The value is the value of a marker, and the step takes the token from
    // the slots of the inner handle (the slot form of fixy/session/Flow.h).
    template <typename Transport, typename P = protocol>
        requires is_send_v<P> && (!is_keyed_step_v<P>) && TryWrite<Transport, resource_type, typename P::message_type>
              && WriteGates<Transport, resource_type, typename P::message_type>
    [[nodiscard]] constexpr auto send(detail::sent_value_t<typename P::message_type> value, Transport transport) && {
        ::foundation::linear::lend_kept(transport);
        return CrashSessionDoor::send(std::move(*this), std::move(value), std::move(transport));
    }

    template <typename Transport, typename P = protocol>
        requires is_send_v<P> && (!is_keyed_step_v<P>)
                  && (!TryWrite<Transport, resource_type, typename P::message_type>)
    void send(detail::sent_value_t<typename P::message_type>, Transport) && = delete(
        "[Crash_Write_Must_Try] the write of a crash session is a trying write: bool(Resource&, T&), which returns "
        "false while the queue of the peer has no room or is closed, or a closure fixy::Option<T>(Resource&, T&&) for "
        "a linear T, which gives the value back then.  A write of another shape waits inside the transport, where no "
        "crash is seen, or puts the payload into a queue that no one reads, or moves a linear payload out of a "
        "reference." CRUCIBLE_LENT_RESOURCE_CURE);

    // A trying write that holds a linear value by value binds to the first
    // overload, and one that stores a borrow outside the call or keeps one for
    // its next try to the second, so each refusal gives its reason (LinearBody
    // of foundation/core/DoorGates.h and StoringWrite of
    // fixy/session/Transport.h).  The step calls the write again while it
    // waits for room, and a call is no consume.
    template <typename Transport, typename P = protocol>
        requires is_send_v<P> && (!is_keyed_step_v<P>) && ::foundation::core::LinearBody<Transport>
                  && TryWrite<Transport, resource_type, typename P::message_type>
    void send(detail::sent_value_t<typename P::message_type>, Transport) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename Transport, typename P = protocol>
        requires is_send_v<P> && (!is_keyed_step_v<P>)
                  && StoringWrite<Transport, resource_type, typename P::message_type>
                  && TryWrite<Transport, resource_type, typename P::message_type>
    void send(detail::sent_value_t<typename P::message_type>, Transport) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // A keyed Send is one message: its label word, and then the value of
    // its payload when the payload is not void.  This step writes the word,
    // and the transport is a trying write of the word.  The successor then
    // stands at the value step, inside the message, and its send moves the
    // value.  The word to a crashed peer is lost, and `undelivered` then
    // holds the word.
    template <typename Transport, typename P = protocol>
        requires is_send_v<P> && is_keyed_step_v<P> && TryWrite<Transport, resource_type, LabelWord>
              && WriteGates<Transport, resource_type, LabelWord>
    [[nodiscard]] constexpr auto send(Transport transport) && {
        ::foundation::linear::lend_kept(transport);
        return CrashSessionDoor::send(std::move(*this), std::move(transport));
    }

    template <typename Transport, typename P = protocol>
        requires is_send_v<P> && is_keyed_step_v<P> && (!TryWrite<Transport, resource_type, LabelWord>)
    void send(Transport) && = delete("[Crash_Write_Must_Try] the write of a word in a crash session is a trying write, "
                                     "bool(Resource&, fixy::session::LabelWord).  A write of another shape waits "
                                     "inside the "
                                     "transport, where no crash is seen." CRUCIBLE_LENT_RESOURCE_CURE);

    // The twins of the gates of the write of the word, as for the send of a
    // value.
    template <typename Transport, typename P = protocol>
        requires is_send_v<P> && is_keyed_step_v<P> && ::foundation::core::LinearBody<Transport>
                  && TryWrite<Transport, resource_type, LabelWord>
    void send(Transport) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename Transport, typename P = protocol>
        requires is_send_v<P> && is_keyed_step_v<P> && StoringWrite<Transport, resource_type, LabelWord>
                  && TryWrite<Transport, resource_type, LabelWord>
    void send(Transport) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // ── select ───────────────────────────────────────────────────────
    //
    // A positional branch that opens with a send carries the payload of
    // the label, so the successor stands inside that message until the
    // send.  A keyed branch is its label word and then the value of its
    // payload, so the successor stands inside the message until the value
    // goes.  A keyed branch whose payload is void is its word alone, and
    // the successor stands past it.
    template <std::size_t I, typename Transport, typename P = protocol>
        requires is_select_v<P> && TryWrite<Transport, resource_type, LabelWord>
              && WriteGates<Transport, resource_type, LabelWord>
    [[nodiscard]] constexpr auto select(Transport transport) && {
        ::foundation::linear::lend_kept(transport);
        return CrashSessionDoor::template select<I>(std::move(*this), std::move(transport));
    }

    template <std::size_t I, typename Transport, typename P = protocol>
        requires is_select_v<P> && (!TryWrite<Transport, resource_type, LabelWord>)
    void select(Transport) && = delete("[Crash_Write_Must_Try] the write of a label in a crash session is a trying "
                                       "write, bool(Resource&, fixy::session::LabelWord).  A write of another shape "
                                       "waits inside "
                                       "the transport, where no crash is seen." CRUCIBLE_LENT_RESOURCE_CURE);

    // The twins of the gates of the write of the label, as for the send of a
    // value.
    template <std::size_t I, typename Transport, typename P = protocol>
        requires is_select_v<P> && ::foundation::core::LinearBody<Transport>
                  && TryWrite<Transport, resource_type, LabelWord>
    void select(Transport) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <std::size_t I, typename Transport, typename P = protocol>
        requires is_select_v<P> && StoringWrite<Transport, resource_type, LabelWord>
                  && TryWrite<Transport, resource_type, LabelWord>
    void select(Transport) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // ── recv ─────────────────────────────────────────────────────────
    //
    // Read is a polling read, fixy::Option<T>(Resource&).  It returns the
    // payload when one from the sender is queued, and no value otherwise.
    // Between reads the decorator waits through the watch and checks the
    // peer, so a crash ends the wait.  A declared read would wait inside the
    // transport, where no crash is seen, so the decorator refuses it.
    //
    // A payload queued before the crash wins.  After the crash nothing more
    // can come, and the protocol gives this reception no crash branch.  The
    // mint admits a bare reception only from a reliable peer, and the
    // payload of a label travels with it, so the wait ends with
    // Crash_Of_Reliable_Peer or with Crash_Splits_A_Message.
    template <typename Read, typename P = protocol>
        requires is_recv_v<P> && (!is_keyed_step_v<P>) && (!is_crash_payload_v<typename P::message_type>)
              && ReadGates<Read, resource_type, typename P::message_type>
    [[nodiscard]] constexpr auto recv(Read read) && {
        return CrashSessionDoor::recv(std::move(*this), std::move(read));
    }

    // A keyed Recv is one message: its label word, and then the value of
    // its payload when the payload is not void.  Poll is a polling read of
    // the word, and the wait is the wait of the recv above.  The successor
    // then stands at the value step, inside the message, and its recv reads
    // the value.
    template <typename Poll, typename P = protocol>
        requires is_recv_v<P> && is_keyed_step_v<P> && ReadGates<Poll, resource_type, LabelWord>
    [[nodiscard]] constexpr auto recv(Poll poll) && {
        return CrashSessionDoor::recv(std::move(*this), std::move(poll));
    }

    // A read that holds a linear value by value binds to the first overload
    // of each reception, and one that stores a borrow outside the call or keeps
    // one for its next try to the second, so each refusal gives its reason
    // (LinearBody of foundation/core/DoorGates.h and StoringRead of
    // fixy/session/Transport.h).  The step calls the read again while nothing
    // is there, and a call is no consume.
    template <typename Read, typename P = protocol>
        requires is_recv_v<P> && (!is_keyed_step_v<P>) && (!is_crash_payload_v<typename P::message_type>)
                  && ::foundation::core::LinearBody<Read>
    void recv(Read) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename Read, typename P = protocol>
        requires is_recv_v<P> && (!is_keyed_step_v<P>) && (!is_crash_payload_v<typename P::message_type>)
                  && StoringRead<Read, resource_type, typename P::message_type>
    void recv(Read) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <typename Poll, typename P = protocol>
        requires is_recv_v<P> && is_keyed_step_v<P> && ::foundation::core::LinearBody<Poll>
    void recv(Poll) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename Poll, typename P = protocol>
        requires is_recv_v<P> && is_keyed_step_v<P> && StoringRead<Poll, resource_type, LabelWord>
    void recv(Poll) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // A crash branch head gives the crash record.  No transport runs.
    template <typename P = protocol>
        requires is_recv_v<P> && is_crash_payload_v<typename P::message_type>
    [[nodiscard]] constexpr auto recv() && {
        return CrashSessionDoor::recv(std::move(*this));
    }

    // ── branch ───────────────────────────────────────────────────────
    //
    // Poll is a polling read of a word, fixy::Option<LabelWord>(Resource&)
    // with the LabelWord of fixy/session/LabelWord.h.
    // It returns a wire word when a message from the peer is queued, and no
    // value otherwise.  Between polls the decorator waits through the watch
    // and checks the peer.  A declared read would wait inside the transport,
    // where no crash is seen, so the decorator refuses it.
    //
    // The decorator polls the word and gives it to branch_indexed of the
    // inner handle, which enters the branch that the word names
    // (branch_of_wire_word in fixy/session/Transport.h).  A crash branch is
    // no label, so no word names it.  On a crash the decorator enters the
    // crash branch through HandleFactory::recover, with the context of the
    // mint, and no word is read.  A positional branch that
    // opens with a reception waits for the payload of the label, from the
    // sender of the Offer.  A keyed branch whose payload is not void waits
    // for the value of its payload, from the same sender.
    //
    // The index of the branch decides where its handle stands inside the
    // message, and not the type of the handle.  In a keyed choice, one
    // branch can stand at the value step Recv<U, K> while another branch
    // with a payload of void continues with the same Recv<U, K> as a new
    // message.
    //
    // The handler stores no borrow outside its call, as in the branch of the
    // inner handle.
    template <typename Poll, typename Handler, typename P = protocol>
        requires is_offer_v<P> && ReadGates<Poll, resource_type, LabelWord>
              && ::foundation::core::StoresNoBorrowOutside<Handler>
    constexpr auto branch(Poll poll, Handler handler) && {
        return CrashSessionDoor::branch(std::move(*this), std::move(poll), std::move(handler));
    }
    template <typename Poll, typename Handler, typename P = protocol>
        requires is_offer_v<P> && ReadGates<Poll, resource_type, LabelWord>
                  && (!::foundation::core::StoresNoBorrowOutside<Handler>)
    void branch(Poll, Handler) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // The twins of the gates of the poll of the word, as for a reception.
    template <typename Poll, typename Handler, typename P = protocol>
        requires is_offer_v<P> && ::foundation::core::LinearBody<Poll>
    void branch(Poll, Handler) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
    template <typename Poll, typename Handler, typename P = protocol>
        requires is_offer_v<P> && StoringRead<Poll, resource_type, LabelWord>
    void branch(Poll, Handler) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // ── close ────────────────────────────────────────────────────────
    template <typename P = protocol>
        requires is_terminal_state_v<P>
    [[nodiscard]] constexpr resource_type close() && {
        return std::move(inner_).close();
    }

    // ── crash ────────────────────────────────────────────────────────
    //
    // Stops the local endpoint and reports it through the cell of this
    // endpoint, which the peer watches.  The report carries the count that
    // this session wrote into the cell, so the peer takes its crash branch
    // once every counted message has arrived.  The endpoint is then at the
    // runtime type Stop, where no operation exists, so the call gives back
    // the Resource instead of a handle.  Rule r-↯ does not apply to a
    // process that has already ended, so End has no crash().  A crash never
    // falls inside one message: after a positional label whose branch opens
    // with a send, or after the label word of a keyed message with a value,
    // the payload goes first.
    template <typename P = protocol>
        requires(!is_terminal_state_v<P>)
    [[nodiscard]] resource_type crash(CrashCause cause) && {
        static_assert(!reliable_set_contains_v<Reliable, Self>,
                      "fixy::session::diagnostic [Crash_Of_Reliable_Role]: crash(): the local role is in the "
                      "reliable set.  Rule r-↯ lets only a role outside the reliable set crash.  Remove the "
                      "role from the reliable set, or do not crash it.");
        static_assert(!detail::crash_transport::is_payload_to_send_v<Position>,
                      "fixy::session::diagnostic [Crash_Splits_A_Message]: crash(): this endpoint sent a label, "
                      "and the payload of that label has not gone: the payload that opens its branch, or the "
                      "value of a keyed message.  The label and the payload are one message, so a crash here "
                      "delivers half of it, and the peer waits in a position with no crash branch.  Send the "
                      "payload first, then crash.");
        return CrashSessionDoor::crash(std::move(*this), cause);
    }

    template <typename Reason>
        requires DetachReason<Reason> && EndsWithNoConsumer<resource_type>
    constexpr void detach(Reason reason) && noexcept {
        std::move(inner_).detach(reason);
    }
    template <typename Reason>
        requires DetachReason<Reason> && (!EndsWithNoConsumer<resource_type>)
    void detach(Reason) && = delete(CRUCIBLE_SESSION_DROPS_RESOURCE_REFUSAL);

    template <typename Reason>
        requires DetachReason<Reason>
    [[nodiscard]] constexpr resource_type detach_with_resource(Reason reason) && {
        return std::move(inner_).detach_with_resource(reason);
    }

    [[nodiscard]] constexpr ShownResource<resource_type>& resource() & noexcept { return inner_.resource(); }
    [[nodiscard]] constexpr std::remove_reference_t<resource_type> const& resource() const& noexcept {
        return inner_.resource();
    }
};

// ── The mint ─────────────────────────────────────────────────────────

// The mint takes the cell of the pair of the peer and this endpoint, which
// it reads, and the one writer of the cell of each pair of this endpoint
// and a receiver, which it counts into: the peer, and the third role that
// the protocol sends to.  A protocol that sends to no third role takes no
// third writer.  The body reads the writers at run time, so the mint is not
// constexpr.
template <typename Proto, typename Self, typename Peer, typename Reliable = NoReliableRoles,
          AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource,
          typename Third = NoThirdRole>
    requires CtxFitsCrashSession<Ctx, Proto, Self, Peer, Reliable, Resource, Third>
[[nodiscard]] auto mint_crash_session(Ctx const& ctx, Resource resource, const CrashCell<Peer, Self>& peer_cell,
                                      CrashWriter<Self, Peer> own, CrashWriter<Self, Third> third = {},
                                      MintSite site = {}) noexcept {
    return CrashSessionDoor::open<Proto, Self, Peer, Reliable, Policy>(ctx, std::forward<Resource>(resource), peer_cell,
                                                                       std::move(own), std::move(third), site);
}

template <typename Proto, typename Self, typename Peer, typename Reliable = NoReliableRoles,
          AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource,
          typename Third = NoThirdRole>
    requires RefusedForItsBorrow<Resource>
void mint_crash_session(Ctx const&, Resource, const CrashCell<Peer, Self>&, CrashWriter<Self, Peer>,
                        CrashWriter<Self, Third> = {},
                        MintSite = {}) = delete(CRUCIBLE_RESOURCE_KEEPS_A_BORROW_REFUSAL);

// The decorator keeps the cell's address, so a temporary cell would
// dangle before the first step.
template <typename Proto, typename Self, typename Peer, typename Reliable = NoReliableRoles,
          AbandonmentPolicy Policy = DefaultAbandonmentPolicy, typename Ctx, typename Resource,
          typename Third = NoThirdRole>
void mint_crash_session(Ctx const&, Resource, const CrashCell<Peer, Self>&&, CrashWriter<Self, Peer>,
                        CrashWriter<Self, Third> = {}, MintSite = {}) =
    delete("[Crash_Cell_Temporary] mint_crash_session: the detector cell is a temporary.  The decorator keeps its "
           "address, so the cell must outlive every handle of the session.");

}  // namespace fixy::session

namespace fixy::session::detail::crash_transport::armed_witness {
struct Alice {};
struct Bob {};
struct Msg {};
using Guarded = Offer<Recv<Msg, End>, Recv<Crash<Bob>, End>>;
using Bare = Recv<Msg, End>;
}  // namespace fixy::session::detail::crash_transport::armed_witness

template <>
struct foundation::contracts::armed_cell<::fixy::session::is_crash_session_admissible> {
    using accepts =
        witnesses<::fixy::session::CrashSession<::fixy::session::detail::crash_transport::armed_witness::Guarded,
                                                ::fixy::session::detail::crash_transport::armed_witness::Alice,
                                                ::fixy::session::detail::crash_transport::armed_witness::Bob,
                                                ::fixy::session::ReliableSet<>>>;
    using refuses =
        witnesses<int,
                  ::fixy::session::CrashSession<::fixy::session::detail::crash_transport::armed_witness::Bare,
                                                ::fixy::session::detail::crash_transport::armed_witness::Alice,
                                                ::fixy::session::detail::crash_transport::armed_witness::Bob,
                                                ::fixy::session::ReliableSet<>>,
                  ::fixy::session::CrashSession<::fixy::session::detail::crash_transport::armed_witness::Guarded,
                                                ::fixy::session::detail::crash_transport::armed_witness::Bob,
                                                ::fixy::session::detail::crash_transport::armed_witness::Bob,
                                                ::fixy::session::ReliableSet<>>>;
};
