// Negative-compile test.  This file must fail to compile.
//
// A body of with_region gives its node out as a link.  ::fixy::to of a node
// gives a link with the brand of the DAG arenas, so the gate of the result of
// the body refuses it: the body reads the region in the call, and a link that
// leaves the job comes from keep_region, which keeps the region in the store.

#include <crucible/BackgroundThread.h>

namespace {

struct Scope final {};

// The handle is a parameter, so the fixture starts no thread.
[[maybe_unused]] void give_the_node(crucible::BackgroundThread::Stopped<Scope>& stopped,
                                    crucible::BackgroundThread::RegionKey key) {
    stopped.run_on_publish_stage([key](crucible::BackgroundThread::PublishStageView& view,
                                       crucible::BackgroundThread::PublishStage const& stage) noexcept {
        static_cast<void>(view.with_region(stage, key, [](crucible::RegionNode const& node) noexcept {
            return crucible::ConstRegionLink::some(::fixy::to(node));
        }));
    });
}

}  // namespace

int main() { return 0; }
