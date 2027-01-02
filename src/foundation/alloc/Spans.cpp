// The bodies of the huge spans of the allocator of the base
// (foundation/alloc/Spans.h): the registry, the node stacks, the take of a
// span and its give at the end of its owner.  This file holds no variable:
// each word is a field of a SpanSource or of a record of its registry.

#include <foundation/alloc/Spans.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/MemoryLevel.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
#include <new>
#include <utility>

namespace foundation::alloc {

namespace {

// Writes zero over the old bytes of a span, through the caches below the start
// of a clear of the host, and past them from the start on.  The owner takes the
// bytes next, so the start is later than the one of a copy (the rule of a clear
// of foundation/os/StreamStart.h).  Fields that hold no span end the process.
// Complexity: linear in the old bytes.
void clear_old_bytes(core::detail::owner::UnwrittenSpanState const& held) noexcept {
    CRUCIBLE_FATAL_INVARIANT(held.span.source != nullptr && held.span.record != 0);
    if (held.old_bytes == 0) return;
    if (held.old_bytes < os::memory_clear_bytes()) {
        os::fill_run<os::StoreClass::through_caches>(held.span.first, std::uint8_t{0}, held.old_bytes);
    } else {
        os::fill_run<os::StoreClass::past_caches>(held.span.first, std::uint8_t{0}, held.old_bytes);
    }
}

// The other one of the two stacks of the kept spans.
[[nodiscard]] constexpr KeptStack other_of(KeptStack stack) noexcept {
    return stack == KeptStack::first ? KeptStack::second : KeptStack::first;
}

// The bytes of a span from the offset on, for a decommit.  The source commits each span that it
// maps whole (map_fresh_), so the commit of a part issues no call.
[[nodiscard]] os::CommittedRange committed_part(os::Reservation& span, core::ByteCount offset,
                                                core::ByteCount bytes) noexcept {
    os::ReservedRange const part =
        span.range(os::RangeStart{offset}, bytes).expect("a part of a span is a whole count of units inside it");
    return span.commit(part).expect("a span is committed whole, so no call can refuse a part of it");
}

}  // namespace

namespace detail {

// The bytes that a second request asks for: those of the span as they are, or zeros.
enum class AskedBytes : std::uint8_t {
    unwritten,
    zeroed,
};

// The one builder of a NodeSpan and of an UnwrittenSpan, and the one caller of the
// give of a source.
struct NodeSpanDoor {
    // The span of a take, whose first old bytes can hold the data of an owner before.
    [[nodiscard]] static UnwrittenSpan make(SpanSource& source, std::uint8_t* first, core::ByteCount bytes,
                                            SpanBuilt record, core::ByteCount old) noexcept {
        return UnwrittenSpan{&source, first, bytes.raw(), record, old.raw()};
    }

    // The span of the fields of an UnwrittenSpan whose old bytes the caller cleared.
    [[nodiscard]] static NodeSpan make_zeroed(core::detail::owner::NodeSpanState const& span) noexcept {
        return NodeSpan{span.source, span.first, span.bytes, SpanVoucher::built_of_word_(span.record)};
    }

    // The give of the span of the word of the record that the state of a
    // NodeSpan holds: the word that make() took from the Built of the record.
    static void give_word(SpanSource& source, std::uint32_t word) noexcept {
        source.give_(SpanVoucher::built_of_word_(word));
    }

    // The address of a span of the request, whose owner keeps no record.  The span
    // gives its state up, so its end gives nothing back, and only give_address()
    // does.  The second form clears the old bytes, so each byte of its span reads
    // zero.  It builds no NodeSpan, because only the address leaves it.
    [[nodiscard]] static core::Result<AddressWord, AllocError> take_address(SpanSource& source,
                                                                            SpanRequest const& request) noexcept {
        CRUCIBLE_TRY(span, source.take_unwritten(request));
        return AddressWord{__builtin_bit_cast(std::uint64_t, span.take_state_().span.first)};
    }
    [[nodiscard]] static core::Result<AddressWord, AllocError>
    take_zeroed_address(SpanSource& source, SpanRequest const& request) noexcept {
        CRUCIBLE_TRY(span, source.take_unwritten(request));
        clear_old_bytes(span.state_);
        return AddressWord{__builtin_bit_cast(std::uint64_t, span.take_state_().span.first)};
    }

    // The same address of a span with no stack.
    [[nodiscard]] static core::Result<AddressWord, AllocError>
    take_stackless_address(SpanSource& source, SpanRequest const& request, AskedBytes asked) noexcept {
        CRUCIBLE_TRY(span, source.take_without_stack(request));
        if (asked == AskedBytes::zeroed) clear_old_bytes(span.state_);
        return AddressWord{__builtin_bit_cast(std::uint64_t, span.take_state_().span.first)};
    }

    // The same address for the second request of a caller that one of the two takes
    // refused just before.
    [[nodiscard]] static core::Result<AddressWord, AllocError>
    take_address_again(SpanSource& source, SpanRequest const& request, AskedBytes asked) noexcept {
        CRUCIBLE_TRY(span, source.take_again_(request));
        if (asked == AskedBytes::zeroed) clear_old_bytes(span.state_);
        return AddressWord{__builtin_bit_cast(std::uint64_t, span.take_state_().span.first)};
    }

    // The same address for a thread that writes the first bytes of the span right after the take,
    // and that can wait for the huge pages of these bytes.
    [[nodiscard]] static core::Result<AddressWord, AllocError> take_huge_address(SpanSource& source,
                                                                                 SpanRequest const& request,
                                                                                 core::ByteCount written_now,
                                                                                 core::Block block) noexcept {
        return source.take_unwritten_huge(request, written_now, block).map([](UnwrittenSpan span) noexcept {
            return AddressWord{__builtin_bit_cast(std::uint64_t, span.take_state_().span.first)};
        });
    }

    // The record of a span, from the word that its state took from the Built.
    [[nodiscard]] static SpanBuilt built_of(UnwrittenSpan const& span) noexcept {
        return SpanVoucher::built_of_word_(span.state_.span.record);
    }

    // Lowers the count of the old bytes to the bytes that can hold data (the purge).
    static void lower_old_bytes(UnwrittenSpan& span, core::ByteCount written) noexcept {
        span.state_.old_bytes = core::min(span.state_.old_bytes, written.raw());
    }

    // The give of a span whose address one of the takes gave.
    static void give_address(SpanSource& source, AddressWord first, core::ByteCount bytes) noexcept {
        source.give_at_(first, bytes);
    }

    // The proof of the record of the word that the state of a NodeSpan holds.
    [[nodiscard]] static SpanChecked checked_word(SpanSource const& source, std::uint32_t word) noexcept {
        return source.records_.view().checked(SpanVoucher::built_of_word_(word));
    }

