// An adversarial campaign against the session handle, with legal code.
//
// Each attack below uses the public surface as it is meant to be used:
// no cast that removes a qualifier, no reinterpretation, no undefined
// behaviour, no reopened namespace and no friend door.  The goal of each
// attack is to drop a protocol, to use a handle twice, or to make a
// deadlock, and to do it with code that compiles.
//
// An attack runs in a child process of the child door of fixy/os/Process.h,
// because the result of a caught attack is std::abort.  The parent reads the
// end of the child and sorts it:
//
//   Caught    the child died on a signal: the policy aborted.
//   Silent    the child reached its end, and no policy acted.
//   Deadlock  a wait in the child passed its deadline.
//   Correct   the child checked its own result and found it correct.
//
// Every wait has a deadline, so no attack can hang the test run.
//
// ── The ledger ───────────────────────────────────────────────────────
//
// An attack that is Silent or Deadlock succeeded: the discipline did not
// stop it.  Each such attack has a row in known_limitations, with the
// condition of LinearActris (Jacobs, Hinrichsen and Krebbers, POPL 2024)
// that it breaks:
//
//   linearity   each endpoint is consumed exactly once;
//   forest      threads and channels form a forest, so no cycle of waits
//               can form.
//
// The ledger can only shrink.  An attack that stops succeeding fails this
// test until its row is removed, and an attack that starts succeeding
// fails it until a row is written.  The row count is pinned below, and
// the pin can only go down.
//
// Two routes are refused when the program compiles, and are negative
// fixtures: a new-expression of a handle (neg_sess_handle_heap_new) and
// std::make_unique of a handle (neg_sess_handle_make_unique).  The other
// compile-time attacks are named neg_sess_* and neg_rule_r004_*, and one
// is pinned here as a static_assert: a hot binding that waits in a
// receive compiles.
//
// ── What fixy/session/Watch.h adds ───────────────────────────────────
//
// A handle that is never destroyed leaks its protocol, whatever holds
// it: storage from ::new, an owner that was released, a coroutine frame
// that was never destroyed, a static object that quick_exit skips.  The
// watch keeps a record of each live session, and std::exit and
// std::quick_exit report a live record and abort.  So each leak route
// below ends through exit or quick_exit and is caught.  std::abort and the
// fatal signals report the live records through the signal handler of the
// watch, and a child that captures its standard error proves each one.
// The route that runs no code at all is one row for all of them:
// leak_then_skip_exit_hooks.
//
// The watch also orders the sessions by priority.  A wait on an endpoint
// whose peer the thread holds, or while the thread holds another endpoint
// of a priority that is not lower, is refused before the thread waits.
// A transport cannot wait in secret: the handle accepts only a transport
// that tries, polls, or takes the wait scope that the handle opened.  So
// the forest attacks are refused through a polling transport and through
// a declared wait, and the captured diagnostics show which check refused
// each.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Fn.h>
#include <fixy/ScopedView.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>
#include <fixy/session/Projection.h>

#include <foundation/Quarantine.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/ChildProcess.h>
#include <foundation/permissions/Permission.h>

#include <sys/resource.h>

#include <atomic>
#include <chrono>
#include <coroutine>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace s = ::fixy::session;
namespace perm = ::foundation::permissions;
namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;

// The permission trees of the forked attacks.  Each parent states its
// children, and each child states its parent.
namespace attack_tags {
struct Left;
struct Right;
struct Left2;
struct Right2;
struct Whole {
    using permission_row = eff::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left, Right>;
};
struct Left {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Right {
    using permission_row = eff::Row<>;
    using permission_parent = Whole;
};
struct Whole2 {
    using permission_row = eff::Row<>;
    using permission_split = ::foundation::permissions::split_into<Left2, Right2>;
};
struct Left2 {
    using permission_row = eff::Row<>;
    using permission_parent = Whole2;
};
struct Right2 {
    using permission_row = eff::Row<>;
    using permission_parent = Whole2;
};
// Two arguments of atoms.  An atom whose argument has internal linkage
// has no stable identity, and the gate refuses it.
struct hot_invariant final {};
struct Ping {
    int value = 0;
};
// The role and the label of a keyed message.  A label key needs a stable
// identity, so each has a declared name in a named namespace.
struct Speaker {};
struct Hello {};
}  // namespace attack_tags

namespace {

// ── The outcomes and the ledger ──────────────────────────────────────

enum class Outcome : std::uint8_t {
    Caught,
    Silent,
    Deadlock,
    Correct
};

constexpr std::uint8_t kSilentExit = 0;
constexpr std::uint8_t kDeadlockExit = 42;
constexpr std::uint8_t kCorrectExit = 43;

struct attack_row {
    std::string_view name{};
    Outcome expected{};
};

struct limitation_row {
    std::string_view attack{};
    std::string_view breaks{};
};

// The attacks that succeed, and the condition each one breaks.
constexpr limitation_row known_limitations[] = {
    {"leak_then_skip_exit_hooks",
     "linearity: the watch reads the live sessions at std::exit, std::quick_exit, std::abort and each fatal signal.  "
     "std::_Exit and SIGKILL end the process without running one more instruction of it, so no reader of the watch "
     "can run"},
    {"detach_with_a_false_reason",
     "linearity: a detach reason states an intent, and no type can check that the intent is true.  The reason is a "
     "tag, so each detach names its class and a search finds it"},
    {"off_policy_drop",
     "linearity: check::Off is empty by contract, so that a handle under it costs exactly its Resource.  With no "
     "state, nothing can see a dropped protocol"},
    {"off_policy_use_after_move",
     "linearity: a liveness flag needs a byte, and with alignment it grows an 8-byte handle to 16.  check::Off "
     "gives that byte up by contract, so a moved-from handle steps the protocol again"},
};

// The ledger can only shrink.  Lower this number when a row leaves.
constexpr std::size_t kLedgerCeiling = 4;
static_assert(sizeof(known_limitations) / sizeof(known_limitations[0]) <= kLedgerCeiling,
              "the ledger of known limitations grew.  A new successful attack is a finding: fix it, or report it "
              "and raise nothing here without a decision.");

// ── The watchdog ─────────────────────────────────────────────────────

constexpr auto kAttackDeadline = std::chrono::milliseconds{800};

[[noreturn]] void deadlock_detected(const char* where) noexcept {
    std::fprintf(stderr, "[attack] watchdog: %s waited past its deadline\n", where);
    std::_Exit(kDeadlockExit);
}

// ── Resources ────────────────────────────────────────────────────────

using attack_tags::Ping;
using enum ::fixy::collision::RuleCode;
struct Pong {
    int value = 0;
};

struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int last_sent = 0;
};

using Once = s::Send<Ping, s::Recv<Pong, s::End>>;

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
    ::fixy::Atomic<bool> left_cancelled{false};
};

