// The start and the end of the sense hub on a thread (crucible/perf/SenseHubStart.h).

#include <crucible/perf/SenseHub.h>
#include <crucible/perf/SenseHubStart.h>

#include <crucible/perf/detail/BpfHub.h>

#include "SenseHubState.h"

#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/concurrent/ParkWord.h>
#include <fixy/handle/ProofCell.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Process.h>
#include <foundation/NoObject.h>
#include <foundation/Transfer.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace crucible::perf {

namespace {

// The brand and the context of the thread of a worker: the load row of a background thread.
struct HubWorkerThread final {};
using HubWorkerCtx = ::foundation::effects::child_context_t<::fixy::BgLoadCtx, HubWorkerThread>;

// The name of the thread of a start in a line on stderr.
constexpr ::fixy::TextView kStartThread = "the thread of the start";

}  // namespace

namespace detail {

// The work that the thread of a worker does on the state of a hub.
enum class HubWork : std::uint8_t {
    // The attach of each program and the mapping of the counters.  The state then waits for
    // the wish of the handle.
    attach = 1,
    // The end of the state.
    end,
};

// How far the thread of a worker is.
enum class HubStage : std::uint32_t {
    working = 1,
    // Each program is attached, and the worker holds the whole state.
    attached,
    // The kernel refused the attach, and the thread ends the state.
    refused,
    // The thread ended the state.
    over,
};

// What the handle of a start wants with the state.
enum class HubWish : std::uint32_t {
    // The handle did not say it yet.
    open = 1,
    // Its wait takes the state.
    take,
    // The start is given up, so the thread ends the state.
    leave,
};

// The state of a hub, and one thread that does one work on it.
//
// The state holds handles of descriptors, and a handle stays on its thread, because a borrow
// of it can be inside of a call there (fixy/os/Handle.h).  So the state does not move to the
// thread and back.  It is a private part of this class, and the class orders who touches it:
//   1. Before the start of the thread, only the caller.
//   2. Then only the thread, until it puts a whole state back and tells the stage attached.
//   3. Then the wish decides.  With take, the caller touches the state after the join.  With
//      leave, the thread takes it again and ends it.
// At each change no borrow of a handle is open, because each one lives inside of one call of
// the hub.  So the class states synchronized{} (foundation/Transfer.h).  The doors of the
// caller that touch the state take its key.
class[[= ::foundation::transfer::synchronized{}]] HubWorker final {
public:
    explicit HubWorker(::fixy::concurrent::ParkSeed seed) noexcept : wish_park_{seed}, stage_park_{seed} {}
    HubWorker(HubWorker const&) = delete("the thread borrows its worker at one address");
    HubWorker& operator=(HubWorker const&) = delete("the thread borrows its worker at one address");
    HubWorker(HubWorker&&) = delete("the thread borrows its worker at one address");
    HubWorker& operator=(HubWorker&&) = delete("the thread borrows its worker at one address");
    ~HubWorker() = default;

    // The key of the caller, which stays on its thread.
    class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] Key final {
        Key() noexcept {}
        friend class HubWorker;

    public:
        Key(Key const&) = delete("a key names the one caller of the worker");
        Key& operator=(Key const&) = delete("a key names the one caller of the worker");
        ~Key() = default;
    };

    // Gives the key.  A claim door: one atomic exchange gives the key to one thread for the
    // life of the worker, and a second claim ends the process.
    [[nodiscard]] Key claim() noexcept {
        if (is_claimed_.exchange_acq_rel(true)) ::fixy::fatal("a second claim of the key of a hub worker");
        return Key{};
    }

    // Starts the thread, which does work on state.  A refused start leaves the state here.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::foundation::os::Errno>
    start(Key& key, ::fixy::InitLoadCtx const& ctx, HubWork work, HeldHubState state, HubReports reports) noexcept {
        put_state_(key, std::move(state));
        work_ = work;
        reports_ = reports;
        caller_ = ::fixy::process::current_thread(ctx);
        return ::fixy::thread::mint_owner_thread<&HubWorker::thread_, &HubWorker::request_stop_>(
            ctx, ::fixy::thread::ThreadOptions{.name = "sense-hub"}, *this,
            [](HubWorker& worker) noexcept { worker.run_(); });
    }

