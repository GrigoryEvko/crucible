// Tests of the dispatch door of fixy/concurrent/Dispatch.h: the window of one
// dispatch on a thread, a body that opens the frames of the holders of its
// owner, and the shape of the record kernel of the vessel, whose redispatch
// records each nested operation before the operation dispatches to its owner.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Dispatch.h>
#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

namespace fc = ::foundation::core;
namespace fd = ::fixy::dispatch;
namespace eff = ::foundation::effects;

struct LogBrand final {};
struct RingBrand final {};

// The stand-in of the Vigil: an owner of two holders, which a dispatch body
// reaches through a borrow.
struct Recorder {
    fc::Keyed<fc::FixedArray<int, 4>, LogBrand> log{};
    fc::Keyed<fc::FixedArray<int, 4>, RingBrand> ring{};
};

using DispatchCtx = eff::ExecCtx<eff::ctx_cap::BrandedFg<Recorder>, eff::Row<>>;

constexpr fc::TextView kNested{"fixy::dispatch: a dispatch opened inside a dispatch window of the same thread"};

// Only a context with a branded foreground source opens a dispatch.
static_assert(fd::CtxOpensDispatch<DispatchCtx>);
static_assert(!fd::CtxOpensDispatch<::fixy::BgLoadCtx>);

// True when run_dispatch takes a body of the type that the caller names as an
// lvalue.
template <typename Body>
concept DispatchesAnLvalueBody = requires(DispatchCtx const& ctx, Body& body) { fd::run_dispatch(ctx, body); };

// The body borrows the owner of the holders and opens a frame of each holder.
// The door gives the value of the body.
void test_body_borrows_the_owner_of_its_holders(DispatchCtx const& ctx) {
    Recorder recorder{};
    auto body = [&recorder](DispatchCtx const& /*dispatch_ctx*/) noexcept {
        recorder.log.with_mut([](auto run) noexcept {
            auto element = run.get_mut(0).expect("the log holds the element");
            *element = 3;
        });
        recorder.ring.with_mut([](auto run) noexcept {
            auto element = run.get_mut(0).expect("the ring holds the element");
            *element = 4;
        });
        return recorder.log.read(fc::index<0>()) + recorder.ring.read(fc::index<0>());
    };
    static_assert(!DispatchesAnLvalueBody<decltype(body)>);
    int const sum = fd::run_dispatch(ctx, std::move(body));
    CRUCIBLE_FATAL_INVARIANT(sum == 7);
}

// The dispatch of one operation to the owner, in a window of its own.
void dispatch_one_operation(DispatchCtx const& ctx, Recorder& recorder) noexcept {
    fd::run_dispatch(ctx, [&recorder](DispatchCtx const& /*dispatch_ctx*/) noexcept {
        recorder.log.with_mut([](auto run) noexcept {
            auto element = run.get_mut(1).expect("the log holds the element");
            *element += 1;
        });
    });
}

// The shape of call_recording of vessel/torch/record_kernel.h: the redispatch
// of an operation runs a nested operation, which records and dispatches in a
// window of its own, and the outer operation dispatches after the redispatch
// returns.  The two windows follow each other on one thread, so neither is
// nested.
void test_a_record_during_the_redispatch_opens_its_own_window(DispatchCtx const& ctx) {
    Recorder recorder{};
    dispatch_one_operation(ctx, recorder);
    dispatch_one_operation(ctx, recorder);
    CRUCIBLE_FATAL_INVARIANT(recorder.log.read(fc::index<1>()) == 2);
}

// A dispatch inside the window of the same thread ends the process: from the
// body itself, and from a frame that the body opened.  The gate of a frame
// refuses a frame body that reaches a holder of the class of the frame, so
// the body opens a frame of a holder of its own, whose class the owner does
// not hold, and the window still refuses the dispatch.
void test_a_nested_dispatch_ends_the_process(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            DispatchCtx const ctx = eff::testing::foreground<Recorder>();
            Recorder recorder{};
            fd::run_dispatch(ctx, [&ctx, &recorder](DispatchCtx const& /*dispatch_ctx*/) noexcept {
                dispatch_one_operation(ctx, recorder);
            });
        },
        kNested);
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            DispatchCtx const ctx = eff::testing::foreground<Recorder>();
            Recorder recorder{};
            fd::run_dispatch(ctx, [&ctx, &recorder](DispatchCtx const& /*dispatch_ctx*/) noexcept {
                auto scratch = fc::mint_keyed(fc::fixed_array_owner<int, 4>);
                scratch.with_mut([&ctx, &recorder](auto run) noexcept {
                    dispatch_one_operation(ctx, recorder);
                    auto element = run.get_mut(0).expect("the holder holds the element");
                    *element = 1;
                });
            });
        },
        kNested);
    ::fixy::check::pass(test, "  a nested dispatch ends the process\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{eff::testing::test()};
    DispatchCtx const ctx = eff::testing::foreground<Recorder>();
    test_body_borrows_the_owner_of_its_holders(ctx);
    test_a_record_during_the_redispatch_opens_its_own_window(ctx);
    test_a_nested_dispatch_ends_the_process(test);
    return 0;
}
