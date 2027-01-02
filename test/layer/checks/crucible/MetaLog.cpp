// The compile-time checks of crucible/MetaLog.h.

#include <crucible/MetaLog.h>
#include <crucible/ValidatedOp.h>

#include <cstdint>

namespace crucible {

// The count of the records of an op is the sum of two counts of 16 bits, so
// they fit one run (the door of an op, ValidatedOpDoor).  Each log holds the
// largest run, so the write of an append tests no count (the check file of
// foundation/alloc/ReservedRing.h pins the doors of a run).
static_assert(uint32_t{::fixy::max_of<uint16_t>} + uint32_t{::fixy::max_of<uint16_t>} <= kMostMetaRunRecords);
static_assert(kMostMetaRunRecords <= MetaLog::MIN_CAPACITY);
static_assert(MetaLog::DEFAULT_CAPACITY == kMetaLogCapacity);

// A log asks for huge pages only on a host whose kernel compacts for no fault with the advice.  The
// preset of the kernel, madvise, is no such setting, and neither is a setting that cannot be read.
[[nodiscard]] consteval bool takes_huge_pages_only_where_no_fault_waits() noexcept {
    using enum ::fixy::pages::ThpDefrag;
    using Setting = ::fixy::Result<::fixy::pages::ThpDefrag, ::foundation::os::Errno>;
    return log_pages_of(Setting{defer}) == LogPages::huge && log_pages_of(Setting{never}) == LogPages::huge
        && log_pages_of(Setting{madvise}) == LogPages::small && log_pages_of(Setting{always}) == LogPages::small
        && log_pages_of(Setting{defer_and_madvise}) == LogPages::small
        && log_pages_of(Setting{::fixy::err(::foundation::os::Errno::enoent)}) == LogPages::small;
}
static_assert(takes_huge_pages_only_where_no_fault_waits());

// The capacity of a budget: the largest power of two of records whose bytes
// fit the budget, from MIN_CAPACITY up to MAX_CAPACITY.  A segment is a whole
// count of pages of 4 KiB, so the pages of one segment hold no byte of the
// next.
static_assert(MetaLog::capacity_of(MetaLog::DEFAULT_BUDGET) == MetaLog::DEFAULT_CAPACITY);
static_assert(MetaLog::capacity_of(::fixy::ByteCount{MetaLog::DEFAULT_BUDGET.raw() - 1})
              == MetaLog::DEFAULT_CAPACITY / 2);
static_assert(MetaLog::capacity_of(::fixy::ByteCount{0}) == MetaLog::MIN_CAPACITY);
static_assert(MetaLog::capacity_of(::fixy::ByteCount{uint64_t{1} << 62}) == MetaLog::MAX_CAPACITY);
static_assert(MetaLog::SEGMENT_RECORDS * sizeof(TensorMeta) % 4096 == 0);
// The records of one live op fit one segment, so they cross at most one border.
static_assert(kMostLiveRecords <= MetaLog::SEGMENT_RECORDS);
// The smallest log has a segment for each step of its start and of a producer
// that appends.
static_assert(MetaLog::MIN_CAPACITY >= MetaLog::START_READY * MetaLog::SEGMENT_RECORDS);
static_assert(MetaLog::REST_READY <= MetaLog::RECORD_READY && MetaLog::RECORD_READY <= MetaLog::START_READY
              && MetaLog::START_READY <= MetaLog::MOST_READY);
static_assert(MetaLog::RECORD_READY % 4 == 0, "the drain stage tells after a quarter of the ready segments");
// The small segments hold the ready ones of a rest and the one of the producer.
static_assert(MetaLog::SMALL_SEGMENTS.raw() > MetaLog::REST_READY);

// The door of a fixed extent takes each extent up to the largest run, and the
// checked door takes only the dynamic extent.
static_assert(MetaRunFixedExtent<1> && MetaRunFixedExtent<kMostMetaRunRecords>);
static_assert(!MetaRunFixedExtent<kMostMetaRunRecords + 1> && !MetaRunFixedExtent<::fixy::dynamic_extent>);
static_assert(MetaRunDynamicExtent<::fixy::dynamic_extent> && !MetaRunDynamicExtent<4>);

// The state of each side lives in its end, on a cache line of its own.  An end
// holds the Ref of its log and then its state, so the state starts the second
// line of the end, and no line of a side is the line of head_ or of tail_.
static_assert(alignof(MetaLog::producer_state) == 64 && sizeof(MetaLog::producer_state) == 64);
static_assert(sizeof(MetaLog::Producer) == 128 && alignof(MetaLog::Producer) == 64);
static_assert(alignof(MetaLog::consumer_state) == 64 && sizeof(MetaLog::consumer_state) == 64);
static_assert(sizeof(MetaLog::Consumer) == 128 && alignof(MetaLog::Consumer) == 64);

// The facts of a log for its budget: the records of its capacity, in a ring with as many again.  The
// own pages are the ranges of the two rings, and the heap has the two tables of the turns.
static_assert(::foundation::alloc::StatesPlacesOfSize<MetaLog> && !::foundation::alloc::StatesPlaces<MetaLog>);
static_assert(MetaLog::place_facts_of(MetaLog::DEFAULT_BUDGET).places.raw() == MetaLog::DEFAULT_CAPACITY
              && MetaLog::place_facts_of(MetaLog::DEFAULT_BUDGET).kept_empty.raw() == MetaLog::DEFAULT_CAPACITY);
static_assert(MetaLog::most_memory_of_budget(MetaLog::DEFAULT_BUDGET).own_pages.raw()
              == 2 * MetaLog::DEFAULT_BUDGET.raw() + 2 * size_t{MetaLog::TAIL_CAPACITY} * sizeof(ScalarTail)
                     + (size_t{8} << 20));
static_assert(MetaLog::most_memory_of_budget(MetaLog::DEFAULT_BUDGET).heap.raw() >= 2 * 4 * (256 + 64));

// The position past a run is the start of the run plus its count.
inline constexpr ValidMetaAppendCount kThreeRecords =
    ::fixy::mint_refined<ValidMetaAppendCount::predicate_type{}, ValidMetaAppendCount::value_type>(3u);
static_assert(advance_meta_index(MetaIndex{7}, kThreeRecords) == MetaIndex{10});
static_assert(advance_meta_index(MetaIndex{(uint64_t{1} << 32) - 1}, kThreeRecords)
                  == MetaIndex{(uint64_t{1} << 32) + 2},
              "the position passes 2^32 with no wrap");

}  // namespace crucible
