#pragma once

// The storages that the external slots of a replay hold.
//
//   storages.start(alloc, slots)
//                     an empty row for each slot of a plan
//   storages.note_read(slot)
//                     true for the first read of the slot in the list of the
//                     external reads, which is the read that binds it
//   storages.start_writes(alloc, externals)
//                     an op of the region can write an external slot, so the
//                     object also finds the slots of a storage (the chains)
//   storages.note_write(slot), storages.note_first_read(slot, read)
//                     the facts that the chains need: a slot with a write, and
//                     the position of the first read of a slot
//   storages.holds(slot, live)
//                     true when the slot holds the storage of a live input
//   storages.take(slot, live, place)
//                     the answer for a live input with another storage
//   storages.forget(slot)
//                     the slot holds no storage that a read of a replay gave it
//   storages.clear()  no row at all
//
// Program of a region
//   The build gives one slot to one storage of an iteration.  So a region says two
//   things about the storages of its program:
//     - Each read of a slot reads one storage.
//     - A write to a slot changes no other slot.  The region has no edge from the
//       write to a read of another slot.
//   A live iteration that breaks one of the two is an iteration of another program
//   with the same ops, such as a forward that read one buffer two times and now reads
//   two buffers.  The replay diverges at the read that breaks the rule.
//   Two slots that the region only reads can hold one storage.  Each op then reads the
//   bytes that the program reads, in each order of the ops.
//   The key of a storage is the key of the build: the address of its first byte
//   and its generation (storage_key of crucible/TensorMeta.h).
//
// Rows
//   Each slot has a row with the key of its storage, and a bit that tells whether an op
//   of the region can write it.  A storage in a slot with a write is in no other row.
//   Thus a live input with the key of its row agrees with the region, and the read needs
//   no search and no store.  A read with another key has two cases:
//     - An earlier read of the iteration gave the slot its storage.  This is
//       another program.  The one exception is a storage with an unknown
//       generation: its key holds the period of the allocator, and a new period
//       gives the same storage a new key.  So an equal address with an unknown
//       generation is the same storage.
//     - The read is the first one of the slot.  The slot takes the storage, such as the
//       one of a new batch.  When another slot has the key, and the region writes one of
//       the two, an earlier read of the iteration decides.  If it gave the other slot the
//       key, this is another program.  Else the key is one of the iteration before, and
//       the row of the other slot becomes empty.  So the rule holds for a write before
//       the other read and for a write after it.
//   That exception holds for the reads of one slot, and not for two slots.  A storage with
//   an unknown generation that lives across two periods has two keys, and the build gives
//   it two slots (StorageGeneration of crucible/Types.h).  So a region can have the two
//   slots in its own program, and an equal address in them is no other program.  The region
//   then has no edge between the two slots, as the build gave it none.
//   A slot that takes its first storage in the middle of an iteration, after an
//   alignment or a switch of the region, has an empty row before, so its read binds it.
//   The reads before that point are in no row.  Their ops ran already, so the region gives
//   them no order, and the next iteration compares their storages.
//
// Chains
//   A region that writes no external slot has no chain: no storage in two slots breaks a
//   rule there, so a first read writes its row and asks nothing more.
//   A region with a write has a chain of slots for each bucket of the addresses.  Each
//   slot with a storage is in the chain of its address, and it keeps the number of its
//   bucket.  The region has at least two buckets for each external slot, so a chain is
//   short.  At most kMostSharers slots hold one key, and a storage in more slots is another
//   program, so the slots of one key do not make a chain long.  Thus a take is O(1)
//   expected, also when each slot takes another storage in each iteration.
//
// Only the producer thread of the Vigil reads or writes an object of the class.
// An address changes from run to run, and the chains give no order.

#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

class ExternalStorages final {
public:
    // The answer to a read whose storage is not the one of the row.
    enum class Taken : uint8_t {
        // The slot holds the storage of the live input now.
        takes,
        // The live iteration is an iteration of another program.
        other_program,
    };

    // The place of a read in the list of the external reads.
    struct ReadPlace {
        uint32_t position = 0;
        // True for the first read of its slot in the list.
        bool is_first = false;
    };

    // The most slots of a region with a write that hold one storage.
    static constexpr uint32_t kMostSharers = 32;

    constexpr ExternalStorages() noexcept = default;
    ExternalStorages(ExternalStorages const&) = delete("the rows belong to the active region of one context");
    ExternalStorages&
    operator=(ExternalStorages const&) = delete("the rows belong to the active region of one context");
    ExternalStorages(ExternalStorages&&) = delete("the rows belong to the active region of one context");
    ExternalStorages& operator=(ExternalStorages&&) = delete("the rows belong to the active region of one context");
    ~ExternalStorages() = default;

    // Gives each of the slots an empty row, and ends the chains of an earlier region.
    // Complexity: linear in the slots.
    void start(::foundation::effects::Alloc alloc, uint32_t slots) noexcept;

