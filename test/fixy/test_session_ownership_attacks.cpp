// Attacks on ownership transfer that use the discipline correctly.
//
// Every attack here is legal code through the public surface: no
// reinterpret_cast, no const_cast, no undefined behavior, no namespace
// reopened and no friend door.  test_cheat_probe.cpp covers those.  Each
// attack tries to end with a permission lost or held twice, a read proof
// that outlives its source, or a token on the wire that no set records.
//
// An attack that the discipline refuses is a static assertion here, or a
// negative fixture when the refusal is a compile error.  An attack that
// compiles and goes wrong is a finding, and it is fixed.  A second use of
// a moved-from token is legal C++, so the rule use-after-move
// (utils/assay/guard/engines/tsast/use_after_move.py) refuses it in the
// source.  The section at the foot states that attack.
//
// The run-time attacks run under a watchdog that aborts with a
// diagnostic, so a lost wakeup fails the test and does not hang it.

#include <fixy/Ctx.h>
#include <fixy/Secret.h>
#include <fixy/Tagged.h>
#include <fixy/session/Classification.h>
#include <fixy/session/Classified.h>
#include <fixy/session/Delegate.h>
#include <fixy/session/Flow.h>
#include <foundation/Brand.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/ReadView.h>
#include <foundation/permissions/SharedPermission.h>

#include <any>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace fp = ::foundation::permissions;
namespace sess = ::fixy::session;