    // Waits for the attach, and gives the whole state.  No value means that the kernel refused
    // the attach.  The thread then still ends the state, and the call does not wait for that.
    //
    // Only the thread of the start can wait.  The look at the calls in progress leaves its
    // call out, because that call ends before this one returns (LoadThreads).
    [[nodiscard]] HeldHubState take(Key& key, ::fixy::InitLoadCtx const& ctx) noexcept {
        if (::fixy::process::current_thread(ctx) != caller_) [[unlikely]] {
            ::fixy::fatal("a wait for a sense hub on another thread than the one of its start");
        }
        make_wish_(HubWish::take);
        auto const has_stage = [this]() noexcept { return stage_.load_acquire() != HubStage::working; };
        while (!has_stage())
            static_cast<void>(stage_park_.park_unless(ctx, has_stage));
        if (stage_.load_acquire() != HubStage::attached) return ::fixy::none;
        thread_.stop_and_join();
        return take_state_(key);
    }

    // Tells the thread that no wait comes, so it ends the state.
    void leave(Key& /*key*/) noexcept { make_wish_(HubWish::leave); }

    // Waits for the end of the thread.
    void finish(Key& /*key*/) noexcept { thread_.stop_and_join(); }

    // True in a child of a fork, whose copy of the worker has no thread: it runs only in the
    // parent.
    [[nodiscard]] bool is_of_the_parent() const noexcept {
        return thread_.holds_thread() && !thread_.holds_running_thread();
    }

    // True when the attach is at its end, and for a worker of the parent.
    [[nodiscard]] bool has_worked() const noexcept {
        return is_of_the_parent() || stage_.load_acquire() != HubStage::working;
    }

    // True when the end of the worker waits for nothing.
    [[nodiscard]] bool is_over() const noexcept {
        return !thread_.holds_running_thread() || stage_.load_acquire() == HubStage::over;
    }

private:
    void make_wish_(HubWish wish) noexcept {
        wish_.store_release(wish);
        wish_park_.notify();
    }
    void tell_(HubStage stage) noexcept {
        stage_.store_release(stage);
        stage_park_.notify();
    }
    void put_state_(Key const& key, HeldHubState state) noexcept {
        state_.with(key, [&state](HeldHubState& held) noexcept { held = std::move(state); });
    }
    [[nodiscard]] HeldHubState take_state_(Key const& key) noexcept {
        return state_.with(key, [](HeldHubState& held) noexcept -> HeldHubState { return std::move(held); });
    }

    // Runs on the thread, with a key of its own: the class orders the two (its header).  The
    // state is on the frame of the thread while the thread works on it.  So a child of a fork
    // finds a whole state here or none, and its copy of the worker ends no state that the
    // thread writes.
    void run_() noexcept {
        HubWorkerCtx const ctx{
            ::foundation::effects::host::BackgroundOwner::mint_background_context<HubWorkerThread>()};
        Key const key{};
        HeldHubState held = take_state_(key);
        if (work_ == HubWork::attach) {
            auto [is_attached, state] =
                ::fixy::with_mut(std::move(held).expect("the start gave a state to its thread"),
                                 [&ctx, reports = reports_, caller = caller_](HubState& loaded) noexcept {
                                     return attach_hub_programs(loaded, ctx, reports, caller);
                                 });
            held = ::fixy::some(std::move(state));
            if (is_attached) {
                put_state_(key, std::move(held));
                tell_(HubStage::attached);
                if (wait_for_the_wish_(ctx) == HubWish::take) return;
                held = take_state_(key);
            } else {
                tell_(HubStage::refused);
            }
        }
        held = ::fixy::none;
        tell_(HubStage::over);
    }

    // The wish of the handle, after a sleep until it is there.
    [[nodiscard]] HubWish wait_for_the_wish_(HubWorkerCtx const& ctx) const noexcept {
        auto const has_wish = [this]() noexcept { return wish_.load_acquire() != HubWish::open; };
        while (!has_wish())
            static_cast<void>(wish_park_.park_unless(ctx, has_wish));
        return wish_.load_acquire();
    }

    // Runs before each join, on the thread of the join.  A worker that ends with no wish leaves
    // its state to the thread, so the join does not wait for a wish that never comes.
    void request_stop_() noexcept {
        if (wish_.load_acquire() == HubWish::open) make_wish_(HubWish::leave);
    }

