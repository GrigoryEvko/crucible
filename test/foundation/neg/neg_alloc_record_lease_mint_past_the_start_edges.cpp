// A life starts only through an edge from the start state, and the list has
// no edge from Free to Spent, so a mint of a lease in Spent does not compile
// (MintsRecordLease).

#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/RecordTable.h>

#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;

struct Free final {};
struct Held final {};
struct Spent final {};

struct SampleTag final {
    using states = alloc::StateList<Free, Held, Spent>;
    using edges = alloc::EdgeList<alloc::Edge<Free, Held>, alloc::Edge<Held, Spent>, alloc::Edge<Spent, Free>>;
};

struct Sample final {
    alloc::LeaseCell<SampleTag> cell{};
    std::uint64_t value = 0;

    [[nodiscard]] alloc::LeaseCell<SampleTag>& lease_cell() noexcept { return cell; }
};

[[maybe_unused]] void attempt(alloc::RecordView<Sample, SampleTag> view, alloc::Built<Sample, SampleTag> built) {
    std::move(alloc::mint_record_lease<Spent>(alloc::detail::RecordLeaseKey{}, view, built)).end();
}

}  // namespace

int main() { return 0; }
