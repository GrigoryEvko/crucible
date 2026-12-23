// A use of a heap scope from start to end (fixy/HeapScope.h).
//
// count_shared_bytes is the example that foundation/heap/HeapScope.h names: a
// function that needs two tables for the time of one call.  It opens a scope, mints
// a box for each table, fills the boxes through with_mut, and reads them through
// with_view.  The boxes end in the scope, and the scope gives a plain number.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/HeapScope.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// How many times each byte value stands in a text.
struct ByteCounts final {
    ::fixy::FixedArray<std::uint32_t, 256> counts{};

    void add(::fixy::TextView text) noexcept {
        for (char const letter : text) {
            ::fixy::Index<256> const value =
                ::fixy::Index<256>::check(::fixy::bit_cast<std::uint8_t>(letter)).expect("a byte is less than 256");
            counts.set(value, counts.at(value) + 1);
        }
    }
};

// The count of the letters that two texts share, each one as often as both hold it.
// Complexity: linear in the two texts.
[[nodiscard]] std::uint32_t count_shared_bytes(::foundation::effects::Alloc const& alloc, ::fixy::TextView left,
                                               ::fixy::TextView right) noexcept {
    return ::fixy::mint_heap_scope(alloc, [left, right](auto& scope) noexcept {
        auto of_left = ::fixy::mint_box<ByteCounts>(scope.place());
        auto of_right = ::fixy::mint_box<ByteCounts>(scope.place());
        // with_mut lends the object for a write.  It takes the box and gives it back.
        of_left = ::fixy::with_mut(std::move(of_left), [left](ByteCounts& table) noexcept { table.add(left); });
        of_right = ::fixy::with_mut(std::move(of_right), [right](ByteCounts& table) noexcept { table.add(right); });
        // with_view lends the object for a read, and the box stays here.
        return ::fixy::with_view(
            of_left,
            [](ByteCounts const& first, ByteCounts const& second) noexcept {
                std::uint32_t shared = 0;
                for (::fixy::Index<256> const value : ::fixy::IndexRange<256>{}) {
                    shared += ::fixy::min(first.counts.at(value), second.counts.at(value));
                }
                return shared;
            },
            *of_right);
        // The two boxes end here, before the scope.
    });
}

void example_counts_the_shared_letters(TestRunnerCtx const& test) {
    ::foundation::effects::Alloc const alloc = test.cap().alloc;
    CRUCIBLE_TEST_ASSERT(test, count_shared_bytes(alloc, "scope", "copes") == 5);
    CRUCIBLE_TEST_ASSERT(test, count_shared_bytes(alloc, "heap", "scope") == 2);
    CRUCIBLE_TEST_ASSERT(test, count_shared_bytes(alloc, "", "scope") == 0);
    pass(test, "  example_counts_the_shared_letters: PASSED\n");
}

// The two frames give a local box the same answers that they give a Box of the heap:
// with_mut gives a result of its body beside the box, and with_view leaves the box
// with its caller.
void frames_take_a_box_of_each_place(TestRunnerCtx const& test) {
    auto const step = [](int& value) noexcept {
        value += 1;
        return value * 10;
    };
    auto const read = [](int const& value) noexcept { return value; };
    ::foundation::effects::Alloc const alloc = test.cap().alloc;
    auto const [given, box] = ::fixy::with_mut(::fixy::mint_box<int>(alloc, 4), step);
    int const local = ::fixy::mint_heap_scope(alloc, [step, read](auto& scope) noexcept {
        auto const [local_given, local_box] = ::fixy::with_mut(::fixy::mint_box<int>(scope.place(), 4), step);
        return local_given + ::fixy::with_view(local_box, read);
    });
    CRUCIBLE_TEST_ASSERT(test, given + ::fixy::with_view(box, read) == 55 && local == 55);
    pass(test, "  frames_take_a_box_of_each_place: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    example_counts_the_shared_letters(test);
    frames_take_a_box_of_each_place(test);
    pass(test, "test_heap_scope_use: PASSED\n");
    return 0;
}