// Two classes that hold an address and a size.  The second states that it
// is data, with a payload rule of the role data: its address names bytes of
// the process, and no token, no loan and no endpoint.
// The address is a pointer to void from outside, in the Tagged of the base,
// so the walk reaches the pointer through the member of the Tagged.
namespace ownership_attacks_data {
using Address = ::fixy::Tagged<void*, ::fixy::tags::source::External>;
struct HoldsAddress {
    Address base{};
    std::size_t size = 0;
};
struct StatesAddress {
    Address base{};
    std::size_t size = 0;
};
// A class outside the base states that it is data with a member type of its
// own: its address names bytes of the process.
struct StatesByMember {
    using session_payload_is_data = void;
    Address base{};
};
// A derived class does not inherit the statement, so its own pointer counts.
struct InheritsStatement : StatesByMember {
    Address other{};
};
}  // namespace ownership_attacks_data

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[states-payload-rule](declaration): the test states a payload rule of the role data for a class of its own file")
namespace fixy::session::combinators::ownership_attacks_data {
inline constexpr ::fixy::session::transition::payload_rule states_address{
    .shape = ^^::ownership_attacks_data::StatesAddress, .role = ::fixy::session::transition::payload_role::data};
inline constexpr ::fixy::session::transition::seal payload_rule_seal{
    .kind = ^^::fixy::session::transition::payload_rule, .count = 1};
}  // namespace fixy::session::combinators::ownership_attacks_data
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace ownership_attacks {

using ::ownership_attacks_data::HoldsAddress;
using ::ownership_attacks_data::InheritsStatement;
using ::ownership_attacks_data::StatesAddress;
using ::ownership_attacks_data::StatesByMember;

struct X {
    using permission_row = ::foundation::effects::Row<>;
};
struct Y {
    using permission_row = ::foundation::effects::Row<>;
};
using XAlias = X;

// The brand of the type checks.  No check mints a token of it.  A second
// brand stands for a second root of one tag.
struct TestBrand {};
struct OtherBrand {};

// The token of each region, as an element of a held set.
using TokenX = fp::Permission<X, TestBrand>;
using TokenY = fp::Permission<Y, TestBrand>;

using TX = sess::Transferable<int, X, TestBrand>;
using TY = sess::Transferable<int, Y, TestBrand>;
using BX = sess::Borrowed<int, X, TestBrand>;
using RX = sess::Released<int, X, TestBrand>;

using Refusal = sess::detail::PayloadRefusal;

template <class P>
inline constexpr Refusal refusal_of = sess::detail::payload_facts_of(^^P).refusal;

template <class P, class... Elements>
inline constexpr bool sender_requires_exactly =
    fp::perm_set_equal(^^typename sess::payload_perm_delta<P>::sender_requires, ^^fp::PermSet<Elements...>);

template <class P, class... Elements>
inline constexpr bool receiver_gains_exactly =
    fp::perm_set_equal(^^typename sess::payload_perm_delta<P>::receiver_gains, ^^fp::PermSet<Elements...>);

// ── Laundering a token through a container or a wrapper ─────────────
//
// Each shape below tries to move a token with no set change.  The walk
// reads every component, so each one is either counted, which is not a
// laundering, or refused with the reason that names the shape.

template <class U>
struct Wrap {
    U inner;
};
struct HoldsPointer {
    TX* token = nullptr;
};
struct HoldsReference {
    TX& token;
};
struct HoldsArray {
    TX tokens[2];
};
struct HoldsPrivate {
    explicit HoldsPrivate(TX t) : token{std::move(t)} {}

private:
    TX token;
};
struct HoldsCompactToken {
    [[no_unique_address]] TokenX token;
    int value = 0;
};
struct Derived : TX {
    using TX::TX;
};
struct HoldsView {
    fp::ReadView<X> view;
};
// The static member would be refused as a field, but it is no part of a value
// of the class.  A static member of a token itself is refused at its
// declaration (neg_session_static_member_of_a_transferable).
struct HoldsStatic {
    static HoldsPointer kept;
    int value = 0;
};
union RawUnion {
    TokenX token;
    int value;
    ~RawUnion() {}
};
struct Declared;
template <class T>
struct DeclaredTemplate;
template <class T>
struct BoxesToken {
    T tag{};
    TX token;
};

// Counted, not laundered: the walk reaches the token owned, with its brand.
static_assert(sender_requires_exactly<std::tuple<TX, int>, TokenX>);
static_assert(sender_requires_exactly<std::pair<int, TX>, TokenX>);
static_assert(sender_requires_exactly<Wrap<Wrap<Wrap<TX>>>, TokenX>);
static_assert(sender_requires_exactly<Derived, TokenX>, "a base is owned, so inheritance moves the token");
static_assert(sender_requires_exactly<HoldsPrivate, TokenX>, "a private member is read, so access hides nothing");
static_assert(sender_requires_exactly<HoldsCompactToken, TokenX>);
static_assert(sender_requires_exactly<TokenX, TokenX>, "a bare token moves as a Transferable does");
static_assert(sender_requires_exactly<std::tuple<TX, TY>, TokenX, TokenY>);
static_assert(sender_requires_exactly<sess::Transferable<TY, X, TestBrand>, TokenX, TokenY>,
              "a token inside a marker is counted too");
static_assert(sender_requires_exactly<sess::Borrowed<TY, X, TestBrand>, TokenX, TokenY>);
static_assert(receiver_gains_exactly<sess::Borrowed<TY, X, TestBrand>, sess::BorrowedIn<X, TestBrand>, TokenY>);
static_assert(sender_requires_exactly<sess::Transferable<int, X, OtherBrand>, fp::Permission<X, OtherBrand>>,
              "the marker names the brand of the token that it moves");
static_assert(!sender_requires_exactly<sess::Transferable<int, X, OtherBrand>, TokenX>,
              "a marker of one brand needs no token of another brand");

// Refused behind a pointer or a reference: a second name for a token
// that stays with the sender.
static_assert(refusal_of<TX*> == Refusal::TokenBehindPointer);
static_assert(refusal_of<TX&> == Refusal::TokenBehindPointer, "a payload typed as a reference moves nothing");
static_assert(refusal_of<const TX&> == Refusal::TokenBehindPointer);
static_assert(refusal_of<TX&&> == Refusal::TokenBehindPointer);
static_assert(refusal_of<HoldsPointer> == Refusal::TokenBehindPointer);
static_assert(refusal_of<HoldsReference> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::unique_ptr<TX>> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::shared_ptr<TX>> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::weak_ptr<TX>> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::vector<TX>> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::span<TX>> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::reference_wrapper<TX>> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::atomic<TX*>> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::pair<std::unique_ptr<TX>, int>> == Refusal::TokenBehindPointer);
// A specialization behind a pointer is read for its members, so a token
// that no template argument names is refused too.  Without that read,
// std::unique_ptr<BoxesToken<int>> would be a plain payload, and the
// sender would keep the region while the recipient owned the token.
static_assert(refusal_of<BoxesToken<int>*> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::unique_ptr<BoxesToken<int>>> == Refusal::TokenBehindPointer);
static_assert(refusal_of<std::vector<BoxesToken<int>>> == Refusal::TokenBehindPointer);
static_assert(refusal_of<BoxesToken<int>&> == Refusal::TokenBehindPointer);
static_assert(!sess::is_plain_payload_v<std::unique_ptr<BoxesToken<int>>>);

// Refused in a union: the token can be absent at run time.
static_assert(refusal_of<std::optional<TX>> == Refusal::TokenInUnion);
static_assert(refusal_of<std::variant<TX, int>> == Refusal::TokenInUnion);
static_assert(refusal_of<std::expected<TX, int>> == Refusal::TokenInUnion);
static_assert(refusal_of<std::expected<int, TX>> == Refusal::TokenInUnion);
static_assert(refusal_of<RawUnion> == Refusal::TokenInUnion);
static_assert(refusal_of<std::tuple<std::optional<TX>>> == Refusal::TokenInUnion);

// Refused in an array: several tokens of one tag.
static_assert(refusal_of<std::array<TX, 2>> == Refusal::TokenInArray);
static_assert(refusal_of<std::array<TX, 1>> == Refusal::TokenInArray);
static_assert(refusal_of<HoldsArray> == Refusal::TokenInArray);
static_assert(refusal_of<TX[1]> == Refusal::TokenInArray);

// Refused behind type erasure: the static type does not say what it
// holds.
static_assert(refusal_of<std::function<void()>> == Refusal::TypeErasure);
static_assert(refusal_of<std::move_only_function<void()>> == Refusal::TypeErasure);
static_assert(refusal_of<std::copyable_function<void()>> == Refusal::TypeErasure);
static_assert(refusal_of<std::function_ref<void()>> == Refusal::TypeErasure);
static_assert(refusal_of<std::any> == Refusal::TypeErasure);
static_assert(refusal_of<std::tuple<int, std::function<void()>>> == Refusal::TypeErasure);

// The refusal reads the name of the class, so each way to reach the class is
// pinned: an alias, an alias template, a private member, a base and a pointer.
// A class of the user with the name of one of the five is no such class.
namespace erased_names {
using Job = std::function<void()>;
template <class Signature>
using Callback = std::move_only_function<Signature>;
class HoldsOne {
    int priority_ = 0;
    Callback<void()> run_{};
};
struct DerivesFromOne : std::any {};
template <class Value>
struct function {
    Value number{};
};
struct any {
    int number = 0;
};
}  // namespace erased_names
static_assert(refusal_of<erased_names::Job> == Refusal::TypeErasure);
static_assert(refusal_of<erased_names::Callback<void()>> == Refusal::TypeErasure);
static_assert(refusal_of<erased_names::HoldsOne> == Refusal::TypeErasure);
static_assert(refusal_of<erased_names::DerivesFromOne> == Refusal::TypeErasure);
static_assert(refusal_of<erased_names::Job*> == Refusal::TypeErasure);
static_assert(refusal_of<erased_names::function<int>> == Refusal::None);
static_assert(refusal_of<erased_names::any> == Refusal::None);

// A lambda is a class whose captures are its members, so the query reads
// what it captures: a token by copy moves with the lambda, a token by
// reference stays behind, and an int carries nothing.  A class with state
// that the query cannot read is refused.
struct HoldsOnlyAnUnnamedBitField {
    unsigned : 8;
};
inline auto capture_by_move(TX token) {
    return [held = std::move(token)] { return held.peek(); };
}
inline auto capture_by_reference(TX& token) {
    return [&token] { return token.peek(); };
}
inline auto capture_plain(int value) {
    return [value] { return value; };
}
inline auto capture_nothing() {
    return [] { return 3; };
}
static_assert(refusal_of<decltype(capture_by_move(std::declval<TX>()))> == Refusal::None);
static_assert(refusal_of<decltype(capture_by_reference(std::declval<TX&>()))> == Refusal::TokenBehindPointer);
static_assert(refusal_of<decltype(capture_plain(0))> == Refusal::None);
static_assert(refusal_of<HoldsOnlyAnUnnamedBitField> == Refusal::UnreadableState);
static_assert(refusal_of<decltype(capture_nothing())> == Refusal::None, "a lambda with no state carries nothing");

// Refused as only declared: nothing says what it holds.  The public
// traits stop the build on these instead of answering:
// neg_session_payload_declared_template_behind_pointer.
static_assert(refusal_of<Declared*> == Refusal::IncompleteType);
static_assert(refusal_of<DeclaredTemplate<int>*> == Refusal::IncompleteType);

// Refused as one tag twice.
static_assert(refusal_of<std::pair<TX, TX>> == Refusal::DuplicateTag);
static_assert(refusal_of<std::pair<TX, BX>> == Refusal::DuplicateTag, "a move and a loan of one region");
static_assert(refusal_of<std::tuple<TX, sess::Returned<int, X, TestBrand>>> == Refusal::DuplicateTag);
static_assert(refusal_of<std::pair<TX, sess::Transferable<int, XAlias, TestBrand>>> == Refusal::DuplicateTag,
              "an alias of a tag is the same tag");
static_assert(refusal_of<std::pair<TokenX, TX>> == Refusal::DuplicateTag);
static_assert(refusal_of<std::pair<TX, sess::Transferable<int, X, OtherBrand>>> == Refusal::DuplicateTag,
              "two brands of one tag are one region, because a set holds one element for each tag");
struct DelegatedWire {};
static_assert(refusal_of<std::pair<TX, sess::DelegatedSession<sess::End, DelegatedWire, sess::DefaultAbandonmentPolicy,
                                                              fp::PermSet<TokenX>>>>
                  == Refusal::DuplicateTag,
              "a delegated endpoint carries its tags");

// Refused as a read proof or a share outside its marker.
static_assert(refusal_of<fp::ReadView<X>> == Refusal::BareBorrowOrShare);
static_assert(refusal_of<HoldsView> == Refusal::BareBorrowOrShare);
static_assert(refusal_of<std::pair<int, fp::ReadView<X>>> == Refusal::BareBorrowOrShare);
static_assert(refusal_of<fp::SharedPermission<X, ::foundation::brand::DefaultBrand>> == Refusal::BareBorrowOrShare);
static_assert(refusal_of<fp::SharedPermissionGuard<X, ::foundation::brand::DefaultBrand>>
              == Refusal::BareBorrowOrShare);

// No false refusal: plain values travel.
static_assert(sess::is_plain_payload_v<int>);
static_assert(sess::is_plain_payload_v<std::optional<int>>);
static_assert(sess::is_plain_payload_v<std::variant<int, double>>);
static_assert(sess::is_plain_payload_v<std::string>);
static_assert(sess::is_plain_payload_v<std::vector<int>>);
static_assert(sess::is_plain_payload_v<std::array<int, 4>>);
static_assert(sess::is_plain_payload_v<HoldsStatic>, "a static member does not travel with the value");
static_assert(sess::is_plain_payload_v<int*>);

// ── An endpoint travels only as a hand-off ──────────────────────────
//
// A bare endpoint in a payload would move its permission set with no set
// change, and the rules of fixy/session/Delegate.h would not run: the
// handle outside every Loop, with no brand, and no hand-off to a peer of
// its own session.  The walk refuses each component that delegates, other
// than a DelegatedSession that the payload holds by value.
struct EndpointWire {
    [[no_unique_address]] sess::MoveOnlyResource one_holder{};
};
using LoopedEndpoint =
    sess::SessionHandle<sess::Send<int, sess::Continue>, EndpointWire, sess::Loop<sess::Send<int, sess::Continue>>,
                        sess::check::Enforced, fp::PermSet<TokenX>>;
using PlainEndpoint = sess::SessionHandle<sess::Recv<int, sess::End>, EndpointWire>;
struct HoldsEndpoint {
    int sequence = 0;
    PlainEndpoint endpoint;
};
template <class T>
struct Mentions {};
using Handed = sess::DelegatedSession<sess::End, EndpointWire, sess::DefaultAbandonmentPolicy, fp::PermSet<TokenX>>;
struct Stepper {
    void step() noexcept {}
};
// A class that states that it is data admits only the pointers that the
// walk cannot read.  A token, a proof and an endpoint below it still count.
struct StatesWithToken {
    using session_payload_is_data = void;
    ::ownership_attacks_data::Address base{};
    TokenX token;
};
struct StatesWithEndpoint {
    using session_payload_is_data = void;
    ::ownership_attacks_data::Address base{};
    PlainEndpoint endpoint;
};
struct StatesWithLoan {
    using session_payload_is_data = void;
    ::ownership_attacks_data::Address base{};
    BX loan;
};
// The walk reads the address below the stated member first.  The same
// address beside it is outside the statement, and it stays refused.
struct VouchedThenLoose {
    ::ownership_attacks_data::Address loose{};
    ::ownership_attacks_data::StatesByMember stated{};
};

static_assert(refusal_of<LoopedEndpoint> == Refusal::BareEndpoint);
static_assert(refusal_of<HoldsEndpoint> == Refusal::BareEndpoint);
static_assert(refusal_of<PlainEndpoint*> == Refusal::BareEndpoint, "a pointer to an endpoint is a second name for it");
static_assert(refusal_of<std::unique_ptr<PlainEndpoint>> == Refusal::BareEndpoint);
static_assert(refusal_of<Mentions<PlainEndpoint>> == Refusal::BareEndpoint,
              "a type that names an endpoint can hold one");
static_assert(refusal_of<std::pair<TX, PlainEndpoint>> == Refusal::BareEndpoint,
              "a token beside an endpoint does not hide it");
// A pointer to void and a pointer to a function name no endpoint type, but
// the walk cannot read what they reach, so every session refuses them.  A
// class that holds one is admitted when it states that it is data.  The
// statement admits only such pointers, and each other member still counts.
static_assert(refusal_of<void*> == Refusal::OpaquePointer
              && sess::payload_delegation_carrier_v<void*> == sess::DelegationCarrier::OpaquePointer);
static_assert(!sess::is_plain_payload_v<void*>);
static_assert(refusal_of<std::pair<int, void (*)()>> == Refusal::FunctionPointer
              && sess::payload_delegation_carrier_v<std::pair<int, void (*)()>>
                     == sess::DelegationCarrier::FunctionPointer);
static_assert(refusal_of<void (Stepper::*)() noexcept> == Refusal::FunctionPointer);
static_assert(refusal_of<HoldsAddress> == Refusal::OpaquePointer);
static_assert(refusal_of<StatesAddress> == Refusal::None && sess::is_plain_payload_v<StatesAddress>
                  && sess::payload_delegation_carrier_v<StatesAddress> == sess::DelegationCarrier::None,
              "a class that states that it is data admits the pointer to void that it holds");
static_assert(refusal_of<StatesByMember> == Refusal::None && sess::is_plain_payload_v<StatesByMember>,
              "a class outside the base states that it is data with a member type of its own");
static_assert(refusal_of<StatesWithToken> == Refusal::None && sender_requires_exactly<StatesWithToken, TokenX>,
              "the statement does not hide a token that the class holds");
static_assert(refusal_of<StatesWithEndpoint> == Refusal::BareEndpoint
                  && sess::payload_delegation_carrier_v<StatesWithEndpoint> == sess::DelegationCarrier::Endpoint,
              "the statement does not hide an endpoint that the class holds");
static_assert(refusal_of<StatesWithLoan> == Refusal::None && !sess::is_plain_payload_v<StatesWithLoan>
                  && sess::payload_delegation_carrier_v<StatesWithLoan> == sess::DelegationCarrier::None,
              "the statement admits the pointer to void, and the loan beside it still counts");
static_assert(refusal_of<VouchedThenLoose> == Refusal::OpaquePointer,
              "a pointer that the statement admits below one member stays refused beside it");
static_assert(refusal_of<InheritsStatement> == Refusal::OpaquePointer,
              "a derived class does not inherit the statement of its base");
static_assert(refusal_of<Handed*> == Refusal::HandOffNotOwned);
static_assert(refusal_of<std::optional<Handed>> == Refusal::HandOffNotOwned);
static_assert(refusal_of<std::vector<Handed>> == Refusal::HandOffNotOwned);
static_assert(refusal_of<Handed[1]> == Refusal::HandOffNotOwned);
// The endpoint of a hand-off keeps its tokens in its own slots, so the
// hand-off moves no tag of the sets that carry it.  A sender and a recipient
// whose set names a region of the endpoint would make two claims on it.
static_assert(sender_requires_exactly<Handed> && receiver_gains_exactly<Handed>
                  && fp::perm_set_equal(^^sess::payload_perm_delta<Handed>::sender_gains, ^^fp::PermSet<>)
                  && fp::perm_set_equal(^^sess::payload_perm_delta<Handed>::receiver_requires, ^^fp::PermSet<>),
              "a hand-off by value moves no tag of the sets that carry it");
static_assert(sess::SendablePayload<Handed, fp::PermSet<>> && sess::ReceivablePayload<Handed, fp::PermSet<>>);
static_assert(!sess::SendablePayload<Handed, fp::PermSet<TokenX>>
                  && !sess::ReceivablePayload<Handed, fp::PermSet<TokenX>>,
              "the set of the sender or of the recipient names a region of the endpoint");
static_assert(!sess::SendablePayload<Handed, fp::PermSet<fp::Permission<X, OtherBrand>>>,
              "a token of another brand of the same tag is the same region");
static_assert(sess::is_plain_payload_v<Mentions<Handed>>, "a type that names a hand-off holds no endpoint");
static_assert(!sess::SendablePayload<LoopedEndpoint, fp::PermSet<>>
              && !sess::SendablePayload<LoopedEndpoint, fp::PermSet<TokenX>>);
static_assert(!sess::PermissionFlowCloses<sess::Send<LoopedEndpoint, sess::End>, fp::PermSet<>>);
static_assert(!sess::PermissionFlowCloses<sess::Recv<HoldsEndpoint, sess::End>, fp::PermSet<>>);

// ── The walk reads each type one time ───────────────────────────────
//
// A payload that holds one type many times by value costs one read of
// that type.  A binary tree of by-value members has 2^24 leaves here, and
// one type for each level.  Two owned copies of a type that holds a token
// are one tag twice, however deep they sit.
template <int Depth>
struct Tree {
    Tree<Depth - 1> left;
    Tree<Depth - 1> right;
};
template <>
struct Tree<0> {
    int leaf = 0;
};
template <int Depth>
struct TokenTree {
    TokenTree<Depth - 1> left;
    TokenTree<Depth - 1> right;
};
template <>
struct TokenTree<0> {
    TX token;
};
static_assert(sess::is_plain_payload_v<Tree<24>>);
static_assert(sess::PermissionFlowCloses<sess::Send<Tree<24>, sess::Recv<Tree<24>, sess::End>>, fp::PermSet<>>);
static_assert(refusal_of<TokenTree<24>> == Refusal::DuplicateTag);
static_assert(refusal_of<TokenTree<0>> == Refusal::None);

// ── Classified values on the channel ────────────────────────────────
//
// A classified value that travels bare leaves classification with no
// named policy.  A constant-time value that travels bare offers == and
// element access, which can branch on the content.

struct[[= sess::constant_time_value{}]] AuthTag {
    std::byte bytes[16]{};
};
struct[[= sess::constant_time_value{}]] SignedAuth {
    AuthTag tag;
    std::byte nonce[8]{};
};
struct NotMarked {
    std::byte bytes[16]{};
};
using Wire = ::fixy::tags::secret_policy::WireSerialize;

static_assert(sess::ConstantTimeValue<AuthTag> && sess::ConstantTimeValue<SignedAuth>);
static_assert(!sess::ConstantTimeValue<NotMarked> && !sess::ConstantTimeValue<int>);
static_assert(!sess::ConstantTimeValue<sess::CTPayload<AuthTag>>, "the carrier is not itself marked");

static_assert(refusal_of<::fixy::Secret<int>> == Refusal::ClassifiedBare);
static_assert(refusal_of<std::pair<int, ::fixy::Secret<int>>> == Refusal::ClassifiedBare);
static_assert(refusal_of<std::optional<::fixy::Secret<int>>> == Refusal::ClassifiedBare);
static_assert(refusal_of<Wrap<Wrap<::fixy::Secret<int>>>> == Refusal::ClassifiedBare);
static_assert(refusal_of<sess::DeclassifyOnSend<int, Wire>> == Refusal::None);
static_assert(refusal_of<sess::DeclassifyOnSend<TX*, Wire>> == Refusal::TokenBehindPointer,
              "the carried value is walked for tokens");
static_assert(refusal_of<AuthTag> == Refusal::ConstantTimeBare);
static_assert(refusal_of<std::pair<int, AuthTag>> == Refusal::ConstantTimeBare);
static_assert(refusal_of<std::array<AuthTag, 2>> == Refusal::ConstantTimeBare);
static_assert(refusal_of<Wrap<AuthTag>> == Refusal::ConstantTimeBare);
static_assert(refusal_of<sess::CTPayload<AuthTag>> == Refusal::None);
static_assert(refusal_of<sess::CTPayload<SignedAuth>> == Refusal::None, "the parts of a carried value are carried");
static_assert(refusal_of<NotMarked> == Refusal::None);

template <class T>
concept ComparesByValue = requires(const T& lhs, const T& rhs) { lhs == rhs; };
template <class T, class Policy>
concept DeclassifiesUnder = requires { typename sess::DeclassifyOnSend<T, Policy>; };
template <class T>
concept CarriedAsCT = requires { typename sess::CTPayload<T>; };
struct UnadmittedPolicy : ::fixy::tags::secret_policy::secret_policy_base {};

static_assert(!ComparesByValue<sess::CTPayload<AuthTag>>, "== on a constant-time carrier is deleted");
static_assert(!DeclassifiesUnder<int, UnadmittedPolicy>, "a policy with no admitted edge is refused");
static_assert(DeclassifiesUnder<int, Wire>);
static_assert(!DeclassifiesUnder<std::array<int, 2>, ::fixy::tags::secret_policy::LengthOnly>,
              "LengthOnly releases a length, and a carrier puts the payload on the wire");
template <class T, class Policy>
concept ReleasesConstantTimeValueUnder =
    requires(sess::CTPayload<T>&& carried) { std::move(carried).template declassify_ct<Policy>(); };
static_assert(ReleasesConstantTimeValueUnder<AuthTag, Wire>);
static_assert(!ReleasesConstantTimeValueUnder<AuthTag, ::fixy::tags::secret_policy::LengthOnly>,
              "LengthOnly releases a length, and declassify_ct releases the value");
static_assert(!CarriedAsCT<NotMarked>, "only a marked type travels as CTPayload");
static_assert(!std::is_copy_constructible_v<sess::CTPayload<AuthTag>>);
static_assert(!std::is_copy_constructible_v<sess::DeclassifyOnSend<int, Wire>>);

// ── Moving, lending and releasing against the set ───────────────────

template <class... Elements>
using PS = fp::PermSet<Elements...>;
using LentX = sess::LentOut<X, TestBrand>;
using LentY = sess::LentOut<Y, TestBrand>;
using BorrowedX = sess::BorrowedIn<X, TestBrand>;
using BorrowedY = sess::BorrowedIn<Y, TestBrand>;

// A token the sender does not hold.
static_assert(!sess::SendablePayload<TX, PS<>>);
// A token of the tag under another brand: a marker moves the token of its own
// brand, and the set holds no such token.
static_assert(!sess::SendablePayload<TX, PS<fp::Permission<X, OtherBrand>>>);
static_assert(!sess::SendablePayload<BX, PS<fp::Permission<X, OtherBrand>>>);
// A token the sender lent out: the borrowed prefix holds the suffix.
static_assert(!sess::SendablePayload<TX, PS<LentX>>);
// A second loan of a region that is lent.
static_assert(!sess::SendablePayload<BX, PS<LentX>>);
// A release by an endpoint that holds no loan, and by the owner.
static_assert(!sess::SendablePayload<RX, PS<>>);
static_assert(!sess::SendablePayload<RX, PS<TokenX>>);
static_assert(!sess::SendablePayload<RX, PS<LentX>>);
// A borrower that forwards the loan: it holds BorrowedIn<X, B>, not the token.
static_assert(!sess::SendablePayload<BX, PS<BorrowedX>>);
static_assert(!sess::SendablePayload<TX, PS<BorrowedX>>);
// A release that nobody lent.
static_assert(!sess::ReceivablePayload<RX, PS<>>);
static_assert(!sess::ReceivablePayload<RX, PS<TokenX>>);
// A release of a loan of another brand of the tag.
static_assert(!sess::ReceivablePayload<RX, PS<sess::LentOut<X, OtherBrand>>>);
// A token that the recipient already holds, lends or borrows.
static_assert(!sess::ReceivablePayload<TX, PS<TokenX>>);
static_assert(!sess::ReceivablePayload<TX, PS<LentX>>);
static_assert(!sess::ReceivablePayload<TX, PS<BorrowedX>>);
// A token of a tag whose other brand the recipient holds: one tag is one
// region of a set.
static_assert(!sess::ReceivablePayload<TX, PS<fp::Permission<X, OtherBrand>>>);
// A loan of a region that the recipient holds, or borrows already.
static_assert(!sess::ReceivablePayload<BX, PS<TokenX>>);
static_assert(!sess::ReceivablePayload<BX, PS<BorrowedX>>);
// Unrelated regions do not block each other.
static_assert(sess::SendablePayload<TX, PS<TokenX, BorrowedY>>);
static_assert(sess::ReceivablePayload<TX, PS<LentY>>);

// The loan round trip.  The second release has nothing to release.
using LenderAfterLend = sess::perm_set_after_send_t<PS<TokenX>, BX>;
using BorrowerAfterLoan = sess::perm_set_after_recv_t<PS<>, BX>;
using BorrowerAfterRelease = sess::perm_set_after_send_t<BorrowerAfterLoan, RX>;
using LenderAfterRelease = sess::perm_set_after_recv_t<LenderAfterLend, RX>;
static_assert(fp::perm_set_equal(^^LenderAfterLend, ^^PS<LentX>));
static_assert(fp::perm_set_equal(^^BorrowerAfterLoan, ^^PS<BorrowedX>));
static_assert(fp::perm_set_equal(^^BorrowerAfterRelease, ^^PS<>));
static_assert(fp::perm_set_equal(^^LenderAfterRelease, ^^PS<TokenX>), "the token comes back with its brand");
static_assert(!sess::SendablePayload<RX, BorrowerAfterRelease>, "a loan is released once");
static_assert(!sess::ReceivablePayload<RX, LenderAfterRelease>, "a loan is closed once");
static_assert(sess::perm_set_has_open_loan_v<LenderAfterLend>);
static_assert(sess::perm_set_has_open_loan_v<BorrowerAfterLoan>);
static_assert(!sess::perm_set_has_open_loan_v<LenderAfterRelease>);

// A move and a loan in one message.
using Mixed = std::pair<TX, sess::Borrowed<int, Y, TestBrand>>;
static_assert(fp::perm_set_equal(^^sess::perm_set_after_send_t<PS<TokenX, TokenY>, Mixed>, ^^PS<LentY>));
static_assert(fp::perm_set_equal(^^sess::perm_set_after_recv_t<PS<>, Mixed>, ^^PS<TokenX, BorrowedY>));

// ── Forging a token or a proof with no constructor ──────────────────

template <class T>
concept BuiltFromBytes = requires(std::array<std::byte, sizeof(T)> bytes) { std::bit_cast<T>(bytes); };

static_assert(!BuiltFromBytes<fp::Permission<X>>);
static_assert(!BuiltFromBytes<fp::perm_mint_key>);
static_assert(!BuiltFromBytes<fp::ReadView<X>>);
static_assert(!BuiltFromBytes<TX>, "a copy of a Transferable by bytes is a second token");
static_assert(!BuiltFromBytes<BX>, "a copy of a Borrowed by bytes is a second loan");
// A token and a loan keep a trivial move constructor, so the ABI passes
// them in a register, and that makes them and a marker that holds one
// implicit-lifetime types.  Their annotation no_start_over_bytes refuses
// the checked lifetime start, and the rule owners refuses
// std::start_lifetime_as in the tree.
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<fp::Permission<X>>);
static_assert(!std::is_implicit_lifetime_v<fp::perm_mint_key>);
static_assert(!std::is_implicit_lifetime_v<fp::ReadView<X>>);
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<TX>);
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<BX>);
// Each marker that carries a token or a loan carries the annotation
// linear, and a receive is its door.
static_assert(::foundation::linear::is_marked_linear(^^TX) && ::foundation::linear::is_marked_linear(^^BX)
              && ::foundation::linear::is_marked_linear(^^RX)
              && ::foundation::linear::is_marked_linear(^^sess::Returned<int, X, TestBrand>));