    ::fixy::handle::ProofCell<HeldHubState, Key> state_{HeldHubState{}};
    HubWork work_ = HubWork::attach;
    HubReports reports_{};
    // The thread that started the work and waits for its end.
    ::fixy::process::ThreadId caller_{};
    ::fixy::Atomic<bool> is_claimed_{false};
    // The caller writes the wish and the thread sleeps for it, and the other way for the stage.
    ::fixy::Atomic<HubWish> wish_{HubWish::open};
    ::fixy::Atomic<HubStage> stage_{HubStage::working};
    ::fixy::concurrent::ParkWord wish_park_;
    ::fixy::concurrent::ParkWord stage_park_;
    // The last member, so it joins first.
    ::fixy::thread::OwnerThread<HubWorker> thread_{};
};

// The part of a handle on the heap: the worker, and the key of its caller.
struct HubJob final {
    explicit HubJob(::fixy::concurrent::ParkSeed seed) noexcept : worker{seed}, key{worker.claim()} {}

    HubWorker worker;
    HubWorker::Key key;
};

struct HubThreadDoor final : ::foundation::NoObject<HubThreadDoor> {
    using Job = ::fixy::Box<HubJob, ::fixy::HandedOn>;

    // The job whose thread does work on state, and the error of a thread that did not start.
    // Then the state stays in the job and ends with it.
    [[nodiscard]] static ::fixy::Record<::fixy::Option<::foundation::os::Errno>, Job>
    start(::fixy::InitLoadCtx const& ctx, HubWork work, HeldHubState state, HubReports reports) noexcept {
        // A park is rare and long here, so each side takes the plain fence.
        ::fixy::concurrent::ParkSeed const seed =
            ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_fenced_fence(ctx));
        return ::fixy::with_mut(::fixy::mint_box<HubJob>(ctx.cap().alloc, seed),
                                [&ctx, work, &state, reports](HubJob& job) noexcept {
                                    return job.worker.start(job.key, ctx, work, std::move(state), reports).err();
                                });
    }

    // The state of the worker of job, after the wait for its attach.  With no state, the thread
    // of the job still ends the refused one.
    [[nodiscard]] static ::fixy::Record<HeldHubState, Job> take(Job job, ::fixy::InitLoadCtx const& ctx) noexcept {
        return ::fixy::with_mut(std::move(job),
                                [&ctx](HubJob& held) noexcept { return held.worker.take(held.key, ctx); });
    }

    // Lets the thread of job end the state, and gives the handle of that end.
    [[nodiscard]] static EndingSenseHub leave(Job job) noexcept {
        job->worker.leave(job->key);
        return make_end(::fixy::some(std::move(job)), ::fixy::none);
    }

    // Waits for the thread of job.
    static void finish(Job job) noexcept { job->worker.finish(job->key); }

    // True when the thread of job is at its end, and for no job.
    [[nodiscard]] static bool is_over(::fixy::Option<Job> const& job) noexcept {
        return job.match([](Job const& held) noexcept { return held->worker.is_over(); },
                         []() noexcept { return true; });
    }

    // Gives hub the job that still ends the refused form before it, and takes that job.
    [[nodiscard]] static SenseHub keep_refused(SenseHub hub, Job refused) noexcept {
        hub.refused_ = ::fixy::some(std::move(refused));
        return hub;
    }
    [[nodiscard]] static ::fixy::Option<Job> take_refused(SenseHub& hub) noexcept { return hub.refused_.take(); }

    [[nodiscard]] static StartingSenseHub make_start(LoadOptions const& options, Job job) noexcept {
        return StartingSenseHub{options, std::move(job)};
    }
    [[nodiscard]] static EndingSenseHub make_end(::fixy::Option<Job> job, ::fixy::Option<Job> refused) noexcept {
        return EndingSenseHub{std::move(job), std::move(refused)};
    }
};

}  // namespace detail

// The members of a hub that build or end its parts stand here, where HubJob is complete.
SenseHub::SenseHub(::fixy::Box<State> state) noexcept
    : state_{::fixy::Option<::fixy::Box<State>>::some(std::move(state))}, refused_{::fixy::none} {}
SenseHub::SenseHub(SenseHub&&) noexcept = default;
SenseHub& SenseHub::operator=(SenseHub&&) noexcept = default;
SenseHub::~SenseHub() = default;

StartingSenseHub::StartingSenseHub(LoadOptions const& options, ::fixy::Box<detail::HubJob> job) noexcept
    : options_{options}, job_{::fixy::some(std::move(job))} {}
