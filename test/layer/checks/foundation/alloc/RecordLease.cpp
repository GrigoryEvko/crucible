// The compile-time checks of foundation/alloc/RecordLease.h.

#include <foundation/alloc/RecordLease.h>

#include <foundation/core/Atomic.h>
#include <foundation/reflect/NamedBytes.h>
#include <foundation/reflect/ZeroImage.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

namespace record_lease_check {
struct Free final {};
struct Held final {};
struct Spent final {};
struct Stray final {};
struct NothingLive final {};
struct SampleTag final {
    using states = StateList<Free, Held, Spent>;
    using edges = EdgeList<Edge<Free, Held>, Edge<Held, Spent, NothingLive>, Edge<Spent, Free>>;
};
struct NoEdgesTag final {
    using states = StateList<Free, Held>;
};
struct LooseTag final {
    using states = int;
    using edges = EdgeList<>;
};
struct TwiceTag final {
    using states = StateList<Free, Held, Free>;
    using edges = EdgeList<Edge<Free, Held>>;
};
struct StrayEdgeTag final {
    using states = StateList<Free, Held>;
    using edges = EdgeList<Edge<Free, Held>, Edge<Held, Stray>>;
};
struct Sample final {
    LeaseCell<SampleTag> cell{};
    std::uint64_t value = 0;
    [[nodiscard]] LeaseCell<SampleTag>& lease_cell() noexcept { return cell; }
};
struct Bare final {
    std::uint64_t value = 0;
};
using HeldLease = RecordLease<Sample, SampleTag, Held>;
struct LinearProofTag final {
    using states = StateList<Free, Held>;
    using edges = EdgeList<Edge<Free, Held, HeldLease>>;
};
}  // namespace record_lease_check

// A lease tag names its states and its edges as member aliases, each a list
// of this header.  The first state is the start.  Each state appears once,
// and each edge goes between states of the list.
static_assert(LeaseTag<record_lease_check::SampleTag>);
static_assert(!LeaseTag<record_lease_check::NoEdgesTag> && !LeaseTag<record_lease_check::LooseTag>);
static_assert(!LeaseTag<record_lease_check::TwiceTag> && !LeaseTag<record_lease_check::StrayEdgeTag>);

// An edge takes no linear proof, such as a lease: it would drop the proof
// with no door of its own.
static_assert(::foundation::linear::is_linear_v<record_lease_check::HeldLease>);
static_assert(!LeaseTag<record_lease_check::LinearProofTag>);
static_assert(std::is_same_v<lease_start_t<record_lease_check::SampleTag>, record_lease_check::Free>);
static_assert(is_lease_state_v<record_lease_check::SampleTag, record_lease_check::Spent>
              && !is_lease_state_v<record_lease_check::SampleTag, record_lease_check::Stray>);

// The list admits an edge only with exactly the proofs of its entry, in one
// direction.
static_assert(is_lease_edge_v<record_lease_check::SampleTag, record_lease_check::Held, record_lease_check::Spent,
                              record_lease_check::NothingLive>);
static_assert(!is_lease_edge_v<record_lease_check::SampleTag, record_lease_check::Held, record_lease_check::Spent>);
static_assert(!is_lease_edge_v<record_lease_check::SampleTag, record_lease_check::Spent, record_lease_check::Held>);

// The word of a state is its position in the list, and a word holds the
// generation in its high half.
static_assert(detail::state_word_v<record_lease_check::SampleTag, record_lease_check::Free> == 0
              && detail::state_word_v<record_lease_check::SampleTag, record_lease_check::Spent> == 2);
static_assert(LeaseWord::of(LiveGeneration{7U}, 2U).generation() == LiveGeneration{7U}
              && LeaseWord::of(LiveGeneration{7U}, 2U).state() == 2U);
static_assert(LeaseWord::of(LiveGeneration{0xFFFFFFFFU}, 0xFFFFFFFFU).generation() == LiveGeneration{0xFFFFFFFFU});
static_assert(LeaseWord{} == LeaseWord::of(LiveGeneration{0U}, 0U));

// A cell is one atomic word of 64 bits that starts at zero: the generation
// zero and the start state.  So a record that holds it starts in zero pages,
// and a record counts its lives through it.
static_assert(sizeof(LeaseCell<record_lease_check::SampleTag>) == 8);
static_assert(core::AtomicValue<LeaseWord>);
static_assert(::foundation::reflect::NamedBytes<LeaseCell<record_lease_check::SampleTag>>
              && ::foundation::reflect::ZeroImage<LeaseCell<record_lease_check::SampleTag>>);
static_assert(!std::is_copy_constructible_v<LeaseCell<record_lease_check::SampleTag>>);
static_assert(LeasedRecord<record_lease_check::Sample, record_lease_check::SampleTag>
              && !LeasedRecord<record_lease_check::Bare, record_lease_check::SampleTag>);

// A mint starts a life only through an edge from the start state.
static_assert(MintsRecordLease<record_lease_check::Held, record_lease_check::Sample, record_lease_check::SampleTag>);
static_assert(!MintsRecordLease<record_lease_check::Spent, record_lease_check::Sample, record_lease_check::SampleTag>);
static_assert(!MintsRecordLease<record_lease_check::Free, record_lease_check::Sample, record_lease_check::SampleTag>);

// A resume gives a lease of each state but the start, which no lease holds,
// so none parks in it.  A state that the list lacks has no resume.
static_assert(
    ResumesRecordLease<record_lease_check::Held, record_lease_check::Sample, record_lease_check::SampleTag>
    && ResumesRecordLease<record_lease_check::Spent, record_lease_check::Sample, record_lease_check::SampleTag>);
static_assert(
    !ResumesRecordLease<record_lease_check::Free, record_lease_check::Sample, record_lease_check::SampleTag>
    && !ResumesRecordLease<record_lease_check::Stray, record_lease_check::Sample, record_lease_check::SampleTag>);

// A lease is the view, the Built and the generation in 16 bytes.  It moves
// and does not copy, and no value builds one but a mint and an edge.  The
// seals of the view and the Built keep std::bit_cast from building one.
static_assert(sizeof(record_lease_check::HeldLease) == 16);
static_assert(std::is_nothrow_move_constructible_v<record_lease_check::HeldLease>);
static_assert(!std::is_copy_constructible_v<record_lease_check::HeldLease>);
static_assert(!std::is_trivially_copyable_v<record_lease_check::HeldLease>);
static_assert(!std::is_move_assignable_v<record_lease_check::HeldLease>);
static_assert(!std::is_constructible_v<
              record_lease_check::HeldLease, RecordView<record_lease_check::Sample, record_lease_check::SampleTag>,
              Built<record_lease_check::Sample, record_lease_check::SampleTag>, LiveGeneration>);

}  // namespace foundation::alloc
