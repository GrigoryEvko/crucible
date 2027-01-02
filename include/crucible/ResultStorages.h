#pragma once

// The storages of the slots of a replay that computes from the plan of its region.
//
//   storages.start(alloc, region, plan_slots, resume_op)
//                       the list of the tensors to compare, and no storage in each slot
//   storages.start_iteration()
//                       the first op of an iteration comes next
//   storages.agrees(matched, live)
//                       true when each tensor of the live op has the storage that the
//                       region says
//
// Program of a region
//   The build gives one slot to one storage of an iteration.  A kernel of the plan reads
//   the bytes of the slot of each input, and writes the slot of each output.  So the plan
//   gives the results of the live program only when the two programs move each tensor in
//   the same way.  The guard of an op folds the sizes and the strides of its tensors, and
//   no storage.  So a program that reads the result of another op of the same sizes passes
//   the guard, and a kernel would read the bytes of the wrong one.
//   A replay that only follows the front end reads no byte of the plan, so it makes none of
//   these compares (ReplayUse of crucible/CrucibleContext.h).
//
// Entries
//   The list has the entries of each op in the order of its records, the inputs first.  An
//   entry names one record of the live op, its slot, and what the region says of the slot
//   there:
//     held      an earlier tensor of the iteration has the slot.  The live tensor has the
//               storage of that one.  This is the read of a result, and also an output
//               that the op gives back in the storage of an input, such as a view.
//     result    an output is the first tensor of a pooled slot.  The op makes the storage.
//               The live output is then in no storage of an earlier tensor of the
//               iteration, such as an input of the op.  Else a later write in place would
//               reach two tensors, and the region knows one.
//     outside   the first tensor of an external slot, such as a parameter or a batch.  The
//               live tensor is in no storage that an op of this iteration made.  Else the
//               program reads a result, and the region has no edge from the op that made it.
//               The same holds for an input that is the first tensor of a pooled slot: a
//               nested copy_ writes the new result of its parent before the parent gives it.
//   A second list has the position past the last entry of each op.  The entries of an op start
//   at the cursor, where the op before it ended.  A cursor past that position ends the process.
//   The later reads of an external slot have no entry, because crucible/ExternalStorages.h
//   compares them for each replay.  A tensor with no address has no slot in the region, so a
//   live tensor of an entry has one.
//
// Storages
//   A known generation names one data block of the process (StorageGeneration of
//   crucible/Types.h).  So the usual compare is one compare of 32 bits, and it reads no
//   address.  A storage with no known generation compares by the address of its first
//   byte.  Such an address names one storage while the storage lives.  Two tensors of an
//   iteration with one address and no known generation count as one storage, as in
//   crucible/ExternalStorages.h.
//
// New storages
//   A new block usually has the greatest generation of all.  So a result that is newer than
//   each storage that the replay saw is in no earlier one, and that is one compare.  Another
//   result is a block that an op made before the ops inside it.  It is some blocks older, so
//   the cold path finds its place in a short list of the newest storages.  Each other storage
//   of a slot is older than that list.
//   An outside tensor with the storage of the iteration before agrees at once.  Another one,
//   such as a new batch or the block that an outer op made for an op inside it, asks the same
//   list.
//   A walk of all slots answers for a storage that is older than the list.  The count of the
//   blocks has 31 bits and then starts again, so the generations fall at its end.  The walk
//   then takes the list down to the storages that the slots hold.
//
// Start in the middle of an iteration
//   A replay that starts after an alignment or a switch of the region passed the ops before
//   that point.  Their slots hold no storage, so the next tensor of such a slot gives it one.
//   No kernel made the results of these ops, and a kernel reads them from their storages, as
//   it reads an outside tensor.  Up to the end of that iteration, each result takes the cold
//   path and the walk.  The cold path also compares it with the inputs of its op.
//
// Only the producer thread of the Vigil reads or writes an object of the class.  A
// generation and an address change from run to run, and no order comes from them.

#include <crucible/MerkleDag.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

class ResultStorages final {
public:
    constexpr ResultStorages() noexcept = default;
    ResultStorages(ResultStorages const&) = delete("the storages belong to the active region of one context");
    ResultStorages&
    operator=(ResultStorages const&) = delete("the storages belong to the active region of one context");
    ResultStorages(ResultStorages&&) = delete("the storages belong to the active region of one context");
    ResultStorages& operator=(ResultStorages&&) = delete("the storages belong to the active region of one context");
    ~ResultStorages() = default;

