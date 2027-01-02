// The two walks of the window table of crucible/IterationHistory.h: the rebuild of the whole table, and the
// split of one bucket.  No op runs a loop of them on its usual path, so each unit that uses the detector
// holds only their calls.

#include <crucible/IterationHistory.h>

#include <fixy/Core.h>
#include <foundation/contracts/Pre.h>
#include <foundation/effects/Effect.h>
#include <foundation/reflect/Mix.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

::fixy::Result<::fixy::Unit, ::fixy::AllocError> IterationWindowTable::try_rebuild(::foundation::effects::Alloc alloc,
                                                                                   IterationHistory& history,
                                                                                   uint64_t base,
                                                                                   uint64_t end) noexcept {
    CRUCIBLE_PRE(base <= end);
    clear();
    while (slots_.size() * 3 < (end - base) * 8) {
        CRUCIBLE_TRY(added, slots_.try_append_chunk(alloc));
        static_cast<void>(added);
    }
    // Two arrays, and not one of pairs: a store of two words and then a load of the
    // pair would wait for the stores.
    ::fixy::FixedArray<uint64_t, GROUP_WINDOWS> fingerprints{};
    ::fixy::FixedArray<uint64_t, GROUP_WINDOWS> hashes{};
    for (uint64_t first = base; first + IterationHistory::K <= end; first += GROUP_WINDOWS) {
        const uint64_t count = ::fixy::min(uint64_t{GROUP_WINDOWS}, end + 1 - IterationHistory::K - first);
        for (const ::fixy::Index<GROUP_WINDOWS> place : hashes.indices()) {
            if (place.raw() >= count) break;
            const uint64_t fingerprint = history.window_fingerprint(first + place.raw());
            const uint64_t hash = ::foundation::reflect::fmix64(fingerprint);
            fingerprints.set(place, fingerprint);
            hashes.set(place, hash);
            slots_.prefetch_row<0, ::fixy::PrefetchAccess::write>(position_of_(hash, 0));
        }
        for (const ::fixy::Index<GROUP_WINDOWS> place : hashes.indices()) {
            if (place.raw() >= count) break;
            const uint64_t start = first + place.raw();
            history.set_earlier_link(start,
                                     exchange_hashed_(history, base, start, fingerprints.at(place), hashes.at(place)));
        }
    }
    return ::fixy::Unit{};
}

::fixy::Result<::fixy::Unit, ::fixy::AllocError> IterationWindowTable::try_split_(::foundation::effects::Alloc alloc,
                                                                                  IterationHistory const& history,
                                                                                  uint64_t base) noexcept {
    const uint64_t buckets = bucket_count();
    CRUCIBLE_TRY(added, slots_.try_append_chunk(alloc));
    if (buckets == 0) return added;
    // The new bucket has the number of the split bucket plus the level, so the
    // bit of the level in a hash names the one of the two.
    const uint64_t level = ::fixy::bit_floor(buckets);
    Bucket staying{};
    Bucket leaving{};
    for (const IterationWindowSlot slot : slots_.read_chunk<0>((buckets - level) * BUCKET_SLOTS)) {
        if (slot.is_empty()) continue;
        const uint64_t hash = hash_of_(history, slot.start_from(base));
        put_(((hash & level) == 0 ? staying : leaving), hash, slot);
    }
    slots_.write_chunk<0>((buckets - level) * BUCKET_SLOTS, staying);
    slots_.write_chunk<0>(buckets * BUCKET_SLOTS, leaving);
    return added;
}

}  // namespace crucible