    // The huge units of the record of the word that the state of a NodeSpan
    // holds.
    [[nodiscard]] static os::SpanUnitSet huge_units_word(SpanSource const& source, std::uint32_t word) noexcept {
        return source.huge_units_of_(SpanVoucher::built_of_word_(word));
    }
};

}  // namespace detail

namespace {

// The node of a placement (the node stacks).  An interleaved placement has no
// node.  An unknown placement takes the node of the calling thread, and node 0
// on a host that tells no node.
[[nodiscard]] CRUCIBLE_INLINE core::Option<os::NumaNodeId> node_of(os::Placement const& placement) noexcept {
    if (placement.kind() == os::PlacementKind::node) return core::some(placement.node());
    if (placement.kind() == os::PlacementKind::interleaved) return core::none;
    return core::some(os::current_node().match([](os::NumaNodeId found) noexcept { return found; },
                                               [](os::Errno) noexcept { return os::NumaNodeId::constant<0>(); }));
}

// The position of the stacks of a node, or none for no node and for a node with
// no stacks.
[[nodiscard]] core::Option<NodeStackIndex> slot_of(core::Option<os::NumaNodeId> const& node) noexcept {
    for (os::NumaNodeId const found : node)
        return node_stack_of(found);
    return core::none;
}

// The stack of a fresh span, or none for a request past the classes and for a
// node with no stacks (the spans).
[[nodiscard]] core::Option<SpanStack> stack_of(core::Option<SpanClass> const& span_class,
                                               core::Option<os::NumaNodeId> const& node) noexcept {
    for (SpanClass const chosen : span_class) {
        for (NodeStackIndex const slot : slot_of(node))
            return core::some(SpanStack{slot, chosen});
    }
    return core::none;
}

// The placement of a fresh span: its node, or the asked placement when that one
// has no node.
[[nodiscard]] os::Placement fresh_placement_of(os::Placement const& asked,
                                               core::Option<os::NumaNodeId> const& node) noexcept {
    for (os::NumaNodeId const found : node)
        return os::Placement::on_node(found);
    return asked;
}

// The units of 2 MiB that hold the bytes of a request, which has one byte or more.
[[nodiscard]] core::NonZeroCount units_of(core::ByteCount bytes) noexcept {
    std::size_t const unit_bytes = core::kHugePageBytes.raw();
    return core::NonZeroCount::check(core::ElementCount{(bytes.raw() + (unit_bytes - 1)) / unit_bytes})
        .expect("a request of one byte or more takes one unit");
}

// The bytes of a fresh mapping: those of the class of its stack, or the units of
// the request for a span with no stack.
[[nodiscard]] core::ByteCount mapped_bytes_of(core::Option<SpanStack> const& stack, std::size_t units) noexcept {
    for (SpanStack const own : stack)
        return span_class_bytes(own.span_class);
    return core::ByteCount{units * core::kHugePageBytes.raw()};
}

[[nodiscard]] std::uint8_t* bytes_at(std::uintptr_t address) noexcept {
    return __builtin_bit_cast(std::uint8_t*, address);
}

// The units of a span of the class.
[[nodiscard]] std::size_t units_of(SpanClass span_class) noexcept { return std::size_t{1} << span_class.raw(); }

// The set of the first count units: each unit of a span of count units.
[[nodiscard]] os::SpanUnitSet first_units(std::size_t count) noexcept {
    os::SpanUnitSet each{};
    for (std::size_t unit = 0; unit < count; ++unit)
        each.set(os::SpanUnitIndex::check(unit).expect("a span holds at most kMaxSpanUnits units"));
    return each;
}

// The place of the records of a registry.
[[nodiscard]] RecordPlace place_of_registry(SpanRegistry const& registry) noexcept {
    return RecordPlace{core::ByteCount{std::size_t{0}}, registry.records(), core::ByteCount{kSpanRegistryStepBytes}};
}

}  // namespace

namespace detail {

struct SpanRegistryDoor {
    [[nodiscard]] static SpanRegistry make(os::Reservation&& reservation) noexcept {
        return SpanRegistry{std::move(reservation)};
    }
};

}  // namespace detail

core::Result<SpanRegistry, os::Errno> reserve_span_registry(core::ElementCount records) noexcept {
    CRUCIBLE_FATAL_INVARIANT(records.raw() != 0 && records.raw() <= kMostSpanRecords);
    CRUCIBLE_TRY(reservation,
                 os::reserve(core::ByteCount{records.raw() * kSpanRecordBytes}, os::ReserveAlignment::page));
    return detail::SpanRegistryDoor::make(std::move(reservation));
}

SpanSource::SpanSource(SpanRegistry&& registry) noexcept
    : registry_{std::move(registry)}, records_{registry_.reservation_, place_of_registry(registry_)} {}

bool SpanSource::try_start_aged_(NodeStackIndex last) noexcept {
    if (!has_aged_()) {
        core::Result<os::Reservation, os::Errno> reserved =
            os::reserve_read_write(core::ByteCount{sizeof(AgedStacks) * kNodeStackCount}, os::ReserveAlignment::page);
        if (reserved.is_err()) [[unlikely]] {
            return false;
        }
        os::Reservation reservation = std::move(reserved).expect("the test above found a reservation");
        std::uintptr_t const address = reservation.address_of(reservation.whole());
        aged_first_.store_release(::new(__builtin_bit_cast(void*, address)) AgedStacks{});
        // Another thread can fork between two of these steps.  While the count is zero, the child has
        // no reservation, and it maps stacks of its own.  From the count of one on, its stacks are
        // ready.  The exchange keeps the write of the reservation behind the count, which a release
        // store does not do.
        static_cast<void>(aged_nodes_.exchange_acq_rel(1U));
        // The slot is empty: a process fills it one time, after the count of one, and a child
        // that forks before that count has an empty slot.
        bool const is_kept =
            aged_range_.fill(SoleWriterProof<SpanSource, SpanAgedReserve>{}, std::move(reservation)).is_none();
        CRUCIBLE_FATAL_INVARIANT(is_kept);
    }
    // Only the purger starts stacks, so no other thread moves the count.
    AgedStacks* const first = aged_first_.load_acquire();
    for (std::uint32_t node = aged_nodes_.load_acquire(); node <= last.raw(); ++node) {
        static_cast<void>(::new(static_cast<void*>(first + node)) AgedStacks{});
        aged_nodes_.store_release(node + 1U);
    }
    return true;
}

SpanSource::AgedStacks& SpanSource::aged_of_(NodeStackIndex node) const noexcept {
    CRUCIBLE_FATAL_INVARIANT(has_aged_of_(node));
    return aged_first_.load_acquire()[node.raw()];
}

namespace {

// The entry of the unit in the table whose first entry lies at the address.
// The pages of the table read zero before the first write, which is the word
// of no record.
[[nodiscard]] core::Atomic<std::uint32_t>& entry_of(std::uint64_t table_first, AddressUnit unit) noexcept {
    return *__builtin_bit_cast(core::Atomic<std::uint32_t>*,
                               table_first + std::uint64_t{unit.raw()} * sizeof(core::Atomic<std::uint32_t>));
}

// The word of the record in an entry: its index plus one.
[[nodiscard]] std::uint32_t entry_word_of(SpanBuilt record) noexcept { return record.index().raw() + 1; }

[[nodiscard]] core::Option<AddressUnit> unit_of(AddressWord address) noexcept {
    return AddressUnit::check(static_cast<std::uint64_t>(address) >> kAddressUnitShift);
}

// The unit of the first byte of a span, which the kernel mapped with no hint
// of an address, so it lies in the units (kUserAddressBits).
[[nodiscard]] AddressUnit unit_of_span(AddressWord first) noexcept {
    return unit_of(first).expect("a mapping with no hint of an address lies in the units of the unit table");
}

[[nodiscard]] AddressWord word_of(std::uintptr_t address) noexcept { return AddressWord{std::uint64_t{address}}; }

}  // namespace

core::Result<core::Unit, AllocError> SpanUnitTable::reserve_() noexcept {
    if (is_reserved()) return core::Unit{};
    core::Result<os::Reservation, os::Errno> reserved =
        os::reserve_read_write(core::ByteCount{kSpanUnitTableBytes}, os::ReserveAlignment::page);
    if (reserved.is_err()) [[unlikely]] {
        // Another thread can have set its table since the first test.
        if (is_reserved()) return core::Unit{};
        return core::err(AllocError::span_table_refused);
    }
    os::Reservation reservation = std::move(reserved).expect("the test above found a reservation");
    os::ReservedRange const whole = reservation.whole();
    // The entries lie far apart, so a huge page would hold zeros.
    static_cast<void>(reservation.advise_no_huge(whole));
    // When another thread set its table first, the reservation of this thread
    // ends with this call.  The swap succeeds for one thread in the life of the
    // table, so that thread is the one that fills the slot.
    if (first_.cas_acq_rel(0U, reservation.address_of(whole)).is_ok()) {
        bool const is_kept =
            reservation_.fill(SoleWriterProof<SpanUnitTable, SpanTableReserve>{}, std::move(reservation)).is_none();
        CRUCIBLE_FATAL_INVARIANT(is_kept);
    }
    return core::Unit{};
}

void SpanUnitTable::enter_(AddressWord first, SpanBuilt record) noexcept {
    std::uint64_t const table_first = first_.load_acquire();
    CRUCIBLE_FATAL_INVARIANT(table_first != 0);
    std::uint32_t const before = entry_of(table_first, unit_of_span(first)).exchange_acq_rel(entry_word_of(record));
    CRUCIBLE_FATAL_INVARIANT(before == 0U);
}

void SpanUnitTable::clear_(AddressWord first, SpanBuilt record) noexcept {
    std::uint32_t const before = entry_of(first_.load_acquire(), unit_of_span(first)).exchange_acq_rel(0U);
    CRUCIBLE_FATAL_INVARIANT(before == entry_word_of(record));
}

core::Option<SpanBuilt> SpanUnitTable::record_at_(AddressWord address) const noexcept {
    std::uint64_t const table_first = first_.load_acquire();
    if (table_first == 0) return core::none;
    core::Option<AddressUnit> const unit = unit_of(address);
    if (unit.is_none()) return core::none;
    std::uint32_t const word =
        entry_of(table_first, core::Option<AddressUnit>{unit}.expect("the test above found a unit")).load_acquire();
    if (word == 0U) return core::none;
    return core::Option<SpanBuilt>::some(SpanVoucher::built_of_word_(word));
}

void SpanSource::push_(core::Atomic<StackHead>& head, SpanBuilt record) noexcept {
    auto pushed = records_.view().at(record);
    StackHead seen = head.load_acquire();
    for (;;) {
        pushed->link_.store_release(seen.link());
        bool const is_pushed = head.cas_acq_rel(seen, seen.moved_to(SpanLink{record}))
                                   .match([](core::Unit) noexcept { return true; },
                                          [&seen](core::CasRefusal<StackHead> refusal) noexcept {
                                              seen = refusal.observed;
                                              return false;
                                          });
        if (is_pushed) return;
    }
}

core::Option<SpanBuilt> SpanSource::pop_from_(core::Atomic<StackHead>& head, StackHead observed) noexcept {
    core::Option<SpanBuilt> top = observed.link().built();
    if (top.is_none()) return core::none;
    SpanBuilt const record = std::move(top).expect("the test above found a record");
    // The record can be popped and pushed again by another thread before the
    // swap.  The tag of the head then changed, and the swap fails.
    SpanLink const next = records_.view().at(record)->link_.load_acquire();
    if (head.cas_acq_rel(observed, observed.moved_to(next)).is_err()) return core::none;
    return core::Option<SpanBuilt>::some(record);
}

core::Option<SpanBuilt> SpanSource::pop_(core::Atomic<StackHead>& head) noexcept {
    for (;;) {
        StackHead const observed = head.load_acquire();
        if (observed.link().is_none()) return core::none;
        core::Option<SpanBuilt> popped = pop_from_(head, observed);
        if (popped.is_some()) return popped;
    }
}

core::Result<SpanBuilt, AllocError> SpanSource::fresh_record_() noexcept {
    core::Option<SpanBuilt> reused = pop_(free_records_);
    if (reused.is_some()) return std::move(reused).expect("a popped record");
    // The bump never passes the count of the records: a refused take leaves
    // the word as it is.  So no run of refused takes wraps the word back to a
    // record that is built and live.
    std::size_t const count = records_.count().raw();
    std::uint32_t index = next_record_.load_acquire();
    for (;;) {
        if (index >= count) return core::err(AllocError::out_of_memory);
        // The record commits before the bump, so a refused commit takes no
        // record (the order of a claim of foundation/alloc/RecordTable.h).
        CRUCIBLE_TRY(committed, records_.commit_through(RecordIndex{index}).map_err([](os::Errno) noexcept {
            return AllocError::out_of_memory;
        }));
        static_cast<void>(committed);
        core::Result<core::Unit, core::CasRefusal<std::uint32_t>> const moved =
            next_record_.cas_acq_rel(index, index + 1U);
        if (moved.is_ok()) break;
        index = moved.err().expect("a refused compare-and-swap holds the word that it read").observed;
    }
    // A record that the bump gives was never on a stack, so no pop reads it
    // during its build.
    return records_.build(RecordIndex{index});
}

UnwrittenSpan SpanSource::span_of_(SpanBuilt record, core::ByteCount bytes, SpanOrigin origin) noexcept {
    auto taken = records_.view().at(record);
    CRUCIBLE_FATAL_INVARIANT(bytes <= taken->mapped_bytes_);
    // A life of the record starts, and the span keeps the record by its word,
    // so the live lease parks in the record (the lives of a span).
    mint_record_lease<SpanLive>(detail::RecordLeaseKey{}, records_.view(), record).park(detail::RecordLeaseKey{});
    std::uint8_t* const first = bytes_at(taken->first_);
    if (origin == SpanOrigin::fresh) {
        return detail::NodeSpanDoor::make(*this, first, bytes, record, core::ByteCount{std::size_t{0}});
    }
    os::unpoison_bytes(first, taken->mapped_bytes_.raw());
    return detail::NodeSpanDoor::make(*this, first, bytes, record, bytes);
}

NodeSpan UnwrittenSpan::zeroed() && noexcept {
    clear_old_bytes(state_);
    return detail::NodeSpanDoor::make_zeroed(take_state_().span);
}

core::Result<SpanBuilt, AllocError> SpanSource::map_fresh_(os::Placement const& placement, core::ByteCount mapped_bytes,
                                                           core::Option<SpanStack> const& stack) noexcept {
    CRUCIBLE_TRY(record, fresh_record_());
    // The caller asked for each byte of the span, so the kernel counts them, and
    // the commit below fails for more bytes than the host has.  The window of
    // the allocator reserves far more than a process takes and commits it in
    // small steps, so its reserve counts nothing (src/foundation/alloc/Window.cpp).
    core::Result<os::Reservation, os::Errno> reserved =
        os::reserve_counted(mapped_bytes, os::ReserveAlignment::span_place);
    if (reserved.is_err()) {
        push_(free_records_, record);
        return core::err(AllocError::out_of_memory);
    }
    os::Reservation reservation = std::move(reserved).expect("a reserve with no error");
    os::ReservedRange const whole = reservation.whole();
    // A refused bind keeps the policy of the thread (the fallbacks of
    // foundation/os/PageSource.h).
    if (placement.kind() != os::PlacementKind::unknown) {
        static_cast<void>(reservation.bind(whole, placement));
    }
    if (os::BookedSpanDoor::commit_whole_(reservation).is_err()) {
        push_(free_records_, record);
        return core::err(AllocError::out_of_memory);
    }
    // With no table, no release by an address could find the span, so the take
    // gives the mapping and the record back (the unit table).
    core::Result<core::Unit, AllocError> table = units_.reserve_();
    if (table.is_err()) [[unlikely]] {
        push_(free_records_, record);
        return core::err(std::move(table).err().value_or(AllocError::span_table_refused));
    }
    // No fault of a client in the span compacts, and khugepaged does not
    // collapse the span.  A span with huge pages comes from a booking, or it
    // gets them after this (the huge pages of a take).
    static_cast<void>(reservation.advise_no_huge(whole));
    auto filled = records_.view().at(record);
    filled->stack_ = stack;
    filled->first_ = reservation.address_of(whole);
    filled->mapped_bytes_ = mapped_bytes;
    filled->huge_units_ = os::SpanUnitSet{};
    filled->reservation_.fill(std::move(reservation));
    // The entry comes before the span leaves the source (the unit table).
    units_.enter_(word_of(filled->first_), record);
    tallies_->fresh_maps.add(1U);
    return record;
}

os::SpanUnitSet SpanSource::huge_units_of_(SpanBuilt record) const noexcept {
    return records_.view().at(record)->huge_units_;
}

void SpanSource::note_huge_miss_(NodeStacks& node, HugeSpanClass huge_class) noexcept {
    tallies_->huge_misses.add(1U);
    core::Atomic<std::uint32_t>& demand = node.huge_demand[huge_class.raw()];
    std::uint32_t const cap = huge_demand_cap(huge_class);
    std::uint32_t seen = demand.load_acquire();
    while (seen < cap) {
        core::Result<core::Unit, core::CasRefusal<std::uint32_t>> const raised = demand.cas_acq_rel(seen, seen + 1U);
        if (raised.is_ok()) break;
        seen = raised.err().expect("a refused compare-and-swap holds the word that it read").observed;
    }
    // The raise of the demand word comes before the fence of the wake, so a
    // broker that the load finds running reads the demand in its test.
    demand_wake_.wake();
}

core::Option<os::BookedSpan> SpanSource::feed_(os::BookedSpan&& span, os::SpanCensus census) noexcept {
    os::CommittedRange const range = span.range();
    if (!census.is_census_of(range) || !census.is_all_huge()) return core::some(std::move(span));
    std::size_t const units = census.units().raw();
    core::Option<SpanClass> span_class =
        span_class_of(core::NonZeroCount::check(core::ElementCount{units}).expect("a census holds one unit or more"));
    if (span_class.is_none()) return core::some(std::move(span));
    SpanClass const chosen = std::move(span_class).expect("a span of a class");
    core::Option<HugeSpanClass> huge_class = huge_class_of(chosen);
    os::Placement const placement = span.placement();
    if (units_of(chosen) != units || huge_class.is_none() || placement.kind() != os::PlacementKind::node) {
        return core::some(std::move(span));
    }
    core::Option<NodeStackIndex> slot = node_stack_of(placement.node());
    if (slot.is_none()) return core::some(std::move(span));
    if (units_.reserve_().is_err()) return core::some(std::move(span));
    core::Result<SpanBuilt, AllocError> fresh = fresh_record_();
    if (fresh.is_err()) return core::some(std::move(span));
    SpanBuilt const record = std::move(fresh).expect("a fresh record");
    NodeStackIndex const node = std::move(slot).expect("a node with stacks");
    HugeSpanClass const huge = std::move(huge_class).expect("a huge class");
    auto filled = records_.view().at(record);
    filled->stack_ = core::Option<SpanStack>::some(SpanStack{node, chosen});
    filled->first_ = span.address();
    filled->mapped_bytes_ = range.size();
    filled->huge_units_ = first_units(units);
    filled->reservation_.fill(os::BookedSpanDoor::take_reservation_(std::move(span)));
    process_held_memory.note_mapped(filled->mapped_bytes_);
    // The entry comes before the push, which lends the span to each thread.
    units_.enter_(word_of(filled->first_), record);
    os::poison_bytes(bytes_at(filled->first_), filled->mapped_bytes_.raw());
    push_(nodes_[node.raw()].huge_heads[huge.raw()], record);
    core::Atomic<std::uint32_t>& demand = nodes_[node.raw()].huge_demand[huge.raw()];
    std::uint32_t seen = demand.load_acquire();
    while (seen != 0) {
        core::Result<core::Unit, core::CasRefusal<std::uint32_t>> const lowered = demand.cas_acq_rel(seen, seen - 1U);
        if (lowered.is_ok()) break;
        seen = lowered.err().expect("a refused compare-and-swap holds the word that it read").observed;
    }
    // The count of feeds rises after the push, with release, so a waiter that
    // reads the new count finds the span on its huge stack (SpanCounts).
    static_cast<void>(tallies_->feeds.fetch_add_acq_rel(1U));
    return core::none;
}

core::Result<NodeSpan, AllocError> SpanSource::take(SpanRequest request) noexcept {
    CRUCIBLE_TRY(span, take_unwritten(request));
    return std::move(span).zeroed();
}

core::Option<SpanBuilt> SpanSource::pop_free_(NodeStacks& stacks, SpanClass span_class) noexcept {
    // A huge class takes a span of huge pages first, and a miss raises the
    // demand of its stack for a broker (the demand).
    for (HugeSpanClass const huge : huge_class_of(span_class)) {
        core::Option<SpanBuilt> booked = pop_(stacks.huge_heads[huge.raw()]);
        if (booked.is_some()) {
            tallies_->huge_takes.add(1U);
            return booked;
        }
        note_huge_miss_(stacks, huge);
    }
    core::Option<SpanBuilt> popped = pop_(stacks.heads[span_class.raw()]);
    if (popped.is_some()) tallies_->stack_takes.add(1U);
    return popped;
}

namespace {

// Two cold steps of a take.  The compiler keeps the address of the held memory on the stack of each take when one of
// them is inline.
[[gnu::cold, gnu::noinline]] void run_start_of_large_maps() noexcept { process_held_memory.look_at_large_map(); }
[[gnu::cold, gnu::noinline]] void note_refused_map(core::ByteCount mapped_bytes) noexcept {
    process_held_memory.note_returned(mapped_bytes);
}

// Runs the start of the large maps for a span of so many bytes, if there is one (the large maps of
// foundation/alloc/HeldMemory.h).  Complexity: one load.
CRUCIBLE_INLINE void look_at_map(core::ByteCount mapped_bytes) noexcept {
    if (process_held_memory.has_start_for_map(mapped_bytes)) [[unlikely]]
        run_start_of_large_maps();
}

}  // namespace

core::Result<UnwrittenSpan, AllocError> SpanSource::take_fresh_(SpanRequest const& request, core::NonZeroCount units,
                                                                core::Option<os::NumaNodeId> node) noexcept {
    core::Option<SpanStack> const stack = stack_of(span_class_of(units), node);
    os::Placement const placement = fresh_placement_of(request.placement, node);
    core::ByteCount const mapped_bytes = mapped_bytes_of(stack, units.raw());
    if (stack.is_some()) {
        // The bytes count before the map, because after it they would cost a saved register.  A span of no class does
        // not count (the held memory of foundation/alloc/HeldMemory.h).
        process_held_memory.note_mapped(mapped_bytes);
    } else if (has_kept_()) [[unlikely]] {
        // A request with no stack takes a kept span before it maps, so the kept spans stay few.
        for (FreeSpan const free : pop_kept_(request.bytes)) {
            bind_range_(free.record, placement);
            return reused_span_of_(free, request.bytes);
        }
    }
    look_at_map(mapped_bytes);
    core::Result<SpanBuilt, AllocError> fresh = map_fresh_(placement, mapped_bytes, stack);
    if (fresh.is_err()) [[unlikely]] {
        if (stack.is_some()) note_refused_map(mapped_bytes);
        return serve_refused_(SpanRequest{request.bytes, placement}, mapped_bytes, stack, kRefusalTurnWait);
    }
    return span_of_(std::move(fresh).expect("the test above found a record"), request.bytes, SpanOrigin::fresh);
}

core::Result<UnwrittenSpan, AllocError> SpanSource::take_unwritten(SpanRequest const& request) noexcept {
    CRUCIBLE_FATAL_INVARIANT(request.bytes.raw() != 0);
    if (request.bytes.raw() > kMaxBlockBytes) return core::err(AllocError::layout_too_large);
    core::NonZeroCount const units = units_of(request.bytes);
    core::Option<SpanClass> const span_class = span_class_of(units);
    core::Option<os::NumaNodeId> const node = node_of(request.placement);
    for (SpanClass const chosen : span_class) {
        for (NodeStackIndex const slot : slot_of(node)) {
            for (SpanBuilt const free : pop_free_(nodes_[slot.raw()], chosen)) {
                return span_of_(free, request.bytes, SpanOrigin::stack);
            }
        }
    }
    if (has_aged_()) [[unlikely]] {
        return take_aged_or_fresh_(request, units, node);
    }
    return take_fresh_(request, units, node);
}

core::Result<UnwrittenSpan, AllocError> SpanSource::take_without_stack(SpanRequest const& request) noexcept {
    CRUCIBLE_FATAL_INVARIANT(request.bytes.raw() != 0);
    if (request.bytes.raw() > kMaxBlockBytes) return core::err(AllocError::layout_too_large);
    // With no node for its stack, the span has none, and the placement still names the node of its pages.
    os::Placement const placement = fresh_placement_of(request.placement, node_of(request.placement));
    return take_fresh_(SpanRequest{request.bytes, placement}, units_of(request.bytes), core::none);
}

core::Result<UnwrittenSpan, AllocError>
SpanSource::take_unwritten_huge(SpanRequest const& request, core::ByteCount written_now, core::Block block) noexcept {
    return take_unwritten(request).map([this, &request, written_now, block](UnwrittenSpan span) noexcept {
        // The old bytes of a span have their pages, and the bytes past them read zero and have none.
        std::size_t const unit = core::kHugePageBytes.raw();
        std::size_t const start = (span.old_bytes().raw() + (unit - 1)) / unit * unit;
        std::size_t const end = core::min(written_now.raw(), request.bytes.raw()) / unit * unit;
        if (start < end) {
            os::Placement const placement = fresh_placement_of(request.placement, node_of(request.placement));
            with_reservation_(detail::NodeSpanDoor::built_of(span),
                              [block, &placement, start, end](os::Reservation& reservation) noexcept {
                                  os::CommittedRange const unread =
                                      committed_part(reservation, core::ByteCount{start}, core::ByteCount{end - start});
                                  static_cast<void>(reservation.take_huge_units(block, unread, placement));
                              });
        }
        return span;
    });
}

namespace {

// The end of one step of a wait for the turn.
enum class TurnWait : std::uint8_t {
    // The thread paused on its CPU.
    paused,
    // The thread slept, so another thread can have given a span in that time.
    slept,
    // The wait took its longest time.  The take goes on without the turn.
    over,
};

// True for a request of more bytes than the memory and the swap of the host (the refusals).
[[nodiscard]] bool is_past_host(core::ByteCount wanted) noexcept {
    return os::read_host_memory().match([wanted](core::ByteCount host) noexcept { return wanted > host; },
                                        []() noexcept { return false; });
}

// The mark of this process, which is never zero: its fork epoch plus one.  When the C library
// refuses the fork handlers, a child reads a mark of its parent as its own.  Each wait on such a
// mark then takes its longest time.
[[nodiscard]] std::uint64_t mark_of_process() noexcept {
    static_cast<void>(os::arm_fork_epoch());
    return os::current_fork_epoch().raw() + 1;
}

}  // namespace

// The turn of a refused take (the refusals).  The take asks for it with try_take(), and between
// two of these calls it waits with wait_one_step(), until the longest wait is over.  The destructor
// gives the turn back.  The class is the one maker of the key of a sleep
// (foundation/os/PageSource.h).
class detail::RefusalTurn final {
public:
    RefusalTurn(core::Atomic<std::uint64_t>& holder, os::Nanoseconds longest_wait) noexcept
        : holder_{holder}, longest_wait_{longest_wait} {}

