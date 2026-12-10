// Negative-compile test.  This file must fail to compile.
//
// The context of the publish stage names its thread, and a callee of the
// publication cannot take a bare background source out of it.  A bare
// source names no thread, so it could reach another thread.
//
// Violation: a region callback binds the source of its context to a
// reference to the bare background source.
//
// Expected diagnostic: the source of the context is the source of one
// thread, which has no conversion to the bare background source.

#include <crucible/BackgroundThread.h>

namespace c = crucible;

namespace {

void strip_the_brand(c::MakeRegionCtx const& ctx, c::BackgroundThread::PublishStage const& /*stage*/,
                     c::BackgroundThread::PublishedRegion const& /*published*/) noexcept {
    ::foundation::effects::Bg const& bare = ctx.cap();
    static_cast<void>(bare);
}

}  // namespace

int main() {
    const c::BackgroundThread::RegionReadyCall call = c::BackgroundThread::RegionReadyCall::of<&strip_the_brand>();
    static_cast<void>(call);
    return 0;
}
