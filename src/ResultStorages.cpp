// The list of the compared tensors of crucible/ResultStorages.h, and the compares that
// most tensors do not need.

#include <crucible/ResultStorages.h>

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

namespace {

// The greatest generation of a data block: each bit of its count.
constexpr StorageGeneration kGreatestGeneration = StorageGeneration::known(AllocationCount{(uint32_t{1} << 31) - 1});

// True when two tensors of one op are in one storage: by the generations, or by the addresses
// of two storages with no known generation.
[[nodiscard]] bool is_one_storage(StorageKey const& first, StorageKey const& second) noexcept {
    if (first.generation.is_known() || second.generation.is_known()) return first.generation == second.generation;
    return first.address == second.address;
}

}  // namespace

void ResultStorages::start(::foundation::effects::Alloc alloc, RegionNode const& region,
                           ::fixy::View<const TensorSlot> plan_slots, OpIndex resume_op) noexcept {
    clear();
    const uint32_t slots = ::fixy::narrow<uint32_t>(plan_slots.size()).expect("the slots of a plan fit a slot id");
    // Calls on_entry with each entry of the region, in the order of the ops.
    const auto each_entry = [&region, plan_slots, alloc, slots](auto&& on_entry) noexcept {
        auto is_seen = ::fixy::mint_heap_array_with<bool>(alloc, ::fixy::HeapCount<bool>::of_width(slots),
                                                          [](std::size_t) noexcept { return false; });
        for (uint32_t op = 0; op < region.num_ops(); ++op) {
            const TraceEntry& recorded = region.op_at(op);
            // An op has at most kMaxOpRecords tensors, and 16 bits also count an op with 4,096
            // inputs and 4,096 outputs.
            static_assert(kMaxOpRecords <= (uint32_t{1} << 16));
            uint16_t record = 0;
            const auto give_tensor = [&](SlotId slot, bool is_input) noexcept {
                const uint16_t position = record++;
                for (const auto& planned : plan_slots.get(slot.raw())) {
                    const bool is_first = !*is_seen.view().get(slot.raw()).expect("each slot has a mark");
                    is_seen.set(slot.raw(), true);
                    // ExternalStorages compares the later reads of an external slot.
                    if (planned->is_external && is_input && !is_first) return;
                    const SlotUse first_use = is_input || planned->is_external ? SlotUse::outside : SlotUse::result;
                    const SlotUse use = is_first ? first_use : SlotUse::held;
                    on_entry(op, Entry{.slot = slot, .record = position, .use = use, .pad = 0});
                }
            };
            for (const SlotId slot : recorded.input_slot_ids())
                give_tensor(slot, true);
            for (const SlotId slot : recorded.output_slot_ids())
                give_tensor(slot, false);
        }
    };
    // First the count of the entries of each op, and then the sum of the counts up to the op.
    ends_ = ::fixy::mint_heap_array_with<uint32_t>(alloc, ::fixy::HeapCount<uint32_t>::of_width(region.num_ops()),
                                                   [](std::size_t) noexcept { return uint32_t{0}; });
    each_entry([&ends = ends_](uint32_t op, Entry const& /*entry*/) noexcept {
        ends.update(op, [](uint32_t& count) noexcept { ++count; });
    });
    uint32_t entries = 0;
    for (uint32_t op = 0; op < region.num_ops(); ++op) {
        entries += *ends_.view().get(op).expect("each op has an end");
        ends_.set(op, entries);
        if (op < resume_op.raw()) next_ = entries;
    }
    entries_ = ::fixy::mint_heap_array_with<Entry>(alloc, ::fixy::HeapCount<Entry>::of_width(entries),
                                                   [](std::size_t) noexcept { return Entry{}; });
    each_entry([&list = entries_, filled = uint32_t{0}](uint32_t /*op*/, Entry const& entry) mutable noexcept {
        list.set(filled, entry);
        ++filled;
    });
    generations_ =
        ::fixy::mint_heap_array_with<StorageGeneration>(alloc, ::fixy::HeapCount<StorageGeneration>::of_width(slots),
                                                        [](std::size_t) noexcept { return StorageGeneration{}; });
    addresses_ = ::fixy::mint_heap_array_with<::fixy::AddressKey>(
        alloc, ::fixy::HeapCount<::fixy::AddressKey>::of_width(slots),
        [](std::size_t) noexcept { return ::fixy::AddressKey::of_null(); });
    if (resume_op.raw() > 0) {
        is_partial_ = true;
        restart_list_(kGreatestGeneration);
    }
}

