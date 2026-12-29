// The context-bound entry points of fixy/session/Entry.h: mint_session
// gives the first handle to the caller, and with_session lends the
// Resource to a body by move and gives it back at End.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Qtt.h>
#include <fixy/check/Check.h>
#include <fixy/session/Delegate.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Mint.h>
#include <fixy/session/Projection.h>

#include <foundation/Transfer.h>
#include <foundation/effects/Computation.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstdio>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

// The role and the label key feed a stable id, so each has external linkage.
namespace test_session_entry_roles {
struct Peer {};
struct Key {};
struct Brand {};
}  // namespace test_session_entry_roles

namespace {

namespace s = ::fixy::session;
namespace eff = ::foundation::effects;

using BgCtx = eff::detail::ctx_witnesses::BgWitness;

// A move-only Resource that counts the values it carries.  The member
// makes it move-only, so it is an owned SessionResource.  It has no peer,
// so it states the Local network, and a choice over it puts no label.
struct Counter {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    static constexpr s::Network session_network = s::Network::Local;
    [[no_unique_address]] s::MoveOnlyResource move_only{};
    int sent = 0;
};

struct Region {};

// The brand of the markers of the type checks.  No check mints a token of it.
struct EntryBrand {};

template <class Tag>
using EntryToken = ::foundation::permissions::Permission<Tag, EntryBrand>;

using Once = s::Send<int, s::End>;
using Stream = s::Loop<s::Select<s::Send<int, s::Continue>, s::End>>;
using SendsRegion = s::Send<s::Transferable<int, Region, EntryBrand>, s::End>;

constexpr auto count_one = [](Counter& counter, int&) noexcept {
    ++counter.sent;
    return true;
};

// The gate reads the context, the Resource and the permission flow.
static_assert(s::CtxFitsSession<BgCtx, Once, Counter>);
static_assert(s::CtxFitsSession<BgCtx, Stream, Counter>);
static_assert(!s::CtxFitsSession<int, Once, Counter>, "an int is not an execution context");
static_assert(!s::CtxFitsSession<BgCtx, Once, Counter*>, "a raw pointer is not a Resource");
static_assert(!s::CtxFitsSession<BgCtx, Once, Counter&>, "a reference to an object that can move is refused");
static_assert(!s::CtxFitsSession<BgCtx, SendsRegion, Counter>, "the empty set holds no token to send");

// A local choice reads the body of the loop through each form of a loop
// context.  PeerLoop sends to a peer before its choice, so the protocol at
// the choice names no peer and only the body names one.  No form admits that
// choice.  Stream names no peer, so each form admits its choice.
using PeerLoop = s::Loop<s::Send<s::PeerMsg<test_session_entry_roles::Peer, test_session_entry_roles::Key, int>,
                                 s::Select<s::Send<int, s::Continue>, s::End>>>;
using LocalChoice = s::Select<s::Send<int, s::Continue>, s::End>;
using HoldsRegion = ::foundation::permissions::PermSet<EntryToken<Region>>;
template <class Inner>
using Branded = s::detail::brand_ctx_t<test_session_entry_roles::Brand, Inner>;
template <class LoopType>
using Framed = s::detail::LoopFrame<LoopType, HoldsRegion, void>;

static_assert(!s::AdmitsLocalChoice<Counter, LocalChoice, PeerLoop>);
static_assert(!s::AdmitsLocalChoice<Counter, LocalChoice, Framed<PeerLoop>>, "a loop frame is read through");
static_assert(!s::AdmitsLocalChoice<Counter, LocalChoice, Branded<PeerLoop>>, "a session brand is read through");
static_assert(!s::AdmitsLocalChoice<Counter, LocalChoice, Branded<Framed<PeerLoop>>>, "a frame holds the two parts");
static_assert(s::AdmitsLocalChoice<Counter, LocalChoice, void>);
static_assert(s::AdmitsLocalChoice<Counter, LocalChoice, Stream>);
static_assert(s::AdmitsLocalChoice<Counter, LocalChoice, Framed<Stream>>);
static_assert(s::AdmitsLocalChoice<Counter, LocalChoice, Branded<void>>);
static_assert(s::AdmitsLocalChoice<Counter, LocalChoice, Branded<Framed<Stream>>>);

// mint_session and mint_permissioned_session read one concept: this gate
// is the permissioned gate at the empty set.
static_assert(s::CtxFitsSession<BgCtx, Once, Counter> == s::CtxFitsSessionFrom<BgCtx, Once, Counter>);
static_assert(!s::CtxFitsPermissionedSession<BgCtx, Once, Counter>, "the permissioned mint asks for one tag or more");

// The row of a protocol is the union of the rows of its payloads.  The
// background context holds Bg and Alloc, and the compile context holds
// IO too.
using BgIoCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO>>;
using IoWork = eff::Computation<eff::Row<eff::Effect::IO>, int>;
using AllocWork = eff::Computation<eff::Row<eff::Effect::Alloc>, int>;

using SendsIo = s::Send<IoWork, s::End>;
using ReceivesIo = s::Recv<IoWork, s::End>;
using BranchRows = s::Loop<s::Select<s::Send<AllocWork, s::Continue>, s::Recv<IoWork, s::End>>>;
using DelegatesIo =
    s::Send<s::DelegatedSession<SendsIo, Counter, s::DefaultAbandonmentPolicy, ::foundation::permissions::EmptyPermSet>,
            s::End>;
using SendsAllocRegion = s::Send<s::Transferable<AllocWork, Region, EntryBrand>, s::End>;

static_assert(std::is_same_v<s::protocol_payload_row_t<Once>, eff::Row<>>, "an int carries no effect");
static_assert(std::is_same_v<s::protocol_payload_row_t<SendsIo>, eff::Row<eff::Effect::IO>>);
static_assert(std::is_same_v<s::protocol_payload_row_t<ReceivesIo>, eff::Row<eff::Effect::IO>>,
              "a received payload counts as a sent one does");
static_assert(std::is_same_v<s::protocol_payload_row_t<BranchRows>, eff::Row<eff::Effect::Alloc, eff::Effect::IO>>,
              "each branch counts, also the branch that ends the loop");
static_assert(std::is_same_v<s::protocol_payload_row_t<DelegatesIo>, eff::Row<eff::Effect::IO>>,
              "the protocol of a delegated endpoint counts");
static_assert(std::is_same_v<s::protocol_payload_row_t<SendsAllocRegion>, eff::Row<eff::Effect::Alloc>>,
              "a marker carries the row of its value");

static_assert(!s::CtxFitsSession<BgCtx, SendsIo, Counter>, "the background context holds no IO");
static_assert(s::CtxFitsSession<BgIoCtx, SendsIo, Counter>);
static_assert(!s::CtxFitsSession<BgCtx, ReceivesIo, Counter>, "the background context holds no IO");
static_assert(s::CtxFitsSession<BgIoCtx, ReceivesIo, Counter>);
static_assert(!s::CtxFitsSession<BgCtx, BranchRows, Counter>, "the branch that ends the loop receives IO");
static_assert(s::CtxFitsSession<BgIoCtx, BranchRows, Counter>);
static_assert(!s::CtxFitsSession<BgCtx, DelegatesIo, Counter>, "the delegated protocol sends IO");
static_assert(s::CtxFitsSession<BgIoCtx, DelegatesIo, Counter>);

// A receive can deliver a permission: a token, a read loan or a returned
// token of a region.  The row of the tag of the region names the effects
// that a touch of the region incurs, so the context of the receiver must
// admit it, as a mint admits the row of each token that it consumes.
struct IoRegion {
    using permission_row = eff::Row<eff::Effect::IO>;
};
struct PureRegion {
    using permission_row = eff::Row<>;
};

using Policy = s::DefaultAbandonmentPolicy;
using ReceivesIoRegion = s::Recv<s::Transferable<int, IoRegion, EntryBrand>, s::End>;
using ReceivesIoEndpoint =
    s::Recv<s::DelegatedSession<s::End, Counter, Policy, ::foundation::permissions::PermSet<EntryToken<IoRegion>>>,
            s::End>;
using ReceivesIoThroughEndpoint =
    s::Recv<s::DelegatedSession<ReceivesIoRegion, Counter, Policy, ::foundation::permissions::EmptyPermSet>, s::End>;
using ReceivesIoInBranch = s::Offer<s::Recv<int, s::End>, s::Recv<s::Transferable<int, IoRegion, EntryBrand>, s::End>>;
using ReceivesPureEndpoint =
    s::Recv<s::DelegatedSession<s::End, Counter, Policy, ::foundation::permissions::PermSet<EntryToken<PureRegion>>>,
            s::End>;
using ReceivesLoanInEndpoint =
    s::Recv<s::DelegatedSession<s::Send<s::Released<int, IoRegion, EntryBrand>, s::End>, Counter, Policy,
                                ::foundation::permissions::PermSet<s::BorrowedIn<IoRegion, EntryBrand>>>,
            s::End>;

static_assert(std::is_same_v<s::protocol_delivered_regions_t<Once>, ::foundation::permissions::PermSet<>>);
static_assert(std::is_same_v<s::protocol_delivered_regions_t<SendsRegion>, ::foundation::permissions::PermSet<>>,
              "a send delivers nothing: the sender held the region");
static_assert(
    std::is_same_v<s::protocol_delivered_regions_t<ReceivesIoRegion>, ::foundation::permissions::PermSet<IoRegion>>);
static_assert(
    std::is_same_v<s::protocol_delivered_regions_t<ReceivesIoEndpoint>, ::foundation::permissions::PermSet<IoRegion>>,
    "the permission set of a delegated endpoint moves with it");
static_assert(std::is_same_v<s::protocol_delivered_regions_t<ReceivesIoThroughEndpoint>,
                             ::foundation::permissions::PermSet<IoRegion>>,
              "the receiver runs the protocol of the delegated endpoint");
static_assert(
    std::is_same_v<s::protocol_delivered_regions_t<ReceivesIoInBranch>, ::foundation::permissions::PermSet<IoRegion>>,
    "each branch counts");
static_assert(std::is_same_v<s::protocol_delivered_regions_t<ReceivesLoanInEndpoint>,
                             ::foundation::permissions::PermSet<IoRegion>>,
              "a loan state in the set of a delegated endpoint delivers its region");
static_assert(std::is_same_v<s::protocol_delivered_permission_row_t<ReceivesIoRegion>, eff::Row<eff::Effect::IO>>);
static_assert(
    std::is_same_v<s::protocol_delivered_permission_row_t<ReceivesLoanInEndpoint>, eff::Row<eff::Effect::IO>>);
static_assert(std::is_same_v<s::protocol_delivered_permission_row_t<ReceivesPureEndpoint>, eff::Row<>>);

static_assert(!s::CtxFitsSession<BgCtx, ReceivesIoRegion, Counter>, "the background context holds no IO");
static_assert(s::CtxFitsSession<BgIoCtx, ReceivesIoRegion, Counter>);
static_assert(!s::CtxFitsSession<BgCtx, ReceivesIoEndpoint, Counter>, "the delegated endpoint holds an IO region");
static_assert(s::CtxFitsSession<BgIoCtx, ReceivesIoEndpoint, Counter>);
static_assert(!s::CtxFitsSession<BgCtx, ReceivesIoThroughEndpoint, Counter>,
              "the delegated protocol receives an IO region");
static_assert(s::CtxFitsSession<BgIoCtx, ReceivesIoThroughEndpoint, Counter>);
static_assert(!s::CtxFitsSession<BgCtx, ReceivesIoInBranch, Counter>, "a branch that no run takes counts too");
static_assert(s::CtxFitsSession<BgIoCtx, ReceivesIoInBranch, Counter>);
static_assert(s::CtxFitsSession<BgCtx, ReceivesPureEndpoint, Counter>, "a pure region needs no effect");

// One context runs the two sides of a channel.  A permission that one
// side sends arrives at the other side, so the row gate of the channel
// holds its row.
static_assert(
    !s::CtxAdmitsChannelRow<BgCtx, s::Send<s::Transferable<int, IoRegion, EntryBrand>, s::End>, ReceivesIoRegion>);
static_assert(
    s::CtxAdmitsChannelRow<BgIoCtx, s::Send<s::Transferable<int, IoRegion, EntryBrand>, s::End>, ReceivesIoRegion>);

[[nodiscard]] int mint_walks_to_end() {
    const BgCtx ctx{eff::testing::bg()};
    auto head = s::mint_session<Once>(ctx, Counter{});
    static_assert(std::is_same_v<typename decltype(head)::perm_set, ::foundation::permissions::EmptyPermSet>);
    auto at_end = std::move(head).send(7, count_one);
    const Counter back = std::move(at_end).close();
    if (back.sent != 1) {
        std::fprintf(stderr, "mint_walks_to_end: sent %d values, want 1\n", back.sent);
        return 1;
    }
    return 0;
}

[[nodiscard]] int loop_head_is_the_choice() {
    const BgCtx ctx{eff::testing::bg()};
    auto head = s::mint_session<Stream>(ctx, Counter{});
    static_assert(std::is_same_v<typename decltype(head)::protocol, s::Select<s::Send<int, s::Continue>, s::End>>,
                  "a Loop at the head is unrolled one iteration");
    auto at_end = std::move(head).select<1>(s::no_label);
    const Counter back = std::move(at_end).close();
    if (back.sent != 0) {
        std::fprintf(stderr, "loop_head_is_the_choice: sent %d values, want 0\n", back.sent);
        return 1;
    }
    return 0;
}

// The brand of the thread of the context of callback_lends_the_resource.
struct EntryThread final {};

[[nodiscard]] int callback_lends_the_resource() {
    const auto ctx = eff::testing::on_thread<EntryThread>(BgCtx{eff::testing::bg()});
    const Counter back = s::with_session<Stream>(ctx, Counter{}, [](auto head) noexcept {
        // The session opens under check::Pinned of the brand of the thread of
        // the context, so its handles stay on the thread of the body.
        using Head = decltype(head);
        static_assert(
            std::is_same_v<
                Head, s::SessionHandle<typename Head::protocol, typename Head::resource_type, typename Head::loop_ctx,
                                       s::check::Pinned<EntryThread>, typename Head::perm_set>>,
            "with_session must open a session of the default policy as check::Pinned of the brand of the "
            "thread of its context");
        static_assert(!::foundation::transfer::Sendable<decltype(head)>,
                      "a handle of with_session must not move to another thread");
        for (int value = 0; value < 3; ++value) {
            head = std::move(head).template select<0>(s::no_label).send(value, count_one);
        }
        return std::move(head).template select<1>(s::no_label);
    });
    if (back.sent != 3) {
        std::fprintf(stderr, "callback_lends_the_resource: sent %d values, want 3\n", back.sent);
        return 1;
    }
    return 0;
}

// A context of calling_thread names no thread, so the type cannot prove the
// thread there.  with_session keeps the tracked policy under it, with its
// holder check at each step.
[[nodiscard]] int callback_under_calling_thread_keeps_the_holder_check() {
    const BgCtx ctx{eff::testing::bg()};
    const Counter back = s::with_session<Stream>(ctx, Counter{}, [](auto head) noexcept {
        using Head = decltype(head);
        static_assert(
            std::is_same_v<Head,
                           s::SessionHandle<typename Head::protocol, typename Head::resource_type,
                                            typename Head::loop_ctx, s::check::Enforced, typename Head::perm_set>>,
            "with_session under calling_thread must keep check::Enforced");
        head = std::move(head).template select<0>(s::no_label).send(1, count_one);
        return std::move(head).template select<1>(s::no_label);
    });
    CRUCIBLE_TEST_ASSERT(kTest, back.sent == 1);
    return 0;
}

// with_session owns its body and calls it one time through the once door, so
// the body can hold a linear value by move and consume it in its one call.
[[nodiscard]] int body_consumes_a_linear_capture() {
    const BgCtx ctx{eff::testing::bg()};
    int consumed = 0;
    const Counter back = s::with_session<Stream>(
        ctx, Counter{}, [token = ::fixy::mint_linear<int>(5), &consumed](auto head) mutable noexcept {
            consumed = std::move(token).consume();
            head = std::move(head).template select<0>(s::no_label).send(consumed, count_one);
            return std::move(head).template select<1>(s::no_label);
        });
    CRUCIBLE_TEST_ASSERT(kTest, back.sent == 1);
    CRUCIBLE_TEST_ASSERT(kTest, consumed == 5);
    return 0;
}

// A wire that holds a token.  The token states its own end, so the wire owes nothing, and a detach
// can end it with the session.
struct RegionTag {
    using permission_row = eff::Row<>;
};
template <class Token>
struct TokenWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    Token token;
    int written = 0;
};

