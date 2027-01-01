// The bodies of the marks of crucible/Vigil.h: the entry and the exit of a
// forward, and the entry of an iteration.  The start of the watch of one forward
// and the read of a slot that it met are here too.
//
// This unit holds no other body.  The dispatch library of the vessel gives the
// marks and reads the watch, and it takes each member of the archive that holds a
// symbol it needs.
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

void Vigil::start_output_watch(VigilFgCtx const& /*fg*/) noexcept {
    const uint32_t most_outputs = replay_.context()
                                      .with_active_region([](RegionNode const& region) noexcept {
                                          uint32_t outputs = 0;
                                          for (TraceEntry const& op : region.ops.view())
                                              outputs += op.num_outputs();
                                          return outputs;
                                      })
                                      .value_or(uint32_t{0});
    const uint32_t slots = replay_.context()
                               .with_active_region([](RegionNode const& region) noexcept {
                                   uint32_t slots_of_plan = 0;
                                   for (DagRef<MemoryPlan const> const& plan : region.plan)
                                       slots_of_plan = plan->num_slots();
                                   return slots_of_plan;
                               })
                               .value_or(uint32_t{0});
    watched_slots_.restart(::fixy::mint_heap_array(allocation_,
                                                   ::fixy::HeapCount<::fixy::Option<StorageKey>>::of_width(slots),
                                                   ::fixy::Option<StorageKey>{::fixy::none}));
    watched_outputs_.restart(::fixy::mint_heap_array(
        allocation_, ::fixy::HeapCount<WatchedOutput>::of_width(most_outputs), WatchedOutput{}));
    const uint32_t tensors_without_address = replay_.context()
                                                 .with_active_region([](RegionNode const& region) noexcept {
                                                     uint32_t count = 0;
                                                     for (TraceEntry const& op : region.ops.view()) {
                                                         for (TensorMeta const& meta : op.input_metas())
                                                             count += meta.data_ptr.is_none() ? 1U : 0U;
                                                         for (TensorMeta const& meta : op.output_metas())
                                                             count += meta.data_ptr.is_none() ? 1U : 0U;
                                                     }
                                                     return count;
                                                 })
                                                 .value_or(uint32_t{0});
    watched_empties_.restart(::fixy::mint_heap_array(
        allocation_, ::fixy::HeapCount<WatchedEmpty>::of_width(tensors_without_address), WatchedEmpty{}));
    const uint32_t ops = replay_.context()
                             .with_active_region([](RegionNode const& region) noexcept { return region.num_ops(); })
                             .value_or(uint32_t{0});
    watched_requests_.restart(
        ::fixy::mint_heap_array(allocation_, ::fixy::HeapCount<WatchedRequests>::of_width(ops), WatchedRequests{}));
    op_record_stack_.mark_watched_outputs(true);
}

::fixy::Option<SlotId> Vigil::find_watched_slot(VigilFgCtx const& /*fg*/, StorageKey const& storage) const noexcept {
    CRUCIBLE_LET_ELSE(output, watched_outputs_.find(storage), ::fixy::none);
    const SlotId slot =
        replay_.context()
            .with_active_region([output](RegionNode const& region) noexcept {
                // The guard of the op reads its inputs, so the live op can
                // have an output that the op of the region does not have.
                for (auto const& recorded : region.op_at(output.op.raw()).output_slot_ids().get(output.position))
                    return *recorded;
                return SlotId{};
            })
            .value_or(SlotId{});
    if (!slot.is_valid()) return ::fixy::none;
    return ::fixy::some(slot);
}