// A marker cannot be built without its token or its proof.
static_assert(!std::is_constructible_v<TX, int>);
static_assert(!std::is_constructible_v<BX, int>);
static_assert(!std::is_constructible_v<BX, int, fp::ReadLoan<Y, TestBrand>&&>,
              "a loan of one region does not lend another");
static_assert(!std::is_constructible_v<RX, int>, "a release carries the loan back");
static_assert(!std::is_constructible_v<RX, int, fp::ReadLoan<Y, TestBrand>&&>);
static_assert(!std::is_default_constructible_v<fp::ReadView<X>>);
static_assert(!std::is_copy_constructible_v<TX> && !std::is_copy_constructible_v<BX>);

// ── Attacks on the hold ─────────────────────────────────────────────
//
// A PermHold keeps the physical tokens of a set.  Each transition is a
// member that the set gates, so an attack on the hold is a call that must
// not resolve.

template <class... Elements>
using Hold = sess::PermHold<PS<Elements...>>;

template <class H, class Tag>
concept CanTake = requires(H hold) { std::move(hold).template take<Tag>(); };
template <class H, class Tag>
concept CanPack = requires(H hold) { std::move(hold).template pack<Tag>(0); };
template <class H, class Tag>
concept CanLend = requires(H hold) { std::move(hold).template lend<Tag>(0); };
template <class H, class Message>
concept CanEndLoan = requires(H hold, Message message) { std::move(hold).end_loan(std::move(message)); };
template <class H, class Tag>
concept CanRelease = requires(H hold) { std::move(hold).template release<Tag>(0); };
template <class H, class Message>
concept CanUnpack = requires(H hold, Message message) { std::move(hold).unpack(std::move(message)); };
template <class H, class Message>
concept CanAcceptLoan = requires(H hold, Message message) { std::move(hold).accept_loan(std::move(message)); };
template <class H>
concept CanEnd = requires(H hold) { std::move(hold).into_permissions(); };
template <class... Args>
concept CanMintHold = requires(Args&&... args) { sess::mint_permission_hold(std::forward<Args>(args)...); };

