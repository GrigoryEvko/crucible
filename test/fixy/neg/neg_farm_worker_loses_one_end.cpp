// Negative-compile test.  This file must fail to compile.
//
// Each worker of a farm owns two rights, a consumer of the work and a producer of the results.  This
// body closes its consumer and lets its producer end with no close.  The stream of the results would
// never end, and the thread that collects would wait for ever.  The proof of one part does not stand for
// the other part (the thread for each right of fixy/os/ThreadTasks.h).
//
// Expected diagnostic: the deleted overload of run_beside_rights, whose reason names the proofs.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace cc = ::fixy::concurrent;
struct WorkBrand {};
struct ResultBrand {};
using In = cc::BroadcastOf<int, cc::LaneCells{8}, cc::LaneCount{2}>::channel<WorkBrand>::ConsumerEnd;
using Out = cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{2}>::channel<ResultBrand>::ProducerEnd;

using Rights = ::fixy::FixedList<::fixy::Record<In, Out>, 2>;

void run_the_workers(::fixy::BgLoadCtx const& ctx, Rights rights) noexcept;
void run_the_workers(::fixy::BgLoadCtx const& ctx, Rights rights) noexcept {
    static_cast<void>(::fixy::thread::run_beside_rights(
        ctx, ::fixy::thread::ThreadOptions{}, std::move(rights),
        [](::fixy::thread::BesideIndex, auto right, auto const&) noexcept {
            auto [in, out] = std::move(right);
            static_cast<void>(out.try_push(1));
            return ::fixy::Record{std::move(in).close()};
        },
        []() noexcept {}));
}

int main() { return 0; }
