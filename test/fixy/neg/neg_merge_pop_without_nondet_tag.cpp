// A pop of a merge channel is a merge: the order of the items of many
// producers depends on the schedule.  So the pop takes the bare tag of
// Nondet, and a pop with no tag has no overload.  A consumer alone
// is no evidence that the code that holds it may read a merge.

#include <fixy/concurrent/MergeChannel.h>

#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct ScopeBrand {};
using Channel =
    fixy::concurrent::MergeOf<int, fixy::concurrent::LaneCells{8}, fixy::concurrent::LaneCount{2}>::channel<ScopeBrand>;
[[maybe_unused]] auto attempt(Channel::ConsumerEnd& consumer) noexcept { return consumer.try_pop(); }
}  // namespace

int main() { return 0; }