// A token the hold does not have, and a token that is lent out.
static_assert(!CanTake<Hold<TokenY>, X>);
static_assert(!CanTake<Hold<LentX>, X>, "a lent token is parked, and take cannot reach it");
static_assert(!CanTake<Hold<LentX>, LentX>, "a loan state is not a token");
static_assert(!CanTake<Hold<BorrowedX>, X>);
// A move of a lent or borrowed region.
static_assert(!CanPack<Hold<LentX>, X>, "the borrowed prefix holds the move of the region");
static_assert(!CanPack<Hold<BorrowedX>, X>, "a borrower cannot give away what it borrows");
// A second loan, and a loan of a borrowed region.
static_assert(!CanLend<Hold<LentX>, X>);
static_assert(!CanLend<Hold<BorrowedX>, X>, "a borrower cannot lend what it borrows");
// A loan end that nobody lent, and a release that nobody borrowed.
static_assert(!CanEndLoan<Hold<TokenX>, RX>);
static_assert(!CanEndLoan<Hold<>, RX>);
static_assert(!CanEndLoan<Hold<sess::LentOut<X, OtherBrand>>, RX>, "a release of another brand closes no loan");
static_assert(!CanRelease<Hold<TokenX>, X>);
static_assert(!CanRelease<Hold<LentX>, X>);
// A second release: the hold after the first one has no loan.
static_assert(!CanRelease<Hold<>, X>, "a loan is released once");
// A token of a region the recipient holds in some state.
static_assert(!CanUnpack<Hold<TokenX>, TX>);
static_assert(!CanUnpack<Hold<LentX>, TX>);
static_assert(!CanUnpack<Hold<BorrowedX>, TX>);
static_assert(!CanAcceptLoan<Hold<TokenX>, BX>);
static_assert(!CanAcceptLoan<Hold<BorrowedX>, BX>, "a region is borrowed once");
// The end of a hold with a loan open, on either side.
static_assert(!CanEnd<Hold<LentX>>);
static_assert(!CanEnd<Hold<BorrowedX>>);
static_assert(CanEnd<Hold<TokenX, TokenY>>);
// A token passed by name, and one tag twice.
static_assert(!CanMintHold<fp::Permission<X>&>, "a token named after the hold took it is a second owner");
static_assert(!CanMintHold<const fp::Permission<X>&>);
static_assert(!CanMintHold<fp::Permission<X>, fp::Permission<X>>, "one tag twice");
static_assert(CanMintHold<fp::Permission<X>, fp::Permission<Y>>);
// A hold is not copied, not assigned, and not built from bytes.
static_assert(!std::is_copy_constructible_v<Hold<TokenX>> && !std::is_move_assignable_v<Hold<TokenX>>);
static_assert(!BuiltFromBytes<Hold<TokenX>> && !std::is_implicit_lifetime_v<Hold<TokenX>>);
static_assert(!std::is_copy_constructible_v<sess::SharedReader<X>>);