[[nodiscard]] int detach_ends_a_wire_with_a_token() {
    const BgCtx ctx{eff::testing::bg()};
    using Proto = s::Send<int, s::Send<int, s::End>>;
    auto head = s::mint_session<Proto>(ctx, TokenWire{::foundation::permissions::mint_permission_root<RegionTag>()});
    int written = 0;
    auto next = std::move(head).send(4, [&written](auto& wire, int& value) noexcept {
        wire.written = value;
        written = wire.written;
        return true;
    });
    std::move(next).detach(s::detach_reason::TestInstrumentation{});
    CRUCIBLE_TEST_ASSERT(kTest, written == 4);
    return 0;
}

}  // namespace

int main() {
    if (const int rc = mint_walks_to_end(); rc != 0) return rc;
    if (const int rc = loop_head_is_the_choice(); rc != 0) return rc;
    if (const int rc = callback_lends_the_resource(); rc != 0) return rc;
    if (const int rc = callback_under_calling_thread_keeps_the_holder_check(); rc != 0) return rc;
    if (const int rc = body_consumes_a_linear_capture(); rc != 0) return rc;
    if (const int rc = detach_ends_a_wire_with_a_token(); rc != 0) return rc;
    ::fixy::check::pass(kTest, "test_session_entry: OK\n");
    return 0;
}
