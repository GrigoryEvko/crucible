// A lease is the one name of a life of its record, so a copy, which would
// take an edge two times, does not compile.

#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/RecordTable.h>

#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;

struct Free final {};
struct Held final {};

struct SampleTag final {
    using states = alloc::StateList<Free, Held>;
    using edges = alloc::EdgeList<alloc::Edge<Free, Held>, alloc::Edge<Held, Free>>;
};

struct Sample final {
    alloc::LeaseCell<SampleTag> cell{};
    std::uint64_t value = 0;

    [[nodiscard]] alloc::LeaseCell<SampleTag>& lease_cell() noexcept { return cell; }
};

[[maybe_unused]] void attempt(alloc::RecordLease<Sample, SampleTag, Held> const& held) {
    alloc::RecordLease<Sample, SampleTag, Held> copy = held;
    static_cast<void>(copy);
}

}  // namespace

int main() { return 0; }