    // True when the thread got the turn: it was free, or a thread of the parent of a fork had it,
    // which this process does not have.
    [[nodiscard]] bool try_take() noexcept {
        std::uint64_t seen = holder_.load_acquire();
        while (seen != mark_) {
            core::Result<core::Unit, core::CasRefusal<std::uint64_t>> const moved = holder_.cas_acq_rel(seen, mark_);
            if (moved.is_ok()) {
                has_turn_ = true;
                return true;
            }
            seen = moved.err().expect("a refused compare-and-swap holds the word that it read").observed;
        }
        return false;
    }

    // One step of the wait: a pause of the spin, and later a sleep.  The first step starts the
    // clock of the wait.  A longest wait of zero reads no clock.
    [[nodiscard]] TurnWait wait_one_step() noexcept {
        if (longest_wait_.raw() == 0) return TurnWait::over;
        os::MonotonicStamp const now = os::monotonic_nanoseconds();
        if (!has_started_) start_ = now;
        has_started_ = true;
        // A process with no clock can measure no wait, so its wait is over at once.
        if (now == os::MonotonicStamp{}) return TurnWait::over;
        os::Nanoseconds const waited = os::nanoseconds_since(now, start_).value_or(longest_wait_);
        if (waited >= longest_wait_) return TurnWait::over;
        if (waited < kRefusalTurnSpin) {
            CRUCIBLE_SPIN_PAUSE;
            return TurnWait::paused;
        }
        // The next step reads the clock again, also after a sleep that ended early.
        static_cast<void>(os::sleep_for(os::RefusalSleepKey{}, kRefusalTurnSleep));
        return TurnWait::slept;
    }

