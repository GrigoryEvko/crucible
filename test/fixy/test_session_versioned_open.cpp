// The open door of a versioned session (fixy/session/VersionedSession.h).
//
// Two builds of one protocol run two versions: the older build speaks
// versions 1 and 2, and the newer build speaks versions 1 to 3.  Each end
// offers, agrees, accepts and opens, and both run version 2.  The test also
// shows each refusal: a frame that is not valid, a version below the oldest
// version of one end, an accept of another version, and an accept with
// another digest, which names the digests of the two ends.

#include <fixy/check/Check.h>
#include <fixy/Ctx.h>
#include <fixy/session/Projection.h>
#include <fixy/session/VersionedSession.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace test_session_versioned_open_types {

namespace s = ::fixy::session;
namespace tr = ::fixy::session::transition;

struct[[= ::foundation::reflect::stable_number{7}]] Grow {};
struct[[= ::foundation::reflect::stable_number{9}]][[= s::label_until{3}]] Shrink {};
struct[[= ::foundation::reflect::stable_number{9}]] ShrinkOfTheOldBuild {};
struct[[= ::foundation::reflect::stable_number{11}]][[= s::label_since{2}]] Pause {};

// The same label as Grow, under another name in another namespace.
namespace moved {
struct[[= ::foundation::reflect::stable_number{7}]] Grown {};
}  // namespace moved

template <class Label>
using Pick = s::Send<s::Labelled<Label, void>, s::End>;

using NewBuild = s::Versioned<s::Versions{.oldest = 1, .current = 3}, s::Select<Pick<Grow>, Pick<Shrink>, Pick<Pause>>>;
using OldBuild =
    s::Versioned<s::Versions{.oldest = 1, .current = 2}, s::Select<Pick<Grow>, Pick<ShrinkOfTheOldBuild>, Pick<Pause>>>;
using RenamedBuild =
    s::Versioned<s::Versions{.oldest = 1, .current = 3}, s::Select<Pick<moved::Grown>, Pick<Shrink>, Pick<Pause>>>;
using StrictBuild = s::Versioned<s::Versions{.oldest = 3, .current = 3}, s::Select<Pick<Grow>, Pick<Pause>>>;
using OtherBuild = s::Versioned<s::Versions{.oldest = 1, .current = 2},
                                s::Select<s::Send<s::Labelled<Grow, int>, s::End>, Pick<Shrink>, Pick<Pause>>>;

// The digests read the numbers of the labels, so a rename keeps them, and
// the two builds agree at version 2.
static_assert(s::version_digest_v<NewBuild, 2> == s::version_digest_v<OldBuild, 2>,
              "the two builds run one protocol at version 2");
static_assert(s::version_digest_v<NewBuild, 2> == s::version_digest_v<s::dual_of_t<OldBuild>, 2>,
              "the end that runs the dual protocol gives the same digest");
static_assert(s::version_digest_v<NewBuild, 3> == s::version_digest_v<RenamedBuild, 3>,
              "a rename of a label keeps the digest");
static_assert(s::version_digest_v<NewBuild, 2> != s::version_digest_v<NewBuild, 3>,
              "version 3 drops Shrink, so its digest moves");
static_assert(s::version_digest_v<NewBuild, 2> != s::version_digest_v<OtherBuild, 2>,
              "a payload of another type moves the digest");

// A payload and the same payload under another name in another namespace,
// with one number.  The digest reads the number of each payload and no name,
// so the rename keeps it, and a payload of another number moves it.
struct[[= ::foundation::reflect::stable_number{20}]] Reading {
    int value = 0;
};
struct[[= ::foundation::reflect::stable_number{21}]] Sample {
    int value = 0;
};
namespace moved {
struct[[= ::foundation::reflect::stable_number{20}]] Measure {
    int value = 0;
};
}  // namespace moved
template <class Payload>
using Report = s::Versioned<s::Versions{.oldest = 1, .current = 1}, s::Send<s::Labelled<Grow, Payload>, s::End>>;
static_assert(s::version_digest_v<Report<Reading>, 1> == s::version_digest_v<Report<moved::Measure>, 1>,
              "a rename of a payload keeps the digest");
static_assert(s::version_digest_v<Report<Reading>, 1> != s::version_digest_v<Report<Sample>, 1>,
              "a payload of another number moves the digest");

// A global type with three roles.  The client asks the server, the server
// loads from the store, and the server answers the client with a hit or a
// miss.  The store does not see the answer, and the client and the store
// never talk.
struct Client {};
struct Server {};
struct Store {};
struct[[= ::foundation::reflect::stable_number{1}]] Ask {};
struct[[= ::foundation::reflect::stable_number{2}]] Load {};
struct[[= ::foundation::reflect::stable_number{3}]] Loaded {};
struct[[= ::foundation::reflect::stable_number{4}]] Hit {};
struct[[= ::foundation::reflect::stable_number{5}]] Miss {};

