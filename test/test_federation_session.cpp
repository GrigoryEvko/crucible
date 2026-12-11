// The session protocol of the federation (crucible/cipher/FederationProtocol.h)
// on a carrier between two hosts.
//
// The protocol has three roles, and a carrier joins two of them.  So the
// sender and the coordinator open the view of their pair through the
// versioned door (fixy/session/VersionedSession.h), and the receiver and
// the coordinator open the view of theirs.  The two ends of each pair find
// one digest, and the two pairs find two digests.  The same carrier refuses
// the local type of a role with no versions, and the local type of a role
// that names its peers.

#include <crucible/cipher/FederationProtocol.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/Projection.h>
#include <fixy/session/VersionedSession.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace fed = ::crucible::cipher::federation;
namespace s = ::fixy::session;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// A carrier that leaves its host.
struct Socket {
    static constexpr s::SessionReach session_reach = s::SessionReach::Host;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

// The protocol of each end of the two pairs that talk.
using SenderToCoord = s::pair_view_t<fed::SenderProto<>, fed::CoordRole>;
using CoordToSender = s::pair_view_t<fed::CoordProto<>, fed::SenderRole>;
using ReceiverToCoord = s::pair_view_t<fed::ReceiverProto<>, fed::CoordRole>;
using CoordToReceiver = s::pair_view_t<fed::CoordProto<>, fed::ReceiverRole>;

// The two ends of each pair agree, and the two pairs differ.
static_assert(s::version_digest_v<SenderToCoord, 1> == s::version_digest_v<CoordToSender, 1>,
              "the sender and the coordinator find one digest");
static_assert(s::version_digest_v<ReceiverToCoord, 1> == s::version_digest_v<CoordToReceiver, 1>,
              "the receiver and the coordinator find one digest");
static_assert(s::version_digest_v<SenderToCoord, 1> != s::version_digest_v<ReceiverToCoord, 1>,
              "the two pairs run two protocols");

// True when the carrier opens P through the plain door, or through the
// versioned door.
template <class P>
concept opens_plainly = requires { s::mint_session<P>(kTest, Socket{}); };
template <class P>
concept opens_versioned =
    requires(::fixy::View<std::byte const> accept) { s::mint_versioned_session<P>(kTest, Socket{}, 1, accept); };

// The local type of a role with no versions does not travel, and the local
// type of a role names its peers, so the carrier refuses both.
static_assert(opens_versioned<SenderToCoord> && opens_versioned<CoordToSender>);
static_assert(!opens_plainly<fed::SenderLocal<>>);
static_assert(!opens_plainly<s::pair_view_t<fed::SenderLocal<>, fed::CoordRole>>);
static_assert(!opens_versioned<fed::SenderProto<>>);

// The handle of one end of a pair after the exchange of the hello frames.
// The protocol has one version, so the door gives the handle of version 1
// itself.  The handle is linear, so the test detaches it.
template <class Own, class Peer>
void open_one_end() {
    s::HelloBytes const peer_offer = s::hello_offer<Peer>();
    s::HelloBytes const own_offer = s::hello_offer<Own>();
    std::uint32_t const own_agreed = s::agree_version<Own>(peer_offer.view()).expect("the two ends share version 1");
    std::uint32_t const peer_agreed = s::agree_version<Peer>(own_offer.view()).expect("the two ends share version 1");
    CRUCIBLE_TEST_ASSERT(kTest, own_agreed == 1 && peer_agreed == 1);
    s::HelloBytes const peer_accept = s::hello_accept<Peer>(peer_agreed);

    using AtOne = decltype(s::mint_session<s::one_version_t<Own, 1>>(kTest, Socket{}));
    static_assert(std::is_same_v<s::versioned_handles_t<Own, ::fixy::TestRunnerCtx, Socket>, AtOne>);
    AtOne handle = s::mint_versioned_session<Own>(kTest, Socket{}, own_agreed, peer_accept.view())
                       .expect("the accept of the peer names version 1 with the same digest");
    std::move(handle).detach(s::detach_reason::TestInstrumentation{});
}

void run_each_pair_opens() {
    open_one_end<SenderToCoord, CoordToSender>();
    open_one_end<CoordToSender, SenderToCoord>();
    open_one_end<ReceiverToCoord, CoordToReceiver>();
    open_one_end<CoordToReceiver, ReceiverToCoord>();
}

// The accept of the other pair names another digest at version 1.
void run_other_pair_is_refused() {
    s::HelloBytes const other_accept = s::hello_accept<CoordToReceiver>(1);
    auto refused = s::mint_versioned_session<SenderToCoord>(kTest, Socket{}, 1, other_accept.view());
    s::VersionRefusal const refusal = std::move(refused).match(
        [](auto handles) noexcept -> s::VersionRefusal {
            static_cast<void>(handles);
            ::fixy::unreachable();
        },
        [](s::VersionRefusal reason) noexcept { return reason; });
    CRUCIBLE_TEST_ASSERT(kTest, refusal.kind == s::VersionRefusalKind::digest_mismatch);
    CRUCIBLE_TEST_ASSERT(kTest, refusal.theirs == s::version_digest_v<CoordToReceiver, 1>);
    CRUCIBLE_TEST_ASSERT(kTest, s::own_digest_of<SenderToCoord>(refusal) == s::version_digest_v<SenderToCoord, 1>);
}

// The body of a message owns a copy of the payload of a decoded entry, so it
// outlives the input buffer.  A body that borrowed the buffer would read a
// dead object below, which the address sanitizer reports.
[[nodiscard]] fed::FederationEntryBody body_of_a_buffer_that_ends() {
    ::fixy::FixedArray<std::byte, 4> const input{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
    fed::FederationEntryView const entry{.payload = ::fixy::View<std::byte const>{input.view()}};
    return fed::copy_federation_body(::foundation::effects::testing::test().alloc, entry);
}

void run_body_owns_its_bytes() {
    ::fixy::FixedArray<std::byte, 4> const expected{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
    fed::FederationEntryBody const body = body_of_a_buffer_that_ends();
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(body.bytes.view(), expected.view()));
}

}  // namespace

int main() {
    run_each_pair_opens();
    run_other_pair_is_refused();
    run_body_owns_its_bytes();
    ::fixy::check::pass(kTest, "test_federation_session: OK\n");
    return 0;
}
