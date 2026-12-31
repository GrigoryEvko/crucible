#pragma once

// The base of the build stage of the background pipeline: the last region that the stage built,
// for a compare with the next iteration (crucible/BackgroundThread.h).
//
//   RegionBase base{}     no base
//   base.is_some()        true while the stage has one
//
// Why the stage compares
//   A program in a loop gives the same ops in each iteration.  The region of such an iteration is
//   the region that the stage built last, so a new graph, a new copy of the records and a new
//   memory plan give nothing.  The stage compares the iteration with its base, and it builds only
//   an iteration that is not equal.  For an equal one it sends a message with no region
//   (RepeatedRegion), and the publish stage publishes the same region again.
//
// Equal iterations
//   The build is a function of the ops, of their records, of the numerics, and of one fact of the
//   addresses: which tensors share a storage.  Two iterations with equal inputs of that function
//   have one region, bit for bit.  The compare is whole and reads no hash:
//     - the numerics and the count of the ops
//     - each fact of an op (TraceEntry::IterationRule names the ones that it leaves out), its
//       scalars and its tail.  The value of a data scalar stays out, as in the content hash.
//       The replay of an op writes the value of the live op before anything reads it
//     - each field of a record, other than the three of ChangesEachIteration
//       (crucible/TensorFields.h)
//     - the storages.  Two tensors with an address share a storage in the new iteration exactly
//       when they share one in the base, and so do two tensors with none (the wiring)
//   A field that a person adds is in the compare with no edit, also when it has the mark of a pad:
//   the build stops until a list names it (equal_fields of foundation/core/FieldPairs.h).  The
//   compare leaves out only what the content hash leaves out, so two equal iterations have one name
//   (the check file of crucible/MerkleDag.h).
//
// Wiring
//   The build gives each storage key a slot at its first sight, so in the base each tensor with an
//   address has a slot, and all tensors of one slot have one key.  The compare asks two things of
//   the keys of the new iteration.  All tensors of one slot have one key there too.  And either no
//   key changed, or no two slots have one key, in the base and in the new iteration.  An allocator
//   can give the address of a dead storage to a new one, so two slots of the base can have one key.
//   A new iteration whose keys moved then takes a build.
//
//   A tensor with no address, such as one with no element, has no slot, and the generation of its
//   storage is all that tells it from another one.  The generations of these tensors must have one
//   pattern in the two iterations.
//
//   The compare does not ask whether a tensor with no address is on the storage of a tensor that
//   has one.  So an empty view of x is equal to an empty view of y at the same place.  Nothing
//   reads that fact from a region:
//     - the build gives a tensor with no address no slot and no source, and the planner reads only
//       slots
//     - the replay puts these tensors into one slot of their own and compares their storages only
//       with each other (value_slot_of and is_same_value of vessel/torch/crucible_fallback.cpp).
//       It takes the storages from the live forward, and not from the region
//       (Vigil::find_watched_empty)
//
// Life of the base
//   The base holds Views into the arena of the region, and it owns nothing.  The region goes to the
//   publish stage in the message of its build, and a move of a region moves no run of its arena.
//   The publish stage keeps the memory of the last region that came to it: in the region store
//   (BackgroundThread::base_region_), or in its own hand when it did not publish the region
//   (DroppedRegion of src/BackgroundThread.cpp).  It lets the memory go only when a later region
//   comes.  The build stage takes its new base before it sends that region, and the channel is
//   FIFO.  So no View of the base outlives the runs that it names.  The stage has no base at its
//   start and at its end, so no base passes from one run of the pipeline to the next.
//
//   No code writes the ops, the records and the slot ids of a region after its build.  The publish
//   stage writes the slots, the node and the plan of the region, and the base names none of them.
//   So the two stages read the runs at one time, and neither one waits.

#include <crucible/MerkleDag.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <fixy/Core.h>

#include <cstdint>

namespace crucible {

// Whether the build gave each storage key one slot, or gave two slots to one key.  The class has no
// default, so each code that builds the parts of a region states it (must_be_given of
// foundation/core/MustBeGiven.h).
class SlotKeys final {
public:
    enum class Found : uint8_t {
        two_slots_with_one_key,
        one_slot_for_each_key,
    };

    explicit constexpr SlotKeys(Found found) noexcept : found_{found} {}

    [[nodiscard]] constexpr bool has_one_slot_for_each_key() const noexcept {
        return found_ == Found::one_slot_for_each_key;
    }

private:
    Found found_;
};

// The build stage is the one user.
struct RegionBase {
    ::fixy::View<TraceEntry const> ops{};
    // The records of the ops in their order, the inputs of an op and then its outputs.
    ::fixy::View<TensorMeta const> metas{};
    // The slot of each record, or no slot for a tensor with no address.
    ::fixy::View<SlotId const> slot_ids{};
    uint32_t num_slots = 0;
    // With no base, no code reads it.
    SlotKeys slot_keys{SlotKeys::Found::two_slots_with_one_key};
    FoldableNumericsHash numerics = kDefaultNumerics;

    // A region has at least one op, because the detect stage cuts no empty work.
    [[nodiscard]] bool is_some() const noexcept { return ops.size() != 0; }
};

}  // namespace crucible
