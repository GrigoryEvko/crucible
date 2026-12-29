// Negative-compile test.  This file must fail to compile.
//
// A job of run_on_publish_stage writes the region store, also while no pipeline
// runs.  So a Stopped handle shows nothing about the store, and a read of the
// bytes of its regions through the view of a job takes the publish-stage proof.

#include <crucible/BackgroundThread.h>

namespace {

struct Scope final {};

// The view and the handle are parameters, so the fixture builds no ring, no
// log and no job.
[[maybe_unused]] size_t read_bytes(crucible::BackgroundThread::PublishStageView const& view,
                                   crucible::BackgroundThread::Stopped<Scope> const& stopped) {
    return view.region_bytes(stopped).raw();
}

}  // namespace

int main() { return 0; }