namespace g = ::fixy::session::global;
using Lookup =
    g::Rec<g::Msg<Client, Server, Ask, int,
                  g::Msg<Server, Store, Load, int,
                         g::Msg<Store, Server, Loaded, int,
                                g::Comm<Server, Client, g::Branch<Hit, int, g::Var>, g::Branch<Miss, int, g::Var>>>>>>;

inline constexpr s::Versions kLookupVersions{.oldest = 1, .current = 1};
template <class Role>
using LookupOf = s::Versioned<kLookupVersions, typename s::project_t<Lookup, Role>::local>;

// The local type of a role names its peers, so it opens only the view of a
// pair.  The views of the two ends of a pair are duals, and the choice of
// the server toward the client is one view toward the store.
static_assert(!s::is_binary_protocol_v<LookupOf<Server>>);
static_assert(s::is_binary_protocol_v<s::pair_view_t<LookupOf<Server>, Store>>);
static_assert(
    std::is_same_v<s::dual_of_t<s::pair_view_t<LookupOf<Server>, Store>>, s::pair_view_t<LookupOf<Store>, Server>>);
static_assert(
    std::is_same_v<s::dual_of_t<s::pair_view_t<LookupOf<Server>, Client>>, s::pair_view_t<LookupOf<Client>, Server>>);
static_assert(std::is_same_v<s::pair_view_t<LookupOf<Client>, Store>, s::Versioned<kLookupVersions, s::End>>,
              "a loop with no message toward the peer is End");

// The two ends of each pair find one digest, and the two pairs differ.
static_assert(s::version_digest_v<s::pair_view_t<LookupOf<Server>, Store>, 1>
              == s::version_digest_v<s::pair_view_t<LookupOf<Store>, Server>, 1>);
static_assert(s::version_digest_v<s::pair_view_t<LookupOf<Server>, Client>, 1>
              == s::version_digest_v<s::pair_view_t<LookupOf<Client>, Server>, 1>);
static_assert(s::version_digest_v<s::pair_view_t<LookupOf<Server>, Store>, 1>
              != s::version_digest_v<s::pair_view_t<LookupOf<Server>, Client>, 1>);