    // True for the first call with the slot.  The caller notes the reads in the order of
    // the list.  O(1).
    [[nodiscard]] bool note_read(SlotId slot) noexcept;

    // Starts the chains for the external slots of a region with a write.  No row holds a
    // storage yet.  Complexity: linear in the slots and the external ones.
    void start_writes(::foundation::effects::Alloc alloc, uint32_t externals) noexcept;
    // Notes that an op of the region can write the storage of the slot.  O(1).
    void note_write(SlotId slot) noexcept;
    // Notes the position of the first read of the slot.  O(1).
    void note_first_read(SlotId slot, uint32_t position) noexcept;

    void clear() noexcept;

    // True when the slot holds the storage of the key.  O(1).
    [[nodiscard]] CRUCIBLE_INLINE bool holds(SlotId slot, StorageKey const& live) const noexcept {
        // A loop over the Option and no closure, because each unit with a Vigil compiles it.
        for (auto const& row : rows_.view().get(slot.raw()))
            return row->holds(live);
        return false;
    }

    // Gives the slot the storage of a live input at a place of the list (the rows).
    // The caller asked holds() first.  Complexity: O(1) with no chain, and O(1) expected
    // with chains.
    [[nodiscard]] CRUCIBLE_INLINE Taken take(SlotId slot, StorageKey live, ReadPlace place) noexcept {
        if (place.is_first && !has_writes_()) [[likely]] {
            rows_.set(slot.raw(), Row::of(live));
            return Taken::takes;
        }
        return take_with_search_(slot, live, place);
    }

    // Empties the row of a slot whose storage did not come from a read of a replay,
    // such as one that an owner registered, and of a slot whose input has no
    // storage.  The next read of the slot takes its storage.  O(1) expected.
    void forget(SlotId slot) noexcept;

private:
    // The check file of this header pins the size of a row.
    friend struct ExternalStoragesCheck;

    struct Row {
        ::fixy::AddressKey address = ::fixy::mint_address_key(static_cast<void const*>(nullptr));
        StorageGeneration generation{};
        bool has_storage = false;
        bool has_read = false;
        bool is_written = false;
        [[maybe_unused]] uint8_t pad = 0;

        // The row of a slot of a region that writes no external slot.
        [[nodiscard]] CRUCIBLE_INLINE static Row of(StorageKey const& key) noexcept {
            return Row{.address = key.address,
                       .generation = key.generation,
                       .has_storage = true,
                       .has_read = true,
                       .is_written = false,
                       .pad = 0};
        }

        [[nodiscard]] CRUCIBLE_INLINE bool holds(StorageKey const& key) const noexcept {
            return address == key.address && generation == key.generation && has_storage;
        }
    };

    static constexpr uint32_t kNoRead = ~uint32_t{0};
    // The end of a chain.  Each other link is the id of a slot plus one.
    static constexpr uint32_t kEnd = 0;

    // The part of a slot in the chains.
    struct Link {
        // The bucket of the chain of the slot, while its row holds a storage.
        uint32_t bucket = 0;
        uint32_t next = kEnd;
        // The position of the first read of the slot, or kNoRead for a slot with none.
        uint32_t first_read = kNoRead;
    };

    [[nodiscard]] CRUCIBLE_INLINE bool has_writes_() const noexcept { return buckets_.size() != 0; }

    // The part of take for a region with a write, and for a later read of a slot.  The key comes
    // by value, so the usual part of take keeps it in registers.
    [[nodiscard]] Taken take_with_search_(SlotId slot, StorageKey live, ReadPlace place) noexcept;
    // False when another slot of an earlier read of the iteration holds the storage, and
    // the region writes one of the two.  Empties each other row of the storage that breaks
    // the rule.
    [[nodiscard]] bool admits_(Row const& taker, StorageKey const& live, uint32_t position) noexcept;
    // Takes the slot out of the chain that its link names, where it is the first one or a
    // later one.
    void unchain_(SlotId slot, Link const& link) noexcept;
    void unchain_later_(SlotId slot, Link const& link) noexcept;

    [[nodiscard]] uint32_t bucket_of_(StorageKey const& key) const noexcept;
    [[nodiscard]] Row row_of_(SlotId slot) const noexcept;
    [[nodiscard]] Link link_of_(SlotId slot) const noexcept;
    [[nodiscard]] uint32_t first_of_(uint32_t bucket) const noexcept;

    // The storage of each slot of the plan.
    ::fixy::HeapArray<Row, ::fixy::UntilReplaced> rows_{};
    // The part of each slot in the chains, or nothing for a region with no write.
    ::fixy::HeapArray<Link, ::fixy::UntilReplaced> links_{};
    // The first slot of the chain of each bucket.  Their count is a power of two, or zero
    // for a region with no write.
    ::fixy::HeapArray<uint32_t, ::fixy::UntilReplaced> buckets_{};
};

}  // namespace crucible
