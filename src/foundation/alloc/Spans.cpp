// The bodies of the huge spans of the allocator of the base
// (foundation/alloc/Spans.h): the registry, the node stacks, the take of a
// span and its give at the end of its owner.  This file holds no variable:
// each word is a field of a SpanSource or of a record of its registry.

#include <foundation/alloc/Spans.h>

#include <foundation/Platform.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
#include <new>
#include <utility>

namespace foundation::alloc {

namespace detail {

// The one builder of a NodeSpan, and the one caller of the give of a source.
struct NodeSpanDoor {
    [[nodiscard]] static NodeSpan make(SpanSource& source, std::uint8_t* first, core::ByteCount bytes,
                                       SpanRecordIndex record) noexcept {
        return NodeSpan{&source, first, bytes.raw(), record};
    }

    static void give(SpanSource& source, SpanRecordIndex record) noexcept { source.give_(record); }
};

}  // namespace detail

namespace {

// The low word of a head: the index of the top record plus one.
constexpr std::uint64_t kLinkMask = 0xFFFFFFFFULL;

[[nodiscard]] constexpr std::uint32_t link_of_head(std::uint64_t head) noexcept {
    return core::wrapping_narrow<std::uint32_t>(head & kLinkMask);
}

// The head after one move: the tag plus one, and the link of the new top.
[[nodiscard]] constexpr std::uint64_t next_head(std::uint64_t head, std::uint32_t link) noexcept {
    return (((head >> 32) + 1) << 32) | link;
}

// The node of the stacks of a placement, and the placement of a fresh span
// (the node stacks).  An interleaved placement has no node.  An unknown
// placement takes the node of the calling thread, and node 0 on a host that
// tells no node.
struct NodeOfRequest final {
    core::Option<os::NumaNodeSlot> slot{};
    os::Placement placement{};
};

[[nodiscard]] NodeOfRequest node_of(os::Placement placement) noexcept {
    if (placement.kind() == os::PlacementKind::node) {
        return NodeOfRequest{os::numa_node_slot(placement.node()), placement};
    }
    if (placement.kind() == os::PlacementKind::interleaved) return NodeOfRequest{core::none, placement};
    os::NumaNodeId const node = os::current_node().match([](os::NumaNodeId found) noexcept { return found; },
                                                         [](os::Errno) noexcept { return os::NumaNodeId{0U}; });
    return NodeOfRequest{os::numa_node_slot(node), os::Placement::on_node(node)};
}

[[nodiscard]] std::uint8_t* bytes_at(std::uintptr_t address) noexcept {
    return __builtin_bit_cast(std::uint8_t*, address);
}

}  // namespace

core::Result<os::Reservation, os::Errno> reserve_span_registry(core::ElementCount records) noexcept {
    CRUCIBLE_FATAL_INVARIANT(records.raw() != 0 && records.raw() < kLinkMask);
    CRUCIBLE_TRY(registry, os::reserve(core::ByteCount{records.raw() * kSpanRecordBytes}, os::ReserveAlignment::page));
    CRUCIBLE_TRY(committed, registry.commit(registry.whole()));
    static_cast<void>(committed);
    return registry;
}

SpanSource::SpanSource(os::Reservation&& registry) noexcept
    : registry_{std::move(registry)},
      records_at_{registry_.address_of(registry_.whole())},
      record_capacity_{core::wrapping_narrow<std::uint32_t>(registry_.size().raw() / kSpanRecordBytes)} {
    CRUCIBLE_FATAL_INVARIANT(registry_.size().raw() / kSpanRecordBytes < kLinkMask);
}

SpanRecord& SpanSource::record_(SpanRecordIndex record) const noexcept {
    CRUCIBLE_FATAL_INVARIANT(record.raw() < record_capacity_);
    return *__builtin_bit_cast(SpanRecord*, records_at_ + std::uint64_t{record.raw()} * kSpanRecordBytes);
}

void SpanSource::push_(core::Atomic<std::uint64_t>& head, SpanRecordIndex record) noexcept {
    SpanRecord& pushed = record_(record);
    std::uint64_t seen = head.load_acquire();
    for (;;) {
        pushed.link_.store_release(link_of_head(seen));
        bool const is_pushed = head.cas_acq_rel(seen, next_head(seen, record.raw() + 1))
                                   .match([](core::Unit) noexcept { return true; },
                                          [&seen](core::CasRefusal<std::uint64_t> refusal) noexcept {
                                              seen = refusal.observed;
                                              return false;
                                          });
        if (is_pushed) return;
    }
}

core::Option<SpanRecordIndex> SpanSource::pop_from_(core::Atomic<std::uint64_t>& head, StackHead observed) noexcept {
    auto const word = static_cast<std::uint64_t>(observed);
    std::uint32_t const link = link_of_head(word);
    if (link == 0) return core::none;
    SpanRecordIndex const top{link - 1};
    // The record can be popped and pushed again by another thread before the
    // swap.  The tag of the head then changed, and the swap fails.
    std::uint32_t const next = record_(top).link_.load_acquire();
    if (head.cas_acq_rel(word, next_head(word, next)).is_err()) return core::none;
    return core::Option<SpanRecordIndex>::some(top);
}

core::Option<SpanRecordIndex> SpanSource::pop_(core::Atomic<std::uint64_t>& head) noexcept {
    for (;;) {
        std::uint64_t const word = head.load_acquire();
        if (link_of_head(word) == 0) return core::none;
        core::Option<SpanRecordIndex> popped = pop_from_(head, StackHead{word});
        if (popped.is_some()) return popped;
    }
}

core::Result<SpanRecordIndex, AllocError> SpanSource::fresh_record_() noexcept {
    core::Option<SpanRecordIndex> reused = pop_(free_records_);
    if (reused.is_some()) return std::move(reused).expect("a popped record");
    std::uint32_t const index = next_record_.fetch_add_acq_rel(1U);
    if (index >= record_capacity_) return core::err(AllocError::out_of_memory);
    // A record that the bump gives was never on a stack, so no pop reads it.
    void* const place = bytes_at(records_at_ + std::uint64_t{index} * kSpanRecordBytes);
    static_cast<void>(::new(place) SpanRecord{});
    return SpanRecordIndex{index};
}

NodeSpan SpanSource::span_of_(SpanRecordIndex record, core::ByteCount bytes, SpanOrigin origin) noexcept {
    SpanRecord& taken = record_(record);
    CRUCIBLE_FATAL_INVARIANT(bytes.raw() <= taken.mapped_bytes_);
    taken.state_ = SpanState::live;
    std::uint8_t* const first = bytes_at(taken.first_);
    if (origin == SpanOrigin::stack) {
        os::unpoison_bytes(first, taken.mapped_bytes_);
        __builtin_memset(first, 0, bytes.raw());
    }
    return detail::NodeSpanDoor::make(*this, first, bytes, record);
}

core::Result<NodeSpan, AllocError> SpanSource::map_fresh_(SpanRequest request, std::size_t mapped_bytes,
                                                          std::uint8_t span_class, std::uint16_t node) noexcept {
    CRUCIBLE_TRY(record, fresh_record_());
    core::Result<os::Reservation, os::Errno> reserved =
        os::reserve(core::ByteCount{mapped_bytes}, os::ReserveAlignment::huge_page);
    if (reserved.is_err()) {
        push_(free_records_, record);
        return core::err(AllocError::out_of_memory);
    }
    os::Reservation reservation = std::move(reserved).expect("a reserve with no error");
    os::ReservedRange const whole = reservation.whole();
    // A refused bind keeps the policy of the thread (the fallbacks of
    // foundation/os/PageSource.h).
    if (request.placement.kind() != os::PlacementKind::unknown) {
        static_cast<void>(reservation.bind(whole, request.placement));
    }
    if (reservation.commit(whole).is_err()) {
        push_(free_records_, record);
        return core::err(AllocError::out_of_memory);
    }
    SpanRecord& filled = record_(record);
    filled.node_ = node;
    filled.span_class_ = span_class;
    filled.first_ = reservation.address_of(whole);
    filled.mapped_bytes_ = mapped_bytes;
    filled.reservation_.fill(std::move(reservation));
    static_cast<void>(fresh_maps_.fetch_add_acq_rel(1U));
    return span_of_(record, request.bytes, SpanOrigin::fresh);
}

core::Result<NodeSpan, AllocError> SpanSource::take(SpanRequest request) noexcept {
    std::size_t const bytes = request.bytes.raw();
    CRUCIBLE_FATAL_INVARIANT(bytes != 0);
    if (bytes > kMaxBlockBytes) return core::err(AllocError::layout_too_large);
    std::size_t const units = (bytes + (kSpanUnitBytes - 1)) >> kSpanUnitShift;
    core::Option<SpanClass> span_class = span_class_of(units);
    NodeOfRequest node = node_of(request.placement);
    SpanRequest const placed{request.bytes, node.placement};
    bool const is_classed = span_class.is_some() && node.slot.is_some();
    if (!is_classed) return map_fresh_(placed, units * kSpanUnitBytes, SpanRecord::kNoClass, 0);
    SpanClass const chosen = std::move(span_class).expect("a classed request has a class");
    os::NumaNodeSlot const slot = std::move(node.slot).expect("a classed request has a node");
    core::Option<SpanRecordIndex> popped = pop_(nodes_[slot.raw()].heads[chosen.raw()]);
    if (popped.is_some()) {
        static_cast<void>(stack_takes_.fetch_add_acq_rel(1U));
        return span_of_(std::move(popped).expect("a popped record"), request.bytes, SpanOrigin::stack);
    }
    return map_fresh_(placed, span_class_bytes(chosen).raw(), core::wrapping_narrow<std::uint8_t>(chosen.raw()),
                      core::wrapping_narrow<std::uint16_t>(slot.raw()));
}

void SpanSource::give_(SpanRecordIndex record) noexcept {
    SpanRecord& given = record_(record);
    CRUCIBLE_FATAL_INVARIANT(given.state_ == SpanState::live);
    if (given.span_class_ != SpanRecord::kNoClass) {
        os::poison_bytes(bytes_at(given.first_), given.mapped_bytes_);
        given.state_ = SpanState::held;
        push_(nodes_[given.node_].heads[given.span_class_], record);
        static_cast<void>(stack_gives_.fetch_add_acq_rel(1U));
        return;
    }
    {
        // The end of the taken reservation unmaps the span, before the record
        // goes to the stack of free records.
        core::Option<os::Reservation> const unmapped = given.reservation_.take();
        static_cast<void>(unmapped);
    }
    given.state_ = SpanState::unused;
    given.first_ = 0;
    given.mapped_bytes_ = 0;
    push_(free_records_, record);
    static_cast<void>(unmaps_.fetch_add_acq_rel(1U));
}

SpanCounts SpanSource::counts() const noexcept {
    return SpanCounts{fresh_maps_.load_acquire(), stack_takes_.load_acquire(), stack_gives_.load_acquire(),
                      unmaps_.load_acquire()};
}

std::size_t SpanSource::held_on(os::NumaNodeSlot node, SpanClass span_class) const noexcept {
    std::size_t count = 0;
    std::uint32_t link = link_of_head(nodes_[node.raw()].heads[span_class.raw()].load_acquire());
    while (link != 0) {
        ++count;
        link = record_(SpanRecordIndex{link - 1}).link_.load_acquire();
    }
    return count;
}

StackHead SpanSource::stack_head(os::NumaNodeSlot node, SpanClass span_class) const noexcept {
    return StackHead{nodes_[node.raw()].heads[span_class.raw()].load_acquire()};
}

core::Option<NodeSpan> SpanSource::try_take_from(os::NumaNodeSlot node, SpanClass span_class, StackHead observed,
                                                 core::ByteCount bytes) noexcept {
    CRUCIBLE_FATAL_INVARIANT(bytes.raw() != 0 && bytes.raw() <= span_class_bytes(span_class).raw());
    core::Option<SpanRecordIndex> popped = pop_from_(nodes_[node.raw()].heads[span_class.raw()], observed);
    if (popped.is_none()) return core::none;
    static_cast<void>(stack_takes_.fetch_add_acq_rel(1U));
    return core::Option<NodeSpan>::some(
        span_of_(std::move(popped).expect("a popped record"), bytes, SpanOrigin::stack));
}

}  // namespace foundation::alloc

namespace foundation::core::detail::owner {

void NodeSpanState::release(NodeSpanState const& state) noexcept {
    if (state.source != nullptr) ::foundation::alloc::detail::NodeSpanDoor::give(*state.source, state.record);
}

}  // namespace foundation::core::detail::owner