namespace {

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// A carrier that leaves its host: the reach rule asks a Versioned protocol.
struct Socket {
    static constexpr s::SessionReach session_reach = s::SessionReach::Host;
    std::uint64_t written = 0;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

inline constexpr auto write_word = [](Socket& own, s::LabelWord word) noexcept {
    own.written = std::to_underlying(word);
    return true;
};

// The refusal of an open door that must refuse.  The handles of the door
// are linear, so the rvalue match takes the result, and the arm of the
// handles ends the process.
template <class Opened>
[[nodiscard]] s::VersionRefusal refusal_of(Opened&& opened) noexcept {
    return static_cast<Opened&&>(opened).match(
        [](auto handles) noexcept -> s::VersionRefusal {
            static_cast<void>(handles);
            ::fixy::unreachable();
        },
        [](s::VersionRefusal refusal) noexcept { return refusal; });
}

// The two ends of the exchange, on one thread.
void run_two_builds_agree_on_version_2() {
    s::HelloBytes const new_offer = s::hello_offer<NewBuild>();
    s::HelloBytes const old_offer = s::hello_offer<OldBuild>();
    std::uint32_t const new_agreed = s::agree_version<NewBuild>(old_offer.view()).expect("the builds share 2");
    std::uint32_t const old_agreed = s::agree_version<OldBuild>(new_offer.view()).expect("the builds share 2");
    CRUCIBLE_TEST_ASSERT(kTest, new_agreed == 2 && old_agreed == 2);
    s::HelloBytes const new_accept = s::hello_accept<NewBuild>(new_agreed);
    s::HelloBytes const old_accept = s::hello_accept<OldBuild>(old_agreed);

    using NewAt2 = decltype(s::mint_session<s::one_version_t<NewBuild, 2>>(kTest, Socket{}));
    auto new_handles =
        s::mint_versioned_session<NewBuild>(kTest, Socket{}, new_agreed, old_accept.view()).expect("the accept fits");
    CRUCIBLE_TEST_ASSERT(kTest, new_handles.template is<NewAt2>());
    Socket const new_end = std::move(new_handles)
                               .template expect<NewAt2>("the handle of version 2")
                               .template select<2>(write_word)
                               .close();
    CRUCIBLE_TEST_ASSERT(kTest, new_end.written == (std::uint64_t{11} | tr::label_word_bit));

    using OldAt2 = decltype(s::mint_session<s::one_version_t<OldBuild, 2>>(kTest, Socket{}));
    auto old_handles =
        s::mint_versioned_session<OldBuild>(kTest, Socket{}, old_agreed, new_accept.view()).expect("the accept fits");
    Socket const old_end = std::move(old_handles)
                               .template expect<OldAt2>("the handle of version 2")
                               .template select<1>(write_word)
                               .close();
    CRUCIBLE_TEST_ASSERT(kTest, old_end.written == (std::uint64_t{9} | tr::label_word_bit));

    // The peer that receives runs the dual protocol, and it agrees on the
    // same version and finds the same digest in the accept of the sender.
    using OldReceiver = s::dual_of_t<OldBuild>;
    std::uint32_t const receiver_agreed =
        s::agree_version<OldReceiver>(new_offer.view()).expect("the receiver shares 2 with the sender");
    s::HelloFrame const sender_accept = s::decode_hello(new_accept.view()).expect("the accept is valid");
    CRUCIBLE_TEST_ASSERT(kTest, receiver_agreed == 2
                                    && sender_accept.digest == s::own_digest_at<OldReceiver>(receiver_agreed));
}

// A protocol of one version gives the handle of that version itself, since
// a OneOf holds two alternatives or more.
void run_one_version_gives_its_handle() {
    s::HelloBytes const new_offer = s::hello_offer<NewBuild>();
    std::uint32_t const agreed = s::agree_version<StrictBuild>(new_offer.view()).expect("the builds share 3");
    CRUCIBLE_TEST_ASSERT(kTest, agreed == 3);
    s::HelloBytes const new_accept = s::hello_accept<NewBuild>(3);

    using AtThree = decltype(s::mint_session<s::one_version_t<StrictBuild, 3>>(kTest, Socket{}));
    static_assert(std::is_same_v<s::versioned_handles_t<StrictBuild, ::fixy::TestRunnerCtx, Socket>, AtThree>);
    Socket const strict_end = s::mint_versioned_session<StrictBuild>(kTest, Socket{}, agreed, new_accept.view())
                                  .expect("the accept fits")
                                  .template select<1>(write_word)
                                  .close();
    CRUCIBLE_TEST_ASSERT(kTest, strict_end.written == (std::uint64_t{11} | tr::label_word_bit));
}

// A peer of an older version cannot take this end below its oldest version.
void run_downgrade_below_the_oldest_version() {
    s::HelloBytes const old_offer = s::hello_offer<OldBuild>();
    auto const refused = s::agree_version<StrictBuild>(old_offer.view());
    CRUCIBLE_TEST_ASSERT(kTest, refused.is_err());
    s::VersionRefusal const refusal = refused.err().expect("the reason of the refusal");
    CRUCIBLE_TEST_ASSERT(kTest, refusal.kind == s::VersionRefusalKind::below_oldest && refusal.version == 2);
}

// A frame that is not valid, an accept of another version, and an accept
// with another digest at the agreed version.
void run_refusals_of_an_accept() {
    s::HelloBytes const garbage{};
    auto const not_a_frame = s::agree_version<NewBuild>(garbage.view());
    CRUCIBLE_TEST_ASSERT(kTest, not_a_frame.is_err());
    s::VersionRefusal const frame_refusal = not_a_frame.err().expect("the reason of the refusal");
    CRUCIBLE_TEST_ASSERT(kTest, frame_refusal.kind == s::VersionRefusalKind::frame_not_valid
                                    && frame_refusal.frame == s::HelloRefusal::wrong_magic);

    s::HelloBytes const accept_of_3 = s::hello_accept<NewBuild>(3);
    s::VersionRefusal const version_refusal =
        refusal_of(s::mint_versioned_session<NewBuild>(kTest, Socket{}, 2, accept_of_3.view()));
    CRUCIBLE_TEST_ASSERT(kTest, version_refusal.kind == s::VersionRefusalKind::version_not_agreed
                                    && version_refusal.version == 3);

    s::HelloBytes const other_accept = s::hello_accept<OtherBuild>(2);
    s::VersionRefusal const digest_refusal =
        refusal_of(s::mint_versioned_session<NewBuild>(kTest, Socket{}, 2, other_accept.view()));
    CRUCIBLE_TEST_ASSERT(kTest, digest_refusal.kind == s::VersionRefusalKind::digest_mismatch);
    CRUCIBLE_TEST_ASSERT(kTest, digest_refusal.theirs == s::version_digest_v<OtherBuild, 2>);
    CRUCIBLE_TEST_ASSERT(kTest, s::own_digest_of<NewBuild>(digest_refusal) == s::version_digest_v<NewBuild, 2>);
}

}  // namespace

}  // namespace test_session_versioned_open_types

int main() {
    test_session_versioned_open_types::run_two_builds_agree_on_version_2();
    test_session_versioned_open_types::run_one_version_gives_its_handle();
    test_session_versioned_open_types::run_downgrade_below_the_oldest_version();
    test_session_versioned_open_types::run_refusals_of_an_accept();
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                        "test_session_versioned_open: OK\n");
    return 0;
}
