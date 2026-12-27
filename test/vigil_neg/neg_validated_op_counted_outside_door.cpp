// Negative-compile test.  This file must fail to compile.
//
// Violation: a ValidatedOp built through the counted road of its door, with
// no source of a recorded op.
//
// The road builds the op with no check of a count, because the build of a
// source (RecordedOpSource) wrote the counts of the entry, and its door cut
// the records from the same counts.  A caller that takes the road with its
// own entry and records skips both, so the road is private, and the source is
// its one caller.

#include <crucible/ValidatedOp.h>

int main() {
    const crucible::TraceRing::SealedEntry entry{::fixy::build_sealed, []() noexcept {
                                                     crucible::TraceRing::Entry built{};
                                                     built.num_inputs = 1;
                                                     return built;
                                                 }};
    const crucible::MetaRun records = crucible::mint_checked_meta_run(::fixy::View<const crucible::TensorMeta>{});
    const crucible::ValidatedOp op =
        crucible::detail::ValidatedOpDoor::counted_(::fixy::erase_brand(::fixy::to(entry)), records);
    return static_cast<int>(op.entry().num_inputs);
}
