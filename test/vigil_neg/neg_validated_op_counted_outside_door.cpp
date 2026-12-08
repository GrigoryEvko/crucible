// Negative-compile test.  This file must fail to compile.
//
// Violation: a ValidatedOp built through the counted road of its door, with
// no call of with_recorded_op.
//
// The road builds the op with no check of a count, because with_recorded_op
// wrote the counts of the entry and cut the records from the same counts.  A
// caller that takes the road with its own entry and records skips both, so
// the road is private, and with_recorded_op is its one caller.

#include <crucible/ValidatedOp.h>

int main() {
    const crucible::TraceRing::SealedEntry entry{::fixy::build_sealed, []() noexcept {
                                                     crucible::TraceRing::Entry built{};
                                                     built.num_inputs = 1;
                                                     return built;
                                                 }};
    const crucible::ValidatedOp op = crucible::detail::ValidatedOpDoor::counted_(
        ::fixy::erase_brand(::fixy::to(entry)), ::fixy::View<const crucible::TensorMeta>{});
    return static_cast<int>(op.entry().num_inputs);
}