    RefusalTurn(RefusalTurn const&) = delete("two owners of one turn would give it back two times");
    RefusalTurn& operator=(RefusalTurn const&) = delete("two owners of one turn would give it back two times");
    // In a child of a fork, another thread can have taken the turn over, and its mark then stays.
    ~RefusalTurn() {
        if (has_turn_) static_cast<void>(holder_.cas_acq_rel(mark_, 0U));
    }

private:
    core::Atomic<std::uint64_t>& holder_;
    std::uint64_t const mark_{mark_of_process()};
    os::Nanoseconds const longest_wait_;
    os::MonotonicStamp start_{};
    bool has_started_ = false;
    bool has_turn_ = false;
};

core::Result<UnwrittenSpan, AllocError> SpanSource::serve_refused_(SpanRequest const& request,
                                                                   core::ByteCount mapped_bytes,
                                                                   core::Option<SpanStack> const& stack,
                                                                   os::Nanoseconds longest_wait) noexcept {
    for (FreeSpan const free : pop_from_each_node_(stack, request.bytes))
        return reused_span_of_(free, request.bytes);
    if (is_past_host(mapped_bytes)) return core::err(AllocError::out_of_memory);
    detail::RefusalTurn turn{refusal_turn_, longest_wait};
    while (!turn.try_take()) {
        TurnWait const step = turn.wait_one_step();
        if (step == TurnWait::over) break;
        if (step == TurnWait::paused) continue;
        for (FreeSpan const free : pop_from_each_node_(stack, request.bytes))
            return reused_span_of_(free, request.bytes);
    }
    // No kept span holds the bytes, and the unmap of one can make the room.
    if (has_kept_()) unmap_each_kept_();
    // The unmaps that the take can still do.  The first refusal in the turn asks for them.
    bool has_asked = false;
    std::uint32_t left = 0;
    for (;;) {
        // Another thread can have given a span that fits since the last search.
        for (FreeSpan const free : pop_from_each_node_(stack, request.bytes))
            return reused_span_of_(free, request.bytes);
        core::Result<SpanBuilt, AllocError> fresh = map_fresh_(request.placement, mapped_bytes, stack);
        if (fresh.is_ok()) {
            if (stack.is_some()) process_held_memory.note_mapped(mapped_bytes);
            return span_of_(std::move(fresh).expect("the test above found a record"), request.bytes, SpanOrigin::fresh);
        }
        if (!has_asked && can_unmaps_help_(mapped_bytes)) left = next_record_.load_acquire();
        has_asked = true;
        if (left == 0 || !unmap_one_free_span_())
            return core::err(std::move(fresh).err().value_or(AllocError::out_of_memory));
        --left;
    }
}

core::Result<UnwrittenSpan, AllocError> SpanSource::take_again_(SpanRequest const& request) noexcept {
    CRUCIBLE_FATAL_INVARIANT(request.bytes.raw() != 0);
    if (request.bytes.raw() > kMaxBlockBytes) return core::err(AllocError::layout_too_large);
    core::NonZeroCount const units = units_of(request.bytes);
    core::Option<os::NumaNodeId> const node = node_of(request.placement);
    core::Option<SpanStack> const stack = stack_of(span_class_of(units), node);
    SpanRequest const placed{request.bytes, fresh_placement_of(request.placement, node)};
    return serve_refused_(placed, mapped_bytes_of(stack, units.raw()), stack, os::Nanoseconds{std::uint64_t{0}});
}

core::Option<SpanSource::FreeSpan> SpanSource::pop_from_each_node_(core::Option<SpanStack> const& stack,
                                                                   core::ByteCount wanted) noexcept {
    for (SpanStack const own : stack) {
        for (FreeSpan const free : pop_fitting_(own.span_class))
            return core::some(free);
    }
    if (!has_kept_()) return core::none;
    return pop_kept_(wanted);
}

core::Option<SpanSource::FreeSpan> SpanSource::pop_fitting_(SpanClass span_class) noexcept {
    for (SpanClass const fitting : core::IndexRange<kSpanClassCount>{}) {
        if (fitting.raw() < span_class.raw()) continue;
        for (FreeSpan const free : pop_of_class_(fitting)) {
            tallies_->stack_takes.add(1U);
            return core::some(free);
        }
        for (HugeSpanClass const huge : huge_class_of(fitting)) {
            for (NodeStacks& node : nodes_) {
                for (SpanBuilt const booked : pop_(node.huge_heads[huge.raw()])) {
                    tallies_->huge_takes.add(1U);
                    return core::some(FreeSpan{booked, span_class_bytes(fitting)});
                }
            }
        }
    }
    return core::none;
}

core::Option<SpanSource::FreeSpan> SpanSource::pop_of_class_(SpanClass span_class) noexcept {
    for (NodeStacks& node : nodes_) {
        for (SpanBuilt const popped : pop_(node.heads[span_class.raw()]))
            return core::some(FreeSpan{popped, span_class_bytes(span_class)});
    }
    for (NodeStackIndex const node : core::IndexRange<kNodeStackCount>{}) {
        if (!has_aged_of_(node)) break;
        for (FreeSpan const older : pop_aged_(aged_of_(node).older[span_class.raw()]))
            return core::some(older);
        for (FreeSpan const purged : pop_aged_(aged_of_(node).purged[span_class.raw()]))
            return core::some(purged);
    }
    return core::none;
}

bool SpanSource::can_unmaps_help_(core::ByteCount wanted) const noexcept {
    core::ByteCount const free = count_free_bytes_();
    if (free.raw() == 0) return false;
    if (free >= wanted) return true;
    return os::admits_commit(core::ByteCount{wanted.raw() - free.raw()});
}

bool SpanSource::unmap_one_free_span_() noexcept {
    for (SpanClass const span_class : core::IndexRange<kSpanClassCount>{}) {
        for (NodeStackIndex const node : core::IndexRange<kNodeStackCount>{}) {
            if (!has_aged_of_(node)) break;
            for (FreeSpan const purged : pop_aged_(aged_of_(node).purged[span_class.raw()]))
                return try_unmap_span_(purged.record);
        }
    }
    for (SpanClass const span_class : core::IndexRange<kSpanClassCount>{}) {
        for (FreeSpan const free : pop_of_class_(span_class))
            return try_unmap_span_(free.record);
    }
    // A span of a huge stack holds pages that a broker booked, so it leaves last.
    for (HugeSpanClass const huge : core::IndexRange<kHugeSpanClassCount>{}) {
        for (NodeStacks& node : nodes_) {
            for (SpanBuilt const free : pop_(node.huge_heads[huge.raw()]))
                return try_unmap_span_(free);
        }
    }
    return false;
}

core::ByteCount SpanSource::count_free_bytes_() const noexcept {
    std::size_t bytes = 0;
    for (SpanClass const span_class : core::IndexRange<kSpanClassCount>{}) {
        std::size_t spans = 0;
        for (NodeStacks const& node : nodes_)
            spans += count_from_(node.heads[span_class.raw()]);
        for (NodeStackIndex const node : core::IndexRange<kNodeStackCount>{}) {
            if (!has_aged_of_(node)) break;
            AgedStacks const& stacks = aged_of_(node);
            spans += count_from_(stacks.older[span_class.raw()]) + count_from_(stacks.purged[span_class.raw()]);
        }
        for (HugeSpanClass const huge : huge_class_of(span_class)) {
            for (NodeStacks const& node : nodes_)
                spans += count_from_(node.huge_heads[huge.raw()]);
        }
        bytes += spans * span_class_bytes(span_class).raw();
    }
    return core::ByteCount{bytes};
}

std::size_t SpanSource::count_from_(core::Atomic<StackHead> const& head) const noexcept {
    std::size_t const built = next_record_.load_acquire();
    std::size_t count = 0;
    core::Option<SpanBuilt> next = head.load_acquire().link().built();
    while (next.is_some() && count < built) {
        ++count;
        next =
            records_.view().at(std::move(next).expect("the test above found a record"))->link_.load_acquire().built();
    }
    return count;
}

UnwrittenSpan SpanSource::reused_span_of_(FreeSpan const& free, core::ByteCount bytes) noexcept {
    UnwrittenSpan span = span_of_(free.record, bytes, SpanOrigin::stack);
    detail::NodeSpanDoor::lower_old_bytes(span, free.written);
    return span;
}

core::Option<SpanSource::FreeSpan> SpanSource::pop_aged_(core::Atomic<StackHead>& head) noexcept {
    for (SpanBuilt const record : pop_(head)) {
        auto popped = records_.view().at(record);
        core::ByteCount const purged = popped->purged_bytes_;
        core::ByteCount const written{popped->mapped_bytes_.raw() - purged.raw()};
        popped->purged_bytes_ = core::ByteCount{std::size_t{0}};
        if (purged.raw() != 0) process_held_memory.note_mapped(purged);
        return core::some(FreeSpan{record, written});
    }
    return core::none;
}

core::Result<UnwrittenSpan, AllocError> SpanSource::take_aged_or_fresh_(SpanRequest const& request,
                                                                        core::NonZeroCount units,
                                                                        core::Option<os::NumaNodeId> node) noexcept {
    for (SpanStack const own : stack_of(span_class_of(units), node)) {
        for (FreeSpan const free : pop_past_node_stack_(own)) {
            tallies_->stack_takes.add(1U);
            return reused_span_of_(free, request.bytes);
        }
    }
    return take_fresh_(request, units, node);
}

core::Option<SpanSource::FreeSpan> SpanSource::pop_past_node_stack_(SpanStack own) noexcept {
    std::size_t const span_class = own.span_class.raw();
    auto const pop_older = [this, own, span_class] noexcept -> core::Option<FreeSpan> {
        if (!has_aged_of_(own.node)) return core::none;
        return pop_aged_(aged_of_(own.node).older[span_class]);
    };
    for (FreeSpan const older : pop_older())
        return core::some(older);
    // The two stacks can be empty because a flip has the chain in its hand.  After the wait, that
    // chain is on the older stack, and another thread can have given a span.
    wait_for_flip_();
    for (SpanBuilt const given : pop_(nodes_[own.node.raw()].heads[span_class]))
        return core::some(FreeSpan{given, span_class_bytes(own.span_class)});
    for (FreeSpan const older : pop_older())
        return core::some(older);
    if (!has_aged_of_(own.node)) return core::none;
    return pop_aged_(aged_of_(own.node).purged[span_class]);
}

void SpanSource::wait_for_flip_() const noexcept {
    std::uint64_t const seen = flip_mark_.load_acquire();
    if (seen == 0) return;
    std::uint64_t const mark = mark_of_process();
    if (seen != mark) return;
    os::MonotonicStamp const start = os::monotonic_nanoseconds();
    while (flip_mark_.load_acquire() == mark) {
        CRUCIBLE_SPIN_PAUSE;
        os::MonotonicStamp const now = os::monotonic_nanoseconds();
        // A process with no clock can measure no wait, so its wait is over at once.
        if (now == os::MonotonicStamp{}) return;
        if (os::nanoseconds_since(now, start).value_or(kSpanFlipWait) >= kSpanFlipWait) return;
    }
}

PurgeStep SpanSource::purge_older_() noexcept {
    PurgeStep step{.progress = PurgeProgress::flipped};
    if (!has_aged_()) return step;
    detail::RefusalTurn turn{refusal_turn_, os::Nanoseconds{std::uint64_t{0}}};
    // A refused take that has the turn can miss the spans in the hand of this step.
    core::ElementCount const most{turn.try_take() ? kMostPurgeParts : 1};
    PurgeParts parts{};
    step.progress = pop_parts_(parts, most);
    if (parts.size() != 0) give_parts_back_(parts, step.census);
    return step;
}

PurgeProgress SpanSource::pop_parts_(PurgeParts& parts, core::ElementCount most) noexcept {
    std::size_t left = kSpanPurgeBytesPerStep.raw();
    for (SpanClass const span_class : core::IndexRange<kSpanClassCount>{}) {
        for (NodeStackIndex const node : core::IndexRange<kNodeStackCount>{}) {
            if (!has_aged_of_(node)) break;
            core::Atomic<StackHead>& older = aged_of_(node).older[span_class.raw()];
            while (left != 0 && parts.size() < most.raw()) {
                core::Option<SpanBuilt> popped = pop_(older);
                if (popped.is_none()) break;
                SpanBuilt const record = std::move(popped).expect("the test above found a record");
                std::size_t const written = held_bytes_of_(record).raw();
                std::size_t const bytes = core::min(written, left);
                left -= bytes;
                static_cast<void>(parts
                                      .append(PurgePart{.record = record,
                                                        .kept = core::ByteCount{written - bytes},
                                                        .bytes = core::ByteCount{bytes}})
                                      .expect("a part of a step holds one unit or more"));
                // The span comes back onto its older stack after the step.
                if (bytes != written) return PurgeProgress::carried;
            }
            // A bound of the step ended the loop, and the next step takes the rest of the stack.
            if (!older.load_acquire().link().is_none()) return PurgeProgress::carried;
        }
    }
    return PurgeProgress::flipped;
}

void SpanSource::give_parts_back_(PurgeParts const& parts, PurgeCensus& census) noexcept {
    os::DecommitRanges ranges{};
    for (PurgePart const& part : parts) {
        with_reservation_(part.record, [&ranges, &part](os::Reservation& span) noexcept {
            static_cast<void>(ranges.append(committed_part(span, part.kept, part.bytes))
                                  .expect("one call takes the parts of a step"));
        });
    }
    auto owners = [this, &parts](std::size_t rank, os::DecommitUse const& use) noexcept {
        with_reservation_(parts.get(rank).expect("each range has its part")->record, use);
    };
    os::DecommitRangeSet const refused = os::decommit_each(ranges, os::DecommitOwners{owners});
    std::size_t rank = 0;
    for (PurgePart const& part : parts) {
        settle_part_(part, refused.test(core::Index<os::kMaxDecommitRanges>::mask(rank)), census);
        ++rank;
    }
}

void SpanSource::settle_part_(PurgePart const& part, bool is_refused, PurgeCensus& census) noexcept {
    auto held = records_.view().at(part.record);
    core::Option<SpanStack> stack = held->stack_;
    SpanStack const own = std::move(stack).expect("a span of an older stack holds the name of its stack");
    if (is_refused) [[unlikely]] {
        // The kernel keeps the pages, so each byte of the span counts as old again.
        process_held_memory.note_mapped(held->purged_bytes_);
        held->purged_bytes_ = core::ByteCount{std::size_t{0}};
        census.refused_spans = core::ElementCount{census.refused_spans.raw() + 1};
        push_(nodes_[own.node.raw()].heads[own.span_class.raw()], part.record);
        return;
    }
    process_held_memory.note_returned(part.bytes);
    census.returned_bytes = core::ByteCount{census.returned_bytes.raw() + part.bytes.raw()};
    // The next fault in the span maps a base page.
    held->huge_units_ = os::SpanUnitSet{};
    held->purged_bytes_ = core::ByteCount{held->mapped_bytes_.raw() - part.kept.raw()};
    AgedStacks& aged = aged_of_(own.node);
    if (part.kept.raw() != 0) {
        push_(aged.older[own.span_class.raw()], part.record);
        return;
    }
    census.purged_spans = core::ElementCount{census.purged_spans.raw() + 1};
    push_(aged.purged[own.span_class.raw()], part.record);
}

void SpanSource::flip_() noexcept {
    detail::RefusalTurn turn{refusal_turn_, os::Nanoseconds{std::uint64_t{0}}};
    static_cast<void>(turn.try_take());
    if (has_kept_()) [[unlikely]] {
        unmap_each_kept_();
    }
    bool is_flipping = false;
    for (NodeStackIndex const node : core::IndexRange<kNodeStackCount>{}) {
        for (SpanClass const span_class : core::IndexRange<kSpanClassCount>{}) {
            core::Atomic<StackHead>& head = nodes_[node.raw()].heads[span_class.raw()];
            if (head.load_acquire().link().is_none()) continue;
            // With no stacks to move them to, the spans keep their pages for one more period.  Only
            // the first call of a source can fail, so a flip never stops in the middle.
            if (!has_aged_of_(node) && !try_start_aged_(node)) return;
            if (!is_flipping) begin_flip_();
            is_flipping = true;
            attach_chain_(aged_of_(node).older[span_class.raw()], detach_chain_(head));
        }
    }
    if (is_flipping) end_flip_();
}

void SpanSource::begin_flip_() noexcept { flip_mark_.store_release(mark_of_process()); }

SpanLink SpanSource::detach_chain_(core::Atomic<StackHead>& head) noexcept {
    StackHead seen = head.load_acquire();
    while (!seen.link().is_none()) {
        core::Result<core::Unit, core::CasRefusal<StackHead>> const moved =
            head.cas_acq_rel(seen, seen.moved_to(SpanLink{}));
        if (moved.is_ok()) return seen.link();
        seen = moved.err().expect("a refused compare-and-swap holds the word that it read").observed;
    }
    return SpanLink{};
}

void SpanSource::attach_chain_(core::Atomic<StackHead>& head, SpanLink chain) noexcept {
    if (chain.is_none()) return;
    // Only the purger pushes onto an aged stack, and a pop leaves an empty head as it is.  So the
    // head does not change here.
    StackHead const empty = head.load_acquire();
    CRUCIBLE_FATAL_INVARIANT(empty.link().is_none());
    bool const is_attached = head.cas_acq_rel(empty, empty.moved_to(chain)).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_attached);
}

