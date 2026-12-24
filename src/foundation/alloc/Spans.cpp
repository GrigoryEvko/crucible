// The bodies of the huge spans of the allocator of the base
// (foundation/alloc/Spans.h): the registry, the node stacks, the take of a
// span and its give at the end of its owner.  This file holds no variable:
// each word is a field of a SpanSource or of a record of its registry.

#include <foundation/alloc/Spans.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/Errno.h>
#include <foundation/os/MemoryLevel.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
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

}  // namespace

namespace detail {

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

    // The give of a span whose address one of the two takes gave.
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
[[nodiscard]] core::Option<os::NumaNodeId> node_of(os::Placement const& placement) noexcept {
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

[[noreturn]] CRUCIBLE_COLD void die_no_span(AddressWord first, core::ByteCount bytes) noexcept {
    core::fatal("foundation: a release of {} bytes gave the address {} to the allocator, and no span starts there.  "
                "A block of more than 2 MiB is a span, so the address or the count of the release is wrong",
                bytes.raw(), static_cast<std::uint64_t>(first));
}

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
    // ends with this call.
    if (first_.cas_acq_rel(0U, reservation.address_of(whole)).is_ok()) {
        reservation_.fill(std::move(reservation));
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
    if (reservation.commit(whole).is_err()) {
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
    // collapse the span.  A span with huge pages comes from a booking.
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

core::Result<UnwrittenSpan, AllocError> SpanSource::take_unwritten(SpanRequest const& request) noexcept {
    std::size_t const bytes = request.bytes.raw();
    CRUCIBLE_FATAL_INVARIANT(bytes != 0);
    if (bytes > kMaxBlockBytes) return core::err(AllocError::layout_too_large);
    std::size_t const unit_bytes = core::kHugePageBytes.raw();
    std::size_t const units = (bytes + (unit_bytes - 1)) / unit_bytes;
    core::Option<SpanClass> const span_class = span_class_of(
        core::NonZeroCount::check(core::ElementCount{units}).expect("a request of one byte or more takes one unit"));
    core::Option<os::NumaNodeId> const node = node_of(request.placement);
    for (SpanClass const chosen : span_class) {
        for (NodeStackIndex const slot : slot_of(node)) {
            for (SpanBuilt const free : pop_free_(nodes_[slot.raw()], chosen)) {
                return span_of_(free, request.bytes, SpanOrigin::stack);
            }
        }
    }
    // Only a request that needs a mapping pays for the words of one.
    core::Option<SpanStack> const stack = stack_of(span_class, node);
    CRUCIBLE_TRY(fresh, map_fresh_(fresh_placement_of(request.placement, node), mapped_bytes_of(stack, units), stack));
    return span_of_(fresh, request.bytes, SpanOrigin::fresh);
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
        die_no_span(first, bytes);
    }
    SpanBuilt const record = std::move(named).expect("the test above found a record");
    auto const given = records_.view().at(record);
    if (word_of(given->first_) != first) [[unlikely]] {
        die_no_span(first, bytes);
    }
    if (bytes > given->mapped_bytes_) [[unlikely]] {
        core::fatal("foundation: a release of {} bytes gave back a span of {} bytes, so the count of the release is "
                    "wrong",
                    bytes.raw(), given->mapped_bytes_.raw());
    }
    give_(record);
}

void SpanSource::hold_on_stack_(SpanBuilt record, SpanStack stack) noexcept {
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
    tallies_->stack_gives.add(1U);
}

void SpanSource::unmap_span_(SpanBuilt record) noexcept {
    auto given = records_.view().at(record);
    // The entry is empty before the unmap, because the kernel can then give
    // the range to another thread at once (the unit table).
    units_.clear_(word_of(given->first_), record);
    {
        // The end of the taken reservation unmaps the span, before the record
        // goes to the stack of free records.
        core::Option<os::Reservation> const unmapped = given->reservation_.take();
        static_cast<void>(unmapped);
    }
    given->first_ = 0;
    given->mapped_bytes_ = core::ByteCount{std::size_t{0}};
    given->huge_units_ = os::SpanUnitSet{};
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
    std::size_t count = 0;
    core::Option<SpanBuilt> next = nodes_[node.raw()].heads[span_class.raw()].load_acquire().link().built();
    while (next.is_some()) {
        ++count;
        next =
            records_.view().at(std::move(next).expect("the test above found a record"))->link_.load_acquire().built();
    }
    return core::ElementCount{count};
}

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

}  // namespace

core::Result<AddressWord, TakeRefusal> detail::take_block_span_(core::ByteCount bytes) noexcept {
    CRUCIBLE_TRY(started, try_ensure_root());
    static_cast<void>(started);
    return NodeSpanDoor::take_address(process_span_source_(), SpanRequest{bytes, os::Placement{}})
        .map_err([](AllocError error) noexcept { return refusal_of_source(error); });
}

core::Result<AddressWord, TakeRefusal> detail::take_zeroed_block_span_(core::ByteCount bytes) noexcept {
    CRUCIBLE_TRY(started, try_ensure_root());
    static_cast<void>(started);
    return NodeSpanDoor::take_zeroed_address(process_span_source_(), SpanRequest{bytes, os::Placement{}})
        .map_err([](AllocError error) noexcept { return refusal_of_source(error); });
}

AddressWord detail::try_take_block_span_(core::ByteCount bytes) noexcept {
    return take_block_span_(bytes).value_or(AddressWord{0});
}

AddressWord detail::try_take_zeroed_block_span_(core::ByteCount bytes) noexcept {
    return take_zeroed_block_span_(bytes).value_or(AddressWord{0});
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