void Vigil::take_region_of_model_(VigilFgCtx const& fg, IterationDetector::ModelNumber model) noexcept {
    // A region that the pipeline published since the last op can be the first
    // one of this model.
    end_alignment_();
    const ContentHash active = hash_in_context_();
    const ContentHash wanted = regions_of_models_.at(place_of_model_(model));
    // The model waits up to the search, so no insert before it drops its region.
    waited_regions_.set(place_of_model_(model), active == wanted ? ContentHash{} : wanted);
    if (active == wanted) {
        // The active region of the readers is the one that replays.
        if (active) held_regions_.hold(taken_, replay_.context().active_lease());
        return;
    }
    // The region in the context is no region of this model.  The pipeline cut it from
    // other ops of this session, so it leaves its place, and the cache takes a lease of
    // it first.  Only a region of the caller can hold the ops of the first forward.
    if (active && (wanted || replay_.giver() == ReplayState::RegionGiver::pipeline || is_region_of_a_model_(active))) {
        keep_region_(replay_.context().active_lease());
        replay_.deactivate(prove_mode_writer_(fg));
    }
    if (!wanted) return;
    waited_regions_.set(place_of_model_(model), ContentHash{});
    for (RegionCache::Slot const slot : region_cache_.find(wanted)) {
        region_cache_.lend(held_regions_, slot, taken_);
        if (!replay_.activate(prove_mode_writer_(fg), held_regions_, taken_, ReplayState::RegionGiver::pipeline))
            return;
        register_inputs_from_region_(
            fg, *held_regions_.region_of(replay_.context().active_lease()).expect("an active context holds a region"),
            0, EarlierOps::none);
        // A watch that started before the entry has the size of the region that
        // the context held then.
        if (op_record_stack_.has_watched_outputs()) start_output_watch(fg);
    }
}

ContentHash Vigil::find_region_of_model(VigilFgCtx const& /*fg*/, IterationDetector::ModelNumber model) noexcept {
    if (!is_between_forwards_) return ContentHash{};
    if (pending_region_.has_region()) consume_pending_region_();
    const ContentHash wanted = regions_of_models_.at(place_of_model_(model));
    const bool is_kept = wanted && (wanted == hash_in_context_() || region_cache_.find(wanted).is_some());
    return is_kept ? wanted : ContentHash{};
}

void Vigil::forget_model(VigilFgCtx const& fg, IterationDetector::ModelNumber model) noexcept {
    if (is_between_forwards_ && pending_region_.has_region()) consume_pending_region_();
    const ContentHash own = regions_of_models_.exchange(place_of_model_(model), ContentHash{});
    waited_regions_.set(place_of_model_(model), ContentHash{});
    waited_since_.set(place_of_model_(model), 0);
    const uint16_t use = ::fixy::bit_cast<uint16_t>(uses_of_models_.at(place_of_model_(model)));
    uses_of_models_.set(place_of_model_(model),
                        IterationDetector::ModelUse{::fixy::wrapping_narrow<uint16_t>(uint32_t{use} + 1)});
    // The next model would start on the region of this one, and diverge.
    if (!is_between_forwards_ || !own || own != hash_in_context_() || is_region_of_a_model_(own)) return;
    keep_region_(replay_.context().active_lease());
    replay_.deactivate(prove_mode_writer_(fg));
}

void Vigil::mark_forward_entry(VigilFgCtx const& fg, IterationDetector::ModelNumber model) noexcept {
    pending_entry_.add(EntryMarks::forward);
    // A forward inside a training iteration has no exit before it, and it
    // changes no region.  No region holds a forward that never ran, so the first one
    // of the session ends a loop before it.  The mark makes each region stale that the
    // pipeline cut from the loop and that comes later.
    const bool is_after_exit = ::fixy::exchange(is_between_forwards_, false);
    const bool is_first = !::fixy::exchange(has_forward_marks_, true);
    running_model_ = model;
    replay_.resume();
    const bool ends_a_loop = !is_after_exit && is_first && !has_iteration_marks_;
    if (ends_a_loop) bg_.shared().request_mark(ring_total_produced());
    if (is_after_exit || ends_a_loop) take_region_of_model_(fg, model);
    // The mark of a step decides for each forward inside of its iteration.  After more exits than the
    // iteration before had, the forward can belong to a loop with no marks, such as an evaluation, so the
    // entry decides again.
    if (!has_iteration_marks_ || is_after_exit) {
        const bool was_left_out = is_left_out();
        settle_left_out_();
        // The forward can also be a late part of the same iteration, as in a loop whose steps have different
        // counts of forwards.  When the answer changes there, the ring holds only one part of the iteration.
        // The gap between the two parts keeps the one in the ring out of each region.  Without step marks each
        // forward is a whole iteration, and the stream has no gap.
        if (has_iteration_marks_ && was_left_out != is_left_out()) note_left_out_gap_(fg);
    }
    forward_start_ = ring_total_produced();
    forward_first_record_ = meta_log_total_produced();
    is_forward_recorded_ = !replay_.context().is_compiled() && !is_left_out();
    is_forward_too_long_ = false;
    is_forward_past_the_log_ = false;
    refusals_at_entry_ = count_refusals_();
    has_refused_ops_ = false;
}