void ResultStorages::clear() noexcept {
    entries_ = ::fixy::HeapArray<Entry>{};
    ends_ = ::fixy::HeapArray<uint32_t>{};
    generations_ = ::fixy::HeapArray<StorageGeneration>{};
    addresses_ = ::fixy::HeapArray<::fixy::AddressKey>{};
    next_ = 0;
    restart_list_(StorageGeneration{});
    unnamed_results_ = 0;
    is_partial_ = false;
}

bool ResultStorages::agrees_from_cursor(OpIndex matched, ::fixy::View<const TensorMeta> records,
                                        ::fixy::View<const TensorMeta> inputs) noexcept {
    do {
        if (!agrees_at_cursor_(records, inputs)) {
            stop();
            return false;
        }
    } while (!compare_each(matched, records));
    return true;
}

bool ResultStorages::agrees_at_cursor_(::fixy::View<const TensorMeta> records,
                                       ::fixy::View<const TensorMeta> inputs) noexcept {
    const Entry entry = *entries_.view().get(next_).expect("the cursor is at an entry of the op");
    // The guard matched the counts of the two sides.  A collision of its hash can name an op
    // with fewer tensors, which is another program.  So is an op with no address for a tensor,
    // because each tensor of an entry has a storage in the region.
    for (const auto& tensor : records.get(entry.record)) {
        if (tensor->data_ptr.is_none()) return false;
        const StorageKey storage = storage_key(*tensor);
        if (entry.use == SlotUse::result) {
            for (const TensorMeta& input : inputs) {
                if (is_one_storage(storage_key(input), storage)) return false;
            }
        }
        const bool is_agreed =
            entry.use == SlotUse::result ? takes_old_result_(entry.slot, storage) : agrees_by_search_(entry, storage);
        ++next_;
        return is_agreed;
    }
    return false;
}

void ResultStorages::end_partial_iteration_() noexcept {
    is_partial_ = false;
    restart_list_(walk_slots_(StorageGeneration{}).newest);
}

void ResultStorages::restart_list_(StorageGeneration newest) noexcept {
    newest_ = newest;
    recent_.fill(newest);
}

bool ResultStorages::is_unseen_(StorageGeneration live) const noexcept {
    uint32_t oldest = ~uint32_t{0};
    uint32_t least_difference = ~uint32_t{0};
    for (const StorageGeneration& held : recent_) {
        oldest = ::fixy::min(oldest, held.raw());
        least_difference = ::fixy::min(least_difference, held.raw() ^ live.raw());
    }
    return least_difference != 0 && live.raw() > oldest;
}

void ResultStorages::note_storage_(StorageGeneration live) noexcept {
    if (is_newer_(live, newest_)) {
        take_newest_(live);
        return;
    }
    if (!is_newer_(live, recent_.at(oldest_place_))) return;
    // The oldest storage leaves the list, and each one that is older than the new one goes to the
    // place before its own.
    ::fixy::Index<kRecentStorages> place = oldest_place_;
    while (is_newer_(live, recent_.at(place.next_cyclic())) && place.next_cyclic() != oldest_place_) {
        recent_.set(place, recent_.at(place.next_cyclic()));
        place = place.next_cyclic();
    }
    recent_.set(place, live);
}

bool ResultStorages::holds_address_(SlotId slot, ::fixy::AddressKey address) const noexcept {
    return generation_of_(slot) == StorageGeneration{}
        && *addresses_.view().get(slot.raw()).expect("each slot of the plan has an address") == address;
}

auto ResultStorages::passed_entries_() const noexcept -> ::fixy::View<const Entry> {
    return entries_.view().window(0, next_).expect("the cursor is at most the count of the entries");
}

