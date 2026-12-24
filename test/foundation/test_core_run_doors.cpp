// Tests of the door copy of foundation/core/Region.h with a store fact.  A store fact
// names the stores of a long run, and each fact gives the same elements.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Array.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::foundation::core::HeapArray;
using ::foundation::core::with_mut;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

// The copy between the frames of two owners with each store fact gives the same
// elements, for a short run and for one of 1 MiB, which stores past the caches
// where the fact names them.  A source of a different count gives LengthMismatch
// and writes nothing.
template <class Fact>
void check_copy_with_fact(::foundation::core::HeapCount<std::uint64_t> count, Fact fact) {
    HeapArray<std::uint64_t> source = ::foundation::core::mint_heap_array_with<std::uint64_t>(
        allocation(), count, [](std::size_t position) noexcept { return std::uint64_t{position} * 7 + 1; });
    HeapArray<std::uint64_t> target = ::foundation::core::mint_heap_array(allocation(), count, std::uint64_t{0});
    source = with_mut(std::move(source), [&target, fact](auto in) noexcept {
        target = with_mut(std::move(target), [&in, fact](auto out) noexcept {
            ::foundation::core::copy(std::move(out), in, fact).expect("the two runs have one count");
        });
        target = with_mut(std::move(target), [&in, fact](auto out) noexcept {
            auto shorter = ::foundation::core::take_window(std::move(out), 0, in.size() - 1).expect("one element less");
            CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::copy(std::move(shorter), in, fact).is_err());
        });
    });
    std::uint64_t expected = 1;
    bool is_each_copied = true;
    for (std::uint64_t const word : target) {
        is_each_copied = is_each_copied && word == expected;
        expected += 7;
    }
    CRUCIBLE_TEST_ASSERT(kTest, is_each_copied);
}

void test_copy_with_each_store_fact() {
    using Count = ::foundation::core::HeapCount<std::uint64_t>;
    check_copy_with_fact(Count::constant<5>(), ::foundation::core::by_start_fact);
    check_copy_with_fact(Count::constant<5>(), ::foundation::core::through_caches);
    check_copy_with_fact(Count::constant<5>(), ::foundation::core::past_caches);
    check_copy_with_fact(Count::constant<131072>(), ::foundation::core::by_start_fact);
    check_copy_with_fact(Count::constant<131072>(), ::foundation::core::through_caches);
    check_copy_with_fact(Count::constant<131072>(), ::foundation::core::past_caches);

    // Two frames of one fixed extent, with a run of more than eight chunks at
    // each level, so the fact names the stores of the copy.
    auto source = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint64_t, 512>);
    auto target = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<std::uint64_t, 512>);
    source.with_mut([](auto out) noexcept { ::foundation::core::fill(std::move(out), std::uint64_t{3}); });
    source.with_mut([&target](auto in) noexcept {
        target.with_mut([&in](auto out) noexcept {
            ::foundation::core::copy(std::move(out), in, ::foundation::core::past_caches);
        });
    });
    for (::foundation::core::Index<512> const position : target.indices()) {
        CRUCIBLE_TEST_ASSERT(kTest, target.read(position) == 3);
    }
}

}  // namespace

int main() {
    test_copy_with_each_store_fact();
    return 0;
}
