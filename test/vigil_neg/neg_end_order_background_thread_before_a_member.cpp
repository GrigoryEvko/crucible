// Negative compile test.  This file must fail to compile.
//
// The end of a StartedBackgroundThread joins the pipeline, and the pipeline calls the
// callbacks of its owner until then.  Here a member stands after the thread, so it ends
// while the pipeline still runs.
//
// Expected diagnostic: check_end_order of foundation/core/EndOrder.h names the thread,
// and then the member that ends too early.

#include <crucible/BackgroundThread.h>
#include <foundation/core/EndOrder.h>

namespace {

struct Owner {
    ::fixy::Option<::fixy::Box<::crucible::StartedBackgroundThread>> thread;
    ::fixy::HeapArray<int> observed{};
};

}  // namespace

static_assert(::foundation::core::check_end_order<Owner>());

int main() { return 0; }
