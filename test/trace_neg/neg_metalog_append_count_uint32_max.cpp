// Negative-compile test.  This file must fail to compile.
//
// Violation: minting ValidMetaAppendCount with the value UINT32_MAX in a
// constant expression.  This is the wide miss of the cap on the count
// that MetaLog::try_append takes.
//
// ValidMetaAppendCount is
// fixy::Refined<fixy::bounded_above<kMostMetaRunRecords>, uint32_t>, and
// kMostMetaRunRecords is 1 << 17.  UINT32_MAX is more than 32,767 times the
// cap.
//
// Companion fixture: neg_metalog_append_count_above_max.cpp
//   * That one is the boundary edge (kMostMetaRunRecords + 1).
//   * This one is the wide miss (UINT32_MAX).  It catches a bound that
//     is removed, so that ValidMetaAppendCount becomes a plain uint32_t.
//
// mint_refined is the only checked door of fixy::Refined.  In a constant
// evaluation, the failed check of the predicate makes the expression not
// constant, so the initialization of a constexpr variable is ill-formed.
//
// The mint reads its predicate and its value type from the alias.  If the
// alias changes its bound, this fixture checks the new bound, not a copy
// of the old one.

#include <crucible/MetaLog.h>

#include <fixy/Refined.h>

#include <cstdint>

int main() {
    using Count = crucible::ValidMetaAppendCount;
    constexpr Count bad = ::fixy::mint_refined<Count::predicate_type{}, Count::value_type>(UINT32_MAX);
    (void)bad;
    return 0;
}