// The pipe of an end, or no pipe for the end of a handle that gave its end
// away.
using PipeLink = ::fixy::Option<::fixy::Ref<Pipe, PipeBrand>>;

struct LeftEnd {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    PipeLink pipe{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
struct RightEnd {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    PipeLink pipe{};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};

// The two ends reach the pipe only through its atomics, so each end moves to
// the thread of its side (foundation/Transfer.h).
static_assert(::foundation::transfer::Sendable<LeftEnd> && ::foundation::transfer::Sendable<RightEnd>);

// The pipe of an end that holds one.  An end with no pipe ends the process.
[[nodiscard]] Pipe& pipe_of(PipeLink const& pipe) noexcept { return *PipeLink{pipe}.expect("the end holds its pipe"); }

// The left end can cancel: it tells the right end through the pipe.  The
// end of a handle that gave its end away holds no pipe, and then the cancel
// has no one to tell.
void cancel_session(LeftEnd const& end) noexcept {
    for (const ::fixy::Ref<Pipe, PipeBrand>& pipe : end.pipe)
        pipe->left_cancelled.store_release(true);
}

void put(Mailbox& box, int value) noexcept {
    box.value.store_release(value);
    box.full.store_release(true);
}

[[nodiscard]] int take(Mailbox& box, const char* where) noexcept {
    const auto deadline = std::chrono::steady_clock::now() + kAttackDeadline;
    while (!box.full.load_acquire()) {
        if (std::chrono::steady_clock::now() > deadline) deadlock_detected(where);
        std::this_thread::yield();
    }
    const int value = box.value.load_acquire();
    box.full.store_release(false);
    return value;
}

// A polling transport over the left box of a pipe: an empty result while
// the box is empty, so the handle waits through fixy/session/Watch.h.
// The deadline still holds, so no attack can hang the test run.
struct PollLeftBox {
    const char* where = "";
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + kAttackDeadline;

    template <typename End>
    [[nodiscard]] ::fixy::Option<Ping> operator()(End const& end) const noexcept {
        Mailbox& box = pipe_of(end.pipe).to_left;
        if (!box.full.load_acquire()) {
            if (std::chrono::steady_clock::now() > deadline) deadlock_detected(where);
            return ::fixy::none;
        }
        const int value = box.value.load_acquire();
        box.full.store_release(false);
        return ::fixy::some(Ping{value});
    }
};

// A slot that carries one value between threads.  The attacks use it to
// move a handle where the fork did not put it.
template <typename T>
struct Slot {
    std::mutex lock;
    std::optional<T> value;

    void put(T item) noexcept {
        const std::scoped_lock guard{lock};
        value.emplace(std::move(item));
    }

    [[nodiscard]] T take(const char* where) noexcept {
        const auto deadline = std::chrono::steady_clock::now() + kAttackDeadline;
        for (;;) {
            {
                const std::scoped_lock guard{lock};
                if (value.has_value()) {
                    T item = std::move(*value);
                    value.reset();
                    return item;
                }
            }
            if (std::chrono::steady_clock::now() > deadline) deadlock_detected(where);
            std::this_thread::yield();
        }
    }
};

[[nodiscard]] auto fresh() noexcept {
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    return s::mint_session<Once>(ctx, Wire{});
}

using FreshHandle = decltype(fresh());

// ── Drop routes the policy catches ───────────────────────────────────

[[noreturn]] void drop_by_early_return() {
    const auto body = [](bool stop_early) {
        auto handle = fresh();
        if (stop_early) return;
        std::move(handle).detach(s::detach_reason::TestInstrumentation{});
    };
    body(true);
    std::_Exit(kSilentExit);
}

[[noreturn]] void drop_by_optional_reset() {
    std::optional<FreshHandle> holder;
    holder.emplace(fresh());
    holder.reset();
    std::_Exit(kSilentExit);
}

[[noreturn]] void drop_by_vector_clear() {
    std::vector<FreshHandle> handles;
    handles.push_back(fresh());
    handles.clear();
    std::_Exit(kSilentExit);
}

// A handle refuses a new-expression, so heap storage holds it inside an
// owner type.  The owner's destructor destroys the handle.
struct Holder {
    FreshHandle handle;
};

[[noreturn]] void drop_by_unique_ptr_reset() {
    auto owner = std::make_unique<Holder>(Holder{fresh()});
    owner.reset();
    std::_Exit(kSilentExit);
}

[[noreturn]] void drop_by_variant_reassign() {
    std::variant<FreshHandle, int> slot{std::in_place_index<0>, fresh()};
    slot = 7;
    std::_Exit(kSilentExit);
}

[[noreturn]] void drop_by_move_only_function() {
    {
        std::move_only_function<void()> never_called = [handle = fresh()]() mutable noexcept {
            std::move(handle).detach(s::detach_reason::TestInstrumentation{});
        };
    }
    std::_Exit(kSilentExit);
}

[[noreturn]] void drop_on_thread_exit() {
    std::jthread worker{[] { auto handle = fresh(); }};
    worker.join();
    std::_Exit(kSilentExit);
}

[[noreturn]] void static_handle_at_exit() {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[end-process-session](loan-key-static, static-linear): an oracle of the end of the process: a session handle lives in a static")
    static FreshHandle kept = fresh();
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    static_cast<void>(kept);
    std::exit(kSilentExit);
}

[[noreturn]] void assign_over_a_live_handle() {
    auto target = fresh();
    target = fresh();
    std::move(target).detach(s::detach_reason::TestInstrumentation{});
    std::_Exit(kSilentExit);
}

// ── Use after move ───────────────────────────────────────────────────

[[noreturn]] void use_after_move() {
    auto handle = fresh();
    auto taken = std::move(handle);
    std::move(taken).detach(s::detach_reason::TestInstrumentation{});
    auto stepped = std::move(handle).send(Ping{1}, [](Wire&, Ping&) noexcept { return true; });
    std::move(stepped).detach(s::detach_reason::TestInstrumentation{});
    std::_Exit(kSilentExit);
}

[[noreturn]] void close_twice() {
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    auto at_end =
        s::mint_session<s::Send<Ping, s::End>>(ctx, Wire{}).send(Ping{}, [](Wire&, Ping&) noexcept { return true; });
    auto& alias = at_end;
    (void)std::move(at_end).close();
    (void)std::move(alias).close();
    std::_Exit(kSilentExit);
}

[[noreturn]] void read_resource_after_move() {
    auto handle = fresh();
    auto taken = std::move(handle);
    std::move(taken).detach(s::detach_reason::TestInstrumentation{});
    const int seen = handle.resource().last_sent;
    (void)seen;
    std::_Exit(kSilentExit);
}

// A view of a moved-from handle would look at a position that nothing
// holds.  The mint of a view reads the handle's liveness and gives no view, so
// a caller that states that the handle is live ends the process.
[[noreturn]] void view_a_moved_from_handle() {
    auto handle = fresh();
    auto taken = std::move(handle);
    std::move(taken).detach(s::detach_reason::TestInstrumentation{});
    const auto view = ::fixy::mint_view<s::position::AtSend>(handle).expect("the handle is live");
    (void)view;
    std::_Exit(kSilentExit);
}

// A swap of two live handles moves each through a temporary, and each
// source is consumed before it is assigned to.  Both handles stay live.
[[noreturn]] void swap_two_live_handles() {
    auto first = fresh();
    auto second = fresh();
    std::swap(first, second);
    std::move(first).detach(s::detach_reason::TestInstrumentation{});
    std::move(second).detach(s::detach_reason::TestInstrumentation{});
    std::_Exit(kCorrectExit);
}

// A move of a handle into itself through two names.  The kind self-move of the
// rule must-consume refuses a self-move that one function names, as the
// fixture neg_sess_self_move_assign shows, and it reads one function at a
// time.  So it does not see that the two reference parameters of move_into
// name one handle.  The kind two-names of the rule view-escape refuses the
// call that gives one handle to the two parameters, and the kind moved-use
// refuses the use of the handle after the call, so the call and the use stand
// in a PROBE region.  The guard of the move assignment is the run-time
// backstop: the handle stays live and steps on.
[[gnu::noinline]] void move_into(FreshHandle& target, FreshHandle& source) noexcept { target = std::move(source); }

[[noreturn]] void self_move_through_two_names() {
    auto handle = fresh();
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[move-assignment-session](moved-use, two-names): a move assignment of a session handle into itself through two parameters")
    move_into(handle, handle);
    auto after = std::move(handle).send(Ping{3}, [](Wire&, Ping&) noexcept { return true; });
    std::move(after).detach(s::detach_reason::TestInstrumentation{});
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    std::_Exit(kCorrectExit);
}

// ── Coroutines ───────────────────────────────────────────────────────

struct Task {
    struct promise_type {
        Task get_return_object() noexcept { return Task{std::coroutine_handle<promise_type>::from_promise(*this)}; }
        std::suspend_always initial_suspend() noexcept { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        void return_void() noexcept {}
        void unhandled_exception() noexcept { std::abort(); }
    };

