// The bodies of the marks of crucible/Vigil.h: the entry and the exit of a
// forward, and the entry of an iteration.
//
// This unit holds no other body.  The dispatch library of the vessel gives the
// marks, and it takes each member of the archive that holds a symbol it needs.
// The bodies of src/Vigil.cpp start the background pipeline, so a body beside
// them would bring a second copy of the pipeline into that library.

#include <crucible/Vigil.h>

#include <fixy/Core.h>

namespace crucible {

void Vigil::mark_forward_entry(VigilFgCtx const& /*fg*/) noexcept {
    pending_entry_marks_ = joined_marks(pending_entry_marks_, EntryMarks::forward);
    is_between_forwards_ = false;
    replay_.resume();
    // No walk opens while the context replays (handle_divergence_), so a region
    // waits on until a divergence.  The walk starts at the first op of the
    // region, because a match of the last forward ended with it.
    if (is_region_waiting_ && !replay_.context().is_compiled()) {
        is_region_waiting_ = false;
        held_regions_.hold(pending_activation_, taken_);
        alignment_pos_ = alignment_pos_at(0);
    }
    forward_start_ = ring_total_produced();
    is_forward_recorded_ = !replay_.context().is_compiled();
    is_forward_too_long_ = false;
}

void Vigil::mark_forward_exit(VigilFgCtx const& fg, IterationDetector::ModelNumber model, ForwardExit exit) noexcept {
    // A forward with no op left its mark for the next op, which is no op of it.
    pending_entry_marks_ = removed_marks(pending_entry_marks_, EntryMarks::forward);
    exits_since_step_ = ::fixy::saturating_add(exits_since_step_, 1u);
    if (has_iteration_marks_ && exits_since_step_ <= exits_of_iteration_) return;
    if (replay_.context().is_compiled()) {
        const bool is_at_end = replay_cursor(fg) == 0;
        if (!is_at_end && has_iteration_marks_) return;
        if (is_at_end || exit == ForwardExit::raised) {
            replay_.pause();
        } else {
            region_cache_.insert(held_regions_, replay_.context().active_lease());
            replay_.deactivate();
            bg_.shared().request_mark(ring_total_produced());
        }
    }
    is_between_forwards_ = true;
    park_alignment_();
    const uint64_t end = ring_total_produced();
    const uint64_t length = end - forward_start_;
    is_forward_too_long_ = length > IterationDetector::MAX_PERIOD;
    bg_.shared().note_exit({.length = ::fixy::saturating_narrow<uint32_t>(length),
                            .model = model,
                            .is_whole = is_forward_recorded_ && exit == ForwardExit::returned,
                            .pad = {}},
                           end);
}

void Vigil::mark_iteration_entry(VigilFgCtx const& /*fg*/) noexcept {
    pending_entry_marks_ = joined_marks(pending_entry_marks_, EntryMarks::iteration);
    has_iteration_marks_ = true;
    exits_of_iteration_ = ::fixy::exchange(exits_since_step_, 0u);
    is_between_forwards_ = false;
    replay_.resume();
    if (is_region_waiting_) region_cache_.insert(held_regions_, taken_);
    is_region_waiting_ = false;
}

}  // namespace crucible