// ── The run-time attacks ────────────────────────────────────────────

namespace {

// Aborts the process when the guarded scope does not end in time.  A
// hang in an attack is then a failure with a name, not a stuck CI job.
class Watchdog {
public:
    Watchdog(const char* what, std::chrono::seconds limit)
        : what_{what}, limit_{limit}, thread_{[this](std::stop_token stop) {
              const auto deadline = std::chrono::steady_clock::now() + limit_;
              while (!stop.stop_requested()) {
                  if (std::chrono::steady_clock::now() > deadline) {
                      std::fprintf(stderr, "watchdog: %s did not finish in %lld s\n", what_,
                                   static_cast<long long>(limit_.count()));
                      std::abort();
                  }
                  std::this_thread::sleep_for(std::chrono::milliseconds{10});
              }
          }} {}

    Watchdog(const Watchdog&) = delete("one watchdog guards one scope");
    Watchdog& operator=(const Watchdog&) = delete("one watchdog guards one scope");

private:
    const char* what_;
    std::chrono::seconds limit_;
    std::jthread thread_;
};

int failures = 0;

void require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}

// Readers hold shares while a writer tries to upgrade.  No upgrade can
// succeed while one share is out, so no read overlaps a write through a
// guard.
void readers_hold_past_an_upgrade_attempt() {
    const Watchdog watchdog{"readers_hold_past_an_upgrade_attempt", std::chrono::seconds{20}};
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    fp::SharedPermissionPool pool{fp::mint_permission_root<X>()};
    constexpr int kReaders = 4;
    std::atomic<int> holding{0};
    std::atomic<bool> release{false};
    {
        std::vector<std::jthread> readers;
        for (int reader = 0; reader < kReaders; ++reader) {
            readers.emplace_back([&] {
                auto guard = pool.lend(test);
                require(guard.is_some(), "a reader gets a share while no writer holds the region");
                holding.fetch_add(1, std::memory_order_acq_rel);
                while (!release.load(std::memory_order_acquire))
                    std::this_thread::yield();
            });
        }
        while (holding.load(std::memory_order_acquire) != kReaders)
            std::this_thread::yield();
        for (int attempt = 0; attempt < 1000; ++attempt) {
            // An exclusive that the pool gives here goes back to the pool at once.
            const bool is_upgraded = pool.try_upgrade(test).match(
                [&pool](auto exclusive) noexcept {
                    pool.deposit_exclusive(std::move(exclusive));
                    return true;
                },
                []() noexcept { return false; });
            require(!is_upgraded, "an upgrade succeeds while shares are out");
        }
        release.store(true, std::memory_order_release);
    }
    auto exclusive = pool.try_upgrade(test);
    require(exclusive.is_some(), "the upgrade succeeds once every share is back");
    require(pool.lend(test).is_none(), "a reader gets a share while the writer holds the region");
    pool.deposit_exclusive(std::move(exclusive).expect("the test above found the exclusive"));
}