void Vigil::mark_forward_exit(VigilFgCtx const& fg, IterationDetector::ModelNumber model, ForwardExit exit) noexcept {
    // A forward with no op left its mark for the next op, which is no op of it.  So no entry asked for
    // the place of this exit.
    const bool has_place = !holds_marks(pending_entry_.marks(), EntryMarks::forward);
    pending_entry_.remove(EntryMarks::forward);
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
                replay_.stop_on_divergence(prove_mode_writer_(fg));
            else
                replay_.deactivate(prove_mode_writer_(fg));
            bg_.shared().request_mark(ring_total_produced());
        }
    }
    is_between_forwards_ = true;
    end_alignment_();
    const uint64_t end = ring_total_produced();
    const uint64_t length = end - forward_start_;
    is_forward_too_long_ = length > IterationDetector::MAX_PERIOD;
    is_forward_past_the_log_ = ::fixy::strict_sub(meta_log_total_produced().raw(), forward_first_record_.raw())
                             > BackgroundThread::most_records_of_an_iteration(meta_log_figures().capacity);
    // A refused op leaves no mark in the ring, so the length does not show it.  Two
    // forwards that lose the same ops record equal streams.  Without this test,
    // they would give a region that misses those ops.  A forward that the recording left out
    // has no op in the ring.
    has_refused_ops_ = is_left_out() || (is_forward_recorded_ && count_refusals_() != refusals_at_entry_);
    // With no step marks the forward is the whole iteration, so what stays out ends with it.  A front end
    // can read the ops between two forwards, and the recording takes them.
    if (!has_iteration_marks_) pending_entry_.take_in();
    const bool is_whole = is_forward_recorded_ && !has_refused_ops_ && exit == ForwardExit::returned;
    if (!has_place && !bg_.shared().has_mark_room()) [[unlikely]]
        static_cast<void>(has_room_after_pause_(FullBuffer::forward_marks, 0));
    bg_.shared().note_exit({.length = ::fixy::saturating_narrow<uint32_t>(length),
                            .model = model,
                            .is_whole = is_whole,
                            .use = uses_of_models_.at(place_of_model_(model))},
                           end);
}

void Vigil::mark_iteration_entry(VigilFgCtx const& /*fg*/) noexcept {
    pending_entry_.add(EntryMarks::iteration);
    has_iteration_marks_ = true;
    exits_of_iteration_ = ::fixy::exchange(exits_since_step_, 0u);
    is_between_forwards_ = false;
    replay_.resume();
    settle_left_out_();
}

void Vigil::note_left_out_gap_(VigilFgCtx const& fg) noexcept {
    ring_.producer_side().with_end(producer_claim_.prove_sole_writer<RecordProducerRole>(fg),
                                   [](TraceRing::Producer& ring) noexcept { TraceRing::note_gap(ring); });
}

void Vigil::settle_left_out_() noexcept {
    pending_entry_.take_in();
    if (!pauses_.permits_none()) return;
    BackgroundThread const& bg = bg_.shared();
    const BackgroundThread::BufferUse use = bg.buffer_use();
    const bool is_replaying = replay_.context().is_compiled();
    // An iteration that replayed, or that the recording left out, keeps the size.  The ops since its start
    // are then the ones after its forward, or none.
    if (is_size_whole_ && !is_replaying && use.ops != use_at_start_.ops)
        last_size_ = {.ops = ::fixy::strict_sub(use.ops, use_at_start_.ops),
                      .records = ::fixy::strict_sub(use.records, use_at_start_.records),
                      .tails = ::fixy::strict_sub(use.tails, use_at_start_.tails)};
    use_at_start_ = use;
    const bool needs_ops = is_replaying || pending_region_.has_region() || pending_activation_.is_held();
    const bool is_taken = needs_ops || bg.room_for_iteration(last_size_) != IterationRoom::none;
    is_size_whole_ = is_taken && !is_replaying;
    if (is_taken) return;
    pending_entry_.leave_out();
    pauses_.note_left_out();
}

}  // namespace crucible