StartingSenseHub::StartingSenseHub(StartingSenseHub&&) noexcept = default;
// The end of a job waits for its thread (HubWorker::request_stop_).
StartingSenseHub::~StartingSenseHub() = default;

EndingSenseHub::EndingSenseHub(::fixy::Option<::fixy::Box<detail::HubJob>> job,
                               ::fixy::Option<::fixy::Box<detail::HubJob>> refused) noexcept
    : job_{std::move(job)}, refused_{std::move(refused)} {}
EndingSenseHub::EndingSenseHub(EndingSenseHub&&) noexcept = default;
EndingSenseHub::~EndingSenseHub() = default;

::fixy::Option<StartingSenseHub> start_sense_hub(::fixy::InitLoadCtx const& ctx,
                                                 ::foundation::os::RootSetRef const& roots,
                                                 LoadOptions const& options) noexcept {
    CRUCIBLE_LET_ELSE(state, detail::load_hub_programs(ctx, roots, options), ::fixy::none);
    LoadOptions kept = options;
    kept.system_calls =
        ::foundation::core::with_view(state, [](detail::HubState const& held) noexcept { return held.calls; });
    auto [refusal, job] = detail::HubThreadDoor::start(ctx, detail::HubWork::attach, ::fixy::some(std::move(state)),
                                                       detail::reports_of(options, kept.system_calls));
    if (refusal.is_some()) {
        detail::report_unavailable(options.reports, detail::kHubFacade, kStartThread, "does not start", refusal);
        return ::fixy::none;
    }
    return ::fixy::some(detail::HubThreadDoor::make_start(kept, std::move(job)));
}

bool StartingSenseHub::has_ended() const noexcept {
    return job_.match([](::fixy::Box<detail::HubJob> const& job) noexcept { return job->worker.has_worked(); },
                      []() noexcept { return true; });
}

::fixy::Option<SenseHub> StartingSenseHub::wait(::fixy::InitLoadCtx const& ctx,
                                                ::foundation::os::RootSetRef const& roots) && noexcept {
    ::fixy::Box<detail::HubJob> job = std::move(job_).expect("a move or a wait took the start of this handle");
    if (job->worker.is_of_the_parent()) {
        detail::report_unavailable(options_.reports, detail::kHubFacade, kStartThread,
                                   "runs only in the parent of this process.  Load a hub in the child");
        return ::fixy::none;
    }
    auto [state, rest] = detail::HubThreadDoor::take(std::move(job), ctx);
    if (state.is_some()) return std::move(state).map(&detail::FacadeDoor::make<SenseHub>);
    if (options_.system_calls == SystemCallForm::tracepoints) return ::fixy::none;
    // The kernel refused the attach of this form, so the form before it is the next one.
    LoadOptions next = options_;
    next.system_calls = options_.system_calls == SystemCallForm::probed_functions ? SystemCallForm::traced_functions
                                                                                  : SystemCallForm::tracepoints;
    CRUCIBLE_LET_ELSE(hub, load_sense_hub(ctx, roots, next), ::fixy::none);
    return ::fixy::some(detail::HubThreadDoor::keep_refused(std::move(hub), std::move(rest)));
}

EndingSenseHub StartingSenseHub::end() && noexcept {
    return detail::HubThreadDoor::leave(std::move(job_).expect("a move or a wait took the start of this handle"));
}

EndingSenseHub end_sense_hub(::fixy::InitLoadCtx const& ctx, SenseHub hub) noexcept {
    ::fixy::Option<::fixy::Box<detail::HubJob>> refused = detail::HubThreadDoor::take_refused(hub);
    auto [refusal, job] = detail::HubThreadDoor::start(
        ctx, detail::HubWork::end, detail::FacadeDoor::take_state(std::move(hub)), detail::HubReports{});
    // The state of a refused start ends with its job, here.
    if (refusal.is_some()) return detail::HubThreadDoor::make_end(::fixy::none, std::move(refused));
    return detail::HubThreadDoor::make_end(::fixy::some(std::move(job)), std::move(refused));
}

bool EndingSenseHub::has_ended() const noexcept {
    return detail::HubThreadDoor::is_over(job_) && detail::HubThreadDoor::is_over(refused_);
}

void EndingSenseHub::wait() && noexcept {
    std::move(job_).match(&detail::HubThreadDoor::finish, []() noexcept {});
    std::move(refused_).match(&detail::HubThreadDoor::finish, []() noexcept {});
}

}  // namespace crucible::perf
