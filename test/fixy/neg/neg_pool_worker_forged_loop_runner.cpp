// Negative compile test.  This file must fail to compile.
//
// PoolWorker names the runner of the parallel loops of fixy/concurrent/Spawn.h as a friend,
// and WorkerPool.h only declares that class.  This unit includes only WorkerPool.h, so the
// language lets it define a class of that name.  Such a class reaches the private spans of
// a worker with a body that no loop checked.  The rule base-namespace refuses the
// definition in each file outside the base.  In the base, and in an opt-out region, the
// home row of the class in utils/rule-table.txt names Spawn.h as its one file.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

namespace fixy::spawn {

class ParallelForRunner final {
public:
    static void run_unchecked_spans(rig::Worker& worker) noexcept {
        constexpr ::fixy::concurrent::CallShape shape{.most_ranges = ::fixy::concurrent::RangeCount{2}};
        worker.run_spans_(rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, shape,
                          [](rig::Worker&, ::fixy::concurrent::GrainSpan) noexcept {});
    }
};

}  // namespace fixy::spawn

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::spawn::ParallelForRunner::run_unchecked_spans(caller);
    });
}