    // Lists the tensors of the region, and gives each slot no storage.  The replay goes on
    // at resume_op.  Complexity: linear in the tensors of the region and the slots.
    void start(::foundation::effects::Alloc alloc, RegionNode const& region, ::fixy::View<const TensorSlot> plan_slots,
               OpIndex resume_op) noexcept;

    // Ends the list of the region.
    void clear() noexcept;

    // Takes the list back to its first entry.  Each slot keeps its storage until the first
    // tensor of the slot in the new iteration.  O(1), and O(slots) after an iteration that
    // started in the middle.
    CRUCIBLE_INLINE void start_iteration() noexcept {
        if (is_partial_) [[unlikely]]
            end_partial_iteration_();
        next_ = 0;
        unnamed_results_ = 0;
    }

    // True when each tensor of the live op agrees with the region (the entries).  The
    // replay calls it one time for each op, in the order of the ops.  False for an op of
    // another program, and the replay ends there.  Complexity: O(the entries of the op), and
    // O(the slots and the earlier entries of the iteration) on the cold paths.
    [[nodiscard]] CRUCIBLE_INLINE bool agrees(OpIndex matched, ValidatedOp const& live) noexcept {
        return compare_each(matched, live.metas()) || agrees_from_cursor(matched, live.metas(), live.input_records());
    }

    // The two steps of agrees(), for the records of the live op.  The first one makes one
    // compare for each tensor.  False at the first tensor that does not agree at one compare,
    // and the cursor is then at its entry.  The second step answers for that tensor and for each
    // one after it.
    [[nodiscard]] CRUCIBLE_INLINE bool compare_each(OpIndex matched, ::fixy::View<const TensorMeta> records) noexcept {
        const uint32_t end = *ends_.view().get(matched.raw()).expect("each op of the region has an end");
        uint32_t position = next_;
        for (const Entry& entry :
             entries_.view().window(position, end - position).expect("the entries of an op are in the list")) {
            if (entry.record >= records.size()) [[unlikely]]
                break;
            const StorageGeneration storage =
                records.get(entry.record).expect("the test above keeps it below the count")->storage_generation;
            if (entry.use == SlotUse::result) {
                if (!is_newer_(storage, newest_)) [[unlikely]]
                    break;
                generations_.set(entry.slot.raw(), storage);
                take_newest_(storage);
            } else if (!storage.is_known() || generation_of_(entry.slot) != storage) [[unlikely]] {
                break;
            }
            ++position;
        }
        next_ = position;
        return position == end;
    }
    [[nodiscard]] bool agrees_from_cursor(OpIndex matched, ::fixy::View<const TensorMeta> records,
                                          ::fixy::View<const TensorMeta> inputs) noexcept;

    // Ends the compares of the iteration at an op of another program.  The cursor stands at no
    // entry then, so an op of the same iteration ends the process, and it does not pass with a
    // part of its compares.  A new iteration and a new start set the cursor again.  O(1).
    void stop() noexcept { next_ = kNoEntry; }

private:
    // The check file of this header pins the size of an entry.
    friend struct ResultStoragesCheck;

    // What the region says of the slot of a tensor (the entries).
    enum class SlotUse : uint8_t {
        held,
        result,
        outside,
    };

    struct Entry {
        SlotId slot{};
        // The record of the live op: the inputs, and then the outputs.
        uint16_t record = 0;
        SlotUse use = SlotUse::held;
        [[maybe_unused]] uint8_t pad = 0;
    };

    // What one walk of the slots says of a storage: the newest storage of a slot, and whether
    // a slot holds the storage.
    struct SlotWalk {
        StorageGeneration newest{};
        bool is_held = false;
        [[maybe_unused]] ::fixy::FixedArray<uint8_t, 3> pad{};
    };

    // True for a known generation that is greater than the other one, which is known or none.
    // The words of the storages with no known generation have their top bit set, so one compare
    // of the signed words refuses them too.
    [[nodiscard]] CRUCIBLE_INLINE static bool is_newer_(StorageGeneration live, StorageGeneration seen) noexcept {
        return ::fixy::bit_cast<int32_t>(live.raw()) > ::fixy::bit_cast<int32_t>(seen.raw());
    }

    // The generation of the storage of a slot, or none.
    [[nodiscard]] CRUCIBLE_INLINE StorageGeneration generation_of_(SlotId slot) const noexcept {
        return *generations_.view().get(slot.raw()).expect("each slot of the plan has a generation");
    }

