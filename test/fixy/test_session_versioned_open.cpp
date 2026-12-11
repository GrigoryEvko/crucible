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
#include <utility>

namespace test_session_versioned_open_types {

namespace s = ::fixy::session;
namespace tr = ::fixy::session::transition;

struct[[= s::label_number{7}]] Grow {};
struct[[= s::label_number{9}]][[= s::label_until{3}]] Shrink {};
struct[[= s::label_number{9}]] ShrinkOfTheOldBuild {};
struct[[= s::label_number{11}]][[= s::label_since{2}]] Pause {};

// The same label as Grow, under another name in another namespace.
namespace moved {
struct[[= s::label_number{7}]] Grown {};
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
    test_session_versioned_open_types::run_downgrade_below_the_oldest_version();
    test_session_versioned_open_types::run_refusals_of_an_accept();
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                        "test_session_versioned_open: OK\n");
    return 0;
}