auto ResultStorages::walk_slots_(StorageGeneration live) const noexcept -> SlotWalk {
    // A slot holds a known generation or none, so the greatest word is the newest storage.  The
    // loop takes the least difference to the word of the storage, and no compare.  So the
    // hardening of the compares adds no branch, and each step reads a vector of slots.
    const uint32_t word = live.raw();
    uint32_t newest = 0;
    uint32_t least_difference = ~uint32_t{0};
    for (const StorageGeneration& held : generations_.view()) {
        newest = ::fixy::max(newest, held.raw());
        least_difference = ::fixy::min(least_difference, held.raw() ^ word);
    }
    // With no storage in a slot, the bound is the count one, and a result with that count takes
    // the cold path.  A test for that case would stop the vectors of the loop.
    return SlotWalk{
        .newest = StorageGeneration::known(AllocationCount{newest}), .is_held = least_difference == 0, .pad = {}};
}

void ResultStorages::hold_(SlotId slot, StorageKey const& live) noexcept {
    const bool is_known = live.generation.is_known();
    generations_.set(slot.raw(), is_known ? live.generation : StorageGeneration{});
    addresses_.set(slot.raw(), is_known ? ::fixy::AddressKey::of_null() : live.address);
    if (is_known) note_storage_(live.generation);
}

bool ResultStorages::is_made_(StorageKey const& live) const noexcept {
    const bool is_known = live.generation.is_known();
    // Most tensors end here: no slot holds the generation, or no result has an address alone.
    if (is_known && (is_unseen_(live.generation) || !walk_slots_(live.generation).is_held)) return false;
    if (!is_known && unnamed_results_ == 0) return false;
    for (const Entry& entry : passed_entries_()) {
        if (entry.use != SlotUse::result) continue;
        if (is_known ? generation_of_(entry.slot) == live.generation : holds_address_(entry.slot, live.address))
            return true;
    }
    return false;
}

bool ResultStorages::takes_old_result_(SlotId slot, StorageKey storage) noexcept {
    const StorageGeneration live = storage.generation;
    if (!live.is_known()) {
        hold_(slot, storage);
        ++unnamed_results_;
        return true;
    }
    if (is_unseen_(live)) {
        generations_.set(slot.raw(), live);
        note_storage_(live);
        return true;
    }
    const SlotWalk walk = walk_slots_(live);
    if (walk.is_held) {
        // A slot that the iteration did not reach holds a storage of the iteration before.  So
        // only the slots of the earlier entries count.
        for (const Entry& entry : passed_entries_()) {
            if (generation_of_(entry.slot) == live) return false;
        }
        // The storage now belongs to the result.  So a later slot with it holds no storage, and
        // its next tensor does not agree at once.
        const uint32_t slots = ::fixy::narrow<uint32_t>(generations_.size()).expect("the slots fit a slot id");
        for (uint32_t later = 0; later < slots; ++later) {
            if (generation_of_(SlotId{later}) != live) continue;
            generations_.set(later, StorageGeneration{});
            addresses_.set(later, ::fixy::AddressKey::of_null());
        }
    }
    generations_.set(slot.raw(), live);
    // The result is in the list already or older than it, so the list stays, unless the newest
    // storage of the slots is older than the newest one of the list.
    const StorageGeneration newest = is_newer_(live, walk.newest) ? live : walk.newest;
    if (!is_partial_ && newest != newest_) restart_list_(newest);
    return true;
}

bool ResultStorages::agrees_by_search_(Entry entry, StorageKey live) noexcept {
    const bool has_no_storage = holds_address_(entry.slot, ::fixy::AddressKey::of_null());
    if (entry.use == SlotUse::outside || has_no_storage) {
        if (is_made_(live)) return false;
        hold_(entry.slot, live);
        // The slot of a passed op can be the slot of its result.
        if (entry.use == SlotUse::held && !live.generation.is_known()) ++unnamed_results_;
        return true;
    }
    return !live.generation.is_known() && holds_address_(entry.slot, live.address);
}

}  // namespace crucible
