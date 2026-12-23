// The compile-time checks of foundation/core/WorkChain.h.

#include <foundation/core/WorkChain.h>

#include <foundation/core/Ref.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core::work_chain_checks {

template <class Held>
concept ChainHolds = requires(WorkChain const& chain, Held&& held) { chain.hold(static_cast<Held&&>(held)); };

// A chain is one word, and a copy of it ends at the same time.
static_assert(sizeof(WorkChain) == sizeof(std::uint64_t) && std::is_trivially_copyable_v<WorkChain>);

// No number becomes a chain, and a chain gives no number back.
static_assert(!std::is_convertible_v<std::uint64_t, WorkChain> && !std::is_constructible_v<WorkChain, std::uint64_t>);
static_assert(!std::is_convertible_v<WorkChain, std::uint64_t>);

// An index of one element is the constant zero, and it would wait for nothing.
static_assert(ChainHolds<Index<8>> && ChainHolds<Index<2>> && !ChainHolds<Index<1>>);

// The body of with_held gives a value.  It gives no reference to the object, and it holds no
// linear value.
template <class Body>
concept ChainLends = requires(WorkChain const& chain, std::uint64_t const& object, Body&& body) {
    chain.with_held(object, static_cast<Body&&>(body));
};
struct ReadsObject final {
    [[nodiscard]] std::uint64_t operator()(std::uint64_t const& held) const noexcept { return held; }
};
struct LeaksObject final {
    [[nodiscard]] auto operator()(std::uint64_t const& held) const noexcept { return ::foundation::core::to(held); }
};
struct[[= ::foundation::linear::linear{}]] LinearReader final {
    LinearReader() = default;
    LinearReader(LinearReader const&) = delete("a linear value has no copy");
    LinearReader(LinearReader&&) noexcept = default;
    LinearReader& operator=(LinearReader&&) noexcept { return *this; }
    ~LinearReader() = default;
    [[nodiscard]] std::uint64_t operator()(std::uint64_t const& held) const noexcept { return held; }
};
static_assert(ChainLends<ReadsObject> && !ChainLends<LeaksObject> && !ChainLends<LinearReader>);

static_assert(kNoWork.raw() == 0);

}  // namespace foundation::core::work_chain_checks