void SpanSource::give_(SpanBuilt record) noexcept {
    // The life of the record ends here, before a push lets another thread take
    // the record again, so a proof of this life reads as ended from then on.
    // A record that holds no live lease ends the process at the resume (the
    // lives of a span).
    resume_record_lease<SpanLive>(detail::RecordLeaseKey{}, records_.view(), record).end();
    records_.view().at(record)->stack_.match(
        [this, record](SpanStack stack) noexcept { hold_on_stack_(record, stack); },
        [this, record]() noexcept { unmap_span_(record); });
}

void SpanSource::give_at_(AddressWord first, core::ByteCount bytes) noexcept {
    core::Option<SpanBuilt> named = units_.record_at_(first);
    if (named.is_none()) [[unlikely]] {
        detail::refuse_block_release_(first, bytes);
    }
    SpanBuilt const record = std::move(named).expect("the test above found a record");
    auto const given = records_.view().at(record);
    if (word_of(given->first_) != first) [[unlikely]] {
        detail::refuse_block_release_(first, bytes);
    }
    if (bytes > given->mapped_bytes_) [[unlikely]] {
        core::fatal("foundation: a release of {} bytes gave back a span of {} bytes, so the count of the release is "
                    "wrong",
                    bytes.raw(), given->mapped_bytes_.raw());
    }
    give_(record);
}