    // Puts a storage that is newer than each one of the list into the place of the oldest one.
    CRUCIBLE_INLINE void take_newest_(StorageGeneration live) noexcept {
        recent_.set(oldest_place_, live);
        oldest_place_ = oldest_place_.next_cyclic();
        newest_ = live;
    }

    // The answer for the tensor of the entry at the cursor, and then the cursor goes past it.
    // False when the live op is one of another program.
    [[nodiscard]] bool agrees_at_cursor_(::fixy::View<const TensorMeta> records,
                                         ::fixy::View<const TensorMeta> inputs) noexcept;

    void end_partial_iteration_() noexcept;
    // Takes a result that is not the newest storage, or has no known generation, for the entry
    // at the cursor.  The caller compared it with the inputs of its op.  False when an earlier
    // tensor of the iteration has the known generation.  A result with none can have the address
    // of a storage that ended, so the inputs alone decide for it.
    [[nodiscard]] bool takes_old_result_(SlotId slot, StorageKey storage) noexcept;
    // The answer for a tensor whose slot holds another generation, or whose generation is
    // not known: a new outside storage, the first tensor of a slot that the start passed, a
    // storage that compares by its address, or another program.
    [[nodiscard]] bool agrees_by_search_(Entry entry, StorageKey live) noexcept;
    // True when an op of this iteration made the storage, for an entry before the cursor.
    [[nodiscard]] bool is_made_(StorageKey const& live) const noexcept;
    [[nodiscard]] SlotWalk walk_slots_(StorageGeneration live) const noexcept;
    // True when the list of the newest storages proves that no slot holds the generation.
    [[nodiscard]] bool is_unseen_(StorageGeneration live) const noexcept;
    // Puts the generation that a slot takes into the list, when it is newer than the oldest one.
    void note_storage_(StorageGeneration live) noexcept;
    // Makes the generation the whole list.  No slot holds a newer one.
    void restart_list_(StorageGeneration newest) noexcept;
    // Gives the slot the storage of a tensor that no op of this iteration made.
    void hold_(SlotId slot, StorageKey const& live) noexcept;
    // True when the slot holds a storage with no known generation at the address, and for the
    // null address when the slot holds no storage.  The address counts only for a slot with the
    // generation none: a slot that takes a known generation keeps its last address, because the
    // usual compare writes the generation alone.
    [[nodiscard]] bool holds_address_(SlotId slot, ::fixy::AddressKey address) const noexcept;
    [[nodiscard]] ::fixy::View<const Entry> passed_entries_() const noexcept;

    ::fixy::HeapArray<Entry, ::fixy::UntilReplaced> entries_{};
    // The position past the last entry of each op.
    ::fixy::HeapArray<uint32_t, ::fixy::UntilReplaced> ends_{};
    // The generation of the storage of each slot, or none for a slot with no storage and for
    // a storage with no known generation.
    ::fixy::HeapArray<StorageGeneration, ::fixy::UntilReplaced> generations_{};
    // The address of the storage of each slot with the generation none, or the null address for
    // no storage.  The address of another slot says nothing (holds_address_).
    ::fixy::HeapArray<::fixy::AddressKey, ::fixy::UntilReplaced> addresses_{};
    // The position of the next entry, or kNoEntry after an op of another program (stop).
    static constexpr uint32_t kNoEntry = ~uint32_t{0};
    uint32_t next_ = 0;
    // The newest storage of the list.  No slot holds a newer one.  In an iteration that started
    // in the middle, it is the greatest generation of all, and the list holds no other one.
    StorageGeneration newest_{};
    // The newest storages, in the order of their generations from the place of the oldest one
    // on.  Each storage of a slot that is not in the list is older than each one of the list.
    static constexpr std::size_t kRecentStorages = 8;
    ::fixy::Index<kRecentStorages> oldest_place_{::fixy::index<0>()};
    // The storages with no known generation of the results of this iteration, and of the slots
    // that the start passed.
    uint32_t unnamed_results_ = 0;
    ::fixy::FixedArray<StorageGeneration, kRecentStorages> recent_{};
    // True up to the end of an iteration that started in the middle.
    bool is_partial_ = false;
    [[maybe_unused]] ::fixy::FixedArray<uint8_t, 7> pad_{};
};

}  // namespace crucible
