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

bool Vigil::is_region_of_a_model_(ContentHash hash) const noexcept {
    for (ContentHash const held : regions_of_models_)
        if (hash && held == hash) return true;
    return false;
}

void Vigil::take_region_of_model_(VigilFgCtx const& fg, IterationDetector::ModelNumber model) noexcept {
    // A region that the pipeline published since the last op can be the first
    // one of this model.
    if (pending_region_.load_acquire().is_some()) consume_pending_region_();
    const ContentHash active = hash_in_context_();
    const ContentHash wanted = regions_of_models_.at(place_of_model_(model));
    if (active == wanted) {
        // The active region of the readers is the one that replays.
        if (active) held_regions_.hold(taken_, replay_.context().active_lease());
        return;
    }
    // A region that no forward ended yet can be the one of this model, so it
    // stays, and the ops of the forward decide.
    const ContentHash waiting =
        is_region_waiting_
            ? held_regions_.with_region(taken_, [](RegionNode const& region) noexcept { return region.content_hash; })
                  .value_or(ContentHash{})
            : ContentHash{};
    // The cache takes its lease of each region that leaves its place, before
    // the search, because an insert can drop the oldest entry.
    if (wanted || is_region_of_a_model_(waiting)) {
        if (is_region_waiting_) region_cache_.insert(held_regions_, taken_);
        is_region_waiting_ = false;
    }
    if (active && (wanted || is_region_of_a_model_(active))) {
        region_cache_.insert(held_regions_, replay_.context().active_lease());
        replay_.deactivate();
    }
    if (!wanted) return;
    for (RegionCache::Slot const slot : region_cache_.find(wanted)) {
        region_cache_.lend(held_regions_, slot, taken_);
        if (!replay_.activate(held_regions_, taken_)) return;
        register_inputs_from_region_(
            fg, *held_regions_.region_of(replay_.context().active_lease()).expect("an active context holds a region"),
            0);
    }
}

void Vigil::mark_forward_entry(VigilFgCtx const& fg, IterationDetector::ModelNumber model) noexcept {
    pending_entry_marks_ = joined_marks(pending_entry_marks_, EntryMarks::forward);
    // A forward inside a training iteration has no exit before it, and it
    // changes no region.
    const bool is_after_exit = ::fixy::exchange(is_between_forwards_, false);
    running_model_ = model;
    replay_.resume();
    if (is_after_exit) take_region_of_model_(fg, model);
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
        if (is_at_end && exit == ForwardExit::returned)
            regions_of_models_.set(place_of_model_(model), hash_in_context_());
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
