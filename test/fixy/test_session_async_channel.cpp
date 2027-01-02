// Tests of fixy/session/AsyncChannel.h: a forked channel whose two sides
// are related by asynchronous subtyping, at the capacity that the two
// Resources state.
//
// The compile-time half pins the gate: a pair that sends one message
// ahead needs a capacity of one, a pair that sends two ahead needs two,
// and a Resource that states no capacity, or a different one from its
// peer, is refused.  A pair in which one side drops an exit is refused in
// each order.  The runtime half runs the first pair over a channel that
// holds one message in each direction.  Each side sends before it
// receives, so a channel with no buffer deadlocks.  Every wait has a
// deadline, so a bug aborts with a diagnostic and does not hang the run.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/AsyncChannel.h>

#include <foundation/effects/Computation.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <type_traits>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace s = ::fixy::session;
namespace perm = ::foundation::permissions;
namespace eff = ::foundation::effects;

namespace async_tags {
struct Left;
struct Right;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
}  // namespace async_tags

namespace {

using BgCtx = eff::detail::ctx_witnesses::BgWitness;

struct Ping {
    int value = 0;
};
struct Pong {
    int value = 0;
};

// ── The channel: one slot in each direction ─────────────────────────

constexpr auto kDeadline = std::chrono::milliseconds{2000};

struct Mailbox {
    ::fixy::Atomic<int> value{0};
    ::fixy::Atomic<bool> full{false};
};

// The brand of each Ref of a pipe: a pipe lives for its whole test, as the
// ends that reach it do.
struct PipeBrand {};

struct Pipe : ::foundation::Pinned<Pipe> {
    using brand_type = PipeBrand;
    Mailbox to_left;
    Mailbox to_right;
};

[[noreturn]] void deadline_passed(const char* where) noexcept {
    std::fprintf(stderr, "test_session_async_channel: %s waited past its deadline\n", where);
    std::abort();
}

// The deadline of one transport.  The handle waits through the watch and
// tries the transport again, and each try that finds nothing reads the
// deadline.
struct Deadline {
    const char* where = "";
    std::chrono::steady_clock::time_point at = std::chrono::steady_clock::now() + kDeadline;

