// Negative-compile test.  This file must fail to compile.
//
// A job of run_on_publish_stage that captures an Option of a View by a
// reference that is not const can store a borrow of the call in it, and the
// caller reads the Option after the call.  The door refuses such a job, as a
// frame door refuses such a body (StoresNoBorrowOutside of
// foundation/core/CaptureStore.h).

#include <crucible/BackgroundThread.h>

#include <fixy/Core.h>

namespace {

struct Scope final {};
using KeptView = ::fixy::Option<::fixy::View<int const>>;

// The handle and the slot are parameters, so the fixture builds no ring and no
// log.
[[maybe_unused]] void keep_a_view(crucible::BackgroundThread::Running<Scope>& running, KeptView& kept) {
    running.run_on_publish_stage(
        [&kept](crucible::BackgroundThread::PublishStageView&,
                crucible::BackgroundThread::PublishStage const&) noexcept { static_cast<void>(kept.is_some()); });
}

}  // namespace

int main() { return 0; }
