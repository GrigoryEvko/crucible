// The body of a heap scope gives a closure that captures by reference the
// scope that gives its blocks.  The type of a closure has no template
// argument, but the concept of the mint (LeavesScope of
// foundation/core/ScopeMint.h) reads the captures of a closure through a
// reference, so no block of the scope can come after the scope ends.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/HeapScope.h>

#include <cstdint>

namespace {

struct ReturnsClosure final {
    template <class Brand>
    auto operator()(::foundation::heap::HeapScope<Brand>& scope) const noexcept {
        return [&scope]() noexcept { return std::uint64_t{sizeof(scope)}; };
    }
};

}  // namespace

int main() {
    auto const context = ::foundation::effects::testing::test();
    auto const leaked = ::foundation::heap::mint_heap_scope(context.alloc, ReturnsClosure{});
    return static_cast<int>(leaked() & 1U);
}