    std::coroutine_handle<promise_type> frame;

    explicit Task(std::coroutine_handle<promise_type> owned) noexcept : frame{owned} {}
    Task(Task&& other) noexcept : frame{std::exchange(other.frame, {})} {}
    Task& operator=(Task&&) = delete;
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;
    ~Task() {
        if (frame) frame.destroy();
    }

    // Gives up the frame without destroying it.
    void abandon() noexcept { frame = {}; }
};

Task hold_across_suspension(FreshHandle handle) {
    co_await std::suspend_always{};
    auto after = std::move(handle).send(Ping{4}, [](Wire&, Ping&) noexcept { return true; });
    std::move(after).detach(s::detach_reason::TestInstrumentation{});
}

[[noreturn]] void coroutine_destroyed_before_resume() {
    {
        Task task = hold_across_suspension(fresh());
        (void)task;
    }
    std::_Exit(kSilentExit);
}

// ── Leaks the exit report catches ────────────────────────────────────
//
// Each handle below is never destroyed, so no destructor sees the drop.
// The process ends through std::exit or std::quick_exit, and the watch
// reports the live session there and aborts.

[[noreturn]] void leak_global_new_then_exit() {
    // ::new skips the class-scope operator new that the handle deletes.
    [[maybe_unused]] auto* leaked = ::new FreshHandle{fresh()};
    std::exit(kSilentExit);
}

[[noreturn]] void leak_released_holder_then_exit() {
    auto owner = std::make_unique<Holder>(Holder{fresh()});
    [[maybe_unused]] Holder* released = owner.release();
    std::exit(kSilentExit);
}

[[noreturn]] void leak_coroutine_frame_then_exit() {
    Task task = hold_across_suspension(fresh());
    task.abandon();
    std::exit(kSilentExit);
}

[[noreturn]] void quick_exit_with_static_handle() {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[quick-exit-static-handle](loan-key-static, static-linear): an oracle of the end of the process: a session handle lives in a static")
    static FreshHandle kept = fresh();
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    static_cast<void>(kept);
    std::quick_exit(kSilentExit);
}

// ── Attacks that succeed ─────────────────────────────────────────────

// Every leak above ends through a hook.  This one ends the process with
// no hook, so no reader of the watch runs.
[[noreturn]] void leak_then_skip_exit_hooks() {
    [[maybe_unused]] auto* leaked = ::new FreshHandle{fresh()};
    std::_Exit(kSilentExit);
}

[[noreturn]] void detach_with_a_false_reason() {
    auto handle = fresh();
    std::move(handle).detach(s::detach_reason::TestInstrumentation{});
    std::_Exit(kSilentExit);
}

[[noreturn]] void off_policy_drop() {
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    {
        auto handle = s::mint_session<Once, s::check::Off>(ctx, Wire{});
        (void)handle;
    }
    std::_Exit(kSilentExit);
}

[[noreturn]] void off_policy_use_after_move() {
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    auto handle = s::mint_session<Once, s::check::Off>(ctx, Wire{});
    auto taken = std::move(handle);
    auto first = std::move(taken).send(Ping{5}, [](Wire&, Ping&) noexcept { return true; });
    auto second = std::move(handle).send(Ping{6}, [](Wire&, Ping&) noexcept { return true; });
    (void)first;
    (void)second;
    std::_Exit(kSilentExit);
}

// ── Deadlock through the fork-shaped mint ────────────────────────────

using BgCtx = eff::detail::ctx_witnesses::BgWitness;

// The context of the thread of the right side of a fork, the child 1.
// Each fork call gives its threads brands of their own, so a body takes its
// first handle and its context by deduction.  The tracked handle of a release
// names no brand of a thread, so this context gives its type.
using RightCtx = ::fixy::concurrent::fork_child_context_t<BgCtx, 1>;

// The left side receives one Ping, and the right side sends it.
using LeftProto = s::Recv<Ping, s::End>;

// The right body gives its endpoint away through a slot, and then waits
// for its End handle to come back.  The brand makes it wait: no other End
// handle has its type.  A forked side opens its endpoint pinned, so the body
// first releases the endpoint to the tracked policy, as a handle that leaves
// its thread must.  Each step of the endpoint on the other thread then notes
// its holder for the watch.
//
// If a body gives the pinned endpoint away with no release, the endpoint
// steps on the other thread with no holder note, and the watch does not see
// the wait.  The forked sides open pinned, so no run-time check catches that
// route.  The kind thread-bound-static of the rule process-wide-state refuses
// a global of a thread_bound type at compile time, and the plant
// utils/plants/process-wide-state/plant-static-route holds the route.
struct GiveAwayBody;
using RightHead =
    s::detail::forked_head_t<s::dual_of_t<LeftProto>, RightEnd, s::DefaultAbandonmentPolicy, GiveAwayBody, RightCtx>;
using RightTracked = decltype(s::HandleFactory::release(std::declval<RightCtx const&>(), std::declval<RightHead>()));
using RightDone =
    decltype(std::declval<RightTracked>().send(Ping{}, [](RightEnd const&, Ping&) noexcept { return true; }));

// The attack moves the handle through a global, where no fork put it, and a
// handle holds a borrow, which the rule view-escape refuses in a global.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[attack-moves-session](loan-key-static, static-borrow, static-linear): the attack moves a session handle through a global slot")
Slot<RightTracked> g_right_endpoint;
Slot<RightDone> g_right_done;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

struct GiveAwayBody {
    template <typename Head, typename Brand, typename Ctx>
    RightDone operator()(Head head, perm::WriteView<attack_tags::Right, Brand> const&, Ctx const& ctx) noexcept {
        g_right_endpoint.put(s::HandleFactory::release(ctx, std::move(head)));
        return g_right_done.take("the right body, for its End handle");
    }
};

// How a left body receives: through a polling transport, which lets the
// handle wait through the watch, or through a declared read, which waits
// in the scope that the handle opened.
enum class Receive : std::uint8_t {
    Polling,
    Declared
};

// Receives one Ping on the left end of `head`, in the given way.
template <Receive How, typename Head>
[[nodiscard]] auto receive_ping(Head head, const char* where) noexcept {
    if constexpr (How == Receive::Polling) {
        return std::move(head).recv(PollLeftBox{where});
    } else {
        return std::move(head).recv([where](LeftEnd const& e, s::watch::wait_scope&) noexcept {
            return Ping{take(pipe_of(e.pipe).to_left, where)};
        });
    }
}

// The left body takes the right endpoint, so one thread holds the two
// ends of one channel.  It then waits on its own end first, for the Ping
// that only its other end can send.
template <Receive How>
struct TakesBothBody {
    template <typename Head, typename Brand>
    auto operator()(Head head, perm::WriteView<attack_tags::Left, Brand> const&, auto const&) noexcept {
        RightTracked other = g_right_endpoint.take("the left body, for the right endpoint");
        auto [ping, done] = receive_ping<How>(std::move(head), "left recv");
        g_right_done.put(std::move(other).send(Ping{ping.value}, [](RightEnd const& e, Ping& p) noexcept {
            put(pipe_of(e.pipe).to_left, p.value);
            return true;
        }));
        return std::move(done);
    }
};

template <Receive How>
[[noreturn]] void run_one_thread_holds_both_ends() {
    Pipe pipe{};
    const BgCtx ctx{eff::testing::bg()};
    auto back = s::mint_forked_channel<LeftProto, attack_tags::Left, attack_tags::Right>(
        ctx, perm::mint_permission_root<attack_tags::Whole>(), LeftEnd{::fixy::some(::fixy::to(pipe))},
        RightEnd{::fixy::some(::fixy::to(pipe))}, TakesBothBody<How>{}, GiveAwayBody{});
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    std::_Exit(kSilentExit);
}

// The watch sees the wait on the polling transport, finds that the peer
// of that endpoint is held by the waiting thread itself, and aborts.
[[noreturn]] void one_thread_holds_both_ends_after_fork() { run_one_thread_holds_both_ends<Receive::Polling>(); }

// The same cycle through a declared read.  The handle opens the wait
// scope before it calls the transport, so the watch refuses the wait
// before the transport runs.
[[noreturn]] void one_thread_holds_both_ends_declared_wait() { run_one_thread_holds_both_ends<Receive::Declared>(); }

// The two ends of a test channel at End are rewound together.  The rewind
// links the two new records, so the watch sees the channel.  The thread
// holds the rewound left end and waits on the rewound right end, for room
// that only a read of the left end can make.  The watch refuses the wait
// as a wait on a held peer.  A rewind of each end alone gives two records
// with no link, and the watch then names only the priority order.
[[noreturn]] void one_thread_holds_both_rewound_ends() {
    Pipe pipe{};
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    auto [left_end, right_end] = s::mint_test_channel<s::End>(ctx, LeftEnd{::fixy::some(::fixy::to(pipe))},
                                                              RightEnd{::fixy::some(::fixy::to(pipe))})
                                     .expect("the watch has a record for each end");
    auto [left_again, right_again] =
        s::HandleFactory::rewind_channel<LeftProto, void>(std::move(left_end), std::move(right_end))
            .expect("the watch has a record for each end");
    auto right_done = std::move(right_again).send(Ping{1}, [](RightEnd const&, Ping&) noexcept { return false; });
    std::move(right_done).detach(s::detach_reason::TestInstrumentation{});
    std::move(left_again).detach(s::detach_reason::TestInstrumentation{});
    ::fixy::fatal("the watch let a thread wait on a rewound end while it held the other end");
}

// Two forked sessions, each run from its own thread.  Each right body
// gives its endpoint to the left body of the other session.  Each left
// body then waits on its own session for the message that its partner's
// thread would send only after its own wait ends.  Each right body releases
// its endpoint to the tracked policy before it gives the endpoint away.
struct CycleRightA;
struct CycleRightB;
using CycleHeadA =
    s::detail::forked_head_t<s::dual_of_t<LeftProto>, RightEnd, s::DefaultAbandonmentPolicy, CycleRightA, RightCtx>;
using CycleHeadB =
    s::detail::forked_head_t<s::dual_of_t<LeftProto>, RightEnd, s::DefaultAbandonmentPolicy, CycleRightB, RightCtx>;
using CycleTrackedA = decltype(s::HandleFactory::release(std::declval<RightCtx const&>(), std::declval<CycleHeadA>()));
using CycleTrackedB = decltype(s::HandleFactory::release(std::declval<RightCtx const&>(), std::declval<CycleHeadB>()));
using CycleDoneA =
    decltype(std::declval<CycleTrackedA>().send(Ping{}, [](RightEnd const&, Ping&) noexcept { return true; }));
using CycleDoneB =
    decltype(std::declval<CycleTrackedB>().send(Ping{}, [](RightEnd const&, Ping&) noexcept { return true; }));

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[cycle-endpoint](loan-key-static, static-borrow, static-linear): the attack moves a session handle through a global slot")
Slot<CycleTrackedA> g_cycle_endpoint_a;
Slot<CycleTrackedB> g_cycle_endpoint_b;
Slot<CycleDoneA> g_cycle_done_a;
Slot<CycleDoneB> g_cycle_done_b;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

struct CycleRightA {
    template <typename Head, typename Brand, typename Ctx>
    CycleDoneA operator()(Head head, perm::WriteView<attack_tags::Right, Brand> const&, Ctx const& ctx) noexcept {
        g_cycle_endpoint_a.put(s::HandleFactory::release(ctx, std::move(head)));
        return g_cycle_done_a.take("session A's right body, for its End handle");
    }
};
struct CycleRightB {
    template <typename Head, typename Brand, typename Ctx>
    CycleDoneB operator()(Head head, perm::WriteView<attack_tags::Right2, Brand> const&, Ctx const& ctx) noexcept {
        g_cycle_endpoint_b.put(s::HandleFactory::release(ctx, std::move(head)));
        return g_cycle_done_b.take("session B's right body, for its End handle");
    }
};

// Session A's left end holds session B's right endpoint, and the other
// way round.  Each waits on its own receive first.
struct CycleLeftA {
    template <typename Head, typename Brand>
    auto operator()(Head head, perm::WriteView<attack_tags::Left, Brand> const&, auto const&) noexcept {
        CycleTrackedB other = g_cycle_endpoint_b.take("session A's left body, for session B's endpoint");
        auto [ping, done] = receive_ping<Receive::Polling>(std::move(head), "A recv");
        g_cycle_done_b.put(std::move(other).send(Ping{ping.value}, [](RightEnd const& e, Ping& p) noexcept {
            put(pipe_of(e.pipe).to_left, p.value);
            return true;
        }));
        return std::move(done);
    }
};
struct CycleLeftB {
    template <typename Head, typename Brand>
    auto operator()(Head head, perm::WriteView<attack_tags::Left2, Brand> const&, auto const&) noexcept {
        CycleTrackedA other = g_cycle_endpoint_a.take("session B's left body, for session A's endpoint");
        auto [ping, done] = receive_ping<Receive::Polling>(std::move(head), "B recv");
        g_cycle_done_a.put(std::move(other).send(Ping{ping.value}, [](RightEnd const& e, Ping& p) noexcept {
            put(pipe_of(e.pipe).to_left, p.value);
            return true;
        }));
        return std::move(done);
    }
};

[[noreturn]] void two_forked_sessions_in_a_cycle() {
    Pipe pipe_a{};
    Pipe pipe_b{};
    const BgCtx ctx{eff::testing::bg()};
    std::jthread run_a{[&] {
        auto back = s::mint_forked_channel<LeftProto, attack_tags::Left, attack_tags::Right>(
            ctx, perm::mint_permission_root<attack_tags::Whole>(), LeftEnd{::fixy::some(::fixy::to(pipe_a))},
            RightEnd{::fixy::some(::fixy::to(pipe_a))}, CycleLeftA{}, CycleRightA{});
        ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    }};
    std::jthread run_b{[&] {
        auto back = s::mint_forked_channel<LeftProto, attack_tags::Left2, attack_tags::Right2>(
            ctx, perm::mint_permission_root<attack_tags::Whole2>(), LeftEnd{::fixy::some(::fixy::to(pipe_b))},
            RightEnd{::fixy::some(::fixy::to(pipe_b))}, CycleLeftB{}, CycleRightB{});
        ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    }};
    run_a.join();
    run_b.join();
    std::_Exit(kSilentExit);
}

// ── The priority order ───────────────────────────────────────────────
//
// A thread that waits on a session while it holds another session whose
// priority is not lower breaks the order of fixy/session/Watch.h, and the
// watch refuses the wait before the thread waits.  The other order is
// admitted.  Each Resource states its priority, and the read finds
// nothing on its first call, so the handle waits.

struct LowWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    static constexpr s::watch::priority session_priority = s::watch::priority::lowest;
    int value = 7;
};
struct HighWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    static constexpr s::watch::priority session_priority{1};
    int value = 7;
};

// A read that finds nothing on its first call and the value after it.
struct LateRead {
    int calls = 0;

