// The edge from Held to Spent takes the proof NothingLive, so an edge with no
// proof is no edge of the list and does not compile.

#include <foundation/alloc/RecordLease.h>
#include <foundation/alloc/RecordTable.h>

#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;

struct Free final {};
struct Held final {};
struct Spent final {};

class NothingLive final {
public:
    [[nodiscard]] static NothingLive census() noexcept { return NothingLive{}; }

private:
    constexpr NothingLive() noexcept = default;
};

struct SampleTag final {
    using states = alloc::StateList<Free, Held, Spent>;
    using edges =
        alloc::EdgeList<alloc::Edge<Free, Held>, alloc::Edge<Held, Spent, NothingLive>, alloc::Edge<Spent, Free>>;
};

struct Sample final {
    alloc::LeaseCell<SampleTag> cell{};
    std::uint64_t value = 0;

    [[nodiscard]] alloc::LeaseCell<SampleTag>& lease_cell() noexcept { return cell; }
};

[[maybe_unused]] void attempt(alloc::RecordLease<Sample, SampleTag, Held> held) { std::move(held).to<Spent>().end(); }

}  // namespace

int main() { return 0; }