// Readers take and drop shares in a loop while a writer upgrades and
// deposits in a loop.  Each side checks that it never sees the other in
// the region.
void readers_and_writer_race() {
    const Watchdog watchdog{"readers_and_writer_race", std::chrono::seconds{30}};
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    fp::SharedPermissionPool pool{fp::mint_permission_root<X>()};
    std::atomic<int> readers_inside{0};
    std::atomic<bool> writer_inside{false};
    std::atomic<bool> stop{false};
    std::atomic<int> overlaps{0};
    constexpr int kWrites = 2000;
    {
        std::vector<std::jthread> readers;
        for (int reader = 0; reader < 3; ++reader) {
            readers.emplace_back([&] {
                while (!stop.load(std::memory_order_acquire)) {
                    auto guard = pool.lend(test);
                    if (guard.is_none()) continue;
                    readers_inside.fetch_add(1, std::memory_order_acq_rel);
                    if (writer_inside.load(std::memory_order_acquire)) overlaps.fetch_add(1);
                    readers_inside.fetch_sub(1, std::memory_order_acq_rel);
                }
            });
        }
        int writes = 0;
        while (writes < kWrites) {
            const bool is_written = pool.try_upgrade(test).match(
                [&](auto exclusive) noexcept {
                    writer_inside.store(true, std::memory_order_release);
                    if (readers_inside.load(std::memory_order_acquire) != 0) overlaps.fetch_add(1);
                    writer_inside.store(false, std::memory_order_release);
                    pool.deposit_exclusive(std::move(exclusive));
                    return true;
                },
                []() noexcept { return false; });
            if (!is_written) {
                std::this_thread::yield();
                continue;
            }
            ++writes;
        }
        stop.store(true, std::memory_order_release);
    }
    require(overlaps.load() == 0, "a reader and the writer were in the region together");
}

}  // namespace