void SpanSource::hold_on_stack_(SpanBuilt record, SpanStack stack) noexcept {
    return_to_stack_(record, stack);
    tallies_->stack_gives.add(1U);
}

void SpanSource::return_to_stack_(SpanBuilt record, SpanStack stack) noexcept {
    auto given = records_.view().at(record);
    os::poison_bytes(bytes_at(given->first_), given->mapped_bytes_.raw());
    // A span whose census holds each unit huge goes back to the huge stack of
    // its class, and each other span to the stack of its class.
    bool const is_all_huge = given->huge_units_.size() == units_of(stack.span_class);
    core::Option<HugeSpanClass> const huge_class =
        is_all_huge ? huge_class_of(stack.span_class) : core::Option<HugeSpanClass>{core::none};
    NodeStacks& node = nodes_[stack.node.raw()];
    huge_class.match([this, record, &node](HugeSpanClass huge) noexcept { push_(node.huge_heads[huge.raw()], record); },
                     [this, record, &node, stack]() noexcept { push_(node.heads[stack.span_class.raw()], record); });
}

void SpanSource::unmap_span_(SpanBuilt record) noexcept {
    // A span of no class does not count as held.
    if (!try_end_range_(record)) [[unlikely]] {
        keep_span_(record);
        return;
    }
    free_record_(record);
    // The kernel took this unmap, so it can take the refused ones too.
    if (has_kept_()) [[unlikely]] {
        unmap_some_kept_();
    }
}

