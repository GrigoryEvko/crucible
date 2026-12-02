// Negative-compile test.  This file must fail to compile.
//
// A job of the publish stage gives the link of a region out of the job.  The
// store keeps a region only while a holder, a mark or the queue names it, so a
// link that no keep_region marked can outlive its region: a read through it
// reads freed memory.  keep_region is the one door that gives a link, and the
// view gives no other door that gives one.

#include <crucible/BackgroundThread.h>

namespace {

struct Scope final {};

// The handle is a parameter, so the fixture starts no thread.
[[maybe_unused]] crucible::ConstRegionLink give_a_link(crucible::BackgroundThread::Stopped<Scope>& stopped,
                                                       crucible::BackgroundThread::RegionKey key) {
    return stopped.run_on_publish_stage(
        [key](crucible::BackgroundThread::PublishStageView& view,
              crucible::BackgroundThread::PublishStage const& stage) noexcept -> crucible::ConstRegionLink {
            return view.region_of(stage, key);
        });
}

}  // namespace

int main() { return 0; }
