#pragma once

// The positions of the tensors of a call by the address of their storage.
//
// A replay binds each external slot of a region to the one tensor of the call
// whose storage the slot holds.  A model with thousands of parameters gives a
// call with as many tensors and a region with as many external slots.  So the
// positions stand in chains by the hash of the address, and a find reads only
// the chain of its key.
//
// The hash of an address changes from run to run.  It places the chains, and
// the answer of a find does not depend on it.
//
// The worst case is one chain with all storages.  A find is then a search
// through each tensor of the call, and the finds of a region are quadratic.
// The hash mixes each bit of the address into the home, so the addresses of an
// allocator spread over the homes.  It has no secret, so it does not prevent a
// program that gives its tensors chosen addresses from the worst case.  Such a
// program gets a slower prepare and the same answers.
//
// The header holds no PyTorch type, so a test of each build can drive it.

#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace crucible::vessel::replay {

// The answer of a find: the last position whose tensor has the storage, and
// whether it is the only one.
struct StorageMatch {
    uint32_t position = 0;
    bool is_only = false;
};

class StoragePositions {
public:
    // The positions below count.  key_at gives the key of the storage of the
    // tensor at a position, or none for a position that no find gives.  One
    // allocation.  Linear in count.
    template <class KeyAt>
    StoragePositions(::foundation::effects::Alloc alloc, uint32_t count, KeyAt&& key_at) noexcept
        : slots_{
              ::fixy::mint_heap_array(alloc,
                                      ::fixy::HeapCount<Slot>::of_width(
                                          ::fixy::bit_ceil(::fixy::max(count, 1u)).expect("the tensors of one call")),
                                      Slot{})} {
        for (uint32_t position = 0; position < count; ++position) {
            for (::fixy::AddressKey const& key : key_at(position)) {
                const uint32_t home = home_of(key);
                Slot own = slot_at(position);
                own.key = ::fixy::some(key);
                own.older = slot_at(home).newest;
                slots_.set(position, own);
                Slot first = slot_at(home);
                first.newest = position;
                slots_.set(home, first);
            }
        }
    }

    // The tensor whose storage has the key, or none when no tensor has it.  The
    // walk stops at the second one, so many tensors of one storage cost no more
    // than two.  Linear in the chain of the key.
    [[nodiscard]] ::fixy::Option<StorageMatch> find(::fixy::AddressKey const& key) const noexcept {
        uint32_t last = kNoPosition;
        uint32_t position = slot_at(home_of(key)).newest;
        while (position != kNoPosition) {
            const Slot held = slot_at(position);
            if (held.key.is_some_and([&key](::fixy::AddressKey const& other) noexcept { return other == key; })) {
                if (last != kNoPosition) return ::fixy::some(StorageMatch{.position = last, .is_only = false});
                last = position;
            }
            position = held.older;
        }
        if (last == kNoPosition) return ::fixy::none;
        return ::fixy::some(StorageMatch{.position = last, .is_only = true});
    }

private:
    // No position: the end of a chain, and the chain of a home with no tensor.
    static constexpr uint32_t kNoPosition = UINT32_MAX;

    // The slot at an index holds two things that share no field: the start of
    // the chain whose home is the index, and the tensor whose position it is.
    struct Slot {
        ::fixy::Option<::fixy::AddressKey> key{::fixy::none};
        uint32_t older = kNoPosition;
        uint32_t newest = kNoPosition;
    };

    [[nodiscard]] Slot slot_at(uint32_t index) const noexcept {
        return *slots_.get(index).expect("a position and a home are below the count of the slots");
    }

    // The home of a key: the low bits of its hash, below the count of the slots,
    // which is a power of two.
    [[nodiscard]] uint32_t home_of(::fixy::AddressKey const& key) const noexcept {
        return ::fixy::narrow<uint32_t>(key.hash() & (slots_.size() - 1)).expect("a home below the count of the slots");
    }

    ::fixy::HeapArray<Slot, ::fixy::WithHolder> slots_;
};

}  // namespace crucible::vessel::replay
