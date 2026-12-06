// Negative-compile test.  This file must fail to compile.
//
// A body of with_trace_build_state that captures an Option of a View by a
// reference that is not const can store a borrow of the frame in it, and the
// caller reads the Option after the call.  The door refuses such a body, as a
// frame door does (StoresNoBorrowOutside of foundation/core/CaptureStore.h).

#include <crucible/BackgroundThread.h>

#include <fixy/Core.h>

namespace {

struct Scope final {};
using State = crucible::BackgroundThread::TraceBuildState;
using KeptView = ::fixy::Option<::fixy::View<int const>>;

// The handle and the slot are parameters, so the fixture builds no ring and no
// log.
[[maybe_unused]] void keep_a_view(crucible::BackgroundThread::Stopped<Scope>& stopped, KeptView& kept) {
    stopped.with_trace_build_state([&kept](State&) noexcept { static_cast<void>(kept.is_some()); });
}

}  // namespace

int main() { return 0; }