    void check() const noexcept {
        if (std::chrono::steady_clock::now() > at) deadline_passed(where);
    }
};

// Puts `value` into `box` if the box is empty.
[[nodiscard]] bool try_put(Mailbox& box, int value, const Deadline& deadline) noexcept {
    if (box.full.load_acquire()) {
        deadline.check();
        return false;
    }
    box.value.store_release(value);
    box.full.store_release(true);
    return true;
}

// Takes the value in `box` if the box is full.
[[nodiscard]] ::fixy::Option<int> try_take(Mailbox& box, const Deadline& deadline) noexcept {
    if (!box.full.load_acquire()) {
        deadline.check();
        return ::fixy::none;
    }
    const int value = box.value.load_acquire();
    box.full.store_release(false);
    return ::fixy::some(value);
}

// The two ends state the capacity of the pipe: one message each way.
struct LeftEnd {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    static constexpr std::size_t channel_capacity = 1;
    static constexpr std::size_t sure_room = channel_capacity;
    ::fixy::Ref<Pipe, PipeBrand> pipe;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
struct RightEnd {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    static constexpr std::size_t channel_capacity = 1;
    static constexpr std::size_t sure_room = channel_capacity;
    ::fixy::Ref<Pipe, PipeBrand> pipe;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

// The two ends reach the pipe only through its atomics, so each end moves to
// the thread of its side (foundation/Transfer.h).
static_assert(::foundation::transfer::Sendable<LeftEnd> && ::foundation::transfer::Sendable<RightEnd>);

// Ends of a channel that holds two messages each way, and an end that
// states nothing.  Only the gate reads them.
struct WideEnd {
    static constexpr std::size_t channel_capacity = 2;
    static constexpr std::size_t sure_room = channel_capacity;
};
struct SilentEnd {};

// ── The protocols ────────────────────────────────────────────────────

// Each side sends before it receives: one message ahead.
using LeftProto = s::Send<Ping, s::Recv<Pong, s::End>>;
using RightProto = s::Send<Pong, s::Recv<Ping, s::End>>;

// The left side sends two messages before it receives.
using EagerLeft = s::Send<Ping, s::Send<Ping, s::Recv<Pong, s::End>>>;
using PatientRight = s::Send<Pong, s::Recv<Ping, s::Recv<Ping, s::End>>>;

static_assert(!s::is_subtype_sync_v<LeftProto, s::dual_of_t<RightProto>>,
              "the pair is not exact duals, so only the asynchronous relation can admit it");
static_assert(s::is_subtype_async_v<LeftProto, s::dual_of_t<RightProto>, LeftEnd>);
static_assert(!s::is_subtype_async_v<EagerLeft, s::dual_of_t<PatientRight>, LeftEnd>);
static_assert(s::is_subtype_async_v<EagerLeft, s::dual_of_t<PatientRight>, WideEnd>);

// ── The gate ─────────────────────────────────────────────────────────

template <typename Self, typename Peer, typename ResourceSelf, typename ResourcePeer>
inline constexpr bool gate_admits_v =
    s::CtxFitsAsyncForkedChannel<BgCtx, Self, Peer, async_tags::Whole, async_tags::Left, async_tags::Right,
                                 ResourceSelf, ResourcePeer>;

static_assert(gate_admits_v<LeftProto, RightProto, LeftEnd, RightEnd>);
static_assert(!gate_admits_v<EagerLeft, PatientRight, LeftEnd, RightEnd>,
              "two messages ahead do not fit a channel of capacity one");
static_assert(gate_admits_v<EagerLeft, PatientRight, WideEnd, WideEnd>);
static_assert(!gate_admits_v<LeftProto, RightProto, SilentEnd, SilentEnd>, "a Resource must state its capacity");
static_assert(!gate_admits_v<LeftProto, RightProto, LeftEnd, WideEnd>, "the two ends must state one capacity");
static_assert(!gate_admits_v<LeftProto, s::Send<Ping, s::End>, LeftEnd, RightEnd>,
              "a pair that the relation refuses is refused at every capacity");
static_assert(s::channel_capacity_v<LeftEnd const&> == 1, "the capacity is read through a reference");

// A side that waits for a stop refines the dual of a peer that never
// sends it.  The peer drops the exit, so it does not refine the dual of
// that side.  The gate asks for the two directions, and it refuses the
// pair in each order.
struct Job {};
struct StopCmd {};
using NeverStops = s::Loop<s::Select<s::Send<Job, s::Continue>>>;
using AwaitsStop = s::Loop<s::Offer<s::Recv<Job, s::Continue>, s::Recv<StopCmd, s::End>>>;

static_assert(s::is_subtype_async_v<AwaitsStop, s::dual_of_t<NeverStops>, LeftEnd>,
              "the check in one direction admits the pair");
static_assert(!s::is_subtype_async_v<NeverStops, s::dual_of_t<AwaitsStop>, RightEnd>,
              "the peer that never stops does not refine the dual of the side that waits for a stop");
static_assert(!gate_admits_v<AwaitsStop, NeverStops, LeftEnd, RightEnd>);
static_assert(!gate_admits_v<NeverStops, AwaitsStop, LeftEnd, RightEnd>);
static_assert(gate_admits_v<RightProto, LeftProto, RightEnd, LeftEnd>, "a compatible pair is admitted in each order");

// One context runs the two sides, so it must hold each effect that a
// payload of either side carries.  The background context holds Bg and
// Alloc, and the compile context holds IO too.
using BgIoCtx = ::fixy::BgCompileCtx;
using IoWork = eff::Computation<eff::Row<eff::Effect::IO>, int>;
using SendsIo = s::Send<IoWork, s::End>;
using ReceivesIo = s::Recv<IoWork, s::End>;

static_assert(!gate_admits_v<SendsIo, ReceivesIo, LeftEnd, RightEnd>, "the background context holds no IO");
static_assert(!gate_admits_v<ReceivesIo, SendsIo, LeftEnd, RightEnd>, "the row of the peer side counts too");
static_assert(s::CtxFitsAsyncForkedChannel<BgIoCtx, SendsIo, ReceivesIo, async_tags::Whole, async_tags::Left,
                                           async_tags::Right, LeftEnd, RightEnd>);

// ── The runtime pair ─────────────────────────────────────────────────

std::atomic<int> g_left_received{0};
std::atomic<int> g_right_received{0};

// The live records of fixy/session/Watch.h when the left body starts.  The
// right side cannot reach End before the left side sends, so the two
// records of the channel are live then.
std::atomic<std::uint32_t> g_live_in_left_body{0};

struct LeftBody {
    template <typename Head, typename Brand>
    auto operator()(Head head, perm::WriteView<async_tags::Left, Brand> const&, auto const&) noexcept {
        g_live_in_left_body.store(s::watch::live_count(), std::memory_order_relaxed);
        const auto send_ping = [deadline = Deadline{"the left send"}](LeftEnd const& e, Ping& p) noexcept {
            return try_put(e.pipe->to_right, p.value, deadline);
        };
        auto waiting = std::move(head).send(Ping{11}, send_ping);
        auto [pong, done] =
            std::move(waiting).recv([deadline = Deadline{"the left receive"}](LeftEnd const& e) noexcept {
                return try_take(e.pipe->to_left, deadline)
                    .match([](int value) noexcept { return ::fixy::some(Pong{value}); },
                           []() noexcept { return ::fixy::Option<Pong>{}; });
            });
        g_left_received.store(pong.value, std::memory_order_relaxed);
        return std::move(done);
    }
};

struct RightBody {
    template <typename Head, typename Brand>
    auto operator()(Head head, perm::WriteView<async_tags::Right, Brand> const&, auto const&) noexcept {
        const auto send_pong = [deadline = Deadline{"the right send"}](RightEnd const& e, Pong& p) noexcept {
            return try_put(e.pipe->to_left, p.value, deadline);
        };
        auto waiting = std::move(head).send(Pong{22}, send_pong);
        auto [ping, done] =
            std::move(waiting).recv([deadline = Deadline{"the right receive"}](RightEnd const& e) noexcept {
                return try_take(e.pipe->to_right, deadline)
                    .match([](int value) noexcept { return ::fixy::some(Ping{value}); },
                           []() noexcept { return ::fixy::Option<Ping>{}; });
            });
        g_right_received.store(ping.value, std::memory_order_relaxed);
        return std::move(done);
    }
};

[[nodiscard]] int run_pair_on_one_slot_channel() {
    Pipe pipe{};
    const BgCtx ctx{eff::testing::bg()};
    const std::uint32_t live_before = s::watch::live_count();
    auto back = s::mint_forked_async_channel<LeftProto, RightProto, async_tags::Left, async_tags::Right>(
        ctx, perm::mint_permission_root<async_tags::Whole>(), LeftEnd{::fixy::to(pipe)}, RightEnd{::fixy::to(pipe)},
        LeftBody{}, RightBody{});
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    if (g_left_received.load(std::memory_order_relaxed) != 22
        || g_right_received.load(std::memory_order_relaxed) != 11) {
        std::fprintf(stderr, "test_session_async_channel: the pair did not exchange its two messages\n");
        return 1;
    }
    // The mint claims a record for each side, and End releases it.
    if (g_live_in_left_body.load(std::memory_order_relaxed) != live_before + 2
        || s::watch::live_count() != live_before) {
        std::fprintf(stderr, "test_session_async_channel: the channel did not hold one record for each side\n");
        return 1;
    }
    return 0;
}

}  // namespace

int main() {
    if (const int rc = run_pair_on_one_slot_channel(); rc != 0) return rc;
    ::fixy::check::pass(kTest, "test_session_async_channel: all checks passed\n");
    return 0;
}