namespace {

// A one-slot channel between two threads, with a bounded wait.  The
// watchdog of the caller turns a lost message into an abort.
template <class T>
class Slot {
public:
    void put(T value) {
        value_.fill(std::move(value));
        full_.store(true, std::memory_order_release);
    }
    [[nodiscard]] T take() {
        while (!full_.load(std::memory_order_acquire))
            std::this_thread::yield();
        T value = value_.take().expect("the slot is full after the wait");
        full_.store(false, std::memory_order_release);
        return value;
    }

private:
    ::fixy::Option<T> value_{};
    std::atomic<bool> full_{false};
};

// The region is written only through its token and read only through a
// proof, so the type of each access says who may make it.  Each door takes
// the brand of the root that the attack mints.
int region_value = 0;
template <class Brand>
void write_region(fp::Permission<X, Brand>& token, int value) {
    (void)token;
    region_value = value;
}
template <class Brand>
int read_region(fp::ReadView<X, Brand> const& proof) {
    (void)proof;
    return region_value;
}

// A borrowed prefix on thread B while thread A runs the suffix.  A lends
// X to B and continues.  A's hold then has LentOut<X, Brand>, so no call of A
// reaches the token until the release comes back.  Under tsan, a write by
// A during the loan would race with the read by B.
void borrowed_prefix_on_another_thread() {
    const Watchdog watchdog{"borrowed_prefix_on_another_thread", std::chrono::seconds{20}};
    auto root = fp::mint_permission_root<X>();
    using Brand = ::foundation::brand::brand_of_t<decltype(root)>;
    auto hold = sess::mint_permission_hold(std::move(root));
    auto [first_token, without_token] = std::move(hold).template take<X>();
    write_region(first_token, 10);
    auto lender = std::move(without_token).put(std::move(first_token));

    Slot<sess::Borrowed<int, X, Brand>> to_borrower;
    Slot<sess::Released<int, X, Brand>> to_lender;
    auto [loan, lent] = std::move(lender).template lend<X>(1);
    static_assert(!CanTake<decltype(lent), X>, "the suffix of A cannot reach the lent token");
    std::jthread borrower_thread{[&] {
        auto borrower = sess::mint_permission_hold();
        auto [ticket, borrowing] = std::move(borrower).accept_loan(to_borrower.take());
        auto [seen, reading] = std::move(borrowing).template read<X>(
            [](fp::ReadView<X, Brand> const& proof) noexcept { return read_region(proof); });
        auto [release, done] = std::move(reading).template release<X>(seen + ticket);
        to_lender.put(std::move(release));
        auto nothing = std::move(done).into_permissions();
        (void)nothing;
    }};
    to_borrower.put(std::move(loan));
    auto [answer, closed] = std::move(lent).end_loan(to_lender.take());
    require(answer == 11, "the borrower read the value written before the loan");
    auto [token, empty] = std::move(closed).template take<X>();
    write_region(token, 20);
    auto [after, token_back] = fp::with_read_view(
        std::move(token), [](fp::ReadView<X, Brand> const& proof) noexcept { return read_region(proof); });
    require(after == 20, "the lender writes after the loan closes");
    ::foundation::linear::drop(std::move(token_back));
    auto ended = std::move(empty).into_permissions();
    (void)ended;
}

}  // namespace

// ── A read proof lives in the frame of its door ─────────────────────
//
// The attack: a ReadView copied during a loan outlives the Released that
// ends the loan, or a copy taken under a share guard outlives the upgrade
// that follows.  That breaks the rule of Saffrich, Spaderna, Thiemann and
// Vasconcelos, OOPSLA 2025, that a borrow ends when it is returned, and
// the CLASS rule, ESOP 2023, that no reader acts after the writer takes
// the region.
//
// A view exists only inside the callback of with_read_view, which
// keeps its source in its own frame, and the view neither copies nor
// moves (Thiemann, ICFP 2023).  A loan travels as a ReadLoan, which the
// borrower reads only through the door of its hold, and which the
// release carries back to the lender.  The attack does not compile in
// any of its forms.

template <class Tag>
concept ProofCopiesOrMoves =
    std::is_copy_constructible_v<fp::ReadView<Tag>> || std::is_move_constructible_v<fp::ReadView<Tag>>;