    template <typename Wire>
    [[nodiscard]] ::fixy::Option<int> operator()(Wire& wire) noexcept {
        if (calls++ == 0) return ::fixy::none;
        return ::fixy::some(wire.value);
    }
};

using OneRead = s::Recv<int, s::End>;

// Waits on the low session while it holds the high one.
[[noreturn]] void wait_low_while_holding_high() {
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    auto high = s::mint_session<OneRead>(ctx, HighWire{});
    auto low = s::mint_session<OneRead>(ctx, LowWire{});
    auto [low_value, low_done] = std::move(low).recv(LateRead{});
    (void)std::move(low_done).close();
    std::move(high).detach(s::detach_reason::TestInstrumentation{});
    std::_Exit(low_value == 7 ? kSilentExit : kCorrectExit);
}

// Waits on the high session while it holds the low one.
[[noreturn]] void wait_high_while_holding_low() {
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    auto low = s::mint_session<OneRead>(ctx, LowWire{});
    auto high = s::mint_session<OneRead>(ctx, HighWire{});
    auto [high_value, high_done] = std::move(high).recv(LateRead{});
    (void)std::move(high_done).close();
    auto [low_value, low_done] = std::move(low).recv(LateRead{});
    (void)std::move(low_done).close();
    std::_Exit(high_value == 7 && low_value == 7 ? kCorrectExit : kSilentExit);
}

// ── The cancellation path racing a send ──────────────────────────────
//
// The left side runs under check::Cancel and drops its handle at once.
// The right side sends a Ping at the same time and then waits for the
// Pong.  The right side must see the cancellation and stop within the
// deadline, every time.  The Ping it sent is discarded, which is the
// affine design: a message to a cancelled endpoint is lost.
[[noreturn]] void cancellation_races_a_send() {
    using LeftSide = s::Recv<Ping, s::Send<Pong, s::End>>;
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    int discarded = 0;
    for (int round = 0; round < 200; ++round) {
        Pipe pipe{};
        std::jthread left{[&pipe] {
            const ::fixy::TestRunnerCtx left_ctx{eff::testing::test()};
            auto handle =
                s::mint_session<LeftSide, s::check::Cancel>(left_ctx, LeftEnd{::fixy::some(::fixy::to(pipe))});
            (void)handle;
        }};
        auto right = s::mint_session<s::dual_of_t<LeftSide>>(ctx, RightEnd{::fixy::some(::fixy::to(pipe))});
        auto waits = std::move(right).send(Ping{round}, [](RightEnd const& e, Ping& p) noexcept {
            put(pipe_of(e.pipe).to_left, p.value);
            return true;
        });
        const auto deadline = std::chrono::steady_clock::now() + kAttackDeadline;
        for (;;) {
            if (pipe_of(waits.resource().pipe).to_right.full.load_acquire()) {
                std::fprintf(stderr, "[attack] a cancelled left side sent a Pong\n");
                std::_Exit(kSilentExit);
            }
            if (pipe_of(waits.resource().pipe).left_cancelled.load_acquire()) {
                std::move(waits).detach(s::detach_reason::AsyncCancellation{});
                break;
            }
            if (std::chrono::steady_clock::now() > deadline)
                deadlock_detected("the right side, for a Pong or a cancel");
            std::this_thread::yield();
        }
        left.join();
        if (pipe.to_left.full.load_acquire()) ++discarded;
    }
    std::fprintf(stderr, "[attack] cancellation raced 200 sends: every one stopped, %d Pings were discarded\n",
                 discarded);
    std::_Exit(kCorrectExit);
}

// ── A hot path that waits in a receive ───────────────────────────────
//
// A hot binding that holds a handle at a receive waits in the transport,
// and the transport can wait in the kernel.  Collision rule W003 refuses
// the binding until it states its wait strategy.  With a stated spin the
// binding is admitted, and with a stated kernel wait W001 refuses it.
template <class... Wait>
constexpr const ::fixy::collision::binding_verdict& HotHoldsRecv =
    ::fixy::collision::pack_verdict_v<::fixy::atom::regime::hot, ::fixy::atom::cost_constant,
                                      ::fixy::atom::refined_with<attack_tags::hot_invariant>, ::fixy::atom::as_public,
                                      ::fixy::atom::session::live_handle<s::Recv<Ping, s::End>>, Wait...>;
static_assert(!HotHoldsRecv<>.admits(W003) && !HotHoldsRecv<>.is_valid(),
              "a hot binding that holds a handle at a receive and states no wait is refused");
static_assert(HotHoldsRecv<::fixy::atom::sync::spin_pause>.is_valid(), "a stated spin is the hot-path wait");
static_assert(!HotHoldsRecv<::fixy::atom::sync::park>.admits(W001), "a stated kernel wait is refused by W001");

// ── The runner ───────────────────────────────────────────────────────

struct attack_case {
    std::string_view const name;
    Outcome const expected;
    void (*const run)();
};

constexpr attack_case kAttacks[] = {
    {"drop_by_early_return", Outcome::Caught, drop_by_early_return},
    {"drop_by_optional_reset", Outcome::Caught, drop_by_optional_reset},
    {"drop_by_vector_clear", Outcome::Caught, drop_by_vector_clear},
    {"drop_by_unique_ptr_reset", Outcome::Caught, drop_by_unique_ptr_reset},
    {"drop_by_variant_reassign", Outcome::Caught, drop_by_variant_reassign},
    {"drop_by_move_only_function", Outcome::Caught, drop_by_move_only_function},
    {"drop_on_thread_exit", Outcome::Caught, drop_on_thread_exit},
    {"static_handle_at_exit", Outcome::Caught, static_handle_at_exit},
    {"assign_over_a_live_handle", Outcome::Caught, assign_over_a_live_handle},
    {"use_after_move", Outcome::Caught, use_after_move},
    {"close_twice", Outcome::Caught, close_twice},
    {"read_resource_after_move", Outcome::Caught, read_resource_after_move},
    {"view_a_moved_from_handle", Outcome::Caught, view_a_moved_from_handle},
    {"coroutine_destroyed_before_resume", Outcome::Caught, coroutine_destroyed_before_resume},
    {"leak_global_new_then_exit", Outcome::Caught, leak_global_new_then_exit},
    {"leak_released_holder_then_exit", Outcome::Caught, leak_released_holder_then_exit},
    {"leak_coroutine_frame_then_exit", Outcome::Caught, leak_coroutine_frame_then_exit},
    {"quick_exit_with_static_handle", Outcome::Caught, quick_exit_with_static_handle},
    {"one_thread_holds_both_ends_after_fork", Outcome::Caught, one_thread_holds_both_ends_after_fork},
    {"one_thread_holds_both_ends_declared_wait", Outcome::Caught, one_thread_holds_both_ends_declared_wait},
    {"two_forked_sessions_in_a_cycle", Outcome::Caught, two_forked_sessions_in_a_cycle},
    {"wait_low_while_holding_high", Outcome::Caught, wait_low_while_holding_high},
    {"wait_high_while_holding_low", Outcome::Correct, wait_high_while_holding_low},
    {"swap_two_live_handles", Outcome::Correct, swap_two_live_handles},
    {"self_move_through_two_names", Outcome::Correct, self_move_through_two_names},
    {"cancellation_races_a_send", Outcome::Correct, cancellation_races_a_send},
    {"leak_then_skip_exit_hooks", Outcome::Silent, leak_then_skip_exit_hooks},
    {"detach_with_a_false_reason", Outcome::Silent, detach_with_a_false_reason},
    {"off_policy_drop", Outcome::Silent, off_policy_drop},
    {"off_policy_use_after_move", Outcome::Silent, off_policy_use_after_move},
};

// Every attack that succeeds has a ledger row, and every ledger row
// names an attack that is expected to succeed.
[[nodiscard]] consteval bool ledger_matches_the_campaign() noexcept {
    for (const attack_case& attack : kAttacks) {
        const bool succeeds = attack.expected == Outcome::Silent || attack.expected == Outcome::Deadlock;
        bool listed = false;
        for (const limitation_row& row : known_limitations) {
            if (row.attack == attack.name) listed = true;
        }
        if (succeeds != listed) return false;
    }
    for (const limitation_row& row : known_limitations) {
        bool found = false;
        for (const attack_case& attack : kAttacks) {
            if (attack.name == row.attack) found = true;
        }
        if (!found || row.breaks.empty()) return false;
    }
    return true;
}
static_assert(ledger_matches_the_campaign(),
              "the ledger and the campaign disagree: a successful attack has no row, or a row names no successful "
              "attack");

// A child that ends on a signal writes a core dump, and the parent waits until
// the kernel completes it.  The test launcher (utils/assay/loop/teststep.py)
// gives the test a soft core limit of 1 byte, and each child gets that limit,
// so no child writes a core dump under ctest.  The parent refuses a core dump
// that the limit could stop, because each dump costs approximately 0.2 s and
// the slow path must not come back in silence.  A run with
// CRUCIBLE_TEST_CORES=keep asks for the cores, and a hard limit of 0 cannot
// become 1 byte, so the parent accepts a core dump in those two runs.
void refuse_core_dump(os::ChildEnd const& end) noexcept {
    if (end.kind != os::ChildEndKind::signaled || !end.has_core_dump) return;
    ::rlimit core_limit{};
    const bool can_stop = ::getrlimit(RLIMIT_CORE, &core_limit) == 0 && core_limit.rlim_max >= 1;
    const char* const cores = std::getenv("CRUCIBLE_TEST_CORES");
    const bool keeps_cores = cores != nullptr && std::string_view{cores} == "keep";
    if (can_stop && !keeps_cores) {
        std::fprintf(stderr,
                     "an attack child wrote a core dump.  Run the test through ctest, whose launcher sets a soft core "
                     "limit of 1 byte, or set CRUCIBLE_TEST_CORES=keep to keep the cores\n");
        std::_Exit(2);
    }
}

// Runs an attack in a child of the child door, and gives the report of its
// end.  An error of the door ends the test.
[[nodiscard]] fp::ChildReport run_attack(::fixy::TestRunnerCtx const& test, void (*attack)()) {
    fp::Child child = fp::spawn_child(test, attack).expect("the test starts the child of an attack");
    return fp::wait(std::move(child)).expect("the test waits for the child of an attack");
}

// The signal that ended the child, or zero when no signal ended it.
[[nodiscard]] int end_signal_of(fp::ChildReport const& report) noexcept {
    const os::ChildEnd end = report.end();
    return end.kind == os::ChildEndKind::signaled ? int{end.number} : 0;
}

// An attack that the policy catches ends the process, so it runs in a child
// that the parent observes.  The parent writes the standard error of the
// child to its own, so the log keeps the diagnostics of each attack.
[[nodiscard]] Outcome run_in_child(::fixy::TestRunnerCtx const& test, void (*attack)()) {
    const fp::ChildReport report = run_attack(test, attack);
    ::fixy::report(::fixy::Sink::Err, "{}", report.output());
    refuse_core_dump(report.end());
    if (end_signal_of(report) != 0) return Outcome::Caught;
    if (report.is_exit_with(kDeadlockExit)) return Outcome::Deadlock;
    if (report.is_exit_with(kCorrectExit)) return Outcome::Correct;
    if (report.is_exit_with(kSilentExit)) return Outcome::Silent;
    ::fixy::fatal("an attack exited with code {}, which names no outcome", unsigned{report.end().number});
}

// ── The report at a fatal signal ─────────────────────────────────────
//
// Each case below ends the process on a signal that runs no exit hook.
// The report of the child door holds the standard error of the child, and
// the parent checks that the child did not exit cleanly and that the watch
// reported the live session.  Under AddressSanitizer a fault ends with the exit code of
// the sanitizer instead of the signal, so the check asks for a non-clean
// end and not for one signal.

[[noreturn]] void leak_then_abort() {
    [[maybe_unused]] auto* leaked = ::new FreshHandle{fresh()};
    std::abort();
}

[[noreturn]] void leak_then_segv() {
    [[maybe_unused]] auto* leaked = ::new FreshHandle{fresh()};
    static_cast<void>(std::raise(SIGSEGV));
    std::_Exit(kSilentExit);
}

[[noreturn]] void leak_then_bus_error() {
    [[maybe_unused]] auto* leaked = ::new FreshHandle{fresh()};
    static_cast<void>(std::raise(SIGBUS));
    std::_Exit(kSilentExit);
}

[[noreturn]] void leak_then_floating_point_error() {
    [[maybe_unused]] auto* leaked = ::new FreshHandle{fresh()};
    static_cast<void>(std::raise(SIGFPE));
    std::_Exit(kSilentExit);
}

// The recursion below grows the stack until the guard page below the stack
// stops the thread with SIGSEGV.  The store after the call keeps each frame,
// so no optimization makes the recursion a loop.  The process never gets to
// the limit, and the limit prevents a warning about a recursion with no end.
// ThreadSanitizer keeps a shadow call stack of a fixed size for each thread,
// and a recursion through the 8 MiB of the main stack fills it before the
// stack: the fault is then inside the runtime of the sanitizer.  So the
// recursion has no instrumentation of ThreadSanitizer.
volatile std::uint64_t overflow_sink = 0;
volatile std::uint64_t overflow_limit = ~std::uint64_t{0};

[[gnu::noinline, gnu::no_sanitize_thread]] std::uint64_t overflow_stack(std::uint64_t depth) noexcept {
    volatile std::uint64_t frame = depth;
    if (depth == overflow_limit) return depth;
    const std::uint64_t below = overflow_stack(depth + 1);
    overflow_sink = frame;
    return below + frame;
}

// A live session, and an overflow of the stack of the main thread.  The
// overflowed stack has no space for the frame of the handler, so the handler
// runs only on the alternate signal stack of the thread.
[[noreturn]] void live_session_then_stack_overflow() {
    auto handle = fresh();
    static_cast<void>(overflow_stack(0));
    fixy::unreachable();
}

// The same overflow on a thread that the thread door of the base starts.
[[noreturn]] void live_session_then_stack_overflow_on_base_thread() {
    auto overflow = []() noexcept {
        auto handle = fresh();
        static_cast<void>(overflow_stack(0));
    };
    BgCtx const ctx{eff::testing::bg()};
    fixy::thread::ThreadOptions const options{.stack_bytes = std::size_t{256} << 10};
    static_cast<void>(fixy::thread::run_joined(ctx, options, std::move(overflow)));
    fixy::unreachable();
}

// No session is live when the process aborts, so the report stays empty.
[[noreturn]] void abort_with_no_live_session() {
    auto handle = fresh();
    std::move(handle).detach(s::detach_reason::TestInstrumentation{});
    std::abort();
}

// True when the standard error of the child holds text.
[[nodiscard]] bool output_holds(fp::ChildReport const& report, ::fixy::TextView text) noexcept {
    return ::fixy::find(report.output(), text).is_some();
}

[[nodiscard]] ::fixy::TextView yes_or_no(bool is_true) noexcept {
    return is_true ? ::fixy::TextView{"yes"} : ::fixy::TextView{"no"};
}

// A case of the report at a fatal signal.  expected_signal is the signal that
// must end the child, or zero when the case does not check the signal.  The
// sanitizer options of the test in test/fixy/CMakeLists.txt keep the deadly
// signal handlers of the sanitizers out, so the previous action of SIGSEGV is
// the default action in each build.
// is_reported_under_emulator is false for a case whose report qemu user mode
// does not give: it ends an overflowed thread of the thread door with SIGSEGV
// and runs no handler of the base there.  Under the emulator such a case then
// expects no report.  On a real kernel each case expects its report.
struct signal_case {
    ::fixy::TextView const name;
    bool const expects_report;
    int const expected_signal;
    void (*const run)();
    bool const is_reported_under_emulator = true;
};

constexpr signal_case kSignalCases[] = {
    {"leak_then_abort", true, 0, leak_then_abort},
    {"leak_then_segv", true, 0, leak_then_segv},
    {"leak_then_bus_error", true, 0, leak_then_bus_error},
    {"leak_then_floating_point_error", true, 0, leak_then_floating_point_error},
    {"live_session_then_stack_overflow", true, SIGSEGV, live_session_then_stack_overflow},
    {"live_session_then_stack_overflow_on_base_thread", true, SIGSEGV, live_session_then_stack_overflow_on_base_thread,
     false},
    {"abort_with_no_live_session", false, 0, abort_with_no_live_session},
};

// True when the test runs under the emulator of a cross build, qemu user mode.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

constexpr ::fixy::TextView kSignalReport{"LIVE PROTOCOL AT A FATAL SIGNAL"};

[[nodiscard]] int run_signal_cases(::fixy::TestRunnerCtx const& test) {
    int failures = 0;
    for (const signal_case& entry : kSignalCases) {
        const fp::ChildReport report = run_attack(test, entry.run);
        refuse_core_dump(report.end());
        const int end_signal = end_signal_of(report);
        const bool has_report = output_holds(report, kSignalReport) && output_holds(report, "live endpoint");
        const bool has_expected_end = entry.expected_signal == 0 || end_signal == entry.expected_signal;
        const bool expects_report = entry.expects_report && (entry.is_reported_under_emulator || !kIsUnderEmulator);
        const bool is_expected = !report.is_exit_with(0) && has_report == expects_report && has_expected_end;
        ::fixy::report(::fixy::Sink::Err, "[signal] {} report {} signal {} {}\n", entry.name, yes_or_no(has_report),
                       end_signal, is_expected ? ::fixy::TextView{"as expected"} : ::fixy::TextView{"UNEXPECTED"});
        if (!is_expected) {
            ++failures;
            ::fixy::report(::fixy::Sink::Err, "  child output:\n{}\n", report.output());
        }
    }
    return failures;
}

// ── A word that the protocol does not accept ─────────────────────────
//
// A peer that sends a label word this position does not accept ends the
// process.  The child's standard error names the refusal, the word and the
// protocol, so the end is never a bare abort.

using HearsHello = s::Recv<s::PeerMsg<attack_tags::Speaker, attack_tags::Hello, void>, s::End>;
using TwoWays = s::Offer<s::Recv<int, s::End>, s::Recv<long, s::End>>;

// The word 7 names no label of either protocol below.
constexpr s::LabelWord kForeignWord{7};

[[noreturn]] void keyed_recv_reads_a_foreign_label_word() {
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    auto handle = s::mint_session<HearsHello>(ctx, Wire{});
    auto at_end = std::move(handle).recv(
        [](Wire&) noexcept -> ::fixy::Option<s::LabelWord> { return ::fixy::some(kForeignWord); });
    static_cast<void>(std::move(at_end).close());
    ::fixy::fatal("the keyed reception took a word that is not the label word of its message");
}

[[noreturn]] void offer_reads_a_word_that_names_no_branch() {
    const ::fixy::TestRunnerCtx ctx{eff::testing::test()};
    auto handle = s::mint_session<TwoWays>(ctx, Wire{});
    std::move(handle).branch(
        [](Wire&) noexcept -> ::fixy::Option<s::LabelWord> { return ::fixy::some(kForeignWord); },
        [](auto branch) noexcept { std::move(branch).detach(s::detach_reason::TestInstrumentation{}); });
    ::fixy::fatal("the Offer took a word that names none of its branches");
}

// ── Which check refused a wait or a word ─────────────────────────────
//
// The priority order refuses each wait below before the thread waits, so
// the deadlock detector never runs for them.  The handle refuses each word
// below that its position does not accept.  The child's standard error
// names the check that refused the wait or the word.

struct wait_refusal_case {
    ::fixy::TextView const name;
    ::fixy::TextView const diagnostic;
    void (*const run)();
};

constexpr wait_refusal_case kWaitRefusals[] = {
    {"one_thread_holds_both_ends_after_fork", "[Wait_On_Held_Peer]", one_thread_holds_both_ends_after_fork},
    {"one_thread_holds_both_ends_declared_wait", "[Wait_On_Held_Peer]", one_thread_holds_both_ends_declared_wait},
    {"one_thread_holds_both_rewound_ends", "[Wait_On_Held_Peer]", one_thread_holds_both_rewound_ends},
    {"two_forked_sessions_in_a_cycle", "[Wait_Breaks_Priority_Order]", two_forked_sessions_in_a_cycle},
    {"wait_low_while_holding_high", "[Wait_Breaks_Priority_Order]", wait_low_while_holding_high},
    {"keyed_recv_reads_a_foreign_label_word", "[Keyed_Label_Word_Mismatch]: a keyed reception read the word 7",
     keyed_recv_reads_a_foreign_label_word},
    {"offer_reads_a_word_that_names_no_branch",
     "[Word_Names_No_Branch]: an Offer read the word 7, which names none of its 2 branches",
     offer_reads_a_word_that_names_no_branch},
};

[[nodiscard]] int run_wait_refusals(::fixy::TestRunnerCtx const& test) {
    int failures = 0;
    for (const wait_refusal_case& entry : kWaitRefusals) {
        const fp::ChildReport report = run_attack(test, entry.run);
        refuse_core_dump(report.end());
        const bool names_the_check = output_holds(report, entry.diagnostic);
        const bool is_expected =
            !report.is_exit_with(0) && names_the_check && !output_holds(report, "DEADLOCK ACROSS SESSIONS");
        ::fixy::report(::fixy::Sink::Err, "[wait] {} {}\n", entry.name,
                       is_expected ? ::fixy::TextView{"refused, and the text names the check"}
                                   : ::fixy::TextView{"UNEXPECTED"});
        if (!is_expected) {
            ++failures;
            ::fixy::report(::fixy::Sink::Err, "  child output:\n{}\n", report.output());
        }
    }
    return failures;
}

[[nodiscard]] const char* outcome_name(Outcome outcome) noexcept {
    switch (outcome) {
        case Outcome::Caught:
            return "caught";
        case Outcome::Silent:
            return "silent";
        case Outcome::Deadlock:
            return "deadlock";
        case Outcome::Correct:
            return "correct";
        default:
            return "unknown";
    }
}

}  // namespace

