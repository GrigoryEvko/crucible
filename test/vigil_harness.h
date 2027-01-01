#pragma once

// The helpers of a test that drives a Vigil: the wait for a published region,
// and the doors that give an op of a test to record_op, dispatch_op and
// dispatch_op_pure.  test_harness.h builds such an op with no Vigil, so a
// test of the ring, of the log or of the pipeline alone includes only that
// header.

#include <crucible/ForegroundCtx.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>

#include "test_harness.h"

#include <cstdint>

namespace crucible::test {

// Waits until the background thread published the region of the ops that the
// test gave.  Replay has not started at that point: the foreground aligns to
// the region on its next dispatches, and Vigil::is_compiled turns true only
// when it activates.
//
// After flush() the publication is visible, because the release and acquire on
// total_processed order it.  So a missing region never comes later, and the
// test ends at once.
//
// The next dispatch after a publication takes the region, and then none is
// pending.  So the last op before this call is the first op at which the
// detector can report the iteration: two iterations and the window of
// IterationDetector::K ops after them.  A test that gives more ops passes only
// while the program is faster than the pipeline.
inline void flush_and_wait_region_published(::fixy::TestRunnerCtx const& test, Vigil& vigil) {
    CRUCIBLE_TEST_ASSERT(test, vigil.flush(test).is_ok() && "the background thread stopped before the flush");
    CRUCIBLE_TEST_ASSERT(test, vigil.flush_complete() && "flush() returned but bg thread did not finish processing");
    CRUCIBLE_TEST_ASSERT(test, vigil.has_pending_region()
                                   && "the pipeline published no region, or an op of the test took it already");
}

// The position of the op of a dispatch that replayed it.  A recorded result
// ends the test.
[[nodiscard]] inline OpIndex compiled_op_index_of(DispatchResult const& result) {
    return result.compiled().expect("the dispatch replayed the op").op_index().value();
}

// Gives an op of a test to dispatch_op and to dispatch_op_pure.
//
// Vigil::dispatch_op is always inlined, so each call site copies the whole
// hot path into the test function.  These helpers are never inlined, so a
// test translation unit compiles that copy one time, and its back end stays
// short.  The behaviour is that of a direct call.
[[nodiscard, gnu::noinline]] inline DispatchResult dispatch_certified(Vigil& vigil, ValidatedOp const& op,
                                                                      ScopeHash scope_hash, CallsiteHash callsite_hash,
                                                                      OpDepth depth) {
    return vigil.dispatch_op(op, scope_hash, callsite_hash, depth);
}
[[nodiscard, gnu::noinline]] inline DispatchResult dispatch_pure_certified(Vigil& vigil, VigilFgCtx const& fg,
                                                                           ValidatedOp const& op) {
    return vigil.dispatch_op_pure(fg, op);
}

// Certifies an Entry that a test built with the first count records of an
// array of the test, and gives the op to record_op, dispatch_op or
// dispatch_op_pure.
template <auto N>
[[nodiscard]] bool record_synthetic(Vigil& vigil, const TraceRing::Entry& entry,
                                    ::fixy::FixedArray<TensorMeta, N> const& metas, uint32_t count,
                                    ScopeHash scope_hash = {}, CallsiteHash callsite_hash = {}, OpDepth depth = {}) {
    return with_synthetic_op(entry, metas, count, [&](ValidatedOp const& op) {
        return vigil.record_op(op, scope_hash, callsite_hash, depth);
    });
}

template <auto N>
[[nodiscard]] DispatchResult
dispatch_synthetic(Vigil& vigil, const TraceRing::Entry& entry, ::fixy::FixedArray<TensorMeta, N> const& metas,
                   uint32_t count, ScopeHash scope_hash = {}, CallsiteHash callsite_hash = {}, OpDepth depth = {}) {
    return with_synthetic_op(entry, metas, count, [&](ValidatedOp const& op) {
        return dispatch_certified(vigil, op, scope_hash, callsite_hash, depth);
    });
}

template <auto N>
[[nodiscard]] DispatchResult dispatch_pure_synthetic(Vigil& vigil, VigilFgCtx const& fg, const TraceRing::Entry& entry,
                                                     ::fixy::FixedArray<TensorMeta, N> const& metas, uint32_t count) {
    return with_synthetic_op(entry, metas, count,
                             [&](ValidatedOp const& op) { return dispatch_pure_certified(vigil, fg, op); });
}

}  // namespace crucible::test