bool SpanSource::try_end_range_(SpanBuilt record) noexcept {
    bool const is_unmapped = end_range_(record, [](core::Option<os::Reservation>& range) noexcept {
        os::Reservation held = range.take().expect("the record of a mapped span holds its reservation");
        // The end of the reservation asks the kernel again after each other error, and it ends the
        // process with the text of foundation/os/RangeEnd.h.
        if (held.try_unmap().err() != core::some(os::Errno::enomem)) return true;
        range.fill(std::move(held));
        return false;
    });
    // The range stayed mapped, so no other span has its entry.
    if (!is_unmapped) [[unlikely]] {
        units_.enter_(word_of(records_.view().at(record)->first_), record);
    }
    return is_unmapped;
}

bool SpanSource::try_unmap_span_(SpanBuilt record) noexcept {
    if (!try_end_range_(record)) [[unlikely]] {
        core::Option<SpanStack> own = records_.view().at(record)->stack_;
        return_to_stack_(record, std::move(own).expect("a span of a stack holds the name of its stack"));
        return false;
    }
    process_held_memory.note_returned(held_bytes_of_(record));
    free_record_(record);
    return true;
}

void SpanSource::keep_span_(SpanBuilt record) noexcept {
    records_.view().at(record)->purged_bytes_ = core::ByteCount{std::size_t{0}};
    return_kept_pages_(record);
    static_cast<void>(kept_count_.fetch_add_acq_rel(1U));
    hold_kept_(record, other_of(kept_turn_.load_acquire()));
}

void SpanSource::return_kept_pages_(SpanBuilt record) noexcept {
    auto kept = records_.view().at(record);
    core::ByteCount const mapped = kept->mapped_bytes_;
    if (kept->purged_bytes_ == mapped) return;
    bool is_returned = false;
    with_reservation_(record, [mapped, &is_returned](os::Reservation& span) noexcept {
        os::CommittedRange const whole = committed_part(span, core::ByteCount{std::size_t{0}}, mapped);
        is_returned = span.decommit(whole, os::PurgeKind::dont_need).is_ok();
    });
    kept->purged_bytes_ = is_returned ? mapped : core::ByteCount{std::size_t{0}};
}

void SpanSource::hold_kept_(SpanBuilt record, KeptStack stack) noexcept {
    auto const kept = records_.view().at(record);
    os::poison_bytes(bytes_at(kept->first_), kept->mapped_bytes_.raw());
    push_(kept_stack_(stack), record);
}

core::Atomic<StackHead>& SpanSource::kept_stack_(KeptStack stack) noexcept { return kept_[std::to_underlying(stack)]; }

bool SpanSource::holds_kept_(KeptStack stack) const noexcept {
    return !kept_[std::to_underlying(stack)].load_acquire().link().is_none();
}

bool SpanSource::has_kept_() const noexcept { return kept_count_.load_acquire() != 0; }

KeptStack SpanSource::start_kept_round_() noexcept {
    KeptStack const next = kept_turn_.load_acquire();
    if (holds_kept_(next)) return next;
    kept_turn_.store_release(other_of(next));
    return other_of(next);
}

void SpanSource::unmap_kept_of_(KeptStack stack, std::size_t most) noexcept {
    for (std::size_t left = most; left != 0; --left) {
        core::Option<SpanBuilt> popped = pop_(kept_stack_(stack));
        if (popped.is_none()) return;
        SpanBuilt const record = std::move(popped).expect("the test above found a record");
        if (!try_end_range_(record)) {
            return_kept_pages_(record);
            hold_kept_(record, other_of(stack));
            continue;
        }
        static_cast<void>(kept_count_.fetch_sub_acq_rel(1U));
        // A free record holds no purged byte.
        records_.view().at(record)->purged_bytes_ = core::ByteCount{std::size_t{0}};
        free_record_(record);
    }
}

void SpanSource::unmap_some_kept_() noexcept { unmap_kept_of_(start_kept_round_(), kKeptTriesOfOneGive); }

void SpanSource::unmap_each_kept_() noexcept {
    KeptStack const next = start_kept_round_();
    KeptStack const other = other_of(next);
    // The spans that earlier gives tried stand below the ones that this call refuses first, so a
    // second pass goes over that whole stack.  A pass takes no span that comes in after its count.
    bool const has_tried_ones = holds_kept_(other);
    unmap_kept_of_(next, count_from_(kept_stack_(next)));
    if (has_tried_ones) unmap_kept_of_(other, count_from_(kept_stack_(other)));
}