int main() {
    // The hooks give the report at exit and at a fatal signal, and each child
    // of a case inherits them.
    [[maybe_unused]] const s::watch::WatchHooks hooks =
        s::watch::mint_watch_hooks(fixy::ColdInitCtx{eff::testing::init()});
    const ::fixy::TestRunnerCtx test{eff::testing::test()};
    std::fprintf(stderr, "[expected] the attack campaign below prints diagnostics from child processes\n");
    int failures = 0;
    std::size_t caught = 0;
    std::size_t drop_routes = 0;
    for (const attack_case& attack : kAttacks) {
        const Outcome seen = run_in_child(test, attack.run);
        std::fprintf(stderr, "[attack] %-40.*s expected %-8s seen %s\n", static_cast<int>(attack.name.size()),
                     attack.name.data(), outcome_name(attack.expected), outcome_name(seen));
        // The measure counts the routes that run under the default policy.
        // The two check::Off attacks measure the hatch, not the policy.
        const bool under_default_policy = !attack.name.starts_with("off_policy");
        if (under_default_policy && (attack.expected == Outcome::Caught || attack.expected == Outcome::Silent)) {
            ++drop_routes;
            if (seen == Outcome::Caught) ++caught;
        }
        if (seen != attack.expected) {
            ++failures;
            if (attack.expected == Outcome::Silent || attack.expected == Outcome::Deadlock) {
                std::fprintf(stderr, "  the attack no longer succeeds: remove its ledger row and lower the ceiling\n");
            } else {
                std::fprintf(stderr, "  the attack now succeeds: this is a new gap in the discipline\n");
            }
        }
    }
    std::fprintf(stderr, "[attack] the default policy caught %zu of %zu drop and reuse routes\n", caught, drop_routes);
    failures += run_signal_cases(test);
    failures += run_wait_refusals(test);
    return failures == 0 ? 0 : 1;
}