template <class Tag>
concept ProofStoresPastItsFrame =
    requires(std::optional<fp::ReadView<Tag>>& kept, fp::ReadView<Tag> const& view) { kept.emplace(view); };
template <class Tag>
concept LoanCopies = std::is_copy_constructible_v<fp::ReadLoan<Tag>>;
template <class H, class Tag>
concept CanReadThrough = requires(H hold) { std::move(hold).template read<Tag>([](auto const&) noexcept {}); };
// clang-format off: 22.1.8 and 23.1.0 disagree on the & of a lambda parameter in a requires body.
template <class Tag>
concept ProofLeavesAsResult = requires(fp::Permission<Tag>&& token) {
    fp::with_read_view(std::move(token), [](fp::ReadView<Tag> const& view) noexcept { return &view; });
};
// clang-format on

static_assert(!ProofCopiesOrMoves<X>, "a read proof does not leave the frame of its door by value");
static_assert(!ProofStoresPastItsFrame<X>, "a read proof is not built in place in a longer-lived object");
static_assert(!LoanCopies<X>, "one parked token has one loan");
static_assert(CanReadThrough<Hold<BorrowedX>, X>, "a borrower reads through its hold");
static_assert(!CanReadThrough<Hold<>, X>, "a borrower that released its loan reads nothing");
static_assert(!CanReadThrough<Hold<TokenX>, X>, "an owner reads through its token, not through a loan");
static_assert(!CanReadThrough<Hold<LentX>, X>, "a lender reads nothing while its loan is out");

// A body that holds a linear value by value, and a body that holds none.  A
// read calls its body, and a call is no consume, so the read of a hold and
// the read of a share refuse the first body.
template <class H, class Tag, class Body>
concept CanReadThroughWith = requires(H hold, Body body) { std::move(hold).template read<Tag>(std::move(body)); };
template <class Reader, class Body>
concept CanShareReadWith = requires(Reader reader, Body body) { std::move(reader).read(std::move(body)); };
using HoldsTokenBody = decltype([held = std::declval<TokenY>()](auto const&) noexcept { static_cast<void>(held); });
using HoldsNoTokenBody = decltype([](auto const&) noexcept {});
using BrandedShare = sess::SharedReader<X, TestBrand>;
static_assert(!CanReadThroughWith<Hold<BorrowedX>, X, HoldsTokenBody>, "a read of a hold refuses a linear body");
static_assert(CanReadThroughWith<Hold<BorrowedX>, X, HoldsNoTokenBody>);
static_assert(!CanShareReadWith<BrandedShare, HoldsTokenBody>, "a read of a share refuses a linear body");
static_assert(CanShareReadWith<BrandedShare, HoldsNoTokenBody>);

namespace {

// The loan ends when the release comes back.  The borrower reads through
// its hold while the loan is open, and the hold after the release has no
// read at all.
void read_proof_ends_with_the_loan() {
    auto lender = sess::mint_permission_hold(fp::mint_permission_root<X>());
    auto [loan, lent] = std::move(lender).template lend<X>(0);
    auto [value, borrowing] = sess::mint_permission_hold().accept_loan(std::move(loan));
    auto [seen, reading] =
        std::move(borrowing).template read<X>([](auto const& proof) noexcept { return read_region(proof); });
    auto [release, done] = std::move(reading).template release<X>(value + seen);
    static_assert(!CanReadThrough<decltype(done), X>, "the release ends every read of the borrower");
    auto [back, closed] = std::move(lent).end_loan(std::move(release));
    auto [token, empty] = std::move(closed).template take<X>();
    require(back == region_value, "the lender gets the value the borrower read");
    write_region(token, 0);
    ::foundation::linear::drop(std::move(token));
    auto rest = std::move(empty).into_permissions();
    auto nothing = std::move(done).into_permissions();
    (void)rest;
    (void)nothing;
}

// The share stays counted while the view lives, so an upgrade inside the
// body fails.  After the guard ends, the upgrade succeeds.
void read_proof_ends_with_the_share() {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    fp::SharedPermissionPool pool{fp::mint_permission_root<X>()};
    {
        auto guard = pool.lend(test).expect("a reader gets a share of a free pool");
        auto [upgraded_inside, held] = fp::with_read_view(std::move(guard), [&pool, &test](auto const&) noexcept {
            return pool.try_upgrade(test).match(
                [&pool](auto exclusive) noexcept {
                    pool.deposit_exclusive(std::move(exclusive));
                    return true;
                },
                []() noexcept { return false; });
        });
        require(!upgraded_inside, "an upgrade succeeds while a read proof lives");
        require(held.holds_share(), "the door hands the share back");
    }
    auto exclusive = pool.try_upgrade(test);
    require(exclusive.is_some(), "the upgrade succeeds once the share ends");
    pool.deposit_exclusive(std::move(exclusive).expect("the test above found the exclusive"));
}

}  // namespace

// ── A token that moves twice: the use-after-move guard refuses it ───
//
// A Permission is empty, so a moved-from token is indistinguishable from
// a live one, and a second std::move of
// one token gives two markers for one region.  This breaks the exclusive
// points-to of Actris 2.0 (Hinrichsen, Bengtson, Krebbers, LMCS 2022): a
// resource owned twice.
//
// A liveness byte in the token can record the move, but it makes
// sizeof(Permission) larger than 1 and defeats the empty-base collapse,
// so the tree does not use one.  The rule use-after-move
// (utils/assay/guard/engines/tsast/use_after_move.py) refuses the attack in
// the source.  It walks each path of each function body in include, src,
// test, vessel and utils/tools, and it refuses a read of a name after a move
// spends that name.  Its plant utils/plants/use-after-move/plant-token-moves-twice
// holds this attack.
//
// The language still compiles the attack, so the guard is its only
// refusal, and the assertion below pins that fact.  If the assertion
// fails, the compiler refuses the attack itself.  Then move the attack to
// the refused attacks above.
template <class Tag>
concept TokenMovesTwice = requires(fp::Permission<Tag>& token) {
    sess::mint_permission_hold(std::move(token));
    sess::mint_permission_hold(std::move(token));
};
static_assert(TokenMovesTwice<X>,
              "C++ compiles a second move of one token.  The use-after-move guard refuses it in the source.");

}  // namespace ownership_attacks

int main() {
    using namespace ownership_attacks;
    readers_hold_past_an_upgrade_attempt();
    readers_and_writer_race();
    borrowed_prefix_on_another_thread();
    read_proof_ends_with_the_share();
    read_proof_ends_with_the_loan();
    if (failures != 0) {
        std::fprintf(stderr, "test_session_ownership_attacks: %d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("test_session_ownership_attacks: every attack refused\n");
    return EXIT_SUCCESS;
}