core::Option<SpanSource::FreeSpan> SpanSource::pop_kept_(core::ByteCount wanted) noexcept {
    core::Option<SpanBuilt> best{core::none};
    KeptStack best_stack = KeptStack::first;
    std::size_t best_bytes = ~std::size_t{0};
    KeptStack const next_tries = kept_turn_.load_acquire();
    for (KeptStack const stack : core::FixedArray<KeptStack, kKeptStackCount>{next_tries, other_of(next_tries)}) {
        // The chain is in the hand of this thread, so it reads each record and pushes the others back.
        core::Option<SpanBuilt> next = detach_chain_(kept_stack_(stack)).built();
        while (next.is_some()) {
            SpanBuilt const record = std::move(next).expect("the test above found a record");
            auto const free = records_.view().at(record);
            next = free->link_.load_acquire().built();
            std::size_t const bytes = free->mapped_bytes_.raw();
            if (bytes < wanted.raw() || bytes >= best_bytes) {
                push_(kept_stack_(stack), record);
                continue;
            }
            for (SpanBuilt const longer : best)
                push_(kept_stack_(best_stack), longer);
            best = core::Option<SpanBuilt>::some(record);
            best_stack = stack;
            best_bytes = bytes;
        }
    }
    for (SpanBuilt const record : best) {
        auto taken = records_.view().at(record);
        core::ByteCount const written{best_bytes - taken->purged_bytes_.raw()};
        taken->purged_bytes_ = core::ByteCount{std::size_t{0}};
        static_cast<void>(kept_count_.fetch_sub_acq_rel(1U));
        tallies_->stack_takes.add(1U);
        return core::some(FreeSpan{record, written});
    }
    return core::none;
}

void SpanSource::bind_range_(SpanBuilt record, os::Placement const& placement) noexcept {
    if (placement.kind() == os::PlacementKind::unknown) return;
    with_reservation_(record, [&placement](os::Reservation& span) noexcept {
        static_cast<void>(span.bind(span.whole(), placement));
    });
}

core::ByteCount SpanSource::held_bytes_of_(SpanBuilt record) const noexcept {
    auto const held = records_.view().at(record);
    return core::ByteCount{held->mapped_bytes_.raw() - held->purged_bytes_.raw()};
}

void SpanSource::free_record_(SpanBuilt record) noexcept {
    auto freed = records_.view().at(record);
    freed->first_ = 0;
    freed->mapped_bytes_ = core::ByteCount{std::size_t{0}};
    freed->huge_units_ = os::SpanUnitSet{};
    push_(free_records_, record);
    tallies_->unmaps.add(1U);
}

SpanCounts SpanSource::counts() const noexcept {
    return SpanCounts{tallies_->fresh_maps.read(),  tallies_->stack_takes.read(),  tallies_->stack_gives.read(),
                      tallies_->unmaps.read(),      next_record_.load_acquire(),   tallies_->huge_takes.read(),
                      tallies_->huge_misses.read(), tallies_->feeds.load_acquire()};
}

bool SpanSource::is_live(SpanChecked checked) const noexcept { return records_.view().check(checked).is_some(); }

core::Option<SpanChecked> SpanSource::record_at(AddressWord first) const noexcept {
    core::Option<SpanBuilt> named = units_.record_at_(first);
    if (named.is_none()) return core::none;
    SpanBuilt const record = std::move(named).expect("the test above found a record");
    if (word_of(records_.view().at(record)->first_) != first) return core::none;
    return core::Option<SpanChecked>::some(records_.view().checked(record));
}

SpanChecked NodeSpan::checked() const noexcept {
    CRUCIBLE_FATAL_INVARIANT(state_.source != nullptr && state_.record != 0);
    return detail::NodeSpanDoor::checked_word(*state_.source, state_.record);
}

os::SpanUnitSet NodeSpan::huge_units() const noexcept {
    CRUCIBLE_FATAL_INVARIANT(state_.source != nullptr && state_.record != 0);
    return detail::NodeSpanDoor::huge_units_word(*state_.source, state_.record);
}

core::ElementCount SpanSource::held_on(NodeStackIndex node, SpanClass span_class) const noexcept {
    return core::ElementCount{count_from_(nodes_[node.raw()].heads[span_class.raw()])};
}

core::ElementCount SpanSource::aged_on(NodeStackIndex node, SpanClass span_class, AgedStack stack) const noexcept {
    if (!has_aged_of_(node)) return core::ElementCount{std::size_t{0}};
    AgedStacks const& aged = aged_of_(node);
    return core::ElementCount{
        count_from_(stack == AgedStack::older ? aged.older[span_class.raw()] : aged.purged[span_class.raw()])};
}

core::ElementCount SpanSource::kept() const noexcept { return core::ElementCount{kept_count_.load_acquire()}; }

StackHead SpanSource::stack_head(NodeStackIndex node, SpanClass span_class) const noexcept {
    return nodes_[node.raw()].heads[span_class.raw()].load_acquire();
}

core::Option<NodeSpan> SpanSource::try_take_from(NodeStackIndex node, SpanClass span_class, StackHead observed,
                                                 core::ByteCount bytes) noexcept {
    CRUCIBLE_FATAL_INVARIANT(bytes.raw() != 0 && bytes.raw() <= span_class_bytes(span_class).raw());
    core::Option<SpanBuilt> popped = pop_from_(nodes_[node.raw()].heads[span_class.raw()], observed);
    if (popped.is_none()) return core::none;
    tallies_->stack_takes.add(1U);
    return core::Option<NodeSpan>::some(
        span_of_(std::move(popped).expect("a popped record"), bytes, SpanOrigin::stack).zeroed());
}

namespace {

// The refusal of the source for the bytes of a layout.  They are at most
// kMaxBlockBytes, so the source refuses only its memory or its table.
[[nodiscard]] TakeRefusal refusal_of_source(AllocError error) noexcept {
    TakePart const part = error == AllocError::span_table_refused ? TakePart::span_table : TakePart::span_memory;
    return TakeRefusal{part, os::Errno::enomem};
}

// The second request of a caller for a block, for the reason of the refusal.
[[nodiscard]] core::Result<AddressWord, TakeRefusal> take_block_again(core::ByteCount bytes,
                                                                      detail::AskedBytes asked) noexcept {
    CRUCIBLE_TRY(started, try_ensure_root());
    static_cast<void>(started);
    return detail::NodeSpanDoor::take_address_again(detail::process_span_source_(), SpanRequest{bytes, os::Placement{}},
                                                    asked)
        .map_err([](AllocError error) noexcept { return refusal_of_source(error); });
}

// A block whose give unmaps it, or the address 0 for a refusal.
[[nodiscard]] AddressWord take_stackless_block(core::ByteCount bytes, detail::AskedBytes asked) noexcept {
    if (try_ensure_root().is_err()) return AddressWord{0};
    return detail::NodeSpanDoor::take_stackless_address(detail::process_span_source_(),
                                                        SpanRequest{bytes, os::Placement{}}, asked)
        .value_or(AddressWord{0});
}

}  // namespace

core::Result<AddressWord, TakeRefusal> detail::take_block_span_(core::ByteCount bytes) noexcept {
    return take_block_again(bytes, AskedBytes::unwritten);
}

core::Result<AddressWord, TakeRefusal> detail::take_zeroed_block_span_(core::ByteCount bytes) noexcept {
    return take_block_again(bytes, AskedBytes::zeroed);
}

AddressWord detail::try_take_block_span_(core::ByteCount bytes) noexcept {
    if (try_ensure_root().is_err()) return AddressWord{0};
    return NodeSpanDoor::take_address(process_span_source_(), SpanRequest{bytes, os::Placement{}})
        .value_or(AddressWord{0});
}

AddressWord detail::try_take_huge_block_span_(core::ByteCount bytes, core::ByteCount written_now,
                                              core::Block block) noexcept {
    if (try_ensure_root().is_err()) return AddressWord{0};
    return NodeSpanDoor::take_huge_address(process_span_source_(), SpanRequest{bytes, os::Placement{}}, written_now,
                                           block)
        .value_or(AddressWord{0});
}

AddressWord detail::try_take_zeroed_block_span_(core::ByteCount bytes) noexcept {
    if (try_ensure_root().is_err()) return AddressWord{0};
    return NodeSpanDoor::take_zeroed_address(process_span_source_(), SpanRequest{bytes, os::Placement{}})
        .value_or(AddressWord{0});
}

AddressWord detail::try_take_stackless_block_span_(core::ByteCount bytes) noexcept {
    return take_stackless_block(bytes, AskedBytes::unwritten);
}

AddressWord detail::try_take_zeroed_stackless_block_span_(core::ByteCount bytes) noexcept {
    return take_stackless_block(bytes, AskedBytes::zeroed);
}

void detail::give_block_span_(AddressWord first, core::ByteCount bytes) noexcept {
    NodeSpanDoor::give_address(process_span_source_(), first, bytes);
}

}  // namespace foundation::alloc

namespace foundation::core::detail::owner {

void NodeSpanState::release(NodeSpanState const& state) noexcept {
    if (state.source == nullptr || state.record == 0) return;
    ::foundation::alloc::detail::NodeSpanDoor::give_word(*state.source, state.record);
}

}  // namespace foundation::core::detail::owner
