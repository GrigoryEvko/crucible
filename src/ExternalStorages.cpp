// The start of the rows of crucible/ExternalStorages.h, and the chains of a region that
// writes an external slot.

#include <crucible/ExternalStorages.h>

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

namespace {

// The buckets for one external slot, before the round to a power of two.
constexpr uint32_t kBucketsOfSlot = 2;

}  // namespace

void ExternalStorages::start(::foundation::effects::Alloc alloc, uint32_t slots) noexcept {
    clear();
    rows_ = ::fixy::mint_heap_array_with<Row>(alloc, ::fixy::HeapCount<Row>::of_width(slots),
                                              [](std::size_t) noexcept { return Row{}; });
}

void ExternalStorages::start_writes(::foundation::effects::Alloc alloc, uint32_t externals) noexcept {
    const uint32_t buckets =
        ::fixy::bit_ceil(::fixy::max(uint32_t{1}, ::fixy::saturating_mul(externals, kBucketsOfSlot)))
            .expect("a region has at most 2^30 external slots");
    links_ = ::fixy::mint_heap_array_with<Link>(
        alloc, ::fixy::HeapCount<Link>::expect_fits(rows_.size(), "a region has fewer slots than 2^32"),
        [](std::size_t) noexcept { return Link{}; });
    buckets_ = ::fixy::mint_heap_array_zeroed<uint32_t>(alloc, ::fixy::HeapCount<uint32_t>::of_width(buckets));
}

void ExternalStorages::clear() noexcept {
    rows_ = ::fixy::HeapArray<Row>{};
    links_ = ::fixy::HeapArray<Link>{};
    buckets_ = ::fixy::HeapArray<uint32_t>{};
}

bool ExternalStorages::note_read(SlotId slot) noexcept {
    Row row = row_of_(slot);
    if (row.has_read) return false;
    row.has_read = true;
    rows_.set(slot.raw(), row);
    return true;
}

void ExternalStorages::note_write(SlotId slot) noexcept {
    Row row = row_of_(slot);
    CRUCIBLE_FATAL_INVARIANT(has_writes_() && !row.has_storage);
    row.is_written = true;
    rows_.set(slot.raw(), row);
}

void ExternalStorages::note_first_read(SlotId slot, uint32_t position) noexcept {
    Link link = link_of_(slot);
    link.first_read = position;
    links_.set(slot.raw(), link);
}

void ExternalStorages::forget(SlotId slot) noexcept {
    // A context that lists no reads has no row.
    if (slot.raw() >= rows_.size()) return;
    Row row = row_of_(slot);
    if (!row.has_storage) return;
    if (has_writes_()) unchain_(slot, link_of_(slot));
    row.has_storage = false;
    rows_.set(slot.raw(), row);
}

// The hash of the address alone: two storages of one address are never alive at one time.
uint32_t ExternalStorages::bucket_of_(StorageKey const& key) const noexcept {
    return ::fixy::wrapping_narrow<uint32_t>(key.address.hash() & (buckets_.size() - 1));
}

ExternalStorages::Row ExternalStorages::row_of_(SlotId slot) const noexcept {
    return *rows_.view().get(slot.raw()).expect("each slot of the plan has a row");
}

ExternalStorages::Link ExternalStorages::link_of_(SlotId slot) const noexcept {
    return *links_.view().get(slot.raw()).expect("each slot of a region with a write has a link");
}

uint32_t ExternalStorages::first_of_(uint32_t bucket) const noexcept {
    return *buckets_.view().get(bucket).expect("the mask keeps the bucket below the count");
}

ExternalStorages::Taken ExternalStorages::take_with_search_(SlotId slot, StorageKey const& live,
                                                            ReadPlace place) noexcept {
    Row row = row_of_(slot);
    if (row.has_storage && !place.is_first) {
        const bool is_one_storage =
            row.address == live.address && (row.generation.is_unknown() || live.generation.is_unknown());
        if (!is_one_storage) return Taken::other_program;
    }
    if (has_writes_()) {
        // Most buckets are empty, so most storages need no walk.
        const uint32_t bucket = bucket_of_(live);
        if (first_of_(bucket) != kEnd && !admits_(row, live, place.position)) return Taken::other_program;
        Link link = link_of_(slot);
        if (row.has_storage) unchain_(slot, link);
        link.bucket = bucket;
        link.next = first_of_(bucket);
        links_.set(slot.raw(), link);
        buckets_.set(bucket, slot.raw() + 1);
    }
    row.address = live.address;
    row.generation = live.generation;
    row.has_storage = true;
    rows_.set(slot.raw(), row);
    return Taken::takes;
}

bool ExternalStorages::admits_(Row const& taker, StorageKey const& live, uint32_t position) noexcept {
    uint32_t sharers = 0;
    for (uint32_t link = first_of_(bucket_of_(live)); link != kEnd;) {
        const SlotId other{link - 1};
        const Link place = link_of_(other);
        link = place.next;
        const Row row = row_of_(other);
        if (!row.holds(live)) continue;
        if (!taker.is_written && !row.is_written) {
            if (++sharers == kMostSharers) return false;
            continue;
        }
        if (place.first_read < position) return false;
        // The storage of the iteration before.
        forget(other);
    }
    return true;
}

CRUCIBLE_INLINE void ExternalStorages::unchain_(SlotId slot, Link const& link) noexcept {
    if (first_of_(link.bucket) == slot.raw() + 1) [[likely]]
        buckets_.set(link.bucket, link.next);
    else
        unchain_later_(slot, link);
}

void ExternalStorages::unchain_later_(SlotId slot, Link const& link) noexcept {
    uint32_t before = first_of_(link.bucket);
    for (;;) {
        CRUCIBLE_FATAL_INVARIANT(before != kEnd);
        const SlotId earlier{before - 1};
        Link walked = link_of_(earlier);
        if (walked.next == slot.raw() + 1) {
            walked.next = link.next;
            links_.set(earlier.raw(), walked);
            return;
        }
        before = walked.next;
    }
}

}  // namespace crucible
