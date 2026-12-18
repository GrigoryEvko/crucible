// A lease moves the state word of its record, so a mint of a lease of a
// record with no lease cell does not compile (LeasedRecord).

#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/RecordTable.h>

#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;

struct Free final {};
struct Held final {};

struct SampleTag final {
    using states = alloc::StateList<Free, Held>;
    using edges = alloc::EdgeList<alloc::Edge<Free, Held>, alloc::Edge<Held, Free>>;
};

struct Sample final {
    std::uint64_t value = 0;
};

[[maybe_unused]] void attempt(alloc::RecordView<Sample, SampleTag> view, alloc::Built<Sample, SampleTag> built) {
    std::move(alloc::mint_record_lease<Held>(alloc::detail::RecordLeaseKey{}, view, built)).end();
}

}  // namespace

int main() { return 0; }
