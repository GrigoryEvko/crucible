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
    // The model waits up to the search, so no insert before it drops its region.
    waited_regions_.set(place_of_model_(model), active == wanted ? ContentHash{} : wanted);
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
    // The cache takes its lease of each region that leaves its place.
    if (wanted || is_region_of_a_model_(waiting)) {
        if (is_region_waiting_) keep_region_(taken_);
        is_region_waiting_ = false;
    }
    if (active && (wanted || is_region_of_a_model_(active))) {
        keep_region_(replay_.context().active_lease());
        replay_.deactivate();
    }
    if (!wanted) return;
    waited_regions_.set(place_of_model_(model), ContentHash{});
    for (RegionCache::Slot const slot : region_cache_.find(wanted)) {
        region_cache_.lend(held_regions_, slot, taken_);
        if (!replay_.activate(held_regions_, taken_)) return;
        register_inputs_from_region_(
            fg, *held_regions_.region_of(replay_.context().active_lease()).expect("an active context holds a region"),
            0);
        // A watch that started before the entry has the size of the region that
        // the context held then.
        if (op_record_stack_.has_watched_outputs()) start_output_watch(fg);
    }
}

ContentHash Vigil::find_region_of_model(VigilFgCtx const& /*fg*/, IterationDetector::ModelNumber model) noexcept {
    if (!is_between_forwards_) return ContentHash{};
    if (pending_region_.load_acquire().is_some()) consume_pending_region_();
    const ContentHash wanted = regions_of_models_.at(place_of_model_(model));
    const bool is_kept = wanted && (wanted == hash_in_context_() || region_cache_.find(wanted).is_some());
    return is_kept ? wanted : ContentHash{};
}

void Vigil::forget_model(VigilFgCtx const& /*fg*/, IterationDetector::ModelNumber model) noexcept {
    if (is_between_forwards_ && pending_region_.load_acquire().is_some()) consume_pending_region_();
    const ContentHash own = regions_of_models_.exchange(place_of_model_(model), ContentHash{});
    waited_regions_.set(place_of_model_(model), ContentHash{});
    waited_since_.set(place_of_model_(model), 0);
    const uint16_t use = ::fixy::bit_cast<uint16_t>(uses_of_models_.at(place_of_model_(model)));
    uses_of_models_.set(place_of_model_(model),
                        IterationDetector::ModelUse{::fixy::wrapping_narrow<uint16_t>(uint32_t{use} + 1)});
    // The next model would start on the region of this one, and diverge.
    if (!is_between_forwards_ || !own || own != hash_in_context_() || is_region_of_a_model_(own)) return;
    keep_region_(replay_.context().active_lease());
    replay_.deactivate();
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
    refusals_at_entry_ = count_refusals_();
    has_refused_ops_ = false;
}

void Vigil::mark_forward_exit(VigilFgCtx const& fg, IterationDetector::ModelNumber model, ForwardExit exit) noexcept {
    // A forward with no op left its mark for the next op, which is no op of it.
    pending_entry_marks_ = removed_marks(pending_entry_marks_, EntryMarks::forward);
    exits_since_step_ = ::fixy::saturating_add(exits_since_step_, 1u);
    if (has_iteration_marks_ && exits_since_step_ <= exits_of_iteration_) return;
    if (replay_.context().is_compiled()) {
        const bool is_at_end = replay_cursor(fg) == 0;
        if (!is_at_end && has_iteration_marks_) return;
        const bool has_other_reads = op_record_stack_.has_watched_outputs() && watched_slots_.has_other_storage;
        const bool is_whole = is_at_end && !has_other_reads;
        if (is_whole && exit == ForwardExit::returned)
            regions_of_models_.set(place_of_model_(model), hash_in_context_());
        if (is_whole || exit == ForwardExit::raised) {
            replay_.pause();
        } else {
            end_region_of_running_model_();
            region_cache_.insert(held_regions_, replay_.context().active_lease());
            if (has_other_reads)
                replay_.stop_on_divergence();
            else
                replay_.deactivate();
            bg_.shared().request_mark(ring_total_produced());
        }
    }
    is_between_forwards_ = true;
    park_alignment_();
    const uint64_t end = ring_total_produced();
    const uint64_t length = end - forward_start_;
    is_forward_too_long_ = length > IterationDetector::MAX_PERIOD;
    // A refused op leaves no mark in the ring, so the length does not show it.  Two
    // forwards that lose the same ops record equal streams.  Without this test,
    // they would give a region that misses those ops.
    has_refused_ops_ = is_forward_recorded_ && count_refusals_() != refusals_at_entry_;
    const bool is_whole = is_forward_recorded_ && !has_refused_ops_ && exit == ForwardExit::returned;
    const IterationDetector::ForwardEnd forward{.length = ::fixy::saturating_narrow<uint32_t>(length),
                                                .model = model,
                                                .is_whole = is_whole,
                                                .use = uses_of_models_.at(place_of_model_(model))};
    if (has_refused_ops_)
        bg_.shared().note_refused_exit(forward, end);
    else
        bg_.shared().note_exit(forward, end);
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
