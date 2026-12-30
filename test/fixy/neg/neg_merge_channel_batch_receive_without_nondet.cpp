// Negative-compile test.  This file must fail to compile.
//
// A batch receive of a merge channel is a merge, as its pop is: the schedule
// decides which lane holds an item when the walk of the consumer reaches it.
// So the batch receive of the consumer takes the bare tag of Nondet, and
// a call with the body alone does not compile.
//
// Expected diagnostic: try_receive_batch has no candidate with the body alone.

#include <fixy/concurrent/MergeChannel.h>

#include <foundation/core/Region.h>

#include <cstdint>

namespace {
struct ScopeBrand {};
using Channel =
    fixy::concurrent::MergeOf<int, fixy::concurrent::LaneCells{8}, fixy::concurrent::LaneCount{2}>::channel<ScopeBrand>;
[[maybe_unused]] auto attempt(Channel::ConsumerEnd& consumer) noexcept {
    return consumer.try_receive_batch([](::foundation::core::View<int const> /*items*/) noexcept {});
}
}  // namespace

int main() { return 0; }
